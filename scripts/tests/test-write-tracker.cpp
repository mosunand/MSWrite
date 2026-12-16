// 记账器口径单测:今日新增 = 今天写下且仍留在文中的字词
// 编译运行:g++ -std=c++17 -I src scripts/tests/test-write-tracker.cpp -o t && ./t
#include "writetracker.h"
#include <cstdio>

static int fails = 0;
void expect(const char *name, int got, int want)
{
    if (got == want) std::printf("PASS %s = %d\n", name, got);
    else { ++fails; std::printf("FAIL %s: got %d want %d\n", name, got, want); }
}

int main()
{
    // 用例①:今天 0→199(199);明天 199→179→219(40,删历史不减)
    WriteBurstTracker t;
    t.observe(0, 100);
    expect("day1 +199", t.observe(199, 100), 199);
    t.observe(199, 101);      // 跨天重置
    expect("day2 del old 20", t.observe(179, 101), 0);
    expect("day2 write 40", t.observe(219, 101), 40);

    // 用例②:写"你好"(2)→删→再写 → 全天 2(2→0→2)
    WriteBurstTracker u;
    u.observe(0, 200);
    expect("typed 2", u.observe(2, 200), 2);
    expect("deleted 2", u.observe(0, 200), -2);
    expect("retyped 2", u.observe(2, 200), 2);

    // 全天累计(2 - 2 + 2 = 2)
    WriteBurstTracker u2;
    u2.observe(0, 200);
    int sum = u2.observe(2, 200) + u2.observe(0, 200) + u2.observe(2, 200);
    expect("day total retyped", sum, 2);

    // 用例③:写 100 又全删 → 今日 0(不再停留在 100)
    WriteBurstTracker w;
    w.observe(0, 300);
    expect("write 100", w.observe(100, 300), 100);
    expect("delete all", w.observe(0, 300), -100);
    expect("today is 0", w.present(), 0);

    // 复制粘贴 → 撤销 → 重做(全天 100,不重复计)
    WriteBurstTracker x;
    x.observe(0, 400);
    int sum2 = x.observe(100, 400) + x.observe(0, 400) + x.observe(100, 400);
    expect("paste/undo/redo", sum2, 100);

    // 逐字输入 10 个
    WriteBurstTracker y;
    y.observe(0, 500);
    int sum3 = 0;
    for (int n = 1; n <= 10; ++n) sum3 += y.observe(n, 500);
    expect("char by char", sum3, 10);

    // 删今日 10、补回 6、再写 5 → 全天 11(10-10+6+5)
    WriteBurstTracker z;
    z.observe(0, 600);
    int sum4 = z.observe(10, 600) + z.observe(0, 600)
              + z.observe(6, 600) + z.observe(11, 600);
    expect("partial refill", sum4, 11);

    // 删今日内容但删过头(基准重置后):扣减不超过今日已有
    WriteBurstTracker v;
    v.observe(50, 700);        // 打开已有 50 字文档,基准
    expect("del beyond today", v.observe(10, 700), 0);
    expect("today floor 0", v.present(), 0);

    std::printf(fails ? "RESULT FAIL\n" : "RESULT PASS\n");
    return fails ? 1 : 0;
}
