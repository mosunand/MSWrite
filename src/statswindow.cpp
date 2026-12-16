// statswindow.cpp — see statswindow.h.

#include "statswindow.h"

#include "fileservice.h"
#include "webviewhost.h"

#include <QCloseEvent>
#include <QJsonDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <windows.h>

StatsWindow::StatsWindow(const QString &webDir, const QString &theme, QWidget *parent)
    : QWidget(parent)
    , m_theme(theme)
{
    setWindowTitle(tr("使用统计 — Mswrite"));
    setWindowIcon(QIcon(QStringLiteral(":/logo.ico")));
    setMinimumSize(880, 620);
    resize(1200, 780);
    const QByteArray geo = AppSettings().value(QStringLiteral("statsGeometry")).toByteArray();
    if (!geo.isEmpty())
        restoreGeometry(geo);
    setObjectName(QStringLiteral("statsWindow"));
    // 统计页只有深浅两套 CSS:paper(纸白)按浅色走 —— 原样下发 "paper"
    // 会落进 stats.css 的默认暗色
    const QString statsTheme = m_theme == QLatin1String("dark")
        ? QStringLiteral("dark") : QStringLiteral("light");
    // 标题栏跟随主题:仅设 20(深色开关)在系统深色应用模式下挡不住 Win11
    // 跟随系统(浅色主题下标题栏仍是深色),必须像主窗口一样补 35/36
    // 显式标题栏底色/文字色
    applyCaptionFrame(statsTheme == QLatin1String("dark"));

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_view = new WebViewHost(this);
    lay->addWidget(m_view);

    // 首帧主题:document 创建时写入,避免先闪一帧默认深色
    const QString boot = QStringLiteral(
        "(function(){try{var t='%1';window.msStatsTheme=t;"
        "(document.documentElement||document).setAttribute('data-theme',t);}catch(e){}})();")
        .arg(statsTheme);
    m_view->start(AppData::cacheDir() + QStringLiteral("/webview-data"),
                  QStringLiteral("stats.local"), webDir,
                  QStringLiteral("https://stats.local/stats.html?v=2"), boot);
    connect(m_view, &WebViewHost::pageReady, this, [this] {
        m_ready = true;
        push();
        // 就绪后才亮窗:消除"窗口先弹出、内容几秒后才出现"的黑屏体验。
        // WebView2 环境复用但控制器冷启动仍需 1-2 秒,首开尤其明显
        if (m_showOnReady) {
            m_showOnReady = false;
            show();
            raise();
            activateWindow();
        }
    });
}

void StatsWindow::setTheme(const QString &theme)
{
    if (m_theme == theme)
        return;
    m_theme = theme;
    // paper→light 归一(同构造);标题栏 DWM 暗色同步重设(20+35/36)
    const QString statsTheme = m_theme == QLatin1String("dark")
        ? QStringLiteral("dark") : QStringLiteral("light");
    if (m_view) {
        m_view->runScript(QStringLiteral(
            "try{document.documentElement.setAttribute('data-theme','%1');"
            "window.msStatsTheme='%1';}catch(e){}").arg(statsTheme));
    }
    applyCaptionFrame(statsTheme == QLatin1String("dark"));
}

void StatsWindow::applyCaptionFrame(bool dark)
{
    // 标题栏跟随主题:仅设 20(深色开关)在系统深色应用模式下挡不住 Win11
    // 跟随系统(浅色主题下标题栏仍是深色),必须像主窗口一样补 35/36
    // 显式标题栏底色/文字色。showEvent 时再补一次(首显可能重置 DWM 属性)
    using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    static auto setAttribute = dwm ? reinterpret_cast<SetAttribute>(
        GetProcAddress(dwm, "DwmSetWindowAttribute")) : nullptr;
    if (!setAttribute) return;
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    const BOOL useDark = dark;
    setAttribute(hwnd, 20, &useDark, sizeof(useDark));
    const COLORREF caption = dark ? RGB(0x2b, 0x2b, 0x2b) : RGB(0xff, 0xff, 0xff);
    const COLORREF text = dark ? RGB(0xe6, 0xe6, 0xe6) : RGB(0x1f, 0x23, 0x28);
    setAttribute(hwnd, 35, &caption, sizeof(caption));
    setAttribute(hwnd, 36, &text, sizeof(text));
}

void StatsWindow::showEvent(QShowEvent *event)
{
    // 首次 show() 可能重置 DWM 属性:亮窗瞬间再应用一次标题栏配色
    applyCaptionFrame(m_theme == QLatin1String("dark"));
    QWidget::showEvent(event);
}

void StatsWindow::setStats(const QJsonObject &stats)
{
    m_pending = stats;
    push();
}

void StatsWindow::push()
{
    if (!m_ready || !m_view || m_pending.isEmpty())
        return;
    m_view->runScript(QStringLiteral("if(window.msstats){window.msstats.setData(%1);}")
        .arg(QString::fromUtf8(QJsonDocument(m_pending).toJson(QJsonDocument::Compact))));
}

void StatsWindow::setShowOnReady()
{
    m_showOnReady = true;
    // 兜底:WebView2 异常导致就绪事件不到时,8 秒后仍然亮窗
    // (黑窗可见可关,好过菜单点了没反应)
    QTimer::singleShot(8000, this, [this] {
        if (m_showOnReady) {
            m_showOnReady = false;
            show();
            raise();
            activateWindow();
        }
    });
}

void StatsWindow::closeEvent(QCloseEvent *event)
{
    AppSettings().setValue(QStringLiteral("statsGeometry"), saveGeometry());
    QWidget::closeEvent(event);
}

void StatsWindow::persistGeometry()
{
    // 随主窗口退出时不走 closeEvent(直接 delete),这里补一次落盘
    AppSettings().setValue(QStringLiteral("statsGeometry"), saveGeometry());
}
