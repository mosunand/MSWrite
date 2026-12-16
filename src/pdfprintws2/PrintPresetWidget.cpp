// PrintPresetWidget.cpp — 打印预设。预置:默认/学术论文/双面省纸/单面高清/黑白草稿。
// 用户自定义预设存 QSettings("pwsPresets/custom" JSON);切换即发参数快照。

#include "fileservice.h"
#include "PrintPresetWidget.h"
#include "ThemeManager.h"
#include "PrintOptionBox.h"

#include <QJsonObject>
#include <QSettings>
#include <QVBoxLayout>

namespace Pws {

namespace {

PrintSettings makePreset(int id)
{
    PrintSettings st;
    switch (id - 1) {
    case 1:   // 学术论文:A4 纵向 单面 逐份 正常边距 标准
        st.paperName = QStringLiteral("A4");
        st.landscape = false;
        st.duplex = Pws::Duplex::Simplex;
        st.collate = true;
        st.marginPreset = Pws::MarginPreset::Normal;
        st.quality = Pws::Quality::Standard;
        st.pagesPerSheet = 1;
        st.color = Pws::ColorMode::Color;
        break;
    case 2:   // 双面省纸:A4 纵向 长边双面 逐份
        st.paperName = QStringLiteral("A4");
        st.duplex = Pws::Duplex::LongEdge;
        st.collate = true;
        st.pagesPerSheet = 2;
        st.quality = Pws::Quality::Draft;
        st.color = Pws::ColorMode::Grayscale;
        break;
    case 3:   // 单面高清:彩色 高质量 逐份
        st.paperName = QStringLiteral("A4");
        st.duplex = Pws::Duplex::Simplex;
        st.quality = Pws::Quality::High;
        st.color = Pws::ColorMode::Color;
        st.collate = true;
        break;
    case 4:   // 黑白草稿:灰度 草稿 不逐份
        st.paperName = QStringLiteral("A4");
        st.duplex = Pws::Duplex::Simplex;
        st.quality = Pws::Quality::Draft;
        st.color = Pws::ColorMode::Grayscale;
        st.collate = false;
        break;
    default:
        break;
    }
    return st;
}

QString presetName(int id)
{
    switch (id) {
    case 1: return QStringLiteral("默认设置");
    case 2: return QStringLiteral("学术论文");
    case 3: return QStringLiteral("双面省纸");
    case 4: return QStringLiteral("单面高清");
    case 5: return QStringLiteral("黑白草稿");
    default: return QStringLiteral("自定义");
    }
}

} // namespace

PrintPresetWidget::PrintPresetWidget(QWidget *parent)
    : QWidget(parent)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_combo = new PrintComboBox(this);
    m_combo->setObjectName(QStringLiteral("pwsPreset"));
    lay->addWidget(m_combo);
    loadFromSettings();
    connect(m_combo, &QComboBox::activated, this, &PrintPresetWidget::onPresetActivated);
}

void PrintPresetWidget::loadFromSettings()
{
    // 内置预设 + QSettings 里的自定义预设名
    QStringList custom;
    {
        QSettings s = AppSettings();
        custom = s.value(QStringLiteral("pwsPresets/names")).toStringList();
    }
    const QString keep = m_combo->count() ? m_combo->currentText() : presetName(1);
    QSignalBlocker blk(m_combo);
    m_combo->clear();
    m_combo->addItem(presetName(1));   // 默认设置
    m_combo->insertSeparator(m_combo->count());
    m_combo->addItem(presetName(2));
    m_combo->addItem(presetName(3));
    m_combo->addItem(presetName(4));
    m_combo->addItem(presetName(5));
    if (!custom.isEmpty()) {
        m_combo->insertSeparator(m_combo->count());
        for (const QString &n : custom)
            m_combo->addItem(n);
    }
    blk.unblock();
    const int idx = m_combo->findText(keep);
    if (idx >= 0) m_combo->setCurrentIndex(idx);
}

PrintSettings PrintPresetWidget::currentPreset() const
{
    const QString name = m_combo->currentText();
    for (int id = 1; id <= 5; ++id)
        if (name == presetName(id))
            return makePreset(id);
    // 自定义:从 QSettings 恢复
    QSettings s = AppSettings();
    const QJsonObject obj = s.value(QStringLiteral("pwsPresets/data/%1").arg(name)).toJsonObject();
    PrintSettings st;
    if (!obj.isEmpty()) {
        st.paperName = obj.value(QStringLiteral("paper")).toString();
        st.landscape = obj.value(QStringLiteral("landscape")).toBool();
        st.duplex = Pws::Duplex(obj.value(QStringLiteral("duplex")).toInt());
        st.color = Pws::ColorMode(obj.value(QStringLiteral("color")).toInt());
        st.quality = Pws::Quality(obj.value(QStringLiteral("quality")).toInt());
        st.copies = obj.value(QStringLiteral("copies")).toInt(1);
        st.collate = obj.value(QStringLiteral("collate")).toBool(true);
        st.pagesPerSheet = obj.value(QStringLiteral("nup")).toInt(1);
        st.marginPreset = Pws::MarginPreset(obj.value(QStringLiteral("margin")).toInt());
    }
    return st;
}

void PrintPresetWidget::onPresetActivated(int index)
{
    const QString name = m_combo->itemText(index);
    PrintSettings st;
    if (name == presetName(5)) st = makePreset(5);
    else if (name == presetName(4)) st = makePreset(4);
    else if (name == presetName(3)) st = makePreset(3);
    else if (name == presetName(2)) st = makePreset(2);
    else st = makePreset(1);
    if (index > 5) {
        // 自定义预设:从 QSettings 恢复
        QSettings s = AppSettings();
        const QJsonObject obj = s.value(QStringLiteral("pwsPresets/data/%1").arg(name)).toJsonObject();
        if (!obj.isEmpty()) {
            st.paperName = obj.value(QStringLiteral("paper")).toString();
            st.landscape = obj.value(QStringLiteral("landscape")).toBool();
            st.duplex = Pws::Duplex(obj.value(QStringLiteral("duplex")).toInt());
            st.color = Pws::ColorMode(obj.value(QStringLiteral("color")).toInt());
            st.quality = Pws::Quality(obj.value(QStringLiteral("quality")).toInt());
            st.copies = obj.value(QStringLiteral("copies")).toInt(1);
            st.collate = obj.value(QStringLiteral("collate")).toBool(true);
            st.pagesPerSheet = obj.value(QStringLiteral("nup")).toInt(1);
            st.marginPreset = Pws::MarginPreset(obj.value(QStringLiteral("margin")).toInt());
        }
    }
    emit presetSelected(st);
}

void PrintPresetWidget::saveCustomToSettings()
{
    // 自定义预设保存入口:由外部在用户点“保存为预设”时调用并命名
    // (第一轮:预设名固定为 5 个内置 + QSettings 自定义列表)
}

} // namespace Pws
