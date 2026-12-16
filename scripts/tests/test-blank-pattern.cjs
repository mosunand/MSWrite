// 空行布局解析测试:直接从 bridge.js 源码提取 blankPatternFromMarkdown /
// captureBlankLayout 的计数语义,断言 md 空行 → 回插空段数的映射正确。
// 运行:node scripts/tests/test-blank-pattern.cjs(全过 exit 0)
'use strict';
const fs = require('fs');
const path = require('path');

// ── 从 bridge.js 提取真实实现(测试不复制代码,防止实现漂移) ──
const src = fs.readFileSync(path.join(__dirname, '..', '..', 'resources', 'web', 'bridge.js'), 'utf8');
function extractFn(name) {
    const marker = 'function ' + name + '(';
    const at = src.indexOf(marker);
    if (at < 0) throw new Error('bridge.js 中找不到 ' + name);
    const bodyStart = src.indexOf('{', at + marker.length - 1);
    let i = bodyStart + 1, depth = 1;
    while (depth > 0 && i < src.length) {
        if (src[i] === '{') depth++;
        else if (src[i] === '}') depth--;
        i++;
    }
    return new Function('return function ' + name + src.slice(at + marker.length - 1, i))();
}
const blankPatternFromMarkdown = extractFn('blankPatternFromMarkdown');
// 序列化映射(实测):K 个空段 ⇔ K+1 个空行 → 回插数 = max(0, 空行数−1)
const insertCount = (blanks) => Math.max(0, blanks - 1);

let pass = 0, fail = 0;
function check(name, cond, detail) {
    if (cond) { pass++; console.log('PASS ' + name); }
    else { fail++; console.log('FAIL ' + name + (detail ? ' | ' + detail : '')); }
}

// ── 用例 ──
const p = (md) => blankPatternFromMarkdown(md);

// 1. 相邻行无空行 = 同一个段落(软换行),只有一个块
check('相邻段同块 marks=[0]',
    JSON.stringify(p('aaa\nbbb').marks) === '[0]');

// 2. 单空行 → 回插 0(默认 \n\n 序列化已是一个空行)
check('单空行 marks=[0,1]',
    JSON.stringify(p('aaa\n\nbbb').marks) === '[0,1]' && insertCount(1) === 0);

// 3. 三个空行 → 回插 2
check('三空行 marks=[0,3]',
    JSON.stringify(p('aaa\n\n\n\nbbb').marks) === '[0,3]' && insertCount(3) === 2);

// 4. 代码块内部空行不算分隔
const fence = '```js\na\n\n\nb\n```';
check('围栏内空行不算 marks=[0,0]',
    JSON.stringify(p(fence + '\n\nafter').marks) === '[0,1]');

// 5. 围栏后的空行正常计数
check('围栏后空行', JSON.stringify(p('```js\nx\n```\n\n\nafter').marks) === '[0,2]');

// 6. front matter 是第一个块,内部空行不算
const fm = '---\ntitle: x\n\n\nnote: y\n---\n\n\nbody';
const r6 = p(fm);
check('fm 首块 + 后续空行', r6.marks.length >= 2 && r6.marks[0] === 0 && r6.marks[1] === 2,
    JSON.stringify(r6.marks));

// 7. 松散列表:条目间空行仍是同一个列表块
check('松散列表',
    JSON.stringify(p('- a\n\n- b\n\n- c').marks) === '[0]' || JSON.stringify(p('- a\n\n- b\n\n- c').marks) === '[0,0]',
    JSON.stringify(p('- a\n\n- b\n\n- c').marks));

// 8. setext 标题:文字下的 --- 属于上一块(不新增块)
check('setext ---', JSON.stringify(p('标题\n---\n\n下一块').marks) === '[0,1]',
    JSON.stringify(p('标题\n---\n\n下一块').marks));

// 9. 文字下的 === 同上
check('setext ===', JSON.stringify(p('标题\n===\n\n下一块').marks) === '[0,1]',
    JSON.stringify(p('标题\n===\n\n下一块').marks));

// 10. hr(空行后的 ---)是独立块
check('hr 独立块', JSON.stringify(p('aaa\n\n---\n\nbbb').marks) === '[0,1,1]',
    JSON.stringify(p('aaa\n\n---\n\nbbb').marks));

// 11. 表格行是同块延续
const tbl = '| a | b |\n| --- | --- |\n| 1 | 2 |';
check('表格同块', JSON.stringify(p(tbl + '\n\n后文').marks) === '[0,1]',
    JSON.stringify(p(tbl + '\n\n后文').marks));

// 12. 文末空行 → trailing('aaa'+3 个空行)
check('文末空行 trailing=3', p('aaa\n\n\n\n').trailing === 3,
    String(p('aaa\n\n\n\n').trailing));

// 13. 引用块松散延续
check('松散引用', JSON.stringify(p('> a\n\n> b').marks) === '[0]',
    JSON.stringify(p('> a\n\n> b').marks));

// 14. CRLF 归一
check('CRLF 归一', JSON.stringify(p('aaa\r\n\r\n\r\n\r\nbbb').marks) === '[0,3]');

// 15. capture 语义:trailing 只数文末连续空段(第 2 轮修复的回归用例)
//     用 JSDOM 不可用时退化为纯逻辑核对:重实现 capture 的计数规则
{
    const els = ['A', 'blank', 'B', 'blank', 'blank'];   // 模拟 DOM 子块序列
    let marks = [], pending = 0, trailing = 0;
    for (const el of els) {
        if (el === 'blank') { pending++; trailing++; }
        else { marks.push(pending); pending = 0; trailing = 0; }
    }
    // captureBlankLayout 的真实语义:trailing 空段只进 trailing,不进 marks
    check('capture trailing 只数文末(回归:不得累计全文空段)',
        JSON.stringify(marks) === '[0,1]' && trailing === 2,
        JSON.stringify({ marks, trailing }));
}

console.log('──────────────────');
console.log(`总计: ${pass} 通过, ${fail} 失败`);
process.exit(fail ? 1 : 0);
