#include "mainwindow.h"

#include "webviewhost.h"
#include "bridge.h"
#include "securitypolicy.h"
#include "fileservice.h"
#include "outlinedock.h"
#include "searchdock.h"
#include "quickopendialog.h"
#include "pdfview.h"
#include "pdfprintws2/PdfPrintWorkspaceWindow.h"
#include "uidialogs.h"
#include "welcomeoverlay.h"
#include "ai/AiChatDock.h"
#include "statswindow.h"
#include "ai/AiConfigDialog.h"
#include "ai/AiDoctor.h"
#include <cmath>

#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDate>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QColor>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QCursor>
#include <QCryptographicHash>
#include <QInputDialog>
#include <QProcess>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QSaveFile>
#include <QSet>
#include <QScopeGuard>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleHints>
#include <QTabBar>
#include <QScopedValueRollback>
#include "documenttabbar.h"
#include <QToolButton>
#include <QListWidget>
#include <QTextStream>
#include <QStringTokenizer>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <windows.h>

namespace {
constexpr const char *kVirtualHost = "app.local";

// WebView2 用户数据目录:默认 cache/webview-data。Ctrl+Shift+N 拉起的新进程
// 携带 --udf-suffix(main.cpp 转成环境变量),落到独立目录 —— WebView2 的
// 两个浏览器进程不能共用一个用户数据目录,共用会让新窗口所有标签永远
// 卡在"正在打开文档/内核未能启动"
static QString webviewDataDir()
{
    const QByteArray suffix = qgetenv("MSWRITE_UDF_SUFFIX");
    if (!suffix.isEmpty())
        return AppData::cacheDir() + QStringLiteral("/webview-data-")
             + QString::fromUtf8(suffix);
    return AppData::cacheDir() + QStringLiteral("/webview-data");
}
constexpr int kExportHtml = 0, kExportPdf = 1, kExportWord = 2, kExportPrint = 3,
              kExportText = 4, kExportHtmlBare = 5, kExportImage = 6;
// 退出前等待落盘的上限(超时只提示,不再静默退出)
constexpr int kSaveWaitMs = 20000;

QString normalizedMathMode(const QString &mode)
{
    return mode == QLatin1String("mathjax") ? QStringLiteral("mathjax")
        : mode == QLatin1String("dual") ? QStringLiteral("dual")
        : QStringLiteral("markdown");
}

double preferredLineHeight()
{
    const double value = AppSettings().value(QStringLiteral("lineHeight"), 1.5).toDouble();
    // 下限 1.4:行距 1.0 时 CJK 字形溢出行框,被下个块的不透明背景盖掉半行
    return std::isfinite(value) ? qBound(1.4, value, 2.2) : 1.5;
}

QString pageUrl()
{
    // ?v= 与 bridge.js 版本同步递增:editor.html 本体也绕过缓存
    QString url = QStringLiteral("https://") + QLatin1String(kVirtualHost)
                + QStringLiteral("/editor.html?v=192");
    // 开发态才把排障开关传给页面(按键记录器等),生产环境不启用
    if (qEnvironmentVariableIsSet("MSWRITE_DEV"))
        url += QStringLiteral("&dev=1");
    return url;
}

// Win10/11 深色标题栏:DWMWA_USE_IMMERSIVE_DARK_MODE(20)让系统绘制深色
// 标题栏;Win11 再补标题栏底色/文字色(35/36)。旧系统上这些属性静默失败,
// 无副作用。与 AI 设置对话框同款做法 —— 之前只有对话框做了,主窗口没做,
// 夜间模式下标题栏还白着,非常突兀。
void applyDarkCaption(HWND hwnd, bool dark, const QColor &bg, const QColor &ink)
{
    using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    static auto setAttribute = dwm ? reinterpret_cast<SetAttribute>(
        GetProcAddress(dwm, "DwmSetWindowAttribute")) : nullptr;
    if (!setAttribute)
        return;
    const BOOL useDark = dark;
    setAttribute(hwnd, 20, &useDark, sizeof(useDark));
    const COLORREF caption = RGB(bg.red(), bg.green(), bg.blue());
    const COLORREF text = RGB(ink.red(), ink.green(), ink.blue());
    setAttribute(hwnd, 35, &caption, sizeof(caption));
    setAttribute(hwnd, 36, &text, sizeof(text));
}

// 页面资源目录:优先 exe 旁的 resources(发布形态),回退源码树(开发形态)
QString resourcesWebDir()
{
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString beside = exeDir + QStringLiteral("/resources/web");
    if (QFileInfo::exists(beside + QStringLiteral("/editor.html")))
        return QDir(beside).absolutePath();
#ifdef MSWRITE_SOURCE_DIR
    const QString dev = QStringLiteral(MSWRITE_SOURCE_DIR) + QStringLiteral("/resources/web");
    if (QFileInfo::exists(dev + QStringLiteral("/editor.html")))
        return QDir(dev).absolutePath();
#endif
    return beside;
}

QString readAll(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString katexExportCss(const QString &webDir)
{
    // KaTeX 字体随工程分发,永不变更:内联结果按 webDir 缓存,
    // 避免每次导出都重读全部字体文件并 base64(数百 KB IO+编码)
    static QHash<QString, QString> cache;
    const auto hit = cache.find(webDir);
    if (hit != cache.end())
        return *hit;
    const QDir katexDir(webDir + QStringLiteral("/vditor/dist/js/katex"));
    QString css = readAll(katexDir.filePath(QStringLiteral("katex.min.css")));
    static const QRegularExpression urls(QStringLiteral(R"(url\(([^)]+)\))"));
    auto matches = urls.globalMatch(css);
    QString result;
    qsizetype offset = 0;
    while (matches.hasNext()) {
        const auto match = matches.next();
        QString name = match.captured(1);
        name.remove(QLatin1Char('"'));
        name.remove(QLatin1Char('\''));
        QFile font(katexDir.filePath(name));
        if (!font.open(QIODevice::ReadOnly))
            continue;
        const QString suffix = QFileInfo(name).suffix();
        const QString mime = suffix == QLatin1String("ttf") ? QStringLiteral("font/ttf")
                           : suffix == QLatin1String("woff") ? QStringLiteral("font/woff")
                                                             : QStringLiteral("font/woff2");
        result += css.mid(offset, match.capturedStart() - offset);
        result += QStringLiteral("url(data:") + mime + QStringLiteral(";base64,")
                + QString::fromLatin1(font.readAll().toBase64()) + QLatin1Char(')');
        offset = match.capturedEnd();
    }
    result += css.mid(offset);
    cache.insert(webDir, result);
    return result;
}

// MIME(或裸扩展名)-> 落盘扩展名:截图/拖入的 jpg、webp 不再一律存成 .png
QString imageExtForMime(const QString &mime)
{
    const QString m = mime.toLower();
    if (m.contains(QLatin1String("jpeg")) || m.contains(QLatin1String("jpg")))
        return QStringLiteral("jpg");
    if (m.contains(QLatin1String("gif")))  return QStringLiteral("gif");
    if (m.contains(QLatin1String("webp"))) return QStringLiteral("webp");
    if (m.contains(QLatin1String("bmp")))  return QStringLiteral("bmp");
    if (m.contains(QLatin1String("svg")))  return QStringLiteral("svg");
    if (m.contains(QLatin1String("avif"))) return QStringLiteral("avif");
    return QStringLiteral("png");
}

// ExecuteScript 的结果是 JSON 序列化文本:字符串带引号与转义,包一层数组解析
QString unquoteJsonString(const QString &v)
{
    QString s = v.trimmed();
    if (s.size() >= 2 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"'))) {
        const QJsonDocument d = QJsonDocument::fromJson(
            QStringLiteral("[%1]").arg(s).toUtf8());
        if (d.isArray() && d.array().size() == 1)
            return d.array().at(0).toString();
    }
    return v;
}

} // namespace

MainWindow::MainWindow(QWidget *parent, const QString &initialPath)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Mswrite"));

    m_files = new FileService(this);
    // Resolve appearance before constructing any controls or starting the editor.
    const QString savedTheme = m_files->lastTheme();
    m_theme = !savedTheme.isEmpty() ? savedTheme
        : (QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
            ? QStringLiteral("dark") : QStringLiteral("light"));
    m_fontSize = qBound(12, AppSettings().value(QStringLiteral("fontSize"), 16).toInt(), 28);
    m_lineNumbers = AppSettings().value(QStringLiteral("codeLineNumbers"), false).toBool();
    m_tableClassic = AppSettings().value(QStringLiteral("tableClassic"), true).toBool();
    m_autoSave = AppSettings().value(QStringLiteral("autoSave"), true).toBool();
    // 恢复座右铭必须先于状态栏创建；欢迎页只在首次启动时读取设置。
    m_motto = AppSettings().value(QStringLiteral("motto")).toString().trimmed();
    m_mathMode = normalizedMathMode(AppSettings().value(QStringLiteral("mathMode")).toString());
    m_aiStore = AiProviderStore::load(); // AI 助手的供应商(面板懒创建)

    // ---------- 标签栏 + 编辑区栈 ----------
    m_tabbar = new DocumentTabBar(this);
    connect(m_tabbar, &DocumentTabBar::currentChanged, this, &MainWindow::switchTab);
    connect(m_tabbar, &DocumentTabBar::tabCloseRequested, this, &MainWindow::closeTab);
    // 双击标签栏空白处 = 新建标签(Chrome/Typora 习惯)
    connect(m_tabbar, &DocumentTabBar::createRequested, this, &MainWindow::newTab);
    // 可拖动标签必须同步 m_tabs / 编辑区栈,否则拖完后索引对不上:
    // 关 A 实际关掉 B、保存写到另一份文档。tabMoved 先于 currentChanged。
    connect(m_tabbar, &DocumentTabBar::tabMoved, this, [this](int from, int to) {
        if (from < 0 || to < 0 || from == to)
            return;
        if (from >= m_tabs.size() || to >= m_tabs.size())
            return;
        m_tabs.move(from, to);
        QWidget *w = m_stack->widget(from);
        if (!w)
            return;
        m_stack->removeWidget(w);
        m_stack->insertWidget(to, w);
    });

    m_stack = new QStackedWidget(this);

    auto *central = new QWidget(this);
    auto *centralLay = new QVBoxLayout(central);
    centralLay->setContentsMargins(0, 0, 0, 0);
    centralLay->setSpacing(0);
    auto *tabRow = new QWidget(central);
    auto *tabRowLayout = new QHBoxLayout(tabRow);
    tabRow->setObjectName(QStringLiteral("documentHeader"));
    tabRowLayout->setContentsMargins(0, 4, 10, 4);
    tabRowLayout->setSpacing(8);
    tabRowLayout->addWidget(m_tabbar, 1);
    m_pdfHeaderControls = new QStackedWidget(tabRow);
    m_pdfHeaderControls->setObjectName(QStringLiteral("pdfHeaderControls"));
    m_pdfHeaderControls->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    m_pdfHeaderControls->hide();
    tabRowLayout->addWidget(m_pdfHeaderControls,0,Qt::AlignTop);
    m_pdfPrintButton = new QToolButton(tabRow);
    m_pdfPrintButton->setObjectName(QStringLiteral("pdfPrintEntry"));
    m_pdfPrintButton->setMinimumWidth(110);
    m_pdfPrintButton->setCursor(Qt::PointingHandCursor);
    m_pdfPrintButton->setFixedHeight(38);
    tabRowLayout->addWidget(m_pdfPrintButton,0,Qt::AlignTop);
    centralLay->addWidget(tabRow);
    centralLay->addWidget(m_stack, 1);
    m_contentPages = new QStackedWidget(this);
    m_contentPages->addWidget(central);
    setCentralWidget(m_contentPages);

    // ---------- 侧栏:Typora 式顶部标签页(文件/大纲),默认大纲 ----------
    // 单个 dock 承载;大纲 dock 的内容 widget 复用进标签页(不再单独成 dock)。
    // 两个 dock 均禁浮动:浮动态会被系统画成深色框 + 红色关闭叉(突兀)
    m_outline = new OutlineDock(this);
    m_sideDock = new QDockWidget(tr("侧栏"), this);
    m_sideDock->setObjectName(QStringLiteral("sideDock"));
    m_sideDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_sideDock->setFeatures(m_sideDock->features() & ~QDockWidget::DockWidgetFloatable);
    auto *sideWrap = new QWidget(m_sideDock);
    auto *sideLay = new QVBoxLayout(sideWrap);
    sideLay->setContentsMargins(0, 0, 0, 0);
    sideLay->setSpacing(0);
    m_sideTabs = new QTabBar(sideWrap);
    m_sideTabs->setObjectName(QStringLiteral("sideTabBar"));
    m_sideTabs->setShape(QTabBar::RoundedNorth);
    m_sideTabs->setExpanding(false);
    m_sideTabs->setDrawBase(false);   // 关掉 pane 底线:标签不满宽时右侧会露出一段突兀的灰线
    m_sideTabs->addTab(tr("文件"));
    m_sideTabs->addTab(tr("大纲"));
    sideLay->addWidget(m_sideTabs);
    m_sideStack = new QStackedWidget(sideWrap);
    // 页 0:最近文件列表(md/pdf)
    m_recentList = new QListWidget(m_sideStack);
    m_recentList->setObjectName(QStringLiteral("recentFileList"));
    m_recentList->setFrameShape(QFrame::NoFrame);
    m_recentList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sideStack->addWidget(m_recentList);
    connect(m_recentList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const QString path = it->data(Qt::UserRole).toString();
        if (!path.isEmpty()) {
            openPath(path);
            refreshRecentFiles();   // 打开后顺序变化,刷新列表
        }
    });
    // 页 1:大纲内容(复用 OutlineDock 的列表,API 不变)
    m_sideStack->addWidget(m_outline->widget());
    m_sideStack->setCurrentIndex(1);   // 默认大纲
    sideLay->addWidget(m_sideStack, 1);
    m_sideDock->setWidget(sideWrap);
    addDockWidget(Qt::LeftDockWidgetArea, m_sideDock);
    m_sideDock->hide();   // 默认隐藏:左下角圆圈按钮切换
    connect(m_sideTabs, &QTabBar::currentChanged, this, [this](int idx) {
        if (m_sideStack) m_sideStack->setCurrentIndex(idx);
    });
    m_search = new SearchDock(this);
    addDockWidget(Qt::BottomDockWidgetArea, m_search);
    m_search->hide();
    // 后台搜索结果回传
    connect(&m_searchWatcher, &QFutureWatcher<QVector<QPair<QString, QString>>>::finished,
            this, [this] {
                if (!m_searchCancelled || m_searchCancelled->load()) return;
                // isFinished 校验:QFutureWatcher 的 finished 可能投递的是上一代
                // 任务的迟到信号(快速连续搜索时)。迟到的代次里 future 已被
                // setFuture 替换、isFinished()==false,据此丢弃;否则
                // QFuture::result() 会在 GUI 线程阻塞到当前扫描完成(卡顿数秒),
                // 且把旧代结果当成新的展示
                if (!m_searchWatcher.isFinished()) return;
                m_search->showWorkspaceResults(m_searchWatcher.result());
            });

    connect(m_outline, &OutlineDock::gotoRequested, this, &MainWindow::onOutlineGoto);
    connect(m_search, &SearchDock::searchRequested, this, &MainWindow::onSearchRequested);
    connect(m_search, &SearchDock::fileResultActivated, this, &MainWindow::onSearchFileResult);
    connect(m_search, &SearchDock::docResultActivated, this, &MainWindow::onSearchDocResult);

    buildMenus();
    // 隐藏入口的 Qt 侧兜底:焦点不在编辑区(菜单/状态栏/原生控件)时,
    // WebView2 的加速键过滤器收不到 Ctrl+~,用窗口级 QAction 接住。
    // 编辑区聚焦时走 handleAccelerator(0xC0) —— 两路互斥,不会双触发。
    auto *devGate = new QAction(this);
    devGate->setShortcut(QKeySequence(QStringLiteral("Ctrl+`")));
    devGate->setShortcutContext(Qt::WindowShortcut);
    devGate->setPriority(QAction::LowPriority);
    connect(devGate, &QAction::triggered, this, [this] { promptDevMode(); });
    addAction(devGate);
    m_pdfPrintButton->setDefaultAction(m_pdfPrintAction);
    m_pdfPrintButton->setText(tr("打印 PDF"));
    m_pdfPrintButton->setToolTip(tr("打印当前 PDF (Ctrl+P)"));
    buildStatusBar();

    // ---------- 窗口几何恢复 ----------
    QSettings geo = AppSettings();
    restoreGeometry(geo.value(QStringLiteral("geometry")).toByteArray());
    restoreState(geo.value(QStringLiteral("windowState")).toByteArray());

    // 恢复工作区(供搜索范围与快速打开使用)
    const QString ws = m_files->lastWorkspace();
    if (!ws.isEmpty() && QFileInfo(ws).isDir())
        m_workspace = ws;

    // ---------- 首个标签 ----------
    m_imgDirs.append(imagePoolDir()); // 中央图片池(用户可在菜单中更改)
    // An explicit file replaces session restoration, avoiding a second browser tab.
    const QString last = initialPath.isEmpty() ? m_files->lastOpenedFile()
                                              : QFileInfo(initialPath).absoluteFilePath();
    if (!last.isEmpty() && QFileInfo::exists(last)) {
        if (QFileInfo(last).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
            if (addPdfTab(last) < 0) addTab(QString(), welcomeContent());
        } else {
            bool ok = false;
            FileService::Encoding enc = FileService::Encoding::Utf8;
            bool crlf = false;
            const QString content = FileService::readFile(last, &ok, &enc, &crlf);
            if (ok) {
                addTab(last, content, enc, crlf);
                m_files->pushRecentFile(last);
                m_files->setLastOpenedFile(last);
            } else {
                addTab(QString(), welcomeContent());
            }
        }
    } else {
        addTab(QString(), welcomeContent());
    }
    updateTitle();

    // 运行时看门狗:WebView2 缺失 / 环境创建失败时给出明确提示,
    // 否则用户看到的只是一个永远空白的编辑区(旧实现只写日志)
    QTimer::singleShot(12000, this, [this] {
        if (m_shuttingDown || m_runtimeWarned || m_tabs.isEmpty())
            return;
        for (const Tab &t : m_tabs) {
            if (t.pdf || (t.host && t.host->isPageReady()))
                return;
        }
        // 【防御】内核其实还在"创建中"时不要打断:等待期间若曾收到过
        // 页面就绪信号再退回未就绪(极少见的重载竞态),推迟到下一次检查
        if (WebViewHost::environmentError().isEmpty()) {
            static int softRetry = 0;
            if (++softRetry < 3) {
                QTimer::singleShot(8000, this, [this] {
                    if (m_shuttingDown || m_runtimeWarned)
                        return;
                    for (const Tab &t : m_tabs) {
                        if (t.pdf || (t.host && t.host->isPageReady()))
                            return;
                    }
                    m_runtimeWarned = true;
                    qCritical() << "Mswrite: 编辑器内核未就绪(延迟检查后仍失败)";
                    QMessageBox::warning(this, tr("编辑器内核未能启动"),
                        tr("WebView2 内核长时间没有就绪,编辑区无法使用。\n\n"
                           "请确认系统已安装 Microsoft Edge WebView2 Runtime"
                           "(Windows 10/11 通常自带),并检查程序目录下的 WebView2Loader.dll 是否完整。"));
                });
                return;
            }
        }
        m_runtimeWarned = true;
        const QString detail = WebViewHost::environmentError();
        qCritical() << "Mswrite: 编辑器内核未就绪" << detail;
        QMessageBox::warning(this, tr("编辑器内核未能启动"),
            tr("WebView2 内核没有就绪,编辑区无法使用。\n\n%1\n\n"
               "请确认系统已安装 Microsoft Edge WebView2 Runtime"
               "(Windows 10/11 通常自带),并检查程序目录下的 WebView2Loader.dll 是否完整。")
                .arg(detail.isEmpty() ? tr("原因:等待超时") : tr("原因:%1").arg(detail)));
    });

    // 首次使用:欢迎页(Logo/版本/座右铭/礼花)。welcomeDone 落盘后不再出现
    if (!AppSettings().value(QStringLiteral("welcomeDone"), false).toBool())
        QTimer::singleShot(260, this, [this] { showWelcome(); });

    // 排障/自动化:设置该环境变量启动时直接打开「AI 供应商」对话框,
    // 供 UI 截图与自动化测试使用(与 MSWRITE_DEV 同类的开发开关)
    if (qEnvironmentVariableIsSet("MSWRITE_OPEN_AI_CONFIG"))
        QTimer::singleShot(800, this, [this] { openAiConfig(); });
    // 排障/自动化:启动时直接打开 AI 助手窗口(复现对话页问题用);
    // MSWRITE_AI_AUTOSEND 非空时延时自动发一条消息,配合 MSWRITE_AI_DEBUG
    // 可无人工复现"长回复显示截断"类问题
    if (qEnvironmentVariableIsSet("MSWRITE_OPEN_AI_CHAT"))
        QTimer::singleShot(600, this, [this] { ensureAiDock(); toggleAiDock(); });
    if (const QByteArray autoText = qgetenv("MSWRITE_AI_AUTOSEND"); !autoText.isEmpty())
        QTimer::singleShot(5000, this, [this, text = QString::fromUtf8(autoText)] {
            if (m_aiDock) m_aiDock->debugSubmit(text);
        });
    // 排障/自动化:启动时直接打开「使用统计」窗口(截图/验收用)
    if (qEnvironmentVariableIsSet("MSWRITE_OPEN_STATS"))
        QTimer::singleShot(1200, this, [this] { showUsageStats(); });
    // 预热统计窗:启动 1.5 秒后后台加载页面(不亮窗)。WebView2 控制器
    // 冷启动 1-2 秒 —— 不预热的话,首次点开菜单要黑屏等待;预热后点开
    // 即瞬时呈现。代价是一个常驻 WebView2 进程(~几十 MB)
    QTimer::singleShot(1500, this, [this] { ensureStatsWindow(); });
}

MainWindow::~MainWindow()
{
    if (m_searchCancelled) m_searchCancelled->store(true);
    delete m_aiDock;
    if (m_statsWindow)
        m_statsWindow->persistGeometry();   // 随主窗口退出不走 closeEvent,补落盘
    delete m_statsWindow;
    m_usage.flush();   // 统计缓冲落盘(防 3s 防抖未到)
}

QString MainWindow::welcomeContent() const
{
    return readAll(QStringLiteral(":/welcome.md"));
}

// 中央图片库:与 Typora 默认行为一致,且允许用户自选目录
// (设置键 imgDir;历史用过的目录保留映射,旧文档图片不受换库影响)
QString MainWindow::imagePoolDir() const
{
    // 用户指定过的优先;否则跟随文档保存目录(默认 MSWriteData/documents)
    QString dir = AppSettings().value(QStringLiteral("imgDir")).toString();
    if (!dir.isEmpty() && QDir().mkpath(dir))
        return QDir::fromNativeSeparators(dir);
    dir = m_files->defaultSaveDir() + QStringLiteral("/images");
    QDir().mkpath(dir);
    return dir;
}

// 为所有图片池目录建立虚拟主机映射,并同步给每个编辑页
void MainWindow::syncImgMaps()
{
    for (const QString &dir : m_imgDirs) {
        bool found = false;
        for (const ImgMap &m : m_imgMaps) {
            if (m.dir == dir) { found = true; break; }
        }
        if (!found)
            m_imgMaps.append({ QStringLiteral("imgpool%1.local").arg(++m_imgHostSeq), dir });
    }

    QJsonArray arr;
    for (const ImgMap &m : m_imgMaps)
        arr.append(QJsonObject{ { "host", m.host }, { "prefix", m.dir } });
    const QString js = Bridge::call(QStringLiteral("setImgDirs"), { arr });

    for (const Tab &t : m_tabs) {
        if (!t.host) continue;
        for (const ImgMap &m : m_imgMaps)
            t.host->addHostMapping(m.host, m.dir);
        t.host->runScript(js);
    }
}

// 保存粘贴图片:统一入池,返回相对路径
QString MainWindow::saveImageAsset(const Tab &tab, const QString &base64, const QString &mime,
                                   QString *error)
{
    if (base64.isEmpty()) {
        *error = QStringLiteral("空数据");
        return {};
    }
    constexpr qsizetype maxImageBytes = 32 * 1024 * 1024;
    if (base64.size() > ((maxImageBytes + 2) / 3) * 4) {
        *error = QStringLiteral("图片超过 32 MB"); return {};
    }
    const auto decoded = QByteArray::fromBase64Encoding(base64.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty() || decoded.decoded.size() > maxImageBytes) {
        *error = QStringLiteral("图片数据无效或超过 32 MB"); return {};
    }
    // 图片存文档同级 assets,插入相对路径(可移植,用户指定模式)
    // Keep using the displayed document root until Save As has succeeded.
    const QString baseDir = tab.docDir.isEmpty() ? m_files->defaultSaveDir() : tab.docDir;

    const QDir assetsDir(baseDir + QStringLiteral("/assets"));
    if (!assetsDir.exists() && !QDir().mkpath(assetsDir.absolutePath())) {
        *error = QStringLiteral("无法创建 assets 目录");
        return {};
    }

    const QString stamp = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString ext = imageExtForMime(mime);
    QString name = QStringLiteral("image-%1.%2").arg(stamp, ext);
    for (int i = 0; assetsDir.exists(name); ++i)
        name = QStringLiteral("image-%1-%2.%3").arg(stamp).arg(i).arg(ext);

    const QByteArray &bytes = decoded.decoded;
    QSaveFile f(assetsDir.filePath(name));
    if (bytes.isEmpty() || !f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        *error = QStringLiteral("写入图片失败");
        return {};
    }
    return QStringLiteral("./assets/") + name;
}

// ---------------------------------------------------------------------------
// 标签管理
// ---------------------------------------------------------------------------

int MainWindow::addTab(const QString &path, const QString &content,
                       FileService::Encoding enc, bool crlf)
{
    if(!makeRoomForTab())return -1;
    Tab t;
    t.openSequence = ++m_nextTabOpenSequence;
    t.path = path;
    t.enc = enc;
    t.crlf = crlf;
    t.host = new WebViewHost(this);
    t.autoSave = new QTimer(t.host);
    t.autoSave->setSingleShot(true);
    // 最大间隔兜底:防抖定时器每次键入都会重启,连续打字会无限推迟落盘 ——
    // 脏持续 30s 就强制保存一次,崩溃/断电最多丢 30s 内容
    t.autoSaveMax = new QTimer(t.host);
    t.autoSaveMax->setSingleShot(true);
    t.autoSaveMax->setInterval(30 * 1000);
    connect(t.autoSaveMax, &QTimer::timeout, this, [this, host = t.host] {
        auto *tab = tabForHost(host);
        if (!tab || !tab->dirty || !m_autoSave || tab->choosingSavePath)
            return;
        if (tab->saveConflict) return;          // 外部修改未决,不能自动写盘
        if (!tab->awaitingContent) requestContent(*tab);
        else tab->autoSaveMax->start(10 * 1000); // 有一次保存正在路上,稍后再试
    });
    // 外部修改检测基线:此刻磁盘上的 mtime 是"我们知道的状态"
    if (!path.isEmpty()) {
        const QFileInfo fi(path);
        if (fi.exists()) {
            t.diskMtime = fi.lastModified();
            t.mtimeFor = path;
        }
    }
    // 打开既有文档:标题从内容直接算(页面编辑中再由 firstLine 消息维护)
    t.titleHint = FileService::titleFromMarkdown(content);
    connect(t.autoSave, &QTimer::timeout, this, [this,host=t.host] {
        auto *tab=tabForHost(host);
        if(tab && tab->dirty && m_autoSave && !tab->choosingSavePath) {
            if (tab->saveConflict) return;      // 磁盘被外部改动且未决:暂停自动保存
            tab->savingFromAuto = true;
            requestContent(*tab);
        }
    });
    t.host->showLoading(m_theme, tr("正在打开文档…"));
    const int idx = m_stack->addWidget(t.host);
    Q_UNUSED(idx);

    connect(t.host, &WebViewHost::message, this,
            [this, host = t.host](const QJsonObject &o) { onWebMessage(host, o); }, Qt::QueuedConnection);

    const QString exeDir = QCoreApplication::applicationDirPath();
    const QJsonObject initial{{"content", content}, {"theme", m_theme},
        {"fontSize", m_fontSize}, {"lineHeight", preferredLineHeight()},
        {"lineNumbers", m_lineNumbers},
        {"tableClassic", m_tableClassic},
        {"mathMode", m_mathMode},
        {"preferLatex",m_mathMode == QLatin1String("markdown")
            && AppSettings().value(QStringLiteral("preferLatex"),false).toBool()}};
    t.host->setRecoverySnapshot(content, 0);
    t.host->setRecoveryMathMode(m_mathMode,
        AppSettings().value(QStringLiteral("preferLatex"), false).toBool());
    t.host->setRecoveryLineHeight(preferredLineHeight());
    const QString bootstrap = QStringLiteral("if(location.origin==='https://app.local'){window.msInitialState=%1;}")
        .arg(QString::fromUtf8(QJsonDocument(initial).toJson(QJsonDocument::Compact)));
    t.host->start(webviewDataDir(),
                  QString::fromLatin1(kVirtualHost),
                  resourcesWebDir(),
                  pageUrl(), bootstrap);
    t.host->setAcceleratorFilter([this, host = QPointer<WebViewHost>(t.host)](int vk, bool ctrl, bool shift, bool alt) {
        if (!ctrl) return false;
        // Detect bitmap formats without opening the clipboard or entering OLE
        // inside this synchronous callback. Read/encode on the queued Qt path.
        const bool screenshot = !alt && !shift && vk == 'V'
            && (IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_DIBV5)
                || IsClipboardFormatAvailable(CF_BITMAP)
                || IsClipboardFormatAvailable(RegisterClipboardFormatW(L"PNG")));
        const bool handled = screenshot || (alt ? (vk == 0xBB || vk == 0xBD || vk == '0')
            : shift ? QStringLiteral("NSOTFEPW12").contains(QChar(vk))
            : (QStringLiteral("SOPNWQF").contains(QChar(vk))
               || vk == 0xBF || vk == 0xBB || vk == 0xBD || vk == 0xBC || vk == 0xC0));
        if (!handled) return false;
        // WebView2 accelerator callbacks are synchronous. Opening a modal
        // dialog or closing its controller here can deadlock/reenter COM.
        QTimer::singleShot(0, this, [this, host, vk, ctrl, shift, alt] {
            if (host && currentTab() && currentTab()->host == host)
                handleAccelerator(vk, ctrl, shift, alt);
        });
        return true;
    });
    // 恢复该文档上次使用的整页缩放(按路径持久化)
    t.zoom = AppSettings().value(QStringLiteral("zoom/") + path, 1.0).toDouble();
    t.zoom = std::isfinite(t.zoom) ? qBound(0.5, t.zoom, 2.0) : 1.0;
    if (!qFuzzyCompare(t.zoom, 1.0))
        t.host->setZoomFactor(t.zoom);
    // 本文档默认代码语言(按路径持久化,标签页各自独立)
    t.docLang = AppSettings().value(QStringLiteral("doclang/") + path).toString();

    // 文档目录虚拟主机:页面内 ./assets/* 图片经它读取
    applyDocDir(t);

    const int tabIndex = m_tabs.size();
    m_tabs.append(t);

    // Reloading the initial page must restore its live image mappings and any
    // preferences changed while loading, as well as the bootstrap fallback.
    connect(t.host, &WebViewHost::loadingRetry, this, [this, host=t.host] {
        const auto *tab = tabForHost(host);
        if (!tab) return;
        host->setRecoveryMathMode(m_mathMode,
            AppSettings().value(QStringLiteral("preferLatex"), false).toBool());
        host->setRecoveryLineHeight(preferredLineHeight());
        host->runScript(Bridge::call(QStringLiteral("setMathMode"), { m_mathMode }));
        host->runScript(Bridge::call(QStringLiteral("setPreferLatex"), {
            m_mathMode == QLatin1String("markdown")
                && AppSettings().value(QStringLiteral("preferLatex"), false).toBool() }));
        host->runScript(Bridge::call(QStringLiteral("setDocHost"), { tab->docHost }));
        syncImgMaps();
        host->runScript(QStringLiteral("if(!window.msInitialState){%1}")
            .arg(Bridge::call(QStringLiteral("restoreContent"), { host->recoveryContent(), host->recoveryRevision() })));
        host->runScript(Bridge::call(QStringLiteral("setTheme"), { m_theme }));
        host->runScript(Bridge::call(QStringLiteral("setFontSize"), { m_fontSize }));
        host->runScript(Bridge::call(QStringLiteral("setLineHeight"), { preferredLineHeight() }));
        host->runScript(Bridge::call(QStringLiteral("setLineNumbers"), { m_lineNumbers }));
        host->runScript(Bridge::call(QStringLiteral("setTableStyle"), { m_tableClassic }));
        host->runScript(Bridge::call(QStringLiteral("setDocLang"), { tab->docLang }));
        host->runScript(Bridge::call(QStringLiteral("setFocusMode"), { m_focusMode }));
        host->runScript(Bridge::call(QStringLiteral("setTypewriter"), { m_typewriter }));
    });

    const QString name = path.isEmpty() ? tr("未命名")
                                        : QFileInfo(path).fileName();
    m_tabbar->addTab(name);
    m_tabbar->setTabToolTip(tabIndex, QDir::toNativeSeparators(path));
    attachTabCloseButton(tabIndex);
    m_tabbar->setCurrentIndex(tabIndex);
    m_stack->setCurrentWidget(t.host);

    // 图片池映射:必须在 append 之后,新 host 才能收到(否则新标签显示不了池内图片)
    syncImgMaps();

    // 内容下发(runScript 在 C++ 与 JS 两级都有就绪门,乱序安全)
    // Only used if the runtime could not register the initial script.
    t.host->runScript(QStringLiteral("if(!window.msInitialState){%1}")
        .arg(Bridge::call(QStringLiteral("setMathMode"), { m_mathMode })
             + Bridge::call(QStringLiteral("setPreferLatex"), {
                 m_mathMode == QLatin1String("markdown")
                     && AppSettings().value(QStringLiteral("preferLatex"), false).toBool() })
             + Bridge::call(QStringLiteral("setContent"), { content })
             + Bridge::call(QStringLiteral("setTheme"), { m_theme })
             + Bridge::call(QStringLiteral("setFontSize"), { m_fontSize })
             + Bridge::call(QStringLiteral("setLineNumbers"), { m_lineNumbers })
             + Bridge::call(QStringLiteral("setTableStyle"), { m_tableClassic })));
    if (!t.docLang.isEmpty())
        t.host->runScript(Bridge::call(QStringLiteral("setDocLang"), { t.docLang }));
    if (m_focusMode)
        t.host->runScript(Bridge::call(QStringLiteral("setFocusMode"), { true }));
    if (m_typewriter)
        t.host->runScript(Bridge::call(QStringLiteral("setTypewriter"), { true }));
    return tabIndex;
}

int MainWindow::findTabByPath(const QString &path) const
{
    if (path.isEmpty())
        return -1;
    const QString canon = QFileInfo(path).absoluteFilePath();
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (!m_tabs[i].path.isEmpty()
            && QFileInfo(m_tabs[i].path).absoluteFilePath().compare(canon, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

int MainWindow::currentTabIndex() const
{
    return m_tabbar->currentIndex();
}

MainWindow::Tab *MainWindow::currentTab()
{
    const int i = currentTabIndex();
    return (i >= 0 && i < m_tabs.size()) ? &m_tabs[i] : nullptr;
}

// 未命名文档落盘路径:标题(已清洗)直接作名,冲突加 -2/-3 序号;
// 没有可用标题(空文档/纯代码围栏开头)回退时间戳+短 UUID,保持唯一
QString MainWindow::uniqueUntitledPath(const QString &title) const
{
    const QString dir = m_files->defaultSaveDir();
    QString name = FileService::sanitizeFileName(title);
    if (name.isEmpty())
        name = QStringLiteral("未命名-%1-%2")
                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")),
                        QUuid::createUuid().toString(QUuid::Id128).left(8));
    QString path = dir + QLatin1Char('/') + name + QStringLiteral(".md");
    for (int i = 2; QFileInfo::exists(path); ++i)
        path = dir + QLatin1Char('/') + name + QLatin1Char('-')
             + QString::number(i) + QStringLiteral(".md");
    return path;
}

// 另存为/导出对话框的默认名:titleHint 平时由页面 firstLine 消息维护,
// 但它有 300ms 防抖 —— 打完字立刻保存时可能还没到。这里同步向页面
// 要一次文档首行(mswFirstLine),保证对话框默认名总是正确的。
// 立即回传时事件循环零等待;页面无响应时 800ms 兜底放弃。
void MainWindow::refreshTitleHint(Tab &tab)
{
    if (!tab.host || !tab.host->isPageReady())
        return;
    const QPointer<WebViewHost> host(tab.host);
    QEventLoop loop;
    QTimer::singleShot(800, &loop, &QEventLoop::quit);
    host->evalWithResult(
        QStringLiteral("window.mswTitleSource ? window.mswTitleSource() : null"),
        [guard = QPointer<QEventLoop>(&loop)](const QString &v) {
            if (!guard) return; // A late response must never touch a dead stack.
            guard->setProperty("result", v);
            guard->quit();
        });
    if (!loop.property("result").isValid())
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    const QString raw = loop.property("result").toString();
    // The nested loop can close/reorder tabs. Re-resolve by host identity.
    if (host && raw.startsWith(QLatin1Char('"')))
        if (auto *liveTab = tabForHost(host))
            liveTab->titleHint = FileService::titleFromMarkdown(unquoteJsonString(raw));
}

MainWindow::Tab *MainWindow::tabForHost(WebViewHost *host)
{
    if (!host) return nullptr; // PDF tabs have no editor host.
    for (Tab &t : m_tabs)
        if (t.host == host)
            return &t;
    return nullptr;
}

int MainWindow::indexOfHost(WebViewHost *host) const
{
    if (!host) return -1;
    for (int i = 0; i < m_tabs.size(); ++i)
        if (m_tabs[i].host == host)
            return i;
    return -1;
}

bool MainWindow::openPath(const QString &path)
{
    if (path.isEmpty())
        return false;
    const int existing = findTabByPath(path);
    if (existing >= 0) {
        m_tabbar->setCurrentIndex(existing);
        return true;
    }
    // PDF 文件走独立阅读器(非 WebView 编辑)
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("pdf")) {
        const int idx = addPdfTab(path);
        return idx >= 0;
    }
    bool ok = false;
    FileService::Encoding enc = FileService::Encoding::Utf8;
    bool crlf = false;
    const QString content = FileService::readFile(path, &ok, &enc, &crlf);
    if (!ok) {
        // 给用户可行动的错误:区分"打不开"与"编码可疑解不动",后者指向
        // 以编码重新打开的自救入口
        QMessageBox::warning(this, tr("打开失败"),
            tr("无法读取文件:\n%1\n\n若文件来自其他编码(如 Big5 / Shift-JIS),"
               "请用「文件 → 以编码重新打开」选择正确编码。").arg(path));
        return false;
    }
    if(addTab(path, content, enc, crlf)<0)return false;
    m_files->pushRecentFile(path);
    m_files->setLastOpenedFile(path);
    statusBar()->showMessage(tr("已打开 %1").arg(QDir::toNativeSeparators(path)), 4000);
    return true;
}

// 以指定编码重新打开当前文档:磁盘文件不动,按显式编码重新解码并重建
// 标签(mtime 基线/编码/行尾全部随之更新)。编辑器里未保存的修改会被丢弃,
// 因此先确认;这是编码嗅探出乱码时唯一的无损自救路径(不写盘就不会毁原稿)
void MainWindow::reopenFileWithEncoding(FileService::Encoding enc)
{
    if (m_flushingSaves) {
        statusBar()->showMessage(tr("正在保存文档，请稍候…"), 3000);
        return;
    }
    Tab *t = currentTab();
    if (!t || !t->host || t->path.isEmpty()) {
        statusBar()->showMessage(tr("请先打开一个 Markdown 文档再使用此功能。"), 3000);
        return;
    }
    static const auto encName = [](FileService::Encoding e) -> QString {
        switch (e) {
        case FileService::Encoding::Utf8Bom: return QStringLiteral("UTF-8(BOM)");
        case FileService::Encoding::Gbk: return QStringLiteral("GBK");
        case FileService::Encoding::Utf16LE: return QStringLiteral("UTF-16 LE");
        case FileService::Encoding::Utf16BE: return QStringLiteral("UTF-16 BE");
        case FileService::Encoding::Utf8:
        default: return QStringLiteral("UTF-8");
        }
    };
    if (t->dirty) {
        const auto ret = QMessageBox::question(this, tr("以编码重新打开"),
            tr("按 %1 重新打开会丢弃编辑器中未保存的修改（磁盘文件不受影响）。继续吗？")
                .arg(encName(enc)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes)
            return;
    }
    bool ok = false, crlf = false;
    const QString content = FileService::readFileWithEncoding(t->path, enc, &ok, &crlf);
    if (!ok) {
        QMessageBox::warning(this, tr("无法解码"),
            tr("按 %1 无法解码该文件，文档保持原样。请换一种编码再试。").arg(encName(enc)));
        return;
    }
    const QString path = t->path;
    WebViewHost *const host = t->host;
    const int idx = indexOfHost(host);
    if (idx < 0)
        return;
    // 无提示关闭旧标签:脏标志已确认丢弃,拦住 closeTab 的保存询问/自动保存
    if (t->autoSave) t->autoSave->stop();
    if (t->autoSaveMax) t->autoSaveMax->stop();
    t->dirty = false;
    t->awaitingContent = false;
    t->closeAfterSave = false;
    t->saveConflict = false;
    t->savingFromAuto = false;
    closeTab(idx);
    const int newIdx = addTab(path, content, enc, crlf);
    if (newIdx < 0) {
        // 容量满等极端情况:文档已关却没重开,必须告知而不是静默消失
        QMessageBox::warning(this, tr("未能重新打开"),
            tr("原文档已关闭，但新标签创建失败（可能已达 8 个标签上限）：\n%1\n"
               "请关闭一个标签后重新打开该文件。").arg(path));
        return;
    }
    m_files->pushRecentFile(path);
    m_files->setLastOpenedFile(path);
    statusBar()->showMessage(tr("已按 %1 重新打开 %2")
                                 .arg(encName(enc), QDir::toNativeSeparators(path)), 5000);
}

// PDF 标签页:独立阅读器(WebViewHost 互斥)
int MainWindow::addPdfTab(const QString &path)
{
    auto *view = new PdfViewWidget(this);
    view->setTheme(m_theme);
    if (!view->load(path)) {
        delete view;
        QMessageBox::warning(this, tr("打开失败"),
            tr("无法读取 PDF 文件:\n%1").arg(path));
        return -1;
    }
    if(!makeRoomForTab()){delete view;return -1;}
    Tab t;
    t.openSequence = ++m_nextTabOpenSequence;
    t.pdf = view;
    m_pdfHeaderControls->addWidget(view->takeReaderToolbar(m_pdfHeaderControls));
    t.path = path;
    const int idx = m_stack->addWidget(view);

    connect(view, &PdfViewWidget::pageChanged, this,
            [this, view](int page, int total) {
        // 状态栏联动(仅当该标签是当前标签)
        const int cur = currentTabIndex();
        if (cur >= 0 && cur < m_tabs.size() && m_tabs[cur].pdf == view && (!m_pwsWindow || m_contentPages->currentWidget()!=m_pwsWindow)) {
            m_statsLabel->setText(tr("第 %1 / %2 页").arg(page + 1).arg(total));
        }
    });
    connect(view, &PdfViewWidget::zoomChanged, this, [this, view](double factor) {
        const auto *tab = currentTab();
        if (tab && tab->pdf == view) updateZoomLabel(factor);
    });
    connect(view,&PdfViewWidget::aiSelectionRequested,this,[this,view,path](const QString &text,int page,bool translate) {
        if(!currentTab() || currentTab()->pdf!=view) return;
        ensureAiDock();
        m_aiDock->requestSelection(text,QFileInfo(path).fileName(),page,translate);
    });
    // PDF 打印工作台，绑定当前文档
    connect(view,&PdfViewWidget::printWorkspaceRequested,this,[this,view,path](const QString &,const QString &title,int page) {
        if(!currentTab() || currentTab()->pdf!=view) return;
        ensurePrintWorkspace(path,title,page);
    });

    const int tabIndex = m_tabs.size();
    m_tabs.append(t);
    const QString name = QFileInfo(path).fileName();
    m_tabbar->addTab(name);
    m_tabbar->setTabToolTip(tabIndex, QDir::toNativeSeparators(path));
    attachTabCloseButton(tabIndex);
    m_tabbar->setCurrentIndex(tabIndex);
    m_stack->setCurrentWidget(view);

    m_files->pushRecentFile(path);
    m_files->setLastOpenedFile(path);
    statusBar()->showMessage(tr("已打开 %1").arg(QDir::toNativeSeparators(path)), 4000);
    return tabIndex;
}

bool MainWindow::makeRoomForTab()
{
    constexpr int maximumTabs=8;
    if(m_reservingTabSlot || m_flushingSaves)return false;
    if(m_tabs.size()<maximumTabs)return true;
    QScopedValueRollback<bool> guard(m_reservingTabSlot,true);
    int oldest=0;
    for(int i=1;i<m_tabs.size();++i)if(m_tabs[i].openSequence<m_tabs[oldest].openSequence)oldest=i;
    const QString oldestId=m_tabs[oldest].aiId;
    QPointer<WebViewHost> host=m_tabs[oldest].host;
    closeTab(oldest);
    auto findOldest=[&]{for(int i=0;i<m_tabs.size();++i)if(m_tabs[i].aiId==oldestId)return i;return -1;};
    oldest=findOldest();
    if(oldest>=0 && host && m_tabs[oldest].closeAfterSave) {
        // A Save choice can be asynchronous. Finish the existing save before
        // admitting the new page, so the live set never briefly grows to nine.
        const bool saved=flushSaves({host});
        oldest=findOldest();
        if(oldest>=0){
            m_tabs[oldest].closeAfterSave=false;
            if(saved && !m_tabs[oldest].dirty)closeTab(oldest);
        }
    }
    if(m_tabs.size()<maximumTabs)return true;
    // 无论哪条拒绝路径都给出可见反馈:静默失败会让用户以为"点了打开没反应"
    if(oldest>=0) {
        statusBar()->showMessage(m_tabs[oldest].saveError.isEmpty()
            ? tr("已保留最早打开的文档，本次不再打开新标签页（最多 8 个）。")
            : tr("最早打开的文档存在未解决的保存问题，请先处理它再打开新文档。"), 5000);
    }
    return false;
}

void MainWindow::newTab()
{
    addTab(QString(), QString());
}

void MainWindow::closeTab(int index)
{
    if (m_flushingSaves || index < 0 || index >= m_tabs.size())
        return;
    if (m_tabs[index].choosingSavePath) return;
    WebViewHost *host=m_tabs[index].host;
    if(host && !m_flushingSaves && m_tabs[index].dirty && m_autoSave) {
        flushSaves({host});
        index=indexOfHost(host);
        if(index<0)return;
    }
    if (m_tabs[index].dirty) {
        if(m_tabs[index].autoSave)m_tabs[index].autoSave->stop();
        const auto ret = UiDialogs::confirmSave(this,m_theme,
            {m_tabs[index].path.isEmpty() ? tr("未命名文档") : QFileInfo(m_tabs[index].path).fileName()},false);
        index = indexOfHost(host);
        if (index < 0) return;
        if (ret == UiDialogs::SaveChoice::Cancel) {
            if (m_autoSave && m_tabs[index].dirty) m_tabs[index].autoSave->start(2000);
            return;
        }
        if (ret == UiDialogs::SaveChoice::Save) {
            // 先立"存完即关"的意图,再走保存:未命名文档要经另存为,
            // 期间内容回传时靠 closeAfterSave 才能真正把标签关掉
            m_tabs[index].closeAfterSave = true;
            if (m_tabs[index].path.isEmpty()) {
                // 未命名文档:先另存为,成功后再走保存关闭流程
                const QString activeId = currentTab() ? currentTab()->aiId : QString();
                m_tabbar->setCurrentIndex(index);
                const bool okAs = saveFileAs();
                for (int i = 0; i < m_tabs.size(); ++i)
                    if (m_tabs[i].aiId == activeId) { m_tabbar->setCurrentIndex(i); break; }
                if (!okAs) {
                    if (auto *live = tabForHost(host)) live->closeAfterSave = false;
                }
                return;
            }
            requestContent(m_tabs[index]);
            return; // 等保存回传后真正关闭
        }
    }
    Tab &t = m_tabs[index];
    if (t.autoSave) t.autoSave->stop();
    if (m_exportSource == host && m_exportKind >= 0) resetExport();
    // 立即关闭(记录到重开栈)
    if (!t.path.isEmpty())
        m_closedFiles.append(t.path);
    QWidget *page = t.pdf ? static_cast<QWidget *>(t.pdf)
                          : static_cast<QWidget *>(t.host);
    if(t.pdf) {
        QWidget *controls=t.pdf->readerToolbar();
        m_pdfHeaderControls->removeWidget(controls);
        controls->hide();
        controls->setParent(t.pdf); // Keep toolbar lifetime tied to its reader.
    }
    m_tabs.removeAt(index);
    m_tabbar->removeTab(index);
    m_stack->removeWidget(page);
    page->deleteLater();

    if (m_tabs.isEmpty() && !m_shuttingDown) {
        addTab(QString(), QString()); // 至少保留一个标签
    } else if (currentTabIndex() >= m_tabs.size()) {
        m_tabbar->setCurrentIndex(m_tabs.size() - 1);
    }
    updateTitle();
    // 关闭的是当前标签时,状态栏还显示着被关文档的统计/缩放,切到
    // 相邻标签后要同步一次(currentChanged 不会为此再触发)
    syncStatusFromTab();
}

void MainWindow::switchTab(int index)
{
    if(m_zoomLabel)m_zoomLabel->show();
    if(m_saveLabel)m_saveLabel->show();
    if (m_contentPages) m_contentPages->setCurrentIndex(0);
    const bool pdfTab=index>=0 && index<m_tabs.size() && m_tabs[index].pdf;
    if(m_quickOpenAction)m_quickOpenAction->setShortcut(pdfTab?QKeySequence():QKeySequence(QStringLiteral("Ctrl+P")));
    if (m_pdfPrintAction) m_pdfPrintAction->setEnabled(pdfTab);
    if (m_printDocAction) m_printDocAction->setEnabled(!pdfTab);
    // 导出仅对 Markdown 标签有意义;PDF 标签下此前点击静默无反应
    if (auto *ex = menuBar()->findChild<QMenu *>(QStringLiteral("exportMenu")))
        ex->setEnabled(!pdfTab);
    // AI 写入积压重放:流式写入期间切走的标签,切回后按序补发
    if (!pdfTab)
        flushPendingAiWrites();
    if (m_pdfPrintButton) m_pdfPrintButton->setVisible(pdfTab);
    if(m_pdfHeaderControls){
        if(pdfTab)m_pdfHeaderControls->setCurrentWidget(m_tabs[index].pdf->readerToolbar());
        m_pdfHeaderControls->setVisible(pdfTab);
    }
    if (index < 0 || index >= m_tabs.size())
        return;
    const Tab &t = m_tabs[index];
    if (t.pdf) {
        if (!m_pdfActive) m_outlineBeforePdf = m_outline->isVisible();
        m_pdfActive = true;
        m_outline->hide();
        m_stack->setCurrentWidget(t.pdf);
        t.pdf->setFocus();
        updateTitle();
        // PDF 标签状态栏显示页码
        m_statsLabel->setText(tr("第 %1 / %2 页")
                                  .arg(t.pdf->currentPage() + 1)
                                  .arg(t.pdf->pageCount()));
        m_modeLabel->setText(tr("PDF 阅读"));
        updateSaveIndicator(false);
        return;
    }
    if (m_pdfActive) m_outline->setVisible(m_outlineBeforePdf);
    m_pdfActive = false;
    m_stack->setCurrentWidget(t.host);
    updateTitle();
    syncStatusFromTab();
    // 请求该文档重推统计与大纲(否则侧栏还停留在上一个标签的内容)
    m_tabs[index].host->runScript(QStringLiteral("window.msbridge.refresh()"));
    m_tabs[index].host->runScript(QStringLiteral("window.msbridge.focus()"));
}

// Neutral close buttons stay readable in all themes.
void MainWindow::attachTabCloseButton(int index)
{
    auto *btn = new QToolButton(m_tabbar);
    btn->setObjectName(QStringLiteral("tabClose"));
    btn->setFixedSize(22, 22);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(tr("关闭标签页 (Ctrl+W)"));
    btn->setAccessibleName(tr("关闭标签页"));
    btn->setText(QStringLiteral("×"));
    btn->setAutoRaise(true);

    // 点击关闭:按钮在标签里的位置可能因拖动变化,实时取
    connect(btn, &QToolButton::clicked, this, [this, btn] {
        for (int i = 0; i < m_tabbar->count(); ++i) {
            if (m_tabbar->tabButton(i, QTabBar::RightSide) == btn) {
                closeTab(i);
                return;
            }
        }
    });

    m_tabbar->setTabButton(index, QTabBar::RightSide, btn);
}

void MainWindow::applyDocDir(Tab &tab)
{
    const QString dir = tab.path.isEmpty() ? (tab.docDir.isEmpty() ? m_files->defaultSaveDir() : tab.docDir)
                                          : QFileInfo(tab.path).absolutePath();
    if (!tab.docHost.isEmpty() && tab.docDir == dir) return;
    // 每次生成新主机名再映射:避免"变更既有映射对当前页可能不生效"的限制
    tab.docHost = QStringLiteral("doc%1.local").arg(++m_docHostSeq);
    tab.docDir = dir;
    tab.imageMappings.append({tab.docHost, tab.docDir});
    if (!tab.docDir.isEmpty())
        tab.host->addHostMapping(tab.docHost, tab.docDir);
    tab.host->runScript(Bridge::call(QStringLiteral("setDocHost"), { tab.docHost }));
}

// 还原:JS 显示层会把 C:\... 改写成 https://imgpoolN.local/...,
// Vditor 内部随之被污染;落盘/导出前统一换回绝对路径
QString MainWindow::restoreImagePaths(const Tab &tab, QString md) const
{
    // 显示层把 ./assets/x.png 改写成 https://docN.local/assets/x.png,
    // 落盘时还原回 ./ 相对路径(保持文档可移植)
    for (const auto &mapping : tab.imageMappings)
        md.replace(QStringLiteral("https://") + mapping.first + QLatin1Char('/'),
                   QStringLiteral("./"));
    // 历史遗留的中央池绝对路径图片:还原为原生绝对路径
    for (const ImgMap &m : m_imgMaps) {
        const QString nativePrefix = QDir::toNativeSeparators(m.dir) + QChar(u'\\');
        md.replace(QStringLiteral("https://") + m.host + QLatin1Char('/'), nativePrefix);
    }
    return md;
}

bool MainWindow::copyImageAssets(Tab &tab, const QString &markdown, const QString &rawMarkdown,
                                const QString &path, QString *error) const
{
    const QDir target(QFileInfo(path).absolutePath());
    bool changedDirectory = false;
    for (const auto &mapping : tab.imageMappings)
        if (QDir(mapping.second).absolutePath().compare(target.absolutePath(), Qt::CaseInsensitive) != 0)
            changedDirectory = true;
    if (!changedDirectory) return true;
    // Only app-created images: names cannot contain paths or Markdown syntax.
    static const QRegularExpression asset(QString::fromLatin1(
        R"RE((?:!\[(?:\\.|[^\]\\\r\n])*\]\(\s*<?|\bsrc\s*=\s*["']|(?:^|\n)[ \t]{0,3}\[(?:\\.|[^\]\\\r\n])+\]:[ \t]*<?)(?:\./)?(assets/image-[A-Za-z0-9.-]+)(?=[\s)>"']))RE"));
    auto matches = asset.globalMatch(markdown);
    QSet<QString> copied;
    while (matches.hasNext()) {
        const QString relative = matches.next().captured(1);
        if (copied.contains(relative)) continue;
        copied.insert(relative);
        const QString dest = target.filePath(relative);
        QString source;
        // A rendered image carries its precise root; don't guess from another
        // folder if the editor already points at the destination document.
        for (const auto &mapping : tab.imageMappings) {
            if (rawMarkdown.contains(QStringLiteral("https://") + mapping.first + QLatin1Char('/') + relative)) {
                source = QDir(mapping.second).filePath(relative); break;
            }
        }
        if (source.isEmpty()) {
            const QString candidate = QDir(tab.docDir).filePath(relative);
            if (QFileInfo::exists(candidate)) source = candidate;
        }
        if (source.isEmpty()) {
            for (auto it = tab.imageMappings.crbegin(); it != tab.imageMappings.crend(); ++it) {
                if (QDir(it->second).absolutePath().compare(target.absolutePath(), Qt::CaseInsensitive) == 0) continue;
                const QString candidate = QDir(it->second).filePath(relative);
                if (QFileInfo::exists(candidate)) { source = candidate; break; }
            }
        }
        if (source.isEmpty()) continue; // Existing broken links remain editable.
        if (QFileInfo(source).absoluteFilePath().compare(QFileInfo(dest).absoluteFilePath(), Qt::CaseInsensitive) == 0) continue;
        const QString cacheKey = source + QLatin1Char('\n') + dest;
        if (QFileInfo::exists(dest)) {
            if (tab.copiedImageTargets.contains(cacheKey)) continue;
            QFile original(source), existing(dest);
            QCryptographicHash a(QCryptographicHash::Sha256), b(QCryptographicHash::Sha256);
            if (original.open(QIODevice::ReadOnly) && existing.open(QIODevice::ReadOnly)
                && original.size() == existing.size() && a.addData(&original) && b.addData(&existing)
                && a.result() == b.result()) {
                tab.copiedImageTargets.insert(cacheKey); continue;
            }
            *error = tr("目标目录已有不同内容的同名图片: %1。请另选保存目录，原图未被覆盖。").arg(dest);
            return false;
        }
        QFile input(source);
        QSaveFile output(dest);
        if (!target.mkpath(QStringLiteral("assets")) || !input.open(QIODevice::ReadOnly)
            || !output.open(QIODevice::WriteOnly)) {
            *error = tr("无法复制图片到 %1，原图保留在 %2").arg(dest, source); return false;
        }
        while (!input.atEnd()) {
            const QByteArray bytes = input.read(1024 * 1024);
            if (input.error() != QFile::NoError || output.write(bytes) != bytes.size()) {
                *error = tr("复制图片失败: %1").arg(source); return false;
            }
        }
        if (!output.commit()) { *error = tr("无法保存图片: %1").arg(dest); return false; }
        tab.copiedImageTargets.insert(cacheKey);
    }
    return true;
}

// 标签文字(含 ● 脏标记):所有改标签名的路径都走这里,
// 避免"另存为"把 ● 抹掉(旧实现直接 setTabText 会丢标记)
void MainWindow::updateTabText(int index)
{
    if (index < 0 || index >= m_tabs.size() || index >= m_tabbar->count())
        return;
    const Tab &t = m_tabs[index];
    const QString name = t.path.isEmpty() ? tr("未命名")
                                         : QFileInfo(t.path).fileName();
    m_tabbar->setTabText(index, t.dirty ? QStringLiteral("● ") + name : name);
}

void MainWindow::markDirty(int index, bool dirty)
{
    if (index < 0 || index >= m_tabs.size())
        return;
    if (m_tabs[index].dirty == dirty) {
        if(index==currentTabIndex())updateSaveIndicator(dirty);
        return;
    }
    m_tabs[index].dirty = dirty;
    if (dirty) {
        if (!m_tabs[index].dirtySince.isValid())
            m_tabs[index].dirtySince = QDateTime::currentDateTime();
        if (m_autoSave && m_tabs[index].autoSaveMax && !m_tabs[index].saveConflict)
            m_tabs[index].autoSaveMax->start(30 * 1000);
    } else {
        // 一次成功保存:清空脏起点、停掉兜底定时器,同时解除外部修改冲突
        // 暂停(用户已经用一次显式保存对磁盘基线表态)
        m_tabs[index].dirtySince = QDateTime();
        if (m_tabs[index].autoSaveMax) m_tabs[index].autoSaveMax->stop();
        m_tabs[index].saveConflict = false;
        m_tabs[index].savingFromAuto = false;
    }
    updateTabText(index);   // 标签文字同步显示/隐藏 ●(与窗口标题一致)
    if (index == currentTabIndex()) {
        updateTitle();
        updateSaveIndicator(dirty);   // 状态栏:未保存红 / 已保存白
    }
}


void MainWindow::updateTitle()
{
    const int i = currentTabIndex();
    if (i < 0 || i >= m_tabs.size()) {
        setWindowTitle(QStringLiteral("Mswrite"));
        return;
    }
    const Tab &t = m_tabs[i];
    const QString name = t.path.isEmpty() ? tr("未命名")
                                         : QFileInfo(t.path).fileName();
    setWindowTitle(QStringLiteral("%1%2 — Mswrite")
                       .arg(name, t.dirty ? QStringLiteral(" ●") : QString()));
}

void MainWindow::syncStatusFromTab()
{
    const Tab *t = currentTab();
    if (!t)
        return;
    if (t->pdf) {
        // PDF 标签:状态栏显示页码,不是文字统计
        m_statsLabel->setText(tr("第 %1 / %2 页")
                                  .arg(t->pdf->currentPage() + 1)
                                  .arg(t->pdf->pageCount()));
        m_modeLabel->setText(tr("PDF 阅读"));
        return;
    }
    m_statsLabel->setText(t->stats.isEmpty() ? QStringLiteral("    ") : t->stats);
    m_modeLabel->setText(modeLabelText(t->mode));
    updateSaveIndicator(t->dirty);
    updateZoomLabel(t->zoom);   // 切标签:缩放胶囊跟随该标签
}

// 状态栏保存指示:已保存=白色加粗 / 未保存=红色加粗
// 状态栏缩放胶囊:显示当前标签的缩放百分比;100% 灰色低调,非 100% 蓝色
void MainWindow::updateZoomLabel(double factor)
{
    if (!m_zoomLabel)
        return;
    const int pct = qRound(factor * 100);
    m_zoomLabel->setText(QStringLiteral("%1%").arg(pct));
    m_zoomLabel->setStyleSheet(QStringLiteral(
        "padding:2px 9px; margin-right:4px; border-radius:5px; color:%1; background:%2;")
        .arg(m_theme == QLatin1String("dark") ? "#a3adbd" : "#52637a",
             qFuzzyCompare(factor, 1.0) ? "transparent" : m_theme == QLatin1String("dark") ? "#253e5e" : "#e1edff"));
    m_zoomLabel->setToolTip(tr("页面缩放 %1%(Ctrl+滚轮调节,点击回到 100%)").arg(pct));
}

// Keep saved state quiet; unsaved content remains clearly marked in both themes.
void MainWindow::updateSaveIndicator(bool dirty)
{
    if (!m_saveLabel)
        return;
    const Tab *tab=currentTab();
    const QString text = tab && tab->pdf ? tr("PDF 只读")
        : tab && !tab->saveError.isEmpty() ? tr("保存失败 · 点击重试")
        : tab && tab->awaitingContent ? tr("正在保存…")
        : dirty ? (m_autoSave ? tr("等待自动保存…") : tr("未保存 · 自动保存已关闭"))
        : tab && tab->path.isEmpty() ? tr("新文档") : tr("✓ 已保存");
    m_saveLabel->setText(text);
    m_saveLabel->setToolTip(tab && !tab->saveError.isEmpty() ? tab->saveError
        : tab && !tab->path.isEmpty() ? tr("保存位置：%1").arg(QDir::toNativeSeparators(tab->path))
        : tr("新文档停笔 2 秒后自动保存到：%1").arg(QDir::toNativeSeparators(m_files->defaultSaveDir())));
    m_saveLabel->setStyleSheet(QStringLiteral(
        "padding:2px 9px; margin-right:4px; border-radius:5px; color:%1; background:%2;")
        .arg(dirty ? (m_theme == QLatin1String("dark") ? "#ffd19b" : "#955511")
                   : (m_theme == QLatin1String("dark") ? "#9bb8a9" : "#527465"),
             dirty ? (m_theme == QLatin1String("dark") ? "#503719" : "#fff1dc") : "transparent"));
}

// ---------------------------------------------------------------------------
// 文件操作
// ---------------------------------------------------------------------------

void MainWindow::openFile()
{
    const Tab *t = currentTab();
    const QString dir = (t && !t->path.isEmpty()) ? QFileInfo(t->path).absolutePath()
                                                  : m_files->lastWorkspace();
    const QString path = QFileDialog::getOpenFileName(this, tr("打开"), dir,
        FileService::markdownFilters().join(QStringLiteral(";;")));
    if (!path.isEmpty())
        openPath(path);
}

void MainWindow::openFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("打开工作区文件夹"),
                                                           m_files->lastWorkspace());
    if (dir.isEmpty())
        return;
    m_workspace = dir;
    m_files->setLastWorkspace(dir);
    statusBar()->showMessage(
        tr("工作区已设为 %1(Ctrl+Shift+F 可全库搜索,Ctrl+P 可快速打开)").arg(dir), 4000);
}

void MainWindow::quickOpen()
{
    QuickOpenDialog dlg(m_files->recentFiles(), m_workspace, this);
    if (dlg.exec() == QDialog::Accepted && !dlg.selectedPath().isEmpty())
        openPath(dlg.selectedPath());
}

bool MainWindow::saveFile()
{
    Tab *t = currentTab();
    if (!t)
        return false;
    if (t->pdf)
        return true; // PDF 是只读的,无保存操作
    if (t->path.isEmpty())
        return saveFileAs();
    if (t->awaitingContent)
        return true; // 已在请求中
    requestContent(*t);
    return true;
}

bool MainWindow::saveFileAs()
{
    Tab *t = currentTab();
    if (!t)
        return false;
    if (t->pdf) {
        const QString sourcePath = t->path;
        const QString dest = QFileDialog::getSaveFileName(this, tr("PDF 另存为"), sourcePath, tr("PDF (*.pdf)"));
        if (dest.isEmpty()) return false;
        if (QFileInfo(dest).absoluteFilePath() == QFileInfo(sourcePath).absoluteFilePath()) return true;
        QFile source(sourcePath);
        QSaveFile target(dest);
        if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly)) {
            // 静默失败会让菜单看起来"点了没反应":至少在状态栏说明原因
            statusBar()->showMessage(
                tr("PDF 另存为失败:无法读取源文件或目标不可写(%1)。").arg(dest), 5000);
            return false;
        }
        while (!source.atEnd()) {
            const QByteArray data = source.read(1024 * 1024);
            if (source.error() != QFile::NoError || target.write(data) != data.size()) {
                statusBar()->showMessage(tr("PDF 另存为失败:写入中断(%1)。").arg(dest), 5000);
                return false;
            }
        }
        if (!target.commit()) {
            statusBar()->showMessage(tr("PDF 另存为失败:无法完成写入(%1)。").arg(dest), 5000);
            return false;
        }
        statusBar()->showMessage(tr("PDF 已另存为 %1").arg(dest), 4000);
        return true;
    }
    const QPointer<WebViewHost> selfHost(t->host);
    if (t->choosingSavePath) return false;
    t->choosingSavePath = true;
    const auto restoreAutoSave = qScopeGuard([this, selfHost] {
        if (auto *live = selfHost ? tabForHost(selfHost) : nullptr) {
            live->choosingSavePath = false;
            if (m_autoSave && live->dirty && !live->awaitingContent) live->autoSave->start(2000);
        }
    });
    // Do not let a pending automatic save close this tab or change its path
    // while the Save As dialog is running its nested event loop.
    const bool closeAfterSave = t->closeAfterSave;
    t->closeAfterSave = false;
    t->autoSave->stop();
    // 等在途自动保存结束再取内容,避免回包竞态;但 flush 失败(原文件被锁/
    // 权限等)不拦另存为 —— "另存到别处"正是保存失败时的正确自救动作
    if (t->awaitingContent) flushSaves({selfHost});
    t = selfHost ? tabForHost(selfHost) : nullptr;
    if (!t) return false;
    QString suggested = t->path;
    if (suggested.isEmpty()) {
        // 新建文档:默认名取文档开头正文;firstLine 消息未到时同步兜底取一次
        // (打完字立刻 Ctrl+S 也能拿到正确默认名)。保存目录默认 MSWriteData/documents
        refreshTitleHint(*t);
        t = selfHost ? tabForHost(selfHost) : nullptr;
        if (!t) return false;
        suggested = m_files->defaultSaveDir() + QLatin1Char('/')
                  + (t->titleHint.isEmpty() ? tr("未命名") : t->titleHint)
                  + QStringLiteral(".md");
    }
    QString path = QFileDialog::getSaveFileName(this, tr("另存为"), suggested,
        tr("Markdown 文档 (*.md *.markdown *.mdown *.txt);;所有文件 (*.*)"));
    t = selfHost ? tabForHost(selfHost) : nullptr;
    if (!t) return false;
    if (path.isEmpty()) {
        if (m_autoSave && t->dirty) t->autoSave->start(2000);
        return false;
    }
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".md");

    // 另存为到"另一个已打开标签"的路径:直接覆盖会让两个标签指向同一文件,
    // 之后两边各自保存互相踩。先关掉那个已开标签。
    int existing = findTabByPath(path);
    if (existing >= 0 && m_tabs[existing].host != selfHost) {
        if (m_tabs[existing].dirty) {
            const auto ret = QMessageBox::question(this, tr("文件已打开"),
                tr("「%1」已在另一个标签中打开且有未保存更改。\n"
                   "关闭那个标签并覆盖吗?").arg(QFileInfo(path).fileName()),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (ret != QMessageBox::Yes)
                return false;
            t = selfHost ? tabForHost(selfHost) : nullptr;
            if (!t) return false;
        }
        // 用户已确认覆盖:不要再走 closeTab 的保存询问,否则弹两次。
        // host 指针先记下 —— closeTab 会挪动 QVector,旧 Tab* 立刻失效。
        existing = findTabByPath(path);
        if (existing >= 0 && m_tabs[existing].host != selfHost) {
            if (m_tabs[existing].choosingSavePath) return false;
            m_tabs[existing].dirty = false;
            m_tabs[existing].awaitingContent = false;
            m_tabs[existing].closeAfterSave = false;
            closeTab(existing);
        }
        t = tabForHost(selfHost);
        if (!t)
            return false;
    }

    const int idx = indexOfHost(t->host);
    const QString oldPath = t->path;   // 写盘失败时回滚用
    t->path = path;
    t->closeAfterSave = closeAfterSave;
    // 未命名时设的文档默认语言随另存为落到新路径
    if (!t->docLang.isEmpty())
        AppSettings().setValue(QStringLiteral("doclang/") + path, t->docLang);
    // The displayed image root changes only after the assets and document are saved.
    updateTabText(idx);     // 保留 ● 脏标记(此刻尚未落盘)
    m_tabbar->setTabToolTip(idx, QDir::toNativeSeparators(path));
    updateTitle();
    // 最近文件/下次启动恢复的路径:等写盘成功后再登记(见 content 回包),
    // 否则另存失败后标签、最近列表和 lastFile 全指向一个不存在的文件
    requestContent(*t);
    t->pendingSaveAsPath = path;
    t->pendingSaveAsOld = oldPath;
    return true;
}

void MainWindow::requestContent(Tab &tab)
{
    if (tab.awaitingContent || !tab.host)
        return;
    tab.awaitingContent = true;
    tab.saveError.clear();
    tab.autoSave->stop();
    const int request=++tab.saveRequest;
    tab.host->runScript(QStringLiteral("window.msbridge.requestContent(%1)").arg(request));
    if(currentTab()==&tab)updateSaveIndicator(tab.dirty);
    QTimer::singleShot(8000,this,[this,host=QPointer<WebViewHost>(tab.host),request] {
        auto *tab=host ? tabForHost(host) : nullptr;
        if(!tab || !tab->awaitingContent || tab->saveRequest!=request)return;
        tab->awaitingContent=false;tab->closeAfterSave=false;
        tab->savingFromAuto=false;
        tab->saveError=tr("编辑器未响应，内容尚未保存。请按 Ctrl+S 重试。");
        markDirty(indexOfHost(host),true);
        statusBar()->showMessage(tab->saveError);
    });
}

bool MainWindow::flushSaves(const QVector<WebViewHost *> &hosts)
{
    if(m_flushingSaves)return false;
    m_flushingSaves=true;
    for(auto *host:hosts)if(auto *tab=tabForHost(host)) {
        if(tab->dirty)requestContent(*tab);
    }
    QEventLoop loop;
    QTimer poll;poll.setInterval(25);
    connect(&poll,&QTimer::timeout,&loop,[&] {
        for(auto *host:hosts)if(auto *tab=tabForHost(host);tab && tab->awaitingContent)return;
        loop.quit();
    });
    // 冻结期间的可见反馈:嵌套循环排除用户输入,页面慢时窗口像"卡死",
    // 至少让用户知道正在保存而不是没反应
    statusBar()->showMessage(tr("正在保存未保存的文档…"));
    poll.start();QTimer::singleShot(kSaveWaitMs,&loop,&QEventLoop::quit);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    m_flushingSaves=false;
    for(auto *host:hosts)if(auto *tab=tabForHost(host);tab && (tab->dirty || tab->awaitingContent))return false;
    return true;
}

void MainWindow::openFileFromArg(const QString &path)
{
    if (!path.isEmpty() && QFileInfo::exists(path))
        openPath(QDir::cleanPath(path));
}

// ---------------------------------------------------------------------------
// 菜单 / 状态栏
// ---------------------------------------------------------------------------

void MainWindow::buildMenus()
{
    QMenu *file = menuBar()->addMenu(tr("文件(&F)"));
    file->addAction(tr("新建标签页(&T)"), QKeySequence(QStringLiteral("Ctrl+N")),
                    this, &MainWindow::newTab);
    file->addAction(tr("新建窗口(&W)..."), QKeySequence(QStringLiteral("Ctrl+Shift+N")),
                    this, &MainWindow::newWindow);
    m_quickOpenAction = file->addAction(tr("快速打开(&P)..."), QKeySequence(QStringLiteral("Ctrl+P")),
                    this, &MainWindow::quickOpen);
    m_pdfPrintAction = file->addAction(tr("打印当前 PDF…"), QKeySequence(QStringLiteral("Ctrl+Alt+P")), this, [this] {
        const Tab *tab=currentTab();
        if(tab && tab->pdf) ensurePrintWorkspace(tab->pdf->path(),QFileInfo(tab->pdf->path()).fileName(),tab->pdf->currentPage());
        else statusBar()->showMessage(tr("请先打开 PDF 文档。"),3000);
    });
    m_pdfPrintAction->setShortcuts({QKeySequence::Print,QKeySequence(QStringLiteral("Ctrl+Alt+P"))});
    m_pdfPrintAction->setObjectName(QStringLiteral("printCurrentPdf"));
    m_pdfPrintAction->setIconText(tr("打印 PDF"));
    m_pdfPrintAction->setToolTip(tr("打印当前 PDF (Ctrl+P)"));
    m_pdfPrintAction->setShortcutContext(Qt::WindowShortcut);
    m_pdfPrintAction->setEnabled(false);
    // 打印 Markdown 文档:复用导出通道(隐藏导出页渲染完成后调起系统打印
    // 对话框,Chromium 打印预览)。PDF 标签没有编辑宿主,切换时禁用
    m_printDocAction = file->addAction(tr("打印当前文档…"), this, [this] {
        Tab *t = currentTab();
        if (t && t->host)
            requestExport(kExportPrint);
        else
            statusBar()->showMessage(tr("请先打开要打印的 Markdown 文档。"), 3000);
    });
    file->addAction(tr("打开(&O)..."), QKeySequence::Open, this, &MainWindow::openFile);
    file->addAction(tr("打开文件夹(&W)..."), QKeySequence(QStringLiteral("Ctrl+Shift+O")),
                    this, &MainWindow::openFolder);
    file->addSeparator();
    file->addAction(tr("保存(&S)"), QKeySequence::Save, this, &MainWindow::saveFile);
    file->addAction(tr("另存为(&A)..."), QKeySequence::SaveAs, this, &MainWindow::saveFileAs);
    // 以编码重新打开:编码嗅探(Big5/Shift-JIS 等落 GBK 分支)出乱码时的
    // 自救入口 —— 磁盘文件不动,只换解码方式重建标签
    QMenu *reopenEnc = file->addMenu(tr("以编码重新打开(&E)"));
    for (const auto &item : QList<QPair<QString, FileService::Encoding>>{
             { tr("UTF-8"), FileService::Encoding::Utf8 },
             { tr("UTF-8(带 BOM)"), FileService::Encoding::Utf8Bom },
             { tr("GBK / GB18030"), FileService::Encoding::Gbk },
             { tr("UTF-16 LE"), FileService::Encoding::Utf16LE },
             { tr("UTF-16 BE"), FileService::Encoding::Utf16BE } }) {
        reopenEnc->addAction(item.first, this, [this, e = item.second] {
            reopenFileWithEncoding(e);
        });
    }
    file->addSeparator();
    QMenu *recent = file->addMenu(tr("最近文件(&R)"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent] {
        recent->clear();
        const QStringList files = m_files->recentFiles();
        if (files.isEmpty()) {
            QAction *empty = recent->addAction(tr("(空)"));
            empty->setEnabled(false);
            return;
        }
        for (const QString &f : files) {
            const QFileInfo fi(f);
            recent->addAction(fi.fileName()
                                  + QStringLiteral("  (")
                                  + QDir::toNativeSeparators(fi.absolutePath())
                                  + QStringLiteral(")"),
                              this, [this, f] { openPath(f); });
        }
    });
    file->addSeparator();
    file->addAction(tr("重新打开关闭的文件(&R)"), QKeySequence(QStringLiteral("Ctrl+Shift+T")),
                    this, &MainWindow::reopenClosedFile);
    file->addSeparator();
    file->addAction(tr("偏好设置(&S)..."), QKeySequence(QStringLiteral("Ctrl+,")),
                    this, &MainWindow::showPrefs);
    file->addSeparator();
    file->addAction(tr("关闭标签页(&C)"), QKeySequence(QStringLiteral("Ctrl+W")), this, [this] {
        closeTab(currentTabIndex());
    });
    file->addAction(tr("退出(&Q)"), QKeySequence(QStringLiteral("Ctrl+Q")), this, &MainWindow::close);

    QMenu *edit = menuBar()->addMenu(tr("编辑(&E)"));
    // 撤销/重做必须走 Vditor 自己的撤销栈:document.execCommand('undo') 在
    // IR(contenteditable)里绕过它、实测静默失败,而真实 Ctrl+Z 由 Vditor
    // 的 keydown 处理器接管(vditor.undo.undo/redo)。菜单要和按键同一条路
    edit->addAction(tr("撤销(&U)"), QKeySequence::Undo, this, [this] {
        Tab *t = currentTab();
        if (t && t->host) t->host->runScript(QStringLiteral(
            "try{window.msbridge.editUndo()}catch(e){document.execCommand('undo')}")); });
    edit->addAction(tr("重做(&R)"), QKeySequence::Redo, this, [this] {
        Tab *t = currentTab();
        if (t && t->host) t->host->runScript(QStringLiteral(
            "try{window.msbridge.editRedo()}catch(e){document.execCommand('redo')}")); });
    edit->addSeparator();
    edit->addAction(tr("剪切(&T)"), QKeySequence::Cut, this, [this] {
        Tab *t = currentTab();
        if (t && t->host) t->host->runScript(QStringLiteral("document.execCommand('cut')")); });
    edit->addAction(tr("复制(&C)"), QKeySequence::Copy, this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->copySelection();
        else if (t && t->host) t->host->runScript(QStringLiteral("document.execCommand('copy')")); });
    edit->addAction(tr("粘贴(&P)"), QKeySequence::Paste, this, &MainWindow::pasteFromClipboard);
    edit->addSeparator();
    edit->addAction(tr("全选(&A)"), QKeySequence::SelectAll, this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->selectAll();
        else if (t && t->host) t->host->runScript(QStringLiteral("window.msbridge.selectAll()")); });

    QMenu *view = menuBar()->addMenu(tr("视图(&V)"));
    view->addAction(tr("切换源码模式(&S)"), QKeySequence(QStringLiteral("Ctrl+/")),
                    this, &MainWindow::toggleSourceMode);
    view->addAction(tr("放大页面(&B)"), QKeySequence(QStringLiteral("Ctrl+=")), this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->zoomIn();
        else if (t) applyZoom(*t, t->zoom + 0.05);
    });
    view->addAction(tr("缩小页面(&X)"), QKeySequence(QStringLiteral("Ctrl+-")), this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->zoomOut();
        else if (t) applyZoom(*t, t->zoom - 0.05);
    });
    view->addAction(tr("重置页面缩放(&Z)"), QKeySequence(QStringLiteral("Ctrl+0")), this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->zoomFitWidth();
        else if (t) applyZoom(*t, 1.0);
    });
    view->addSeparator();
    view->addAction(tr("放大字号(&I)"), QKeySequence(QStringLiteral("Ctrl+Alt+=")), this, [this] { changeFontSize(+1); });
    view->addAction(tr("缩小字号(&S)"), QKeySequence(QStringLiteral("Ctrl+Alt+-")), this, [this] { changeFontSize(-1); });
    view->addAction(tr("重置字号(&R)"), QKeySequence(QStringLiteral("Ctrl+Alt+0")), this, [this] { changeFontSize(0); });
    view->addSeparator();
    QAction *focusAct = view->addAction(tr("专注模式(&F)"));
    focusAct->setCheckable(true);
    QAction *typewriterAct = view->addAction(tr("打字机模式(&W)"));
    typewriterAct->setCheckable(true);
    view->addSeparator();
    // 旧版这里同时存在「大纲(&O)」和「大纲面板(&O)」两个同名同助记符项
    // (同一个切换动作),保留带快捷键的一个即可
    view->addAction(tr("查找(&F)"), QKeySequence(QStringLiteral("Ctrl+F")), this, [this] {
        Tab *t = currentTab();
        if (t && t->pdf) t->pdf->startSearch();
        else if (t && t->host) t->host->runScript(QStringLiteral("window.msbridge.openFind()"));
    });
    view->addAction(tr("全局搜索(&G)"), QKeySequence(QStringLiteral("Ctrl+Shift+F")),
                    this, &MainWindow::globalSearch);
    view->addSeparator();
    view->addAction(tr("大纲面板(&O)"), QKeySequence(QStringLiteral("Ctrl+Shift+1")),
                    this, &MainWindow::toggleOutlinePanel);
    view->addAction(tr("文档列表(&D)"), QKeySequence(QStringLiteral("Ctrl+Shift+2")),
                    this, &MainWindow::quickOpen);
    view->addSeparator();
    view->addAction(tr("全屏(&F)"), QKeySequence(QStringLiteral("F11")),
                    this, &MainWindow::toggleFullscreen);
    // 开发者工具:隐藏功能。默认从菜单里藏起来、无快捷键,DevTools 全局禁用;
    // Ctrl+~ 验证密码解锁后,菜单项才显示出来(见 promptDevMode)
    m_devToolsAction = view->addAction(tr("开发者工具(&V)"),
                    this, &MainWindow::openDevTools);
    m_devToolsAction->setVisible(false);

    QMenu *exportMenu = menuBar()->addMenu(tr("导出(&X)"));
    exportMenu->setObjectName(QStringLiteral("exportMenu"));   // PDF 标签下整单禁用(与打印当前文档一致)
    exportMenu->addAction(tr("HTML(&H)..."), QKeySequence(QStringLiteral("Ctrl+Shift+E")), this, &MainWindow::exportHtml);
    exportMenu->addAction(tr("HTML 无样式(&N)..."), this, [this] { requestExport(kExportHtmlBare); });
    exportMenu->addAction(tr("PDF(&P)..."), QKeySequence(QStringLiteral("Ctrl+Shift+P")), this, &MainWindow::exportPdf);
    exportMenu->addAction(tr("Word 文档(&W)..."), QKeySequence(QStringLiteral("Ctrl+Shift+W")), this, &MainWindow::exportWord);
    exportMenu->addAction(tr("纯文本 TXT(&T)..."), this, [this] { requestExport(kExportText); });
    exportMenu->addAction(tr("图片 PNG(&I)..."), this, [this] { requestExport(kExportImage); });

    QMenu *theme = menuBar()->addMenu(tr("主题(&M)"));
    const QList<QPair<QString, QString>> themeDefs = {
        { QStringLiteral("light"), tr("浅色(&L) — GitHub") },
        { QStringLiteral("dark"),  tr("夜间(&D) — Dark") },
        { QStringLiteral("paper"), tr("纸白(&W) — WeChat") },
    };
    QActionGroup *themes = new QActionGroup(this);
    for (const auto &d : themeDefs) {
        QAction *act = theme->addAction(d.second);
        act->setCheckable(true);
        act->setChecked(d.first == m_theme);
        themes->addAction(act);
        const QString id = d.first;
        connect(act, &QAction::triggered, this, [this, id] { applyTheme(id); });
    }

    // ---------- 设置菜单(帮助之前) ----------
    QMenu *settings = menuBar()->addMenu(tr("设置(&S)"));
    m_mathModeAction = settings->addAction(tr("MathJax 公式模式"));
    m_mathModeAction->setObjectName(QStringLiteral("mathMode"));
    m_mathModeAction->setCheckable(true);
    m_mathModeAction->setChecked(m_mathMode != QLatin1String("markdown"));
    m_mathModeAction->setToolTip(tr("勾选后渲染 \\(...\\) 和 \\[...\\]（GPT 输出格式）；$...$ 是否渲染由下一项决定。"));
    // 两个勾选组合出三种模式:MathJax=只渲染 \( \)；双渲染=两族定界符同时渲染
    auto applyMathChecks = [this] {
        if (!m_mathModeAction || !m_mathDualAction) return;
        applyMathMode(m_mathModeAction->isChecked()
            ? (m_mathDualAction->isChecked() ? QStringLiteral("dual")
                                             : QStringLiteral("mathjax"))
            : QStringLiteral("markdown"));
    };
    connect(m_mathModeAction, &QAction::toggled, this, [this, applyMathChecks](bool enabled) {
        if (m_mathDualAction) m_mathDualAction->setEnabled(enabled);
        applyMathChecks();
    });
    m_mathDualAction = settings->addAction(tr("兼容 $ 公式（双渲染）"));
    m_mathDualAction->setObjectName(QStringLiteral("mathDual"));
    m_mathDualAction->setCheckable(true);
    m_mathDualAction->setChecked(m_mathMode == QLatin1String("dual"));
    m_mathDualAction->setEnabled(m_mathMode != QLatin1String("markdown"));
    m_mathDualAction->setToolTip(tr("MathJax 模式下同时渲染 $...$ 和 $$...$$，两族定界符共用 MathJax 引擎（同一文档可混用）。"));
    connect(m_mathDualAction, &QAction::toggled, this, [applyMathChecks](bool) {
        applyMathChecks();
    });
    m_preferLatexAction=settings->addAction(tr("优先 LaTeX 风格"));
    m_preferLatexAction->setObjectName(QStringLiteral("preferLatex"));
    m_preferLatexAction->setCheckable(true);
    m_preferLatexAction->setChecked(AppSettings().value(QStringLiteral("preferLatex"),false).toBool());
    m_preferLatexAction->setEnabled(m_mathMode == QLatin1String("markdown"));
    connect(m_preferLatexAction,&QAction::toggled,this,[this](bool enabled){
        AppSettings().setValue(QStringLiteral("preferLatex"),enabled);
        for(const auto &tab:m_tabs) if(tab.host) {
            tab.host->setRecoveryMathMode(m_mathMode, enabled);
            tab.host->runScript(Bridge::call(QStringLiteral("setPreferLatex"),{
                enabled && m_mathMode == QLatin1String("markdown")}));
        }
    });
    m_repairLatexAction=settings->addAction(tr("修复当前文档的 LaTeX"),this,[this]{
        if (m_mathMode == QLatin1String("mathjax")) return;
        if(auto *tab=currentTab();tab && tab->host)
            tab->host->runScript(Bridge::call(QStringLiteral("repairLatex")));
    });
    m_repairLatexAction->setEnabled(m_mathMode != QLatin1String("mathjax"));
    settings->addSeparator();
    QAction *autoSaveAct = settings->addAction(tr("自动保存(&A)(停笔 2 秒)"), this, [this](bool on) {
        AppSettings().setValue(QStringLiteral("autoSave"), on);
        m_autoSave = on;   // 高频路径读成员,不再每次开注册表
        for(Tab &tab:m_tabs)if(tab.autoSave) {
            if(on && tab.dirty)tab.autoSave->start(2000);
            else if(!on)tab.autoSave->stop();
        }
        if(auto *tab=currentTab())updateSaveIndicator(tab->dirty);
    });
    autoSaveAct->setCheckable(true);
    autoSaveAct->setObjectName(QStringLiteral("autoSave"));
    autoSaveAct->setChecked(AppSettings().value(QStringLiteral("autoSave"), true).toBool());
    settings->addSeparator();
    settings->addAction(tr("放大字号(&B)"), QKeySequence(QStringLiteral("Ctrl+Alt+=")), this, [this] { changeFontSize(+1); });
    settings->addAction(tr("缩小字号(&S)"), QKeySequence(QStringLiteral("Ctrl+Alt+-")), this, [this] { changeFontSize(-1); });
    settings->addAction(tr("重置字号(&R)"), QKeySequence(QStringLiteral("Ctrl+Alt+0")), this, [this] { changeFontSize(0); });
    settings->addSeparator();
    QAction *focusAct2 = settings->addAction(tr("专注模式(&F)"));
    focusAct2->setCheckable(true);
    QAction *typewriterAct2 = settings->addAction(tr("打字机模式(&W)"));
    typewriterAct2->setCheckable(true);
    auto bindToggle = [this](QAction *a, QAction *b, bool *flag, const QString &fn) {
        auto apply = [this, a, b, flag, fn](bool on) {
            if (*flag == on) {
                if (a->isChecked() != on) a->setChecked(on);
                if (b->isChecked() != on) b->setChecked(on);
                return;
            }
            *flag = on;
            if (a->isChecked() != on) a->setChecked(on);
            if (b->isChecked() != on) b->setChecked(on);
            for (const Tab &t : m_tabs)
                if (t.host) t.host->runScript(Bridge::call(fn, { on }));
        };
        connect(a, &QAction::toggled, this, apply);
        connect(b, &QAction::toggled, this, apply);
    };
    bindToggle(focusAct, focusAct2, &m_focusMode, QStringLiteral("setFocusMode"));
    bindToggle(typewriterAct, typewriterAct2, &m_typewriter, QStringLiteral("setTypewriter"));
    settings->addSeparator();
    // 代码块行号:两套独立渲染系统 —— 勾上=自研行号列(左槽 40px+行号+编辑高亮列),
    // 不勾=MarkText 式纯代码卡片(左槽 16px,无行号)。默认不勾(默认无行号)。
    QAction *lineNumAct = settings->addAction(tr("代码块行号(&N)"), this, [this](bool on) {
        AppSettings().setValue(QStringLiteral("codeLineNumbers"), on);
        m_lineNumbers = on;   // 新开标签读这个成员,漏了它就拿到切换前的旧状态
        for (const Tab &t : m_tabs)
            if (t.host) t.host->runScript(Bridge::call(QStringLiteral("setLineNumbers"), { on }));
    });
    lineNumAct->setCheckable(true);
    lineNumAct->setChecked(AppSettings().value(QStringLiteral("codeLineNumbers"), false).toBool());
    settings->addSeparator();
    // 经典表格:默认开(占满宽度/等宽列/清晰边框,对齐 Typora 外观);
    // 关掉则退回 Vditor 原有渲染(内容撑宽 + 横向滚动),导出同样跟随本开关
    QAction *tableClassicAct = settings->addAction(tr("经典表格(&T)"), this, [this](bool on) {
        AppSettings().setValue(QStringLiteral("tableClassic"), on);
        m_tableClassic = on;   // 新开标签读这个成员
        for (const Tab &t : m_tabs)
            if (t.host) t.host->runScript(Bridge::call(QStringLiteral("setTableStyle"), { on }));
    });
    tableClassicAct->setObjectName(QStringLiteral("tableClassic"));
    tableClassicAct->setCheckable(true);
    tableClassicAct->setChecked(m_tableClassic);
    settings->addSeparator();
    // 本文档默认代码语言:列表底部有快捷入口,这里是正式设置入口
    settings->addAction(tr("本文档默认代码语言(&G)..."), this, [this] {
        Tab *t = currentTab();
        if (!t)
            return;
        const QPointer<WebViewHost> editor(t->host);
        if (!editor) return;
        const QString none = tr("(无默认)");
        const QStringList langs = {
            none,
            QStringLiteral("python"), QStringLiteral("javascript"), QStringLiteral("typescript"),
            QStringLiteral("java"), QStringLiteral("cpp"), QStringLiteral("c"), QStringLiteral("csharp"),
            QStringLiteral("go"), QStringLiteral("rust"), QStringLiteral("php"), QStringLiteral("ruby"),
            QStringLiteral("swift"), QStringLiteral("kotlin"), QStringLiteral("html"), QStringLiteral("css"),
            QStringLiteral("json"), QStringLiteral("yaml"), QStringLiteral("sql"), QStringLiteral("bash"),
            QStringLiteral("powershell"), QStringLiteral("markdown"), QStringLiteral("lua"), QStringLiteral("r"),
            QStringLiteral("matlab"), QStringLiteral("perl"), QStringLiteral("haskell"), QStringLiteral("dart"),
        };
        const QString docName = t->path.isEmpty() ? tr("未命名文档")
                                                   : QFileInfo(t->path).fileName();
        int cur = langs.indexOf(t->docLang);
        if (cur < 0)
            cur = 0;   // 未设置(或自定义值不在表里) → 显示"无默认",选中后可手输
        bool ok = false;
        const QString picked = QInputDialog::getItem(this, tr("本文档默认代码语言"),
            tr("%1 中新建的代码块将自动使用该语言(仍可手动修改,\n也可直接输入其他语言):").arg(docName),
            langs, cur, true, &ok);
        if (!ok)
            return;
        const QString lang = (picked.isEmpty() || picked == none) ? QString() : picked.toLower();
        if (auto *live = editor ? tabForHost(editor) : nullptr) applyDocLang(*live, lang);
    });
    settings->addSeparator();
    // 主题:同步勾选到"主题"菜单(同一组 QAction,两处入口共享状态)
    QActionGroup *settingsThemes = new QActionGroup(this);
    const QList<QPair<QString, QString>> sthemeDefs = {
        { QStringLiteral("light"), tr("浅色(&L) — GitHub") },
        { QStringLiteral("dark"),  tr("夜间(&D) — Dark") },
        { QStringLiteral("paper"), tr("纸白(&W) — WeChat") },
    };
    for (const auto &d : sthemeDefs) {
        QAction *act = settings->addAction(d.second);
        act->setCheckable(true);
        act->setChecked(d.first == m_theme);
        settingsThemes->addAction(act);
        const QString id = d.first;
        connect(act, &QAction::triggered, this, [this, id] { applyTheme(id); });
    }
    settings->addSeparator();
    settings->addAction(tr("图片目录(&I)..."), this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(
            this, tr("选择图片存放目录"),
            AppSettings().value(QStringLiteral("imgDir")).toString());
        if (!dir.isEmpty()) {
            AppSettings().setValue(QStringLiteral("imgDir"), dir);
            if (!m_imgDirs.contains(dir)) {
                m_imgDirs.append(dir);
                syncImgMaps();
            }
            statusBar()->showMessage(
                tr("已登记历史图片目录 %1(新截图仍存文档旁 assets/)").arg(dir), 4000);
        }
    });
    settings->addSeparator();
    // 文档默认保存位置(新建文件/另存为的起始目录;也是图片池的默认根)
    settings->addAction(tr("文档保存位置(&S)..."), this, [this] {
        const QString current = m_files->defaultSaveDir();
        const QString dir = QFileDialog::getExistingDirectory(
            this, tr("选择文档保存位置"), current);
        if (dir.isEmpty())
            return;
        m_files->setDefaultSaveDir(dir);
        // 图片池未手动设置过时也跟随过去
        if (AppSettings().value(QStringLiteral("imgDir")).toString().isEmpty()) {
            m_imgDirs.append(imagePoolDir()); // 新池目录进映射表
            syncImgMaps();
        }
        statusBar()->showMessage(
            tr("文档默认保存到 %1(新建文件与图片都存这里)").arg(dir), 4000);
    });
    // AI 助手的供应商(模型/协议/密钥),与 AI 菜单里的入口同一对话框
    settings->addAction(tr("模型设置(&A)..."), this, [this] { openAiConfig(); });
    settings->addAction(tr("AI 技能目录…"),this,&MainWindow::openAiSkills);

    QMenu *help = menuBar()->addMenu(tr("帮助(&H)"));
    help->addAction(tr("快捷键说明(&K)..."), QKeySequence::HelpContents, this, [this] {
        UiDialogs::showShortcuts(this,m_theme); });
    help->addSeparator();
    help->addAction(tr("关于 Mswrite(&A)..."), this, [this] {
        UiDialogs::showAbout(this,m_theme); });

    // ---------- AI 菜单(帮助之后) ----------
    QMenu *aiMenu = menuBar()->addMenu(tr("AI(&I)"));
    m_aiToggleAction = aiMenu->addAction(tr("AI助手(&A)"),
                                        QKeySequence(QStringLiteral("F9")),
                                        this, [this] { toggleAiDock(); });
    m_aiToggleAction->setCheckable(true);
    aiMenu->addAction(tr("模型设置(&S)..."), this, [this] { openAiConfig(); });
    aiMenu->addAction(tr("连接诊断(&D)..."), this, [this] { runAiDoctor(); });
    aiMenu->addSeparator();
    aiMenu->addAction(tr("清空对话(&C)"), this, [this] {
        if (m_aiDock)
            m_aiDock->clearConversation();
    });

    // ---------- 统计菜单(书写量统计;界面为网页,逻辑与存储在本机) ----------
    QMenu *usageMenu = menuBar()->addMenu(tr("统计(&T)"));
    usageMenu->addAction(tr("使用统计(&S)..."), this, &MainWindow::showUsageStats);
}

// 整页缩放:WebView2 原生 ZoomFactor(等比缩放整页,含图片/公式渲染),
// 每标签独立;按文档路径持久化,重开恢复
void MainWindow::applyZoom(Tab &tab, double factor)
{
    if (!std::isfinite(factor)) return;
    if (tab.pdf) { tab.pdf->zoomFitWidth(); return; }
    factor = qBound(0.5, factor, 2.0);
    tab.zoom = factor;
    if (tab.host) {
        tab.host->setZoomFactor(factor);
        // 缩放是异步生效的:等它落定后让页面重排行号/高亮,
        // 否则行号列还停在旧缩放的坐标上
        QTimer::singleShot(80, tab.host, [host = tab.host]() {
            host->runScript(QStringLiteral("window.msbridge.resyncDecor()"));
        });
    }
    if (!tab.path.isEmpty()) {
        if (qFuzzyCompare(factor, 1.0))
            AppSettings().remove(QStringLiteral("zoom/") + tab.path);
        else
            AppSettings().setValue(QStringLiteral("zoom/") + tab.path, factor);
    }
    if (m_zoomLabel) {
        updateZoomLabel(factor);
        return;
    }
}

// 编辑区 Ctrl+滚轮 = 整页缩放。滚轮事件被 WebView2 的 Chromium 子窗口吃掉,
// Qt 事件系统收不到 —— 所以过滤器装在每个 host 的原生 HWND 上(installEventFilter
// 对原生窗口无效,改由 WebViewHost 的 wheelEvent 桥接;见 webviewhost.cpp)
bool MainWindow::eventFilter(QObject *obj, QEvent *ev)
{
    if(obj==m_saveLabel && ev->type()==QEvent::MouseButtonRelease) {
        saveFile();return true;
    }
    // 点击缩放胶囊:回 100%(Ctrl+滚轮的缩放在页面桥接层上报,见 bridge.js)
    if (obj == m_zoomLabel && ev->type() == QEvent::MouseButtonRelease) {
        Tab *t = currentTab();
        if (t && !qFuzzyCompare(t->zoom, 1.0))
            applyZoom(*t, 1.0);
        return true;
    }
    return QMainWindow::eventFilter(obj, ev);
}

void MainWindow::buildStatusBar()
{
    // 左下角 Typora 式双按钮:双色分割圆 = 最近文件侧栏、</> = 源码模式。
    // m_statsLabel(stretch 1)自然被推向右侧,与按钮区隔开
    auto *sideBtn = new QToolButton(this);
    sideBtn->setObjectName(QStringLiteral("statusSideBtn"));
    sideBtn->setToolTip(tr("最近文件"));
    sideBtn->setCursor(Qt::PointingHandCursor);
    sideBtn->setIcon(makeSplitCircleIcon());
    sideBtn->setAutoRaise(true);
    statusBar()->addWidget(sideBtn);
    connect(sideBtn, &QToolButton::clicked, this, [this] { toggleRecentDock(); });

    m_srcModeBtn = new QToolButton(this);
    m_srcModeBtn->setObjectName(QStringLiteral("statusSrcBtn"));
    m_srcModeBtn->setToolTip(tr("纯源码:只看/改源码(带行号),不对照预览(Ctrl+Shift+/)"));
    m_srcModeBtn->setCursor(Qt::PointingHandCursor);
    QFont mono = font();
    mono.setFamily(QStringLiteral("Consolas"));
    m_srcModeBtn->setFont(mono);
    m_srcModeBtn->setText(QStringLiteral("</>"));
    m_srcModeBtn->setAutoRaise(true);
    statusBar()->addWidget(m_srcModeBtn);
    connect(m_srcModeBtn, &QToolButton::clicked, this, [this] { togglePlainSource(); });

    auto *sbGap = new QWidget(this);
    sbGap->setFixedWidth(12);
    statusBar()->addWidget(sbGap);

    m_statsLabel = new QLabel(QStringLiteral("    "), this);
    m_modeLabel = new QLabel(modeLabelText(QStringLiteral("ir")), this);
    m_saveLabel = new QLabel(this);
    m_saveLabel->setObjectName(QStringLiteral("saveStatus"));
    m_saveLabel->setCursor(Qt::PointingHandCursor);
    m_saveLabel->installEventFilter(this);
    m_themeLabel = new QLabel(this);
    // 缩放百分比胶囊:100% 时灰色低调显示,非 100% 变蓝;点击回 100%
    m_zoomLabel = new QLabel(this);
    m_zoomLabel->setCursor(Qt::PointingHandCursor);
    statusBar()->addWidget(m_statsLabel, 1);
    statusBar()->addPermanentWidget(m_modeLabel);
    // 保存状态指示:放在最右侧,一眼可见(配色见 updateSaveIndicator)
    statusBar()->addPermanentWidget(m_saveLabel);
    statusBar()->addPermanentWidget(m_zoomLabel);
    statusBar()->addPermanentWidget(m_themeLabel);
    updateSaveIndicator(false);   // 初始:已保存
    applyTheme(m_theme, false);
    // 点击缩放胶囊回到 100%
    m_zoomLabel->installEventFilter(this);
}

// 双色左右分割圆:左半主题强调色、右半中性灰,外圈描边 ——
// 与 Typora 的单色圆圈区分(用户要求不要一模一样)
QIcon MainWindow::makeSplitCircleIcon() const
{
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF circle(4, 4, 24, 24);
    const bool dark = m_theme == QLatin1String("dark");
    p.setPen(Qt::NoPen);
    p.setBrush(dark ? QColor("#8bbcff") : QColor("#2563eb"));   // 左半:主题强调色
    p.drawPie(circle, 90 * 16, 180 * 16);
    p.setBrush(dark ? QColor("#5a6474") : QColor("#b6c0cf"));   // 右半:中性灰
    p.drawPie(circle, -90 * 16, 180 * 16);
    p.setBrush(Qt::NoBrush);
    QPen ring(dark ? QColor("#a3adbd") : QColor("#8a93a3"), 2);
    p.setPen(ring);
    p.drawEllipse(circle);
    return QIcon(pm);
}

void MainWindow::toggleRecentDock()
{
    if (!m_sideDock)
        return;
    if (m_sideDock->isVisible()) {
        m_sideDock->hide();
        return;
    }
    refreshRecentFiles();
    m_sideDock->show();
    m_sideDock->raise();
    m_sideTabs->setCurrentIndex(1);   // 打开默认大纲(Typora 语义)
}

void MainWindow::refreshRecentFiles()
{
    if (!m_recentList)
        return;
    QListWidget *list = m_recentList;
    list->clear();
    const QStringList files = m_files->recentFiles();
    for (const QString &f : files) {
        const QString suffix = QFileInfo(f).suffix().toLower();
        if (suffix != QLatin1String("md") && suffix != QLatin1String("markdown")
            && suffix != QLatin1String("mdown") && suffix != QLatin1String("pdf"))
            continue;   // 侧栏只收录 md/pdf(用户口径)
        auto *it = new QListWidgetItem(QFileInfo(f).fileName(), list);
        it->setData(Qt::UserRole, f);
        it->setToolTip(f);
        if (suffix == QLatin1String("pdf")) {
            it->setForeground(QColor("#c0392b"));
            it->setText(it->text() + QStringLiteral("  ·PDF"));
        }
    }
    if (!list->count()) {
        auto *empty = new QListWidgetItem(tr("(还没有最近打开的文档)"), list);
        empty->setFlags(Qt::NoItemFlags);
        empty->setForeground(QColor("#8a93a3"));
    }
}

void MainWindow::applyTheme(const QString &theme, bool persist)
{
    m_theme = theme;
    const bool dark = theme == QLatin1String("dark");
    const bool paper = theme == QLatin1String("paper");
    const QString surface = dark ? "#202329" : paper ? "#f5f2eb" : "#f5f7fa";
    const QString base = dark ? "#181b20" : paper ? "#fffdf8" : "#ffffff";
    const QString ink = dark ? "#e5e7eb" : "#253041";
    const QString muted = dark ? "#a3adbd" : "#66748a";
    const QString line = dark ? "#353c49" : "#e0e5ed";
    const QString hover = dark ? "#2c3340" : "#eaf0f8";
    const QString accent = dark ? "#8bbcff" : "#2563eb";
    QPalette p = palette();
    p.setColor(QPalette::Window, QColor(surface));
    p.setColor(QPalette::Base, QColor(base));
    p.setColor(QPalette::AlternateBase, QColor(hover));
    p.setColor(QPalette::Text, QColor(ink));
    p.setColor(QPalette::WindowText, QColor(ink));
    p.setColor(QPalette::Button, QColor(surface));
    p.setColor(QPalette::ButtonText, QColor(ink));
    p.setColor(QPalette::Mid, QColor(line));
    p.setColor(QPalette::Highlight, QColor(dark ? "#31527e" : "#dbeafe"));
    p.setColor(QPalette::HighlightedText, QColor(ink));
    p.setColor(QPalette::PlaceholderText, QColor(muted));
    setPalette(p);
    for (auto *child : findChildren<QWidget *>()) child->setPalette(p);
    setStyleSheet(QStringLiteral(R"(
QMainWindow { background:%1; }
QWidget#documentHeader, QStackedWidget#pdfHeaderControls { background:%1; border:0; }
QMenuBar { background:%1; color:%3; padding:4px 8px; border-bottom:1px solid %5; }
QMenuBar::item { padding:5px 10px; border-radius:5px; background:transparent; }
QMenuBar::item:selected { background:%6; }
QMenu { background:%2; color:%3; border:1px solid %5; padding:5px; }
QMenu::item { padding:7px 26px 7px 12px; border-radius:4px; }
QMenu::item:selected { background:%6; }
QMenu::item:disabled { color:%4; }
QMenu::separator { height:1px; background:%5; margin:5px 8px; }
QTabBar { background:%1; }
QTabBar::tab { color:%4; background:%1; min-width:90px; max-width:240px; padding:9px 12px; border:0; border-bottom:2px solid transparent; }
QTabBar::tab:selected { background:%2; color:%3; border-bottom:2px solid %7; }
QTabBar::tab:hover:!selected { background:%6; }
QToolButton#tabClose { color:%4; background:transparent; border:0; border-radius:5px; font-size:18px; padding:0; }
QToolButton#tabClose:hover { color:#d74949; background:%6; }
QDockWidget { color:%4; border:0; }
QDockWidget::title { background:%1; padding:10px 12px; font-weight:600; }
QListWidget, QTreeView { background:%2; color:%3; border:0; outline:0; padding:5px; }
QListWidget::item, QTreeView::item { padding:7px 8px; border-radius:5px; }
QListWidget::item:hover, QTreeView::item:hover { background:%6; }
QListWidget::item:selected, QTreeView::item:selected { background:%6; color:%7; }
QStatusBar { background:%1; color:%4; border-top:1px solid %5; padding:3px 8px; }
QStatusBar::item { border:0; }
QStatusBar QLabel { color:%4; padding:2px 5px; }
QToolButton#pdfPrintEntry { background:%2; color:%3; border:1px solid %5; border-radius:6px; padding:6px 12px; font-weight:600; }
QToolButton#pdfPrintEntry:hover { background:%6; border-color:%7; }
QToolButton#pdfPrintEntry:disabled { color:%4; }
QPushButton { background:%2; color:%3; border:1px solid %5; border-radius:6px; padding:5px 10px; }
QPushButton:hover { background:%6; border-color:%7; }
QPushButton:disabled { color:%4; background:%1; }
QLineEdit, QSpinBox, QComboBox { background:%2; color:%3; selection-background-color:%6; selection-color:%3; border:1px solid %5; border-radius:5px; padding:4px 7px; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color:%7; }
QSplitter::handle, QMainWindow::separator { background:%5; width:1px; height:1px; }
QScrollBar:vertical { background:transparent; width:10px; margin:0; }
QScrollBar::handle:vertical { background:%5; border-radius:4px; min-height:32px; }
QScrollBar::handle:vertical:hover { background:%4; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }
)").arg(surface, base, ink, muted, line, hover, accent));
    m_tabbar->setThemePalette(p);
    broadcastTheme();
    // 标题栏跟随主题:夜间模式下不再是白色系统标题栏(Win11 同时上色)
    if (HWND hwnd = reinterpret_cast<HWND>(winId()))
        applyDarkCaption(hwnd, dark, QColor(surface), QColor(ink));
    QString label;
    if (theme == QLatin1String("dark"))
        label = tr("主题:夜间");
    else if (theme == QLatin1String("paper"))
        label = tr("主题:纸白");
    else
        label = tr("主题:浅色");
    m_themeLabel->setText(label + QStringLiteral("  "));
    if (persist)
        m_files->setLastTheme(theme);
    // 主题/设置两处各有一套勾选项,必须一起刷新,否则一边勾着浅色一边勾着夜间
    for (QAction *a : menuBar()->findChildren<QAction *>()) {
        if (!a->isCheckable())
            continue;
        const QString tx = a->text();
        if (tx.contains(QStringLiteral("GitHub")))
            a->setChecked(theme == QLatin1String("light"));
        else if (tx.contains(QStringLiteral("Dark")))
            a->setChecked(theme == QLatin1String("dark"));
        else if (tx.contains(QStringLiteral("WeChat")))
            a->setChecked(theme == QLatin1String("paper"));
    }
    // 指示器自带底色,但刷新一次确保状态正确
    if (const Tab *t = currentTab(); t) {
        updateSaveIndicator(t->dirty);
        if (!t->pdf) updateZoomLabel(t->zoom);
    }
}

void MainWindow::broadcastTheme()
{
    if (m_pwsWindow) m_pwsWindow->setTheme(m_theme);
    for (const Tab &t : m_tabs) {
        if (t.pdf) t.pdf->setTheme(m_theme);
        else if (t.host) {
            t.host->setLoadingTheme(m_theme);
            t.host->runScript(Bridge::call(QStringLiteral("setTheme"), { m_theme }));
        }
    }
    // AI 面板跟随主窗口主题(此前只在面板首次创建时读一次,之后主窗口
    // 切夜间/浅色,AI 面板永远停在旧主题)
    if (m_aiDock)
        m_aiDock->followHostTheme(m_theme != QLatin1String("dark"));
    if (m_statsWindow)
        m_statsWindow->setTheme(m_theme);
}

void MainWindow::changeFontSize(int delta)
{
    m_fontSize = delta == 0 ? 16 : qBound(12, m_fontSize + delta, 28);
    AppSettings().setValue(QStringLiteral("fontSize"), m_fontSize);
    for (const Tab &t : m_tabs) {
        if (!t.host) continue;
        t.host->runScript(Bridge::call(QStringLiteral("setFontSize"), { m_fontSize }));
        // 字号改完行高会变,行号/高亮列必须重排(与 applyZoom 同款)
        QTimer::singleShot(80, t.host, [host = t.host]() {
            host->runScript(QStringLiteral("window.msbridge.resyncDecor()"));
        });
    }
}

// 文档默认代码语言:更新标签、按路径持久化(未命名仅会话内)、下发页面
void MainWindow::applyDocLang(Tab &tab, const QString &lang)
{
    if (!tab.host) return;
    tab.docLang = lang;
    if (!tab.path.isEmpty()) {
        if (lang.isEmpty())
            AppSettings().remove(QStringLiteral("doclang/") + tab.path);
        else
            AppSettings().setValue(QStringLiteral("doclang/") + tab.path, lang);
    }
    tab.host->runScript(Bridge::call(QStringLiteral("setDocLang"), { lang }));
    statusBar()->showMessage(lang.isEmpty()
        ? tr("已取消本文档的默认代码语言")
        : tr("本文档新代码块将默认使用 %1").arg(lang), 3000);
}

// ---------------------------------------------------------------------------
// WebView 消息分发
// ---------------------------------------------------------------------------

void MainWindow::onWebMessage(WebViewHost *sender, const QJsonObject &obj)
{
    const QString t = obj.value(QStringLiteral("t")).toString();
    Tab *tab = tabForHost(sender);
    const int index = tab ? indexOfHost(sender) : -1;

    if (t == QLatin1String("contextMenu")) {
        qWarning() << "Mswrite: 右键菜单请求到达";
        // 延迟到消息回调返回后再弹:COM 回调内嵌套事件循环会与
        // WebView2 原生子窗口的鼠标捕获冲突,菜单弹不出来
        const bool math = obj.value(QStringLiteral("math")).toBool();
        const bool mathBold = obj.value(QStringLiteral("mathBold")).toBool();
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender), math, mathBold] {
            if (currentTab() && currentTab()->host == host)
                showEditorContextMenu(math, mathBold);
        });
        return;
    }
    if (t == QLatin1String("keylog")) {
        qWarning() << "Mswrite 按键:" << obj.value(QStringLiteral("k")).toString()
                       << "焦点=" << obj.value(QStringLiteral("focus")).toString();
        return;
    }
    if (t == QLatin1String("jserror")) {
        qWarning() << "Mswrite JS 错误:" << obj.value(QStringLiteral("msg")).toString()
                   << "@" << obj.value(QStringLiteral("src")).toString()
                   << ":" << obj.value(QStringLiteral("line")).toInt();
        return;
    }
    if (!tab)
        return; // 消息来自不在标签里的 host(理论上不存在,防御)

    if (t == QLatin1String("editorRendered")) {
        if (index == currentTabIndex())
            tab->host->runScript(QStringLiteral("window.msbridge.focus()"));
        return;
    }
    if (t == QLatin1String("ready")) {
        // 启动校验:页面脚本版本(排查缓存送旧代码)
        tab->host->evalWithResult(QStringLiteral(
            "String(window.msbridgeVer || '未知')"),
            [this](const QString &ver) {
                qWarning() << "Mswrite: 页面脚本版本 =" << ver;
            });
        // Diagnostics must never overwrite an opened document just because
        // DevTools is enabled. The legacy destructive smoke test is opt-in.
        if (qEnvironmentVariableIsSet("MSWRITE_DEV")
            && qEnvironmentVariableIsSet("MSWRITE_SELF_TEST") && tab->path.isEmpty())
        QTimer::singleShot(3000, tab->host, [host = tab->host] {
            host->runScript(QStringLiteral(
                "(function(){"
                "var post=function(o){window.chrome.webview.postMessage(o)};"
                "var R=document.querySelector('.vditor-ir pre.vditor-reset')||document.body;"
                "function fire(code,key,ctrl,shift,alt){R.dispatchEvent(new KeyboardEvent('keydown',"
                "{key:key,code:code,bubbles:true,cancelable:true,ctrlKey:!!ctrl,shiftKey:!!shift,altKey:!!alt}));}"
                "var Q=[],RES=[];var LF=String.fromCharCode(8629)+String.fromCharCode(10);"
                "function step(n,f,c){Q.push({n:n,f:f,c:c});}"
                "function base(){var lc=R.querySelector('p')||R.lastChild;if(lc){var g=document.createRange();g.selectNodeContents(lc);g.collapse(true);"
                "window.getSelection().removeAllRanges();window.getSelection().addRange(g);}}"
                "function rst(md){window.msbridge.setContent(md);"
                "var lc=R.querySelector('p');if(!lc)lc=R.lastChild;"
                "var g=document.createRange();g.selectNodeContents(lc);"
                "window.getSelection().removeAllRanges();window.getSelection().addRange(g);}"
                "var Q=[],RES=[];function step(n,f,c){Q.push({n:n,f:f,c:c});}"
                "step('Ctrl+T 表格',function(){rst('alpha');fire('KeyT','t',1);},function(){return window.mswValue().indexOf('| 表头1')>=0;});"
                "step('Ctrl+Shift+K 代码',function(){rst('alpha');fire('KeyK','K',1,1);},function(){return window.mswValue().indexOf('cpp')>=0;});"
                "step('Ctrl+Shift+M 公式',function(){rst('alpha');fire('KeyM','M',1,1);},function(){return window.mswValue().indexOf('$$')>=0;});"
                "step('Ctrl+Shift+Q 引用',function(){rst('alpha');fire('KeyQ','Q',1,1);},function(){return window.mswValue().indexOf('> ')>=0;});"
                "step('Ctrl+Shift+[ 有序',function(){rst('alpha');fire('BracketLeft','{',1,1);},function(){return window.mswValue().indexOf('1. ')>=0;});"
                "step('Ctrl+Shift+] 无序',function(){rst('alpha');fire('BracketRight','}',1,1);},function(){return window.mswValue().indexOf('- ')>=0;});"
                "step('Alt+Shift+5 删除线',function(){rst('alpha');fire('Digit5','%',0,1,1);},function(){return window.mswValue().indexOf('~~')>=0;});"
                "step('Ctrl+B 加粗(选alpha)',function(){rst('alpha beta');"
                "var lc2=R.querySelector('p');var g2=document.createRange();g2.selectNodeContents(lc2.firstChild?lc2.firstChild:lc2);"
                "window.getSelection().removeAllRanges();window.getSelection().addRange(g2);"
                "fire('KeyB','b',1);},function(){var v=window.mswValue();return v.indexOf('**alpha beta**')>=0&&v.indexOf('**alpha beta**alpha')<0;});"
                "step('Ctrl+1 标题',function(){rst('alpha');fire('Digit1','1',1);},function(){return window.mswValue().indexOf('# alpha')>=0;});"
                "step('Ctrl+B 无选区整段',function(){rst('alpha beta');var lc3=R.querySelector('p');var tn=lc3.firstChild;var g3=document.createRange();g3.setStart(tn,5);g3.collapse(true);window.getSelection().removeAllRanges();window.getSelection().addRange(g3);fire('KeyB','b',1);},function(){var v=window.mswValue();return v.indexOf('**alpha beta**')>=0&&v.indexOf('**alpha beta**alpha')<0;});"
                "step('Ctrl+L 选行',function(){rst('alpha beta');fire('KeyL','l',1);},function(){return window.getSelection().toString().length>0;});"
                "step('颜色 红色包选区',function(){rst('alpha beta');var lc6=R.querySelector('p');var g6=document.createRange();g6.selectNodeContents(lc6);window.getSelection().removeAllRanges();window.getSelection().addRange(g6);window.msbridge.applyColor('#e74c3c');},function(){return window.mswValue().indexOf('<font color=\"#e74c3c\">alpha beta</font>')>=0;});"
                "step('DOM级span上色',function(){rst('alpha beta');var lc6=R.querySelector('p');"
                "var tn6=lc6.firstChild;var sp=document.createElement('span');"
                "sp.style.color='red';"
                "var t6=document.createTextNode('alpha');sp.appendChild(t6);"
                "tn6.replaceWith(sp,document.createTextNode(tn6.textContent.slice(5)));"
                "},function(){var v=window.mswValue();"
                "return v.indexOf('alpha')>=0;}),"
                "step('H1结构转储',function(){rst('alpha');fire('Digit1','1',1);},"
                "function(){var h=document.querySelector('.vditor-ir h1');"
                "window.chrome.webview.postMessage({t:'keylog',k:'H1HTML:'+(h?h.outerHTML.slice(0,180):'NONE')});"
                "return !!h;}),"
                "step('标题 H1->H2',function(){fire('Digit2','2',1);},"
                "function(){var v=window.mswValue();return v.indexOf('## alpha')>=0&&v.indexOf('## ##')<0;}),"
                "step('Enter x2 连续空行',function(){rst('alpha');"
                "var lc4=R.querySelector('p');var tn4=lc4.firstChild;var g4=document.createRange();g4.setStart(tn4,5);g4.collapse(true);"
                "window.getSelection().removeAllRanges();window.getSelection().addRange(g4);"
                "fire('Enter','Enter');"
                "setTimeout(function(){"
                "var s5=window.getSelection();if(s5.rangeCount){var r5=s5.getRangeAt(0);"
                "var g5=document.createRange();g5.setStart(r5.startContainer,r5.startOffset);g5.collapse(true);"
                "window.getSelection().removeAllRanges();window.getSelection().addRange(g5);}"
                "fire('Enter','Enter');},800);"
                "},function(){return window.mswValue().indexOf(String.fromCharCode(160))>=0;}),"
                "(function run(){"
                "if(!Q.length){post({t:'shortcutsTest',results:RES});return;}"
                "var s=Q.shift();"
                "try{s.f();}catch(e){RES.push(s.n+':FIRE-ERR');setTimeout(run,200);return;}"
                "setTimeout(function(){try{RES.push(s.n+':'+(s.c()?'PASS':'FAIL')+' ['+window.mswValue().slice(0,25).replace(String.fromCharCode(10),LF)+']')}catch(e){RES.push(s.n+':CHK-ERR')}run();},500);"
                "})();"
                "})()"));
        });
        return;
    }
    if (t == QLatin1String("changed")) {
        if (!SecurityPolicy::nonNegativeInt(obj.value(QStringLiteral("rev")))
            || !obj.value(QStringLiteral("md")).isString()
            || obj.value(QStringLiteral("rev")).toInt() < tab->rev) return;
        tab->rev = obj.value(QStringLiteral("rev")).toInt();
        tab->saveError.clear();
        markDirty(index, true);
        // 外部修改未决时只标脏,不续自动保存定时器 —— 自动落盘会毁掉磁盘上
        // 那份外部修改;兜底定时器同样被 saveConflict 拦截
        if(m_autoSave && !tab->saveConflict && !tab->awaitingContent)
            tab->autoSave->start(2000);
        return;
    }
    if (t == QLatin1String("stats")) {
        const int words = obj.value(QStringLiteral("words")).toInt();
        // 书写量统计:逐文档记账(WriteBurstTracker)。口径:
        //  今日新增 = 今天写下且仍留在文中的字词
        //  · 写"你好"(2)→删→再写 → 全天仍只记 2(删除今日内容会扣回);
        //  · 今天写 199;明天删 20(历史)再写到 219 → 明天记 40;
        //  · 写 100 又全删 → 今日归 0(不是停在 100);
        //  · 复制粘贴→撤销→重做不重复计;跨天自动重置。
        // observe 返回正增量(新增)或负增量(删除今日内容),直接调整当日数字。
        const int delta = tab->usage.observe(
            words, int(QDate::currentDate().toJulianDay()));
        if (delta != 0)
            m_usage.adjustToday(delta);
        tab->stats = tr("字数 %1 · 字符 %2 · 行 %3 · 段%4 列%5  ")
                         .arg(words)
                         .arg(obj.value(QStringLiteral("chars")).toInt())
                         .arg(obj.value(QStringLiteral("lines")).toInt())
                         .arg(obj.value(QStringLiteral("cl")).toInt())
                         .arg(obj.value(QStringLiteral("cc")).toInt());
        if (index == currentTabIndex())
            m_statsLabel->setText(tab->stats);
        return;
    }
    if (t == QLatin1String("outline")) {
        QVector<OutlineItem> items;
        const QJsonArray arr = obj.value(QStringLiteral("items")).toArray();
        for (const QJsonValue &v : arr) {
            OutlineItem it;
            it.level = v.toObject().value(QStringLiteral("level")).toInt(1);
            it.text = v.toObject().value(QStringLiteral("text")).toString();
            items.append(it);
        }
        if (index == currentTabIndex())
            m_outline->setItems(items);
        return;
    }
    if (t == QLatin1String("content")) {
        if (!tab->awaitingContent || !SecurityPolicy::contentReply(obj, tab->saveRequest))
            return; // 缺失/错误类型的正文不能被默认转换为空串并覆盖原稿。
        QString md = restoreImagePaths(*tab, obj.value(QStringLiteral("md")).toString());
        const int savedRev = obj.value(QStringLiteral("rev")).toInt();
        if (tab->awaitingContent && obj.value(QStringLiteral("request")).toInt()==tab->saveRequest) {
            tab->awaitingContent = false;
            const bool newFile=tab->path.isEmpty();
            if(newFile && md.trimmed().isEmpty()) {
                const bool stale = savedRev < qMax(tab->rev, tab->host->recoveryRevision());
                markDirty(index, stale);
                if (stale && (m_flushingSaves || tab->closeAfterSave)) requestContent(*tab);
                else if (stale && m_autoSave) tab->autoSave->start(1500);
                else if (!stale && tab->closeAfterSave) {
                    tab->closeAfterSave = false;
                    closeTab(index);
                }
                return;
            }
            {
                // 未命名文档:默认文件名取文档开头正文(剥 Markdown 标记,
                // 由页面 firstLine 消息维护的 titleHint 同源);无标题回退时间戳
                const QString path = newFile ? uniqueUntitledPath(
                    FileService::titleFromMarkdown(md)) : tab->path;
                // 行尾保真:编辑器统一输出 \n,原文件是 CRLF 就还原成 CRLF,
                // 否则 Windows 老文档一保存整篇 diff
                md.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
                if (tab->crlf)
                    md.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
                // ---- 外部修改检测(P0):磁盘 mtime 与基线不一致 = 其他程序动过文件。
                // 盲目覆写会静默毁掉外部修改:自动保存/退出冲刷场景只提示并暂停
                // (flushSaves 排除用户输入,弹框必死等);手动保存弹框让用户决定。
                bool externalModified = false;
                if (!newFile && tab->mtimeFor == path && tab->diskMtime.isValid()) {
                    const QFileInfo fi(path);
                    externalModified = fi.exists() && fi.lastModified() != tab->diskMtime;
                }
                bool overwriteExternal = false;
                if (externalModified) {
                    if (tab->savingFromAuto || m_flushingSaves || tab->closeAfterSave) {
                        tab->saveConflict = true;
                        if (tab->autoSave) tab->autoSave->stop();
                        if (tab->autoSaveMax) tab->autoSaveMax->stop();
                        tab->savingFromAuto = false;
                        tab->saveError = tr("文件已被其他程序修改，自动保存已暂停。请按 Ctrl+S 选择覆盖，或先另存为。");
                        markDirty(index, true);
                        statusBar()->showMessage(tab->saveError);
                        return;
                    }
                    const auto ret = QMessageBox::warning(this, tr("文件已被外部修改"),
                        tr("%1 在打开之后被其他程序修改过。\n\n覆盖保存会丢弃磁盘上的外部修改；取消则内容仍留在编辑器中，可先另存为。")
                            .arg(QDir::toNativeSeparators(path)),
                        QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel);
                    overwriteExternal = (ret == QMessageBox::Save);
                    if (!overwriteExternal) {
                        tab->saveError = tr("已取消覆盖外部修改，内容仍保留在编辑器中，可另存为。");
                        markDirty(index, true);
                        statusBar()->showMessage(tab->saveError);
                        return;
                    }
                }
                tab->savingFromAuto = false;
                QString imageError;
                FileService::Encoding usedEnc = tab->enc;
                if (copyImageAssets(*tab, md, obj.value(QStringLiteral("md")).toString(), path, &imageError)
                    && FileService::writeFile(path, md, tab->enc, &usedEnc)) {
                    if (usedEnc != tab->enc) {
                        // GBK 文档出现写不下的字符时整体退回 UTF-8 落盘:
                        // 同步标签编码,否则状态仍记 Gbk、磁盘已是 UTF-8,
                        // 下次保存再震荡回去
                        tab->enc = usedEnc;
                        statusBar()->showMessage(
                            tr("文档包含 GBK 无法表示的字符，已改用 UTF-8 保存。"), 6000);
                    }
                    // 外部修改检测:写盘成功即重建 mtime 基线
                    {
                        const QFileInfo fi(path);
                        tab->diskMtime = fi.lastModified();
                        tab->mtimeFor = path;
                    }
                    tab->saveError.clear();
                    if(newFile) {
                        tab->path=path;
                        updateTabText(index);
                        m_tabbar->setTabToolTip(index,QDir::toNativeSeparators(path));
                        m_files->pushRecentFile(path);
                        if(index==currentTabIndex())m_files->setLastOpenedFile(path);
                    }
                    // 另存为写盘成功:此刻才登记最近文件/下次启动恢复路径
                    // (saveFileAs 只改了标签,登记延后到这里,失败可回滚)
                    if (!tab->pendingSaveAsPath.isEmpty()) {
                        m_files->pushRecentFile(tab->pendingSaveAsPath);
                        if (index == currentTabIndex())
                            m_files->setLastOpenedFile(tab->pendingSaveAsPath);
                        tab->pendingSaveAsPath.clear();
                        tab->pendingSaveAsOld.clear();
                    }
                    applyDocDir(*tab);
                    QJsonArray imageHosts;
                    for (const auto &mapping : tab->imageMappings) imageHosts.append(mapping.first);
                    QJsonArray imageFiles;
                    const QString imageRoot = QFileInfo(path).absolutePath() + QLatin1Char('/');
                    for (const auto &copy : tab->copiedImageTargets) {
                        const QString dest = copy.section(QLatin1Char('\n'), -1);
                        if (dest.startsWith(imageRoot, Qt::CaseInsensitive)) imageFiles.append(dest.mid(imageRoot.size()));
                    }
                    tab->host->runScript(Bridge::call(QStringLiteral("rebindImageHosts"), { imageHosts, tab->docHost, imageFiles }));
                    statusBar()->showMessage(
                        newFile ? tr("新文档已自动保存到 %1").arg(QDir::toNativeSeparators(path))
                                : tr("已保存 %1").arg(QTime::currentTime().toString()), newFile ? 8000 : 2500);
                    if (savedRev < qMax(tab->rev, tab->host->recoveryRevision())) {
                        // 边打字边存:快照已过期。保留脏标记并再存一次,否则会出现
                        // "标签显示已保存、磁盘却是旧内容",此刻关窗就是静默丢字
                        markDirty(index, true);
                        if (tab->closeAfterSave || m_flushingSaves)
                            requestContent(*tab);   // 存完最新内容再关
                        else if(m_autoSave)
                            tab->autoSave->start(1500);
                    } else {
                        markDirty(index, false);
                        if (tab->closeAfterSave) {
                            tab->closeAfterSave = false;
                            closeTab(index);
                        }
                    }
                } else {
                    // 另存为写盘失败:回滚路径与标签标题(最近文件尚未登记)。
                    // 否则标签名、最近列表、下次启动恢复全指向不存在的文件
                    if (!tab->pendingSaveAsPath.isEmpty()) {
                        tab->path = tab->pendingSaveAsOld;
                        const int idxAs = indexOfHost(tab->host);
                        if (idxAs >= 0) {
                            updateTabText(idxAs);
                            m_tabbar->setTabToolTip(idxAs, tab->path.isEmpty()
                                ? QString() : QDir::toNativeSeparators(tab->path));
                            updateTitle();
                        }
                        tab->pendingSaveAsPath.clear();
                        tab->pendingSaveAsOld.clear();
                    }
                    tab->closeAfterSave = false;
                    tab->saveError = imageError.isEmpty()
                        ? tr("无法写入 %1。请检查权限或另存为，当前内容仍保留在编辑器中。").arg(QDir::toNativeSeparators(path))
                        : imageError;
                    markDirty(index,true);
                    statusBar()->showMessage(tab->saveError);
                }
            }
        }
        return;
    }
    if (t == QLatin1String("saveImage")) {
        saveImageFromWeb(*tab, obj.value(QStringLiteral("rid")).toInt(),
                         obj.value(QStringLiteral("mime")).toString(),
                         obj.value(QStringLiteral("base64")).toString());
        return;
    }
    if (t == QLatin1String("mode")) {
        tab->mode = obj.value(QStringLiteral("value")).toString();
        if (index == currentTabIndex()) {
            m_modeLabel->setText(modeLabelText(tab->mode));
            // 状态栏按钮随模式变文案:对照源码 / 纯源码各自显示退出
            if (m_srcModeBtn)
                m_srcModeBtn->setText(tab->mode == QLatin1String("src")
                    ? tr("退出纯源码") : QStringLiteral("</>"));
        }
        return;
    }
    if (t == QLatin1String("html")) {
        if (!m_exportBusy || sender != m_exportSource
            || obj.value(QStringLiteral("request")).toInt() != m_exportRequest) return;
        if (!obj.value(QStringLiteral("html")).isString()) {
            resetExport(); statusBar()->showMessage(tr("导出返回了无效内容，请重试"), 5000); return;
        }
        tab->titleHint = FileService::titleFromMarkdown(obj.value(QStringLiteral("titleSource")).toString());
        // 延后到 COM 回调之外:导出要开文件对话框(嵌套事件循环)
        const QString html = obj.value(QStringLiteral("html")).toString();
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender), html, request = m_exportRequest] {
            if (!host || !m_exportBusy || m_exportSource != host || request != m_exportRequest) return;
            Tab *tb = tabForHost(host);   // 回传者才是导出对象,不一定是当前标签
            if (tb)
                finishExport(html, tb);
        });
        return;
    }
    if (t == QLatin1String("text")) {
        // TXT 导出:纯文本内容回传(与 html 同一套请求号护栏)
        if (!m_exportBusy || sender != m_exportSource
            || !SecurityPolicy::nonNegativeInt(obj.value(QStringLiteral("request")))
            || obj.value(QStringLiteral("request")).toInt() != m_exportRequest) return;
        if (!obj.value(QStringLiteral("text")).isString()) {
            resetExport(); statusBar()->showMessage(tr("导出返回了无效内容，请重试"), 5000); return;
        }
        const QString text = obj.value(QStringLiteral("text")).toString();
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender), text, request = m_exportRequest] {
            if (!host || !m_exportBusy || m_exportSource != host || request != m_exportRequest) return;
            finishExportText(text);
        });
        return;
    }
    if (t == QLatin1String("exportError")) {
        if (m_exportBusy && sender == m_exportSource
            && obj.value(QStringLiteral("request")).toInt() == m_exportRequest) {
            resetExport();
            statusBar()->showMessage(tr("导出渲染失败，请重试"), 5000);
        }
        return;
    }
    if (t == QLatin1String("pickImage")) {
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender)] {
            if (!host || !tabForHost(host)) return;
            const int idx = indexOfHost(host);
            if (idx >= 0)
                m_tabbar->setCurrentIndex(idx);
            handlePickImage();
        });
        return;
    }
    if (t == QLatin1String("replace")) {
        const QString prefill = obj.value(QStringLiteral("sel")).toString();
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender), prefill] {
            Tab *rt = tabForHost(host);
            if (!rt)
                return;
            const int idx = indexOfHost(host);
            if (idx >= 0)
                m_tabbar->setCurrentIndex(idx);
            handleReplaceDialog(prefill);
        });
        return;
    }
    if (t == QLatin1String("hostTheme")) {
        // 页面侧请求切换主窗口主题(与主题菜单同一入口,便于验证与网页联动)
        const QString th = obj.value(QStringLiteral("theme")).toString();
        if (th == QLatin1String("light") || th == QLatin1String("dark")
            || th == QLatin1String("paper"))
            applyTheme(th);
        return;
    }
    if (t == QLatin1String("fullscreen")) {
        toggleFullscreen();
        return;
    }
    if (t == QLatin1String("aiPanel")) {
        // F9 来自编辑区(键盘事件在 Chromium 内,经页面转发)
        toggleAiDock();
        return;
    }
    if (t == QLatin1String("zoomReset")) {
        // Ctrl+0 已让给页面:光标在标题里 = 转普通段落,否则页面回发这里重置缩放
        Tab *zt = currentTab();
        if (zt)
            applyZoom(*zt, 1.0);
        return;
    }
    if (t == QLatin1String("openUrl")) {
        // Alt+点击链接文字:系统浏览器打开
        const QString url = obj.value(QStringLiteral("url")).toString();
        if (SecurityPolicy::externalUrl(QUrl(url)))
            QDesktopServices::openUrl(QUrl(url));
        return;
    }
    if (t == QLatin1String("linkDialog")) {
        // Ctrl+K:弹链接地址输入(预填 https://),回页面插 [选中文字](链接)。
        // 延后到 COM 回调之外弹对话框(与右键菜单同一规避)
        const QString selText = obj.value(QStringLiteral("sel")).toString();
        QTimer::singleShot(0, this, [this, host = QPointer<WebViewHost>(sender), selText] {
            Tab *lt = tabForHost(host);
            if (!lt)
                return;
            const QPointer<WebViewHost> editor(lt->host);
            const QString url = QInputDialog::getText(this, tr("插入链接"),
                tr("链接地址(选中文字将作为链接文字):"),
                QLineEdit::Normal, QStringLiteral("https://"));
            if (url.isEmpty() || !editor || !tabForHost(editor))
                return;
            editor->runScript(Bridge::call(QStringLiteral("insertLink"), { url, selText }));
        });
        return;
    }
    if (t == QLatin1String("zoom")) {
        // Ctrl+滚轮(页面内上报):整页缩放,当前标签独立
        const int dir = obj.value(QStringLiteral("dir")).toInt();
        if (tab)
            applyZoom(*tab, tab->zoom + (dir > 0 ? 0.05 : -0.05));
        return;
    }
    if (t == QLatin1String("devtools")) {
        openDevTools();
        return;
    }
    if (t == QLatin1String("openFind")) {
        // Ctrl+F:顶部查找栏(页面内闭环:输入即定位/高亮),预填当前选中文本
        const QString sel = obj.value(QStringLiteral("sel")).toString();
        if (tab)
            tab->host->runScript(Bridge::call(QStringLiteral("openFind"), { sel }));
        return;
    }
    if (t == QLatin1String("replaced")) {
        const int n = obj.value(QStringLiteral("count")).toInt();
        statusBar()->showMessage(n > 0 ? tr("已替换 %1 处").arg(n) : tr("未找到该内容"), 3000);
        return;
    }
    if (t == QLatin1String("notice")) {
        statusBar()->showMessage(obj.value(QStringLiteral("msg")).toString(), 2500);
        return;
    }
    if (t == QLatin1String("shortcutsTest")) {
        const QJsonArray arr = obj.value(QStringLiteral("results")).toArray();
        QStringList lines;
        for (const QJsonValue &v : arr)
            lines << v.toString();
        qWarning() << "Mswrite 快捷键矩阵:" << lines.join(QStringLiteral(" | "));
        return;
    }
    if (t == QLatin1String("docSearch")) {
        m_search->showDocResults(obj.value(QStringLiteral("items")).toArray());
        return;
    }
    if (t == QLatin1String("doclang")) {
        // 本文档默认代码语言(列表底部快捷入口回传)
        applyDocLang(*tab, obj.value(QStringLiteral("lang")).toString());
        return;
    }
    if (t == QLatin1String("firstLine")) {
        // 页面上报的文档开头正文(未命名文档的默认文件名候选);
        // 清洗与打开文件路径同源(FileService::titleFromMarkdown)
        tab->titleHint = FileService::titleFromMarkdown(
            obj.value(QStringLiteral("text")).toString());
        return;
    }
}

void MainWindow::saveImageFromWeb(Tab &tab, int rid, const QString &mime, const QString &base64)
{
    QString error;
    const QString rel = saveImageAsset(tab, base64, mime, &error);
    if (rel.isEmpty()) {
        statusBar()->showMessage(tr("图片未保存:%1").arg(error), 5000);
        tab.host->runScript(Bridge::call(QStringLiteral("imageRejected"), { rid, error }));
    } else {
        tab.host->runScript(Bridge::call(QStringLiteral("imageSaved"), { rid, rel }));
    }
}

// ---------------------------------------------------------------------------
// 快捷键扩展功能
// ---------------------------------------------------------------------------

void MainWindow::newWindow()
{
    // 新进程必须用独立 WebView2 用户数据目录(见 webviewDataDir):共用
    // 会让新窗口的浏览器进程创建失败,所有标签卡死在加载态
    const QString suffix = QStringLiteral("win-%1-%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QDateTime::currentMSecsSinceEpoch() % 1000000);
    QProcess::startDetached(QCoreApplication::applicationFilePath(),
                            { QStringLiteral("--udf-suffix=") + suffix });
}

void MainWindow::reopenClosedFile()
{
    while (!m_closedFiles.isEmpty()) {
        const QString p = m_closedFiles.takeLast();
        if (QFileInfo::exists(p)) {
            openPath(p);
            return;
        }
    }
    statusBar()->showMessage(tr("没有可重新打开的文件"), 2500);
}

void MainWindow::showPrefs()
{
    // 主题化对话框在 UiDialogs(行距 1.0~2.2 默认 1.0 + 座右铭可改可取消);
    // 确定后这里应用:行距下发各标签,座右铭刷新状态栏
    if (!UiDialogs::showPrefs(this, m_theme))
        return;
    applyMathMode(AppSettings().value(QStringLiteral("mathMode")).toString());
    const double lh = preferredLineHeight();
    for (const Tab &t : m_tabs) {
        if (!t.host) continue;
        t.host->setRecoveryLineHeight(lh);
        t.host->runScript(Bridge::call(QStringLiteral("setLineHeight"), { lh }));
        QTimer::singleShot(80, t.host, [host = t.host]() {
            host->runScript(QStringLiteral("window.msbridge.resyncDecor()"));
        });
    }
    m_motto = AppSettings().value(QStringLiteral("motto")).toString().trimmed();
    if (auto *t = currentTab())
        m_modeLabel->setText(t->pdf ? tr("PDF 阅读") : modeLabelText(t->mode));
}

void MainWindow::applyMathMode(const QString &mode)
{
    m_mathMode = normalizedMathMode(mode);
    AppSettings().setValue(QStringLiteral("mathMode"), m_mathMode);
    const bool mathjax = m_mathMode != QLatin1String("markdown");   // mathjax | dual
    if (m_mathModeAction) {
        const QSignalBlocker blocker(m_mathModeAction);
        m_mathModeAction->setChecked(mathjax);
    }
    if (m_mathDualAction) {
        const QSignalBlocker blocker(m_mathDualAction);
        m_mathDualAction->setChecked(m_mathMode == QLatin1String("dual"));
        m_mathDualAction->setEnabled(mathjax);
    }
    if (m_preferLatexAction) m_preferLatexAction->setEnabled(m_mathMode == QLatin1String("markdown"));
    if (m_repairLatexAction) m_repairLatexAction->setEnabled(!mathjax);
    const bool preferLatex = m_mathMode == QLatin1String("markdown")
        && AppSettings().value(QStringLiteral("preferLatex"), false).toBool();
    for (const Tab &tab : m_tabs) {
        if (!tab.host) continue;
        tab.host->setRecoveryMathMode(m_mathMode, preferLatex);
        tab.host->runScript(Bridge::call(QStringLiteral("setMathMode"), { m_mathMode }));
        tab.host->runScript(Bridge::call(QStringLiteral("setPreferLatex"), { preferLatex }));
    }
    if (m_aiDock) m_aiDock->setMathMode(m_mathMode);
}

// 状态栏左侧的模式位:有座右铭时用座右铭替代「所见即所得」(源码模式/PDF 除外)
QString MainWindow::modeLabelText(const QString &mode) const
{
    if (mode == QLatin1String("sv"))
        return tr("源码模式");
    if (mode == QLatin1String("src"))
        return tr("纯源码");
    return m_motto.isEmpty() ? tr("所见即所得") : m_motto;
}

// 首次启动:欢迎页(Logo/版本/座右铭/礼花),之后不再出现
void MainWindow::showWelcome()
{
    WelcomeOverlay welcome(this);
    welcome.exec();
    m_motto = AppSettings().value(QStringLiteral("motto")).toString().trimmed();
    if (auto *t = currentTab())
        m_modeLabel->setText(modeLabelText(t->mode));
}

void MainWindow::toggleOutlinePanel()
{
    if (auto *t = currentTab(); t && t->pdf) { t->pdf->toggleOutline(); return; }
    // Ctrl+1:侧栏没开 → 开并切到大纲页;已开在大纲页 → 收起
    if (!m_sideDock)
        return;
    if (!m_sideDock->isVisible()) {
        refreshRecentFiles();
        m_sideDock->show();
        m_sideTabs->setCurrentIndex(1);
        return;
    }
    if (m_sideTabs->currentIndex() == 1) {
        m_sideDock->hide();
        return;
    }
    m_sideTabs->setCurrentIndex(1);
}

void MainWindow::globalSearch()
{
    m_search->focusInput();
}

void MainWindow::toggleSourceMode()
{
    Tab *t = currentTab();
    if (!t || !t->host) return;
    // 纯源码开着时 Ctrl+/ 先退纯源码(回到进入前的模式)
    if (t->mode == QLatin1String("src")) {
        t->host->runScript(QStringLiteral("window.msbridge.setPlainSource(false)"));
        return;
    }
    t->host->runScript(QStringLiteral("window.msbridge.toggleMode()"));
}

// 纯源码:只看/改源码(行号),不对照预览 —— 与对照源码模式独立
void MainWindow::togglePlainSource()
{
    Tab *t = currentTab();
    if (!t || !t->host) return;
    const bool on = t->mode != QLatin1String("src");
    t->host->runScript(QStringLiteral("window.msbridge.setPlainSource(%1)")
        .arg(on ? QLatin1String("true") : QLatin1String("false")));
}

void MainWindow::toggleFullscreen()
{
    if (isFullScreen()) {
        // 退出全屏恢复进入前的窗口状态:无条件 showNormal 会把"最大化
        // + F11 + F11"的用户窗口缩小,记不住原状是老问题
        if (m_fullscreenWasMax) showMaximized();
        else showNormal();
    } else {
        m_fullscreenWasMax = isMaximized();
        showFullScreen();
    }
}

void MainWindow::openDevTools()
{
    Tab *t = currentTab();
    if (t && t->host)
        t->host->openDevTools();
}

// 隐藏入口:Ctrl+`(反引号)。未解锁时弹密码框(默认 mswrite,可经
// QSettings devPassword 覆盖),验证通过才解锁开发者模式 —— 菜单项出现、
// 全局 DevTools 开关打开、之后 Ctrl+~ 直接打开 DevTools。解锁仅本次运行有效。
void MainWindow::promptDevMode()
{
    if (m_devMode) {   // 已解锁:变成直接打开 DevTools 的快捷键
        openDevTools();
        return;
    }
    bool ok = false;
    const QString pwd = QInputDialog::getText(this, tr("开发者模式"),
        tr("输入访问密码:"), QLineEdit::Password, QString(), &ok);
    if (!ok)
        return;
    const QString expected = AppSettings().value(QStringLiteral("devPassword"),
                                               QStringLiteral("mswrite")).toString();
    if (pwd != expected) {
        statusBar()->showMessage(tr("密码不正确"), 3000);
        qWarning() << "Mswrite: 开发者模式密码验证失败";
        return;
    }
    m_devMode = true;
    WebViewHost::setDevToolsEnabled(true);
    if (m_devToolsAction)
        m_devToolsAction->setVisible(true);
    statusBar()->showMessage(
        tr("开发者模式已开启(本次运行有效):Shift+F12 或 视图→开发者工具"), 6000);
    qWarning() << "Mswrite: 开发者模式已解锁(密码验证通过)";
}

void MainWindow::handlePickImage()
{
    Tab *t = currentTab();
    if (!t || !t->host)
        return;
    const QPointer<WebViewHost> editor(t->host);
    const QString src = QFileDialog::getOpenFileName(this, tr("插入图片"),
        m_workspace, tr("图片 (*.png *.jpg *.jpeg *.gif *.webp *.bmp *.svg);;所有文件 (*.*)"));
    if (src.isEmpty())
        return;
    t = editor ? tabForHost(editor) : nullptr;
    if (!t) return;
    // 拷入文档 assets(与粘贴同款流程)
    QByteArray bytes;
    if (!FileService::readBytes(src, 32 * 1024 * 1024, &bytes)) {
        statusBar()->showMessage(tr("无法读取图片，或图片超过 32 MB"), 3000);
        return;
    }
    const QString b64 = QString::fromLatin1(bytes.toBase64());
    QString error;
    const QString rel = saveImageAsset(*t, b64, QFileInfo(src).suffix(), &error);
    if (rel.isEmpty()) {
        statusBar()->showMessage(tr("图片未插入:%1").arg(error), 4000);
        return;
    }
    const QString base = QFileInfo(rel).completeBaseName();
    const QString md = QStringLiteral("\n![") + base + QStringLiteral("](")
                     + rel + QStringLiteral(")\n");
    t->host->runScript(Bridge::call(QStringLiteral("insertText"), { md }));
    statusBar()->showMessage(tr("已插入 %1").arg(rel), 3000);
}

// 菜单/右键"粘贴":剪贴板由 C++ 读 —— Qt 有完整权限,而页面侧
// document.execCommand('paste') 在 Chromium 下需要剪贴板读权限、
// WebView2 默认拒绝,旧实现等于空操作
void MainWindow::pasteFromClipboard()
{
    Tab *t = currentTab();
    if (!t || !t->host)
        return;
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    if (!mime)
        return;

    const auto insertImage = [this, t](const QByteArray &bytes, const QString &fmtOrSuffix) {
        t->host->runScript(QStringLiteral("window.msbridge.captureImagePaste(0)"));
        QString error;
        const QString rel = saveImageAsset(*t, QString::fromLatin1(bytes.toBase64()),
                                          fmtOrSuffix, &error);
        if (rel.isEmpty()) {
            statusBar()->showMessage(tr("图片未插入:%1").arg(error), 4000);
            t->host->runScript(Bridge::call(QStringLiteral("imageRejected"), { 0, error }));
            return;
        }
        t->host->runScript(Bridge::call(QStringLiteral("imageSaved"), { 0, rel }));
        statusBar()->showMessage(tr("已插入 %1").arg(rel), 3000);
    };

    // 1) 位图(截图/复制图片):统一转 PNG 落盘
    if (mime->hasImage()) {
        QImage img = QApplication::clipboard()->image();
        if (img.isNull()) img = QApplication::clipboard()->pixmap().toImage();
        if (!img.isNull()) {
            QByteArray bytes;
            QBuffer buf(&bytes);
            buf.open(QIODevice::WriteOnly);
            if (img.save(&buf, "PNG")) {
                insertImage(bytes, QStringLiteral("image/png"));
                return;
            }
        }
    }
    // 2) 复制的是图片文件(资源管理器 Ctrl+C):按原格式落盘
    if (mime->hasUrls()) {
        static const QStringList kImgSuffix = { QStringLiteral("png"), QStringLiteral("jpg"),
            QStringLiteral("jpeg"), QStringLiteral("gif"), QStringLiteral("webp"),
            QStringLiteral("bmp"), QStringLiteral("svg"), QStringLiteral("avif") };
        for (const QUrl &u : mime->urls()) {
            const QString p = u.toLocalFile();
            if (p.isEmpty() || !QFileInfo(p).isFile())
                continue;
            const QString suffix = QFileInfo(p).suffix().toLower();
            if (!kImgSuffix.contains(suffix))
                continue;
            QByteArray bytes;
            if (FileService::readBytes(p, 32 * 1024 * 1024, &bytes)) insertImage(bytes, suffix);
            else statusBar()->showMessage(tr("无法读取图片，或图片超过 32 MB"), 3000);
            return;
        }
    }
    // 3) 文本
    if (mime->hasText() && !mime->text().isEmpty()) {
        t->host->runScript(Bridge::call(QStringLiteral("pasteText"), { mime->text() }));
        return;
    }
    statusBar()->showMessage(tr("剪贴板里没有可粘贴的内容"), 2500);
}

// 右键菜单:编辑命令 + 文字颜色(原生 QMenu,色块图标)
void MainWindow::showEditorContextMenu(bool math, bool mathBold)
{
    QMenu menu(this);
    // 菜单放大:默认字号与行距在高分屏上偏小
    const QString menuCss = QStringLiteral(
        "QMenu{font-size:15px;padding:6px 4px;}"
        "QMenu::item{padding:8px 34px 8px 12px;min-width:132px;}"
        "QMenu::separator{height:1px;margin:7px 10px;}");
    menu.setStyleSheet(menuCss);

    auto run = [this](const QString &js) {
        Tab *t = currentTab();
        if (t && t->host)
            t->host->runScript(js);
    };
    menu.addAction(tr("剪切(&T)"), QKeySequence::Cut, this, [run] {
        run(QStringLiteral("window.msbridge.editCmd('cut')")); });
    menu.addAction(tr("复制(&C)"), QKeySequence::Copy, this, [run] {
        run(QStringLiteral("window.msbridge.editCmd('copy')")); });
    menu.addAction(tr("粘贴(&P)"), QKeySequence::Paste, this, &MainWindow::pasteFromClipboard);
    menu.addAction(tr("全选(&A)"), QKeySequence::SelectAll, this, [run] {
        run(QStringLiteral("window.msbridge.editCmd('selectAll')")); });
    menu.addSeparator();

    if (math) {
        QAction *bold = menu.addAction(tr("公式加粗(&B)"));
        bold->setCheckable(true);
        bold->setChecked(mathBold);
        bold->setShortcut(QKeySequence::Bold);
        connect(bold, &QAction::triggered, this, [run] {
            run(QStringLiteral("window.msbridge.toggleMathBold()"));
        });
    }
    QMenu *colorMenu = menu.addMenu(math ? tr("公式颜色(&O)") : tr("文字颜色(&O)"));
    colorMenu->setStyleSheet(menuCss);
    const QList<QPair<QString, QString>> colors = {
        { QStringLiteral("#000000"), tr("黑色(默认,清除颜色)") },
        { QStringLiteral("#e74c3c"), tr("红色") },
        { QStringLiteral("#9b59b6"), tr("紫色") },
        { QStringLiteral("#3498db"), tr("蓝色") },
        { QStringLiteral("#2ecc71"), tr("绿色") },
        { QStringLiteral("#f1c40f"), tr("黄色") },
        { QStringLiteral("#e67e22"), tr("橙色") },
        { QStringLiteral("#95a5a6"), tr("灰色") },
    };
    for (const auto &c : colors) {
        // 色块图标:18px + 描边,浅色(黄/灰)也能看清边界
        QPixmap pm(18, 18);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor(0, 0, 0, 70)));
            p.setBrush(QColor(c.first));
            p.drawRoundedRect(QRectF(1, 1, 16, 16), 3, 3);
        }
        QAction *act = colorMenu->addAction(QIcon(pm), c.second);
        const QString hex = c.first;
        connect(act, &QAction::triggered, this, [this, run, hex] {
            qWarning() << "Mswrite: 颜色选择" << hex;
            run(Bridge::call(QStringLiteral("applyColor"),
                             { hex == QLatin1String("#000000")
                                   ? QStringLiteral("clear") : hex }));
        });
    }
    menu.exec(QCursor::pos());
}

void MainWindow::handleReplaceDialog(const QString &prefill)
{
    Tab *t = currentTab();
    if (!t || !t->host)
        return;
    const QPointer<WebViewHost> editor(t->host);
    bool okFind = false;
    const QString find = QInputDialog::getText(this, tr("替换 — 查找"), tr("查找内容:"),
                                               QLineEdit::Normal, prefill, &okFind);
    if (!okFind || find.isEmpty())
        return;
    bool okRepl = false;
    const QString repl = QInputDialog::getText(this, tr("替换 — 替换为"),
                                               tr("将 \"%1\" 替换为:").arg(find),
                                               QLineEdit::Normal, QString(), &okRepl);
    if (!okRepl || !editor || !tabForHost(editor))
        return; // 取消不能当成"替换成空"(会把所有命中删掉)
    editor->runScript(Bridge::call(QStringLiteral("replaceAll"), { find, repl }));
}

void MainWindow::onOutlineGoto(int index)
{
    Tab *t = currentTab();
    if (t && t->host)
        t->host->runScript(Bridge::call(QStringLiteral("scrollToHeading"), { index }));
}

// ---------------------------------------------------------------------------
// 搜索
// ---------------------------------------------------------------------------

void MainWindow::onSearchRequested(const QString &scope, const QString &query)
{
    if (m_searchCancelled) m_searchCancelled->store(true);
    if (query.trimmed().isEmpty()) return;
    if (scope == QLatin1String("doc")) {
        Tab *t = currentTab();
        if (t && t->host) {
            t->host->runScript(Bridge::call(QStringLiteral("searchInDoc"), { query }));
        } else if (t && t->pdf) {
            // PDF 阅读器有自己的搜索(Ctrl+F):这里静默跳过会让用户以为
            // "按了回车没反应",明确指路
            m_search->showStatus(tr("当前是 PDF 标签,请用 Ctrl+F 在阅读器内搜索"));
        } else {
            m_search->showStatus(tr("请先打开一个文档"));
        }
        return;
    }
    // 工作区递归搜索(后台线程,避免大工作区冻结 UI)
    const QString ws = m_workspace;
    if (ws.isEmpty() || !QFileInfo(ws).isDir()) {
        m_search->showStatus(tr("尚未打开工作区(文件 → 打开文件夹)"));
        return;
    }
    m_search->showStatus(tr("正在搜索..."));
    const QString lower = query.toLower();
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_searchCancelled = cancelled;
    // 捕获值列表按值拷贝,线程内不碰任何 UI 成员
    const auto future = QtConcurrent::run([ws, lower, cancelled]() -> QVector<QPair<QString, QString>> {
        QVector<QPair<QString, QString>> results;
        QDirIterator it(ws,
                        { QStringLiteral("*.md"), QStringLiteral("*.markdown"),
                          QStringLiteral("*.mdown"), QStringLiteral("*.txt") },
                        QDir::Files, QDirIterator::Subdirectories);
        constexpr int kMaxFiles = 2000, kMaxTotal = 200, kMaxPerFile = 10;
        int fileCount = 0;
        while (!cancelled->load() && it.hasNext() && fileCount < kMaxFiles && results.size() < kMaxTotal) {
            const QString p = QDir::cleanPath(it.next());
            ++fileCount;
            bool ok = false;
            const QString content = FileService::readFile(p, &ok);
            if (!ok)
                continue;
            int hitsInFile = 0;
            int lineNumber = 0;
            for (const auto rawLine : QStringView(content).tokenize(QLatin1Char('\n'))) {
                if (hitsInFile >= kMaxPerFile || results.size() >= kMaxTotal || cancelled->load()) break;
                ++lineNumber;
                const QStringView line = rawLine.trimmed();
                if (!line.isEmpty() && line.contains(lower, Qt::CaseInsensitive)) {
                    results.append({ p,
                                     QStringLiteral("%1:%2").arg(lineNumber).arg(line.left(80).toString()) });
                    ++hitsInFile;
                }
            }
        }
        return results;
    });
    m_searchWatcher.setFuture(future);
}

void MainWindow::onSearchFileResult(const QString &path, const QString &lineText)
{
    // lineText 形如 "12:正文..."
    QString snippet = lineText;
    const int colon = lineText.indexOf(QLatin1Char(':'));
    if (colon > 0)
        snippet = lineText.mid(colon + 1);
    if (openPath(path)) {
        Tab *t = currentTab();
        if (t && t->host)
            t->host->runScript(Bridge::call(QStringLiteral("scrollToText"), { snippet }));
    }
}

void MainWindow::onSearchDocResult(int blockIndex)
{
    Tab *t = currentTab();
    if (t && t->host)
        t->host->runScript(Bridge::call(QStringLiteral("scrollToBlock"), { blockIndex }));
}

// ---------------------------------------------------------------------------
// 导出
// ---------------------------------------------------------------------------

QString MainWindow::composeExportHtml(const QString &bodyHtml, const Tab &tab, bool bare)
{
    const QString webDir = resourcesWebDir();
    const QString title = !tab.path.isEmpty() ? QFileInfo(tab.path).completeBaseName()
                                              : tr("未命名");
    // 无样式 HTML(Typora 同名导出):只保留语义标签 + KaTeX 最小 CSS,
    // 公式仍可读;其余样式全部不注入,交给使用方自行排版
    if (bare) {
        return QStringLiteral("<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n")
            + QStringLiteral("<title>") + title.toHtmlEscaped() + QStringLiteral("</title>\n")
            + QStringLiteral("<style>\n") + katexExportCss(webDir)
            + QStringLiteral("\n</style>\n</head>\n<body>\n<article class=\"vditor-reset\">\n")
            + bodyHtml + QStringLiteral("\n</article>\n</body>\n</html>\n");
    }
    // 主题相关的四个 CSS 按 (webDir, 主题) 缓存:导出不应每次都做 4 次盘读
    static QHash<QString, QStringList> baseCssCache;
    const QString cssKey = webDir + QLatin1Char('\n') + m_theme;
    QStringList css;
    const auto cached = baseCssCache.find(cssKey);
    if (cached != baseCssCache.end()) {
        css = *cached;
    } else {
        const QString contentTheme = m_theme == QLatin1String("dark")
                                         ? QStringLiteral("dark")
                                         : (m_theme == QLatin1String("paper")
                                                ? QStringLiteral("wechat")
                                                : QStringLiteral("light"));
        css << readAll(webDir + QStringLiteral("/vditor/dist/index.css"))
            << readAll(webDir + QStringLiteral("/vditor/dist/css/content-theme/")
                       + contentTheme + QStringLiteral(".css"))
            << readAll(webDir + QStringLiteral("/vditor/dist/js/highlight.js/styles/")
                       + (m_theme == QLatin1String("dark") ? QStringLiteral("dark")
                                                           : QStringLiteral("github"))
                       + QStringLiteral(".min.css"))
            << readAll(webDir + QStringLiteral("/themes/") + m_theme + QStringLiteral(".css"));
        baseCssCache.insert(cssKey, css);
    }
    css << katexExportCss(webDir);

    // Vditor 的颜色变量定义在 .vditor 选择器上,导出页没有该类,
    // 不内联的话正文颜色全部丢失
    const QString vars = QStringLiteral(
        ":root{--border-color:#d1d5da;--second-color:rgba(88,96,105,.36);"
        "--panel-background-color:#fff;--toolbar-background-color:#f6f8fa;"
        "--toolbar-icon-color:#586069;--textarea-background-color:#fafbfc;"
        "--textarea-text-color:#24292e;--heading-border-color:#eaecef;"
        "--blockquote-color:#6a737d;--ir-heading-color:#660e7a;"
        "--ir-title-color:#4f4f4f;--ir-bi-color:#4f4f4f;--ir-link-color:#4285f4;"
        "--ir-bracket-color:rgba(88,96,105,.36);--ir-paren-color:rgba(88,96,105,.36);"
        "--code-background:#f6f8fa;}");
    const QString paperVars = QStringLiteral(
        ":root{--border-color:#dcd7c9;--second-color:rgba(122,112,92,.36);"
        "--panel-background-color:#fffdf7;--toolbar-background-color:#f2eee2;"
        "--toolbar-icon-color:#7a705c;--textarea-background-color:#f7f4ed;"
        "--textarea-text-color:#3f3f3f;--heading-border-color:#e8e3d5;"
        "--blockquote-color:#7a705c;--ir-heading-color:#8b5e3c;"
        "--ir-title-color:#504a3f;--ir-bi-color:#504a3f;--ir-link-color:#b8860b;"
        "--ir-bracket-color:rgba(122,112,92,.36);--ir-paren-color:rgba(122,112,92,.36);"
        "--code-background:#efe9d8;}body{background:#f7f4ed;color:#3f3f3f;}");
    const QString darkVars = QStringLiteral(
        ":root{--border-color:#3c3c3c;--second-color:rgba(158,158,158,.36);"
        "--panel-background-color:#252526;--toolbar-background-color:#252526;"
        "--toolbar-icon-color:#c5c5c5;--textarea-background-color:#1e1e1e;"
        "--textarea-text-color:#d4d4d4;--heading-border-color:#37373d;"
        "--blockquote-color:#9d9d9d;--ir-heading-color:#c586c0;"
        "--ir-title-color:#d4d4d4;--ir-bi-color:#d4d4d4;--ir-link-color:#569cd6;"
        "--ir-bracket-color:rgba(158,158,158,.45);--ir-paren-color:rgba(158,158,158,.45);"
        "--code-background:#252526;}body{background:#1e1e1e;color:#d4d4d4;}");

    const QString exportCss = QStringLiteral(R"CSS(
:root{--ms-font-size:%1px;}
body.ms-export{margin:0;}
body.ms-export .ms-export-article{max-width:856px;margin:0 auto;padding:40px 28px;box-sizing:border-box;}
body.ms-export .vditor-reset{font-size:var(--ms-font-size,16px);line-height:1.75;}
body.ms-export .vditor-reset blockquote{border-left:none;color:inherit;background:rgba(91,141,239,0.07);border-radius:8px;padding:8px 14px;margin:10px 0;}
body.ms-export .vditor-reset pre{margin:8px 0;padding:12px 16px;border-radius:6px;overflow:auto;line-height:inherit;background:var(--code-background,#f6f8fa)!important;}
body.ms-export .vditor-reset pre code{display:block;padding:0!important;background:transparent!important;white-space:pre-wrap;overflow-wrap:anywhere;word-break:break-word;max-height:none!important;}
body.ms-export .vditor-reset code{font-family:"Cascadia Code","JetBrains Mono",Consolas,"Courier New",monospace;}
body.ms-export .vditor-reset > .language-math,body.ms-export .vditor-reset div.language-math{margin:6px 0!important;padding:2px 0;text-align:center;background:transparent!important;min-height:1.25em;}
body.ms-export .vditor-reset > .language-math .katex-display,body.ms-export .vditor-reset div.language-math .katex-display{margin:0!important;display:flex!important;align-items:center;justify-content:center;}
body.ms-export .vditor-reset .katex-display{margin:0.2em 0!important;}
body.ms-export .vditor-reset img{max-width:100%;height:auto;}
body.ms-export .vditor-reset img:not(.emoji){vertical-align:middle;}
body.ms-export .hljs-keyword,body.ms-export .hljs-selector-tag{color:#0057d9;}
body.ms-export .hljs-title,body.ms-export .hljs-title.function_,body.ms-export .hljs-title.class_,body.ms-export .hljs-built_in,body.ms-export .hljs-type{color:#16825d;}
body.ms-export .hljs-string,body.ms-export .hljs-attr{color:#b31d28;}
body.ms-export .hljs-number,body.ms-export .hljs-literal{color:#0550ae;}
body.ms-export .hljs-comment,body.ms-export .hljs-quote{color:#6a737d;font-style:italic;}
body.ms-export .hljs-meta{color:#6a737d;}
body.ms-export[data-ms-theme="dark"] .hljs-keyword,body.ms-export[data-ms-theme="dark"] .hljs-selector-tag{color:#569cd6;}
body.ms-export[data-ms-theme="dark"] .hljs-title,body.ms-export[data-ms-theme="dark"] .hljs-built_in,body.ms-export[data-ms-theme="dark"] .hljs-type{color:#4ec9b0;}
body.ms-export[data-ms-theme="dark"] .hljs-string{color:#ce9178;}
body.ms-export[data-ms-theme="dark"] .hljs-number,body.ms-export[data-ms-theme="dark"] .hljs-literal{color:#b5cea8;}
body.ms-export[data-ms-theme="dark"] .hljs-comment{color:#6a9955;}
@media print{
body.ms-export .ms-export-article{max-width:none;padding:0;}
/* Slice the original box at page breaks: only the first/last fragments have
   borders. Visible overflow lets long code blocks paginate normally. */
body.ms-export .vditor-reset pre:has(>code){border:0;border-top:0.75pt solid #000;border-bottom:0.75pt solid #000;border-radius:0;box-decoration-break:slice;-webkit-box-decoration-break:slice;overflow:visible;break-inside:auto;}
/* 长代码行必须换行:固定 A4 纵向无缩放时,超宽行会整体被裁掉而不是折行 */
body.ms-export .vditor-reset pre code{white-space:pre-wrap!important;overflow-wrap:anywhere!important;word-break:break-word!important;}
}
)CSS").arg(m_fontSize);
    css << exportCss;
    // 经典表格跟随设置:导出页同样占满宽度、按内容分配列宽、清晰边框与表头底色
    if (m_tableClassic) {
        const bool darkTable = m_theme == QLatin1String("dark");
        css << QStringLiteral(
            "body.ms-export .vditor-reset table{display:table!important;width:100%!important;"
            "table-layout:auto;border-collapse:collapse!important;margin:12px 0;"
            "overflow:visible!important;}\n"
            "body.ms-export .vditor-reset table th,body.ms-export .vditor-reset table td{"
            "border:1px solid %1!important;padding:8px 13px!important;line-height:1.7!important;vertical-align:middle;"
            "text-align:left;white-space:normal;overflow-wrap:anywhere;min-width:3em;}\n"
            "body.ms-export .vditor-reset table th{background:%2!important;font-weight:600;}\n"
            "body.ms-export .vditor-reset table tbody tr:nth-child(2n){background:transparent!important;}\n")
            .arg(darkTable ? "#3c3c3c" : "#d0d7de", darkTable ? "#252526" : "#f6f8fa");
    }

    const QString varBlock = (m_theme == QLatin1String("dark"))
                                 ? darkVars
                                 : (m_theme == QLatin1String("paper") ? paperVars : vars);
    return QStringLiteral("<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n")
        + QStringLiteral("<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; "
                         "style-src 'unsafe-inline'; img-src https: http: file: data: blob:; font-src data: file:; "
                         "script-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'\">\n")
        + QStringLiteral("<title>") + title.toHtmlEscaped() + QStringLiteral("</title>\n")
        + QStringLiteral("<style>\n") + varBlock + QLatin1Char('\n')
        + css.join(QLatin1Char('\n')) + QStringLiteral("\n</style>\n</head>\n")
        + QStringLiteral("<body class=\"ms-export\" data-ms-theme=\"") + m_theme.toHtmlEscaped()
        + QStringLiteral("\">\n<article class=\"vditor-reset ms-export-article\">\n")
        + bodyHtml
        + QStringLiteral("\n</article>\n</body>\n</html>\n");
}

void MainWindow::exportHtml() { requestExport(kExportHtml); }
void MainWindow::exportPdf()  { requestExport(kExportPdf); }
void MainWindow::exportWord() { requestExport(kExportWord); }

void MainWindow::requestExport(int kind)
{
    Tab *t = currentTab();
    if (!t || !t->host) {
        // PDF 标签没有编辑器宿主:给一句反馈而不是静默吞掉(菜单已禁用,
        // 这里兜住快捷键/程序化调用)
        statusBar()->showMessage(tr("PDF 标签不支持导出，请切换到 Markdown 文档"), 4000);
        return;
    }
    if (m_exportBusy) {
        statusBar()->showMessage(tr("正在导出，请等待当前导出完成"), 3000);
        return;
    }
    m_exportBusy = true;
    m_exportSource = t->host;
    m_exportKind = kind;
    const int request = ++m_exportRequest;
    // TXT 走纯文本提取(不走渲染 HTML 管线);其余取渲染后 HTML
    t->host->runScript(kind == kExportText
        ? Bridge::call(QStringLiteral("requestText"), { request })
        : QStringLiteral("window.msbridge.requestHtml(%1)").arg(request));
    QTimer::singleShot(30000, this, [this, request] {
        if (m_exportBusy && m_exportRequest == request && m_exportKind >= 0) {
            resetExport();
            statusBar()->showMessage(tr("导出等待超时，请重试"), 5000);
        }
    });
}

void MainWindow::resetExport()
{
    m_exportBusy = false;
    m_exportKind = -1;
    m_exportPrintPending = false;
    m_exportImagePending = false;
    m_exportImageTarget.clear();
    m_exportSource.clear();
    m_exportPdfTarget.clear();
    m_exportNavPending = false;
    if (m_exportHost) {
        m_exportHost->setAlwaysVisible(false);
        m_exportHost->hide();
    }
}

void MainWindow::finishExport(const QString &bodyHtml, Tab *tab)
{
    if (m_exportKind < 0 || !tab)
        return;
    const int kind = m_exportKind;
    m_exportKind = -1;

    // 用"回传 html 的那个标签",而不是 currentTab():请求与回传之间
    // 用户可能已切标签,否则导出文件名与图片映射会张冠李戴
    const Tab docTab = *tab; // Stable across modal dialogs and tab-vector moves.
    const QString base = docTab.path.isEmpty()
                             ? (docTab.titleHint.isEmpty() ? tr("未命名")
                                                           : docTab.titleHint)
                             : QFileInfo(docTab.path).completeBaseName();
    // 打印不需要保存目标:其余类型弹另存为,打印直接走渲染 + 系统打印对话框
    const bool toPrinter = kind == kExportPrint;
    QString filter;
    if (kind == kExportPdf)
        filter = tr("PDF 文档 (*.pdf)");
    else if (kind == kExportWord)
        filter = tr("Word 文档 (*.doc)");
    else if (kind == kExportImage)
        filter = tr("PNG 图片 (*.png)");
    else
        filter = tr("HTML 页面 (*.html *.htm)");

    QString target;
    if (!toPrinter) {
        target = QFileDialog::getSaveFileName(this, tr("导出"),
            (docTab.path.isEmpty() ? m_files->defaultSaveDir() : QFileInfo(docTab.path).absolutePath())
                + QStringLiteral("/")
                + base + (kind == kExportPdf ? QStringLiteral(".pdf")
                           : kind == kExportWord ? QStringLiteral(".doc")
                           : kind == kExportImage ? QStringLiteral(".png")
                                                 : QStringLiteral(".html")),
            filter);
        if (target.isEmpty()) {
            resetExport();
            return;
        }
        if (QFileInfo(target).suffix().isEmpty())
            target += kind == kExportPdf ? QStringLiteral(".pdf")
                : kind == kExportWord ? QStringLiteral(".doc")
                : kind == kExportImage ? QStringLiteral(".png") : QStringLiteral(".html");
    }

    QString doc = composeExportHtml(bodyHtml, docTab, kind == kExportHtmlBare);

    // 图片路径统一还原/转换:
    //   内部虚拟域 URL(imgpool*/doc*)与原始绝对路径都可能出现
    //   PDF      -> 虚拟域 URL 保留(导出页已映射),绝对路径转为虚拟域 URL
    //   HTML/Word-> 全部还原为 file:/// 本地路径
    {
        QList<ImgMap> all = m_imgMaps;
        if (!docTab.docHost.isEmpty()) all.append({docTab.docHost, docTab.docDir});
        for (const Tab &t : m_tabs) {
            if (!t.docHost.isEmpty() && !t.docDir.isEmpty())
                all.append({ t.docHost, t.docDir });
        }
        for (const ImgMap &m : all) {
            const QString hostUrl = QStringLiteral("https://") + m.host + QLatin1Char('/');
            const QString fileUrl = QUrl::fromLocalFile(QDir(m.dir).absolutePath()
                                    + QLatin1Char('/')).toString(QUrl::FullyEncoded);
            // 打印/导出 PDF/长图同:虚拟域 URL 保留(导出页已映射)
            if (kind == kExportPdf || toPrinter || kind == kExportImage) {
                doc.replace(fileUrl, hostUrl);
            } else {
                doc.replace(hostUrl, fileUrl);
            }
        }
    }

    if (kind == kExportPdf || toPrinter || kind == kExportImage) {
        m_exportPrintPending = toPrinter;
        m_exportImagePending = kind == kExportImage;
        m_exportImageTarget = target;
        // 写临时页 → 导出页加载 → (打印:系统打印对话框 / PDF:落盘)
        const QString exeDir = QCoreApplication::applicationDirPath();
        QDir().mkpath(AppData::cacheDir() + QStringLiteral("/export-tmp"));
        m_exportAlternates = !m_exportAlternates;
        const QString name = QStringLiteral("/export-%1.html")
                                 .arg(m_exportAlternates ? 'a' : 'b');
        const QByteArray bytes = doc.toUtf8();
        QFile f(AppData::cacheDir() + QStringLiteral("/export-tmp") + name);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || f.write(bytes) != bytes.size()) {
            QMessageBox::warning(this, tr("导出失败"), tr("无法写入临时导出页"));
            resetExport();
            return;
        }
        qWarning() << "Mswrite: 临时导出页已写" << (AppData::cacheDir() + "/export-tmp" + name)
                << doc.size() << "字符";
        f.close(); // Flush before the browser starts requesting the export page.
        m_exportPdfTarget = toPrinter ? QStringLiteral("__print__")
                          : kind == kExportImage ? QStringLiteral("__image__") : target;
        ensureExportHost();
        if (!docTab.docHost.isEmpty()) m_exportHost->addHostMapping(docTab.docHost, docTab.docDir);
        // 映射必须在每次导出时补:导出宿主只创建一次,映射是创建时登记的,
        // 换文档(或另存为换了目录)后 docHost 变了,不补就解析不到图片。
        // 所有标签一起映射:正文里可能引用其它已打开文档目录下的绝对路径
        for (const Tab &t : m_tabs) {
            if (!t.docHost.isEmpty() && !t.docDir.isEmpty())
                m_exportHost->addHostMapping(t.docHost, t.docDir);
        }
        // 图片池目录同样要补:用户可能在首次导出之后又新增了图片目录,
        // 导出宿主创建时登记的映射不含新池,后续 PDF/PNG 导出会裂图
        for (const ImgMap &m : m_imgMaps)
            m_exportHost->addHostMapping(m.host, m.dir);
        const QString url = QStringLiteral("https://export.local/export-%1.html")
                                .arg(m_exportAlternates ? 'a' : 'b');
        m_exportHost->setAlwaysVisible(true);
        // 导出页必须在"显示"状态下渲染(隐藏会被 WebView2 挂起 → 空白 PDF),
        // 但不必铺满窗口:放右下角一个小窗,用户只瞥见一个小方块。
        // 打印版式由 A4 页面盒(PrintSettings)决定,与视口大小无关
        const int ew = 240, eh = 160;
        m_exportHost->setGeometry(qMax(0, width() - ew - 16),
                                  qMax(0, height() - eh - 16), ew, eh);
        m_exportHost->show();
        m_exportHost->raise();
        // 三条出口文案:打印对话框 / 长图 / PDF 落盘
        statusBar()->showMessage(toPrinter ? tr("正在打开打印对话框…")
                           : kind == kExportImage ? tr("正在渲染长图…")
                                                  : tr("正在导出 PDF..."), 0);
        if (m_exportHost->isPageReady()) {
            m_exportHost->navigate(url);
        } else {
            m_exportNavPending = true; // 宿主就绪后由 pageReady 驱动
            m_exportNavUrl = url;
        }
        QTimer::singleShot(30000, this, [this, request = m_exportRequest] {
            if (m_exportBusy && m_exportRequest == request && !m_exportPdfTarget.isEmpty()) {
                resetExport();
                // 通用文案:该看门狗同时服务 PDF/打印/长图,写死"PDF"会误导
                statusBar()->showMessage(tr("导出页加载超时，请重试"), 5000);
            }
        });
        return;
    }

    // HTML / Word:直接写盘
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly)) {
        resetExport();
        QMessageBox::warning(this, tr("导出失败"), tr("无法写入:\n%1").arg(target));
        return;
    }
    QString out = doc;
    if (kind == kExportWord) {
        // Word 可直接打开的 HTML(加 Office 命名空间)
        out.replace(QLatin1String("<html lang=\"zh-CN\">"),
                    QStringLiteral("<html xmlns:o=\"urn:schemas-microsoft-com:office:office\" "
                                   "xmlns:w=\"urn:schemas-microsoft-com:office:word\" "
                                   "xmlns=\"http://www.w3.org/TR/REC-html40\" lang=\"zh-CN\">"));
    }
    const QByteArray bytes = out.toUtf8();
    const bool ok = f.write(bytes) == bytes.size() && f.commit();
    resetExport();
    statusBar()->showMessage(ok ? tr("已导出 %1").arg(target) : tr("导出失败:无法写入 %1").arg(target), 5000);
}

// TXT 导出:纯文本另存(文件名推导与 finishExport 同源;内容不经 HTML 管线)
void MainWindow::finishExportText(const QString &text)
{
    m_exportKind = -1;   // 消费掉本轮导出类型
    const Tab docTab = tabForHost(m_exportSource) ? *tabForHost(m_exportSource) : Tab{};
    const QString base = docTab.path.isEmpty()
                             ? (docTab.titleHint.isEmpty() ? tr("未命名") : docTab.titleHint)
                             : QFileInfo(docTab.path).completeBaseName();
    QString target = QFileDialog::getSaveFileName(this, tr("导出纯文本"),
        (docTab.path.isEmpty() ? m_files->defaultSaveDir() : QFileInfo(docTab.path).absolutePath())
            + QStringLiteral("/") + base + QStringLiteral(".txt"),
        tr("纯文本 (*.txt)"));
    if (target.isEmpty()) {
        resetExport();
        return;
    }
    if (QFileInfo(target).suffix().isEmpty())
        target += QStringLiteral(".txt");
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly)) {
        resetExport();
        QMessageBox::warning(this, tr("导出失败"), tr("无法写入:\n%1").arg(target));
        return;
    }
    const QByteArray bytes = (text + QStringLiteral("\n")).toUtf8();
    const bool ok = f.write(bytes) == bytes.size() && f.commit();
    resetExport();
    statusBar()->showMessage(ok ? tr("已导出 %1").arg(target)
                                : tr("导出失败:无法写入 %1").arg(target), 5000);
}

void MainWindow::ensureExportHost()
{
    if (m_exportHost)
        return;
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString tmpDir = AppData::cacheDir() + QStringLiteral("/export-tmp");
    QDir().mkpath(tmpDir);

    m_exportHost = new WebViewHost(this);
    m_exportHost->setAlwaysVisible(true);  // 逻辑可见:防止隐藏态挂起渲染
    m_exportHost->resize(240, 160);        // 小视口即可(打印版式由 A4 页面盒决定)
    m_exportHost->addHostMapping(QStringLiteral("export.local"), tmpDir);
    for (const ImgMap &m : m_imgMaps)
        m_exportHost->addHostMapping(m.host, m.dir);
    // 当前文档目录:导出页加载 ./assets 图片(经 doc{n}.local)用。
    // 注意每次导出都会在 finishExport 里补映射(换文档后 docHost 会变)
    if (const Tab *ct = currentTab(); ct && !ct->docHost.isEmpty() && !ct->docDir.isEmpty())
        m_exportHost->addHostMapping(ct->docHost, ct->docDir);
    m_exportHost->hide(); // 待导出时再显示
    m_exportHost->start(webviewDataDir(),
                        QString::fromLatin1(kVirtualHost), resourcesWebDir(),
                        QStringLiteral("about:blank"));

    connect(m_exportHost, &WebViewHost::navigated, this, [this](bool ok) {
        qWarning() << "Mswrite: 导出页 navigated ok=" << ok
                << "url=" << m_exportHost->currentUrl()
                << "待打印=" << !m_exportPdfTarget.isEmpty();
        if (!m_exportPdfTarget.isEmpty()
            && m_exportHost->currentUrl().contains(QLatin1String("export.local/export-"))) {
            if (!ok) {
                resetExport();
                statusBar()->showMessage(tr("PDF 导出页加载失败，请重试"), 5000);
                return;
            }
            // 硬闸:当前页确为本次导出页才打印(防止打印到旧页/空白页)
            const QString target = m_exportPdfTarget;
            m_exportPdfTarget.clear();
            qWarning() << "Mswrite: 进入渲染等待,目标" << target;
            // 先等页面真实渲染(字体/图片/布局),再打印,否则输出空白
            m_exportHost->waitRendered([this, target, request = m_exportRequest] {
                if (!m_exportBusy || request != m_exportRequest) return;
                qWarning() << "Mswrite: 渲染等待完成,开始打印";
                // 长图:量出整篇内容高度,把导出宿主拉成整页大小再整页截图
                if (m_exportImagePending) {
                    m_exportImagePending = false;
                    m_exportHost->evalWithResult(QStringLiteral(
                        "(function(){var a=document.querySelector('.ms-export-article');"
                        "return String(a?Math.ceil(Math.max(a.scrollHeight,"
                        "document.documentElement.scrollHeight)):600);})()"),
                        [this, request](const QString &raw) {
                            if (!m_exportBusy || request != m_exportRequest) return;
                            const int h = unquoteJsonString(raw).trimmed().toInt();
                            const int measured = h > 0 ? h : 600;
                            const int height = qBound(200, measured, 16000);
                            if (measured > 16000) {
                                // 截断必须可见:静默截断让用户拿到"少一截"的长图
                                // 还以为导出成功(内容丢失)。指明改用 PDF 分页导出
                                QMessageBox::information(this, tr("长图已被截断"),
                                    tr("文档高度约 %1 像素，超出单张长图 16000 像素上限，"
                                       "底部约 %2 像素的内容未包含在图片中。\n\n"
                                       "如需完整内容，请改用「导出 → PDF」分页导出。")
                                        .arg(measured).arg(measured - 16000));
                            }
                            // 940 = 正文 856 + 内边距 56 + 滚动余量:窄了会裁掉右缘;
                            // 右缘锚定,截图闪现时不遮左侧正文
                            m_exportHost->setGeometry(qMax(0, width() - 940 - 16), 8, 940, height);
                            m_exportHost->raise();
                            // 布局稳定一拍再截,否则图片底部缺失
                            QTimer::singleShot(500, this, [this, request] {
                                if (!m_exportBusy || request != m_exportRequest) return;
                                m_exportHost->capturePreviewToFile(m_exportImageTarget,
                                    [this, request](bool ok, HRESULT hr) {
                                        if (!m_exportBusy || request != m_exportRequest) return;
                                        if (ok)
                                            statusBar()->showMessage(
                                                tr("已导出长图 %1").arg(m_exportImageTarget), 5000);
                                        else
                                            statusBar()->showMessage(
                                                tr("导出图片失败(错误码见 mswrite.log)"), 5000);
                                        resetExport();
                                    });
                            });
                        });
                    return;
                }
                // 打印:调起系统打印对话框(Chromium 打印预览),不落盘
                if (m_exportPrintPending) {
                    m_exportPrintPending = false;
                    m_exportHost->showPrintUI([this, request](bool ok, HRESULT hr) {
                        if (!m_exportBusy || request != m_exportRequest) return;
                        if (ok)
                            statusBar()->showMessage(
                                tr("已在打印对话框中打开,选择打印机即可打印"), 6000);
                        else
                            statusBar()->showMessage(
                                tr("打开打印对话框失败(错误码见 mswrite.log)"), 5000);
                        resetExport();
                    });
                    return;
                }
                m_exportHost->printToPdf(target, [this, target, request](bool okPdf, HRESULT hr) {
                    if (!m_exportBusy || request != m_exportRequest) return;
                    if (okPdf) {
                        qWarning() << "Mswrite: PDF 导出成功" << target;
                        statusBar()->showMessage(tr("已导出 %1").arg(target), 4000);
                    } else {
                        qWarning() << "Mswrite: PDF 导出失败,错误码"
                                   << QStringLiteral("0x%1").arg(uint(hr), 8, 16, QChar('0'))
                                   << "目标:" << target;
                        statusBar()->showMessage(tr("导出 PDF 失败(错误码见 mswrite.log)"), 4000);
                    }
                    // 降级为可隐藏:否则 Chromium 认为永远可见,导出后持续耗 CPU
                    resetExport();
                });
            });
        }
    });
    connect(m_exportHost, &WebViewHost::pageReady, this, [this] {
        if (m_exportNavPending) {
            m_exportNavPending = false;
            m_exportHost->navigate(m_exportNavUrl);
        }
    });
}

// ---------------------------------------------------------------------------
// 组合键
// ---------------------------------------------------------------------------

bool MainWindow::handleAccelerator(int vk, bool ctrl, bool shift, bool alt)
{
    if (!ctrl)
        return false; // 无 Ctrl 组合:放行(编辑器级在 bridge.js 处理)
    // Ctrl+Alt 组合:页面级 Ctrl+=/-/0 已归整页缩放(Typora 语义),
    // 字号调整退到 Ctrl+Alt
    if (alt) {
        switch (vk) {
        case 0xBB: return changeFontSize(+1), true;     // Ctrl+Alt+= 放大字号
        case 0xBD: return changeFontSize(-1), true;     // Ctrl+Alt+- 缩小字号
        case '0':  return changeFontSize(0), true;      // Ctrl+Alt+0 重置字号
        default:   return false;                        // 其余 Alt 组合放行
        }
    }

    // 注意:编辑区焦点在 WebView2 的 Chromium 子窗口上,Qt 收不到按键,
    // 菜单里的 QKeySequence 在编辑区不生效 —— 快捷键必须在这里(或
    // bridge.js)登记,否则就是"菜单写着、按下去没反应"
    if (shift) {
        switch (vk) {
        case 'N':  return newWindow(), true;            // 新建窗口
        case 'S':  return saveFileAs(), true;           // 另存为
        case 'O':  return openFolder(), true;           // 打开文件夹
        case 'T':  return reopenClosedFile(), true;     // 重新打开关闭的文件
        case 'F':  return globalSearch(), true;         // 全局搜索
        case 'E':  return exportHtml(), true;           // 导出 HTML
        case 'P':  return exportPdf(), true;            // 导出 PDF
        case 'W':  return exportWord(), true;           // 导出 Word
        case '1':  return toggleOutlinePanel(), true;   // 大纲
        case '2':  return quickOpen(), true;            // 文档列表(快速打开)
        default:   return false;
        }
    }
    // PDF 标签:只处理文件级快捷键(打开/关闭/退出),编辑/保存/模式切换全跳过
    {
        Tab *ct = currentTab();
        const bool pdfTab = ct && ct->pdf;
        if (pdfTab) {
            switch (vk) {
            case 'O': return openFile(), true;
            case 'P': return quickOpen(), true;
            case 'W': return closeTab(currentTabIndex()), true;
            case 'Q': return close(), true;
            case 0xBB: { // Ctrl+= PDF 放大
                ct->pdf->zoomIn();
                return true;
            }
            case 0xBD: { // Ctrl+- PDF 缩小
                ct->pdf->zoomOut();
                return true;
            }
            case 'C': return ct->pdf->copySelection(), true;
            case 'A': return ct->pdf->selectAll(), true;
            case 'F': return ct->pdf->startSearch(), true;
            case '0': { // Ctrl+0 适宽
                ct->pdf->zoomFitWidth();
                return true;
            }
            default: return false;
            }
        }
    }
    switch (vk) {
    case 'V':    return pasteFromClipboard(), true;    // Screenshot-only native accelerator route.
    case 'S':    return saveFile(), true;
    case 'O':    return openFile(), true;
    case 'P':    return quickOpen(), true;
    case 'N':    return newTab(), true;                 // 新建(标签)
    case 'W':    return closeTab(currentTabIndex()), true;
    case 'Q':    return close(), true;
    case 'F': {  // Ctrl+F:转发给页面顶部查找栏(当前文档,输入即定位)
        Tab *ft = currentTab();
        if (ft) ft->host->runScript(QStringLiteral("window.msbridge.openFind()"));
        return true;
    }
    case 0xBF:   if (shift) return togglePlainSource(), true;   // Ctrl+Shift+/ 纯源码
                 return toggleSourceMode(), true;             // Ctrl+/ 源码模式
    case 0xBB: {  // Ctrl+= 整页放大(Typora 语义)
        Tab *zt = currentTab();
        if (zt) applyZoom(*zt, zt->zoom + 0.05);
        return true;
    }
    case 0xBD: {  // Ctrl+- 整页缩小
        Tab *zt = currentTab();
        if (zt) applyZoom(*zt, zt->zoom - 0.05);
        return true;
    }
    case 0xBC:   return showPrefs(), true;              // Ctrl+, 偏好设置
    case 0xC0: { // Ctrl+`(反引号):隐藏入口 —— 验证密码解锁开发者模式
        promptDevMode();
        return true;
    }
    default:     return false;                          // 其余放行给页面
    }
}

// ---------------------------------------------------------------------------
// AI 写作助手
// ---------------------------------------------------------------------------

// 懒创建 AI 独立窗口:启动零开销,首次打开才建线程。
// 窗口无父(与主窗口解绑):主窗口最小化/切后台都不影响 AI 使用
void MainWindow::ensureAiDock()
{
    if (m_aiDock)
        return;
    m_aiDock = new AiChatDock(); // 故意不传父窗口
    m_aiDock->setMathMode(m_mathMode);
    // 无已保存几何(首次/新机器)时:与主窗口【同高】、【2/3 宽】,摆在主窗
    // 口右侧;有则恢复用户上次的位置(旧版本默认 883x1096 比不少屏幕还高,
    // 曾把超大几何存进设置 —— 恢复后超出当前屏幕时按屏幕钳回)
    const QRect aiAvail = screen() ? screen()->availableGeometry() : QRect();
    if (AppSettings().value(QStringLiteral("aiGeometry")).toByteArray().isEmpty()) {
        const QRect mg = geometry();
        int w = qRound(mg.width() * 2.0 / 3.0);
        int h = mg.height();
        if (!aiAvail.isEmpty()) {
            w = qBound(460, w, qMax(460, aiAvail.width()));
            h = qBound(520, h, qMax(520, aiAvail.height()));
        }
        m_aiDock->resize(w, h);
        const int gap = 12;
        QPoint pos(mg.right() + gap, mg.y());
        if (!aiAvail.isEmpty()) {
            if (pos.x() + w > aiAvail.right())
                pos.setX(qMax(aiAvail.left(), mg.left() - w - gap));
            if (pos.y() + h > aiAvail.bottom())
                pos.setY(qMax(aiAvail.top(), aiAvail.bottom() - h));
        }
        m_aiDock->move(pos);
    } else if (!aiAvail.isEmpty()) {
        const QRect frame = m_aiDock->frameGeometry();
        const int overW = frame.width() - aiAvail.width();
        const int overH = frame.height() - aiAvail.height();
        if (overW > 0 || overH > 0) {
            const QSize s = m_aiDock->size();
            m_aiDock->resize(qMax(460, s.width() - qMax(0, overW)),
                             qMax(520, s.height() - qMax(0, overH)));
        }
    }
    m_aiDock->hide();
    m_aiDock->setDocumentReader(
        [this](const QJsonObject &request,std::function<void(AiDocumentResult)> cb) { readAiDocument(request,std::move(cb)); });
    m_aiDock->setContextProvider([this]{return aiDocumentContext();});
    m_aiDock->setInsertHandler(
        [this](const QString &id,const QString &text) { return insertAiText(id,text); });
    // 顶栏模型名 → 供应商/模型两级切换(一个网址可挂多个模型)
    m_aiDock->setModelSwitch(
        [this](const QString &provider, const QString &model) {
            m_aiStore.setCurrentModel(provider, model);
            m_aiStore.setCurrent(provider);
            applyCurrentAiProvider();
        },
        [this] { return m_aiStore.all(); });
    connect(m_aiDock, &AiChatDock::configRequested, this, [this] {
        openAiConfig(m_aiDock, m_aiDock->isLightTheme() ? QStringLiteral("light") : QStringLiteral("dark"));
    });
    connect(m_aiDock, &AiChatDock::skillsRequested, this, &MainWindow::openAiSkills);
    // ---------- AI 流式写入:工作线程 → 编辑页 ----------
    // 只认发起请求时的标签(aiId);切换文档/切到 PDF 后事件入队,切回重放。
    // AI 写入事件统一入口:目标标签非当前(或未就绪)时事件按序入队,
    // 切回后重放 —— 静默丢弃会让 aiChain 残留旧锚点,下次写入落错位置
    const auto aiWriteTarget = [this](const QString &documentId) -> WebViewHost * {
        Tab *t = currentTab();
        if (!t || !t->host || t->pdf || t->aiId != documentId || !t->host->isPageReady())
            return nullptr;
        return t->host;
    };
    const auto deliverAiWrite = [this, aiWriteTarget](int kind, const QString &id, const QString &text) {
        if (WebViewHost *host = aiWriteTarget(id)) {
            flushPendingAiWrites();   // 先补发积压,保持顺序
            switch (kind) {
            case 0: host->runScript(QStringLiteral("window.msbridge.aiWriteBegin()")); break;
            case 1: host->runScript(Bridge::call(QStringLiteral("aiWriteChunk"), { text })); break;
            case 2: host->runScript(Bridge::call(QStringLiteral("aiWriteRepair"), { text })); break;
            case 3: host->runScript(QStringLiteral("window.msbridge.aiWriteSegment()")); break;
            case 4: host->runScript(QStringLiteral("window.msbridge.aiWriteFinish()")); break;
            case 5: host->runScript(QStringLiteral("window.msbridge.aiWriteTurnStart()")); break;
            }
            return;
        }
        if (m_aiPendingDocId != id) {
            m_aiPendingWrites.clear();
            m_aiPendingDocId = id;
        }
        if (kind == 0) m_aiPendingWrites.clear();   // 新一轮 begin:作废旧积压
        // 防膨胀:相邻 chunk 合并(aiWriteChunk 语义 = 顺序追加,合并等价)
        if (m_aiPendingWrites.size() > 2000) {
            QVector<AiPendingWrite> merged;
            for (const auto &w : m_aiPendingWrites) {
                if (w.kind == 1 && !merged.isEmpty() && merged.last().kind == 1)
                    merged.last().text += w.text;
                else
                    merged.append(w);
            }
            m_aiPendingWrites = merged;
        }
        if (m_aiPendingWrites.size() > 4000 && kind == 1)
            return;   // 仍超限(极端长答):丢最新增量,优先保序
        m_aiPendingWrites.append({ kind, text });
    };
    const auto runAiWriteKind = [this](WebViewHost *host, int kind, const QString &text) {
        switch (kind) {
        case 0: host->runScript(QStringLiteral("window.msbridge.aiWriteBegin()")); break;
        case 1: host->runScript(Bridge::call(QStringLiteral("aiWriteChunk"), { text })); break;
        case 2: host->runScript(Bridge::call(QStringLiteral("aiWriteRepair"), { text })); break;
        case 3: host->runScript(QStringLiteral("window.msbridge.aiWriteSegment()")); break;
        case 4: host->runScript(QStringLiteral("window.msbridge.aiWriteFinish()")); break;
        case 5: host->runScript(QStringLiteral("window.msbridge.aiWriteTurnStart()")); break;
        }
    };
    connect(m_aiDock, &AiChatDock::writeBegin, this,
            [this, deliverAiWrite](const QString &id) { deliverAiWrite(0, id, QString()); });
    // 流式增量合帧:60ms 内的多段增量合并成一次脚本下发(见 m_aiWriteBuf 注释)
    m_aiWriteFlush = new QTimer(this);
    m_aiWriteFlush->setSingleShot(true);
    m_aiWriteFlush->setInterval(60);
    const auto flushWriteBuf = [this, deliverAiWrite] {
        if (m_aiWriteBuf.isEmpty())
            return;
        const QString id = m_aiWriteDocId;
        const QString text = m_aiWriteBuf;
        m_aiWriteBuf.clear();
        deliverAiWrite(1, id, text);   // 目标不在当前标签时自动入队,切回重放
    };
    connect(m_aiWriteFlush, &QTimer::timeout, this, flushWriteBuf);
    connect(m_aiDock, &AiChatDock::writeChunk, this,
            [this, flushWriteBuf, deliverAiWrite](const QString &id, const QString &chunk) {
        if (chunk.isEmpty())
            return;
        if (m_aiWriteDocId != id && !m_aiWriteBuf.isEmpty()) {
            // 缓冲还属于上一个文档:先按旧归属冲刷再切换(冲刷被拒即丢弃)
            flushWriteBuf();
            m_aiWriteBuf.clear();
        }
        m_aiWriteDocId = id;
        m_aiWriteBuf += chunk;
        if (!m_aiWriteFlush->isActive())
            m_aiWriteFlush->start();
    });
    // 修复/段边界/收尾必须先把 60ms 合帧缓冲冲刷出去 —— 否则末尾
    // 最后一个增量还在 m_aiWriteBuf 里,repair/finish 先到:finish 复位
    // 链路后,迟到的尾块会另起一条链插到用户当前光标处(表格/公式末尾
    // 被截断或整段不输出,正是这个时序造成的)
    connect(m_aiDock, &AiChatDock::writeRepair, this,
            [this, flushWriteBuf, deliverAiWrite](const QString &id, const QString &text) {
        flushWriteBuf();
        deliverAiWrite(2, id, text);   // 修复必须排在本段全部增量之后
    });
    connect(m_aiDock, &AiChatDock::writeSegment, this,
            [this, flushWriteBuf, deliverAiWrite](const QString &id) {
        flushWriteBuf();
        deliverAiWrite(3, id, QString());   // 段边界必须排在本段全部增量之后
    });
    connect(m_aiDock, &AiChatDock::writeTurnStart, this,
            [this, flushWriteBuf, deliverAiWrite](const QString &id) {
        flushWriteBuf();
        deliverAiWrite(5, id, QString());   // 新轮次:编辑器记录本轮起点
    });
    connect(m_aiDock, &AiChatDock::writeFinish, this,
            [this, flushWriteBuf, deliverAiWrite](const QString &id) {
        flushWriteBuf();
        deliverAiWrite(4, id, QString());
    });
    // 菜单勾选态跟随窗口可见性
    connect(m_aiDock, &AiChatDock::visibilityChanged, this, [this](bool visible) {
        if (m_aiToggleAction && m_aiToggleAction->isChecked() != visible)
            m_aiToggleAction->setChecked(visible);
    });
    applyCurrentAiProvider();
}

void MainWindow::flushPendingAiWrites()
{
    if (m_aiPendingWrites.isEmpty())
        return;
    Tab *t = currentTab();
    if (!t || !t->host || t->pdf || t->aiId != m_aiPendingDocId || !t->host->isPageReady())
        return;
    for (const auto &w : m_aiPendingWrites) {
        switch (w.kind) {
        case 0: t->host->runScript(QStringLiteral("window.msbridge.aiWriteBegin()")); break;
        case 1: t->host->runScript(Bridge::call(QStringLiteral("aiWriteChunk"), { w.text })); break;
        case 2: t->host->runScript(Bridge::call(QStringLiteral("aiWriteRepair"), { w.text })); break;
        case 3: t->host->runScript(QStringLiteral("window.msbridge.aiWriteSegment()")); break;
        case 4: t->host->runScript(QStringLiteral("window.msbridge.aiWriteFinish()")); break;
        case 5: t->host->runScript(QStringLiteral("window.msbridge.aiWriteTurnStart()")); break;
        }
    }
    m_aiPendingWrites.clear();
}

void MainWindow::toggleAiDock()
{
    ensureAiDock();
    m_aiDock->setVisible(!m_aiDock->isVisible());
    if (m_aiDock->isVisible()) {
        // 打开时必须弹到前台并抢焦点:只 setVisible 会藏在主窗口后面,
        // 用户得去任务栏点(独立顶层窗口的默认行为)。
        // Qt 的 activateWindow 受 Windows 前台锁定限制经常静默失败,
        // 用 Win32 AttachThreadInput + SetForegroundWindow 强制置前。
        m_aiDock->show();
        m_aiDock->raise();
        m_aiDock->activateWindow();
        if (HWND hwnd = reinterpret_cast<HWND>(m_aiDock->winId())) {
            const HWND foreground = GetForegroundWindow();
            if (foreground && foreground != hwnd) {
                const DWORD fgThread = GetWindowThreadProcessId(foreground, nullptr);
                const DWORD thisThread = GetCurrentThreadId();
                if (fgThread != thisThread && AttachThreadInput(thisThread, fgThread, TRUE)) {
                    SetForegroundWindow(hwnd);
                    AttachThreadInput(thisThread, fgThread, FALSE);
                } else {
                    SetForegroundWindow(hwnd);
                }
            } else {
                SetForegroundWindow(hwnd);
            }
            // 附加兜底:窗口样式加最顶层再立即撤销,绕过前台锁定
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
    if (m_aiToggleAction && m_aiToggleAction->isChecked() != m_aiDock->isVisible())
        m_aiToggleAction->setChecked(m_aiDock->isVisible());
}

void MainWindow::openAiConfig(QWidget *owner, const QString &theme)
{
    AiConfigDialog dlg(&m_aiStore, owner ? owner : this, theme.isEmpty() ? m_theme : theme);
    dlg.exec();
    applyCurrentAiProvider();
}

// 连接诊断:TLS + 网关连通,后台线程执行(最多 6 秒),弹窗给出结论
void MainWindow::runAiDoctor()
{
    const AiProvider p = m_aiStore.current() ? *m_aiStore.current() : AiProvider();
    if (p.apiKey.isEmpty()) {
        QMessageBox::information(this, tr("AI 连接诊断"),
                                  tr("还没有配置当前模型,先在「模型设置」里添加或导入。"));
        return;
    }
    statusBar()->showMessage(tr("AI 连接诊断中…"), 0);
    auto *watcher = new QFutureWatcher<AiDoctor::Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        statusBar()->showMessage(tr("AI 诊断完成"), 2500);
        QMessageBox::information(this, tr("AI 连接诊断"),
                                 AiDoctor::format(watcher->result()));
    });
    watcher->setFuture(QtConcurrent::run([p] { return AiDoctor::run(p); }));
}

// PDF 打印工作台嵌入主窗口，保留原有导航。
void MainWindow::ensurePrintWorkspace(const QString &path, const QString &title, int page)
{
    if(m_pwsWindow && m_contentPages->currentWidget()==m_pwsWindow)return;
    if (!m_pwsWindow) {
        m_pwsWindow = new Pws::PdfPrintWorkspaceWindow(m_contentPages);
        m_contentPages->addWidget(m_pwsWindow);
        connect(m_pwsWindow, &Pws::PdfPrintWorkspaceWindow::closeRequested,
                this, [this] { switchTab(currentTabIndex()); });
    }
    m_pwsWindow->setTheme(m_theme);
    m_contentPages->setCurrentWidget(m_pwsWindow);
    m_pwsWindow->openPath(path);
    m_pwsWindow->setActivePage(page);
    statusBar()->clearMessage();
    m_statsLabel->setText(tr("PDF 打印"));
    m_modeLabel->setText(tr("打印预览"));
    m_zoomLabel->hide();
    m_saveLabel->hide();
    Q_UNUSED(title);
}

void MainWindow::applyCurrentAiProvider()
{
    if (!m_aiDock)
        return;
    const AiProvider *p = m_aiStore.current();
    if (p)
        m_aiDock->applyProvider(*p);
    else
        m_aiDock->setNoProvider();
}

// AI 写入当前文档:走页面桥的 insertText(光标处插入,Lute 即时渲染,
// 自动触发 changed → 脏标记 + 停笔 2 秒自动保存)
QString MainWindow::insertAiText(const QString &documentId,const QString &text)
{
    Tab *t = currentTab();
    if (!t)
        return QStringLiteral("错误:当前没有打开的文档");
    if(t->aiId!=documentId)
        return QStringLiteral("错误:当前文档已切换，请重新发送指令");
    if (t->pdf)
        return QStringLiteral("错误:当前标签是 PDF,只能编辑 Markdown 文档");
    if (!t->host || !t->host->isPageReady())
        return QStringLiteral("错误:编辑器仍在加载，请稍后重试");
    t->host->runScript(Bridge::call(QStringLiteral("insertText"), { text }));
    statusBar()->showMessage(tr("AI 已插入 %1 字").arg(text.size()), 3000);
    return QStringLiteral("Inserted %1 characters at the caret.")
               .arg(text.size());
}

// 异步读当前文档全文(window.mswValue 由 bridge.js 暴露)
QJsonObject MainWindow::aiDocumentContext()
{
    Tab *t = currentTab();
    if(!t) return {};
    return {{"id",t->aiId},{"name",t->path.isEmpty() ? tr("未命名文档") : QFileInfo(t->path).fileName()},
            {"kind",t->pdf ? "pdf" : "markdown"},{"page_count",t->pdf ? t->pdf->pageCount() : 0},
            {"current_page",t->pdf ? t->pdf->currentPage()+1 : 0}, {"mathMode", m_mathMode}};
}

void MainWindow::openAiSkills()
{
    UiDialogs::showSkills(this,m_theme);
}

// 使用统计:懒创建网页窗口,每次打开重新下发快照(数据量极小,
// 界面全部由 resources/web/stats.* 渲染;C++ 只提供数据与存储)。
// 启动 1.5 秒后预热(后台加载页面不亮窗)—— 此前首次打开要等
// WebView2 控制器冷启动,窗口先弹出、内容几秒后才出现(黑屏)
StatsWindow *MainWindow::ensureStatsWindow()
{
    if (!m_statsWindow)
        m_statsWindow = new StatsWindow(resourcesWebDir(), m_theme);
    m_statsWindow->setTheme(m_theme);
    m_statsWindow->setStats(m_usage.snapshot());
    return m_statsWindow;
}

void MainWindow::showUsageStats()
{
    StatsWindow *w = ensureStatsWindow();
    // 页面未就绪(预热未完成):先不亮窗,就绪后自动弹出带内容的窗口
    if (!w->isReady()) {
        w->setShowOnReady();
        return;
    }
    w->show();
    w->raise();
    w->activateWindow();
}

void MainWindow::readAiDocument(const QJsonObject &request,std::function<void(AiDocumentResult)> cb)
{
    Tab *t=currentTab();
    const QString id=request.value(QStringLiteral("document_id")).toString();
    if(!t || t->aiId!=id) {
        cb({QStringLiteral("Error: the active document changed; start a new turn for the current file."),{}});
        return;
    }
    const QString name=aiDocumentContext().value(QStringLiteral("name")).toString();
    if(t->pdf) {
        auto *pdf=t->pdf;
        const int start=SecurityPolicy::oneBasedIndex(request.value("page"),pdf->pageCount(),pdf->currentPage()+1);
        if(start<0 || start>=pdf->pageCount()) {cb({QStringLiteral("Error: page out of range"),{}});return;}
        const int end=start+qMin(pdf->pageCount()-start,qBound(1,request.value("page_count").toInt(2),4));
        AiDocumentResult result;
        result.text=tr("Document: %1. Pages %2-%3 of %4.\n").arg(name).arg(start+1).arg(end).arg(pdf->pageCount());
        for(int page=start;page<end;++page) {
            const QString text=pdf->pageText(page);
            result.text+=QStringLiteral("\n[Page %1]\n%2\n").arg(page+1).arg(text.isEmpty() ? QStringLiteral("No extractable text; inspect the page image.") : text.left(50000));
            if(text.size()>50000) result.text+=QStringLiteral("[Page text truncated at 50000 characters]\n");
            if((request.value("include_images").toBool() || text.trimmed().isEmpty()) && result.images.size()<2) {
                const QImage image=pdf->pageImage(page);
                QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);
                if(image.save(&buffer,"PNG")) result.images.append({QStringLiteral("%1 / page %2").arg(name).arg(page+1),"image/png",QString::fromLatin1(bytes.toBase64())});
            }
        }
        if(end<pdf->pageCount()) result.text+=QStringLiteral("\nMore pages remain. Next page: %1.\n").arg(end+1);
        result.text+=QStringLiteral("Images, when requested, cover at most two pages. Request further pages separately.");
        cb(std::move(result));return;
    }
    if(!t->host || !t->host->isPageReady()) {cb({QStringLiteral("Error: editor is still loading; retry shortly."),{}});return;}
    t->host->evalWithResult(
        QStringLiteral("window.mswValue ? window.mswValue() : ''"),
        [guard=QPointer<MainWindow>(this),cb,id,request,name](const QString &v) {
            if(!guard || !guard->currentTab() || guard->currentTab()->aiId!=id) {cb({QStringLiteral("Error: the active document changed during reading."),{}});return;}
            const auto result=QJsonDocument::fromJson((QStringLiteral("[")+v+QLatin1Char(']')).toUtf8());
            if(!result.isArray() || result.array().size()!=1 || !result.array().first().isString()) {
                cb({QStringLiteral("Error: editor content could not be read; retry shortly."),{}});return;
            }
            const QString content=result.array().first().toString();
            const int lineCount=int(content.count(QLatin1Char('\n')))+1;
            const int start=SecurityPolicy::oneBasedIndex(request.value("start_line"),lineCount);
            if(start<0) {cb({QStringLiteral("Error: line out of range"),{}});return;}
            const int end=start+qMin(lineCount-start,qBound(1,request.value("line_count").toInt(1000),2000));
            QString text=QStringLiteral("Document: %1. Lines %2-%3 of %4.\n").arg(name).arg(start+1).arg(end).arg(lineCount);
            int i=0;
            for(const auto line:QStringView(content).tokenize(QLatin1Char('\n'))) {
                if(i>=end) break;
                if(i>=start) {
                    if(text.size()+line.size()>8*1024*1024) {
                        cb({QStringLiteral("Error: requested lines exceed 8 MB; use a smaller range."),{}});return;
                    }
                    text+=QStringLiteral("%1: %2\n").arg(i+1).arg(line.toString());
                }
                ++i;
            }
            if(end<lineCount) text+=QStringLiteral("More lines remain. Next start_line: %1.\n").arg(end+1);
            cb({text,{}});
        });
}

// ---------------------------------------------------------------------------
// 退出
// ---------------------------------------------------------------------------

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_pwsWindow && m_pwsWindow->isBusy()) {
        statusBar()->showMessage(tr("正在处理打印数据，请取消任务或等待处理完成后关闭。"), 5000);
        event->ignore(); return;
    }
    if(m_flushingSaves) {
        // 冲刷期间系统仍会派发 WM_CLOSE(任务栏右键"关闭"),静默吞掉会像
        // "点了没反应";明确告知用户等这一轮保存结束
        statusBar()->showMessage(tr("正在保存文档，请稍候…"), 3000);
        event->ignore();
        return;
    }
    if(m_autoSave) {
        QVector<WebViewHost *> hosts;
        for(const Tab &tab:m_tabs)if(tab.host && (tab.dirty || tab.awaitingContent))hosts.append(tab.host);
        if(!hosts.isEmpty())flushSaves(hosts);
    }
    // 收集脏标签
    QVector<int> dirty;
    for (int i = 0; i < m_tabs.size(); ++i)
        if (m_tabs[i].dirty)
            dirty.append(i);

    if (!dirty.isEmpty()) {
        // 先问再动手:旧实现先给未命名文档弹"另存为"、再问保存/放弃,
        // 于是想"放弃"也得先过一遍另存为,顺序是反的
        QStringList names;
        for(int i:dirty) {
            names.append(m_tabs[i].path.isEmpty() ? tr("未命名文档") : QFileInfo(m_tabs[i].path).fileName());
            if (m_tabs[i].autoSave)   // PDF 标签没有 autoSave
                m_tabs[i].autoSave->stop();
        }
        const auto ret = UiDialogs::confirmSave(this,m_theme,names,true);
        if (ret == UiDialogs::SaveChoice::Cancel) {
            event->ignore();
            return;
        }
        if (ret == UiDialogs::SaveChoice::Save) {
            // 用 host 指针而不是下标:另存为若关掉了另一个标签,QVector 会挪位,
            // 预先记下的 dirty 下标会指到别的文档
            QVector<WebViewHost *> dirtyHosts;
            for (int i : dirty)
                dirtyHosts.append(m_tabs[i].host);
            for (WebViewHost *h : dirtyHosts) {
                Tab *tab = tabForHost(h);
                if (!tab)
                    continue;
                if (tab->path.isEmpty()) {
                    m_tabbar->setCurrentIndex(indexOfHost(h));
                    if (!saveFileAs()) {
                        event->ignore();
                        return;
                    }
                }
            }
            if (!flushSaves(dirtyHosts)) {
                statusBar()->showMessage(tr("保存未完成，已取消退出。请检查保存状态，或另存为后重试。"));
                event->ignore();
                return;
            }
        }
    }

    m_shuttingDown = true;
    for(Tab &tab:m_tabs)if(tab.autoSave)tab.autoSave->stop();

    // 回收独立 AI 窗口(停线程;它是无父窗口,不随主窗口自动销毁)
    if (m_aiDock) {
        delete m_aiDock;
        m_aiDock = nullptr;
    }

    // 记住布局与打开的文件(几何异常时不落盘,防止坏值反复复活)
    {
        const QRect g = normalGeometry();
        // 拔屏/会话结束时 screen() 可能为空:无法验证几何就照常保存,别丢用户布局
        const QRect avail = this->screen() ? this->screen()->availableGeometry() : QRect();
        const bool sane = avail.isEmpty()
                          || (g.width() >= 600 && g.height() >= 400 && avail.intersects(g));
        QSettings geo = AppSettings();
        if (sane)
            geo.setValue(QStringLiteral("geometry"), saveGeometry());
        else
            geo.remove(QStringLiteral("geometry"));
        geo.setValue(QStringLiteral("windowState"), saveState());
        // 每文档一粒缩放键,不清理就永久累积;顺手删掉文件已不存在的
        // (zoom/ 编辑器缩放、doclang/ 默认语言、pdfpage/ pdfzoom/ PDF 阅读记忆)
        const QStringList keys = geo.allKeys();
        for (const QString &key : keys) {
            const bool isZoom = key.startsWith(QStringLiteral("zoom/"));
            const bool isDocLang = key.startsWith(QStringLiteral("doclang/"));
            const bool isPdfPage = key.startsWith(QStringLiteral("pdfpage/"));
            const bool isPdfZoom = key.startsWith(QStringLiteral("pdfzoom/"));
            if (!isZoom && !isDocLang && !isPdfPage && !isPdfZoom)
                continue;
            const QString file = key.mid(isZoom ? 5 : 8);
            if (!QFileInfo::exists(file))
                geo.remove(key);
        }
    }
    if (const Tab *t = currentTab(); t && !t->path.isEmpty())
        m_files->setLastOpenedFile(t->path);

    m_usage.flush();   // 书写量统计落盘(防抖定时器可能还没到)
    QMainWindow::closeEvent(event);
}
