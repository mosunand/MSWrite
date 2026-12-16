#pragma once
// PrintPresetWidget.h — 打印预设:预置方案 + QSettings 自定义保存/加载。
// 与设备能力相关的项在切换打印机后由 SettingsPanel 重新校验。

#include <QComboBox>
#include <QWidget>

#include "PrintSettings.h"

namespace Pws {

class PrintPresetWidget : public QWidget {
    Q_OBJECT
public:
    explicit PrintPresetWidget(QWidget *parent = nullptr);

    void loadFromSettings();                       // QSettings 读回自定义预设
    PrintSettings currentPreset() const;           // 当前选中预设的参数快照

signals:
    void presetSelected(const Pws::PrintSettings &st);

private slots:
    void onPresetActivated(int index);

private:
    void rebuildItems(const QString &keep);
    void saveCustomToSettings();

    QComboBox *m_combo = nullptr;
};

} // namespace Pws
