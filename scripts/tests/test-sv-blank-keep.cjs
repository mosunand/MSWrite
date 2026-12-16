// test-sv-blank-keep.cjs — sv 空行保持(Lute.SpinVditorSVDOM 包装)回归测试。
// 从 bridge.js 提取「Lute.SpinVditorSVDOM 空行保持包装」IIFE,在真 Lute
// (WASM)上验证:K≥3 的顶层换行 run 不再被压成 2;无长 run 时与原生
// 输出逐字节一致;分块重旋产物(行首 run/纯空白)保留。
'use strict';
const fs = require('fs');
const path = require('path');

const BRIDGE = path.join(__dirname, '..', '..', 'resources', 'web', 'bridge.js');
const LUTE = path.join(__dirname, '..', '..', 'resources', 'web', 'vditor', 'dist', 'js', 'lute', 'lute.min.js');
const MARK = '// ── Lute.SpinVditorSVDOM 空行保持包装';

const src = fs.readFileSync(BRIDGE, 'utf8');
const i0 = src.indexOf(MARK);
if (i0 < 0) { console.error('FAIL: bridge.js 缺少空行保持包装标记'); process.exit(1); }
// 提取 IIFE:从标记后第一个 "(function" 起做括号配平
const fnStart = src.indexOf('(function', i0);
let depth = 0, i = fnStart, end = -1;
for (; i < src.length; ++i) {
  if (src[i] === '(') ++depth;
  else if (src[i] === ')') { --depth; if (depth === 0) { end = i + 1; break; } }
}
if (end < 0) { console.error('FAIL: IIFE 括号未配平'); process.exit(1); }
const snippet = src.slice(fnStart, end);

// 真 Lute 环境
globalThis.window = globalThis; globalThis.self = globalThis;
try { globalThis.navigator = { userAgent: 'node' }; } catch (e) {}
require(LUTE);
const realNew = globalThis.Lute.New;
const realNative = realNew();
eval(snippet + '();');   // 安装 window.Lute.New 包装(提取体不含调用尾)
if (globalThis.Lute.New === realNew) { console.error('FAIL: Lute.New 未被包装'); process.exit(1); }
const wrapped = globalThis.Lute.New();
if (!wrapped.__msSpinWrapped) { console.error('FAIL: 实例未标记 __msSpinWrapped'); process.exit(1); }

const NL = '<span data-type="newline"><br /><span style="display: none">\n</span></span>';
function textOf(html) {
  return html.replace(/<span style="display: none">([\s\S]*?)<\/span>/g, '\n')
    .replace(/<br\s*\/?>/g, '')
    .replace(/<[^>]+>/g, '');
}
function nlCountBetween(html, a, b) {
  const ta = html.indexOf(a), tb = html.indexOf(b, ta + a.length);
  const seg = html.slice(ta + a.length, tb);
  return (seg.match(/data-type="newline"/g) || []).length;
}

let bad = 0;
function check(name, cond, extra) {
  if (cond) console.log('PASS ' + name);
  else { ++bad; console.log('FAIL ' + name + (extra ? '\n   ' + extra : '')); }
}

// 1) K=4 run 保 4 个 span
{
  const out = wrapped.SpinVditorSVDOM('abc\n\n\n\ndef');
  check('K=4 保留 4 个 newline span', nlCountBetween(out, '>abc<', '>def<') === 4,
    'got ' + nlCountBetween(out, '>abc<', '>def<'));
}
// 2) K=5
{
  const out = wrapped.SpinVditorSVDOM('abc\n\n\n\n\ndef');
  check('K=5 保留 5 个 newline span', nlCountBetween(out, '>abc<', '>def<') === 5,
    'got ' + nlCountBetween(out, '>abc<', '>def<'));
}
// 3) 无长 run:与原生逐字节一致
for (const md of ['a\n\nb\nc', '- a\n\n- b\n\nc', '# h1\n\ntext', 'x']) {
  const w = wrapped.SpinVditorSVDOM(md);
  const n = realNative.SpinVditorSVDOM(md);
  check('直通一致 ' + JSON.stringify(md), w === n);
}
// 4) 围栏内部空行不受影响(与原生一致)
{
  const md = '```\nx\n\n\n\ny\n```\nz';
  check('围栏内部一致', wrapped.SpinVditorSVDOM(md) === realNative.SpinVditorSVDOM(md));
}
// 5) 围栏外的长 run 仍保留
{
  const out = wrapped.SpinVditorSVDOM('```\nx\n```\nout\n\n\n\nafter');
  check('围栏后 K=4 保留', nlCountBetween(out, '>out<', '>after<') === 4,
    'got ' + nlCountBetween(out, '>out<', '>after<'));
}
// 6) 列表后长 run 保留
{
  const out = wrapped.SpinVditorSVDOM('- a\n- b\n\n\n\nc');
  check('列表后 K=4 保留', nlCountBetween(out, '>b<', '>c<') === 4,
    'got ' + nlCountBetween(out, '>b<', '>c<'));
}
// 7) 分块重旋产物:行首 run / 纯空白
{
  const v1 = textOf(wrapped.SpinVditorSVDOM('\ndef\n\n'));
  check('行首 \\n 保留', v1.indexOf('\ndef') === 0, 'got ' + JSON.stringify(v1));
  const v2 = wrapped.SpinVditorSVDOM('\n\n');
  check('纯空白 → NL×2', (v2.match(/data-type="newline"/g) || []).length === 2,
    'got ' + JSON.stringify(v2.slice(0, 80)));
}
// 8) 幂等:对 wrap 输出的 textContent 再 spin,值不变
{
  const once = textOf(wrapped.SpinVditorSVDOM('a\n\n\n\nb\n\nc'));
  const twice = textOf(wrapped.SpinVditorSVDOM(once));
  check('幂等', once === twice);
}
// 9) 终止符完好:末尾仍 2 个 NL
{
  const out = wrapped.SpinVditorSVDOM('abc\n\n\n\ndef');
  check('末块终止符 2 个 NL', out.endsWith(NL + NL));
}

console.log(bad === 0 ? 'ALL PASS' : 'FAILURES: ' + bad);
process.exit(bad === 0 ? 0 : 1);
