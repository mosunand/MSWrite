#include "PrintSettingsPanel.h"
#include "PrintOptionBox.h"
#include "PrinterSelector.h"
#include "PrinterManager.h"
#include "PrintLayoutEngine.h"
#include "ThemeManager.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QScrollArea>
#include <QComboBox>
#include <QCheckBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QStandardItemModel>
#include <QTimer>
#include <QSignalBlocker>
#include <QActionGroup>
#include <QMenu>
#include <QMessageBox>
namespace Pws {
PrintSettingsPanel::PrintSettingsPanel(QWidget *parent):QWidget(parent) {
    setObjectName("pwsSettingsPanel");auto *root=new QVBoxLayout(this);root->setContentsMargins(0,0,0,0);
    auto *scroll=new QScrollArea(this);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body=new QWidget;body->setObjectName("pwsWordSettings");scroll->setWidget(body);root->addWidget(scroll);
    auto *layout=new QVBoxLayout(body);m_bodyLayout=layout;layout->setContentsMargins(20,18,20,24);layout->setSpacing(9);
    auto *title=new QLabel(tr("打印"),body);title->setObjectName("pwsWordTitle");layout->addWidget(title);layout->addSpacing(12);
    auto *commandHost=new QWidget(body);commandHost->setFixedHeight(86);m_commandRow=new QHBoxLayout(commandHost);m_commandRow->setContentsMargins(0,0,0,0);m_commandRow->setSpacing(20);
    auto *copiesBlock=new QVBoxLayout;auto *copiesRow=new QHBoxLayout;
    copiesRow->addWidget(new QLabel(tr("份数："),body));m_copies=new QSpinBox(body);m_copies->setObjectName("pwsCopies");m_copies->setRange(1,999);m_copies->setFixedWidth(82);m_copies->setFixedHeight(36);copiesRow->addWidget(m_copies);copiesRow->addStretch();
    copiesBlock->addLayout(copiesRow);copiesBlock->addStretch();m_commandRow->addLayout(copiesBlock,1);layout->addWidget(commandHost);
    auto heading=[&](const QString &text){auto *label=new QLabel(text,body);label->setObjectName("pwsWordHeading");layout->addWidget(label);};
    heading(tr("打印机"));m_selector=new PrinterSelector(body);layout->addWidget(m_selector);
    connect(m_selector,&PrinterSelector::driverPropertiesRequested,this,[this] {
        if(!printerReady()){QMessageBox::information(this,tr("打印机属性"),tr("请先选择就绪的打印机。"));return;}
        const auto st=settings();bool landscape=st.landscape;QString paper=st.paperName;int duplex=int(st.duplex),color=int(st.color),quality=int(st.quality);
        if(PrinterManager::showDriverDialog(st.printerName,st.landscape,quintptr(window()->winId()),&landscape,&paper,&duplex,&m_driverSettings,&color,&quality)) {
            m_applying=true;m_orientation->setCurrentIndex(landscape?1:0);int index=m_paper->findText(paper);if(index>=0)m_paper->setCurrentIndex(index);m_desiredDuplex=Duplex(duplex);m_desiredColor=ColorMode(color);m_quality->setCurrentIndex(quality);m_driverPrinter=st.printerName;syncCapabilityUi();m_applying=false;emitSettings();
        }
    });
    heading(tr("设置"));
    const auto tint=PwsTheme::iconColor();
    auto option=[&](const char *name,const QStringList &items,const QIcon &icon){auto *control=new PrintOptionBox(body);control->setObjectName(name);for(const auto &item:items)control->addItem(icon,item);return control;};
    auto *range=option("pwsRangeMode",{tr("打印所有页"),tr("打印当前页"),tr("自定义打印")},PwsTheme::PwsIcons::docPages(tint));m_rangeCombo=range;layout->addWidget(range);
    m_rangeMenu=new PrintOptionMenu(range);m_rangeMenu->setObjectName("pwsRangeMenu");m_rangeMenu->addSection(tr("文档"));
    auto *baseGroup=new QActionGroup(m_rangeMenu);baseGroup->setExclusive(true);
    for(int mode=0;mode<3;++mode){auto *action=m_rangeMenu->addAction(range->itemIcon(mode),range->itemText(mode));action->setCheckable(true);action->setData(mode);action->setProperty("rangeMode",mode);baseGroup->addAction(action);connect(action,&QAction::triggered,this,[this,mode]{m_rangeCombo->setCurrentIndex(mode);if(mode!=2){QSignalBlocker block(m_rangeEdit);m_rangeEdit->clear();}updateRangeUi();emitSettings();});if(mode==0){auto *selection=m_rangeMenu->addAction(tr("打印选定内容"));selection->setEnabled(false);selection->setToolTip(tr("此 PDF 打印入口不提供可编辑文档选区。"));}}
    m_rangeMenu->addSeparator();auto *subsetGroup=new QActionGroup(m_rangeMenu);subsetGroup->setExclusive(true);
    const QStringList subsets{tr("打印范围中的所有页"),tr("仅打印奇数页"),tr("仅打印偶数页")};const char *names[]={"pwsAllPageNumbers","pwsOnlyOddPages","pwsOnlyEvenPages"};
    for(int subset=0;subset<3;++subset){auto *action=m_rangeMenu->addAction(subsets[subset]);action->setObjectName(names[subset]);action->setCheckable(true);action->setProperty("pageSubset",subset);subsetGroup->addAction(action);connect(action,&QAction::triggered,this,[this,subset]{m_subset=PageSubset(subset);updateRangeUi();emitSettings();});}
    range->popup=[this,range]{m_rangeMenu->setMinimumWidth(range->width());m_rangeMenu->exec(range->mapToGlobal(QPoint(0,range->height())));};
    auto *pageRow=new QHBoxLayout;pageRow->setSpacing(6);pageRow->addWidget(new QLabel(tr("页码："),body));m_rangeEdit=new QLineEdit(body);m_rangeEdit->setObjectName("pwsRangeInput");m_rangeEdit->setPlaceholderText(tr("例如：1,3-5"));pageRow->addWidget(m_rangeEdit,1);layout->addLayout(pageRow);
    m_rangeError=new QLabel(body);m_rangeError->setObjectName("pwsLinkError");m_rangeError->setWordWrap(true);layout->addWidget(m_rangeError);
    m_duplex=option("pwsDuplex",{tr("单面打印"),tr("双面打印"),tr("双面打印"),tr("手动双面打印")},PwsTheme::PwsIcons::duplexMode(tint));
    static_cast<PrintOptionBox *>(m_duplex)->describe(0,tr("仅在纸张一面打印"));static_cast<PrintOptionBox *>(m_duplex)->describe(1,tr("翻转长边上的页面"));static_cast<PrintOptionBox *>(m_duplex)->describe(2,tr("翻转短边上的页面"));static_cast<PrintOptionBox *>(m_duplex)->describe(3,tr("按提示重新放入纸张"));layout->addWidget(m_duplex);
    m_collate=option("pwsCollation",{tr("逐份打印"),tr("不逐份打印")},PwsTheme::PwsIcons::copies(tint));static_cast<PrintOptionBox *>(m_collate)->describe(0,tr("1,2,3　1,2,3　1,2,3"));static_cast<PrintOptionBox *>(m_collate)->describe(1,tr("1,1,1　2,2,2　3,3,3"));layout->addWidget(m_collate);
    m_orientation=option("pwsOrientation",{tr("纵向"),tr("横向")},PwsTheme::PwsIcons::paperOrient(tint));layout->addWidget(m_orientation);
    m_paper=option("pwsPaper",{tr("A4")},PwsTheme::PwsIcons::paperOrient(tint));m_paper->setItemData(0,QSizeF(210,297));static_cast<PrintOptionBox *>(m_paper)->describe(0,tr("21 厘米 × 29.7 厘米"));layout->addWidget(m_paper);
    m_margin=option("pwsMargins",{tr("普通页边距"),tr("窄页边距"),tr("原始 PDF 页边距"),tr("自定义页边距")},PwsTheme::PwsIcons::pageLayout(tint));m_margin->setCurrentIndex(2);
    static_cast<PrintOptionBox *>(m_margin)->describe(0,tr("上、下、左、右：2.54 厘米"));static_cast<PrintOptionBox *>(m_margin)->describe(1,tr("上、下、左、右：1.27 厘米"));static_cast<PrintOptionBox *>(m_margin)->describe(2,tr("不额外增加页边距"));static_cast<PrintOptionBox *>(m_margin)->describe(3,tr("使用“页面设置”调整边距"));layout->addWidget(m_margin);
    auto *nup=option("pwsPagesPerSheet",{tr("每版打印 1 页"),tr("每版打印 2 页"),tr("每版打印 4 页"),tr("每版打印 6 页"),tr("每版打印 9 页"),tr("每版打印 16 页")},PwsTheme::PwsIcons::pageLayout(tint));m_nup=nup;layout->addWidget(nup);
    auto *setup=new QPushButton(tr("页面设置"),body);setup->setObjectName("pwsWordLink");layout->addWidget(setup,0,Qt::AlignRight);connect(setup,&QPushButton::clicked,this,&PrintSettingsPanel::openMarginsDialog);
    auto *extra=new QPushButton(tr("更多打印选项…"),body);extra->setObjectName("pwsWordLink");layout->addWidget(extra,0,Qt::AlignRight);connect(extra,&QPushButton::clicked,this,&PrintSettingsPanel::openOptions);layout->addStretch();
    m_optionsDialog=new QDialog(this);m_optionsDialog->setWindowTitle(tr("打印选项"));m_optionsDialog->setMinimumWidth(410);m_optionsLayout=new QVBoxLayout(m_optionsDialog);
    auto controls=new QFormLayout;
    m_color=new PrintComboBox(m_optionsDialog);m_color->setObjectName("pwsColor");m_color->addItems({tr("彩色"),tr("黑白")});controls->addRow(tr("颜色："),m_color);
    m_quality=new PrintComboBox(m_optionsDialog);m_quality->setObjectName("pwsQuality");m_quality->addItems({tr("草稿"),tr("标准"),tr("高质量")});m_quality->setCurrentIndex(1);controls->addRow(tr("打印质量："),m_quality);
    m_scale=new PrintComboBox(m_optionsDialog);m_scale->setObjectName("pwsScale");m_scale->addItems({tr("实际大小（100%）"),tr("缩放至纸张，完整显示"),tr("仅缩小过大页面"),tr("自定义缩放")});m_scale->setCurrentIndex(1);controls->addRow(tr("页面缩放："),m_scale);
    m_scaleEdit=new QSpinBox(m_optionsDialog);m_scaleEdit->setRange(25,400);m_scaleEdit->setValue(100);m_scaleEdit->setSuffix(tr("%"));m_scaleEdit->setEnabled(false);controls->addRow(tr("缩放比例："),m_scaleEdit);m_optionsLayout->addLayout(controls);
    m_reverse=new QCheckBox(tr("逆序打印页面"),m_optionsDialog);m_optionsLayout->addWidget(m_reverse);
    m_center=new QCheckBox(tr("内容在纸张上居中"),m_optionsDialog);m_center->setChecked(true);m_optionsLayout->addWidget(m_center);
    m_autoRotate=new QCheckBox(tr("自动旋转内容以适应纸张"),m_optionsDialog);m_autoRotate->setChecked(true);m_optionsLayout->addWidget(m_autoRotate);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,m_optionsDialog);m_optionsLayout->addWidget(buttons);connect(buttons,&QDialogButtonBox::accepted,m_optionsDialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,m_optionsDialog,&QDialog::reject);
    auto *nupMenu=new PrintOptionMenu(nup);nupMenu->setObjectName("pwsNupMenu");auto *nupGroup=new QActionGroup(nupMenu);nupGroup->setExclusive(true);
    for(int i=0;i<6;++i){auto *action=nupMenu->addAction(nup->itemText(i));action->setCheckable(true);nupGroup->addAction(action);connect(action,&QAction::triggered,this,[this,i]{m_nup->setCurrentIndex(i);});}
    auto *scaling=nupMenu->addMenu(tr("页面缩放"));auto *scaleGroup=new QActionGroup(scaling);scaleGroup->setExclusive(true);
    for(int i=0;i<4;++i){auto *action=scaling->addAction(m_scale->itemText(i));action->setCheckable(true);scaleGroup->addAction(action);connect(action,&QAction::triggered,this,[this,i]{m_scale->setCurrentIndex(i);if(i==3)openOptions();});}
    nup->popup=[this,nup,nupMenu,nupGroup,scaleGroup]{for(int i=0;i<nupGroup->actions().size();++i)nupGroup->actions()[i]->setChecked(i==m_nup->currentIndex());for(int i=0;i<scaleGroup->actions().size();++i)scaleGroup->actions()[i]->setChecked(i==m_scale->currentIndex());nupMenu->setMinimumWidth(nup->width());nupMenu->exec(nup->mapToGlobal(QPoint(0,nup->height())));};
    m_changeTimer=new QTimer(this);m_changeTimer->setSingleShot(true);m_changeTimer->setInterval(0);connect(m_changeTimer,&QTimer::timeout,this,[this]{emit settingsChanged(settings());});
    for(auto *control:{m_rangeCombo,m_orientation,m_paper,m_quality,m_nup,m_collate})connect(control,&QComboBox::currentIndexChanged,this,[this]{updateRangeUi();emitSettings();});
    connect(m_rangeEdit,&QLineEdit::textChanged,this,[this](const QString &text){if(!m_applying){if(!text.trimmed().isEmpty())m_rangeCombo->setCurrentIndex(2);else if(m_rangeCombo->currentIndex()==2)m_rangeCombo->setCurrentIndex(0);}updateRangeUi();emitSettings();});
    connect(m_duplex,&QComboBox::currentIndexChanged,this,[this](int i){m_desiredDuplex=Duplex(i);emitSettings();});connect(m_color,&QComboBox::currentIndexChanged,this,[this](int i){m_desiredColor=ColorMode(i);emitSettings();});
    connect(m_copies,&QSpinBox::valueChanged,this,[this]{emitSettings();});
    for(auto *control:{m_reverse,m_center,m_autoRotate})connect(control,&QCheckBox::toggled,this,[this]{emitSettings();});
    connect(m_scale,&QComboBox::currentIndexChanged,this,[this](int i){m_scaleEdit->setEnabled(i==3);static_cast<PrintOptionBox *>(m_nup)->describe(m_nup->currentIndex(),m_scale->currentText());emitSettings();});connect(m_scaleEdit,&QSpinBox::valueChanged,this,[this]{emitSettings();});
    connect(m_margin,&QComboBox::currentIndexChanged,this,[this]{emitSettings();});
    connect(m_selector,&PrinterSelector::printerChanged,this,[this]{syncCapabilityUi();emitSettings();});connect(m_selector,&PrinterSelector::capabilitiesChanged,this,[this]{refreshPapers();syncCapabilityUi();emitSettings();});
    connect(m_selector,&PrinterSelector::manageDevicesRequested,this,&PrintSettingsPanel::manageDevicesRequested);connect(m_selector,&PrinterSelector::refreshRequested,this,&PrintSettingsPanel::refreshPrintersRequested);
    updateRangeUi();syncCapabilityUi();
}
void PrintSettingsPanel::setPrintButton(QPushButton *button){m_commandRow->insertWidget(0,button,0,Qt::AlignTop);}
void PrintSettingsPanel::setExportButton(QPushButton *button){button->setObjectName("pwsWordLink");m_bodyLayout->insertWidget(m_bodyLayout->count()-1,button,0,Qt::AlignRight);}
void PrintSettingsPanel::setPresetWidget(QWidget *widget){m_optionsLayout->insertWidget(0,new QLabel(tr("打印预设"),m_optionsDialog));m_optionsLayout->insertWidget(1,widget);}
void PrintSettingsPanel::fitContents(){m_scale->setCurrentIndex(int(ScaleMode::FitPrintable));}
void PrintSettingsPanel::openOptions(){const auto before=settings();m_applying=true;const bool accepted=m_optionsDialog->exec()==QDialog::Accepted;m_applying=false;if(!accepted)applySettings(before);else emitSettings();}
void PrintSettingsPanel::updateRangeUi() {
    if(!m_rangeEdit || !m_rangeError)return;
    auto *box=static_cast<PrintOptionBox *>(m_rangeCombo);
    QString text=m_rangeCombo->currentIndex()==0?tr("整个文档"):m_rangeCombo->currentIndex()==1?tr("预览中的第 %1 页").arg(m_currentPage+1):tr("输入指定页码或范围");
    if(m_subset==PageSubset::Odd)text+=tr(" · 仅奇数页");else if(m_subset==PageSubset::Even)text+=tr(" · 仅偶数页");box->describe(m_rangeCombo->currentIndex(),text);
    for(auto *action:m_rangeMenu->actions()){if(action->property("rangeMode").isValid())action->setChecked(action->property("rangeMode").toInt()==m_rangeCombo->currentIndex());if(action->property("pageSubset").isValid())action->setChecked(action->property("pageSubset").toInt()==int(m_subset));}
    const auto plan=makePrintPlan(settings(),m_pageCount);const bool invalid=m_pageCount>0 && !plan.error.isEmpty();m_rangeError->setText(invalid?plan.error:QString());m_rangeError->setVisible(invalid);
}
void PrintSettingsPanel::refreshPapers() {
    const QString keep=m_paper->currentText();QSignalBlocker block(m_paper);m_paper->clear();const auto &info=m_selector->info();auto *box=static_cast<PrintOptionBox *>(m_paper);
    for(const auto &name:info.paperNames){const auto mm=info.paperSizesMm.value(name,QSizeF(210,297));int i=m_paper->count();m_paper->addItem(PwsTheme::PwsIcons::paperOrient(PwsTheme::iconColor()),name,mm);box->describe(i,tr("%1 × %2 毫米").arg(mm.width(),0,'f',1).arg(mm.height(),0,'f',1));}
    if(!m_paper->count()){m_paper->addItem(tr("A4"),QSizeF(210,297));box->describe(0,tr("210 × 297 毫米 · 导出默认"));}
    int index=m_paper->findText(keep);if(index<0)index=m_paper->findText(info.defaultPaper);m_paper->setCurrentIndex(qMax(0,index));
}
void PrintSettingsPanel::syncCapabilityUi(){const auto &info=m_selector->info();bool duplex=m_selector->ready() && info.duplexCapable;auto *model=qobject_cast<QStandardItemModel *>(m_duplex->model());for(int i:{1,2})if(model && model->item(i))model->item(i)->setEnabled(duplex);{QSignalBlocker block(m_duplex);int desired=int(m_desiredDuplex);m_duplex->setCurrentIndex(!duplex && (desired==1 || desired==2)?0:desired);}bool color=!m_selector->ready() || info.colorCapable;auto *colors=qobject_cast<QStandardItemModel *>(m_color->model());if(colors && colors->item(0))colors->item(0)->setEnabled(color);{QSignalBlocker block(m_color);m_color->setCurrentIndex(color?int(m_desiredColor):1);}}
bool PrintSettingsPanel::printerReady() const{return m_selector->ready();}
void PrintSettingsPanel::refreshPrinters(){m_selector->refresh();}
QString PrintSettingsPanel::defaultPaper() const{return settings().paperName;}
void PrintSettingsPanel::setDocumentInfo(const QString &title,int pages,int page){m_title=title;m_pageCount=pages;m_currentPage=page;updateRangeUi();}
PrintSettings PrintSettingsPanel::settings() const {
    PrintSettings st;st.printerName=m_selector->currentPrinter();if(st.printerName==m_driverPrinter)st.driverSettings=m_driverSettings;st.rangeMode=RangeMode(m_rangeCombo->currentIndex());st.pageSubset=m_subset;st.currentPage=m_currentPage;st.customRange=m_rangeEdit->text();st.copies=m_copies->value();st.collate=m_collate->currentIndex()==0;
    st.paperName=m_selector->info().paperNames.contains(m_paper->currentText())?m_paper->currentText():QString();st.paperSizeMm=m_paper->currentData().toSizeF();st.landscape=m_orientation->currentIndex()==1;st.duplex=Duplex(m_duplex->currentIndex());st.color=ColorMode(m_color->currentIndex());st.quality=Quality(m_quality->currentIndex());st.scaleMode=ScaleMode(m_scale->currentIndex());st.customScalePercent=m_scaleEdit->value();const int nups[]={1,2,4,6,9,16};st.pagesPerSheet=nups[m_nup->currentIndex()];st.marginPreset=MarginPreset(m_margin->currentIndex());st.customMargins=m_customMargins;st.autoCenter=m_center->isChecked();st.autoRotate=m_autoRotate->isChecked();st.reverseOrder=m_reverse->isChecked();st.docTitle=m_title;return st;
}
void PrintSettingsPanel::applySettings(const PrintSettings &st) {
    m_applying=true;m_subset=st.pageSubset;int mode=int(st.rangeMode);if(st.rangeMode==RangeMode::Odd){mode=0;m_subset=PageSubset::Odd;}else if(st.rangeMode==RangeMode::Even){mode=0;m_subset=PageSubset::Even;}m_rangeCombo->setCurrentIndex(mode);m_rangeEdit->setText(st.customRange);m_copies->setValue(st.copies);m_collate->setCurrentIndex(st.collate?0:1);int paper=m_paper->findText(st.paperName);if(paper>=0)m_paper->setCurrentIndex(paper);m_orientation->setCurrentIndex(st.landscape?1:0);m_desiredDuplex=st.duplex;m_desiredColor=st.color;m_quality->setCurrentIndex(int(st.quality));m_scale->setCurrentIndex(int(st.scaleMode));m_scaleEdit->setValue(st.customScalePercent);const int nups[]={1,2,4,6,9,16};int index=0;for(int i=0;i<6;++i)if(nups[i]==st.pagesPerSheet)index=i;m_nup->setCurrentIndex(index);m_customMargins=st.customMargins;m_margin->setCurrentIndex(int(st.marginPreset));m_reverse->setChecked(st.reverseOrder);m_center->setChecked(st.autoCenter);m_autoRotate->setChecked(st.autoRotate);syncCapabilityUi();updateRangeUi();m_applying=false;emitSettings();
}
void PrintSettingsPanel::emitSettings(){if(!m_applying)m_changeTimer->start();}
void PrintSettingsPanel::openMarginsDialog(){QDialog dialog(window());dialog.setWindowTitle(tr("页面设置"));auto *form=new QFormLayout(&dialog);auto add=[&](const QString &name,double value){auto *spin=new QDoubleSpinBox(&dialog);spin->setRange(0,100);spin->setDecimals(1);spin->setSuffix(tr(" 毫米"));spin->setValue(value);form->addRow(name,spin);return spin;};auto *top=add(tr("上边距"),m_customMargins.top),*bottom=add(tr("下边距"),m_customMargins.bottom),*left=add(tr("左边距"),m_customMargins.left),*right=add(tr("右边距"),m_customMargins.right);auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);form->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);if(dialog.exec()==QDialog::Accepted){m_customMargins={top->value(),bottom->value(),left->value(),right->value()};m_margin->setCurrentIndex(3);emitSettings();}}
}
