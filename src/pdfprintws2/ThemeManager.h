#pragma once
// ThemeManager.h — PDF 打印工作台主题:浅色为默认,深色可切换。
// 颜色 token 集中管理;QSS 由 workspaceQss 生成并只作用于工作台窗口
// (objectName 限定作用域,避免污染 Mswrite 全局样式)。
// 图标:QPainter 矢量绘制(PwsIcons),统一线宽与圆角,无需外部资源。

#include <QIcon>
#include <QString>
#include <QColor>

class QWidget;

namespace PwsTheme {

enum class Mode { Light, Dark, Paper };

// 当前生效主题(窗口创建时由 applyWorkspaceTheme 设定)
Mode currentMode();
void setCurrentMode(Mode mode);

// 供各控件取色(图标、内联样式)
QColor accentColor();
QColor iconColor();      // 常规图标:次级文字色
QColor textColor();
QColor subTextColor();
QColor onAccentColor();  // 强调底上的文字/图标

struct Tokens {
    QString windowBg;      // 主窗口背景
    QString secondaryBg;   // 标题栏/次级面板
    QString panelBg;       // 卡片背景
    QString controlBg;     // 控件背景
    QString hoverBg;       // 悬停背景
    QString border;        // 普通边框
    QString accent;        // 主强调
    QString accentHover;   // 强调悬停
    QString accentSoft;    // 强调浅底
    QString text;          // 主文字
    QString textSub;       // 次级文字
    QString textWeak;      // 弱化文字
    QString onAccent;      // 强调底上的文字
    QString success;
    QString warning;
    QString error;
    QString previewBg;     // 预览工作区底色
    QString sheetBg;       // 纸张白
};

inline Tokens lightTokens()
{
    return { QStringLiteral("#F3F3F3"), QStringLiteral("#FFFFFF"),
             QStringLiteral("#FFFFFF"), QStringLiteral("#FFFFFF"),
             QStringLiteral("#F0F1F7"), QStringLiteral("#E2E5EF"),
             QStringLiteral("#2563EB"), QStringLiteral("#1D4ED8"),
             QStringLiteral("#DBEAFE"), QStringLiteral("#1B1F2E"),
             QStringLiteral("#4E5567"), QStringLiteral("#8A90A4"),
             QStringLiteral("#FFFFFF"), QStringLiteral("#128A5B"),
             QStringLiteral("#B67A12"), QStringLiteral("#D0454F"),
             QStringLiteral("#E5E5E5"), QStringLiteral("#FFFFFF") };
}

inline Tokens darkTokens()
{
    return { QStringLiteral("#0B1020"), QStringLiteral("#111729"),
             QStringLiteral("#191F34"), QStringLiteral("#222A40"),
             QStringLiteral("#2C3550"), QStringLiteral("#343D57"),
             QStringLiteral("#8BBCFF"), QStringLiteral("#A8CDFF"),
             QStringLiteral("#31527E"), QStringLiteral("#F4F6FF"),
             QStringLiteral("#A5AFC8"), QStringLiteral("#77839F"),
             QStringLiteral("#F4F6FF"), QStringLiteral("#4DD5A1"),
             QStringLiteral("#F4BE62"), QStringLiteral("#FF7285"),
             QStringLiteral("#0E1326"), QStringLiteral("#FFFFFF") };
}

inline Tokens tokens(Mode m = currentMode())
{
    if(m == Mode::Dark) return darkTokens();
    auto t=lightTokens();
    if(m == Mode::Paper) {t.windowBg="#f5f2eb";t.panelBg="#fffdf8";t.secondaryBg="#fffdf8";t.controlBg="#fffdf8";t.previewBg="#eae7df";}
    return t;
}

// 工作台窗口完整 QSS(仅作用于 objectName=pwsRoot 的窗口)
QString workspaceQss(Mode m = currentMode());
void applyWorkspaceTheme(QWidget &window, Mode m = Mode::Light);

// 下拉箭头图片(运行时绘制,按主题着色;返回 QSS 可用的路径)
QString comboArrowUrl(Mode m = currentMode());
// 复选框对勾图片
QString checkMarkUrl(Mode m = currentMode());

// ── 矢量图标工厂(24 逻辑px,颜色可调) ──
namespace PwsIcons {
QIcon printer(const QColor &tint, int px = 24);
QIcon close(const QColor &tint);
QIcon help(const QColor &tint);
QIcon chevronLeft(const QColor &tint);
QIcon chevronRight(const QColor &tint);
QIcon zoomOut(const QColor &tint);
QIcon zoomIn(const QColor &tint);
QIcon fitWindow(const QColor &tint);
QIcon docPages(const QColor &tint);
QIcon printRange(const QColor &tint);
QIcon copies(const QColor &tint);
QIcon paperOrient(const QColor &tint);
QIcon duplexMode(const QColor &tint);
QIcon colorMode(const QColor &tint);
QIcon pageLayout(const QColor &tint);
QIcon moreOptions(const QColor &tint);
QIcon folderOpen(const QColor &tint);
QIcon stack(const QColor &tint);
QIcon presetStar(const QColor &tint);
QIcon exportPdf(const QColor &tint);
} // namespace PwsIcons

} // namespace PwsTheme
