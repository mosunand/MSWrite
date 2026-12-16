#pragma once
#include <QWidget>
#include <QHash>
#include <QSet>
#include "PrinterManager.h"

class QComboBox;
class QLabel;
class QPushButton;

namespace Pws {
class PrinterSelector : public QWidget {
    Q_OBJECT
public:
    explicit PrinterSelector(QWidget *parent = nullptr);
    QString currentPrinter() const;
    const PrinterInfo &info() const { return m_info; }
    bool ready() const { return m_ready; }
    void setPrinterList(const QStringList &names, const QString &current);
    void refresh();
    void setNoPrintersState();
signals:
    void printerChanged(const QString &name);
    void capabilitiesChanged();
    void manageDevicesRequested();
    void driverPropertiesRequested();
    void refreshRequested();
private:
    void requestCapabilities();
    void queryPrinter(const QString &name);
    void queryQueuedPrinters();
    void updatePrinterRow(const PrinterInfo &info);
    void applyInfo(const PrinterInfo &info);

    QComboBox *m_combo = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    PrinterInfo m_info;
    QHash<QString, PrinterInfo> m_cache;
    QSet<QString> m_queries;
    QStringList m_queryQueue;
    quint64 m_generation = 0;
    quint64 m_enumerationVersion = 0;
    bool m_ready = false;
    bool m_refreshing = false;
};
}
