// PdfPrintWorkspaceWindow.cpp — 工作台窗口:标题行 + PrintWorkspace 组合。
// 浅色/深色两套主题,选择持久化;切换时重建工作区(图标与内联色随主题重绘)。

#include "fileservice.h"
#include "PdfPrintWorkspaceWindow.h"
#include "PrintWorkspace.h"
#include "ThemeManager.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QIcon>
#include <QCloseEvent>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <dwmapi.h>
#endif

namespace Pws {

namespace {
const char kThemeKey[] = "pwsTheme";

void applyCaptionTheme(QWidget *window, bool dark)
{
#ifdef Q_OS_WIN
    const BOOL value = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), 20, &value, sizeof(value));
#else
    Q_UNUSED(window);
    Q_UNUSED(dark);
#endif
}

} // namespace

PdfPrintWorkspaceWindow::PdfPrintWorkspaceWindow(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("pwsRoot"));
    m_embedded = parent != nullptr;
    setWindowIcon(QIcon(QStringLiteral(":/logo.ico")));
    setWindowTitle(tr("Mswrite · PDF 打印"));
    resize(1600, 960);
    setMinimumSize(800, 480);
    setAcceptDrops(true);

    QSettings s = AppSettings();
    m_dark = s.value(QString::fromLatin1(kThemeKey), QStringLiteral("light")) == QLatin1String("dark");
    PwsTheme::applyWorkspaceTheme(*this, m_dark ? PwsTheme::Mode::Dark : PwsTheme::Mode::Light);

    buildUi();

    if (!m_embedded) applyCaptionTheme(this, m_dark);
}

void PdfPrintWorkspaceWindow::buildUi()
{
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(0, 0, 0, 0);
    m_root->setSpacing(0);

    // ── 标题行 ──
    auto *titleBar = new QWidget(this);
    titleBar->setObjectName(QStringLiteral("pwsTitleBar"));
    titleBar->setFixedHeight(36);
    auto *tl = new QHBoxLayout(titleBar);
    tl->setContentsMargins(8, 2, 16, 2);
    tl->setSpacing(12);

    m_logo = new QLabel(titleBar);
    m_logo->setPixmap(PwsTheme::PwsIcons::printer(PwsTheme::accentColor(), 30).pixmap(30, 30));
    m_logo->setFixedSize(30, 30);
    m_logo->hide();
    auto *title = new QLabel(tr("打印"), titleBar);
    title->setObjectName(QStringLiteral("pwsTitle"));
    tl->addWidget(title);
    title->setVisible(!m_embedded);
    m_fileLabel = new QLabel(titleBar);
    m_fileLabel->setObjectName(QStringLiteral("pwsFile"));
    tl->addWidget(m_fileLabel);
    m_fileLabel->setVisible(!m_embedded);
    tl->addStretch();

    m_statusLabel = new QLabel(titleBar);
    m_statusLabel->setObjectName(QStringLiteral("pwsStatus"));
    m_statusLabel->clear();
    tl->addWidget(m_statusLabel);

    m_themeBtn = new QToolButton(titleBar);
    m_themeBtn->setObjectName(QStringLiteral("pwsTitleBtn"));
    m_themeBtn->setText(m_dark ? tr("浅色") : tr("深色"));
    m_themeBtn->setToolTip(tr("切换浅色 / 深色主题"));
    m_themeBtn->setFixedHeight(34);
    connect(m_themeBtn, &QToolButton::clicked, this, &PdfPrintWorkspaceWindow::toggleTheme);
    tl->addWidget(m_themeBtn);
    m_themeBtn->setVisible(!m_embedded);

    m_helpBtn = new QToolButton(titleBar);
    m_helpBtn->setObjectName(QStringLiteral("pwsTitleBtn"));
    m_helpBtn->setIcon(PwsTheme::PwsIcons::help(PwsTheme::subTextColor()));
    m_helpBtn->setFixedSize(34, 34);
    m_helpBtn->setToolTip(tr("帮助"));
    connect(m_helpBtn, &QToolButton::clicked, this, &PdfPrintWorkspaceWindow::showHelp);
    tl->addWidget(m_helpBtn);
    m_helpBtn->setVisible(!m_embedded);

    m_closeBtn = new QToolButton(titleBar);
    m_closeBtn->setObjectName(QStringLiteral("pwsTitleBtn"));
    m_closeBtn->setIcon(PwsTheme::PwsIcons::close(PwsTheme::subTextColor()));
    m_closeBtn->setFixedSize(34, 34);
    m_closeBtn->setToolTip(m_embedded ? tr("返回文档") : tr("关闭"));
    if (m_embedded) { m_closeBtn->setText(tr("返回文档")); m_closeBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); m_closeBtn->setFixedWidth(112); }
    connect(m_closeBtn, &QToolButton::clicked, this, [this] { if (m_embedded) emit closeRequested(); else close(); });
    tl->insertWidget(0,m_closeBtn);

    m_root->addWidget(titleBar);

    // ── 工作区(主题切换时整体重建) ──
    m_wsHost = new QWidget(this);
    auto *hostLay = new QVBoxLayout(m_wsHost);
    hostLay->setContentsMargins(0, 0, 0, 0);
    hostLay->setSpacing(0);
    m_ws = new PrintWorkspace(m_wsHost);
    hostLay->addWidget(m_ws);
    m_root->addWidget(m_wsHost, 1);

    connect(m_ws, &PrintWorkspace::taskProgressChanged, m_statusLabel, &QLabel::setText);
    connect(m_ws, &PrintWorkspace::requestOpenFile, this, &PdfPrintWorkspaceWindow::chooseFile);
    connect(m_ws, &PrintWorkspace::documentOpened, this, [this](const QString &path) {
        m_statusLabel->clear();
        m_fileLabel->setText(QFileInfo(path).fileName());
        m_fileLabel->setToolTip(path);
        m_ws->setCurrentPage(m_pendingPage);
    });
}

bool PdfPrintWorkspaceWindow::isBusy() const { return m_ws && m_ws->isBusy(); }

void PdfPrintWorkspaceWindow::closeEvent(QCloseEvent *event)
{
    if (isBusy()) { event->ignore(); m_statusLabel->setText(tr("请等待处理完成或取消任务")); }
    else QWidget::closeEvent(event);
}

void PdfPrintWorkspaceWindow::setTheme(const QString &theme)
{
    m_dark = theme == QLatin1String("dark");
    PwsTheme::applyWorkspaceTheme(*this, m_dark ? PwsTheme::Mode::Dark : theme == QLatin1String("paper") ? PwsTheme::Mode::Paper : PwsTheme::Mode::Light);
    m_helpBtn->setIcon(PwsTheme::PwsIcons::help(PwsTheme::subTextColor()));
    m_closeBtn->setIcon(m_embedded ? PwsTheme::PwsIcons::chevronLeft(PwsTheme::subTextColor())
                                  : PwsTheme::PwsIcons::close(PwsTheme::subTextColor()));
    m_themeBtn->setText(m_dark ? tr("浅色") : tr("深色"));
    if (!m_embedded) applyCaptionTheme(this, m_dark);
}

void PdfPrintWorkspaceWindow::toggleTheme()
{
    setTheme(m_dark ? QStringLiteral("light") : QStringLiteral("dark"));
    QSettings s = AppSettings();
    s.setValue(QString::fromLatin1(kThemeKey), m_dark ? QStringLiteral("dark") : QStringLiteral("light"));
}

void PdfPrintWorkspaceWindow::openPath(const QString &path)
{
    if (isBusy()) { m_statusLabel->setText(tr("请先完成或取消当前任务")); return; }
    if (m_ws->documentPath() == path && m_ws->hasDocument()) return;
    m_ws->openDocument(path);
    updateTitle();
}

void PdfPrintWorkspaceWindow::updateTitle()
{
    m_fileLabel->setText(m_ws->hasDocument() ? QFileInfo(m_ws->documentPath()).fileName()
                                             : QString());
}

void PdfPrintWorkspaceWindow::setActivePage(int page)
{
    m_pendingPage = page;
    m_ws->setCurrentPage(page);
}

void PdfPrintWorkspaceWindow::chooseFile()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("选择 PDF 文件"),
        QString(), tr("PDF 文档 (*.pdf);;所有文件 (*.*)"));
    if (!path.isEmpty())
        openPath(path);
}

void PdfPrintWorkspaceWindow::showHelp()
{
    QMessageBox::information(this, tr("帮助"),
        tr("左侧为打印设置，右侧为整页打印预览。\n"
           "点击预览底部的“缩略图”可展开待打印页面。\n设置完成后点击“打印”。支持拖入新的 PDF 文件。\n"
           "工作区主题跟随 Mswrite 主窗口。"));
}

void PdfPrintWorkspaceWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() && !event->mimeData()->urls().isEmpty()
        && event->mimeData()->urls().first().toString().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        event->acceptProposedAction();
}

void PdfPrintWorkspaceWindow::dropEvent(QDropEvent *event)
{
    const auto urls = event->mimeData()->urls();
    for (const QUrl &u : urls) {
        if (u.isLocalFile() && u.toString().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
            openPath(u.toLocalFile());
            return;
        }
    }
}

} // namespace Pws
