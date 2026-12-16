#pragma once
// writetracker.h — 逐文档"今日书写量"记账器(纯 C++,无 Qt 依赖,可单测)。
//
// 口径:今日新增 = 【今天写下且仍留在文中的字词】(近似实现)。
//   · 新增内容 → 今日数字增加;
//   · 删除内容 → 按 LIFO 先扣"今天写下的量"(m_present),扣完后删除才
//     不再影响今日数字:
//       - 删今天写的 → 今日数字相应减少(有进有出);
//       - 重写已删内容 → 数字补回,但永远不会超过实际存在的内容(不重复计);
//       - 已知近似:纯快照模型只有字数,无法区分"删的是今天的还是历史的
//         字节",同日混合编辑时删历史也会先扣今日量 —— 系统性低估而非
//         高估,可接受;要精确需按字节区间记账;
//   · 跨天自动重置,以当天首个快照为基准。
//
// 用例验证:
//   ① 今天写 199 → 记 199;明天删 20(历史)再写到 219 → 明天记 40。
//      (跨天 m_present=0,删历史不扣)
//   ② 写"你好"(2) → 删 → 再写"你好" → 全天仍只记 2。
//   ③ 写 100 又全删 → 今日归 0(而不是停留在 100)。

class WriteBurstTracker
{
public:
    // words = 当前字数快照;today = 当天儒略日(用于跨天重置)。
    // 返回本次对"今日书写量"的增量(可为负:删除了今天写的内容)。
    int observe(int words, int today)
    {
        if (today != m_day) {
            m_day = today;
            m_started = false;
            m_present = 0;
        }
        if (!m_started) {
            m_started = true;
            m_last = words;
            return 0;
        }
        const int delta = words - m_last;
        m_last = words;
        if (delta > 0) {
            m_present += delta;
            return delta;
        }
        if (delta < 0) {
            // LIFO 近似:删除一律先扣"今天写下的量"(见文件头口径说明,
            // 快照模型无法区分删的是哪段字节)
            const int removed = -delta;
            const int gone = removed < m_present ? removed : m_present;
            m_present -= gone;
            return -gone;
        }
        return 0;
    }

    // 今天写下且仍在文中的字词数(调试/测试用)
    int present() const { return m_present; }

    void reset()
    {
        m_day = 0;
        m_started = false;
        m_last = 0;
        m_present = 0;
    }

private:
    int m_day = 0;
    bool m_started = false;
    int m_last = 0;
    int m_present = 0;   // 今天写下且仍在文中的量
};
