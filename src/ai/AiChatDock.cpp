// ai/AiChatDock.cpp — see ai/AiChatDock.h.

#include "ai/AiChatDock.h"

#include "ai/AiWorker.h"
#include "ai/ProviderLogos.h"
#include "fileservice.h"
#include <QImageReader>
#include <cmath>
#include "ai/ChatView.h"
#include "ai/ChatWebView.h"
#include "ai/Http.h"
#include "ai/Llm.h"
#include "uiicons.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QMessageBox>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QPointer>
#include <QLabel>
#include <QClipboard>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QRegularExpression>
#include <QSettings>
#include <QSaveFile>
#include <QStackedWidget>

#include <windows.h>
#include <QStyle>
#include <QTextDocument>
#include <QThread>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString chatQss(bool light)
{
    // v20:原生控件只剩窗口本体;QSS 仅提供加载遮罩出现前的底色
    return QStringLiteral("AiChatDock { background: %1; }")
        .arg(light ? QStringLiteral("#eef1f8") : QStringLiteral("#0c0f16"));
}

QString fmtSeconds(qint64 ms)
{
    if (ms < 1000)
        return QStringLiteral("%1ms").arg(ms);
    if (ms < 10000)
        return QStringLiteral("%1s").arg(ms / 1000.0, 0, 'f', 1);
    return QStringLiteral("%1s").arg(qRound(ms / 1000.0));
}

// 盲文转圈帧(连接/思考动效);按码点索引,不能按字节(UTF-8 盲文是多字节)
} // namespace

AiChatDock::AiChatDock(QWidget *parent)
    : QWidget(parent, Qt::Window) // 独立窗口(通常无父:主窗口最小化不影响本窗口)
{
    setWindowTitle(tr("AI助手"));
    setObjectName(QStringLiteral("aiChatDock"));
    setWindowIcon(QIcon(QStringLiteral(":/logo.ico")));
    setMinimumSize(QSize(460, 520));

    // 记住上次的大小与位置(用户拖到哪就是哪);首次用默认 883x1096
    const QByteArray geo = AppSettings().value(QStringLiteral("aiGeometry")).toByteArray();
    if (!geo.isEmpty() && restoreGeometry(geo)) {
        // 恢复成功
    } else {
        resize(883, 1096);
    }
    // 主题跟随主窗口(读主主题,不再读 aiTheme 旧覆盖值),主窗口切主题时
    // 由 MainWindow::broadcastTheme → followHostTheme 实时同步
    m_lightTheme = AppSettings().value(QStringLiteral("theme"), QStringLiteral("light"))
                       .toString() != QLatin1String("dark");
    setStyleSheet(chatQss(m_lightTheme));

    // 写入模式 / 思考程度持久化
    QSettings s = AppSettings();
    const int storedMode = s.value(QStringLiteral("aiWriteMode"), 0).toInt();
    m_writeMode = storedMode >= 0 && storedMode <= 2 ? storedMode : 0;
    // 思考档位持久化为档位名(字符串);旧版整数 0关1低2中3高 迁移:中并入高
    m_thinkEffort = s.value(QStringLiteral("aiThinkEffort")).toString();
    if (!s.contains(QStringLiteral("aiThinkEffort"))) {
        const int old = s.value(QStringLiteral("aiThinkLevel"), 3).toInt();
        m_thinkEffort = old <= 0 ? QString() : (old == 1 ? QStringLiteral("low") : QStringLiteral("high"));
    }

    buildUi();
    // 网页启动前也保存主题,就绪后与会话一起同步。
    m_chat->setLightTheme(m_lightTheme);
    wireWorker();
    loadSession(); // 有上次对话则恢复;没有则显示欢迎卡片页

    // 动效计时器:连接转圈 + 思考转圈 + 流式光标闪烁 + 等待秒数
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(120);
    connect(m_animTimer, &QTimer::timeout, this, [this] { onAnimTick(); });

    // 生成中周期落盘:会话此前只在轮末保存,长回答中途关窗/崩溃会把
    // 本轮提问与已流出内容整轮丢掉;15 秒一存把丢失窗口压到一小段
    m_busySaveTimer = new QTimer(this);
    m_busySaveTimer->setInterval(15 * 1000);
    connect(m_busySaveTimer, &QTimer::timeout, this, [this] {
        if (m_busy) saveSession();
    });
}

AiChatDock::~AiChatDock()
{
    // 生成中途关窗/退出:本轮对话也要落盘(此前只在轮末保存,中途退出
    // 整轮凭空消失)。放在停线程之前,序列化的是当前完整消息流
    saveSession();
    // 关窗路径可能不走 hideEvent(delete 不触发):析构兜底保存几何
    AppSettings().setValue(QStringLiteral("aiGeometry"), saveGeometry());
    // 先请求中断在途请求,再停线程:避免线程卡在 HTTP 里拖住退出
    if (m_worker) {
        // 原 runInsert 用 BlockingQueuedConnection 回调本对象:析构开始后
        // GUI 不再处理事件,工作线程会永久卡住,wait 超时销毁 QThread 即 qFatal。
        // 置位 stop 后 worker 侧 GUI 回调立即走超时放行,线程得以正常退出。
        m_worker->requestStop();
    }
    m_thread->quit();
    if (!m_thread->wait(3000)) {
        // 线程没在 3s 内退出。m_thread 是本对象的子对象,析构后续会被 Qt 直接
        // delete —— 那时若线程仍在运行,QThread 会 qFatal("Destroyed while thread
        // is still running"),直接闪退。这里置 NULL 断掉父子关系,让线程由自身
        // 的 deleteLater 路径回收,而不是被析构途中强行销毁。
        qWarning("AI 工作线程未在超时内退出,放弃回收以避免崩溃");
        m_thread->setParent(nullptr);
        connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
        m_thread = nullptr;
    }
}

void AiChatDock::buildUi()
{
    ProviderLogos::ensureOpenAiKnock();
    // v20:界面(顶栏/欢迎页/消息流/药丸/输入)全部由 chat.html/css/js 渲染;
    // 这里只剩一个铺满窗口的 WebView,交互经消息协议回宿主。
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_msgs = new ChatModel(this);
    m_chat = new ChatWebView(m_msgs, this);
    lay->addWidget(m_chat, 1);

    connect(m_chat, &ChatWebView::exportRequested, this, [this] {
        QString all;
        for (int i = 0; i < m_msgs->rowCount(); ++i) {
            const auto *m = m_msgs->msgAt(i);
            if (m->kind != ChatMsg::User && m->kind != ChatMsg::Assistant) continue;
            all += (m->kind == ChatMsg::User ? QStringLiteral("## 我\n") : QStringLiteral("## AI\n"))
                 + m->text + QStringLiteral("\n\n");
        }
        const QString path = QFileDialog::getSaveFileName(this, tr("导出对话"),
                            QStringLiteral("对话.md"), tr("Markdown (*.md)"));
        if (path.isEmpty()) return;
        QSaveFile file(path);
        const QByteArray data = all.trimmed().toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            m_msgs->append(ChatMsg::Notice, tr("导出失败: %1").arg(file.errorString()), QStringLiteral("error"));
            return;
        }
        m_msgs->append(ChatMsg::Notice, tr("已导出 %1").arg(path), QStringLiteral("ok"));
    });

    // 页面交互 → 宿主
    connect(m_chat, &ChatWebView::askSubmitted, this, [this](const QString &text) { submitText(text); });
    // "写入文档"按钮:整条 AI 回复写入当前 Markdown 文档光标处。
    // 手动动作不受"写入模式"开关限制;PDF 标签明确拒绝并提示。
    connect(m_chat, &ChatWebView::writeDocRequested, this, [this](int row) {
        const ChatMsg *m = row >= 0 ? m_msgs->msgAt(row) : nullptr;
        if (!m || m->kind != ChatMsg::Assistant || m->text.trimmed().isEmpty())
            return;
        const QJsonObject ctx = m_contextProvider ? m_contextProvider() : QJsonObject();
        if (ctx.value(QStringLiteral("kind")).toString() == QLatin1String("pdf")) {
            m_msgs->append(ChatMsg::Notice,
                           tr("当前标签是 PDF,无法写入文档;请切换到 Markdown 文档后再试。"),
                           QStringLiteral("error"));
            scrollBottom();
            return;
        }
        if (!m_insert) {
            m_msgs->append(ChatMsg::Notice, tr("当前没有可写入的文档。"), QStringLiteral("error"));
            scrollBottom();
            return;
        }
        // 目标一致性防线:用户常翻旧回复再点"写入文档",期间可能已切到
        // 另一个文档 —— 不校验就会把内容插进无关文档的光标处(工具调用
        // 路径有 aiId 比对,按钮路径此前没有)。不一致时点名确认
        const QString currentDocId = ctx.value(QStringLiteral("id")).toString();
        if (!m_activeDocumentId.isEmpty() && !currentDocId.isEmpty()
            && m_activeDocumentId != currentDocId) {
            const QString reply = ctx.value(QStringLiteral("name")).toString();
            const auto ret = QMessageBox::question(this, tr("写入目标已变化"),
                tr("这条回复生成时的文档与当前打开的文档不同。\n\n"
                   "仍要写入当前文档「%1」的光标处吗?")
                    .arg(reply.isEmpty() ? tr("未命名文档") : reply),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (ret != QMessageBox::Yes) {
                m_msgs->append(ChatMsg::Notice,
                               tr("已取消写入:请切回原文档后再点「写入文档」。"),
                               QString());
                scrollBottom();
                return;
            }
        }
        const QString result = m_insert(currentDocId, m->text);
        const bool failed = result.startsWith(QLatin1String("错误"));
        m_msgs->append(ChatMsg::Notice,
                       failed ? result
                              : tr("✍ 已把这条回复写入文档(%1 字)").arg(m->text.size()),
                       failed ? QStringLiteral("error") : QStringLiteral("ok"));
        scrollBottom();
    });
    connect(m_chat, &ChatWebView::stopRequested, this, [this] { stop(); });
    connect(m_chat, &ChatWebView::imageAttached, this, [this](const QString &name, const QString &mime, const QString &base64) {
        Q_UNUSED(mime);
        QByteArray bytes = QByteArray::fromBase64(base64.toLatin1());
        if (bytes.isEmpty()) {
            m_msgs->append(ChatMsg::Notice, tr("图片读取失败。"), QStringLiteral("error"));
            return;
        }
        attachImages({ { name, bytes } });
    });
    connect(m_chat, &ChatWebView::textAttached, this, [this](const QString &name, const QString &text) {
        attachTextFile(name, text);
        pushChrome();
    });
    connect(m_chat, &ChatWebView::attachRemoved, this, [this](const QString &kind, int index) {
        if (kind == QLatin1String("image")) {
            if (index >= 0 && index < m_images.size())
                m_images.removeAt(index);
        } else if (index >= m_images.size() && index - m_images.size() < m_textFiles.size()) {
            // JS 侧的 index 是"图片+文本"组合列表的下标(attachJson 先图后文),
            // 必须先扣掉图片数:否则混附件时删错文件或静默删不掉
            m_textFiles.removeAt(index - m_images.size());
        }
        pushChrome();
    });
    connect(m_chat, &ChatWebView::modelPicked, this, [this](const QString &provider, const QString &model) {
        if (m_modelSwitch)
            m_modelSwitch(provider, model);
    });
    connect(m_chat, &ChatWebView::manageModelsRequested, this, [this] { emit configRequested(); });
    connect(m_chat, &ChatWebView::writeModeSelected, this, [this](int mode) {
        if (mode < 0 || mode > 2 || mode == m_writeMode) return;
        m_writeMode = mode;
        AppSettings().setValue(QStringLiteral("aiWriteMode"), m_writeMode);
        pushChrome();
    });
    connect(m_chat, &ChatWebView::effortSelected, this, [this](const QString &level) {
        m_thinkEffort = level;
        AppSettings().setValue(QStringLiteral("aiThinkEffort"), m_thinkEffort);
        pushChrome();
    });
    connect(m_chat, &ChatWebView::newConversationRequested, this, [this] { clearConversation(); });
    connect(m_chat, &ChatWebView::settingsRequested, this, [this] { emit configRequested(); });
    connect(m_chat, &ChatWebView::skillsRequested, this, [this] { emit skillsRequested(); });
    connect(m_chat, &ChatWebView::themeToggleRequested, this, [this] { toggleTheme(); });

    m_chat->setLightTheme(m_lightTheme);
    pushChrome();
}

void AiChatDock::wireWorker()
{
    // 跨线程队列信号需要元类型注册
    qRegisterMetaType<QVector<AiAttach>>("QVector<AiAttach>");
    qRegisterMetaType<QVector<ChatMessage>>("QVector<ChatMessage>");

    m_thread = new QThread(this);
    m_worker = new AiWorker();
    m_worker->setDock(this);
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &AiWorker::historyChanged, this, [this](const QVector<ChatMessage> &history) { m_history = history; });
    connect(this, &AiChatDock::runRequested, m_worker,
            &AiWorker::run);
    // 流式写入事件原样转发给宿主(队列连接,顺序与生成顺序一致)
    connect(m_worker, &AiWorker::writeBegin, this, &AiChatDock::writeBegin);
    connect(m_worker, &AiWorker::writeChunk, this, &AiChatDock::writeChunk);
    connect(m_worker, &AiWorker::writeRepair, this, &AiChatDock::writeRepair);
    connect(m_worker, &AiWorker::writeSegment, this, &AiChatDock::writeSegment);
    connect(m_worker, &AiWorker::writeTurnStart, this, &AiChatDock::writeTurnStart);
    connect(m_worker, &AiWorker::writeFinish, this, &AiChatDock::writeFinish);

    // 重新生成:删除该 AI 行及后续,按"第 N 条用户消息"重跑该轮。
    // UI 行号与 worker 历史是两个序列(思考行/Notice 行/工具结果消息),
    // 拿 UI 行号当历史下标会造成截断偏移、孤立 tool_use(下一轮请求
    // 直接 400)、附件丢失。这里数"该气泡是第几次提问",由 worker 按
    // fromUser 标记定位原始消息 —— 原始文本与图片附件都在保留的消息里
    connect(m_chat, &ChatWebView::regenerateRequested, this,
            [this](int row) {
        if (m_busy || !m_hasProvider)
            return;
        // 找该行之前最近的 User 行
        int userRow = -1;
        for (int i = row - 1; i >= 0; --i) {
            const ChatMsg *m = m_msgs->msgAt(i);
            if (m && m->kind == ChatMsg::User) {
                userRow = i;
                break;
            }
        }
        if (userRow < 0)
            return;
        // 该用户气泡是第几次提问(UI 的 User 行与 dispatch 一一对应)
        int ordinal = 0;
        for (int i = 0; i < userRow; ++i) {
            const ChatMsg *m = m_msgs->msgAt(i);
            if (m && m->kind == ChatMsg::User) ++ordinal;
        }
        // 前置校验:UI 的 User 行数可能多于历史里的 fromUser 消息数
        // (被拒绝的轮次 —— Key 为空/立刻点停止 —— 不压 user 消息)。
        // 落空时不要先删 UI 行,否则回答被删且重生成不出来
        int fromUserCount = 0;
        for (const ChatMessage &hm : m_history)
            if (hm.fromUser) ++fromUserCount;
        if (ordinal >= fromUserCount) {
            m_msgs->append(ChatMsg::Notice,
                tr("这条消息不在当前会话历史中(可能是被拒绝的请求),无法重新生成。"),
                QStringLiteral("muted"));
            return;
        }
        // 模型里删掉 userRow 之后的行(含 AI 回复)
        m_msgs->removeFrom(userRow + 1);
        scrollBottom();
        m_dispatchImages.clear();
        m_dispatchMode = m_writeMode;
        m_dispatchEffort = m_thinkEffort;
        QPointer<AiWorker> worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker, ordinal]() {
            if (worker) worker->setRegenFromUser(ordinal);
        }, Qt::QueuedConnection);
        // 空 text:run() 走重生成分支(不压新 user 消息,不重发显示文本)
        dispatch(QString());
    });

    // 思考滚动行:正文出现后冻结为"思考 Ns"
    connect(m_worker, &AiWorker::thinkingDelta, this, [this](const QString &text) {
        if (m_assistRow >= 0)
            return; // 正文已在输出,思考行冻结
        if (m_thinkRow < 0)
            m_thinkRow = m_msgs->append(ChatMsg::Thinking, QString());
        ChatMsg *m = m_msgs->msgAt(m_thinkRow);
        if (!m)
            return;
        if (!m_thinkElapsed.isValid())
            m_thinkElapsed.start();
        // 完整思维链留档(fullText),text 只保留尾句用于单行显示
        m->fullText += text;
        m->text = m->fullText.size() > 160 ? m->fullText.right(140) : m->fullText;
        m->expandable = !m->fullText.trimmed().isEmpty();
        m_msgs->touch(m_thinkRow); // meta(思考中 Ns ⠹)由动效计时器渲染
        scrollBottom();
    });

    // 流式正文:气泡按原文追加,轮末 finalize 成 Markdown
    connect(m_worker, &AiWorker::textDelta, this, [this](const QString &text) {
        if (m_assistRow < 0) {
            if (m_thinkRow >= 0) {
                if (m_thinkElapsed.isValid()) {
                    // 确有思考:冻结为"思考 Ns"(chat.js 会把它合并进回答顶部)
                    if (ChatMsg *t = m_msgs->msgAt(m_thinkRow)) {
                        t->meta = tr("思考 %1").arg(fmtSeconds(m_thinkElapsed.elapsed()));
                        m_msgs->touch(m_thinkRow);
                    }
                } else if (m_thinkRow == m_msgs->rowCount() - 1) {
                    // 非思考模型且思考行仍是末行:直接删掉,否则每条回复
                    // 顶部挂一张空的"💭 思考 0ms"折叠卡
                    m_msgs->removeFrom(m_thinkRow);
                } else {
                    // 思考行之后已插入 Notice(Insert 确认/导出提示等):
                    // removeFrom 是尾部截断,会连 Notice 一起删。保留该行,
                    // 恢复旧式的"💭 思考 0ms"占位(此场景罕见,可接受)——
                    // 不能依赖轮末收尾:m_thinkRow 已置 -1,收尾兜不住
                    if (ChatMsg *t = m_msgs->msgAt(m_thinkRow)) {
                        t->meta = tr("思考 0ms");
                        m_msgs->touch(m_thinkRow);
                    }
                }
                m_thinkRow = -1;
            }
            m_assistRow = m_msgs->append(ChatMsg::Assistant, QString());
            m_msgs->msgAt(m_assistRow)->preferLatex=m_turnPreferLatex;
        }
        m_anyText = true;
        if (ChatMsg *m = m_msgs->msgAt(m_assistRow)) {
            m->text += text;
            m_msgs->touch(m_assistRow);
        }
        scrollBottom();
    });

    // 本轮统计:思考用时/速度/token(气泡下的小字)
    connect(m_worker, &AiWorker::turnStats, this,
            [this](qint64 thinkMs, double tps, qint64 outTok, qint64 inTok) {
        QString meta;
        if (thinkMs > 0)
            meta += tr("思考 %1").arg(fmtSeconds(thinkMs));
        if (tps > 0)
            meta += (meta.isEmpty() ? QString() : tr(" · ")) + tr("%1 tok/s").arg(tps, 0, 'f', 1);
        if (outTok > 0)
            meta += (meta.isEmpty() ? QString() : tr(" · ")) + tr("输出 %1").arg(outTok);
        if (inTok > 0)
            meta += (meta.isEmpty() ? QString() : tr(" · ")) + tr("上下文 %1").arg(inTok);
        if (meta.isEmpty())
            return;
        if (m_assistRow >= 0) {
            if (ChatMsg *m = m_msgs->msgAt(m_assistRow)) {
                m->meta = meta;
                m_msgs->touch(m_assistRow);
            }
        } else if (m_thinkRow >= 0) {
            if (ChatMsg *m = m_msgs->msgAt(m_thinkRow)) {
                m->meta = meta;
                m_msgs->touch(m_thinkRow);
            }
        }
    });

    // 轮末:气泡重渲染为 Markdown
    connect(m_worker, &AiWorker::turnRendered, this, [this](const QString &full) {
        if(m_assistRow<0 && !full.isEmpty()) {
            m_assistRow=m_msgs->append(ChatMsg::Assistant,QString());
            m_msgs->msgAt(m_assistRow)->preferLatex=m_turnPreferLatex;
        }
        if (m_assistRow >= 0) {
            if (ChatMsg *m = m_msgs->msgAt(m_assistRow)) {
                m->text = full;
                m->finalized = true;
                m_anyText=!full.isEmpty();
                m_msgs->touch(m_assistRow);
            }
        }
        scrollBottom();
    });

    connect(m_worker, &AiWorker::turnFinished, this, [this](const QString &error) {
        // 没等到任何输出就把等待行收尾(错误详情由下方通知行显示)
if (m_thinkRow >= 0) {
                if (ChatMsg *t = m_msgs->msgAt(m_thinkRow)) {
                    t->meta = tr("·");
                    t->role = error.isEmpty() ? QString() : QStringLiteral("error");
                    m_msgs->touch(m_thinkRow);
                }
                m_thinkRow = -1;
            }
        if (error == QLatin1String("已中断")) {
            m_msgs->append(ChatMsg::Notice, tr("⏹ 已停止(可继续输入新指令)"),
                           QStringLiteral("muted"));
        } else if (!error.isEmpty()) {
            m_msgs->append(ChatMsg::Notice, error, QStringLiteral("error"));
        } else if (!m_anyText && m_assistRow < 0) {
            // 模型只调了 Insert、没给正文说明:告诉用户内容已经写进文档,
            // 别显示成"啥都没有/没有回复"
            if (m_wroteDoc)
                m_msgs->append(ChatMsg::Notice, tr("✍ 内容已写入文档"), QStringLiteral("ok"));
            else
                m_msgs->append(ChatMsg::Notice, tr("(本轮没有文字回复)"), QStringLiteral("muted"));
        }
        scrollBottom();
    });

    connect(m_worker, &AiWorker::busyChanged, this, [this](bool busy) {
        m_busy = busy;
        m_chat->setBusy(busy);
        updateWindowIdentity();
        if (busy) {
            pushChrome();
            m_anyText = false;
            m_wroteDoc = false;
            m_assistRow = -1;
            m_thinkRow = -1;
            m_waitSecs = 0;
            m_animFrame = 0;
            m_thinkElapsed.invalidate();
            // 立刻给出等待反馈,动效计时器接管后续渲染
            m_thinkRow = m_msgs->append(ChatMsg::Thinking, QString());
            if (ChatMsg *m = m_msgs->msgAt(m_thinkRow))
                m->meta = tr("连接中");
            m_animTimer->start();
            if (m_busySaveTimer) m_busySaveTimer->start();
        } else {
            m_animTimer->stop();
            if (m_busySaveTimer) m_busySaveTimer->stop();
            saveSession(); // 轮末落盘:重启可恢复本次对话
            pushChrome();
        }
    });

    // ★ 关键:启动工作线程的事件循环 —— 丢掉它 run() 永远不会执行(黑盒根因,勿删!)
    m_thread->start();
}

void AiChatDock::onAnimTick()
{
    ++m_animFrame;


    // 等待/思考行:转圈 + 秒数(每 8 帧约 1s 刷新一次秒数)
    if (m_busy && m_thinkRow >= 0 && m_assistRow < 0) {
        if (ChatMsg *m = m_msgs->msgAt(m_thinkRow)) {
            if (!m_thinkElapsed.isValid()) {
                m_waitSecs = m_animFrame * 120 / 1000;
                m->meta = tr("连接中 %1s").arg(m_waitSecs);
            } else {
                const qint64 sec = m_thinkElapsed.elapsed() / 1000;
                m->meta = tr("思考中 %1s").arg(sec);
            }
            m_msgs->touch(m_thinkRow);
        }
    }


}

void AiChatDock::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    emit visibilityChanged(true);
    m_chat->focusInput();
    scrollBottom(); // 会话恢复后再打开:直接滚到最新消息
}

void AiChatDock::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    AppSettings().setValue(QStringLiteral("aiGeometry"), saveGeometry());
    emit visibilityChanged(false);
}

// 浅色/深色切换:QSS + 调色板全量换,持久化,立即重绘
void AiChatDock::toggleTheme()
{
    // 会话内临时切换(不持久化):面板始终以主窗口主题为准,
    // 主窗口下次切主题时由 followHostTheme 重新对齐
    applyLightTheme(!m_lightTheme);
}

// 主窗口主题切换时让 AI 面板跟随(此前只在面板构造时读一次主题,
// 之后主窗口切夜间/浅色,AI 面板永远停在旧主题)
void AiChatDock::followHostTheme(bool light)
{
    if (m_lightTheme == light)
        return;
    applyLightTheme(light);
    updateWindowIdentity();   // 深/浅主题使用不同的 logo 变体
}

void AiChatDock::setMathMode(const QString &mode)
{
    if (m_chat) m_chat->setMathMode(mode);
}

void AiChatDock::applyLightTheme(bool light)
{
    m_lightTheme = light;
    setStyleSheet(chatQss(m_lightTheme));
    m_chat->setLightTheme(m_lightTheme);
    // AI 是无父独立窗口:标题栏也要跟随主题(夜间模式标题栏变深色)
    using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    static auto setAttribute = dwm ? reinterpret_cast<SetAttribute>(
        GetProcAddress(dwm, "DwmSetWindowAttribute")) : nullptr;
    if (setAttribute) {
        if (const HWND hwnd = reinterpret_cast<HWND>(winId())) {
            const BOOL useDark = light ? FALSE : TRUE;
            setAttribute(hwnd, 20, &useDark, sizeof(useDark));
        }
    }
}

// ---------------------------------------------------------------------------
// 展示数据下发(chrome):顶栏/药丸/附件条的全部状态
// ---------------------------------------------------------------------------

QJsonArray AiChatDock::attachJson() const
{
    QJsonArray arr;
    for (const AiAttach &a : m_images) {
        // 小缩略图随 chrome 下发,页面免解码原始大图
        QString thumb;
        QByteArray data = QByteArray::fromBase64(a.base64.toLatin1());
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const QSize size = reader.size();
        if (size.isValid() && qint64(size.width()) * size.height() <= 40000000) {
            reader.setScaledSize(size.scaled(68, 68, Qt::KeepAspectRatio));
            QImage img = reader.read();
            if (!img.isNull()) {
                QByteArray png;
                QBuffer pngBuf(&png);
                pngBuf.open(QIODevice::WriteOnly);
                if (img.save(&pngBuf, "PNG"))
                    thumb = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
            }
        }
        arr.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("image")},
                               {QStringLiteral("name"), a.name}, {QStringLiteral("thumb"), thumb}});
    }
    for (const auto &tf : m_textFiles)
        arr.append(QJsonObject{{QStringLiteral("kind"), QStringLiteral("text")},
                               {QStringLiteral("name"), tf.first}});
    return arr;
}

void AiChatDock::pushChrome()
{
    if (!m_chat)
        return;
    auto badgeFor = [](const AiModelCfg &m) {
        QStringList out;
        if (m.inImage)
            out << QObject::tr("视觉");
        if (m.contextWindow >= 1000) {   // <1000 的无意义数值不画徽章
            if (m.contextWindow >= 1000000) {
                // 100 万 = 1M;每超 25 万进一档(1.25M/1.5M/1.75M/…)
                const int quarter = m.contextWindow / 250000;
                const double ratio = quarter / 4.0;
                const QString text = quarter % 4 == 0 ? QString::number(quarter / 4)
                                   : quarter % 2 == 0 ? QString::number(ratio, 'f', 1)
                                   : QString::number(ratio, 'f', 2);
                out << text + QStringLiteral("M");
            } else if (m.contextWindow >= 999500) {
                out << QStringLiteral("1M");              // 差一点到 100 万:进到 1M
            } else if (m.contextWindow % 1024 == 0) {
                out << QStringLiteral("%1k").arg(m.contextWindow / 1024);
            } else if (m.contextWindow >= 100000) {   // 400000 → 400k
                out << QStringLiteral("%1k").arg(qRound(m.contextWindow / 1000.0));
            } else {
                out << QString::number(m.contextWindow);
            }
        }
        return out;
    };
    QJsonArray providers;
    QString curLogo, curLogoDark;   // 当前供应商 logo(消息头像用)
    QString curLogoKey;             // 品牌 key(页面判断纯黑底用)
    if (m_listProviders) {
        for (const AiProvider &p : m_listProviders()) {
            QJsonArray models;
            QStringList modelIds;
            for (const AiModelCfg &m : p.models) {
                if (!m.enabled)
                    continue;
                modelIds << m.id;
                models.append(QJsonObject{{QStringLiteral("id"), m.id},
                                           {QStringLiteral("badges"),
                                            QJsonArray::fromStringList(badgeFor(m))}});
            }
            if (models.isEmpty())
                continue;
            // 行 logo = 第一个启用模型自己的品牌(默认用第一个模型的);
            // 识别不到 → 供应商级 key(按名字+全部模型 id 识别)
            const QString key = ProviderLogos::keyFor(p.name, modelIds);
            QString rowKey;
            for (const AiModelCfg &m : p.models) {
                if (!m.enabled) continue;
                rowKey = ProviderLogos::keyForModel(m.id);
                if (!rowKey.isEmpty()) break;
            }
            if (rowKey.isEmpty()) rowKey = key;
            QString logo = ProviderLogos::file(rowKey, false);
            QString logoDark = ProviderLogos::file(rowKey, true);
            // openai:白结抠底文件 + 页面黑圆角垫(深底方块在 20px 下糊成一团)
            if (rowKey == QLatin1String("openai")
                && QFileInfo::exists(ProviderLogos::dir() + QLatin1Char('/')
                                     + QStringLiteral("openai-knock.png"))) {
                logo = logoDark = QStringLiteral("openai-knock.png");
            }
            providers.append(QJsonObject{{QStringLiteral("name"), p.name},
                                         {QStringLiteral("models"), models},
                                         {QStringLiteral("logo"), logo},
                                         {QStringLiteral("logoDark"), logoDark},
                                         {QStringLiteral("key"), key}});
            if (p.name.compare(m_curProvider, Qt::CaseInsensitive) == 0) {
                // 药丸/头像 = 当前选用模型自己的品牌(识别不到 → 行 logo)。
                // 用自带底的原始文件:透明抠底版在浅色药丸上会看不见
                QString curKey = ProviderLogos::keyForModel(m_curModelId);
                if (curKey.isEmpty()) curKey = rowKey;
                curLogo = ProviderLogos::file(curKey, false);
                curLogoDark = ProviderLogos::file(curKey, true);
                curLogoKey = curKey;
            }
        }
    }
    QStringList curBadges;
    if (m_hasProvider && m_listProviders) {
        const QList<AiProvider> plainList = m_listProviders();
        for (const AiProvider &p : plainList) {
            if (p.name.compare(m_curProvider, Qt::CaseInsensitive) != 0)
                continue;
            for (const AiModelCfg &m : p.models) {
                if (m.enabled && m.id == m_curModelId) {
                    curBadges = badgeFor(m);
                    break;
                }
            }
            break;
        }
    }
    const QJsonObject chrome{
        {QStringLiteral("providers"), providers},
        {QStringLiteral("logo"), curLogo},
        {QStringLiteral("logoDark"), curLogoDark},
        {QStringLiteral("logoKey"), curLogoKey},
        {QStringLiteral("curProvider"), m_curProvider},
        {QStringLiteral("curModel"), m_curModelId},
        {QStringLiteral("hasProvider"), m_hasProvider},
        {QStringLiteral("writeMode"), m_writeMode},
        {QStringLiteral("thinkLevels"), QJsonArray::fromStringList(m_thinkLevels)},
        {QStringLiteral("effort"), m_thinkEffort},
        {QStringLiteral("attach"), attachJson()},
        {QStringLiteral("busy"), m_busy},
        {QStringLiteral("curBadges"), QJsonArray::fromStringList(curBadges)},
        {QStringLiteral("modelText"), m_modelText}};
    m_chat->setChromeData(chrome);
}

// ---------------------------------------------------------------------------
// 附件
// ---------------------------------------------------------------------------

void AiChatDock::attachImages(const QList<QPair<QString, QByteArray>> &files)
{
    qsizetype totalBytes = 0;
    for (const auto &image : m_images) totalBytes += image.base64.size();
    for (const auto &f : files) {
        const qsizetype encodedSize = ((f.second.size() + 2) / 3) * 4;
        if (f.second.isEmpty() || f.second.size() > 8 * 1024 * 1024 || m_images.size() >= 8
            || totalBytes + encodedSize > 24 * 1024 * 1024) {
            m_msgs->append(ChatMsg::Notice, tr("附件过大或过多：单张最多 8 MB，最多 8 张，总数据最多 24 MB。"), QStringLiteral("error"));
            continue;
        }
        AiAttach a;
        a.name = f.first;
        a.mime = QStringLiteral("image/png");
        // 按魔数识别真实类型(jpg/webp/gif 上传时 MIME 不能标错)
        const QByteArray &d = f.second;
        if (d.startsWith("\x89PNG"))
            a.mime = QStringLiteral("image/png");
        else if (d.startsWith("\xff\xd8\xff"))
            a.mime = QStringLiteral("image/jpeg");
        else if (d.startsWith("GIF8"))
            a.mime = QStringLiteral("image/gif");
        else if (d.startsWith("RIFF") && d.size() > 12 && d.mid(8, 4) == "WEBP")
            a.mime = QStringLiteral("image/webp");
        else if (d.startsWith("BM"))
            a.mime = QStringLiteral("image/bmp");
        a.base64 = QString::fromLatin1(d.toBase64());
        totalBytes += a.base64.size();
        m_images.append(a);
    }
    pushChrome();
    scrollBottom();
}

void AiChatDock::attachTextFile(const QString &name, const QString &content)
{
    if (m_textFiles.size() >= 16) {
        m_msgs->append(ChatMsg::Notice, tr("文本附件最多 16 个。"), QStringLiteral("error")); return;
    }
    m_textFiles.append({ name, content });
    pushChrome();
}


void AiChatDock::clearAttachments()
{
    m_images.clear();
    m_textFiles.clear();
    pushChrome();
}

// ---------------------------------------------------------------------------
// 基础流程
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// 会话持久化(MSWriteData/ai-session.json):重启恢复对话与模型上下文
// ---------------------------------------------------------------------------

QString AiChatDock::sessionFilePath()
{
    return AppData::rootDir() + QStringLiteral("/ai-session.json");
}

void AiChatDock::saveSession()
{
    QJsonArray rows;
    for (int i = 0; i < m_msgs->rowCount(); ++i) {
        const ChatMsg *m = m_msgs->msgAt(i);
        if (!m || m->kind == ChatMsg::Thinking) // 思考行是过程态,不存
            continue;
        QJsonArray imgs;
        for (const AiAttach &a : m->images)
            imgs.append(QJsonObject{{QStringLiteral("n"), a.name},
                                    {QStringLiteral("mime"), a.mime},
                                    {QStringLiteral("b64"), a.base64}});
        rows.append(QJsonObject{
            { QStringLiteral("k"), int(m->kind) },
            { QStringLiteral("t"), m->text },
            { QStringLiteral("c"), m->role },
            { QStringLiteral("m"), m->meta },
            { QStringLiteral("hero"), m->hero },
            { QStringLiteral("fin"), m->finalized },
            { QStringLiteral("preferLatex"), m->preferLatex },
            { QStringLiteral("imgs"), imgs },
        });
    }
    QJsonArray hist;
    const QVector<ChatMessage> h = m_history;
    for (const ChatMessage &mm : h) {
        QJsonObject o{
            { QStringLiteral("role"), mm.role },
            { QStringLiteral("text"), mm.text },
            { QStringLiteral("cid"), mm.toolCallId },
            { QStringLiteral("tn"), mm.toolName },
            { QStringLiteral("fu"), mm.fromUser },   // 重新生成按它定位截断点
        };
        QJsonArray tcs;
        for (const ToolCall &tc : mm.toolCalls) {
            tcs.append(QJsonObject{
                { QStringLiteral("id"), tc.id },
                { QStringLiteral("name"), tc.name },
                { QStringLiteral("input"), tc.input },
                { QStringLiteral("thoughtSignature"), tc.thoughtSignature },
            });
        }
        o.insert(QStringLiteral("toolCalls"), tcs);
        QJsonArray himgs;
        for (const AiAttach &a : mm.images)
            himgs.append(QJsonObject{{QStringLiteral("n"), a.name},
                                     {QStringLiteral("mime"), a.mime},
                                     {QStringLiteral("b64"), a.base64}});
        o.insert(QStringLiteral("imgs"), himgs);
        hist.append(o);
    }
    const QString path = sessionFilePath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        qWarning() << "Mswrite: cannot create AI session directory";
        return;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        qWarning() << "Mswrite: cannot open AI session" << f.errorString();
        return;
    }
    const QByteArray data = QJsonDocument(QJsonObject{
        { QStringLiteral("version"), 1 },
        { QStringLiteral("rows"), rows },
        { QStringLiteral("history"), hist },
    }).toJson(QJsonDocument::Compact);
    if (data.size() > 64 * 1024 * 1024) {
        qWarning() << "Mswrite: AI session exceeds 64 MB; previous saved session kept";
        return;
    }
    if (f.write(data) != data.size() || !f.commit())
        qWarning() << "Mswrite: cannot save AI session" << f.errorString();
}

bool AiChatDock::loadSession()
{
    QFile f(sessionFilePath());
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return false;
    QByteArray data;
    if (!FileService::readBytes(sessionFilePath(), 64 * 1024 * 1024, &data)) return false;
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    const QJsonArray rows = root.value(QStringLiteral("rows")).toArray();
    if (rows.isEmpty())
        return false;
    for (const QJsonValue &v : rows) {
        const QJsonObject o = v.toObject();
        const int k = o.value(QStringLiteral("k")).toInt();
        if (k < int(ChatMsg::User) || k > int(ChatMsg::Notice))
            continue;
        const int row = m_msgs->append(static_cast<ChatMsg::Kind>(k),
                                       o.value(QStringLiteral("t")).toString(),
                                       o.value(QStringLiteral("c")).toString());
        if (ChatMsg *m = m_msgs->msgAt(row)) {
            m->meta = o.value(QStringLiteral("m")).toString();
            m->hero = o.value(QStringLiteral("hero")).toBool();
            m->finalized = o.value(QStringLiteral("fin")).toBool();
            m->preferLatex = o.value(QStringLiteral("preferLatex")).toBool();
            const QJsonArray imgs = o.value(QStringLiteral("imgs")).toArray();
            for (const QJsonValue &iv : imgs) {
                const QJsonObject io = iv.toObject();
                m->images.append({io.value(QStringLiteral("n")).toString(),
                                  io.value(QStringLiteral("mime")).toString(),
                                  io.value(QStringLiteral("b64")).toString()});
            }
        }
    }
    QVector<ChatMessage> hist;
    const QJsonArray hs = root.value(QStringLiteral("history")).toArray();
    for (const QJsonValue &v : hs) {
        const QJsonObject o = v.toObject();
        ChatMessage m;
        m.role = o.value(QStringLiteral("role")).toString();
        m.text = o.value(QStringLiteral("text")).toString();
        m.toolCallId = o.value(QStringLiteral("cid")).toString();
        m.toolName = o.value(QStringLiteral("tn")).toString();
        // 旧版会话文件没有 fu 字段:按"用户消息且非 ReadDocument 页图消息"
        // 推断,保证老会话的重新生成也能定位
        m.fromUser = o.contains(QStringLiteral("fu"))
            ? o.value(QStringLiteral("fu")).toBool()
            : (m.role == QLatin1String("user")
               && !m.text.startsWith(QStringLiteral("Requested ReadDocument page images")));
        const QJsonArray tcs = o.value(QStringLiteral("toolCalls")).toArray();
        for (const QJsonValue &tv : tcs) {
            const QJsonObject to = tv.toObject();
            ToolCall tc;
            tc.id = to.value(QStringLiteral("id")).toString();
            tc.name = to.value(QStringLiteral("name")).toString();
            tc.input = to.value(QStringLiteral("input")).toObject();
            tc.thoughtSignature = to.value(QStringLiteral("thoughtSignature")).toString();
            m.toolCalls.push_back(tc);
        }
        const QJsonArray himgs = o.value(QStringLiteral("imgs")).toArray();
        for (const QJsonValue &iv : himgs) {
            const QJsonObject io = iv.toObject();
            m.images.append({io.value(QStringLiteral("n")).toString(),
                             io.value(QStringLiteral("mime")).toString(),
                             io.value(QStringLiteral("b64")).toString()});
        }
        hist.push_back(m);
    }
    // 模型上下文回填到工作线程(排队执行,天然串行)
    // 【防御】lambda 在 worker 线程执行:捕获 worker 本身而非 this,
    // 析构期间 wait() 阻塞 GUI 时不会解引用已析构的 this(UAF)。
    QPointer<AiWorker> worker = m_worker;
    QMetaObject::invokeMethod(m_worker, [worker, hist]() {
        if (worker)
            worker->restoreHistory(hist);
    }, Qt::QueuedConnection);
    return true;
}

void AiChatDock::updateWindowIdentity()
{
    // 标题:AI助手-<模型名>(去掉 [1M]/[128k] 后缀);图标 = 该模型品牌 logo
    QString model = m_curModelId;
    const int bracket = model.lastIndexOf(QLatin1Char('['));
    if (bracket > 0 && model.indexOf(QLatin1Char(']'), bracket) > bracket)
        model.truncate(bracket);   // 去掉 [1M]/[128k] 这类上下文后缀
    const QString base = model.trimmed().isEmpty() ? tr("AI助手")
                                                   : tr("AI助手-%1").arg(model.trimmed());
    setWindowTitle(m_busy ? tr("%1 · 生成中…").arg(base) : base);
    QIcon icon(QStringLiteral(":/logo.ico"));
    if (!m_curModelId.isEmpty()) {
        const QString key = ProviderLogos::keyForModel(m_curModelId);
        const QString name = ProviderLogos::file(key, !m_lightTheme);
        if (!name.isEmpty()) {
            const QPixmap pm(ProviderLogos::dir() + QLatin1Char('/') + name);
            if (!pm.isNull())
                icon = QIcon(pm);
        }
    }
    setWindowIcon(icon);
}

void AiChatDock::applyProvider(const AiProvider &p)
{
    const QString modelId = p.effectiveModelId();
    m_hasProvider = p.protocol != Protocol::Unsupported && !p.apiKey.trimmed().isEmpty()
                    && !p.baseUrl.trimmed().isEmpty() && !modelId.trimmed().isEmpty();
    m_modelText = QStringLiteral("%1 · %2").arg(p.name, modelId);
    m_curProvider = p.name;
    m_curModelId = modelId;
    // 思考档位:保留当前选择;档位不在新模型列表则回退到最高档
    m_thinkLevels = p.effectiveThinkLevels();
    if (!m_thinkEffort.isEmpty() && !m_thinkLevels.contains(m_thinkEffort))
        m_thinkEffort = m_thinkLevels.isEmpty() ? QString() : m_thinkLevels.last();

    AiLlmConfig cfg;
    cfg.apiKey = p.apiKey;
    cfg.baseUrl = p.baseUrl;
    cfg.model = modelId;
    cfg.protocol = p.protocol;
    cfg.maxTokens = p.effectiveMaxTokens(); // 0 = 默认 (LlmCodec 落 1000448)
    // 【防御】同上：捕获 worker 本身，避免析构时 UAF。
    QPointer<AiWorker> worker = m_worker;
    QMetaObject::invokeMethod(m_worker, [worker, cfg]() {
        if (worker)
            worker->applyConfig(cfg);
    }, Qt::QueuedConnection);
    updateWindowIdentity();
    pushChrome();
}

void AiChatDock::setNoProvider()
{
    m_hasProvider = false;
    m_modelText.clear();
    m_curProvider.clear();
    m_curModelId.clear();
    updateWindowIdentity();
    pushChrome();
}

void AiChatDock::clearConversation()
{
    if (m_busy) {
        m_msgs->append(ChatMsg::Notice, tr("请先停止当前生成，再创建新对话。"), QStringLiteral("muted"));
        scrollBottom();
        return;
    }
    QPointer<AiWorker> worker = m_worker;
    QMetaObject::invokeMethod(m_worker, [worker]() {
        if (worker) worker->clearHistory();
    }, Qt::QueuedConnection);
    m_msgs->clearAll();
    m_assistRow = -1;
    m_thinkRow = -1;
    m_anyText = false;
    m_wroteDoc = false;
    m_history.clear();
    QFile::remove(sessionFilePath()); // 新对话:上次会话作废
    // 模型清空 → modelReset → 自动回到欢迎卡片页
    scrollBottom();
}

QString AiChatDock::insertAtCursor(const QString &text)
{
    if (m_writeMode == 0) return QStringLiteral("错误:写入已关闭，已跳过本次写入");
    QString result;
    if (m_insert)
        result = m_insert(m_activeDocumentId,text);
    else
        result = QStringLiteral("错误:当前没有打开的文档");
    if (result.startsWith(QLatin1String("错误"))) {
        m_msgs->append(ChatMsg::Notice, result, QStringLiteral("error"));
    } else {
        m_wroteDoc = true;
        // 从结果里取字数("Inserted N characters at the caret.")
        static const QRegularExpression re(QStringLiteral("([0-9]+)"));
        const auto m_ = re.match(result);
        const QString n = m_.hasMatch() ? m_.captured(1) : QString();
        m_msgs->append(ChatMsg::Notice,
                       n.isEmpty() ? tr("✍ 已写入文档")
                                   : tr("✍ 已写入文档(%1 字)").arg(n),
                       QStringLiteral("ok"));
    }
    scrollBottom();
    return result;
}

void AiChatDock::submitText(const QString &text)
{
    if (m_busy)
        return;
    // 防呆护栏:工作线程没起来绝不允许静默吞掉消息
    if (!m_thread->isRunning()) {
        qWarning() << "Mswrite: AI 工作线程未运行,消息被拒";
        m_msgs->append(ChatMsg::Notice,
                       tr("内部错误:AI 工作线程未运行。关闭本窗口再按 F9 重开即可恢复。"),
                       QStringLiteral("error"));
        scrollBottom();
        return;
    }
    const bool hasAttach = !m_images.isEmpty() || !m_textFiles.isEmpty();
    if (text.isEmpty() && !hasAttach)
        return;
    if (!m_hasProvider) {
        m_msgs->append(ChatMsg::Notice, tr("没有连接服务器：请先在「模型设置」中配置 API Key、地址和模型。"),
                       QStringLiteral("error"));
        scrollBottom();
        return;
    }

    // 发给模型:正文 + 文本附件内容
    QString full = text;
    QStringList textNames;
    for (const auto &tf : m_textFiles) {
        full += QStringLiteral("\n\n[file: %1]\n%2").arg(tf.first, tf.second);
        textNames << tf.first;
    }

    // 面板显示:图片本体直接进气泡(不再写"📎 截图"),文本附件才列清单
    QString display = text;
    if (!textNames.isEmpty())
        display += QStringLiteral("\n📎 ") + textNames.join(QStringLiteral("、"));

    const QVector<AiAttach> images = m_images;
    const int urow = m_msgs->append(ChatMsg::User, display);
    if (ChatMsg *um = m_msgs->msgAt(urow))
        um->images = images;
    m_chat->scrollToBottom(true);

    const int mode = m_writeMode;
    const QString effort = m_thinkEffort;
    clearAttachments();

    // 捕获进 dispatch 链
    m_dispatchImages = images;
    m_dispatchMode = mode;
    m_dispatchEffort = effort;
    dispatch(full);
}

void AiChatDock::stop()
{
    if (m_busy && m_worker) m_worker->cancelTurn();
    // 不再预发"正在停止"行:worker 会很快回 turnFinished("已中断"),
    // 两行提示是噪音;发送按钮变红 ■ 本身已是状态反馈
}

void AiChatDock::dispatch(const QString &userText)
{
    m_turnPreferLatex=AppSettings().value(QStringLiteral("mathMode")).toString() == QLatin1String("markdown")
        && AppSettings().value(QStringLiteral("preferLatex"),false).toBool();
    const QJsonObject context=m_contextProvider ? m_contextProvider() : QJsonObject();
    m_activeDocumentId=context.value(QStringLiteral("id")).toString();
    const int mode=context.value(QStringLiteral("kind")).toString()==QLatin1String("pdf") ? 0 : m_dispatchMode;
    // Set the guard before queuing the worker; rapid clicks cannot start two turns.
    m_busy=true;
    m_worker->prepareTurn();
    // 流式写入开关(AI 设置里可关):默认开启,模型边生成边把内容写进文档
    const bool streamWrites = AppSettings().value(QStringLiteral("aiStreamWrite"), true).toBool();
    emit runRequested(userText,QString::fromUtf8(QJsonDocument(context).toJson(QJsonDocument::Compact)),
                      mode,m_dispatchEffort,m_dispatchImages,streamWrites);
    m_dispatchImages.clear();
}

void AiChatDock::readDocument(const QJsonObject &request, std::function<void(AiDocumentResult)> done)
{
    if(m_docReader) m_docReader(request,std::move(done));
    else done({QStringLiteral("Error: no active document"),{}});
}

void AiChatDock::requestSelection(const QString &text,const QString &name,int page,bool translate)
{
    show(); raise(); activateWindow();
    if(text.trimmed().isEmpty()) return;
    const QString prompt=(translate ? tr("请将以下选区完整翻译成中文，保留公式、引用和段落结构。")
                                    : tr("请分析以下选区的核心观点、术语、推理依据及局限，必要时读取上下文。"))
        +tr("\n来源：%1，第 %2 页\n\n<selection>\n%3\n</selection>").arg(name).arg(page+1).arg(text);
    if(!m_hasProvider) {
        m_msgs->append(ChatMsg::Notice,tr("没有连接服务器：请先在「模型设置」中配置 API Key、地址和模型。"),QStringLiteral("error"));
        return;
    }
    if(m_busy) {
        m_msgs->append(ChatMsg::Notice,tr("当前回答仍在生成，请结束后再执行选区操作。"),QStringLiteral("muted"));
        return;
    }
    m_msgs->append(ChatMsg::User,prompt);
    m_dispatchMode=0; m_dispatchEffort=m_thinkEffort; m_dispatchImages.clear();
    dispatch(prompt);
    m_chat->scrollToBottom(true);
}

void AiChatDock::scrollBottom()
{
    m_chat->scrollToBottom();
}
