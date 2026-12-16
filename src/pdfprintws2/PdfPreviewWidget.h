#pragma once
#include <QWidget>
#include <QPointer>
#include <QElapsedTimer>
#include "PrintSettings.h"
#include "PrintLayoutEngine.h"
class QWheelEvent;class QPdfDocument;class QLabel;class QScrollArea;class QToolButton;class QSpinBox;class QSlider;class QTimer;
namespace Pws {
class PdfRenderService;
class PdfPreviewWidget : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Document,Print };
    explicit PdfPreviewWidget(QWidget *parent=nullptr);
    void setDocument(QPdfDocument *doc);void setDocumentReady(bool ready);void setRenderService(PdfRenderService *service);void setPageCount(int pages);
    void setCurrentPage(int sourcePage);void setMode(Mode mode);Mode mode() const{return m_mode;}
    void setSheetPlan(const SheetPlan &plan,int duplexMode);void setPreviewParams(const PrintSettings &settings);void setSourcePages(const std::vector<int> &pages);
    void setShowBackSide(bool back);void zoomIn();void zoomOut();void zoomFitWidth();void zoomFitPage();
    int currentSheet() const{return m_current;}bool previewCurrent() const{return !m_pending && m_request!=0;}
signals:
    void fitContentRequested();
    void currentPageChanged(int sourcePage);void thumbnailsToggled(bool shown);void previewUpdated(int side,bool cached,qint64 milliseconds);void previewStateChanged(bool current);
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    struct Side {std::vector<int> pages;int sheet=0;bool back=false;};
    void renderCurrent();void requestRender();void updateToolbar();void navigate(int side,int scrollAnchor=0);QSizeF paperSize() const;
    bool handleWheel(QWheelEvent *event);void resetWheelInput();void applyScrollAnchor(quint64 request);
    QPointer<QPdfDocument> m_doc;QPointer<PdfRenderService> m_service;
    QScrollArea *m_scroll=nullptr;QLabel *m_sheetLabel=nullptr,*m_status=nullptr,*m_countLabel=nullptr,*m_zoomLabel=nullptr,*m_sourceLabel=nullptr;
    QToolButton *m_prevBtn=nullptr,*m_nextBtn=nullptr;QSpinBox *m_sheetSpin=nullptr;QSlider *m_zoomSlider=nullptr;QTimer *m_renderTimer=nullptr;
    Mode m_mode=Mode::Print;bool m_ready=false,m_autoFit=true,m_pending=true;int m_current=0,m_pageCount=0,m_duplex=0;qreal m_zoom=1;quint64 m_request=0;QSize m_logicalSize;
    qreal m_wheelRemainder=0;
    int m_wheelDirection=0,m_wheelInputMode=-1,m_scrollAnchor=0,m_scrollAnchorSide=-1;
    QElapsedTimer m_lastWheelInput,m_lastWheelTurn;
    std::vector<Side> m_sides;std::vector<int> m_selectedPages;SheetPlan m_plan;PrintSettings m_previewParams;
};
}
