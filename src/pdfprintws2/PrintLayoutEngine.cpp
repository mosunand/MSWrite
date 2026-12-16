// PrintLayoutEngine.cpp — 纯布局计算实现。无 UI、无打印机调用。
// 纸张分组语义:
//   单面 — 第 k 组打印在第 k 张纸上;
//   双面 — 第 2k 组打印在第 k+1 张纸正面,第 2k+1 组打印在其背面,
//          纸张数 = ceil(组数 / 2),Sheet.backPages 携带背面页。

#include "PrintLayoutEngine.h"
#include <QStringList>
#include <QRegularExpression>

#include <algorithm>

namespace Pws {

std::vector<int> parsePageRange(const QString &range, int pageCount)
{
    std::vector<int> out;
    if (pageCount <= 0) return out;
    for (const QString &token : range.split(',', Qt::SkipEmptyParts)) {
        const QString t = token.trimmed();
        if (t.isEmpty()) continue;
        const int dash = t.indexOf('-');
        if (dash > 0) {
            bool okA = false, okB = false;
            const int a = t.left(dash).toInt(&okA);
            const int b = t.mid(dash + 1).toInt(&okB);
            if (!okA || !okB) continue;
            for (int p = qMax(1, a); p <= qMin(pageCount, b); ++p)
                out.push_back(p - 1);
        } else {
            bool ok = false;
            const int p = t.toInt(&ok);
            if (ok && p >= 1 && p <= pageCount) out.push_back(p - 1);
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<int> resolvePageSequence(int rangeMode, int currentPage,
                                     const QString &customRange,
                                     bool oddOnly, bool evenOnly,
                                     bool reverseOrder, int pageCount)
{
    oddOnly = oddOnly || rangeMode == int(RangeMode::Odd);
    evenOnly = evenOnly || rangeMode == int(RangeMode::Even);
    if (oddOnly && evenOnly) return {}; // Reject contradictory legacy input.
    // 0=全部 1=当前页 2=自定义 3=奇数 4=偶数
    std::vector<int> pages;
    switch (rangeMode) {
    case 1:
        if (currentPage >= 0 && currentPage < pageCount)
            pages.push_back(currentPage);
        break;
    case 2:
        pages = parsePageRange(customRange, pageCount);
        break;
    default:
        for (int p = 0; p < pageCount; ++p) pages.push_back(p);
        break;
    }
    // 奇/偶筛选(1-based 语义:奇数页 = 0-based 偶数索引)
    if (oddOnly || evenOnly) {
        std::vector<int> filtered;
        for (int p : pages) {
            if (oddOnly && p % 2 == 0) filtered.push_back(p);
            else if (evenOnly && p % 2 == 1) filtered.push_back(p);
        }
        pages.swap(filtered);
    }
    if (reverseOrder)
        std::reverse(pages.begin(), pages.end());
    return pages;
}

SheetPlan buildSheetPlan(const std::vector<int> &pageSequence,
                         int pagesPerSheet, int duplexMode, bool reverseOrder)
{
    const int per = qMax(1, pagesPerSheet);
    // 打印序列按每张纸的正面容量分组
    std::vector<std::vector<int>> groups;
    std::vector<int> g;
    auto ordered = pageSequence;
    if(reverseOrder)std::reverse(ordered.begin(),ordered.end());
    for (int p : ordered) {
        g.push_back(p);
        if ((int)g.size() == per) { groups.push_back(g); g.clear(); }
    }
    if (!g.empty()) groups.push_back(g);

    SheetPlan plan;
    if (duplexMode == 0) {                       // 单面:一组一张纸
        plan.sheets.reserve(groups.size());
        for (auto &grp : groups) {
            SheetPlan::Sheet s; s.pages = grp; s.hasBack = false;
            plan.sheets.push_back(s);
        }
    } else {                                     // 双面:正/背面交替落到同一张纸
        for (size_t i = 0; i < groups.size(); i += 2) {
            SheetPlan::Sheet s; s.pages = groups[i]; s.hasBack = false;
            if (i + 1 < groups.size()) {
                s.backPages = groups[i + 1];
                s.hasBack = true;
            }
            plan.sheets.push_back(s);
        }
    }
    plan.totalSheets = (int)plan.sheets.size();
    return plan;
}

PrintPlan makePrintPlan(const PrintSettings &st, int count)
{
    PrintPlan result;
    if(int(st.pageSubset)<0 || int(st.pageSubset)>2){result.error=QStringLiteral("页码筛选状态无效。");return result;}
    if(int(st.rangeMode)<0 || int(st.rangeMode)>4){result.error=QStringLiteral("打印范围状态无效。");return result;}
    if(st.pagesPerSheet!=1 && st.pagesPerSheet!=2 && st.pagesPerSheet!=4 && st.pagesPerSheet!=6 && st.pagesPerSheet!=9 && st.pagesPerSheet!=16){result.error=QStringLiteral("每版页数无效。");return result;}
    if(count<=0){result.error=QStringLiteral("文档没有可打印页面。");return result;}
    if(st.rangeMode==RangeMode::Custom) {
        static const QRegularExpression format(QStringLiteral("^\\s*\\d+\\s*(?:-\\s*\\d+\\s*)?(?:,\\s*\\d+\\s*(?:-\\s*\\d+\\s*)?)*$"));
        if(!format.match(st.customRange).hasMatch()){result.error=QStringLiteral("页码无效，请输入例如 1,3-5。");return result;}
        for(const auto &part:st.customRange.split(',')) {
            auto ends=part.trimmed().split('-');bool okA=false,okB=true;
            int first=ends[0].trimmed().toInt(&okA),last=ends.size()==2?ends[1].trimmed().toInt(&okB):first;
            if(!okA || !okB || first<1 || last<first || last>count){result.error=QStringLiteral("页码应在 1 至 %1 之间，且范围起点不能大于终点。").arg(count);return result;}
        }
    }
    const bool odd=st.pageSubset==PageSubset::Odd;
    const bool even=st.pageSubset==PageSubset::Even;
    result.pages=resolvePageSequence(int(st.rangeMode),st.currentPage,st.customRange,odd,even,false,count);
    if(result.pages.empty()){result.error=QStringLiteral("没有符合当前范围的页面。");return result;}
    QSizeF paper=st.paperSizeMm;if(st.landscape && paper.width()<paper.height())paper.transpose();
    if(paper.width()<=0 || paper.height()<=0){result.error=QStringLiteral("纸张大小无效。");return result;}
    if(st.marginPreset==MarginPreset::Custom &&
       (st.customMargins.left+st.customMargins.right>=paper.width() || st.customMargins.top+st.customMargins.bottom>=paper.height())) {
        result.error=QStringLiteral("页边距超过纸张大小，请减小页边距。");return result;
    }
    result.sheets=buildSheetPlan(result.pages,st.pagesPerSheet,int(st.duplex),st.reverseOrder);
    return result;
}

std::vector<std::vector<int>> buildPrintFaceSequence(const SheetPlan &plan, int copies, bool collate, bool duplex)
{
    std::vector<std::vector<int>> faces;
    const auto append=[&](const SheetPlan::Sheet &sheet) {
        faces.push_back(sheet.pages);
        if(duplex)faces.push_back(sheet.hasBack?sheet.backPages:std::vector<int>{});
    };
    if(collate)for(int copy=0;copy<qMax(1,copies);++copy)for(const auto &sheet:plan.sheets)append(sheet);
    else for(const auto &sheet:plan.sheets)for(int copy=0;copy<qMax(1,copies);++copy)append(sheet);
    return faces;
}

int plannedSheetCount(int selectedPageCount, int pagesPerSheet)
{
    const int per = qMax(1, pagesPerSheet);
    return (selectedPageCount + per - 1) / per;
}

} // namespace Pws
