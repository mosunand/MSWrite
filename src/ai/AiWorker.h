#pragma once
// ai/AiWorker.h — 独立线程上的 AI 对话循环。
// ReadDocument 按需读取当前文档; Insert 经 GUI 线程写入光标处。

#include <QObject>
#include <QString>
#include <QVector>
#include <QPointer>

#include <atomic>

#include "ai/Llm.h"
#include "ai/Http.h"
#include "ai/Types.h"

class AiChatDock;

class AiWorker : public QObject {
    Q_OBJECT
public:
    explicit AiWorker(QObject *parent = nullptr);

    void setDock(AiChatDock *dock);

    void applyConfig(const AiLlmConfig &cfg);
    void setTransport(Llm::Transport transport) { llm_.setTransport(std::move(transport)); }
    bool hasProvider() const { return !cfg_.apiKey.isEmpty(); }
    // GUI 侧关窗/退出前调用:跨线程原子置位,worker 立即放弃后续 GUI 回调,
    // 不再卡在 BlockingQueuedConnection 里拖死线程退出
    void requestStop() { stop_.store(true); cancelTurn(); }
    void prepareTurn() { cancel_->store(false); }
    void cancelTurn() { cancel_->store(true); }
    void clearHistory() { history_.clear(); emit historyChanged(history_); }
    // 会话持久化(均要求工作线程空闲时调用)
    void restoreHistory(const QVector<ChatMessage> &h) { history_ = h; emit historyChanged(history_); }
    // 重新生成:下一次 run() 不再压入新 user 消息,而是定位第 regenUserIndex
    // (0 基,按 fromUser 消息计数)条用户消息,截断其后的历史后重跑该轮。
    // 原始文本/图片附件都在被保留的消息里,不经过 UI 行号映射
    void setRegenFromUser(int index) { pendingRegenUserIndex_ = index; }

public slots:
    void run(const QString &userText, const QString &docMarkdown,
             int writeMode, const QString &thinkEffort, const QVector<AiAttach> &images,
             bool streamWrites);

signals:
    void historyChanged(const QVector<ChatMessage> &history);
    void textDelta(const QString &text);
    void thinkingDelta(const QString &text); // 思维链增量(面板滚动显示,避免"无响应"观感)
    void turnStats(qint64 thinkMs, double tps, qint64 outTokens, qint64 inTokens); // 轮末统计
    void turnRendered(const QString &fullText); // 本轮原始全文(供面板重渲染)
    void turnFinished(const QString &error);   // 空 = 正常结束
    void busyChanged(bool busy);
    // 流式写入(Insert 工具参数边到边写)。documentId 绑定发起时的标签,
    // 文档已切换时宿主丢弃这些消息。
    void writeBegin(const QString &documentId);
    void writeChunk(const QString &documentId, const QString &chunk);
    void writeRepair(const QString &documentId, const QString &finalText); // 最终参数与流式文本不一致时整段修复;空串 = 撤销本段
    void writeSegment(const QString &documentId); // 工具调用段边界:编辑器把本段流式起点归零,后续修复只覆盖下一段
    void writeTurnStart(const QString &documentId); // 新一轮 LLM 轮次开始:编辑器记录本轮内容起点
    void writeFinish(const QString &documentId);

private:
    QString runInsert(const QString &text); // 阻塞回调到 GUI 线程
    AiDocumentResult readDocument(const QJsonObject &request);

    AiLlmConfig cfg_;
    AiLlmConfig pendingConfig_;
    int pendingRegenUserIndex_ = -1;   // ≥0:下一次 run() 按"第 N 条用户消息"重生成
    bool running_ = false;
    bool hasPendingConfig_ = false;
    Llm llm_;
    QVector<ChatMessage> history_;
    QPointer<AiChatDock> dock_;
    std::atomic_bool stop_ = false; // GUI 请求终止:GUI 回调走超时放行,不再无限阻塞
    const HttpAbort::Token cancel_ = std::make_shared<std::atomic_bool>(false);
};
