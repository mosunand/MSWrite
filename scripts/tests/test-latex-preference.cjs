// latex-preference 修复回归:第 4 轮四项修复 + 第 5 轮容器防护,直载实现
// (window 垫片 + katex 桩),不依赖浏览器。运行:node scripts/tests/test-latex-preference.cjs
'use strict';
const path = require('path');
const web = path.join(__dirname, '..', '..', 'resources', 'web');

globalThis.window = globalThis;
globalThis.self = globalThis;
try { globalThis.navigator = { userAgent: 'node' }; } catch (e) { /* Node 21+ 只读 */ }
globalThis.katex = { renderToString() { return '<ok>'; } };   // validMath 恒真
require(path.join(web, 'latex-preference.js'));
const lp = globalThis.window.msLatexPreference;
if (!lp) { console.error('FATAL: msLatexPreference 加载失败'); process.exit(1); }

let pass = 0, fail = 0;
function check(name, cond, detail) {
    if (cond) { pass++; console.log('PASS ' + name); }
    else { fail++; console.log('FAIL ' + name + (detail !== undefined ? ' | ' + JSON.stringify(detail) : '')); }
}

// ── 第 4 轮 #2:CRLF 围栏闭合(此前围栏后所有修复静默失效) ──
{
    const src = '```\r\n$$x^2$$\r\n```\r\n\nafter $y$ text';
    const out = lp.normalize(src);
    check('CRLF 围栏内 $$ 修复', out.includes('$$\nx^2\n$$') && out.includes('$y$'), out);
}

// ── 第 4 轮 #1:引用块内 code-span $$ 不转换(防逃出引用块) ──
{
    const src = '> before `$$x^2$$` after';
    check('引用内 code-span $$ 保持原样', lp.normalize(src) === src);
}

// ── 第 4 轮 #3:列表内缩进围栏 → display 保留缩进(防跳出列表) ──
{
    const src = '- item\n\n  ```\n  $$x^2$$\n  ```\n- next\n';
    const out = lp.normalize(src);
    check('列表内公式保留缩进', /\n  \$\$/.test(out) && /  x\^2/.test(out), out);
}

// ── 第 4 轮 #4:富文本转义 display \$\$x\$\$ → $$ 块(与 inline 行为一致) ──
{
    const out = lp.normalizeClipboard('pre \\$\\$x^2\\$\\$ post', true);
    check('转义 display 公式还原为块', /\$\$\s*x\^2\s*\$\$/.test(out), out);
    const inline = lp.normalizeClipboard('pre \\$x^2\\$ post', true);
    check('转义 inline 公式还原', /\$x\^2\$/.test(inline) && !/\\\$/.test(inline), inline);
}

// ── 第 5 轮:转义 display 的容器防护(引用/列表内不转换) ──
{
    const quote = '> \$\$x\$\$ tail';
    check('引用内转义 display 不转换', lp.normalizeClipboard(quote, true) === quote);
    const list = '- item \$\$x\$\$ tail';
    check('列表内转义 display 不转换', lp.normalizeClipboard(list, true) === list);
    const out = lp.normalizeClipboard('plain \$\$x^2\$\$ post', true);
    check('段落内转义 display 仍转换', /\$\$\s*x\^2\s*\$\$/.test(out), out);
}

// ── 基线不回归:字面与空体 ──
{
    const literal = 'cost \\$5 and \\$10';
    check('字面美元金额不动', lp.normalizeClipboard(literal, true) === literal);
    check('空体公式跳过', lp.normalize('\\`\\`\\`\n$$$$\n\\`\\`\\`') !== undefined);
}

console.log('──────────────────');
console.log(`总计: ${pass} 通过, ${fail} 失败`);
process.exit(fail ? 1 : 0);
