// 导出核心链真实转换测试:Md2HTML(Lute WASM) + KaTeX + highlight.js
// 运行:node scripts/tests/test-export-core.cjs   (全部通过 exit 0,否则 exit 1)
'use strict';
const path = require('path');
const fs = require('fs');
const web = path.join(__dirname, '..', '..', 'resources', 'web');

// ── 浏览器全局垫片(Lute 胶水只挂 window;KaTeX/hljs 是 UMD) ──
globalThis.window = globalThis;
globalThis.self = globalThis;
try { globalThis.navigator = { userAgent: 'node' }; } catch (e) { /* Node 21+ 只读 */ }

// ── 加载 Lute ──
require(path.join(web, 'vditor', 'dist', 'js', 'lute', 'lute.min.js'));
const Lute = globalThis.Lute;
if (!Lute || !Lute.New) { console.error('FATAL: Lute 加载失败'); process.exit(1); }

// ── 加载 KaTeX / highlight.js ──
require(path.join(web, 'vditor', 'dist', 'js', 'katex', 'katex.min.js'));
const katex = globalThis.katex || require(path.join(web, 'vditor', 'dist', 'js', 'katex', 'katex.min.js'));
require(path.join(web, 'vditor', 'dist', 'js', 'highlight.js', 'highlight.min.js'));
const hljs = globalThis.hljs || require(path.join(web, 'vditor', 'dist', 'js', 'highlight.js', 'highlight.min.js'));

let pass = 0, fail = 0;
function check(name, cond, detail) {
    if (cond) { pass++; console.log('PASS ' + name); }
    else { fail++; console.log('FAIL ' + name + (detail ? ' | ' + detail : '')); }
}

// ── 1. Markdown → HTML(Lute,与编辑页 getHTML 同一转换核心) ──
const lute = Lute.New();
const md = [
    '# 一级标题',
    '',
    '普通**加粗**与*斜体*与~~删除线~~与`行内代码`。',
    '',
    '- 无序一',
    '- 无序二',
    '',
    '1. 有序一',
    '2. 有序二',
    '',
    '- [ ] 任务未完成',
    '- [x] 任务已完成',
    '',
    '> 引用一行',
    '',
    '| 表头A | 表头B |',
    '| --- | --- |',
    '| 甲 | 乙 |',
    '',
    '[链接文字](https://example.com/a?b=1)',
    '',
    '![图片说明](assets/pic.png)',
    '',
    '---',
    '',
    '```python',
    'def hello():',
    '    print("hi")  # 注释',
    '```',
    '',
    '行内公式 $E=mc^2$ 与块公式:',
    '',
    '$$',
    '\\frac{a}{b} + \\sum_{i=1}^{n} x_i',
    '$$',
].join('\n');

const html = lute.Md2HTML(md);

check('标题 h1', /<h1[^>]*>[^<]*一级标题/.test(html));
check('加粗 strong', /<strong>加粗<\/strong>/.test(html));
check('斜体 em', /<em>斜体<\/em>/.test(html));
check('删除线 del', /<del>删除线<\/del>/.test(html));
check('行内 code', /<code>行内代码<\/code>/.test(html));
check('无序列表', /<ul>[\s\S]*?<li>无序一<\/li>[\s\S]*?<li>无序二<\/li>[\s\S]*?<\/ul>/.test(html));
check('有序列表', /<ol[^>]*>[\s\S]*?有序一[\s\S]*?有序二[\s\S]*?<\/ol>/.test(html));
check('任务列表复选框', /type="checkbox"/.test(html));
check('引用 blockquote', /<blockquote>[\s\S]*?引用一行/.test(html));
check('表格 thead/tbody', /<thead>[\s\S]*?表头A[\s\S]*?<\/thead>[\s\S]*?<tbody>[\s\S]*?甲[\s\S]*?乙[\s\S]*?<\/tbody>/.test(html));
check('链接 href 保留', /<a href="https:\/\/example\.com\/a\?b=1"[^>]*>链接文字<\/a>/.test(html));
check('图片 img/alt', /<img[^>]*src="assets\/pic\.png"[^>]*alt="图片说明"/.test(html));
check('水平线 hr', /<hr/.test(html));
check('代码块语言类名', /language-python/.test(html));
check('代码块内容保真', /print\(&quot;hi&quot;\)|print\("hi"\)/.test(html));

// 代码高亮(与导出管线一致:hljs.highlight → span 类名)
{
    const lang = 'python';
    const code = 'def hello():\n    print("hi")  # 注释';
    let highlighted = '';
    try { highlighted = hljs.highlight(code, { language: lang, ignoreIllegals: true }).value; }
    catch (e) { highlighted = ''; }
    check('代码高亮 span', /<span class="hljs-(keyword|title|comment)"/.test(highlighted), highlighted.slice(0, 80));
}

// ── 2. 行内/块公式 → KaTeX(与导出管线一致:renderToString,禁 trust) ──
try {
    const inline = katex.renderToString('E=mc^2', { displayMode: false, throwOnError: true, trust: false });
    check('行内公式 KaTeX 输出', /katex/.test(inline));
    const block = katex.renderToString('\\frac{a}{b} + \\sum_{i=1}^{n} x_i', { displayMode: true, throwOnError: true, trust: false });
    check('块公式 katex-display', /katex-display/.test(block));
    let threw = false;
    try { katex.renderToString('\\frac{a{', { displayMode: true, throwOnError: true, trust: false }); }
    catch (e) { threw = true; }
    check('残缺公式报错(导出标红路径)', threw);
} catch (e) {
    check('KaTeX 可用', false, String(e).slice(0, 120));
}

// ── 3. 颜色标记:导出前剥显示层 span、保留 <font>(落盘格式) ──
const MS_COLOR_SPAN = /<span[^>]*data-ms-color[^>]*>([\s\S]*?)<\/span>/gi;
const MS_UNDERLINE_SPAN = /<span[^>]*data-ms-underline[^>]*>([\s\S]*?)<\/span>/gi;
{
    const display = '<span data-ms-color="1" style="color:#e74c3c">红色内容</span>';
    check('剥颜色 span 保留内容', display.replace(MS_COLOR_SPAN, '$1') === '红色内容');
    const fontKept = lute.Md2HTML('<font color="#e74c3c">标红文字</font>');
    check('<font> 标记在 HTML 中保留', /<font color="#e74c3c">/.test(fontKept), fontKept.slice(0, 80));
}

// ── 4. 转义与特殊字符 ──
{
    const esc = lute.Md2HTML('3 < 5 & "引号"');
    check('HTML 转义安全', /3 &lt; 5/.test(esc) && /&quot;|"/.test(esc));
    const zh = lute.Md2HTML('# 中文标题');
    check('中文内容不乱码', /中文标题/.test(zh));
}

console.log('──────────────────────────────');
console.log('总计: ' + pass + ' 通过, ' + fail + ' 失败');
process.exit(fail ? 1 : 0);
