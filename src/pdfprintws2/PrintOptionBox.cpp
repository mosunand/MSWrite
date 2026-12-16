#include "PrintOptionBox.h"
#include "ThemeManager.h"
#include <QApplication>
#include <QGuiApplication>
#include <QListView>
#include <QPainter>
#include <QProxyStyle>
#include <QScreen>
#include <QShowEvent>
#include <QStyleFactory>
#include <QStyledItemDelegate>
#include <QStyleOptionComboBox>
#include <QStyleOptionMenuItem>
#include <QStylePainter>
#include <QStyleOptionButton>
#include <QPointer>

namespace Pws {
namespace {
constexpr int kDescriptionRole=Qt::UserRole+1;
bool separator(const QModelIndex &index) {
    return index.data(Qt::AccessibleDescriptionRole).toString()==QLatin1String("separator");
}
QFont optionFont(const QFont &base,int pixels,bool bold=false) {
    QFont font=base;font.setPixelSize(pixels);font.setWeight(bold?QFont::DemiBold:QFont::Normal);return font;
}
void readyBadge(QPainter &painter,const QRect &icon,const QString &description) {
    if(description!=QStringLiteral("就绪"))return;
    const QPointF center(icon.right()-1,icon.bottom()-1);
    painter.save();painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(PwsTheme::tokens().success));painter.drawEllipse(center,5.5,5.5);
    painter.setPen(QPen(Qt::white,1.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    painter.drawLine(center+QPointF(-2.5,0),center+QPointF(-.5,2));painter.drawLine(center+QPointF(-.5,2),center+QPointF(3,-2));painter.restore();
}
class OptionDelegate : public QStyledItemDelegate {
public:
    explicit OptionDelegate(QComboBox *box):QStyledItemDelegate(box),m_box(box){}
    QSize sizeHint(const QStyleOptionViewItem &option,const QModelIndex &index) const override {
        if(separator(index))return QSize(0,12);
        const QFont title=optionFont(option.font,14,true);
        const QString description=index.data(kDescriptionRole).toString();
        const int textWidth=qMax(QFontMetrics(title).horizontalAdvance(index.data().toString()),QFontMetrics(optionFont(option.font,12)).horizontalAdvance(description));
        return {textWidth+90,description.isEmpty()?44:56};
    }
    void paint(QPainter *painter,const QStyleOptionViewItem &option,const QModelIndex &index) const override {
        const auto t=PwsTheme::tokens();painter->save();painter->setRenderHint(QPainter::Antialiasing);
        if(separator(index)){painter->setPen(QColor(t.border));painter->drawLine(option.rect.left()+12,option.rect.center().y(),option.rect.right()-12,option.rect.center().y());painter->restore();return;}
        const bool enabled=index.flags().testFlag(Qt::ItemIsEnabled);
        const bool chosen=m_box && index.row()==m_box->currentIndex();
        if(option.state.testFlag(QStyle::State_Selected) || option.state.testFlag(QStyle::State_MouseOver))painter->fillRect(option.rect,QColor(t.hoverBg));
        else if(chosen)painter->fillRect(option.rect,QColor(t.accentSoft).lighter(PwsTheme::currentMode()==PwsTheme::Mode::Dark?100:110));
        const QString description=index.data(kDescriptionRole).toString();
        const QIcon icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        const QRect iconRect(option.rect.left()+12,option.rect.center().y()-14,28,28);
        if(!icon.isNull()){icon.paint(painter,iconRect,Qt::AlignCenter,enabled?QIcon::Normal:QIcon::Disabled);if(m_box && m_box->objectName()==QLatin1String("pwsPrinterCombo"))readyBadge(*painter,iconRect,description);}
        const int left=option.rect.left()+(icon.isNull()?14:52),right=option.rect.right()-30;
        painter->setFont(optionFont(option.font,14,chosen));painter->setPen(QColor(enabled?t.text:t.textWeak));
        const QRect title(left,description.isEmpty()?option.rect.top():option.rect.top()+7,right-left,description.isEmpty()?option.rect.height():21);
        painter->drawText(title,Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data().toString(),Qt::ElideRight,title.width()));
        if(!description.isEmpty()){
            painter->setFont(optionFont(option.font,12));painter->setPen(QColor(enabled?t.textSub:t.textWeak));
            const QRect subtitle(left,option.rect.top()+30,right-left,19);
            painter->drawText(subtitle,Qt::AlignVCenter,painter->fontMetrics().elidedText(description,Qt::ElideRight,subtitle.width()));
        }
        if(chosen){const QPointF center(option.rect.right()-16,option.rect.center().y());painter->setPen(QPen(QColor(t.accent),1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter->drawLine(center+QPointF(-4,0),center+QPointF(-1,3));painter->drawLine(center+QPointF(-1,3),center+QPointF(5,-4));}
        painter->restore();
    }
private:
    QPointer<QComboBox> m_box;
};
class PrintMenuStyle : public QProxyStyle {
public:
    PrintMenuStyle():QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))){}
    int pixelMetric(PixelMetric metric,const QStyleOption *option,const QWidget *widget) const override {
        if(metric==PM_SmallIconSize)return 28;
        return QProxyStyle::pixelMetric(metric,option,widget);
    }
    QSize sizeFromContents(ContentsType type,const QStyleOption *option,const QSize &contents,const QWidget *widget) const override {
        QSize size=QProxyStyle::sizeFromContents(type,option,contents,widget);
        if(type==CT_MenuItem)if(const auto *item=qstyleoption_cast<const QStyleOptionMenuItem *>(option)){
            size.setHeight(item->menuItemType==QStyleOptionMenuItem::Separator?(item->text.isEmpty()?12:30):qMax(44,size.height()));
            size.rwidth()+=12;
        }
        return size;
    }
};
}

PrintComboBox::PrintComboBox(QWidget *parent):QComboBox(parent) {
    auto *list=new QListView(this);list->setObjectName(QStringLiteral("pwsOptionList"));
    list->setFrameShape(QFrame::NoFrame);list->setUniformItemSizes(false);list->setSpacing(0);
    list->setMouseTracking(true);list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);list->setTextElideMode(Qt::ElideRight);
    setView(list);setItemDelegate(new OptionDelegate(this));setIconSize(QSize(28,28));setMaxVisibleItems(9);
}
void PrintComboBox::showPopup() {
    if(!count())return;
    const auto t=PwsTheme::tokens();
    view()->setStyleSheet(QStringLiteral("QListView#pwsOptionList{background:%1;color:%2;border:0;outline:0;padding:4px;font-size:14px;} QListView#pwsOptionList::item{padding:0;border:0;} QScrollBar:vertical{width:10px;background:%1;} QScrollBar::handle:vertical{background:%3;min-height:28px;border-radius:4px;} QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}").arg(t.panelBg,t.text,t.border));
    QScreen *screen=QGuiApplication::screenAt(mapToGlobal(rect().center()));if(!screen)screen=QGuiApplication::primaryScreen();
    int preferred=width();QStyleOptionViewItem option;option.font=font();
    for(int row=0;row<count();++row)preferred=qMax(preferred,itemDelegate()->sizeHint(option,model()->index(row,modelColumn(),rootModelIndex())).width()+12);
    if(screen)preferred=qMin(preferred,screen->availableGeometry().width()-24);
    view()->setMinimumWidth(preferred);
    view()->window()->setMinimumWidth(preferred);
    QComboBox::showPopup();
}
PrintOptionBox::PrintOptionBox(QWidget *parent):PrintComboBox(parent) {
    setFixedHeight(46);setMinimumWidth(0);setMinimumContentsLength(6);setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
}
void PrintOptionBox::describe(int index,const QString &text){setItemData(index,text,kDescriptionRole);update();}
void PrintOptionBox::showPopup(){if(popup)popup();else PrintComboBox::showPopup();}
void PrintOptionBox::paintEvent(QPaintEvent *) {
    QStylePainter painter(this);QStyleOptionComboBox option;initStyleOption(&option);
    option.currentText.clear();option.currentIcon=QIcon();painter.drawComplexControl(QStyle::CC_ComboBox,option);
    const auto t=PwsTheme::tokens();const auto icon=itemIcon(currentIndex());const int left=icon.isNull()?10:44;
    const QString subtitle=currentData(kDescriptionRole).toString();const QRect iconRect(9,(height()-28)/2,28,28);
    if(!icon.isNull()){icon.paint(&painter,iconRect,Qt::AlignCenter,isEnabled()?QIcon::Normal:QIcon::Disabled);if(objectName()==QLatin1String("pwsPrinterCombo"))readyBadge(painter,iconRect,subtitle);}
    painter.setFont(optionFont(font(),14));painter.setPen(QColor(isEnabled()?t.text:t.textWeak));
    const QRect title(left,subtitle.isEmpty()?0:4,width()-left-26,subtitle.isEmpty()?height():21);
    painter.drawText(title,Qt::AlignVCenter,painter.fontMetrics().elidedText(currentIndex()<0?placeholderText():currentText(),Qt::ElideRight,title.width()));
    if(!subtitle.isEmpty()){painter.setFont(optionFont(font(),12));painter.setPen(QColor(t.textSub));const QRect description(left,25,width()-left-26,17);painter.drawText(description,Qt::AlignVCenter,painter.fontMetrics().elidedText(subtitle,Qt::ElideRight,description.width()));}
}
PrintOptionMenu::PrintOptionMenu(QWidget *parent):QMenu(parent) {
    setProperty("pwsPrintMenu",true);auto *style=new PrintMenuStyle;style->setParent(this);setStyle(style);setFont(optionFont(font(),14));updateTheme();
}
QMenu *PrintOptionMenu::addMenu(const QString &title){auto *menu=new PrintOptionMenu(this);menu->setTitle(title);QMenu::addMenu(menu);return menu;}
void PrintOptionMenu::updateTheme(){const auto t=PwsTheme::tokens();setStyleSheet(QStringLiteral("QMenu{background:%1;color:%2;border:1px solid %3;border-radius:4px;padding:4px;font-size:14px;} QMenu::item{padding:13px 12px;background:transparent;} QMenu::item:selected{background:%4;color:%2;} QMenu::item:disabled{color:%5;} QMenu::separator{height:1px;background:%3;margin:5px 10px;}").arg(t.panelBg,t.text,t.border,t.hoverBg,t.textWeak));}
void PrintOptionMenu::showEvent(QShowEvent *event){updateTheme();QMenu::showEvent(event);}
PrintCommandButton::PrintCommandButton(QWidget *parent):QPushButton(parent){setFixedSize(84,86);setObjectName("pwsWordPrint");}
void PrintCommandButton::paintEvent(QPaintEvent *) {
    QStylePainter painter(this);QStyleOptionButton option;initStyleOption(&option);option.text.clear();option.icon=QIcon();painter.drawControl(QStyle::CE_PushButton,option);
    icon().paint(&painter,QRect((width()-30)/2,15,30,30),Qt::AlignCenter,isEnabled()?QIcon::Normal:QIcon::Disabled);
    painter.setPen(palette().color(isEnabled()?QPalette::Active:QPalette::Disabled,QPalette::ButtonText));painter.drawText(QRect(0,53,width(),22),Qt::AlignCenter,text());
}
}
