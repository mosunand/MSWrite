#include "documenttabbar.h"
#include <QApplication>
#include <QStylePainter>
#include <QStyleOptionTab>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QDrag>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QHash>
#include <QLinearGradient>
#include <algorithm>

namespace {
constexpr auto kTabMime="application/x-mswrite-document-tab";
class DocumentTabRow : public QTabBar {
public:
    using QTabBar::QTabBar;
    int active=-1;
    int exposedWidth=0;
    bool compressed=false;
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPalette theme=static_cast<DocumentTabBar *>(parentWidget())->themePalette();
        const QColor surface=theme.color(QPalette::Window);
        const bool dark=surface.lightness()<128;
        // Opaque backing masks the hidden portion of the neighbouring title.
        painter.fillRect(rect(),surface);
        const QRectF shape(2,4,qMax(1,exposedWidth-4),height()-8);
        const bool selected=active==0;
        const bool hovered=underMouse();
        QColor fill=selected?theme.color(QPalette::Base)
            :hovered?theme.color(QPalette::AlternateBase)
            :dark?surface.lighter(109):surface.darker(102);
        painter.setPen(Qt::NoPen);
        if(selected){painter.setBrush(QColor(0,0,0,dark?38:13));painter.drawRoundedRect(shape.translated(0,1.2),9,9);}
        painter.setBrush(fill);painter.drawRoundedRect(shape,9,9);
        if(selected){QColor edge=theme.color(QPalette::WindowText);edge.setAlpha(dark?22:12);painter.setPen(QPen(edge,.7));painter.setBrush(Qt::NoBrush);painter.drawRoundedRect(shape.adjusted(.4,.4,-.4,-.4),8.5,8.5);}
        painter.setFont(font());
        QColor text=theme.color(QPalette::WindowText);if(!selected)text.setAlpha(220);painter.setPen(text);
        qreal right=shape.right()-10;
        if(auto *close=tabButton(0,QTabBar::RightSide);close && !close->isHidden())right=qMin(right,qreal(close->geometry().left()-5));
        const QRectF title(shape.left()+10,shape.top(),qMax(qreal(1),right-shape.left()-10),shape.height());
        painter.save();painter.setClipRect(title);
        if(compressed){
            painter.drawText(title,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,tabText(0));
            QColor transparent=fill;transparent.setAlpha(0);
            QLinearGradient fade(title.right()-8,0,title.right(),0);fade.setColorAt(0,transparent);fade.setColorAt(1,fill);
            painter.fillRect(QRectF(title.right()-8,title.top(),8,title.height()),fade);
        } else painter.drawText(title,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextSingleLine,fontMetrics().elidedText(tabText(0),Qt::ElideMiddle,int(title.width())));
        painter.restore();
        if(hasFocus()){painter.setPen(QPen(theme.color(QPalette::Highlight),1));painter.setBrush(Qt::NoBrush);painter.drawRoundedRect(shape.adjusted(1,1,-1,-1),8,8);}
    }
};
}
DocumentTabBar::DocumentTabBar(QWidget *parent):QWidget(parent) {
    setObjectName("documentTabs");setAcceptDrops(true);setMinimumWidth(140);
    QSizePolicy policy(QSizePolicy::Expanding,QSizePolicy::Preferred);policy.setHeightForWidth(true);setSizePolicy(policy);
    m_measure=new QTabBar(this);m_measure->hide();m_measure->setTabsClosable(false);
    m_measure->setExpanding(false);m_measure->setUsesScrollButtons(false);m_measure->setElideMode(Qt::ElideMiddle);
}
void DocumentTabBar::setThemePalette(const QPalette &palette) {m_themePalette=palette;for(auto &row:m_rows)row.bar->update();}
QVector<int> DocumentTabBar::tabWidths() const {
    m_measure->ensurePolished();m_measure->resize(16384,64);
    QVector<int> widths;for(int i=0;i<count();++i)widths.append(qMax(140,m_measure->tabRect(i).width()));return widths;
}
int DocumentTabBar::rowHeight() const {m_measure->ensurePolished();return qMax(40,m_measure->sizeHint().height());}
int DocumentTabBar::heightForWidth(int) const { return rowHeight(); }
QSize DocumentTabBar::sizeHint() const {return {420,rowHeight()};}
QSize DocumentTabBar::minimumSizeHint() const {return {qMax(140,140+qMax(0,count()-1)*28),rowHeight()};}
int DocumentTabBar::addTab(const QString &text) {
    int index=count();m_tabs.append({text,{},nullptr,++m_nextId});m_measure->addTab(text);
    auto *closeSize=new QWidget(m_measure);closeSize->setFixedSize(22,22);m_measure->setTabButton(index,QTabBar::RightSide,closeSize);
    relayout();if(m_current<0)setCurrentIndex(index);return index;
}
void DocumentTabBar::removeTab(int index) {
    if(index<0 || index>=count())return;
    int old=m_current;QPointer<QWidget> button=m_tabs[index].button;
    if(button){for(const auto &row:m_rows)if(index>=row.first && index<row.first+row.count)row.bar->setTabButton(index-row.first,QTabBar::RightSide,nullptr);button->hide();button->setParent(this);button->deleteLater();}
    m_tabs.removeAt(index);if(auto *closeSize=m_measure->tabButton(index,QTabBar::RightSide)){m_measure->setTabButton(index,QTabBar::RightSide,nullptr);closeSize->deleteLater();}m_measure->removeTab(index);
    if(m_tabs.isEmpty())m_current=-1;else if(old==index)m_current=qMin(index,count()-1);else if(old>index)--m_current;
    relayout();if(old!=m_current || old==index)emit currentChanged(m_current);
}
void DocumentTabBar::moveTab(int from,int to) {
    if(from<0 || to<0 || from>=count() || to>=count() || from==to)return;
    quint64 active=m_current>=0?m_tabs[m_current].id:0;m_tabs.move(from,to);m_measure->moveTab(from,to);
    for(int i=0;i<count();++i)if(m_tabs[i].id==active)m_current=i;
    relayout();emit tabMoved(from,to);emit currentChanged(m_current);
}
QString DocumentTabBar::tabText(int index) const {return index>=0 && index<count()?m_tabs[index].text:QString();}
void DocumentTabBar::setTabText(int index,const QString &text) {if(index<0 || index>=count() || m_tabs[index].text==text)return;m_tabs[index].text=text;m_measure->setTabText(index,text);relayout();}
QString DocumentTabBar::tabToolTip(int index) const {return index>=0 && index<count()?m_tabs[index].tip:QString();}
void DocumentTabBar::setTabToolTip(int index,const QString &tip) {if(index<0 || index>=count())return;m_tabs[index].tip=tip;for(auto &row:m_rows)if(index>=row.first && index<row.first+row.count)row.bar->setTabToolTip(index-row.first,tip);}
QWidget *DocumentTabBar::tabButton(int index,QTabBar::ButtonPosition position) const {return position==QTabBar::RightSide && index>=0 && index<count()?m_tabs[index].button.data():nullptr;}
void DocumentTabBar::setTabButton(int index,QTabBar::ButtonPosition position,QWidget *button) {
    if(index<0 || index>=count() || position!=QTabBar::RightSide)return;
    if(m_tabs[index].button && m_tabs[index].button!=button)m_tabs[index].button->deleteLater();
    m_tabs[index].button=button;relayout();
}
QRect DocumentTabBar::tabRect(int index) const {for(const auto &row:m_rows)if(index==row.first)return row.exposed;return {};}
void DocumentTabBar::setCurrentIndex(int index) {if(index<0 || index>=count() || index==m_current)return;m_current=index;relayout();emit currentChanged(index);}
void DocumentTabBar::updateSelection() {for(auto &row:m_rows){auto *bar=static_cast<DocumentTabRow *>(row.bar);bar->active=m_current>=row.first && m_current<row.first+row.count?m_current-row.first:-1;QSignalBlocker block(bar);if(bar->active>=0)bar->setCurrentIndex(bar->active);bar->update();}}
void DocumentTabBar::relayout() {
    if(m_rebuilding)return;m_rebuilding=true;
    QHash<quint64,DocumentTabRow *> previous;
    for(auto &row:m_rows){
        QSignalBlocker block(row.bar);
        if(auto *button=row.bar->tabButton(0,QTabBar::RightSide)){
            row.bar->setTabButton(0,QTabBar::RightSide,nullptr);button->hide();button->setParent(this);
        }
        previous.insert(row.id,static_cast<DocumentTabRow *>(row.bar));
    }
    for(auto &tab:m_tabs)if(tab.button){tab.button->hide();tab.button->setParent(this);}
    m_rows.clear();setMinimumWidth(minimumSizeHint().width());
    const auto natural=tabWidths();const int available=qMax(1,width()),height=rowHeight();
    QVector<int> exposed=natural;int total=0;for(int value:natural)total+=value;
    const bool compressed=total>available;
    const int active=qBound(0,m_current,qMax(0,count()-1));
    if(compressed && count()>0) {
        exposed[active]=qMin(natural[active],qMax(140,available-(count()-1)*28));
        int remaining=available-exposed[active],items=count()-1;
        for(int i=0;i<count();++i)if(i!=active){exposed[i]=qMin(natural[i],remaining/qMax(1,items));remaining-=exposed[i];--items;}
    }
    int x=0;DocumentTabRow *selected=nullptr;
    for(int i=0;i<count();++i) {
        const quint64 id=m_tabs[i].id;
        auto *bar=previous.take(id);
        if(!bar){
            bar=new DocumentTabRow(this);bar->setObjectName("documentTabRow");bar->setExpanding(false);bar->setDrawBase(false);bar->setUsesScrollButtons(false);bar->setElideMode(Qt::ElideMiddle);bar->setMovable(false);bar->installEventFilter(this);bar->addTab(m_tabs[i].text);
            auto activate=[this,id]{for(int index=0;index<count();++index)if(m_tabs[index].id==id){setCurrentIndex(index);break;}};
            connect(bar,&QTabBar::tabBarClicked,this,[activate](int){activate();});
            connect(bar,&QTabBar::currentChanged,this,[this,activate](int local){if(!m_rebuilding && local>=0)activate();});
        }
        bar->setTabText(0,m_tabs[i].text);bar->setTabToolTip(0,m_tabs[i].tip.isEmpty()?m_tabs[i].text:m_tabs[i].tip);
        if(m_tabs[i].button && (!compressed || i==active)){bar->setTabButton(0,QTabBar::RightSide,m_tabs[i].button);m_tabs[i].button->show();}
        const int paintedWidth=compressed && i!=active?natural[i]:exposed[i];
        bar->exposedWidth=exposed[i];bar->compressed=compressed && i!=active;bar->setGeometry(x,0,paintedWidth,height);
        m_rows.append({bar,i,1,QRect(x,0,exposed[i],height),id});x+=exposed[i];
        if(i==active)selected=bar;bar->show();bar->raise();
    }
    for(auto *unused:previous){unused->hide();unused->deleteLater();}
    if(selected)selected->raise();
    updateSelection();m_rebuilding=false;updateGeometry();
}
void DocumentTabBar::resizeEvent(QResizeEvent *event){QWidget::resizeEvent(event);if(event->oldSize().width()!=event->size().width())relayout();}
// 双击空白处(不在任何标签上)= 新建标签;双击标签本身仍交给激活逻辑
void DocumentTabBar::mouseDoubleClickEvent(QMouseEvent *event){
    if(event->button()==Qt::LeftButton && tabAt(event->position().toPoint())<0){
        emit createRequested();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
void DocumentTabBar::changeEvent(QEvent *event){QWidget::changeEvent(event);if(event->type()==QEvent::StyleChange || event->type()==QEvent::FontChange)QTimer::singleShot(0,this,[this]{relayout();});}
int DocumentTabBar::tabAt(const QPoint &position) const {for(const auto &row:m_rows)if(row.exposed.contains(position))return row.first;return -1;}
bool DocumentTabBar::eventFilter(QObject *watched,QEvent *event){
    auto *bar=qobject_cast<QTabBar *>(watched);if(!bar)return QWidget::eventFilter(watched,event);
    if(event->type()==QEvent::MouseButtonPress){auto *mouse=static_cast<QMouseEvent *>(event);
        // 中键点标签 = 关闭(浏览器/Typora 肌肉记忆);不进入拖拽流程
        if(mouse->button()==Qt::MiddleButton){
            const int index=tabAt(bar->mapTo(this,mouse->position().toPoint()));
            if(index>=0)emit tabCloseRequested(index);
            return true;
        }
        int index=tabAt(bar->mapTo(this,mouse->position().toPoint()));m_pressedId=mouse->button()==Qt::LeftButton && index>=0?m_tabs[index].id:0;m_pressPosition=bar->mapTo(this,mouse->position().toPoint());}
    if(event->type()==QEvent::MouseMove){auto *mouse=static_cast<QMouseEvent *>(event);if(m_pressedId && (mouse->buttons()&Qt::LeftButton) && (bar->mapTo(this,mouse->position().toPoint())-m_pressPosition).manhattanLength()>=QApplication::startDragDistance()){
        auto *drag=new QDrag(this);auto *mime=new QMimeData;mime->setData(kTabMime,QByteArray::number(m_pressedId));drag->setMimeData(mime);m_pressedId=0;drag->exec(Qt::MoveAction);drag->deleteLater();return true;
    }}
    if(event->type()==QEvent::MouseButtonRelease)m_pressedId=0;
    if(event->type()==QEvent::KeyPress){auto *key=static_cast<QKeyEvent *>(event);int next=m_current;if(key->key()==Qt::Key_Right)++next;else if(key->key()==Qt::Key_Left)--next;else if(key->key()==Qt::Key_Home)next=0;else if(key->key()==Qt::Key_End)next=count()-1;else return QWidget::eventFilter(watched,event);setCurrentIndex(qBound(0,next,count()-1));return true;}
    return QWidget::eventFilter(watched,event);
}
void DocumentTabBar::dragEnterEvent(QDragEnterEvent *event){if(event->source()==this && event->mimeData()->hasFormat(kTabMime))event->acceptProposedAction();}
void DocumentTabBar::dragMoveEvent(QDragMoveEvent *event){if(event->source()==this && event->mimeData()->hasFormat(kTabMime))event->acceptProposedAction();}
void DocumentTabBar::dropEvent(QDropEvent *event){
    if(event->source()!=this || !event->mimeData()->hasFormat(kTabMime))return;
    quint64 id=event->mimeData()->data(kTabMime).toULongLong();int from=-1;for(int i=0;i<count();++i)if(m_tabs[i].id==id)from=i;int to=tabAt(event->position().toPoint());
    if(from>=0 && to>=0){moveTab(from,to);event->acceptProposedAction();}
}
