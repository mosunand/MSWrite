#include "PdfThumbnailPanel.h"
#include <QListWidget>
#include <QSignalBlocker>
#include <QEvent>
#include <QScrollBar>
#include <QVBoxLayout>
#include <QLabel>
#include <QTimer>
namespace Pws {
PdfThumbnailPanel::PdfThumbnailPanel(QWidget *parent):QWidget(parent) {
    setObjectName("pwsThumbPanel");setFixedWidth(132);
    auto *root=new QVBoxLayout(this);root->setContentsMargins(4,8,4,8);
    auto *label=new QLabel(tr("待打印页"),this);label->setObjectName("pwsThumbTitle");label->setAlignment(Qt::AlignCenter);root->addWidget(label);
    m_list=new QListWidget(this);m_list->setObjectName("pwsThumbnailList");m_list->setViewMode(QListView::IconMode);
    m_list->setFlow(QListView::TopToBottom);m_list->setWrapping(false);m_list->setMovement(QListView::Static);
    m_list->setResizeMode(QListView::Adjust);m_list->setUniformItemSizes(true);m_list->setSpacing(4);
    m_list->setIconSize(QSize(m_thumbWidth,int(m_thumbWidth*1.414)));
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);m_list->viewport()->installEventFilter(this);root->addWidget(m_list);
    connect(m_list,&QListWidget::currentRowChanged,this,[this](int page){if(page>=0)emit pageClicked(page);});
    connect(m_list->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{requestVisible();});
}
void PdfThumbnailPanel::setRenderService(PdfRenderService *service) {
    if(m_service)disconnect(m_service,nullptr,this,nullptr);m_service=service;
    if(!service)return;
    connect(service,&PdfRenderService::readyChanged,this,[this](bool ready){if(ready)requestVisible();});
    connect(service,&PdfRenderService::pageRendered,this,[this](int page,const QPixmap &image,const QString &) {
        if(page<0 || page>=m_list->count())return;
        m_pending.remove(page);m_loaded.insert(page);m_list->item(page)->setIcon(image);
    });
}
void PdfThumbnailPanel::resetPages(int pages) {
    QSignalBlocker block(m_list);m_list->clear();m_pending.clear();m_loaded.clear();
    for(int i=0;i<pages;++i){auto *item=new QListWidgetItem(QString::number(i+1),m_list);item->setSizeHint(QSize(112,166));item->setTextAlignment(Qt::AlignCenter);item->setToolTip(tr("文档第 %1 页").arg(i+1));}
    if(pages)m_list->setCurrentRow(0);QTimer::singleShot(0,this,[this]{requestVisible();});
}
void PdfThumbnailPanel::setCurrentPage(int page) {
    if(page<0 || page>=m_list->count() || m_list->item(page)->isHidden() || m_list->currentRow()==page)return;
    QSignalBlocker block(m_list);m_list->setCurrentRow(page);m_list->scrollToItem(m_list->item(page));requestVisible();
}
void PdfThumbnailPanel::setSelectedPages(const std::vector<int> &pages) {
    QSet<int> selected;for(int page:pages)selected.insert(page);
    QSignalBlocker block(m_list);
    for(int i=0;i<m_list->count();++i)m_list->item(i)->setHidden(!selected.contains(i));
    if(!selected.contains(m_list->currentRow()) && !pages.empty())m_list->setCurrentRow(pages.front());
    QTimer::singleShot(0,this,[this]{requestVisible();});
}
void PdfThumbnailPanel::setThumbWidth(int width){m_thumbWidth=qBound(80,width,120);m_list->setIconSize(QSize(m_thumbWidth,int(m_thumbWidth*1.414)));}
void PdfThumbnailPanel::requestVisible() {
    if(!isVisible() || !m_service || !m_service->ready() || !m_list->count())return;
    int first=m_list->indexAt(QPoint(12,12)).row();if(first<0)first=qMax(0,m_list->currentRow());
    const int visible=qMax(1,m_list->viewport()->height()/166)+2;
    int seen=0;for(int i=first;i<m_list->count() && seen<visible;++i) {if(m_list->item(i)->isHidden())continue;++seen;if(!m_pending.contains(i) && !m_loaded.contains(i)){m_pending.insert(i);m_service->requestPage(i,m_thumbWidth,QStringLiteral("thumb"));}}
}
bool PdfThumbnailPanel::eventFilter(QObject *object,QEvent *event) {
    if(object==m_list->viewport() && (event->type()==QEvent::Show || event->type()==QEvent::Resize))QTimer::singleShot(0,this,[this]{requestVisible();});
    return QWidget::eventFilter(object,event);
}
}
