#pragma once
#include <QWidget>
#include "PrintSettings.h"
class QComboBox;class QSpinBox;class QLineEdit;class QLabel;class QCheckBox;class QPushButton;class QTimer;class QHBoxLayout;class QVBoxLayout;class QDialog;class QMenu;
namespace Pws {
class PrinterSelector;
class PrintSettingsPanel : public QWidget {
    Q_OBJECT
public:
    explicit PrintSettingsPanel(QWidget *parent=nullptr);
    PrintSettings settings() const;
    QString defaultPaper() const;
    bool printerReady() const;
    void applySettings(const PrintSettings &settings);
    void refreshPrinters();
    void setDocumentInfo(const QString &title,int pages,int currentPage);
    void setPrintButton(QPushButton *button);
    void setExportButton(QPushButton *button);
    void setPresetWidget(QWidget *widget);
    void fitContents();
signals:
    void settingsChanged(const Pws::PrintSettings &settings);
    void manageDevicesRequested();
    void refreshPrintersRequested();
private:
    void emitSettings();void openMarginsDialog();void refreshPapers();void syncCapabilityUi();void updateRangeUi();void openOptions();
    PrinterSelector *m_selector=nullptr;
    QComboBox *m_rangeCombo=nullptr,*m_paper=nullptr,*m_orientation=nullptr,*m_duplex=nullptr,*m_color=nullptr,*m_quality=nullptr,*m_scale=nullptr,*m_nup=nullptr,*m_margin=nullptr,*m_collate=nullptr;
    QSpinBox *m_copies=nullptr,*m_scaleEdit=nullptr;
    QLineEdit *m_rangeEdit=nullptr;
    QLabel *m_rangeError=nullptr;
    QCheckBox *m_reverse=nullptr,*m_center=nullptr,*m_autoRotate=nullptr;
    QTimer *m_changeTimer=nullptr;
    QHBoxLayout *m_commandRow=nullptr;
    QVBoxLayout *m_optionsLayout=nullptr;
    QDialog *m_optionsDialog=nullptr;
    QMenu *m_rangeMenu=nullptr;
    QVBoxLayout *m_bodyLayout=nullptr;
    PageSubset m_subset=PageSubset::All;
    MarginsMm m_customMargins;
    Duplex m_desiredDuplex=Duplex::Simplex;
    ColorMode m_desiredColor=ColorMode::Color;
    QByteArray m_driverSettings;
    QString m_driverPrinter;
    QString m_title;
    int m_pageCount=0,m_currentPage=0;
    bool m_applying=false;
};
}
