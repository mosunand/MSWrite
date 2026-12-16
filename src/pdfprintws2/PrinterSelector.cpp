#include "PrinterSelector.h"
#include "PrintOptionBox.h"
#include "ThemeManager.h"
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFutureWatcher>
#include <QSignalBlocker>
#include <QStyle>
#include <QtConcurrent/QtConcurrent>

namespace Pws {
PrinterSelector::PrinterSelector(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(9);

    m_combo = new PrintOptionBox(this);
    m_combo->setObjectName("pwsPrinterCombo");
    m_combo->setPlaceholderText(tr("正在查找打印机…"));
    m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_combo->setMinimumContentsLength(8);
    m_combo->setMinimumWidth(0);
    m_combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    root->addWidget(m_combo);

    m_statusLabel = new QLabel(tr("正在查找打印机…"), this);
    m_statusLabel->setObjectName("pwsPrintStatus");
    m_statusLabel->setWordWrap(true);
    m_statusLabel->hide();

    auto *actions = new QHBoxLayout;
    actions->setSpacing(12);
    m_refreshBtn = new QPushButton(tr("刷新"), this);
    m_refreshBtn->setObjectName("pwsTextButton");
    actions->addWidget(m_refreshBtn);
    auto *manage = new QPushButton(tr("管理打印机"), this);
    manage->setObjectName("pwsTextButton");
    manage->hide();
    actions->addStretch();
    auto *properties = new QPushButton(tr("打印机属性"), this);
    properties->setObjectName("pwsWordLink");
    actions->addWidget(properties);
    root->addLayout(actions);

    connect(properties, &QPushButton::clicked, this, &PrinterSelector::driverPropertiesRequested);
    connect(m_combo, &QComboBox::currentIndexChanged, this, [this] { requestCapabilities(); });
    connect(m_refreshBtn, &QPushButton::clicked, this, &PrinterSelector::refreshRequested);
    connect(manage, &QPushButton::clicked, this, &PrinterSelector::manageDevicesRequested);
}

QString PrinterSelector::currentPrinter() const
{
    // 空列表时 Qt6 的 currentText() 返回 placeholderText("未找到打印机…"),
    // 会把占位文案当成打印机名流进 settings();返回空串让 ready() 把门
    if (m_combo->count() == 0)
        return QString();
    return m_combo->currentText();
}

void PrinterSelector::setPrinterList(const QStringList &names, const QString &current)
{
    // A generation belongs to one complete list snapshot. Old driver replies
    // must not update a new list merely because it contains the same row index.
    ++m_generation;
    ++m_enumerationVersion;
    m_refreshing = false;
    m_refreshBtn->setEnabled(true);
    m_queries.clear();
    m_queryQueue = names;
    m_queryQueue.removeDuplicates();
    m_cache.clear();

    {
        QSignalBlocker block(m_combo);
        m_combo->clear();
        m_combo->addItems(m_queryQueue);
        for (int i = 0; i < m_combo->count(); ++i) {
            const QString name = m_combo->itemText(i);
            m_combo->setItemIcon(i, PwsTheme::PwsIcons::printer(PwsTheme::iconColor()));
            m_combo->setItemData(i, tr("正在读取状态…"), Qt::UserRole + 1);
            m_combo->setItemData(i, name, Qt::ToolTipRole);
        }
        const int index = m_combo->findText(current);
        m_combo->setCurrentIndex(index >= 0 ? index : m_combo->count() ? 0 : -1);
    }

    m_combo->setEnabled(m_combo->count() > 0);
    if (m_combo->count() == 0) {
        setNoPrintersState();
        return;
    }

    requestCapabilities();
    queryQueuedPrinters();
}

void PrinterSelector::refresh()
{
    if (m_refreshing)
        return;

    m_refreshing = true;
    m_ready = false;
    m_info = PrinterInfo();
    ++m_generation;
    m_queries.clear();
    m_queryQueue.clear();
    m_cache.clear();
    const auto enumeration = ++m_enumerationVersion;
    m_refreshBtn->setEnabled(false);
    m_statusLabel->setText(tr("正在查找打印机…"));
    for (int i = 0; i < m_combo->count(); ++i)
        m_combo->setItemData(i, tr("正在读取状态…"), Qt::UserRole + 1);
    emit printerChanged(currentPrinter());

    auto *watcher = new QFutureWatcher<QPair<QStringList, QString>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, enumeration] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (enumeration != m_enumerationVersion)
            return;
        // A selection made while discovery runs wins over the earlier choice.
        const QString selected = currentPrinter();
        setPrinterList(result.first, selected.isEmpty() ? result.second : selected);
    });
    watcher->setFuture(QtConcurrent::run([] {
        return qMakePair(PrinterManager::printerNames(), PrinterManager::defaultPrinterName());
    }));
}

void PrinterSelector::requestCapabilities()
{
    const QString name = currentPrinter();
    m_ready = false;
    m_info = PrinterInfo();
    emit printerChanged(name);
    if (name.isEmpty()) {
        setNoPrintersState();
        return;
    }

    m_combo->setToolTip(name);
    if (m_refreshing)
        return;
    if (m_cache.contains(name)) {
        applyInfo(m_cache.value(name));
        return;
    }

    m_statusLabel->setText(tr("正在读取状态…"));
    m_combo->setItemData(m_combo->currentIndex(), tr("正在读取状态…"), Qt::UserRole + 1);
    m_combo->update();
    // A newly selected printer does not wait behind unrelated background rows.
    m_queryQueue.removeAll(name);
    queryPrinter(name);
    queryQueuedPrinters();
}

void PrinterSelector::queryPrinter(const QString &name)
{
    if (m_refreshing || name.isEmpty() || m_combo->findText(name) < 0
        || m_cache.contains(name) || m_queries.contains(name))
        return;

    const auto generation = m_generation;
    m_queries.insert(name);
    auto *watcher = new QFutureWatcher<PrinterInfo>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, name, generation] {
        auto info = watcher->result();
        watcher->deleteLater();
        if (generation != m_generation || m_combo->findText(name) < 0)
            return;

        m_queries.remove(name);
        info.name = name;
        if (info.statusText.isEmpty())
            info.statusText = tr("状态未知");
        m_cache.insert(name, info);
        updatePrinterRow(info);
        if (!m_refreshing && currentPrinter() == name)
            applyInfo(info);
        queryQueuedPrinters();
    });
    watcher->setFuture(QtConcurrent::run([name] { return PrinterManager::query(name); }));
}

void PrinterSelector::queryQueuedPrinters()
{
    // Keep routine status loading bounded; the rest of the application's
    // background work should not wait for many network printer drivers.
    while (!m_refreshing && m_queries.size() < 2 && !m_queryQueue.isEmpty()) {
        const QString name = m_queryQueue.takeFirst();
        queryPrinter(name);
    }
}

void PrinterSelector::updatePrinterRow(const PrinterInfo &info)
{
    const int index = m_combo->findText(info.name);
    if (index < 0)
        return;
    m_combo->setItemData(index, info.statusText, Qt::UserRole + 1);
    m_combo->setItemData(index, info.name + QLatin1Char('\n') + info.statusText, Qt::ToolTipRole);
    m_combo->update();
}

void PrinterSelector::applyInfo(const PrinterInfo &info)
{
    if (info.name != currentPrinter())
        return;
    m_info = info;
    m_ready = info.valid;
    updatePrinterRow(info);
    m_statusLabel->setText(info.statusText);
    m_statusLabel->setProperty("warning", info.statusText != tr("就绪") && info.statusText != tr("状态未知"));
    m_statusLabel->style()->unpolish(m_statusLabel);
    m_statusLabel->style()->polish(m_statusLabel);
    m_combo->setToolTip(info.name + QLatin1Char('\n') + info.statusText);
    emit capabilitiesChanged();
}

void PrinterSelector::setNoPrintersState()
{
    ++m_generation;
    ++m_enumerationVersion;
    m_queries.clear();
    m_queryQueue.clear();
    m_cache.clear();
    m_ready = false;
    m_refreshing = false;
    m_info = PrinterInfo();
    m_refreshBtn->setEnabled(true);
    {
        QSignalBlocker block(m_combo);
        m_combo->clear();
    }
    m_combo->setEnabled(false);
    m_combo->setPlaceholderText(tr("未找到打印机"));
    m_combo->setToolTip(tr("未找到打印机，仍可导出 PDF。"));
    m_statusLabel->setText(tr("未找到打印机，仍可导出 PDF。"));
    emit capabilitiesChanged();
}
}
