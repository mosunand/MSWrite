// PrintWorkspace.cpp — 工作台编排:文档加载、设置联动、预览刷新、打印提交。
// 只做编排:文档/渲染/任务/布局全部委托给各自的服务类。

#include "PrintWorkspace.h"
#include "PdfThumbnailPanel.h"
#include "PdfThumbnailCache.h"
#include "PdfPreviewWidget.h"
#include "PdfRenderService.h"
#include "PrintSettingsPanel.h"
#include "PrintPresetWidget.h"
#include "PrintOptionBox.h"
#include "PrintTaskPanel.h"
#include "PrintController.h"
#include "ThemeManager.h"

#include <QInputDialog>
#include <QDataStream>
#include <QToolButton>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QPdfDocument>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

namespace Pws {

namespace {

QString summaryOf(const PrintSettings &st, int selectedPages, int plannedSheets)
{
    const QString duplexText = st.duplex == Duplex::LongEdge ? QObject::tr("双面(长边)")
        : st.duplex == Duplex::ShortEdge ? QObject::tr("双面(短边)")
        : st.duplex == Duplex::Manual ? QObject::tr("手动双面") : QObject::tr("单面");
    return QObject::tr("%1 页 · %2 · %3 · %4 份 · 预计 %5 张纸")
        .arg(selectedPages)
        .arg(st.paperName.isEmpty() ? QStringLiteral("A4") : st.paperName)
        .arg(duplexText).arg(st.copies).arg(plannedSheets);
}

} // namespace

PrintWorkspace::PrintWorkspace(QWidget *parent)
    : QWidget(parent)
{
    m_docMgr = new PdfDocumentManager(this);
    m_render = new PdfRenderService(this);
    m_jobMgr = new PrintJobManager(this);
    m_summaryTimer = new QTimer(this);
    m_summaryTimer->setSingleShot(true);
    m_summaryTimer->setInterval(0);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_viewStack = new QStackedWidget(this);
    m_emptyPage = buildEmptyState();
    m_viewStack->addWidget(m_emptyPage);
    m_viewStack->addWidget(buildWorkspace());
    m_viewStack->setCurrentIndex(0);
    root->addWidget(m_viewStack, 1);
    root->addWidget(buildActionBar());

    m_taskPanel = new PrintTaskPanel(this);
    m_taskPanel->setJobManager(m_jobMgr);
    root->addWidget(m_taskPanel);
    m_taskPanel->hide();
    connect(m_jobMgr, &PrintJobManager::jobUpdated, this, &PrintWorkspace::onJobUpdated);
    connect(m_taskPanel, &PrintTaskPanel::cancelRequested, this, [this](int token) {
        // 与顶栏取消同路:先置 worker 取消标志(准备中/栅格化阶段只有它能停),
        // 再删系统队列作业。只删作业不置标志时,worker 会继续把整篇渲染完
        if (token == m_activeToken) m_cancelFlag.store(true);
        if (m_jobMgr) m_jobMgr->cancelSystemJob(token);
    });

    // ── 文档生命周期 ──
    connect(m_docMgr, &PdfDocumentManager::documentReady, this, [this](int pages) {
        m_viewStack->setCurrentIndex(1);
        PdfThumbnailCache::instance().setGeneration(PdfThumbnailCache::instance().generation()+1);
        m_render->attach(m_docMgr->path(), m_docMgr->document()->password());
        m_thumbs->setRenderService(m_render);
        m_thumbs->resetPages(pages);
        m_previewKey.clear();
        m_preview->setDocument(m_docMgr->document());
        m_preview->setDocumentReady(true);
        m_preview->setPageCount(pages);
        m_preview->setMode(PdfPreviewWidget::Mode::Print);
        // 布局稳定后再按可用宽度适配(重建工作区时视口可能尚未定尺)
        QTimer::singleShot(0, this, [this] { m_preview->zoomFitPage(); });
        m_settings->setDocumentInfo(m_docMgr->title(), pages, 0);
        syncPreviewPlan();
        updateSummary();
        emit documentOpened(m_docMgr->path());
    });
    connect(m_docMgr, &PdfDocumentManager::stateChanged, this,
            [this](PdfDocumentManager::LoadState s) {
        if (s == PdfDocumentManager::LoadState::Empty
            || s == PdfDocumentManager::LoadState::Loading
            || s == PdfDocumentManager::LoadState::Failed) {
            m_viewStack->setCurrentIndex(0);
            if (m_printBtn) m_printBtn->setEnabled(false);
            if (m_exportBtn) m_exportBtn->setEnabled(false);
        }
    });
    connect(m_docMgr, &PdfDocumentManager::loadFailed, this, [this](const QString &reason) {
        QMessageBox::warning(this, tr("打开 PDF"), reason);
    });
    connect(m_docMgr, &PdfDocumentManager::passwordRequired, this, [this] {
        bool ok = false;
        const QString pwd = QInputDialog::getText(this, tr("密码保护文档"),
            tr("该 PDF 受密码保护,请输入密码:"), QLineEdit::Password, QString(), &ok);
        if (ok && !pwd.isEmpty())
            m_docMgr->loadWithPassword(pwd);
    });

    // ── 预览联动 ──
    connect(m_thumbs, &PdfThumbnailPanel::pageClicked, this, &PrintWorkspace::onThumbClicked);
    connect(m_preview, &PdfPreviewWidget::currentPageChanged, this, &PrintWorkspace::onPageChanged);
    connect(m_summaryTimer, &QTimer::timeout, this, [this] { syncPreviewPlan(); updateSummary(); });

    refreshPrinters();
}

QWidget *PrintWorkspace::buildEmptyState()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addStretch(2);

    auto *icon = new QLabel(page);
    icon->setPixmap(PwsTheme::PwsIcons::printer(PwsTheme::accentColor(), 72).pixmap(72, 72));
    icon->setAlignment(Qt::AlignCenter);
    lay->addWidget(icon);
    auto *title = new QLabel(tr("打开 PDF 文档以开始打印"), page);
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QStringLiteral("font-size:19px; font-weight:600; color:%1;")
                             .arg(PwsTheme::tokens().text));
    lay->addWidget(title);
    auto *hint = new QLabel(tr("也可以把 PDF 直接拖到窗口里"), page);
    hint->setAlignment(Qt::AlignCenter);
    hint->setStyleSheet(QStringLiteral("font-size:13px; color:%1;")
                            .arg(PwsTheme::tokens().textWeak));
    lay->addWidget(hint);
    lay->addSpacing(18);
    auto *btn = new QPushButton(tr("选择 PDF 文件"), page);
    btn->setObjectName(QStringLiteral("pwsPrimary"));
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedWidth(190);
    connect(btn, &QPushButton::clicked, this, &PrintWorkspace::requestOpenFile);
    lay->addWidget(btn, 0, Qt::AlignHCenter);
    lay->addStretch(3);
    return page;
}

QWidget *PrintWorkspace::buildWorkspace()
{
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    auto *main = new QHBoxLayout;
    main->setContentsMargins(0, 0, 0, 0);
    main->setSpacing(0);

    auto *settingsColumn = new QWidget(page);
    settingsColumn->setObjectName(QStringLiteral("pwsSettingsColumn"));
    settingsColumn->setFixedWidth(340);
    auto *settingsLayout = new QVBoxLayout(settingsColumn);
    settingsLayout->setContentsMargins(0,0,0,0); settingsLayout->setSpacing(0);
    m_settings = new PrintSettingsPanel(settingsColumn);
    settingsLayout->addWidget(m_settings,1);
    m_presets = new PrintPresetWidget(m_settings);
    m_settings->setPresetWidget(m_presets);
    main->addWidget(settingsColumn);

    m_thumbs = new PdfThumbnailPanel(page);
    m_thumbs->hide(); main->addWidget(m_thumbs);
    m_preview = new PdfPreviewWidget(page);
    m_preview->setRenderService(m_render);
    connect(m_preview,&PdfPreviewWidget::fitContentRequested,m_settings,&PrintSettingsPanel::fitContents);
    connect(m_preview,&PdfPreviewWidget::previewStateChanged,this,[this]{updateSummary();});
    connect(m_preview,&PdfPreviewWidget::thumbnailsToggled,m_thumbs,&QWidget::setVisible);
    main->addWidget(m_preview,1);

    lay->addLayout(main, 1);

    connect(m_settings, &PrintSettingsPanel::settingsChanged,
            this, &PrintWorkspace::onSettingsChanged);
    connect(m_settings, &PrintSettingsPanel::manageDevicesRequested,
            this, &PrintWorkspace::openSystemPrinters);
    connect(m_settings, &PrintSettingsPanel::refreshPrintersRequested,
            this, &PrintWorkspace::refreshPrinters);
    return page;
}

QWidget *PrintWorkspace::buildActionBar()
{
    auto *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("pwsActionBar"));
    bar->setFixedHeight(28);
    auto *lay = new QHBoxLayout(bar);
    lay->setContentsMargins(16, 2, 16, 2);
    lay->setSpacing(12);



    auto *exportBtn = new QPushButton(tr("导出打印版 PDF"), bar);
    exportBtn->setObjectName(QStringLiteral("pwsGhost"));
    exportBtn->setIcon(PwsTheme::PwsIcons::exportPdf(PwsTheme::subTextColor()));
    connect(exportBtn, &QPushButton::clicked, this, &PrintWorkspace::exportPrintPdf);

    m_exportBtn = exportBtn;

    m_summary = new QLabel(bar);
    m_summary->setObjectName(QStringLiteral("pwsSummary"));
    lay->addWidget(m_summary,1);
    m_settings->setExportButton(exportBtn);

    m_cancelBtn = new QPushButton(tr("取消"), bar);
    m_cancelBtn->setObjectName(QStringLiteral("pwsCancel"));
    m_cancelBtn->hide();
    connect(m_cancelBtn, &QPushButton::clicked, this, &PrintWorkspace::cancelPrint);
    lay->addWidget(m_cancelBtn);

    m_printBtn = new PrintCommandButton(m_settings);
    m_printBtn->setText(tr("打印"));
    m_printBtn->setIcon(PwsTheme::PwsIcons::printer(PwsTheme::iconColor(),32));
    connect(m_printBtn, &QPushButton::clicked, this, &PrintWorkspace::startPrint);
    m_settings->setPrintButton(m_printBtn);

    connect(m_presets, &PrintPresetWidget::presetSelected, this, &PrintWorkspace::applyPreset);

    // 无文档时禁用打印类操作
    m_printBtn->setEnabled(false);
    m_exportBtn->setEnabled(false);
    return bar;
}

void PrintWorkspace::onJobUpdated(const PrintJob &j)
{
    emit taskProgressChanged(j.stateText + (j.error.isEmpty() ? QString() : QStringLiteral(" · ") + j.error));
    if (j.token != m_activeToken)
        return;
    if (j.state == JobState::Completed || j.state == JobState::Failed
        || j.state == JobState::Cancelled) {
        m_printing = false;
        updateSummary();
        m_cancelBtn->hide();
    }
}

void PrintWorkspace::openDocument(const QString &path)
{
    if (m_printing) return;
    m_docMgr->open(path);
}

void PrintWorkspace::setCurrentPage(int page)
{
    if (!hasDocument())
        return;
    onPageChanged(page);
    m_preview->setCurrentPage(page);
    m_thumbs->setCurrentPage(page);
}

bool PrintWorkspace::hasDocument() const
{
    return m_docMgr && m_docMgr->state() == PdfDocumentManager::LoadState::Loaded;
}

int PrintWorkspace::selectedPageCount() const
{
    if (!hasDocument() || m_docMgr->pageCount() <= 0) return 0;
    const PrintSettings st = m_settings->settings();
    return int(makePrintPlan(st,m_docMgr->pageCount()).pages.size());
}

void PrintWorkspace::syncPreviewPlan()
{
    if (!hasDocument() || !m_settings) return;
    const PrintSettings st = m_settings->settings();
    QByteArray key;
    QDataStream stream(&key,QIODevice::WriteOnly);
    stream << int(st.rangeMode) << (st.rangeMode==RangeMode::Current?st.currentPage:0) << st.customRange
           << int(st.pageSubset) << st.pagesPerSheet << int(st.duplex) << st.reverseOrder
           << st.paperSizeMm << st.landscape << int(st.color) << int(st.scaleMode) << st.customScalePercent
           << int(st.marginPreset) << st.customMargins.top << st.customMargins.bottom << st.customMargins.left
           << st.customMargins.right << st.autoCenter << st.autoRotate;
    if(key==m_previewKey)return;
    m_previewKey=key;
    m_preview->setPreviewParams(st);
    m_plan=makePrintPlan(st,m_docMgr->pageCount());
    m_thumbs->setSelectedPages(m_plan.pages);
    m_preview->setSheetPlan(m_plan.sheets,int(st.duplex));
    m_preview->setSourcePages(m_plan.pages);

}

void PrintWorkspace::onSettingsChanged(const PrintSettings &)
{
    m_summaryTimer->start();
}

void PrintWorkspace::onThumbClicked(int page)
{
    onPageChanged(page);
    if(m_settings->settings().rangeMode==RangeMode::Current)syncPreviewPlan();
    m_preview->setCurrentPage(page);
}

void PrintWorkspace::onPageChanged(int page)
{
    m_docMgr->setCurrentPage(page);
    m_thumbs->setCurrentPage(page);
    if (m_settings)
        m_settings->setDocumentInfo(m_docMgr->title(), m_docMgr->pageCount(), page);
    m_summaryTimer->start();
}

void PrintWorkspace::updateSummary()
{
    if (!m_summary) return;
    if (!hasDocument()) { m_summary->setText(QString()); return; }
    const PrintSettings st = m_settings->settings();
    const auto validated=makePrintPlan(st,m_docMgr->pageCount());
    const int sel = validated.valid()?int(validated.pages.size()):0;
    const int nup = qMax(1, st.pagesPerSheet);
    int sheets = (sel + nup - 1) / nup;
    if (st.duplex != Duplex::Simplex)
        sheets = (sheets + 1) / 2;
    m_summary->setText(validated.valid()?summaryOf(st, sel, sheets * st.copies):validated.error);
    m_summary->setWordWrap(false);
    QStringList pageNames;for(int page:validated.pages){if(pageNames.size()==12){pageNames<<QStringLiteral("…");break;}pageNames<<QString::number(page+1);}
    if(validated.valid())m_summary->setText(tr("将打印第 %1 页　·　%2").arg(pageNames.join(QStringLiteral("、")),summaryOf(st,sel,sheets*st.copies)));
    if(m_printBtn)m_printBtn->setEnabled(!m_printing && sel>0 && m_preview->previewCurrent() && m_settings->printerReady());
    if(m_exportBtn)m_exportBtn->setEnabled(!m_printing && sel>0 && m_preview->previewCurrent());
}

PrintSettings PrintWorkspace::collectSettings()
{
    PrintSettings st = m_settings->settings();
    st.docTitle = m_docMgr->title();
    return st;
}

void PrintWorkspace::startPrint()
{
    if (m_printing || !hasDocument()) return;
    const PrintSettings st = collectSettings();
    if (st.printerName.isEmpty() || !m_settings->printerReady()) {
        QMessageBox::warning(this, tr("打印"), tr("打印机尚未就绪，请等待设备设置读取完成或选择其他打印机。"));
        return;
    }
    if (st.rangeMode == RangeMode::Custom
        && parsePageRange(st.customRange, m_docMgr->pageCount()).empty()) {
        QMessageBox::warning(this, tr("打印"), tr("页码范围无效,请检查输入。"));
        return;
    }
    const auto resolved=makePrintPlan(st,m_docMgr->pageCount());
    const auto &pages=resolved.pages;
    const SheetPlan plan=resolved.sheets;
    if (plan.sheets.empty()) {
        QMessageBox::warning(this, tr("打印"), tr("没有可打印的页面。"));
        return;
    }

    const int token = m_taskPanel->trackPreparing(st.printerName, m_docMgr->title(),
                                                  (int)pages.size(), st.copies);
    m_activeToken = token;
    m_printing = true;
    m_cancelFlag.store(false);
    m_printBtn->setEnabled(false);
    m_cancelBtn->show();

    const QString sourcePath = m_docMgr->path();
    const QString password = m_docMgr->document()->password();
    QPointer<PrintTaskPanel> task = m_taskPanel;
    QPointer<PrintJobManager> jobMgr = m_jobMgr;
    std::atomic_bool *cancelFlag = &m_cancelFlag;
    const QString defaultPaper = m_settings->defaultPaper();
    QPointer<PrintWorkspace> self(this);

    (void)QtConcurrent::run([self, sourcePath, password, st, plan, token, task, jobMgr, cancelFlag, defaultPaper]() {
        QPdfDocument workerDoc;
        workerDoc.setPassword(password);
        workerDoc.load(sourcePath);
        QString err;
        quint32 systemJobId = 0;
        auto onProgress = [task, token, cancelFlag](int done, int total) -> bool {
            if (task)
                QMetaObject::invokeMethod(task.data(), [task, token, done, total] {
                    if (task) task->jobProgress(token, done, total);
                }, Qt::QueuedConnection);
            return !cancelFlag->load();
        };
        auto onReload = [task, cancelFlag]() -> bool {
            bool ok = false;
            if (task) {
                QMetaObject::invokeMethod(task.data(), [&ok, cancelFlag] {
                    const auto ret = QMessageBox::question(
                        nullptr, QObject::tr("手动双面打印"),
                        QObject::tr("第一面已提交到打印机。\n\n请等待纸张全部输出后，再取出纸张，按顺序放回进纸盒，"
                                    "然后点击“确定”打印另一面。"),
                        QMessageBox::Ok | QMessageBox::Cancel);
                    ok = (ret == QMessageBox::Ok);
                    if (!ok) cancelFlag->store(true);
                }, Qt::BlockingQueuedConnection);
            }
            return ok;
        };

        const bool ok = PrintController::run(&workerDoc, st, plan, defaultPaper,
                                             onProgress, onReload, &err, &systemJobId);
        if (self) QMetaObject::invokeMethod(self.data(), [self] {
            if (!self) return;
            self->m_printing = false;
            self->updateSummary();
            self->m_cancelBtn->hide();
        }, Qt::QueuedConnection);
        if (task) {
            if (ok && systemJobId > 0) {
                QMetaObject::invokeMethod(jobMgr.data(), [jobMgr, token, systemJobId] {
                    if (!jobMgr) return;
                    jobMgr->jobSubmitted(token, systemJobId);
                    // 数据已全部交给 spooler:立即定稿"已完成"。正常打印的作业
                    // 可能随即被 spooler 清除(默认不"保留打印的文档"),不在这里
                    // 定稿的话轮询只能干等 15 秒兜底,面板一直显示"已离开系统队列"
                    jobMgr->jobFinished(token, JobState::Completed, QString());
                }, Qt::QueuedConnection);
            } else if (!ok) {
                const JobState state = (err == QStringLiteral("已取消"))
                    ? JobState::Cancelled : JobState::Failed;
                QMetaObject::invokeMethod(task.data(), [task, token, state, err] {
                    if (task) task->jobFinished(token, state, err);
                }, Qt::QueuedConnection);
            }
        }
    });
}

void PrintWorkspace::cancelPrint()
{
    m_cancelFlag.store(true);
    if (m_jobMgr && m_activeToken > 0)
        m_jobMgr->cancelSystemJob(m_activeToken);
    if (m_progress)
        m_progress->cancel();
}

void PrintWorkspace::exportPrintPdf()
{
    if (m_printing || !hasDocument()) return;
    QString out = QFileDialog::getSaveFileName(this, tr("导出打印版 PDF"),
        QStringLiteral("打印版.pdf"), tr("PDF (*.pdf)"));
    if (out.isEmpty()) return;
    if (!out.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        out += QStringLiteral(".pdf");

    PrintSettings st = collectSettings();
    if (QFileInfo(out).absoluteFilePath().compare(QFileInfo(m_docMgr->path()).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, tr("导出"), tr("请选择其他文件名，以保留源 PDF。")); return;
    }
    st.outputFile = out;

    const auto resolved=makePrintPlan(st,m_docMgr->pageCount());
    const auto &pages=resolved.pages;
    const SheetPlan plan=resolved.sheets;
    if (plan.sheets.empty()) {
        QMessageBox::warning(this, tr("导出"), tr("没有可导出的页面。"));
        return;
    }

    m_printing = true;
    m_cancelFlag.store(false);
    auto *dlg = new QProgressDialog(tr("正在生成打印版 PDF…"), tr("取消"), 0, 0, this);
    dlg->setWindowModality(Qt::WindowModal);
    dlg->setMinimumDuration(0);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    m_progress = dlg;
    connect(dlg, &QProgressDialog::canceled, this, [this] { m_cancelFlag.store(true); });
    dlg->show();

    const QString sourcePath = m_docMgr->path();
    const QString password = m_docMgr->document()->password();
    std::atomic_bool *cancelFlag = &m_cancelFlag;
    const QString defaultPaper = m_settings->defaultPaper();

    (void)QtConcurrent::run([this, sourcePath, password, st, plan, cancelFlag, defaultPaper]() {
        QPdfDocument workerDoc;
        workerDoc.setPassword(password);
        workerDoc.load(sourcePath);
        QString err;
        const bool ok = PrintController::exportPdf(&workerDoc, st, plan,
            [cancelFlag](int, int) { return !cancelFlag->load(); }, &err);
        QMetaObject::invokeMethod(this, [this, ok, err] {
            m_printing = false;
            if (m_progress) m_progress->close();
            if (ok)
                QMessageBox::information(this, tr("导出"), tr("打印版 PDF 已生成。"));
            else if (err != QStringLiteral("已取消"))
                QMessageBox::warning(this, tr("导出"), err);
        }, Qt::QueuedConnection);
    });
}

void PrintWorkspace::applyPreset(const PrintSettings &st)
{
    m_settings->applySettings(st);
}

void PrintWorkspace::refreshPrinters()
{
    m_settings->refreshPrinters();
    m_summaryTimer->start();
}

void PrintWorkspace::openSystemPrinters()
{
    QProcess::startDetached(QStringLiteral("rundll32.exe"),
                            { QStringLiteral("printui.dll,PrintUIEntry"), QStringLiteral("/il") });
}

} // namespace Pws
