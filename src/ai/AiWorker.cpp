// ai/AiWorker.cpp — see ai/AiWorker.h.

#include "ai/AiWorker.h"

#include "ai/AiChatDock.h"
#include "ai/LlmCodec.h"
#include "ai/MswriteSkill.h"
#include "ai/ToolTextStream.h"
#include "deferredrequest.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QMetaObject>
#include <QUuid>
#include <QJsonDocument>
#include <QSemaphore>
#include <QPointer>
#include <QScopeGuard>
#include <QCoreApplication>
#include <memory>

namespace {

constexpr int kMaxTurns = 8;
constexpr int kHistoryCap = 40; // 发给模型的最大历史条数(从用户消息边界裁)

// 防御性清扫:历史里 assistant(toolCalls) 的每个调用必须有配对的 tool
// 结果消息,否则下一轮请求会被 Anthropic/OpenAI 直接 400("tool_use ids
// without tool_result"),用户只能新建对话脱困。所有可能产生孤儿的路径
// (会话恢复、重生成截断、取消时机的边缘、未来 bug)在发送前统一兜底
void sanitizeOrphanToolCalls(QVector<ChatMessage> &history)
{
    QSet<QString> answered;
    for (const ChatMessage &m : history)
        if (m.role == QLatin1String("tool"))
            answered.insert(m.toolCallId);
    // 从后往前补:插入位置始终紧跟其 assistant,无需调整后续下标
    for (int i = history.size() - 1; i >= 0; --i) {
        const ChatMessage &m = history.at(i);
        if (m.role != QLatin1String("assistant") || m.toolCalls.isEmpty())
            continue;
        for (int ti = m.toolCalls.size() - 1; ti >= 0; --ti) {
            const ToolCall &call = m.toolCalls.at(ti);
            if (answered.contains(call.id))
                continue;
            ChatMessage ghost;
            ghost.role = QStringLiteral("tool");
            ghost.toolCallId = call.id;
            ghost.toolName = call.name;
            ghost.text = QStringLiteral("Error: tool result missing (turn was interrupted)");
            history.insert(i + 1, ghost);
            answered.insert(call.id);
        }
    }
}

// 从模型正文中提取泄漏的 DSML 工具调用(DeepSeek 系把调用写进 text 的兜底)。
// DSML 标签用全角竖线 U+FF5C 包裹,如:<｜DSML｜｜ invoke name="Insert">
// 修正则用 unicode 转义;行为:匹配到 Insert 调用 → 生成 ToolCall;text 清除裸标签。

namespace {

// DeepSeek 系模型偶尔把工具调用写进 text 而非 tool_calls:
// 提取逻辑在 LlmCodec::extractStrayToolCalls(实现与单测同处一文件)。

} // namespace

// 保留长历史的尾部,且从用户消息开始(API 不接受孤立的 tool 结果)
QVector<ChatMessage> trimmedHistory(const QVector<ChatMessage> &in, int cap)
{
    if (cap <= 0 || in.size() <= cap)
        return in;
    int start = in.size() - cap;
    while (start < in.size() && in.at(start).role != QLatin1String("user"))
        ++start;
    if (start >= in.size())
        start = in.size() - cap;
    return in.mid(start);
}

ToolSchema insertSchema()
{
    ToolSchema s;
    s.name = QStringLiteral("Insert");
    s.description = QStringLiteral(
        "Insert Markdown text at the user's caret in the current Mswrite "
        "document. This is the ONLY way to write document content. The caret "
        "advances after each insert, so consecutive calls write in order. "
        "Send Markdown source (not HTML) and do not wrap the payload in an "
        "outer code fence.");
    s.parameters = QJsonObject{
        { QStringLiteral("type"), QStringLiteral("object") },
        { QStringLiteral("properties"),
          QJsonObject{
              { QStringLiteral("text"),
                QJsonObject{ { QStringLiteral("type"), QStringLiteral("string") },
                             { QStringLiteral("description"),
                               QStringLiteral("Markdown source to insert") } } } } },
        { QStringLiteral("required"), QJsonArray{ QStringLiteral("text") } },
    };
    s.readOnly = false;
    return s;
}

ToolSchema readSchema()
{
    return {QStringLiteral("ReadDocument"),QStringLiteral(
        "Read the current document on demand. For PDF, page is 1-based and page_count is 1-4. "
        "Set include_images to inspect diagrams, layout or scans (at most two page images). "
        "For Markdown, start_line is 1-based and line_count is 1-2000. Request further ranges "
        "when the result says more content remains. Reading never changes the source file."),
        QJsonObject{{"type","object"},{"properties",QJsonObject{
            {"page",QJsonObject{{"type","integer"},{"minimum",1}}},
            {"page_count",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",4}}},
            {"include_images",QJsonObject{{"type","boolean"}}},
            {"start_line",QJsonObject{{"type","integer"},{"minimum",1}}},
            {"line_count",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",2000}}}}},
            {"required",QJsonArray{}}},true};
}

// 原始 HTTP/传输错误 → 可操作的中文提示(借鉴 MS-Agent)
QString translateApiError(const QString &raw, int httpStatus)
{    if (httpStatus == 401 || httpStatus == 403)
        return QStringLiteral("API 密钥无效或无权限(HTTP %1)。请在 AI 设置里检查 Key 或地址。").arg(httpStatus);
    if (httpStatus == 429)
        return QStringLiteral("已被限流(HTTP 429)。稍等几秒再发送。");
    if (httpStatus == 402)
        return QStringLiteral("账户余额不足(HTTP 402)。请充值或更换模型。");
    if (httpStatus >= 500)
        return QStringLiteral("网关服务端错误(HTTP %1)。稍后再试。").arg(httpStatus);
    if (raw.contains(QLatin1String("timeout"), Qt::CaseInsensitive))
        return QStringLiteral("网络超时。检查网络连接或 AI 设置里的地址。");
    if (raw.contains(QLatin1String("Connection refused"), Qt::CaseInsensitive)
        || raw.contains(QLatin1String("Host not found"), Qt::CaseInsensitive))
        return QStringLiteral("无法连接到网关。检查网络与 AI 设置里的 API 地址。");
    return raw;
}

} // namespace

AiWorker::AiWorker(QObject *parent)
    : QObject(parent)
{
}

void AiWorker::setDock(AiChatDock *dock) { dock_ = dock; }

void AiWorker::applyConfig(const AiLlmConfig &cfg)
{
    // HTTP runs a nested worker event loop. A model switch must not change the
    // protocol/key halfway through parsing or retrying the current request.
    if (running_) { pendingConfig_ = cfg; hasPendingConfig_ = true; return; }
    cfg_ = cfg;
    llm_.setConfig(cfg_);
}

QString AiWorker::runInsert(const QString &text)
{
    if (!dock_ || stop_.load() || cancel_->load())
        return QStringLiteral("Error: no document window");
    // 跨线程回调 GUI 执行插入并回传结果:Queued + 信号量等待(与 readDocument
    // 同模式),带超时兜底。原先的 BlockingQueuedConnection 在 GUI 忙于模态
    // 对话框/退出时会让工作线程永久挂起,wait() 超时后销毁仍在运行的 QThread
    // 直接 qFatal(退出偶发闪退的根源)。
    struct InsertState : DeferredRequest { InsertState() : DeferredRequest(5000) {} QSemaphore ready; QString result; };
    auto state = std::make_shared<InsertState>();
    // Dispatch through the application, whose GUI context outlives the dock.
    // A retained weak pointer avoids constructing a guard from a stale raw pointer.
    const bool queued = QMetaObject::invokeMethod(QCoreApplication::instance(), [guard = dock_, state, text, cancel = cancel_] {
        if (!guard || !state->active() || cancel->load()) {
            state->result = QStringLiteral("Error: document window closed");
            state->ready.release();
            return;
        }
        state->result = guard->insertAtCursor(text);
        state->ready.release();
    }, Qt::QueuedConnection);
    if (!queued) { state->cancel(); return QStringLiteral("Error: GUI is shutting down; insert skipped"); }
    // 5 秒未完成视为 GUI 不可达:放弃插入,轮次以错误收尾而不是挂死
    if (!state->ready.tryAcquire(1, 5000)) {
        state->cancel();
        // 迟到的 GUI 回调可能已在超时判定的最后一刻执行了写入(check-then-act
        // 窗口):措辞必须提醒模型先查证,否则下一轮会再插一遍造成重复
        return QStringLiteral("Error: document window busy; the insert may still have been applied — verify before retrying");
    }
    return state->result;
}

AiDocumentResult AiWorker::readDocument(const QJsonObject &request)
{
    if(!dock_ || stop_.load() || cancel_->load()) return {QStringLiteral("Error: no document window"),{}};
    struct ReadState : DeferredRequest { ReadState() : DeferredRequest(2000) {} QSemaphore ready; AiDocumentResult result; };
    auto state=std::make_shared<ReadState>();
    const bool queued = QMetaObject::invokeMethod(QCoreApplication::instance(),[guard=dock_,request,state,cancel=cancel_] {
        if(!guard || !state->active() || cancel->load()) {state->result.text=QStringLiteral("Error: document window closed or request expired");state->ready.release();return;}
        guard->readDocument(request,[state](AiDocumentResult result) {
            state->result=std::move(result);state->ready.release();
        });
    },Qt::QueuedConnection);
    if(!queued) {state->cancel();return {QStringLiteral("Error: GUI is shutting down; read skipped"),{}};}
    if(!state->ready.tryAcquire(1,2000)) {
        state->cancel();
        return {QStringLiteral("Error: document is not ready; retry reading. No cached text was substituted."),{}};
    }
    return state->result;
}

void AiWorker::run(const QString &userText, const QString &docMarkdown,
                   int writeMode, const QString &thinkEffort, const QVector<AiAttach> &images,
                   bool streamWrites)
{
    const HttpAbort::Scope cancellation(cancel_);
    running_ = true;
    const auto finishRun = qScopeGuard([this] {
        running_ = false;
        if (hasPendingConfig_) { hasPendingConfig_ = false; applyConfig(pendingConfig_); }
    });
    if (stop_.load() || cancel_->load()) {
        emit turnFinished(QStringLiteral("已中断"));
        emit busyChanged(false);
        return;
    }
    if (userText.trimmed().isEmpty() && images.isEmpty() && pendingRegenUserIndex_ < 0) {
        emit turnFinished(QStringLiteral("请输入文字或添加图片"));
        emit busyChanged(false);
        return;
    }
    qWarning() << "Mswrite: AI 轮次开始(输入" << userText.size()
               << "字,文档" << docMarkdown.size()
               << "字,写入模式" << writeMode << ",思考" << thinkEffort
               << ",图片" << images.size() << "张)";
    // 防御:配置未生效(Key 为空)时不发 doomed 请求,给出明确提示
    if (cfg_.apiKey.isEmpty()) {
        emit busyChanged(true);
        emit turnFinished(QStringLiteral(
            "当前配置的 API Key 为空。打开「模型设置」重新选一次即可。"));
        emit busyChanged(false);
        return;
    }
    emit busyChanged(true);

    // 思考程度随轮次生效(模型不支持时 Llm 会剥参自动降级重试)
    cfg_.thinkEffort = thinkEffort;
    llm_.setConfig(cfg_);

    // 重新生成:定位第 N 条 dispatch 压入的用户消息(fromUser 标记),保留它
    // 及其之前的历史、截断其后的全部轮次;原始文本与图片附件天然都在保留的
    // 消息里。UI 行号与历史长度是两个序列(思考行/Notice 行/工具消息),
    // 此前拿 UI 行号当历史下标造成偏移、孤立 tool_use(下一轮 400)与
    // 附件丢失,一并根治
    const int regenIndex = pendingRegenUserIndex_;
    pendingRegenUserIndex_ = -1;
    if (regenIndex >= 0) {
        const int userMsg = regenTargetIndex(history_, regenIndex);
        if (userMsg >= 0) {
            if (userMsg + 1 < history_.size()) {
                history_.resize(userMsg + 1);
                emit historyChanged(history_);
            }
            qWarning() << "Mswrite: 重新生成:按第" << regenIndex
                       << "条用户消息截断,历史保留" << history_.size() << "条";
        } else {
            // 找不到目标(会话被清空/恢复错位/被拒绝轮次造成的偏移):
            // 提示而不是静默。busyChanged(true) 已在 run() 开头发过,
            // 这里重复发会让面板再挂一张"连接中"幽灵思考行
            emit turnFinished(QStringLiteral("找不到要重新生成的消息,请重新输入"));
            emit busyChanged(false);
            return;
        }
    } else {
        ChatMessage u;
        u.role = QStringLiteral("user");
        u.text = userText;
        u.images = images;
        u.fromUser = true;
        history_.push_back(u);
    }

    static const ToolSchema schema = insertSchema();
    // 写入模式 0 = 不提供 Insert 工具(模型只能在面板回答)
    QVector<ToolSchema> tools{readSchema()};
    if(writeMode!=0) tools.append(schema);
    const QJsonObject context=QJsonDocument::fromJson(docMarkdown.toUtf8()).object();
    const QString docId=context.value(QStringLiteral("id")).toString();
    // 流式写入:整次用户请求只发一次 begin,结束时统一 finish;
    // 期间的多轮工具调用继续沿用编辑器里的同一落点(顺序不会倒灌)
    bool writeStarted = false;
    const auto ensureWrite = [&] {
        if (!writeStarted) {
            writeStarted = true;
            emit writeBegin(docId);
        }
    };
    const QString skills=MswriteSkill::customInstructions(MswriteSkill::directory());

    QString raw;     // 本轮流式正文(面板先按原文显示,结束再重渲染)
    QString error;

    // 发送前统一清扫孤儿 tool_use(见 sanitizeOrphanToolCalls 注释)
    sanitizeOrphanToolCalls(history_);

    // 轮内计时:思考时长(首个思考增量→首个正文增量)+ 生成速度
    qint64 thinkMs = 0;
    qint64 textChars = 0;
    qint64 outTokens = 0, inTokens = 0;
    QElapsedTimer thinkClock, textClock;
    bool thinkRunning = false, textRunning = false;
    bool retried = false; // 网络/服务端错误自动重试(仅一次)

    for (int turn = 1; turn <= kMaxTurns; ++turn) {
        // GUI 已请求终止(关窗/退出):不再发起请求与 GUI 回调,立即收尾
        if (stop_.load() || cancel_->load()) {
            error = QStringLiteral("已中断");
            break;
        }
        // 文档内容随轮次重建:AI 自己插入的内容也在其历史(tool 结果)里
        const QString system = MswriteSkill::withContext(docMarkdown, writeMode,skills);

        StreamSink sink;
        QString streamedTurnText;
        QString streamedTurnThink;   // 本轮是否已流式输出过思维链(非流式兜底用)
        // 本轮各工具槽位的流式参数提取器(参数增量 → 正文增量)
        QHash<int, ToolTextStream> toolStreams;
        // 上一段参数流所属的工具槽位。同一轮可以有多个 Insert 调用,
        // 参数块依次流式下发:槽位一变就必须让编辑器收段 —— 否则后一个
        // 调用的内容会并进前一段的缓冲,前一段的修复会把后一段整段截掉
        // (用户:"列出全部 985,只写到东北地区就没了")
        int lastStreamTool = -1;
        // 文字经信号直发面板;raw 同步累积,轮末整体重渲染。
        // 思维链也实时上报:glm 先思考十几秒,不显示会被当成"没连上"
        sink.onThinking = [&](const QString &d) {
            if (!thinkRunning) {
                thinkClock.start();
                thinkRunning = true;
            }
            streamedTurnThink += d;
            emit thinkingDelta(d);
        };
        sink.onText = [&](const QString &d) {
            streamedTurnText+=d;
            if (thinkRunning) {
                thinkMs += thinkClock.elapsed();
                thinkRunning = false;
            }
            if (!textRunning) {
                textClock.start();
                textRunning = true;
            }
            textChars += d.size();
            raw += d;
            emit textDelta(d);
        };
        // Insert 工具参数边到边写:模型每吐出几个字符,文档里就出现几个字
        sink.onToolArgs = [&](int index, const QString &name, const QByteArray &data, bool replace) {
            if (!streamWrites || writeMode == 0 || name != QLatin1String("Insert"))
                return;
            if (writeStarted && lastStreamTool >= 0 && index != lastStreamTool)
                emit writeSegment(docId);   // 上一个 Insert 调用已定稿
            lastStreamTool = index;
            const QString added = toolStreams[index].feed(data, replace);
            ensureWrite();
            if (added.isEmpty())
                return;
            if (replace) {
                // 累计帧(openai-responses 的 .done、按累计值下发的 Gemini 网关):
                // data 是"到目前为止的完整参数",编辑器必须整段修复为已解码文本;
                // 按新增量追加会把同一内容写两遍
                emit writeRepair(docId, toolStreams[index].text());
            } else {
                emit writeChunk(docId, added);
            }
        };

        // 新一轮开始:编辑器记录本轮内容起点。之后若本轮失败(网络错误、
        // 工具参数被拒/截断),只撤销本轮写出的内容,不碰前面已完成的轮次
        if (writeStarted)
            emit writeTurnStart(docId);
        ChatResponse resp = llm_.complete(system, trimmedHistory(history_, kHistoryCap),
                                          tools, sink);
        inTokens = resp.inputTokens; // 最后一次的输入 ≈ 上下文占用
        outTokens += resp.outputTokens;
        if (resp.error.contains(QStringLiteral("已中断"))) {
            error = QStringLiteral("已中断");
            break;
        }
        if (!resp.error.isEmpty()) {
            // 网络/服务端类错误自动重试一次(4xx 客户端错误不重试)
            const bool retryable = resp.httpStatus == 0   // 超时/断连
                                 || resp.httpStatus >= 500; // 网关故障
            if (retryable && turn == 1 && !retried) {
                retried = true;
                if (writeStarted) {
                    // 流式已写入的半截内容随本次失败作废(编辑器侧删除本段)
                    emit writeRepair(docId, QString());
                    writeStarted = false;
                }
                emit thinkingDelta(QStringLiteral("网络波动,自动重试…"));
                qWarning() << "Mswrite: AI 请求失败(可重试) http=" << resp.httpStatus
                           << "重试中";
                --turn; // 本轮重跑
                continue;
            }
            error = translateApiError(resp.error, resp.httpStatus);
            // 本轮已流出的内容随失败作废:工具调用没有执行(不在历史里),
            // 保留半截正文会让文档与对话状态不一致(半张表/半段标题)。
            // 注意不能把 writeStarted 置 false:轮末还要靠 writeFinish 复位
            // 编辑器链路(否则下一次请求沿用旧链/旧检查点)
            if (writeStarted)
                emit writeRepair(docId, QString());
            // 原始错误落 mswrite.log:面板只显示翻译,排障要原文
            qWarning() << "Mswrite: AI 请求失败 http=" << resp.httpStatus
                       << "sse=" << resp.sseEvents << "原始错误:" << resp.error;
            break;
        }

        // DeepSeek 系模型偶尔把工具调用写进 text 而非 tool_calls:
        // 从正文提取成正式 ToolCall,清除裸 DSML 标签
        LlmCodec::extractStrayToolCalls(resp);
        if (!resp.error.isEmpty()) {
            error = translateApiError(resp.error, resp.httpStatus);
            if (writeStarted)
                emit writeRepair(docId, QString());   // 同上:本轮作废,轮末 finish 复位
            break;
        }
        // Some gateways return a complete response without streaming deltas.
        // The final response must still reach the conversation model.
        if(streamedTurnText.isEmpty() && !resp.text.isEmpty()) sink.onText(resp.text);
        // 非流式网关的整段思维链同样要兜底上报,否则思考块永远空着
        if(streamedTurnThink.isEmpty() && !resp.thinking.isEmpty()) sink.onThinking(resp.thinking);

        history_.push_back([&resp] {
            ChatMessage m;
            m.role = QStringLiteral("assistant");
            m.text = resp.text;
            m.toolCalls = resp.toolCalls;
            return m;
        }());

        if (resp.toolCalls.isEmpty())
            break;

        QVector<AiAttach> pageImages;
        qsizetype toolOutputBytes = 0, imageBytes = 0;
        // 取走与本次 Insert 对应的流式槽位:Anthropic 的 index 是内容块索引,
        // 与 toolCalls 顺序未必一致,按"流式文本是最终参数前缀"匹配最稳
        const auto takeStream = [&](const QString &finalText) -> QString {
            for (auto it = toolStreams.begin(); it != toolStreams.end(); ++it) {
                const QString streamed = it.value().text();
                if (streamed.isEmpty()) continue;
                if (streamed == finalText || finalText.startsWith(streamed)) {
                    toolStreams.erase(it);
                    return streamed;
                }
            }
            return {};
        };
        for (int ti = 0; ti < resp.toolCalls.size(); ++ti) {
            const ToolCall &call = resp.toolCalls.at(ti);
            if (stop_.load() || cancel_->load()) {
                // 取消/停止:未执行的调用必须补占位 tool 结果。历史里留下
                // 没有配对结果的 tool_use 时,下一轮请求会被 Anthropic/OpenAI
                // 直接 400("tool_use ids without tool_result"),用户只能新建对话
                ChatMessage ghost;
                ghost.role = QStringLiteral("tool");
                ghost.toolCallId = call.id;
                ghost.toolName = call.name;
                ghost.text = QStringLiteral("Error: cancelled by user");
                history_.push_back(ghost);
                continue;
            }
            QString result;
            if (call.name==QLatin1String("ReadDocument") && toolOutputBytes >= 32*1024*1024) {
                result=QStringLiteral("Error: tool output limit reached; request a smaller range in a new turn.");
            } else if(call.name==QLatin1String("ReadDocument")) {
                QJsonObject request=call.input;
                request.insert(QStringLiteral("document_id"),context.value(QStringLiteral("id")));
                const auto document=readDocument(request);
                result=document.text;
                for(const auto &image:document.images) {
                    if(pageImages.size()>=8 || imageBytes+image.base64.size()>24*1024*1024) {
                        result+=QStringLiteral("\nImage output limit reached; request remaining pages in a new turn.");
                        break;
                    }
                    pageImages.append(image); imageBytes+=image.base64.size();
                }
            } else if (call.name == QLatin1String("Insert") && writeMode!=0) {
                const QString text = call.input.value(QStringLiteral("text")).toString();
                if (text.isEmpty()) {
                    result = QStringLiteral("Error: text is empty");
                } else if (streamWrites) {
                    const QString streamed = takeStream(text);
                    if (!streamed.isEmpty()) {
                        // 流式阶段已把内容写进文档:最终参数若与已写文本不一致
                        // (转义/截断差异),让编辑器整段修复为最终版本
                        ensureWrite();
                        if (streamed != text) {
                            qWarning() << "Mswrite: Insert 流式文本与最终参数不一致,整段修复 streamed="
                                       << streamed.size() << "final=" << text.size();
                            emit writeRepair(docId, text);
                        }
                        result = QStringLiteral("Inserted %1 characters at the caret.")
                                     .arg(text.size());
                    } else {
                        // 没匹配到本调用的流式参数 = 这条内容从未流入编辑器
                        // (网关没发增量 / 槽位异常)。此前用"本轮别的调用流过"
                        // 当条件走 writeRepair,而编辑器当前段可能为空或已定稿,
                        // 内容被静默丢弃(多调用混流时后面的段整段消失)
                        ensureWrite();
                        qWarning() << "Mswrite: Insert 无对应流式槽位,按普通插入 final="
                                   << text.size();
                        result = runInsert(text);
                    }
                } else {
                    ensureWrite();
                    result = runInsert(text);
                }
            } else {
                result = QStringLiteral("Error: unknown tool %1").arg(call.name);
            }
            if (call.name == QLatin1String("Insert") && writeMode != 0)
                emit writeSegment(docId);   // 段边界:本调用已定稿,后续修复只覆盖下一段,不会误删之前调用写的内容

            const qsizetype resultBytes = result.toUtf8().size();
            if (toolOutputBytes+resultBytes>32*1024*1024) {
                result=QStringLiteral("Error: tool output exceeds 32 MB; request a smaller range in a new turn.");
                toolOutputBytes=32*1024*1024;
            } else toolOutputBytes+=resultBytes;

            ChatMessage m;
            m.role = QStringLiteral("tool");
            m.toolCallId = call.id;
            m.toolName = call.name;
            m.text = result;
            history_.push_back(m);
        }
        if(!pageImages.isEmpty()) {
            ChatMessage pages;
            pages.role=QStringLiteral("user");
            QStringList names; for(const auto &image:pageImages) names.append(image.name);
            pages.text=QStringLiteral("Requested ReadDocument page images (reference material): %1").arg(names.join(", "));
            pages.images=pageImages;
            history_.push_back(pages);
        }
    }

    // 统计:思考时长 + 生成速度(~3.5 字符/token,与 MS-Agent 同估算)
    // 写入链路收尾:解除编辑器里的 AI 落点(下次请求重新取光标)
    if (writeStarted)
        emit writeFinish(docId);
    double tps = 0;
    if (textRunning) {
        const double sec = textClock.elapsed() / 1000.0;
        if (sec > 0.2)
            tps = (textChars / 3.5) / sec;
    }
    qWarning() << "Mswrite: AI 轮次结束 error=" << error << "文字" << raw.size()
               << "字 think=" << thinkMs << "ms";
    emit turnStats(thinkMs, tps, outTokens, inTokens);
    emit turnRendered(raw.trimmed());
    emit historyChanged(history_);
    emit turnFinished(error);
    emit busyChanged(false);
}
