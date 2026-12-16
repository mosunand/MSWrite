/* 编辑页设计预览(?demo=1):注入示例表格,便于无宿主核对表格样式。
   正常运行时本脚本不产生任何动作。 */
(() => {
    'use strict';
    document.documentElement.setAttribute('data-demo-loaded', 'v3');
    if (!/[?&]demo=1/.test(location.search))
        return;
    // ?style=compact 预览"关闭经典表格"时的原有渲染
    if (/[?&]style=compact/.test(location.search)) {
        const clear = () => document.body.classList.remove('ms-table-classic');
        clear();
        setTimeout(clear, 300);
        setTimeout(clear, 1200);
    }
    const sample = [
        '# 五岳速览',
        '',
        '| 山名 | 位置 | 海拔 | 五岳方位 | 特色标签 | 核心景点 | 最佳游览季节 |',
        '| --- | --- | --- | --- | --- | --- | --- |',
        '| 泰山(东岳) | 山东·泰安 | 1,545 米 | 东岳·五岳之首 | 帝王封禅、日出云海 | 十八盘、南天门、玉皇顶、岱庙、日观峰 | 4-11 月(秋季看日出最稳) |',
        '| 华山(西岳) | 陕西·华阴 | 2,154.9 米 | 西岳·奇险天下第一山 | 险峻栈道、花岗岩绝壁 | 长空栈道、苍龙岭、鹞子翻身、金锁关、西峰索道 | 4-10 月(夏季避暑好去处) |',
        '| 衡山(南岳) | 湖南·衡阳 | 1,300.2 米 | 南岳·五岳独秀 | 秀丽多林、宗教圣地 | 祝融峰、南岳大庙、藏经殿、方广寺、水帘洞 | 秋季(看日出云海)、冬季(雾凇雪景) |',
        '| 恒山(北岳) | 山西·大同 | 2,016.1 米 | 北岳·绝塞名山 | 塞外风光、道教名山 | 悬空寺、天峰岭、恒山庙群、金龙峡 | 5-10 月(秋季最宜) |',
        '| 嵩山(中岳) | 河南·登封 | 1,491.7 米 | 中岳·天地之中 | 少林功夫、地质遗迹 | 少林寺、塔林、中岳庙、嵩阳书院、三皇寨 | 4-6 月、9-10 月 |',
        '',
        '> 压力样例:短标签列 + 长链接正文(验证列宽不会被挤成竖排、表格不横向溢出)',
        '',
        '| 产业 | 概况 | 载体 |',
        '| --- | --- | --- |',
        '| 智能衡器计量 | 全省第13条重点产业链,由市场监管总局与湖南省共建 [www.hengyang.gov.cn](https://www.hengyang.gov.cn/fggw/xxgk/tpzx/20251020/i3801560.html) | 衡阳智能衡器计量产业园 [weixin.hengyang.gov.cn](https://weixin.hengyang.gov.cn/) |',
        '| 数字经济 | 全国"千兆城市"、国家中小企业数字化转型试点城市,衡州大道数字经济走廊集聚了 4862 家企业 [www.hengyang.gov.cn](https://www.hengyang.gov.cn/xxgk/tdtx/hydt/20260922/i3963314.html) | 衡州大道数字经济走廊 |',
        '| 资源循环利用 | 全国废旧物资循环利用体系建设重点城市之一,依托松木经开区和水口山经开区发展 [www.hengyang.gov.cn](https://www.hengyang.gov.cn/xxgk/tdtx/hydt/20260922/i3963314.html) | 松木经开区、水口山经开区 |',
        '| 裸链接样例 | 全省第13条重点产业链,由国家市场监管总局与湖南省共建[www.hengyang.gov.cn] (https://www.hengyang.gov.cn/fggw/xxgk/tpzx/20251020/i3801560.html)+1。2025年产业规模突破200亿元[www.cnr.cn] (https://www.cnr.cn/hunan/jdt/20251020/t20251020_527402043.shtml)。 | 衡阳智能衡器计量产业园("一区两集三级平台"8个)[weixin.hengyang.gov.cn] (https://weixin.hengyang.gov.cn/2025/1020/EXAMPLE.html) |',
    ].join('\n');
    const apply = () => {
        if (!window.msbridge || !window.msbridge.setContent) {
            setTimeout(apply, 200);
            return;
        }
        // ?probe=paste:粘贴表格的空行复现(临时诊断,平时不触发)
        const probe = /[?&]probe=paste/.exec(location.search);
        if (probe) {
            document.documentElement.setAttribute('data-step', 'probe-enter');
            try {
            window.msbridge.setContent('段落一\n\n\n\n段落二');
            document.documentElement.setAttribute('data-step', 'content-set');
            const waitFor = (cond, next, tries) => {
                if (tries > 400) { document.documentElement.setAttribute('data-probe', 'TIMEOUT'); return; }
                setTimeout(() => { try { cond() ? next() : waitFor(cond, next, tries + 1); }
                    catch (e) { document.documentElement.setAttribute('data-probe', 'ERR:' + e.message); } }, 50);
            };
            const rootEl = () => document.querySelector('.vditor-reset');
            const blocks = () => Array.from(rootEl().children).map(el => {
                const txt = (el.textContent || '').replace(/\u200b/g, '').trim();
                return txt ? el.tagName + ':' + txt.slice(0, 12) : el.tagName + ':<空>';
            });
            const putMarks = () => {
                document.documentElement.setAttribute('data-probe',
                    blocks().join(' || '));
            };
            const pollDiag = () => {
                const re = rootEl();
                document.documentElement.setAttribute('data-poll',
                    re ? ('len=' + re.textContent.length + ' kids=' + re.children.length) : 'no-root');
            };
            setInterval(pollDiag, 500);
            pollDiag();
            // 首次条件检查必须同步执行(headless dump 可能发生在首个 50ms
            // 定时器之前),失败才进入轮询
            const tick = (cond, next, tries) => {
                try { if (cond()) return next(); } catch (e) {
                    document.documentElement.setAttribute('data-probe', 'ERR:' + e.message);
                    return;
                }
                if (tries > 400) {
                    document.documentElement.setAttribute('data-probe', 'TIMEOUT');
                    return;
                }
                setTimeout(() => tick(cond, next, tries + 1), 50);
            };
            waitFor(
                () => rootEl() && rootEl().textContent.includes('段落二'),
                () => {
                    // 场景 A:光标根锚点(空行间游离)→ 走 normalizePasteCaret
                    try {
                        const root = rootEl();
                        const sel = getSelection();
                        const r = document.createRange();
                        r.setStart(root, root.childNodes.length);
                        r.collapse(true);
                        sel.removeAllRanges();
                        sel.addRange(r);
                    } catch (e) {}
                    putMarks();                                   // 粘贴前
                    document.documentElement.setAttribute('data-before', '1');
                    window.msbridge.pasteText('| a | b |\n| --- | --- |\n| 1 | 2 |');
                    tick(
                        () => (rootEl().textContent || '').includes('| a | b |')
                            || (blocks().length > 4 && (rootEl().textContent || '').includes('| 1 | 2 |')),
                        () => { putMarks(); document.documentElement.setAttribute('data-after', '1'); },
                        0);
                },
                0);
            } catch (e) {
                document.documentElement.setAttribute('data-probe', 'ERR:' + e.message);
            }
            return;
        }
        window.msbridge.setContent(sample);
        // 跟随 ?theme=light|dark
        const t = /[?&]theme=(light|dark)/.exec(location.search);
        if (t && window.msbridge.setTheme)
            window.msbridge.setTheme(t[1]);
    };
    window.addEventListener('load', apply);
})();
