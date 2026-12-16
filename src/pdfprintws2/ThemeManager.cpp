// ThemeManager.cpp — QSS 生成 + 矢量图标工厂。
// 图标统一 24 逻辑 px、1.6px 线宽、圆角端点,与整体风格一致。

#include "ThemeManager.h"

#include <QDir>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QWidget>
#include <cmath>
#include <QPixmap>
#include <QVector>
#include <QHash>

namespace PwsTheme {

namespace {
Mode g_mode = Mode::Light;
}

Mode currentMode() { return g_mode; }
void setCurrentMode(Mode mode) { g_mode = mode; }

QColor accentColor() { return QColor(tokens().accent); }
QColor iconColor() { return QColor(tokens().textSub); }
QColor textColor() { return QColor(tokens().text); }
QColor subTextColor() { return QColor(tokens().textWeak); }
QColor onAccentColor() { return QColor(tokens().onAccent); }

QString comboArrowUrl(Mode m)
{
    static QString cache[2];
    const int idx = (m == Mode::Dark) ? 1 : 0;
    if (!cache[idx].isEmpty())
        return cache[idx];
    QImage img(20, 20, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(tokens(m).textWeak), 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(6.0, 8.0), QPointF(10.0, 12.0));
    p.drawLine(QPointF(10.0, 12.0), QPointF(14.0, 8.0));
    p.end();
    const QString path = QDir::tempPath()
        + (idx ? QStringLiteral("/mswrite_pws_arrow_dark.png")
               : QStringLiteral("/mswrite_pws_arrow_light.png"));
    img.save(path, "PNG");
    cache[idx] = QDir::fromNativeSeparators(path);
    return cache[idx];
}

namespace {
QString spinArrowUrl(Mode mode,bool up,bool disabled)
{
    static QHash<QString,QString> cache;
    const QString key=QStringLiteral("%1_%2_%3").arg(int(mode)).arg(up).arg(disabled);
    if(cache.contains(key))return cache.value(key);
    QImage image(40,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.scale(2,2);
    QColor ink(tokens(mode).textSub);if(disabled)ink.setAlpha(90);
    painter.setPen(QPen(ink,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    const qreal edge=up?13:7,point=up?7:13;
    painter.drawLine(QPointF(3,edge),QPointF(10,point));painter.drawLine(QPointF(10,point),QPointF(17,edge));painter.end();
    const QString path=QDir::tempPath()+QStringLiteral("/mswrite_pws_spin_v1_%1.png").arg(key);image.save(path,"PNG");
    const QString url=QDir::fromNativeSeparators(path);cache.insert(key,url);return url;
}
}

QString checkMarkUrl(Mode m)
{
    static QString cache[2];
    const int idx = (m == Mode::Dark) ? 1 : 0;
    if (!cache[idx].isEmpty())
        return cache[idx];
    QImage img(32, 32, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(Qt::white, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(8.0, 16.5), QPointF(13.5, 22.0));
    p.drawLine(QPointF(13.5, 22.0), QPointF(24.0, 10.0));
    p.end();
    const QString path = QDir::tempPath()
        + (idx ? QStringLiteral("/mswrite_pws_check_dark.png")
               : QStringLiteral("/mswrite_pws_check_light.png"));
    img.save(path, "PNG");
    cache[idx] = QDir::fromNativeSeparators(path);
    return cache[idx];
}

namespace {
// Supersampled indicators retain a thin, smooth ring at fractional Windows DPI.
QString radioIndicatorUrl(Mode mode, int state)
{
    static QHash<QString, QString> cache;
    const QString key = QStringLiteral("%1_%2").arg(int(mode)).arg(state);
    if (cache.contains(key)) return cache.value(key);
    const auto t = tokens(mode);
    const bool checked = state == 1 || state == 3 || state == 5;
    const bool hovered = state == 2 || state == 3;
    const bool disabled = state >= 4;
    QImage image(64, 64, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.scale(4, 4);
    painter.setRenderHint(QPainter::Antialiasing);
    if (disabled) painter.setOpacity(0.45);
    if (hovered) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(t.accentSoft));
        painter.drawEllipse(QRectF(0, 0, 16, 16));
    }
    const QColor ink(disabled ? t.textWeak : checked || hovered
        ? (hovered ? t.accentHover : t.accent) : t.textWeak);
    painter.setPen(QPen(ink, checked ? 1.3 : 1.1));
    painter.setBrush(QColor(t.controlBg));
    painter.drawEllipse(QRectF(1.5, 1.5, 13, 13));
    if (checked) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        painter.drawEllipse(QRectF(5, 5, 6, 6));
    }
    painter.end();
    const QString path = QDir::tempPath()
        + QStringLiteral("/mswrite_pws_radio_v2_%1.png").arg(key);
    image.save(path, "PNG");
    const QString url = QDir::fromNativeSeparators(path);
    cache.insert(key, url);
    return url;
}
} // namespace

QString workspaceQss(Mode m)
{
    const Tokens t = tokens(m);
    QString css = QStringLiteral(
        // ── 窗口与滚动条 ──
        "QWidget#pwsRoot { background:@windowBg@; }"
        "QWidget#pwsRoot QLabel { color:@text@; }"
        "QWidget#pwsRoot QToolTip { color:@text@; background:@panelBg@; border:1px solid @border@; }"
        "QScrollArea { background:transparent; border:0; }"
        "QScrollArea > QWidget > QWidget { background:transparent; }"
        "QScrollBar:vertical { background:transparent; width:9px; margin:2px; }"
        "QScrollBar::handle:vertical { background:@border@; border-radius:4px; min-height:32px; }"
        "QScrollBar::handle:vertical:hover { background:@muted@; }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }"
        "QScrollBar:horizontal { background:transparent; height:9px; margin:2px; }"
        "QScrollBar::handle:horizontal { background:@border@; border-radius:4px; min-width:32px; }"
        "QScrollBar::handle:horizontal:hover { background:@muted@; }"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background:transparent; }"
        // ── 顶部标题栏 ──
        "QWidget#pwsTitleBar { background:@secondaryBg@; border-bottom:1px solid @border@; }"
        "QLabel#pwsTitle { color:@text@; font-size:19px; font-weight:700; }"
        "QLabel#pwsFile { color:@muted@; font-size:12.5px; }"
        "QLabel#pwsStatus { color:@success@; font-size:12px; }"
        "QLabel#pwsStatusWarn { color:@warning@; font-size:12px; }"
        "QToolButton#pwsTitleBtn { background:transparent; color:@muted@; border:0;"
        "  border-radius:8px; padding:5px 10px; font-size:13px; }"
        "QToolButton#pwsTitleBtn:hover { background:@hoverBg@; color:@text@; }"
        // ── 通用卡片 ──
        "QFrame#pwsCard { background:@panelBg@; border:1px solid @border@; border-radius:12px; }"
        "QLabel#pwsCardTitle { color:@text@; font-size:13.5px; font-weight:600; }"
        "QLabel#pwsCardSub { color:@weak@; font-size:11px; }"
        "QLabel#pwsPrintStatus { color:@textSub@; font-size:12px; }"
        "QLabel#pwsFieldLabel { color:@textSub@; font-size:12.5px; }"
        // ── 缩略图面板 ──
        "QWidget#pwsThumbPanel { background:@secondaryBg@; border-right:1px solid @border@; }"
        "QLabel#pwsThumbTitle { color:@textSub@; font-size:12px; font-weight:600; padding:2px 4px; }"
        "QToolButton#pwsThumb { background:@controlBg@; border:1px solid @border@;"
        "  border-radius:8px; padding:4px; }"
        "QToolButton#pwsThumb:hover { border-color:@accent@; }"
        "QToolButton#pwsThumb:checked { border:2px solid @accent@; background:@hoverBg@; }"
        "QLabel#pwsThumbIndex { color:@weak@; font-size:11px; background:transparent; }"
        // ── 预览区 ──
        "QWidget#pwsPreviewBg { background:@previewBg@; }"
        "QScrollArea#pwsPreviewScroll, QScrollArea#pwsPreviewScroll > QWidget { background:@previewBg@; }"
        "QWidget#pwsPreviewToolbar { background:@secondaryBg@; border-top:1px solid @border@; }"
        "QToolButton#pwsNavBtn { background:@controlBg@; color:@text@; border:1px solid @border@;"
        "  border-radius:8px; padding:5px 12px; font-size:12.5px; }"
        "QToolButton#pwsNavBtn:hover { background:@hoverBg@; border-color:@accent@; }"
        "QToolButton#pwsNavBtn:disabled { color:@weak@; border-color:@border@; }"
        "QToolButton#pwsNavBtn:checked { background:@accentSoft@; border-color:@accent@; color:@text@; }"
        "QToolButton#pwsIconBtn { background:@controlBg@; border:1px solid @border@;"
        "  border-radius:8px; padding:0; }"
        "QToolButton#pwsIconBtn:hover { background:@hoverBg@; border-color:@accent@; }"
        "QToolButton#pwsIconBtn:disabled { background:@hoverBg@; }"
        "QLabel#pwsPageLabel { color:@text@; font-size:12.5px; background:@controlBg@;"
        "  border:1px solid @border@; border-radius:8px; padding:5px 12px; }"
        "QLabel#pwsSheetBadge { color:@muted@; font-size:11px; }"
        "QLabel#pwsSheet { background:@sheetBg@; border:1px solid @border@; }"
        // ── 设置面板容器 ──
        "QWidget#pwsSettingsPanel { background:@windowBg@; border-left:1px solid @border@; }"
        // ── 设置面板控件 ──
        "QComboBox { background:@controlBg@; color:@text@; border:1px solid @border@;"
        "  border-radius:8px; padding:5px 10px; font-size:12.5px; min-height:22px; }"
        "QComboBox:hover { background:@hoverBg@; border-color:@accent@; }"
        "QComboBox:focus { border-color:@accent@; }"
        "QComboBox::drop-down { border:0; width:24px; }"
        "QComboBox::down-arrow { image:url(\"@arrow@\"); width:12px; height:12px;"
        "  margin-right:8px; }"
        "QComboBox QAbstractItemView { background:@panelBg@; color:@text@;"
        "  border:1px solid @border@; selection-background-color:@hoverBg@; selection-color:@text@; }"
        "QLineEdit { background:@controlBg@; color:@text@; border:1px solid @border@;"
        "  border-radius:8px; padding:5px 10px; font-size:13px; min-height:22px; }"
        "QLineEdit:hover { background:@hoverBg@; }"
        "QLineEdit:focus { border-color:@accent@; }"
        "QLineEdit[invalid=\"true\"] { border-color:@error@; }"
        "QSpinBox { background:@controlBg@; color:@text@; border:1px solid @border@;"
        "  border-radius:8px; padding:5px 8px; font-size:13px; min-height:22px; }"
        "QSpinBox:hover { background:@hoverBg@; }"
        "QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button, QDoubleSpinBox::down-button { subcontrol-origin:border; background:@controlBg@; border:0; border-left:1px solid @border@; width:22px; }"
        "QSpinBox::up-button, QDoubleSpinBox::up-button {subcontrol-position:top right;border-top-right-radius:3px;}"
        "QSpinBox::down-button, QDoubleSpinBox::down-button {subcontrol-position:bottom right;border-bottom-right-radius:3px;}"
        "QSpinBox::up-button:hover, QSpinBox::down-button:hover, QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover {background:@hoverBg@;}"
        "QSpinBox::up-button:pressed, QSpinBox::down-button:pressed, QDoubleSpinBox::up-button:pressed, QDoubleSpinBox::down-button:pressed {background:@accentSoft@;}"
        "QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {image:url(\"@spinUp@\");width:12px;height:12px;}"
        "QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {image:url(\"@spinDown@\");width:12px;height:12px;}"
        "QSpinBox::up-arrow:disabled, QDoubleSpinBox::up-arrow:disabled {image:url(\"@spinUpDisabled@\");}"
        "QSpinBox::down-arrow:disabled, QDoubleSpinBox::down-arrow:disabled {image:url(\"@spinDownDisabled@\");}"
        "QCheckBox { color:@textSub@; font-size:12.5px; spacing:7px; }"
        "QCheckBox::indicator { width:17px; height:17px; border:1px solid @border@;"
        "  border-radius:5px; background:@controlBg@; }"
        "QCheckBox::indicator:checked { background:@accent@; border-color:@accent@;"
        "  border-radius:5px; image:url(\"@check@\"); }"
        "QRadioButton { color:@textSub@; font-size:12.5px; spacing:8px; }"
        "QRadioButton:disabled { color:@weak@; }"
        "QRadioButton::indicator { width:16px; height:16px; border:0; background:transparent; image:url(\"@radioOff@\"); }"
        "QRadioButton::indicator:checked { image:url(\"@radioOn@\"); }"
        "QRadioButton::indicator:hover, QRadioButton::indicator:focus { image:url(\"@radioHoverOff@\"); }"
        "QRadioButton::indicator:checked:hover, QRadioButton::indicator:checked:focus { image:url(\"@radioHoverOn@\"); }"
        "QRadioButton::indicator:disabled { image:url(\"@radioDisabledOff@\"); }"
        "QRadioButton::indicator:checked:disabled { image:url(\"@radioDisabledOn@\"); }"
        "QPushButton#pwsGhost { background:@controlBg@; color:@textSub@; border:1px solid @border@;"
        "  border-radius:9px; padding:6px 14px; font-size:12.5px; }"
        "QPushButton#pwsGhost:hover { background:@hoverBg@; color:@text@; border-color:@accent@; }"
        "QPushButton#pwsGhost:disabled { color:@weak@; border-color:@border@; background:@hoverBg@; }"
        "QLabel#pwsLink { color:@accent@; font-size:12px; background:transparent; }"
        "QLabel#pwsLink:hover { text-decoration:underline; }"
        "QLabel#pwsLinkError { color:@error@; font-size:11.5px; }"
        // ── 方向切换(分段按钮) ──
        "QToolButton#pwsSeg { background:@controlBg@; color:@textSub@; border:1px solid @border@;"
        "  border-radius:9px; padding:7px 18px; font-size:12.5px; }"
        "QToolButton#pwsSeg:hover { background:@hoverBg@; }"
        "QToolButton#pwsSeg:checked { background:@accent@; color:@onAccent@; border-color:@accent@;"
        "  font-weight:600; }"
        // ── 底部操作栏 ──
        "QWidget#pwsActionBar { background:@secondaryBg@; border-top:1px solid @border@; }"
        "QComboBox#pwsPreset { background:@panelBg@; color:@text@; border:1px solid @border@;"
        "  border-radius:9px; padding:6px 12px; font-size:12.5px; min-height:22px; min-width:150px; }"
        "QLabel#pwsSummary { color:@textSub@; font-size:12px; }"
        "QPushButton#pwsPrimary { background:qlineargradient(x1:0,y1:0,x2:1,y2:0,"
        "  stop:0 @accent@, stop:1 @accentHover@); color:@onAccent@; border:0;"
        "  border-radius:9px; padding:9px 26px; font-size:14px; font-weight:600; }"
        "QPushButton#pwsPrimary:hover { background:@accentHover@; }"
        "QPushButton#pwsPrimary:pressed { background:@accent@; }"
        "QPushButton#pwsPrimary:disabled { background:@controlBg@; color:@weak@; }"
        "QPushButton#pwsCancel { background:transparent; color:@textSub@; border:1px solid @border@;"
        "  border-radius:9px; padding:9px 22px; font-size:13px; }"
        "QPushButton#pwsCancel:hover { color:@text@; border-color:@muted@; }"
        // ── 任务面板 ──
        "QWidget#pwsTaskPanel { background:@secondaryBg@; border-top:1px solid @border@; }"
        "QLabel#pwsTaskTitle { color:@text@; font-size:13.5px; font-weight:700; }"
        "QLabel#pwsTaskHint { color:@accent@; font-size:12px; }"
        "QLabel#pwsTaskHead { color:@weak@; font-size:11px; }"
        "QFrame#pwsTaskRow { background:@panelBg@; border:1px solid @border@; border-radius:10px; }"
        "QLabel#pwsTaskName { color:@text@; font-size:12.5px; font-weight:600; }"
        "QLabel#pwsTaskMeta { color:@textSub@; font-size:11.5px; }"
        "QLabel#pwsTaskStateRunning { color:@warning@; font-size:12px; }"
        "QLabel#pwsTaskStateOk { color:@success@; font-size:12px; }"
        "QLabel#pwsTaskStateFail { color:@error@; font-size:12px; }"
        "QProgressBar { background:@controlBg@; border:0; border-radius:4px;"
        "  max-height:6px; text-align:center; color:transparent; }"
        "QProgressBar::chunk { background:@accent@; border-radius:4px; }"
        );
    css += QStringLiteral(
        "QWidget#pwsSettingsColumn, QWidget#pwsSettingsBody, QWidget#pwsSettingsPanel {background:@panelBg@; border:0;}"
        "QWidget#pwsSettingsColumn {border-right:1px solid @border@;}"
        "QLabel#pwsSectionTitle {font-size:13px; font-weight:600; color:@text@; padding-top:12px; padding-bottom:2px;}"
        "QWidget#pwsPreviewHeader {background:@secondaryBg@; border-bottom:1px solid @border@;}"
        "QLabel#pwsPreviewStatus {color:@weak@; font-size:12px;}"
        "QLabel#pwsPrintStatus[warning=true] {color:@error@;}"
        "QWidget#pwsRoot QComboBox, QWidget#pwsRoot QSpinBox, QWidget#pwsRoot QLineEdit {border-radius:4px; padding:4px 8px; min-height:24px; font-size:13px;}"
        "QWidget#pwsRoot QComboBox#pwsPreset {min-width:0;}"
        "QPushButton#pwsTextButton {background:transparent; color:@accent@; border:0; padding:2px 0; font-size:12px; text-align:left;}"
        "QPushButton#pwsTextButton:hover {text-decoration:underline;}"
        "QToolButton#pwsAdvancedToggle {background:transparent; color:@textSub@; border:0; padding:10px 0; font-size:13px;}"
        "QToolButton#pwsNavBtn, QToolButton#pwsPrevPage, QToolButton#pwsNextPage {background:transparent; color:@textSub@; border:0; border-radius:4px; padding:5px 8px; font-size:12px;}"
        "QToolButton#pwsNavBtn:hover, QToolButton#pwsPrevPage:hover, QToolButton#pwsNextPage:hover {background:@hoverBg@;}"
        "QToolButton#pwsNavBtn:checked {background:@accentSoft@; color:@accent@;}"
        "QToolButton#pwsPrevPage:disabled, QToolButton#pwsNextPage:disabled {color:@weak@;}"
        "QToolButton#pwsIconBtn {border:0; background:transparent; font-size:18px; min-width:26px; min-height:28px;}"
        "QPushButton#pwsPrimary, QPushButton#pwsGhost, QPushButton#pwsCancel {border-radius:4px;}"
        "QListWidget#pwsThumbnailList {background:transparent; border:0; padding:0; outline:0;}"
        "QListWidget#pwsThumbnailList::item {background:@panelBg@; color:@textSub@; border:1px solid @border@; border-radius:3px; padding:4px;}"
        "QListWidget#pwsThumbnailList::item:selected {border:2px solid @accent@; background:@accentSoft@;}"
    );
    css += QStringLiteral(
        "QWidget#pwsWordSettings, QWidget#pwsSettingsColumn, QWidget#pwsSettingsPanel {background:@windowBg@;border:0;}"
        "QWidget#pwsSettingsColumn {border-right:1px solid @border@;}"
        "QLabel#pwsWordTitle {font-size:30px;font-weight:400;color:@textSub@;padding:0;}"
        "QLabel#pwsWordHeading {font-size:19px;font-weight:400;color:@accent@;padding-top:14px;padding-bottom:5px;}"
        "QWidget#pwsWordSettings QComboBox {background:@controlBg@;border:1px solid @muted@;border-radius:0;padding:0 0;min-height:44px;max-height:44px;}"
        "QWidget#pwsWordSettings QComboBox:hover {border-color:@accent@;}"
        "QWidget#pwsWordSettings QComboBox::drop-down {width:25px;border:0;}"
        "QPushButton#pwsWordPrint {background:@controlBg@;border:1px solid @muted@;border-radius:0;color:@text@;font-size:13px;}"
        "QPushButton#pwsWordPrint:hover, QPushButton#pwsWordPrint:focus {border-color:@accent@;background:@accentSoft@;}"
        "QPushButton#pwsWordPrint:disabled {color:@weak@;border-color:@border@;}"
        "QPushButton#pwsWordLink, QToolButton#pwsWordLink {background:transparent;color:@accent@;border:0;padding:1px 2px;font-size:12px;}"
        "QPushButton#pwsWordLink:hover, QToolButton#pwsWordLink:hover {text-decoration:underline;}"
        "QWidget#pwsWordPreviewBar {background:@windowBg@;border:0;}"
        "QToolButton#pwsWordZoomButton, QToolButton#pwsWordFit, QToolButton#pwsPrevPage, QToolButton#pwsNextPage {background:transparent;border:0;padding:1px;}"
        "QSpinBox#pwsSheetNumber {background:@controlBg@;border:1px solid @muted@;border-radius:0;padding:0 3px;min-height:20px;}"
        "QLabel#pwsWordCounter, QLabel#pwsWordSource {font-size:12px;color:@textSub@;}"
        "QWidget#pwsRoot QSpinBox {padding-right:26px;}"
        "QWidget#pwsRoot QDoubleSpinBox {background:@controlBg@;color:@text@;border:1px solid @border@;border-radius:4px;padding:4px 26px 4px 8px;min-height:24px;font-size:13px;}"
        "QWidget#pwsRoot QSpinBox#pwsCopies {min-height:26px;max-height:26px;padding:4px 26px 4px 8px;}"
        "QWidget#pwsRoot QSpinBox#pwsSheetNumber {padding:0 3px;}"

        "QSlider#pwsWordZoomSlider::groove:horizontal {height:2px;background:@muted@;}"
        "QSlider#pwsWordZoomSlider::handle:horizontal {width:6px;margin:-5px 0;background:@textSub@;border-radius:0;}"
    );
    css.replace(QLatin1String("@accentSoft@"), t.accentSoft);
    css.replace(QLatin1String("@onAccent@"), t.onAccent);
    css.replace(QLatin1String("@windowBg@"), t.windowBg);
    css.replace(QLatin1String("@secondaryBg@"), t.secondaryBg);
    css.replace(QLatin1String("@panelBg@"), t.panelBg);
    css.replace(QLatin1String("@controlBg@"), t.controlBg);
    css.replace(QLatin1String("@hoverBg@"), t.hoverBg);
    css.replace(QLatin1String("@border@"), t.border);
    css.replace(QLatin1String("@accentHover@"), t.accentHover);
    css.replace(QLatin1String("@accent@"), t.accent);
    css.replace(QLatin1String("@text@"), t.text);
    css.replace(QLatin1String("@textSub@"), t.textSub);
    css.replace(QLatin1String("@muted@"), t.textWeak);
    css.replace(QLatin1String("@weak@"), t.textWeak);
    css.replace(QLatin1String("@success@"), t.success);
    css.replace(QLatin1String("@warning@"), t.warning);
    css.replace(QLatin1String("@error@"), t.error);
    css.replace(QLatin1String("@previewBg@"), t.previewBg);
    css.replace(QLatin1String("@sheetBg@"), t.sheetBg);
    css.replace(QLatin1String("@arrow@"), comboArrowUrl(m));
    css.replace(QLatin1String("@check@"), checkMarkUrl(m));
    css.replace(QLatin1String("@spinUp@"),spinArrowUrl(m,true,false));
    css.replace(QLatin1String("@spinDown@"),spinArrowUrl(m,false,false));
    css.replace(QLatin1String("@spinUpDisabled@"),spinArrowUrl(m,true,true));
    css.replace(QLatin1String("@spinDownDisabled@"),spinArrowUrl(m,false,true));
    const QStringList radioTokens = {QStringLiteral("@radioOff@"), QStringLiteral("@radioOn@"),
        QStringLiteral("@radioHoverOff@"), QStringLiteral("@radioHoverOn@"),
        QStringLiteral("@radioDisabledOff@"), QStringLiteral("@radioDisabledOn@")};
    for (int state = 0; state < radioTokens.size(); ++state)
        css.replace(radioTokens[state], radioIndicatorUrl(m, state));
    return css;
}

} // namespace PwsTheme

// 只作用于工作台窗口本身,不污染 Mswrite 全局样式
void PwsTheme::applyWorkspaceTheme(QWidget &window, Mode m)
{
    const auto old = tokens();
    const auto next = tokens(m);
    const QList<QPair<QString, QString>> colors = {
        {old.text,next.text}, {old.textSub,next.textSub}, {old.textWeak,next.textWeak},
        {old.border,next.border}, {old.previewBg,next.previewBg},
        {old.accent,next.accent}, {old.accentSoft,next.accentSoft}
    };
    for (auto *child : window.findChildren<QWidget *>()) {
        QString css = child->styleSheet();
        for (int i=0; i<colors.size(); ++i) css.replace(colors[i].first, QStringLiteral("__pws%1__").arg(i), Qt::CaseInsensitive);
        for (int i=0; i<colors.size(); ++i) css.replace(QStringLiteral("__pws%1__").arg(i), colors[i].second);
        if (!css.isEmpty()) child->setStyleSheet(css);
    }
    setCurrentMode(m);
    const Tokens t = tokens(m);
    // 系统深色模式会把原生控件画成深色;这里显式给窗口一份调色板,
    // 保证未被 QSS 覆盖的控件(标签、下拉箭头、微调按钮)同样适配。
    QPalette pal = window.palette();
    pal.setColor(QPalette::Window, QColor(t.windowBg));
    pal.setColor(QPalette::WindowText, QColor(t.text));
    pal.setColor(QPalette::Base, QColor(t.panelBg));
    pal.setColor(QPalette::AlternateBase, QColor(t.hoverBg));
    pal.setColor(QPalette::Text, QColor(t.text));
    pal.setColor(QPalette::PlaceholderText, QColor(t.textWeak));
    pal.setColor(QPalette::Button, QColor(t.controlBg));
    pal.setColor(QPalette::ButtonText, QColor(t.textSub));
    pal.setColor(QPalette::Highlight, QColor(t.accent));
    pal.setColor(QPalette::HighlightedText, QColor(t.onAccent));
    pal.setColor(QPalette::ToolTipBase, QColor(t.panelBg));
    pal.setColor(QPalette::ToolTipText, QColor(t.text));
    pal.setColor(QPalette::Disabled, QPalette::WindowText, QColor(t.textWeak));
    pal.setColor(QPalette::Disabled, QPalette::Text, QColor(t.textWeak));
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(t.textWeak));
    window.setPalette(pal);
    window.setStyleSheet(workspaceQss(m));
}

// ════════════════════════ 图标工厂 ════════════════════════

namespace {

QPixmap paintIcon(const std::function<void(QPainter &, const QRectF &)> &draw,
                  const QColor &tint, int px)
{
    QPixmap pm(px * 2, px * 2);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(2);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    QRectF r(2, 2, px - 4, px - 4);
    draw(p, r);
    Q_UNUSED(tint);
    return pm;
}

QPen stroke(const QColor &tint, qreal w = 1.6)
{
    QPen pen(tint, w);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    return pen;
}

} // namespace

namespace PwsTheme {
namespace PwsIcons {

QIcon printer(const QColor &tint, int px)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(QPen(tint, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        // 进纸
        p.drawRoundedRect(QRectF(r.left() + r.width() * .24, r.top() + r.height() * .03,
                                 r.width() * .52, r.height() * .30), 2, 2);
        // 机身
        p.drawRoundedRect(QRectF(r.left() + r.width() * .04, r.top() + r.height() * .27,
                                 r.width() * .92, r.height() * .42), 3, 3);
        // 指示灯
        p.setBrush(tint);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(r.left() + r.width() * .84, r.top() + r.height() * .40),
                      r.width() * .05, r.width() * .05);
        // 出纸
        p.setPen(QPen(tint, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::white);
        p.drawRoundedRect(QRectF(r.left() + r.width() * .20, r.top() + r.height() * .60,
                                 r.width() * .60, r.height() * .37), 2, 2);
    }, tint, px));
}

QIcon close(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        const qreal m = r.width() * .3;
        p.setPen(stroke(tint, 1.8));
        p.drawLine(QPointF(r.left() + m, r.top() + m), QPointF(r.right() - m, r.bottom() - m));
        p.drawLine(QPointF(r.right() - m, r.top() + m), QPointF(r.left() + m, r.bottom() - m));
    }, tint, 24));
}

QIcon help(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.7));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r.adjusted(2, 2, -2, -2));
        QFont f = p.font(); f.setPointSizeF(9); f.setBold(true); p.setFont(f);
        p.setPen(QPen(tint, 1));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("?"));
    }, tint, 24));
}

QIcon chevronLeft(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.8));
        const qreal m = r.height() * .3;
        p.drawLine(QPointF(r.center().x() + r.width() * .14, r.top() + m),
                   QPointF(r.center().x() - r.width() * .14, r.center().y()));
        p.drawLine(QPointF(r.center().x() - r.width() * .14, r.center().y()),
                   QPointF(r.center().x() + r.width() * .14, r.bottom() - m));
    }, tint, 24));
}

QIcon chevronRight(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.8));
        const qreal m = r.height() * .3;
        p.drawLine(QPointF(r.center().x() - r.width() * .14, r.top() + m),
                   QPointF(r.center().x() + r.width() * .14, r.center().y()));
        p.drawLine(QPointF(r.center().x() + r.width() * .14, r.center().y()),
                   QPointF(r.center().x() - r.width() * .14, r.bottom() - m));
    }, tint, 24));
}

QIcon zoomOut(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.7));
        p.drawEllipse(r.adjusted(2, 2, -1, -1));
        p.drawLine(QPointF(r.left() + r.width() * .4, r.center().y()),
                   QPointF(r.left() + r.width() * .72, r.center().y()));
        p.drawLine(QPointF(r.right() - r.width() * .18, r.bottom() - r.height() * .18),
                   QPointF(r.right() - 2, r.bottom() - 2));
    }, tint, 24));
}

QIcon zoomIn(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.7));
        p.drawEllipse(r.adjusted(2, 2, -1, -1));
        p.drawLine(QPointF(r.left() + r.width() * .4, r.center().y()),
                   QPointF(r.left() + r.width() * .72, r.center().y()));
        p.drawLine(QPointF(r.center().x(), r.top() + r.height() * .4),
                   QPointF(r.center().x(), r.bottom() - r.height() * .4));
        p.drawLine(QPointF(r.right() - r.width() * .18, r.bottom() - r.height() * .18),
                   QPointF(r.right() - 2, r.bottom() - 2));
    }, tint, 24));
}

QIcon fitWindow(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.7));
        // 四角括号
        const qreal m = 2, l = r.width() * .28;
        p.drawLine(QPointF(r.left() + m, r.top() + m + l), QPointF(r.left() + m, r.top() + m));
        p.drawLine(QPointF(r.left() + m, r.top() + m), QPointF(r.left() + m + l, r.top() + m));
        p.drawLine(QPointF(r.right() - m - l, r.top() + m), QPointF(r.right() - m, r.top() + m));
        p.drawLine(QPointF(r.right() - m, r.top() + m), QPointF(r.right() - m, r.top() + m + l));
        p.drawLine(QPointF(r.left() + m, r.bottom() - m - l), QPointF(r.left() + m, r.bottom() - m));
        p.drawLine(QPointF(r.left() + m, r.bottom() - m), QPointF(r.left() + m + l, r.bottom() - m));
        p.drawLine(QPointF(r.right() - m - l, r.bottom() - m), QPointF(r.right() - m, r.bottom() - m));
        p.drawLine(QPointF(r.right() - m, r.bottom() - m), QPointF(r.right() - m, r.bottom() - m - l));
    }, tint, 24));
}

QIcon docPages(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(3, 1, -3, -1), 2.5, 2.5);
        p.drawLine(QPointF(r.left() + 5, r.center().y() - 2), QPointF(r.right() - 5, r.center().y() - 2));
        p.drawLine(QPointF(r.left() + 5, r.center().y() + 2), QPointF(r.right() - 5, r.center().y() + 2));
    }, tint, 24));
}

QIcon printRange(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r.adjusted(3, 3, -3, -3));
        p.setBrush(tint);
        p.drawEllipse(r.center(), 3, 3);
    }, tint, 24));
}

QIcon copies(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(4, 2, -2, -6));
        p.drawRect(r.adjusted(2, 5, -5, -2));
    }, tint, 24));
}

QIcon paperOrient(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(5, 1, -5, -1), 2, 2);
    }, tint, 24));
}

QIcon duplexMode(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(3, 2, -10, -6), 2, 2);
        p.drawRoundedRect(r.adjusted(10, 6, -3, -2), 2, 2);
    }, tint, 24));
}

QIcon colorMode(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(Qt::NoPen);
        p.setBrush(tint);
        p.drawEllipse(r.center(), r.width() * .34, r.height() * .34);
        p.setBrush(tint.lighter(150));
        p.drawEllipse(QPointF(r.center().x() - r.width() * .2, r.center().y() - r.height() * .12),
                      r.width() * .16, r.height() * .16);
        p.setBrush(tint.darker(140));
        p.drawEllipse(QPointF(r.center().x() + r.width() * .2, r.center().y() - r.height() * .12),
                      r.width() * .16, r.height() * .16);
    }, tint, 24));
}

QIcon pageLayout(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(2, 2, -2, -2));
        p.drawLine(QPointF(r.center().x(), r.top() + 2), QPointF(r.center().x(), r.bottom() - 2));
        p.drawLine(QPointF(r.left() + 2, r.center().y()), QPointF(r.right() - 2, r.center().y()));
    }, tint, 24));
}

QIcon moreOptions(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(Qt::NoPen);
        p.setBrush(tint);
        for (int i = 0; i < 3; ++i)
            p.drawEllipse(QPointF(r.center().x(), r.top() + r.height() * (.25 + i * .25)), 1.6, 1.6);
    }, tint, 24));
}

QIcon folderOpen(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        QPainterPath folder;
        folder.moveTo(r.left() + 2, r.bottom() - 3);
        folder.lineTo(r.left() + 2, r.top() + 4);
        folder.lineTo(r.left() + r.width() * .4, r.top() + 4);
        folder.lineTo(r.left() + r.width() * .52, r.top() + 8);
        folder.lineTo(r.right() - 2, r.top() + 8);
        folder.lineTo(r.right() - 2, r.bottom() - 3);
        folder.closeSubpath();
        p.drawPath(folder);
    }, tint, 24));
}

QIcon stack(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(3, 1, -3, -7), 2, 2);
        p.drawRoundedRect(r.adjusted(3, 5, -3, -3), 2, 2);
    }, tint, 24));
}

QIcon presetStar(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(Qt::NoPen);
        p.setBrush(tint);
        QPainterPath star;
        const QPointF c = r.center();
        const qreal R1 = r.width() * .42, R2 = r.width() * .18;
        for (int i = 0; i < 10; ++i) {
            const qreal ang = -M_PI / 2 + i * M_PI / 5;
            const qreal rad = i % 2 == 0 ? R1 : R2;
            const QPointF pt(c.x() + rad * std::cos(ang), c.y() + rad * std::sin(ang));
            i == 0 ? star.moveTo(pt) : star.lineTo(pt);
        }
        star.closeSubpath();
        p.drawPath(star);
    }, tint, 24));
}

QIcon exportPdf(const QColor &tint)
{
    return QIcon(paintIcon([tint](QPainter &p, const QRectF &r) {
        p.setPen(stroke(tint, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(3, 1, -3, -1), 2.5, 2.5);
        p.drawLine(QPointF(r.center().x(), r.top() + 4), QPointF(r.center().x(), r.bottom() - 4));
        p.drawLine(QPointF(r.center().x() - 3, r.center().y() - 1), QPointF(r.center().x(), r.top() + 4));
        p.drawLine(QPointF(r.center().x(), r.top() + 4), QPointF(r.center().x() + 3, r.center().y() - 1));
    }, tint, 24));
}

} // namespace PwsIcons
} // namespace PwsTheme
