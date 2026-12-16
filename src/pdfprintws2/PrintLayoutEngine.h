#pragma once
// PrintLayoutEngine.h — 纯打印布局计算:页码解析、纸张映射、N-up 排布。
// 只做数学与数据变换,不依赖 UI,不做渲染,不出打印机调用。

#include <QString>
#include "PrintSettings.h"
#include <QSizeF>
#include <vector>

namespace Pws {

struct SheetPlan {
    struct Sheet {
        std::vector<int> pages;    // 正面页(0-based,按打印顺序)
        std::vector<int> backPages; // 背面页(仅双面时非空)
        bool hasBack = false;
    };
    std::vector<Sheet> sheets;
    int totalSheets = 0;
};

// 页码范围解析(1-based "1,3,5-8" → 0-based 升序去重;非法 token 忽略)
std::vector<int> parsePageRange(const QString &range, int pageCount);

// 按设置生成最终页序列(0-based)。rangeMode/奇偶叠加在此统一处理。
std::vector<int> resolvePageSequence(int rangeMode, int currentPage,
                                     const QString &customRange,
                                     bool oddOnly, bool evenOnly,
                                     bool reverseOrder, int pageCount);

// 纸张排布计划:每张纸上放哪些页(考虑 N-up 与双面正反面映射)
SheetPlan buildSheetPlan(const std::vector<int> &pageSequence,
                         int pagesPerSheet, int duplexMode, bool reverseOrder);

struct PrintPlan {
    std::vector<int> pages;
    SheetPlan sheets;
    QString error;
    bool valid() const { return error.isEmpty() && !pages.empty(); }
};
// Preview, PDF export and physical printing all consume this validated plan.
PrintPlan makePrintPlan(const PrintSettings &settings, int pageCount);

// Physical faces, including blank backs that keep multiple copies on separate sheets.
std::vector<std::vector<int>> buildPrintFaceSequence(const SheetPlan &plan, int copies, bool collate, bool duplex);

// 预计张数
int plannedSheetCount(int selectedPageCount, int pagesPerSheet);

} // namespace Pws
