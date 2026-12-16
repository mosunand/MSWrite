#pragma once
// PrintSettings.h — 打印参数的唯一数据源(struct)。
// UI 面板只读取/写入此结构;布局引擎与打印控制器只消费此结构。
// 禁止控件直接修改打印机对象。

#include <QString>
#include <QSizeF>
#include <QByteArray>

namespace Pws {

enum class RangeMode { All, Current, Custom, Odd, Even };
enum class PageSubset { All, Odd, Even };

enum class Duplex { Simplex, LongEdge, ShortEdge, Manual };
enum class ColorMode { Color, Grayscale };
enum class Quality { Draft, Standard, High };
enum class ScaleMode { Actual, FitPrintable, ShrinkLarge, Custom };
enum class MarginPreset { Normal, Narrow, None, Custom };

struct MarginsMm {
    double top = 25.4, bottom = 25.4, left = 25.4, right = 25.4;
};

struct PrintSettings {
    // 设备
    QString printerName;
    QByteArray driverSettings;
    // 范围
    RangeMode rangeMode = RangeMode::All;
    int currentPage = 0;          // 0-based(范围模式=当前页)
    QString customRange;           // "1,3,5-8"(1-based)
    PageSubset pageSubset = PageSubset::All; // One value makes conflicting parity impossible.
    // 份数
    int copies = 1;                // 1–999
    bool collate = true;           // 逐份打印
    // 纸张与方向
    QString paperName;             // 空 = 驱动默认
    QSizeF paperSizeMm{210, 297};
    bool landscape = false;
    // 打印方式
    Duplex duplex = Duplex::Simplex;
    ColorMode color = ColorMode::Color;
    Quality quality = Quality::Standard;
    // 页面布局
    ScaleMode scaleMode = ScaleMode::FitPrintable;
    int customScalePercent = 100;  // 25–400
    int pagesPerSheet = 1;         // 1/2/4/6/9/16
    MarginPreset marginPreset = MarginPreset::None;
    MarginsMm customMargins;
    bool autoCenter = true;        // 页面在可打印区域内居中
    bool autoRotate = true;        // 横向页面自动旋转到纵向纸
    bool reverseOrder = false;     // 反向页面顺序
    // 元信息
    QString docTitle;              // 队列中显示的作业名
    QString outputFile;            // 非空 = 打印到文件(Print to PDF 路径)
};

// 摘要文本:"12 页 PDF · A4 · 双面 · 1 份 · 预计 6 张纸"(张数为预计值)
QString summaryText(const PrintSettings &st, int totalPages, int plannedSheets,
                    const QString &paperName);

} // namespace Pws
