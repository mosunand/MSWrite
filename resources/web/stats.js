/* Mswrite 使用统计页 — 页面渲染逻辑(数据由 C++ 经 msstats.setData 下发) */
(() => {
    'use strict';
    // 主题属性可能已由宿主引导脚本写入;兜底一次
    if (window.msStatsTheme)
        document.documentElement.setAttribute('data-theme', window.msStatsTheme);

    const $ = id => document.getElementById(id);
    // 阈值:每天 500 字/词已是重度书写,作为最高档
    const LEVELS = [500, 300, 150, 50];   // >= → lv5/lv4/lv3/lv2,>0 → lv1
    const WEEK_CN = ['一', '二', '三', '四', '五', '六', '日'];
    const MONTHS = ['1月', '2月', '3月', '4月', '5月', '6月', '7月', '8月', '9月', '10月', '11月', '12月'];

    // Julian Day ↔ Date(UTC,只用于取星期/年月,不受时区影响)
    const JD_EPOCH = 2440588;   // 1970-01-01 的 Julian Day
    const dateOf = jd => new Date((jd - JD_EPOCH) * 86400000);
    const fmtDay = jd => {
        const d = dateOf(jd);
        return `${d.getUTCFullYear()}-${String(d.getUTCMonth() + 1).padStart(2, '0')}-${String(d.getUTCDate()).padStart(2, '0')}`;
    };
    // 周一 = 0 … 周日 = 6
    const mondayIndex = jd => (dateOf(jd).getUTCDay() + 6) % 7;
    const levelOf = n => n >= LEVELS[0] ? 'lv5' : n >= LEVELS[1] ? 'lv4'
        : n >= LEVELS[2] ? 'lv3' : n >= LEVELS[3] ? 'lv2' : n > 0 ? 'lv1' : 'lv0';
    // 大数紧凑格式:≥1000 → 1.2k / 12.5k,≥百万 → 1.2m,≥十亿 → 1.2b。
    // 万位以下保持千分位原样(小数字精确比紧凑更重要)
    const fmtCompact = n => {
        n = Number(n || 0);
        if (n < 1000) return n.toLocaleString('en-US');
        const units = [[1e9, 'b'], [1e6, 'm'], [1e3, 'k']];
        for (const [size, suffix] of units) {
            if (n >= size) {
                const v = n / size;
                return (v >= 100 ? Math.round(v) : Math.round(v * 10) / 10) + suffix;
            }
        }
        return n.toLocaleString('en-US');
    };
    const fmtNum = n => fmtCompact(n);

    function render(data) {
        const today = Number(data.todayJulian) || 0;
        const days = new Map((data.days || []).map(pair => [Number(pair[0]), Number(pair[1])]));

        $('total').textContent = fmtNum(data.total);
        $('today').textContent = fmtNum(data.today);
        $('todayPill').textContent = '今天 ' + fmtNum(data.today);
        $('peak').textContent = fmtNum(data.peak);
        $('peakDay').textContent = data.peakDay ? fmtDay(Number(data.peakDay)) + ' · 单日最高' : '暂无记录';
        $('streakCur').innerHTML = `${Number(data.streakCurrent) || 0} <em>天</em>`;
        $('streakMax').innerHTML = `${Number(data.streakLongest) || 0} <em>天</em>`;
        $('heatFoot').textContent =
            `近一年累计 ${fmtNum(data.yearTotal)} 字词 · 活跃 ${Number(data.activeDays) || 0} 天`;

        // ── 热力图:近 365 天,按周列排布(周一在上) ──
        const last = today || 0;
        const first = last - 364;
        const gridStart = first - mondayIndex(first);   // 对齐到周一
        const weeks = Math.ceil((last - gridStart + 1) / 7) || 1;

        const grid = $('grid');
        const months = $('months');
        grid.style.gridTemplateColumns = `repeat(${weeks}, minmax(9px, 1fr))`;
        months.style.gridTemplateColumns = `repeat(${weeks}, 1fr)`;
        grid.replaceChildren();
        months.replaceChildren();

        // 月份标签:该列包含某月 1 号时在列顶标注
        let lastMonth = -1;
        for (let w = 0; w < weeks; ++w) {
            const colStart = gridStart + w * 7;
            for (let i = 0; i < 7; ++i) {
                const jd = colStart + i;
                if (jd < first || jd > last)
                    continue;
                const m = dateOf(jd).getUTCMonth();
                if (m !== lastMonth) {
                    const label = document.createElement('span');
                    label.style.gridColumn = String(w + 1);
                    label.textContent = MONTHS[m];
                    months.append(label);
                    lastMonth = m;
                }
                break;
            }
        }

        const frag = document.createDocumentFragment();
        for (let i = 0; i < weeks * 7; ++i) {
            const jd = gridStart + i;
            const cell = document.createElement('i');
            cell.className = 'cell';
            if (jd < first || jd > last) {
                cell.classList.add('blank');
            } else {
                const n = days.get(jd) || 0;
                cell.classList.add(levelOf(n));
                cell.title = `${fmtDay(jd)} · ${fmtNum(n)} 字词`;
                if (jd === last)
                    cell.classList.add('today');
            }
            frag.append(cell);
        }
        grid.append(frag);

        // 星期标签(只标奇数行,密度接近参考图)
        const wd = $('weekdays');
        wd.replaceChildren();
        WEEK_CN.forEach((name, i) => {
            const span = document.createElement('span');
            span.textContent = i % 2 === 0 ? name : '';
            wd.append(span);
        });
    }

    window.msstats = {
        setTheme(theme) {
            document.documentElement.setAttribute('data-theme', theme === 'light' ? 'light' : 'dark');
        },
        setData(data) {
            try { render(data || {}); }
            catch (e) { console.error('stats render failed', e); }
        }
    };

    // ── 设计预览模式:stats.html?demo=1[&theme=light] ──
    // 直接注入一份确定性的演示数据,便于无宿主时核对配色/热力图排版;
    // 正常由 C++ 的 msstats.setData 驱动,此分支不影响正式数据。
    (function demoPreview() {
        if (!/[?&]demo=1/.test(location.search))
            return;
        const themeChoice = /[?&]theme=(light|dark)/.exec(location.search);
        if (themeChoice)
            document.documentElement.setAttribute('data-theme', themeChoice[1]);
        // 与宿主同口径的"本地日"儒略日(Date.now()/864e5 是 UTC 日界,
        // 东八区 0 点到 8 点之间会把"今天"指到昨天)
        const _now = new Date();
        const today = Math.floor(Date.UTC(_now.getFullYear(), _now.getMonth(), _now.getDate()) / 864e5) + JD_EPOCH;
        const days = [];
        let seed = 20261105;
        const rand = () => {
            seed = (seed * 1103515245 + 12345) & 0x7fffffff;
            return seed / 0x7fffffff;
        };
        for (let i = 364; i >= 0; --i) {
            if (rand() < 0.32)
                continue;                       // 休息日
            const r = rand();
            const n = r < 0.3 ? Math.floor(rand() * 50)
                : r < 0.55 ? 50 + Math.floor(rand() * 100)
                : r < 0.78 ? 150 + Math.floor(rand() * 150)
                : r < 0.93 ? 300 + Math.floor(rand() * 200)
                : 500 + Math.floor(rand() * 260);
            days.push([today - i, n]);
        }
        days.push([today, 268]);               // 今天有数
        let total = 0, yearTotal = 0, peak = 0, peakDay = 0, active = 0;
        const map = new Map(days);
        for (const [d, n] of days) {
            total += n; yearTotal += n; ++active;
            if (n > peak) { peak = n; peakDay = d; }
        }
        let streakLongest = 0, run = 0, prev = 0, firstDay = true;
        for (const [d, n] of days) {
            if (n <= 0) continue;
            run = (!firstDay && d === prev + 1) ? run + 1 : 1;
            streakLongest = Math.max(streakLongest, run);
            prev = d; firstDay = false;
        }
        let cursor = map.has(today) ? today : today - 1;
        let streakCurrent = 0;
        while (map.get(cursor) > 0) { ++streakCurrent; --cursor; }
        window.msstats.setData({
            total: total + 12340, today: map.get(today) || 0,
            peak, peakDay, streakCurrent, streakLongest,
            yearTotal, activeDays: active, todayJulian: today,
            days: days
        });
    })();
})();
