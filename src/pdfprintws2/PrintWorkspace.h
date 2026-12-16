#pragma once
// PrintWorkspace.h — 打印工作台主合成:缩略图 + 预览 + 设置 + 底部操作栏。
// 消费 PdfDocumentManager(文档)与 PrintJobManager(任务),自身只做编排。

#include <QWidget>
#include <QPointer>
#include <atomic>

#include "PrintSettings.h"
#include "PrintLayoutEngine.h"
#include "PdfDocumentManager.h"
#include "PrintJobManager.h"

class QLabel;
class QComboBox;
class QPushButton;
class QTimer;
class QStackedWidget;
class QVBoxLayout;
class QProgressDialog;

namespace Pws {

class PdfThumbnailPanel;
class PdfPreviewWidget;
class PdfRenderService;
class PrintSettingsPanel;
class PrintPresetWidget;
class PrintTaskPanel;

class PrintWorkspace : public QWidget {
    Q_OBJECT
public:
    explicit PrintWorkspace(QWidget *parent = nullptr);

    bool isBusy() const { return m_printing; }
    void openDocument(const QString &path);      // 空态 → 加载 → 就绪
    void setCurrentPage(int page);               // 外部指定当前预览页
    bool hasDocument() const;
    QString documentPath() const { return m_docMgr ? m_docMgr->path() : QString(); }
    PrintJobManager *jobManager() const { return m_jobMgr; }

signals:
    void requestOpenFile();                      // 空状态:选择 PDF 文件
    void documentOpened(const QString &path);
    void taskProgressChanged(const QString &stateText);

private slots:
    void onSettingsChanged(const PrintSettings &st);
    void onThumbClicked(int page);
    void onPageChanged(int page);
    void updateSummary();
    void startPrint();
    void cancelPrint();
    void exportPrintPdf();
    void applyPreset(const PrintSettings &st);
    void refreshPrinters();
    void openSystemPrinters();
    void onJobUpdated(const Pws::PrintJob &job);

private:
    QWidget *buildEmptyState();
    QWidget *buildWorkspace();
    QWidget *buildActionBar();
    PrintSettings collectSettings();
    int selectedPageCount() const;
    void syncPreviewPlan();

    PdfDocumentManager *m_docMgr = nullptr;
    PdfRenderService *m_render = nullptr;
    PrintJobManager *m_jobMgr = nullptr;
    PrintTaskPanel *m_taskPanel = nullptr;

    PdfThumbnailPanel *m_thumbs = nullptr;
    PdfPreviewWidget *m_preview = nullptr;
    PrintSettingsPanel *m_settings = nullptr;
    PrintPresetWidget *m_presets = nullptr;

    QLabel *m_summary = nullptr;
    QPushButton *m_printBtn = nullptr;
    QPushButton *m_exportBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
    QTimer *m_summaryTimer = nullptr;
    PrintPlan m_plan;
    QByteArray m_previewKey;
    bool m_printing = false;
    int m_activeToken = 0;
    QPointer<QProgressDialog> m_progress;
    std::atomic_bool m_cancelFlag{ false };
    QStackedWidget *m_viewStack = nullptr;
    QWidget *m_emptyPage = nullptr;
};

} // namespace Pws
