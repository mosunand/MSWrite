#include "PdfPreviewWidget.h"
#include "PdfRenderService.h"
#include "ThemeManager.h"
#include <QPdfDocument>
#include <QApplication>
#include <QScrollArea>
#include <QScrollBar>
#include <QLabel>
#include <QSpinBox>
#include <QSlider>
#include <QToolButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <algorithm>
namespace Pws {
PdfPreviewWidget::PdfPreviewWidget(QWidget *parent):QWidget(parent) {
    setObjectName("pwsPreviewBg");auto *root=new QVBoxLayout(this);root->setContentsMargins(0,0,0,0);root->setSpacing(0);
    m_scroll=new QScrollArea(this);m_scroll->setObjectName("pwsPreviewScroll");m_scroll->setWidgetResizable(false);m_scroll->setAlignment(Qt::AlignCenter);m_scroll->setFrameShape(QFrame::NoFrame);m_scroll->viewport()->installEventFilter(this);m_scroll->installEventFilter(this);m_scroll->setFocusPolicy(Qt::StrongFocus);setFocusProxy(m_scroll);
    auto cancelPendingAnchor=[this](int){m_scrollAnchor=0;m_scrollAnchorSide=-1;};
    connect(m_scroll->verticalScrollBar(),&QScrollBar::sliderMoved,this,cancelPendingAnchor);
    connect(m_scroll->verticalScrollBar(),&QScrollBar::actionTriggered,this,cancelPendingAnchor);
    m_sheetLabel=new QLabel;m_sheetLabel->setObjectName("pwsSheet");m_sheetLabel->setAlignment(Qt::AlignCenter);m_sheetLabel->setScaledContents(true);m_sheetLabel->setFixedSize(300,424);m_sheetLabel->installEventFilter(this);m_scroll->setWidget(m_sheetLabel);root->addWidget(m_scroll,1);
    m_status=new QLabel(m_scroll->viewport());m_status->setObjectName("pwsPreviewStatus");m_status->installEventFilter(this);m_status->setAttribute(Qt::WA_TransparentForMouseEvents);m_status->setContentsMargins(6,2,6,2);m_status->hide();m_status->setTextFormat(Qt::RichText);m_status->setTextInteractionFlags(Qt::LinksAccessibleByMouse|Qt::LinksAccessibleByKeyboard);connect(m_status,&QLabel::linkActivated,this,[this]{emit fitContentRequested();});
    auto *bar=new QWidget(this);bar->setObjectName("pwsWordPreviewBar");auto *bl=new QHBoxLayout(bar);bl->setContentsMargins(14,8,14,8);bl->setSpacing(5);
    auto button=[&](const char *name,const QIcon &icon,const QString &tip){auto *b=new QToolButton(bar);b->setObjectName(name);b->setIcon(icon);b->setIconSize(QSize(16,16));b->setToolTip(tip);b->setFixedSize(24,24);b->setCursor(Qt::PointingHandCursor);return b;};
    m_prevBtn=button("pwsPrevPage",PwsTheme::PwsIcons::chevronLeft(PwsTheme::iconColor()),tr("上一页（PageUp）"));bl->addWidget(m_prevBtn);
    m_sheetSpin=new QSpinBox(bar);m_sheetSpin->setObjectName("pwsSheetNumber");m_sheetSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);m_sheetSpin->setRange(1,1);m_sheetSpin->setFixedWidth(42);bl->addWidget(m_sheetSpin);
    m_countLabel=new QLabel(bar);m_countLabel->setObjectName("pwsWordCounter");bl->addWidget(m_countLabel);m_nextBtn=button("pwsNextPage",PwsTheme::PwsIcons::chevronRight(PwsTheme::iconColor()),tr("下一页（PageDown）"));bl->addWidget(m_nextBtn);
    m_sourceLabel=new QLabel(bar);m_sourceLabel->setObjectName("pwsWordSource");bl->addWidget(m_sourceLabel);bl->addStretch();
    auto *pages=new QToolButton(bar);pages->setObjectName("pwsWordLink");pages->setText(tr("缩略图"));pages->setCheckable(true);connect(pages,&QToolButton::toggled,this,&PdfPreviewWidget::thumbnailsToggled);bl->addWidget(pages);
    m_zoomLabel=new QLabel(bar);m_zoomLabel->setMinimumWidth(36);m_zoomLabel->setAlignment(Qt::AlignRight|Qt::AlignVCenter);bl->addWidget(m_zoomLabel);
    auto *minus=button("pwsWordZoomButton",PwsTheme::PwsIcons::zoomOut(PwsTheme::iconColor()),tr("缩小"));bl->addWidget(minus);
    m_zoomSlider=new QSlider(Qt::Horizontal,bar);m_zoomSlider->setObjectName("pwsWordZoomSlider");m_zoomSlider->setRange(1,400);m_zoomSlider->setFixedWidth(100);m_zoomSlider->setToolTip(tr("预览缩放，不改变打印比例"));bl->addWidget(m_zoomSlider);
    auto *plus=button("pwsWordZoomButton",PwsTheme::PwsIcons::zoomIn(PwsTheme::iconColor()),tr("放大"));bl->addWidget(plus);
    auto *fit=button("pwsWordFit",PwsTheme::PwsIcons::fitWindow(PwsTheme::iconColor()),tr("完整显示整页"));bl->addWidget(fit);root->addWidget(bar);
    connect(m_prevBtn,&QToolButton::clicked,this,[this]{navigate(m_current-1);});connect(m_nextBtn,&QToolButton::clicked,this,[this]{navigate(m_current+1);});connect(m_sheetSpin,&QSpinBox::valueChanged,this,[this](int page){navigate(page-1);});
    connect(minus,&QToolButton::clicked,this,&PdfPreviewWidget::zoomOut);connect(plus,&QToolButton::clicked,this,&PdfPreviewWidget::zoomIn);connect(fit,&QToolButton::clicked,this,&PdfPreviewWidget::zoomFitPage);
    connect(m_zoomSlider,&QSlider::valueChanged,this,[this](int percent){m_autoFit=false;m_zoom=percent/100.;renderCurrent();});
    m_renderTimer=new QTimer(this);m_renderTimer->setSingleShot(true);m_renderTimer->setInterval(16);connect(m_renderTimer,&QTimer::timeout,this,&PdfPreviewWidget::requestRender);updateToolbar();
}
void PdfPreviewWidget::setRenderService(PdfRenderService *service) {
    if(m_service)disconnect(m_service,nullptr,this,nullptr);m_service=service;if(!service)return;
    connect(service,&PdfRenderService::readyChanged,this,[this](bool ready){if(ready)renderCurrent();});
    connect(service,&PdfRenderService::previewClipped,this,[this](quint64 request,bool clipped){
        if(request!=m_request || !clipped)return;
        m_status->setText(tr("当前打印比例会裁切超出纸张的内容。 <a href='fit'>缩放至纸张，完整显示</a>"));
        m_status->setAttribute(Qt::WA_TransparentForMouseEvents,false);m_status->adjustSize();m_status->move(12,qMax(0,m_scroll->viewport()->height()-m_status->height()-10));m_status->show();m_status->raise();
    });
    connect(service,&PdfRenderService::previewRendered,this,[this](quint64 request,const QImage &image,qint64 elapsed,bool cached){if(request!=m_request)return;if(image.isNull()){m_status->setText(tr("预览生成失败"));m_status->adjustSize();m_status->move(12,qMax(0,m_scroll->viewport()->height()-m_status->height()-10));m_status->show();m_status->raise();return;}m_sheetLabel->setPixmap(QPixmap::fromImage(image));m_sheetLabel->setFixedSize(m_logicalSize);applyScrollAnchor(request);m_status->hide();m_pending=false;emit previewStateChanged(true);emit previewUpdated(m_current,cached,elapsed);});
}
void PdfPreviewWidget::setDocument(QPdfDocument *doc){resetWheelInput();m_lastWheelTurn.invalidate();m_scrollAnchor=0;m_scrollAnchorSide=-1;m_doc=doc;m_ready=doc!=nullptr;m_current=0;m_sheetLabel->clear();renderCurrent();}
void PdfPreviewWidget::setDocumentReady(bool ready){m_ready=ready && m_doc;renderCurrent();}
void PdfPreviewWidget::setPageCount(int pages){m_pageCount=pages;updateToolbar();renderCurrent();}
void PdfPreviewWidget::setMode(Mode mode){if(m_mode!=mode){resetWheelInput();m_lastWheelTurn.invalidate();m_scrollAnchor=0;m_scrollAnchorSide=-1;}m_mode=mode;renderCurrent();}
void PdfPreviewWidget::setSourcePages(const std::vector<int> &pages){m_selectedPages=pages;updateToolbar();}
void PdfPreviewWidget::setSheetPlan(const SheetPlan &plan,int duplexMode){
    std::vector<Side> sides;for(int i=0;i<int(plan.sheets.size());++i){sides.push_back({plan.sheets[i].pages,i,false});if(plan.sheets[i].hasBack)sides.push_back({plan.sheets[i].backPages,i,true});}
    bool changed=sides.size()!=m_sides.size();if(!changed)for(int i=0;i<int(sides.size());++i)if(sides[i].pages!=m_sides[i].pages){changed=true;break;}
    if(changed){resetWheelInput();m_lastWheelTurn.invalidate();m_scrollAnchor=0;m_scrollAnchorSide=-1;}
    m_plan=plan;m_sides=std::move(sides);m_duplex=duplexMode;m_current=changed?0:qBound(0,m_current,qMax(0,int(m_sides.size())-1));updateToolbar();renderCurrent();if(changed && !m_sides.empty() && !m_sides[m_current].pages.empty())emit currentPageChanged(m_sides[m_current].pages.front());
}
void PdfPreviewWidget::setPreviewParams(const PrintSettings &st){m_previewParams=st;renderCurrent();}
void PdfPreviewWidget::setCurrentPage(int page){if(m_mode==Mode::Document){m_scrollAnchor=0;m_scrollAnchorSide=-1;m_current=qBound(0,page,qMax(0,m_pageCount-1));renderCurrent();updateToolbar();return;}for(int i=0;i<int(m_sides.size());++i)if(std::find(m_sides[i].pages.begin(),m_sides[i].pages.end(),page)!=m_sides[i].pages.end()){if(m_current==i)return;m_scrollAnchor=0;m_scrollAnchorSide=-1;m_current=i;renderCurrent();updateToolbar();return;}}
void PdfPreviewWidget::navigate(int page,int scrollAnchor){int count=m_mode==Mode::Print?int(m_sides.size()):m_pageCount;if(page<0 || page>=count || page==m_current)return;m_scrollAnchor=scrollAnchor;m_scrollAnchorSide=scrollAnchor?page:-1;m_current=page;if(scrollAnchor){auto *bar=m_scroll->verticalScrollBar();bar->setValue(scrollAnchor>0?bar->minimum():bar->maximum());}renderCurrent();updateToolbar();if(m_mode==Mode::Print && !m_sides[page].pages.empty())emit currentPageChanged(m_sides[page].pages.front());else if(m_mode==Mode::Document)emit currentPageChanged(page);}
void PdfPreviewWidget::setShowBackSide(bool back){if(m_sides.empty())return;const int sheet=m_sides[m_current].sheet;for(int i=0;i<int(m_sides.size());++i)if(m_sides[i].sheet==sheet && m_sides[i].back==back){navigate(i);break;}}
QSizeF PdfPreviewWidget::paperSize() const {QSizeF mm=m_previewParams.paperSizeMm;if(m_mode==Mode::Document && m_doc)mm=m_doc->pagePointSize(m_current)*(25.4/72.);else if(m_previewParams.landscape && mm.width()<mm.height())mm.transpose();return mm.isEmpty()?QSizeF(210,297):mm;}
void PdfPreviewWidget::renderCurrent(){m_request=0;m_pending=true;emit previewStateChanged(false);if(m_renderTimer)m_renderTimer->start();}
void PdfPreviewWidget::requestRender(){
    if(!m_ready || !m_service || !m_service->ready()){m_status->setText(tr("正在载入预览…"));m_status->adjustSize();m_status->move(12,qMax(0,m_scroll->viewport()->height()-m_status->height()-10));m_status->show();m_status->raise();return;}
    std::vector<int> pages;if(m_mode==Mode::Print){if(m_sides.empty()){m_sheetLabel->clear();m_status->setText(tr("没有符合范围的页面"));m_status->adjustSize();m_status->move(12,qMax(0,m_scroll->viewport()->height()-m_status->height()-10));m_status->show();m_status->raise();return;}pages=m_sides[m_current].pages;}else pages={m_current};
    const auto mm=paperSize();if(m_autoFit)m_zoom=qBound(0.01,qMin(qMax(24,m_scroll->viewport()->width()-56)/(mm.width()/25.4*96),qMax(24,m_scroll->viewport()->height()-56)/(mm.height()/25.4*96)),4.0);
    m_logicalSize=QSize(qMax(1,qRound(mm.width()/25.4*96*m_zoom)),qMax(1,qRound(mm.height()/25.4*96*m_zoom)));QSize pixels=m_logicalSize*devicePixelRatioF();if(pixels.width()>3200 || pixels.height()>3200)pixels.scale(QSize(3200,3200),Qt::KeepAspectRatio);
    auto st=m_previewParams;if(m_mode==Mode::Document){st.marginPreset=MarginPreset::None;st.scaleMode=ScaleMode::FitPrintable;st.pagesPerSheet=1;st.autoRotate=false;st.color=ColorMode::Color;}
    m_status->setText(tr("正在更新预览…"));m_status->adjustSize();m_status->move(12,qMax(0,m_scroll->viewport()->height()-m_status->height()-10));m_status->show();m_status->raise();m_request=m_service->requestPreview(pages,st,pixels,mm);updateToolbar();
}
void PdfPreviewWidget::updateToolbar(){int count=m_mode==Mode::Print?int(m_sides.size()):m_pageCount;QSignalBlocker spin(m_sheetSpin);m_sheetSpin->setRange(1,qMax(1,count));m_sheetSpin->setValue(m_current+1);m_sheetSpin->setEnabled(count>0);m_countLabel->setText(tr("共 %1 页").arg(count));m_prevBtn->setEnabled(m_current>0);m_nextBtn->setEnabled(m_current+1<count);QStringList source;if(m_mode==Mode::Print && !m_sides.empty())for(int page:m_sides[m_current].pages)source<<QString::number(page+1);m_sourceLabel->setText(source.isEmpty()?QString():tr("原文第 %1 页").arg(source.join(QStringLiteral("、"))));m_sourceLabel->setToolTip(tr("预览中的每一页对应一面打印输出。"));m_zoomLabel->setText(tr("%1%").arg(qRound(m_zoom*100)));QSignalBlocker slider(m_zoomSlider);m_zoomSlider->setValue(qBound(1,qRound(m_zoom*100),400));}
void PdfPreviewWidget::resetWheelInput()
{
    m_wheelRemainder=0;m_wheelDirection=0;m_wheelInputMode=-1;m_lastWheelInput.invalidate();
}

void PdfPreviewWidget::applyScrollAnchor(quint64 request)
{
    if(!m_scrollAnchor || m_scrollAnchorSide!=m_current)return;
    const int anchor=m_scrollAnchor,side=m_current;
    auto position=[this,request,anchor,side] {
        if(request!=m_request || side!=m_current || m_scrollAnchor!=anchor || m_scrollAnchorSide!=side)return false;
        auto *bar=m_scroll->verticalScrollBar();
        bar->setValue(anchor>0?bar->minimum():bar->maximum());
        return true;
    };
    position();
    // QScrollArea can settle its new range in a queued layout pass. A user
    // scroll between these passes cancels the anchor rather than being undone.
    QTimer::singleShot(0,this,[this,position] {
        if(position()){m_scrollAnchor=0;m_scrollAnchorSide=-1;}
    });
}

bool PdfPreviewWidget::handleWheel(QWheelEvent *event)
{
    const QPoint delta=event->pixelDelta().isNull()?event->angleDelta():event->pixelDelta();
    if(event->phase()==Qt::ScrollEnd){resetWheelInput();return false;}
    if(event->modifiers()&Qt::ShiftModifier || !delta.y() || qAbs(delta.x())>qAbs(delta.y())){
        resetWheelInput();return false;
    }
    const bool zoom=event->modifiers()&Qt::ControlModifier;
    const bool pixels=!event->pixelDelta().isNull();
    const int direction=delta.y()<0?1:-1;
    m_scroll->setFocus(Qt::MouseFocusReason);
    if(!zoom) {
        auto *bar=m_scroll->verticalScrollBar();
        const bool canScroll=direction>0?bar->value()<bar->maximum():bar->value()>bar->minimum();
        if(canScroll){
            m_scrollAnchor=0;m_scrollAnchorSide=-1;
            const int inputMode=pixels?5:4;
            if(!m_lastWheelInput.isValid() || m_lastWheelInput.elapsed()>350 || direction!=m_wheelDirection || inputMode!=m_wheelInputMode)
                m_wheelRemainder=0;
            m_wheelDirection=direction;m_wheelInputMode=inputMode;m_lastWheelInput.start();
            const int lines=QApplication::wheelScrollLines();
            const qreal page=qMax(1,bar->pageStep());
            const qreal perDetent=lines<0?page:qMin(page,qreal(lines)*qMax(1,bar->singleStep()));
            const qreal distance=pixels?qAbs(delta.y()):qAbs(delta.y())/120.0*perDetent;
            m_wheelRemainder+=qMin(page,distance);
            const int amount=int(m_wheelRemainder);m_wheelRemainder-=amount;
            bar->setValue(bar->value()+direction*amount);
            event->accept();return true;
        }
        // Inertia belongs to the page being scrolled, not the next page.
        if(event->phase()==Qt::ScrollMomentum){resetWheelInput();event->accept();return true;}
        if(m_lastWheelTurn.isValid() && m_lastWheelTurn.elapsed()<160){resetWheelInput();event->accept();return true;}
    }
    const int inputMode=(zoom?2:0)+(pixels?1:0);
    if(!m_lastWheelInput.isValid() || m_lastWheelInput.elapsed()>350 || direction!=m_wheelDirection || inputMode!=m_wheelInputMode)
        m_wheelRemainder=0;
    m_wheelDirection=direction;m_wheelInputMode=inputMode;m_lastWheelInput.start();
    m_wheelRemainder+=qAbs(delta.y());
    const qreal threshold=pixels?60:120;
    if(m_wheelRemainder>=threshold) {
        // One wheel detent turns at most one output side, even for a large delta.
        m_wheelRemainder=0;
        if(zoom){direction>0?zoomOut():zoomIn();}
        else {
            const int count=m_mode==Mode::Print?int(m_sides.size()):m_pageCount;
            const int next=m_current+direction;
            if(next>=0 && next<count){m_lastWheelTurn.start();navigate(next,direction>0?1:-1);}
        }
    }
    event->accept();return true;
}

bool PdfPreviewWidget::eventFilter(QObject *object,QEvent *event)
{
    if(object==m_scroll->viewport() && (event->type()==QEvent::Resize || event->type()==QEvent::Show || event->type()==QEvent::DevicePixelRatioChange) && m_autoFit)
        renderCurrent();
    const bool previewSurface=object==m_scroll || object==m_scroll->viewport() || object==m_sheetLabel || object==m_status;
    if(previewSurface && event->type()==QEvent::MouseButtonPress)m_scroll->setFocus(Qt::MouseFocusReason);
    if(previewSurface && event->type()==QEvent::Wheel && handleWheel(static_cast<QWheelEvent *>(event)))return true;
    if(event->type()==QEvent::KeyPress){
        auto *key=static_cast<QKeyEvent *>(event);
        if(key->key()==Qt::Key_PageDown || key->key()==Qt::Key_Right){navigate(m_current+1);return true;}
        if(key->key()==Qt::Key_PageUp || key->key()==Qt::Key_Left){navigate(m_current-1);return true;}
    }
    return QWidget::eventFilter(object,event);
}
void PdfPreviewWidget::zoomIn(){m_autoFit=false;m_zoom=qMin(4.,m_zoom*1.2);renderCurrent();}void PdfPreviewWidget::zoomOut(){m_autoFit=false;m_zoom=qMax(.01,m_zoom/1.2);renderCurrent();}void PdfPreviewWidget::zoomFitPage(){m_autoFit=true;renderCurrent();}void PdfPreviewWidget::zoomFitWidth(){m_autoFit=false;m_zoom=qBound(.01,(m_scroll->viewport()->width()-56)/(paperSize().width()/25.4*96),4.);renderCurrent();}
}
