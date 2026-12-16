#pragma once
// ai/AiChatDock.h — 独立 AI 对话窗口(与主窗口解绑:主窗口最小化不影响它)。
// v20 起界面全部由 WebView 承担(chat.html/css/js 玻璃拟态):顶栏/欢迎页/
// 消息流/药丸栏/输入区都是网页;本类只保留数据与逻辑——供应商/模型切换、
// 写入模式、思考档位、附件、会话持久化,经 chrome 载荷下发、消息协议回传。

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <functional>

#include "ai/AiProviders.h"
#include "ai/Types.h"

class ChatWebView;
class QThread;
class AiWorker;
class ChatModel;

class AiChatDock : public QWidget {
    Q_OBJECT
public:
    using ContextProvider = std::function<QJsonObject()>;
    using DocumentReader = std::function<void(const QJsonObject &, std::function<void(AiDocumentResult)>)>;
    // 把 text 插入当前文档光标处,返回给模型的工具结果文本
    using InsertHandler = std::function<QString(const QString &, const QString &)>;

    // 无父窗口:独立于主窗口(主窗口最小化/切后台都不影响 AI 使用)
    explicit AiChatDock(QWidget *parent = nullptr);
    ~AiChatDock() override;

    void setDocumentReader(DocumentReader r) { m_docReader = std::move(r); }
    void setContextProvider(ContextProvider p) { m_contextProvider=std::move(p); }
    void setInsertHandler(InsertHandler h) { m_insert = std::move(h); }
    // 模型切换(一个网址多模型):列出全部供应商,切换 (供应商, 模型) 由宿主落库
    using ModelSwitchHandler = std::function<void(const QString &providerName, const QString &modelId)>;
    using ProviderListProvider = std::function<QVector<AiProvider>()>;
    void setModelSwitch(ModelSwitchHandler sw, ProviderListProvider list) {
        m_modelSwitch = std::move(sw); m_listProviders = std::move(list);
    }
    void readDocument(const QJsonObject &request, std::function<void(AiDocumentResult)> done);
    void requestSelection(const QString &text, const QString &name, int page, bool translate);
    // 排障:自动化复现用,等价于网页输入框发送(仅环境变量开关驱动)
    void debugSubmit(const QString &text) { submitText(text); }

    void applyProvider(const AiProvider &p); // 更新 chrome + 下发工作线程
    void setNoProvider();                    // 未配置时的提示
    void clearConversation();                // 清历史 + 清屏
    bool isLightTheme() const { return m_lightTheme; }
    void followHostTheme(bool light);        // 主窗口主题变化时 AI 面板跟随
    void setMathMode(const QString &mode);   // 跟随全局公式标记模式，不修改消息原文

public slots:
    // 工作线程经 BlockingQueuedConnection 调用(在 GUI 线程执行)
    QString insertAtCursor(const QString &text);

signals:
    void runRequested(const QString &userText, const QString &docMarkdown,
                       int writeMode, const QString &thinkEffort, const QVector<AiAttach> &images,
                       bool streamWrites);
    void configRequested(); // 面板请求打开 AI 设置
    void skillsRequested();
    void visibilityChanged(bool visible); // QWidget 没有,自发自收供菜单同步
    // 流式写入事件(工作线程 → 宿主主窗口 → 编辑页)
    void writeBegin(const QString &documentId);
    void writeChunk(const QString &documentId, const QString &chunk);
    void writeRepair(const QString &documentId, const QString &finalText);
    void writeSegment(const QString &documentId);
    void writeTurnStart(const QString &documentId);
    void writeFinish(const QString &documentId);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void buildUi();
    void wireWorker();
    void saveSession();              // 对话持久化(轮末/清理时)
    bool loadSession();              // 启动恢复上次对话
    static QString sessionFilePath();
    void submitText(const QString &text); // 页面回传的发送(原 send,输入在网页)
    void stop();
    void dispatch(const QString &userText); // 固定文档标识,正文由工具按需读取
    void scrollBottom();

    // 展示数据(顶栏/药丸/附件条)统一下发
    void updateWindowIdentity();   // 窗口标题(AI助手-模型)与任务栏图标(模型 logo)
    void pushChrome();
    QJsonArray attachJson() const;

    // 附件
    void attachImages(const QList<QPair<QString, QByteArray>> &files); // (名字, 数据)
    void attachTextFile(const QString &name, const QString &content);
    void clearAttachments();

    // 主题
    void toggleTheme();
    void applyLightTheme(bool light); // 应用主题(toggleTheme/followHostTheme 共用主体)

    // 动效
    void onAnimTick();

    ChatWebView *m_chat = nullptr;

    QString m_curProvider;                // 当前供应商(chrome/模型切换用)
    QString m_curModelId;                 // 当前模型 id

    ChatModel *m_msgs = nullptr;
    QThread *m_thread = nullptr;
    AiWorker *m_worker = nullptr;
    QVector<ChatMessage> m_history; // Worker-published snapshot; GUI never reads mutable worker history.

    QVector<AiAttach> m_images;                       // 待发送图片
    QVector<QPair<QString, QString>> m_textFiles;      // 待发送文本附件 (名, 内容)
    quint64 m_attachmentGeneration = 0;

    int m_writeMode = 0;   // 0不写入 1AI 决定 2强制全写(持久化)
    QString m_thinkEffort = QStringLiteral("high"); // 思考档位名,""=关(持久化 aiThinkEffort)
    QStringList m_thinkLevels;             // 当前模型的档位(chrome 下发)
    bool m_lightTheme = false; // 浅色主题(跟随主窗口,主题按钮仅会话内临时切换)

    int m_assistRow = -1;      // 本轮流式回答的气泡行
    int m_thinkRow = -1;       // 本轮思考行(正文出现后冻结)
    QElapsedTimer m_thinkElapsed;
    bool m_busy = false;
    bool m_anyText = false;
    bool m_wroteDoc = false;   // 本轮是否成功写入过文档(用于无正文时给反馈)
    bool m_turnPreferLatex = false;
    bool m_hasProvider = false; // GUI 线程自持(不跨线程读 worker 状态)
    QString m_modelText;

    QTimer *m_animTimer = nullptr;  // 120ms 动效:转圈 + 闪烁光标 + 等待秒数
    QTimer *m_busySaveTimer = nullptr; // 生成中周期落盘:长回答中途退出最多丢一小段
    int m_animFrame = 0;
    int m_waitSecs = 0;

    QString m_activeDocumentId;
    // 本轮参数随 runRequested 一起发
    QVector<AiAttach> m_dispatchImages;
    int m_dispatchMode = 0;
    QString m_dispatchEffort = QStringLiteral("high");

    DocumentReader m_docReader;
    ContextProvider m_contextProvider;
    InsertHandler m_insert;
    ModelSwitchHandler m_modelSwitch;
    ProviderListProvider m_listProviders;
};
