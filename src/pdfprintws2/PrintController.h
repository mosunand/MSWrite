#pragma once
// PrintController.h — 打印执行器:布局计划 → GDI 出图 → 系统队列。
// 与 UI 完全解耦:消费 PrintSettings + SheetPlan,在 worker 线程运行。

#include "PrintSettings.h"
#include "PrintLayoutEngine.h"

#include <QPdfDocument>
#include <functional>

namespace Pws {

class PrintController {
public:
    // progress(已完成张数, 总张数);返回 false = 用户取消
    using ProgressFn = std::function<bool(int, int)>;
    // 手动双面:第一遍完成后回调(返回 false = 取消)
    using ReloadFn = std::function<bool()>;

    // 执行打印。startDoc 后通过 jobOut 返回系统作业 id(用于队列状态查询)。
    static bool exportPdf(QPdfDocument *doc, const PrintSettings &st, const SheetPlan &plan,
                          const ProgressFn &progress, QString *err);
    static bool run(QPdfDocument *doc, const PrintSettings &st,
                    const SheetPlan &plan, const QString &defaultPaper,
                    const ProgressFn &progress, const ReloadFn &reload,
                    QString *err, quint32 *jobOut);
};

} // namespace Pws
