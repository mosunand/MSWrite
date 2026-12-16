#pragma once
#include "webviewhost.h"
#include <QSet>
#include <QTimer>

class ChatModel;

// One browser surface for selectable Markdown, code and KaTeX. Only changed
// messages cross the bridge; the page owns scrolling and text selection.
class ChatWebView : public WebViewHost {
    Q_OBJECT
public:
    explicit ChatWebView(ChatModel *model, QWidget *parent = nullptr);
    void setLightTheme(bool light);
    void setMathMode(const QString &mode);
    void setBusy(bool busy);
    void scrollToBottom(bool force = false);
    // 顶栏/药丸/附件条的展示数据(由 AiChatDock 组装);变更随下次 update 下发
    void setChromeData(const QJsonObject &chrome);
    void focusInput();
    void setDraft(const QString &text);

signals:
    void regenerateRequested(int row);
    void exportRequested();
    void askEditRequested(const QString &text); // 用户消息"复制进询问框"(v20 起页面内部消化,保留兼容)
    void askSubmitted(const QString &text);     // 输入框发送
    void writeDocRequested(int row);            // "写入文档"按钮(整条回复写进当前 md)
    void stopRequested();                       // 忙时点发送 = 停止
    void imageAttached(const QString &name, const QString &mime, const QString &base64);
    void textAttached(const QString &name, const QString &text);
    void attachRemoved(const QString &kind, int index);
    void modelPicked(const QString &provider, const QString &model);
    void manageModelsRequested();
    void writeModeSelected(int mode);
    void effortSelected(const QString &level);
    void newConversationRequested();
    void settingsRequested();
    void skillsRequested();
    void themeToggleRequested();

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void sync();
    void schedule();
    ChatModel *m_model;
    QTimer m_timer;
    QSet<int> m_dirty;
    QJsonObject m_chrome;      // 最近一次 chrome(页面重载后随 update 重发)
    bool m_chromeDirty = true;
    bool m_reset = true;
    bool m_ready = false;
    bool m_light = false;
    bool m_busy = false;
    QString m_mathMode = QStringLiteral("markdown");
    bool m_rendered = false;
    bool m_renderPending = false;
    bool m_inFlight = false;
    bool m_pendingSync = false;
    int m_failures = 0;
    int m_sequence = 0;
    quint64 m_themeEpoch = 0;
    quint64 m_appliedThemeEpoch = 0;  // 最后一次应用的主题版本号
    QTimer m_watchdog;   // 对话页 15s 未渲染 → 自动重载(最多 2 次)
    QTimer m_bootWatchdog; // chatReady 未到 20s → 重载(启动兜底,防永挂)
    int m_bootFailures = 0; // boot 看门狗连续失败次数(2 次后整链重建)
    int m_autoRetries = 0;
    qint64 m_lastSkipLog = 0;   // sync 跳过原因的诊断日志节流
};
