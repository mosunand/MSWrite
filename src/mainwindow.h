#pragma once

#include "fileservice.h"
#include "usagestats.h"
#include "writetracker.h"
#include "ai/AiProviders.h"
#include <QUuid>
#include <QDateTime>

#include <QMainWindow>
#include <QFutureWatcher>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QTabBar>
#include <QListWidget>
#include <QVector>
#include <functional>
#include <atomic>
#include <memory>

class WebViewHost;
class OutlineDock;
class SearchDock;
class AiChatDock;
class PdfViewWidget;
class StatsWindow;
namespace Pws { class PdfPrintWorkspaceWindow; }

class WebViewHost;
class OutlineDock;
class SearchDock;
class QLabel;
class QTimer;
class DocumentTabBar;
class QToolButton;
class QStackedWidget;
struct OutlineItem;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr, const QString &initialPath = QString());
    ~MainWindow() override;

    void openFileFromArg(const QString &path);   // 命令行传入文件

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void openFile();
    void openFolder();
    void quickOpen();
    void newWindow();               // Ctrl+Shift+N
    void reopenClosedFile();        // Ctrl+Shift+T
    void showPrefs();               // Ctrl+,
    void showWelcome();             // 首次启动欢迎页
    QString modeLabelText(const QString &mode) const;  // 状态栏模式位(座右铭优先)
    void toggleOutlinePanel();      // Ctrl+Shift+1
    void globalSearch();            // Ctrl+Shift+F
    void toggleSourceMode();        // Ctrl+/(源码/所见即所得切换)
    void togglePlainSource();       // Ctrl+Shift+/(纯源码:无对照预览)
    void toggleFullscreen();        // F11
    void openDevTools();            // Shift+F12(仅开发者模式解锁后可见)
    void promptDevMode();           // 隐藏入口 Ctrl+~:密码验证后解锁开发者模式
    void handlePickImage();         // Ctrl+Shift+I(来自页面)
    void handleReplaceDialog(const QString &prefill = QString()); // Ctrl+H(来自页面)
    void showEditorContextMenu(bool math = false, bool mathBold = false);
    void pasteFromClipboard();      // 菜单/右键"粘贴"(剪贴板由 C++ 读)
    bool saveFile();
    bool saveFileAs();
    void newTab();
    void closeTab(int index);
    void switchTab(int index);
    void exportHtml();
    void exportPdf();
    void exportWord();

    void onWebMessage(class WebViewHost *sender, const QJsonObject &obj);
    void onOutlineGoto(int index);
    void onSearchRequested(const QString &scope, const QString &query);
    void onSearchFileResult(const QString &path, const QString &lineText);
    void onSearchDocResult(int blockIndex);

private:
    struct Tab {
        WebViewHost *host = nullptr;      // Markdown 编辑器(host 和 pdf 二选一)
        PdfViewWidget *pdf = nullptr;     // PDF 阅读器
        quint64 openSequence = 0;        // FIFO follows opening order, independent of drag order.
        QString path;                  // 空 = 未命名
        QString aiId=QUuid::createUuid().toString(QUuid::WithoutBraces);
        QString mode = QStringLiteral("ir");
        bool dirty = false;
        bool awaitingContent = false;  // 正等该 host 回传全文(保存)
        bool closeAfterSave = false;   // 保存完成后关闭此标签
        bool choosingSavePath = false;
        QTimer *autoSave = nullptr;
        int saveRequest = 0;
        QString saveError;
        int rev = 0;                   // 页面修订号:判定保存快照是否已过期
        FileService::Encoding enc = FileService::Encoding::Utf8; // 原文件编码
        bool crlf = false;             // 原文件行尾:CRLF 保存时原样保留
        double zoom = 1.0;             // 整页缩放(Ctrl+滚轮,每标签独立)
        QString docLang;               // 本文档默认代码语言(新建代码块自动带上)
        QString stats;                 // 最近统计文本(切标签时恢复)
        WriteBurstTracker usage;       // 书写量记账(逐文档,删除重写不重复计)
        QString docHost;               // 本标签文档目录的虚拟主机名(doc{n}.local)
        QString docDir;                // 本标签文档所在目录(与 docHost 配对,用于落盘还原)
        QVector<QPair<QString, QString>> imageMappings; // Previous document roots survive Save As.
        QSet<QString> copiedImageTargets;
        QString titleHint;             // 文档开头正文的清洗标题(未命名文档的默认文件名候选)
        QString pendingSaveAsPath;     // 另存为目标路径(写盘成功才登记最近文件,失败回滚 path)
        QString pendingSaveAsOld;      // 另存前的原路径(回滚用;空 = 原本未命名)
        // ---- 外部修改检测(P0):磁盘文件被其他程序改动时不得静默覆写 ----
        QDateTime diskMtime;           // 打开/最近一次成功保存时的磁盘 mtime 基线
        QString mtimeFor;              // diskMtime 对应的文件路径(另存为换路径后基线重建)
        bool saveConflict = false;     // 检测到外部修改:自动保存暂停,等用户 Ctrl+S 决定
        bool savingFromAuto = false;   // 本次 requestContent 由自动保存触发(冲突时只提示不弹框)
        // ---- 自动保存最大间隔兜底(P1):防抖每键重启会无限推迟落盘 ----
        QDateTime dirtySince;          // 本轮连续脏的起点
        QTimer *autoSaveMax = nullptr; // 脏超过 30s 强制保存一次(崩溃最多丢 30s)
    };

    void buildMenus();
    void buildStatusBar();
    void changeFontSize(int delta);             // 1 增大 / -1 减小 / 0 重置
    void applyDocLang(Tab &tab, const QString &lang); // 文档默认语言:应用+持久化+下发
    void applyDocDir(Tab &tab);                 // 设置文档目录映射并通知页面
    void attachTabCloseButton(int index);       // 标签挂自定义关闭按钮(紫/悬浮红)
    void updateTabText(int index);              // 标签文字(含 ● 脏标记)
    QString imagePoolDir() const;               // 中央图片库(Typora 同款位置)

    bool makeRoomForTab();
    int addPdfTab(const QString &path);           // 打开 PDF 标签页
    int addTab(const QString &path, const QString &content,
               FileService::Encoding enc = FileService::Encoding::Utf8,
               bool crlf = false);
    int findTabByPath(const QString &path) const;
    int currentTabIndex() const;
    Tab *currentTab();
    Tab *tabForHost(WebViewHost *host);
    int indexOfHost(WebViewHost *host) const;

    bool openPath(const QString &path);           // 已打开则激活,否则新标签
    void reopenFileWithEncoding(FileService::Encoding enc); // 以指定编码重新打开当前文档(乱码自救)
    void requestContent(Tab &tab);
    bool flushSaves(const QVector<WebViewHost *> &hosts);
    void markDirty(int index, bool dirty);
    void updateTitle();
    void syncStatusFromTab();
    // 未命名文档落盘:标题冲突时加序号;无可用标题回退时间戳名
    QString uniqueUntitledPath(const QString &title) const;
    // 另存为/导出前的默认名兜底:firstLine 消息未到时同步向页面取一次首行
    void refreshTitleHint(Tab &tab);

    void applyTheme(const QString &theme, bool persist = true);
    void broadcastTheme();
    void applyMathMode(const QString &mode); // 公式标记模式:全局持久化并同步编辑器/聊天
    void updateSaveIndicator(bool dirty);    // 状态栏:未保存红/已保存白(加粗)
    void updateZoomLabel(double factor);     // 状态栏:缩放百分比胶囊
    void applyZoom(Tab &tab, double factor); // 整页缩放:同步 host/状态栏/持久化
    bool eventFilter(QObject *obj, QEvent *ev) override;  // 编辑区 Ctrl+滚轮缩放

    void saveImageFromWeb(Tab &tab, int rid, const QString &mime, const QString &base64);
    QString saveImageAsset(const Tab &tab, const QString &base64, const QString &mime,
                           QString *error);

    // 图片池:默认中央库(可由用户在菜单中更改),旧池目录保留映射以便旧图显示
    struct ImgMap { QString host; QString dir; };
    QStringList m_imgDirs;
    QVector<ImgMap> m_imgMaps;
    int m_imgHostSeq = 0;
    void syncImgMaps();

    // 把内部虚拟域 URL 还原为绝对路径(imgpool/doc 主机),保证落盘/导出数据干净
    QString restoreImagePaths(const Tab &tab, QString md) const;
    bool copyImageAssets(Tab &tab, const QString &markdown, const QString &rawMarkdown,
                         const QString &path, QString *error) const;

    // 导出
    QString composeExportHtml(const QString &bodyHtml, const Tab &tab, bool bare = false);
    void requestExport(int kind);   // 0=html 1=pdf 2=word 3=打印 4=txt 5=html无样式 6=png
    void ensureExportHost();
    void finishExport(const QString &bodyHtml, Tab *tab);
    void finishExportText(const QString &text);   // TXT:纯文本内容落盘
    void resetExport();
    QString welcomeContent() const;

    // 组合键处理(编辑区获得焦点时)
    bool handleAccelerator(int vk, bool ctrl, bool shift, bool alt);

    // ---------- AI 写作助手 ----------
    void ensureAiDock();
    void ensurePrintWorkspace(const QString &path, const QString &title, int page);                          // 懒创建右侧对话面板
    void toggleAiDock();
public:
    void openAiConfig(QWidget *owner = nullptr, const QString &theme = QString());
private:
    void applyCurrentAiProvider();               // 当前供应商 → 面板标签 + 工作线程
    QString insertAiText(const QString &documentId,const QString &text);
    QJsonObject aiDocumentContext();
    void readAiDocument(const QJsonObject &request,std::function<void(AiDocumentResult)> cb);
    void openAiSkills();
    void runAiDoctor();                           // 连接诊断(后台线程跑,弹窗显示)
    void flushPendingAiWrites();                 // 补发写入期间切走的标签积压
    AiChatDock *m_aiDock = nullptr;
    // AI 写入跨标签队列:流式写入期间用户切走标签时,事件按序暂存,
    // 切回(或目标重新就绪)后重放 —— 否则增量被静默丢弃,aiChain 残留
    // 旧锚点,下次写入落错位置(用户:AI 写的内容顺序错乱)
    struct AiPendingWrite { int kind; QString text; };   // 0=begin 1=chunk 2=repair 3=segment 4=finish
    QVector<AiPendingWrite> m_aiPendingWrites;
    QString m_aiPendingDocId;
    // ---------- 书写量统计(每日新增字/词,非 token) ----------
    UsageStats m_usage;                 // 逻辑与 bin 存储(C++)
    StatsWindow *m_statsWindow = nullptr;
    StatsWindow *ensureStatsWindow();            // 懒创建 + 主题/数据同步(含启动预热) // 界面(网页)
    void showUsageStats();
    Pws::PdfPrintWorkspaceWindow *m_pwsWindow = nullptr;
    QStackedWidget *m_contentPages = nullptr;
    QAction *m_pdfPrintAction = nullptr;
    QAction *m_quickOpenAction = nullptr;
    QAction *m_printDocAction = nullptr;   // 打印当前 Markdown 文档(PDF 标签禁用)
    QToolButton *m_pdfPrintButton = nullptr;
    QAction *m_aiToggleAction = nullptr;
    AiProviderStore m_aiStore;

    WebViewHost *m_exportHost = nullptr;         // 隐藏:导出 PDF 用
    bool m_exportNavPending = false;
    QString m_exportNavUrl;
    QString m_exportPdfTarget;
    bool m_exportAlternates = false;
    int m_exportKind = -1;                       // 待完成的导出类型
    bool m_exportBusy = false;
    bool m_exportPrintPending = false;           // 本轮导出走"系统打印对话框"而非落盘
    bool m_exportImagePending = false;           // 本轮导出走"整页截长图"
    QString m_exportImageTarget;                 // 长图保存路径(先选后截)
    int m_exportRequest = 0;
    // AI 流式写入合帧:SSE 增量很密(~20-50ms 一段),每段都 ExecuteScript
    // + 整篇重解析会拖卡长文档 —— 缓冲 60ms 合并成一次 aiWriteChunk;
    // repair/finish 前先冲刷,顺序不变
    QString m_aiWriteBuf;
    QString m_aiWriteDocId;
    QTimer *m_aiWriteFlush = nullptr;
    QPointer<WebViewHost> m_exportSource;

    DocumentTabBar *m_tabbar = nullptr;
    QStackedWidget *m_pdfHeaderControls = nullptr;
    quint64 m_nextTabOpenSequence = 0;
    bool m_reservingTabSlot = false;
    QStackedWidget *m_stack = nullptr;
    QVector<Tab> m_tabs;

    OutlineDock *m_outline = nullptr;
    QDockWidget *m_sideDock = nullptr;      // 左侧侧栏(文件/大纲顶部标签页,Typora 式)
    QTabBar *m_sideTabs = nullptr;
    QStackedWidget *m_sideStack = nullptr;
    QListWidget *m_recentList = nullptr;
    QToolButton *m_srcModeBtn = nullptr;    // 状态栏 </> 按钮(随模式变文案)
    void toggleRecentDock();               // 左下角圆圈按钮:开关侧栏(默认大纲)
    void refreshRecentFiles();             // 重读最近文件列表(md/pdf)
    QIcon makeSplitCircleIcon() const;     // 双色左右分割圆(侧栏开关图标)
    SearchDock *m_search = nullptr;
    FileService *m_files = nullptr;
    QString m_workspace;          // 工作区目录(搜索范围/快速打开,不再有文件树)

    QLabel *m_statsLabel = nullptr;
    QLabel *m_modeLabel = nullptr;
    QLabel *m_saveLabel = nullptr;   // 状态栏保存状态指示
    QLabel *m_zoomLabel = nullptr;   // 状态栏缩放百分比(点击回 100%)
    QLabel *m_themeLabel = nullptr;

    QString m_theme = QStringLiteral("light");
    QString m_motto;                     // 座右铭(空 = 状态栏显示「所见即所得」)
    QString m_mathMode = QStringLiteral("markdown");
    QAction *m_mathModeAction = nullptr;
    QAction *m_mathDualAction = nullptr;  // MathJax 模式下再勾选 = dual(两族定界符都渲染)
    QAction *m_preferLatexAction = nullptr;
    QAction *m_repairLatexAction = nullptr;
    int m_fontSize = 16;
    bool m_lineNumbers = false;          // 代码块行号(默认关:MarkText 式无行号卡片)
    bool m_tableClassic = true;          // 经典表格样式(默认开,对齐 Typora)
    int m_docHostSeq = 0;
    QFutureWatcher<QVector<QPair<QString, QString>>> m_searchWatcher;
    std::shared_ptr<std::atomic_bool> m_searchCancelled;
    bool m_focusMode = false;
    bool m_typewriter = false;
    bool m_shuttingDown = false;
    bool m_flushingSaves = false;
    bool m_pdfActive = false;
    bool m_outlineBeforePdf = true;
    bool m_runtimeWarned = false;   // 已提示过 WebView2 运行时异常
    // 自动保存开关缓存:changed/content/markDirty 等高频路径不再每次开注册表,
    // 写入方(菜单动作)负责同步本成员
    bool m_autoSave = true;
    QStringList m_closedFiles;      // 已关闭文件栈(Ctrl+Shift+T 重开)
    // 开发者模式(隐藏功能):解锁前 DevTools 全局禁用、菜单项隐藏;
    // Ctrl+~ 验证密码后解锁,本次运行内有效
    QAction *m_devToolsAction = nullptr;
    bool m_devMode = false;
    bool m_fullscreenWasMax = false;   // F11 进全屏前是否最大化(退出时恢复)
};
