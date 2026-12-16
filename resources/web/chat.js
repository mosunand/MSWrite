/* AI 对话页 v20 — 消息协议与 C++(ChatWebView) 保持不变:
   update/setMathMode/setTheme/scrollToBottom + chatReady/chatRendered/chatError。
   新增 chrome 层:顶栏/药丸/下拉菜单/玻璃输入区(IME 安全)/附件,纯展示数据
   由 setChrome 下发,交互经 chatAsk/chatPickModel/... 回传宿主。
   页面只收消息数据;Markdown 先消毒再进 DOM;KaTeX trust 关闭。 */
(() => {
    'use strict';
    // 首帧主题:宿主在 document 创建时注入(AddScriptToExecuteOnDocumentCreated),
    // 先于样式渲染生效 —— 浅色用户打开面板不再先闪一下深色
    if (window.msChatInitialTheme)
        document.documentElement.dataset.theme = window.msChatInitialTheme;
    const root = document.querySelector('#messages');
    const hero = document.querySelector('#hero');
    const latest = document.querySelector('#latest');
    const context = document.querySelector('#context');
    const input = document.querySelector('#input');
    const sendBtn = document.querySelector('#sendBtn');
    const post = data => window.chrome?.webview?.postMessage(data);
    window.addEventListener('error', event => post({t:'chatError',message:event.message,sequence:window.chatViewSequence ?? -1}));
    const lute = Lute.New();
    if (lute.SetSanitize) lute.SetSanitize(true);
    if (lute.SetInlineMathAllowDigitAfterOpenMarker) lute.SetInlineMathAllowDigitAfterOpenMarker(true);
    let follow = true, busy = false, toastTimer, paintTicket = 0;
    let mathMode = 'markdown';
    const records = new Map();
    const AI_SVG = '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M10 2l1.7 4.3L16 8l-4.3 1.7L10 14l-1.7-4.3L4 8l4.3-1.7L10 2zm5 9.5l.9 2.1 2.1.9-2.1.9-.9 2.1-.9-2.1-2.1-.9 2.1-.9.9-2.1z" fill="currentColor"/></svg>';
    const ICONS = {
        edit: '<svg viewBox="0 0 20 20"><path d="M4 16h12M12.6 3.6l2.8 2.8L8 13.8l-3.6.8.8-3.6 7.4-7.4z" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>',
        summary: '<svg viewBox="0 0 20 20"><path d="M4 5h12M4 9h12M4 13h7" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/></svg>',
        sparkle: '<svg viewBox="0 0 20 20"><path d="M10 3l1.4 3.6L15 8l-3.6 1.4L10 13 8.6 9.4 5 8l3.6-1.4L10 3zm5 9l.8 1.9 1.9.8-1.9.8-.8 1.9-.8-1.9-1.9-.8 1.9-.8.8-1.9z" fill="currentColor"/></svg>',
        formula: '<svg viewBox="0 0 20 20"><path d="M5 16c2.6.6 3.4-.9 3.4-3V6.2C8.4 4.4 9.6 3.4 11 4M5.4 9h5.2" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"/></svg>',
        book: '<svg viewBox="0 0 20 20"><path d="M10 5.2C8.6 3.9 6.5 3.5 3.5 3.6v11.2c3-.1 5.1.3 6.5 1.6 1.4-1.3 3.5-1.7 6.5-1.6V3.6c-3-.1-5.1.3-6.5 1.6zm0 0v11.2" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linejoin="round"/></svg>',
        image: '<svg viewBox="0 0 20 20"><rect x="3.2" y="4.2" width="13.6" height="11.6" rx="2" fill="none" stroke="currentColor" stroke-width="1.6"/><circle cx="7.4" cy="8.2" r="1.3" fill="currentColor"/><path d="M4 14.5l4.2-4 3 2.7 2.4-2.2 2.9 2.6" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linejoin="round"/></svg>'
    };
    const HERO_CARDS = [
        { ico: 'edit', title: '续写正文', desc: '从光标处接着往下写', prompt: '请从当前光标处接着文档内容往下写两段,保持文风一致。' },
        { ico: 'summary', title: '全文总结', desc: '提炼全文的关键要点', prompt: '请在文档末尾写一段全文总结。' },
        { ico: 'sparkle', title: '润色文字', desc: '让选中的文字更流畅', prompt: '请润色我选中的文字:保持原意,表达更流畅、更精炼。' },
        { ico: 'formula', title: '插入公式', desc: '写下清晰的数学表达', prompt: '请在光标处插入一段演示用的 LaTeX 公式(包含分数与求和),并配一句说明。' },
        { ico: 'book', title: '文档问答', desc: '围绕当前文档一起探索', prompt: '阅读当前文档,在面板里直接告诉我它的核心要点(不要写入文档)。' },
        { ico: 'image', title: '看图写说明', desc: '粘贴图片，补上文字', prompt: '看一下我粘贴的截图,在光标处为它写一段说明。' }
    ];
    const WRITE_MODES = [
        { mode: 0, label: '不写入', desc: 'AI 只在面板回答' },
        { mode: 1, label: 'AI 决定', desc: '该写的自动写' },
        { mode: 2, label: '强制全写', desc: '全部回答写进文档' }
    ];
    const chrome = {
        providers: [], curProvider: '', curModel: '', hasProvider: false,
        writeMode: 1, thinkLevels: [], effort: '', attach: [],
        modelText: '', hint: '', light: true
    };
    const button = (label, action) => {
        const b = document.createElement('button'); b.textContent = label; b.dataset.action = action;
        return b;
    };
    const selectionActive = () => !getSelection().isCollapsed && root.contains(getSelection().anchorNode);
    function toast(text) {
        const el = document.querySelector('#toast'); el.textContent = text; el.hidden = false;
        clearTimeout(toastTimer); toastTimer = setTimeout(() => { el.hidden = true; }, 1400);
    }
    function copy(text) { post({t:'chatCopy', text}); toast('已复制'); }
    function allMarkdown() {
        return [...records.values()].filter(r => r.data.kind < 2)
            .map(r => `## ${r.data.kind === 0 ? '我' : 'AI'}\n${r.data.text}`).join('\n\n');
    }
    function sanitize(html) {
        const t = document.createElement('template'); t.innerHTML = html;
        const allowed = new Set('P DIV SPAN BR HR EM STRONG B I S DEL U A BLOCKQUOTE H1 H2 H3 H4 H5 H6 OL UL LI PRE CODE TABLE THEAD TBODY TFOOT TR TH TD SUP SUB IMG INPUT'.split(' '));
        for (const el of [...t.content.querySelectorAll('*')]) {
            if (!allowed.has(el.tagName)) { el.remove(); continue; }
            for (const attr of [...el.attributes]) {
                const name = attr.name;
                if (name === 'class') {
                    el.className = el.className.split(/\s+/).filter(c => /^(language-[\w+-]+|math-inline|math-block|ms-math-literal)$/.test(c)).join(' ');
                } else if (name === 'href' && el.tagName === 'A') {
                    if (!/^https?:\/\//i.test(attr.value)) el.removeAttribute(name);
                } else if (name === 'src' && el.tagName === 'IMG') {
                    if (!/^data:image\/(png|jpeg|gif|webp);base64,/i.test(attr.value)) el.removeAttribute(name);
                } else if (name === 'data-ms-math-display' && attr.value === 'true') {
                    // Only this boolean rendering hint is accepted from Lute.
                } else if (!['alt','title','colspan','rowspan','start','checked'].includes(name)) {
                    el.removeAttribute(name);
                }
            }
            if (el.tagName === 'INPUT') { el.type = 'checkbox'; el.disabled = true; }
        }
        return t.content;
    }
    function markdown(text, target) {
        target.replaceChildren(sanitize(lute.Md2HTML(text)));
        if (mathMode !== 'mathjax') target.querySelectorAll('.language-math').forEach(el => {
            const source = el.textContent;
            const display = el.parentElement?.tagName === 'PRE' || el.tagName === 'DIV';
            const wrapper = document.createElement(display ? 'div' : 'span');
            wrapper.className = display ? 'math-block' : 'math-inline';
            try {
                katex.render(source, wrapper, {displayMode:display, throwOnError:true, trust:false,
                    strict:'ignore', maxSize:20, maxExpand:1000});
            } catch {
                wrapper.classList.add('math-pending'); wrapper.textContent = source;
                wrapper.title = '公式源码（等待完整公式或修正语法）';
            }
            (display && el.parentElement.tagName === 'PRE' ? el.parentElement : el).replaceWith(wrapper);
        });
        target.querySelectorAll('pre > code').forEach(code => {
            const pre = code.parentElement;
            const language = [...code.classList].find(c => c.startsWith('language-'))?.slice(9) || '';
            const source = code.textContent;
            if (language && hljs.getLanguage(language)) {
                code.innerHTML = hljs.highlight(source, {language, ignoreIllegals:true}).value;
            }
            const block = document.createElement('div'); block.className = 'code-block';
            const header = document.createElement('div'); header.className = 'code-head';
            const label = document.createElement('span'); label.textContent = language || '代码';
            const b = button('复制代码', 'copyCode'); b._copyText = source;
            header.append(label, b); pre.replaceWith(block); block.append(header, pre);
        });
        target.querySelectorAll('table').forEach(table => {
            const wrap = document.createElement('div'); wrap.className = 'table-wrap';
            table.replaceWith(wrap); wrap.append(table);
        });
        return mathMode !== 'markdown' ? window.msMathRenderer.render(target) : Promise.resolve();
    }
    function stripCtx(id) { return String(id).replace(/\s*\[(\d+(?:\.\d+)?[kKmM])\]\s*$/, ''); }
    function ctxOf(id) { return (String(id).match(/\[(\d+(?:\.\d+)?[kKmM])\]\s*$/) || [])[1] || ''; }
    var pillStarBackup = null;   // 药丸上的五角星(换成供应商 logo 后可还原)
    var pillKind = '';          // 药丸前缀当前形态:star / logo
    var pillLogoKey = '';        // 当前 logo 对应的供应商 key(变更才重建)
    function capSpan(text) {
        const c = document.createElement('span');
        c.className = 'cap'; c.textContent = text;
        return c;
    }
    function appendCaps(el, caps) {
        for (const c of caps) el.append(capSpan(c));
    }
    function metaChips(el, meta) {
        el.replaceChildren();
        if (!meta) return;
        for (const part of String(meta).split('·')) {
            const t = part.trim();
            if (!t) continue;
            const chip = document.createElement('span');
            chip.className = 'chip'; chip.textContent = t; el.append(chip);
        }
    }
    function fillAvatar(avatarEl, kind) {
        avatarEl.replaceChildren();
        if (kind === 0) { avatarEl.textContent = '我'; return; }
        if (chrome.logo) {
            // AI 头像 = 当前供应商品牌 logo(无底色原样展示)
            avatarEl.classList.add('haslogo');
            avatarEl.style.background = '';
            const t = logoTile(chrome.logo, chrome.logoDark, "AI", 32, chrome.logoKey);
            avatarEl.append(...t.childNodes);
            return;
        }
        avatarEl.classList.remove('haslogo');
        avatarEl.style.background = '';
        avatarEl.innerHTML = AI_SVG;
    }
    function skeleton(kind) {
        const main = document.createElement('div'); main.className = 'main';
        const row = document.createElement('div'); row.className = 'row';
        const avatar = document.createElement('span'); avatar.className = 'avatar';
        fillAvatar(avatar, kind);
        const content = document.createElement('div'); content.className = 'content';
        const actions = document.createElement('div'); actions.className = 'actions';
        const meta = document.createElement('div'); meta.className = 'meta';
        row.append(avatar, main); main.append(content);
        return { main, row, avatar, content, actions, meta };
    }
    function render(record) {
        const {data:d, el} = record;
        // Leave selected content in place while more tokens arrive.
        if (selectionActive() && el.contains(getSelection().anchorNode)) { record.pending = true; return; }
        record.pending = false;
        el.className = ['user','assistant','thinking','notice'][d.kind];
        if (d.kind === 3) {
            const role = ['error','ok','muted'].includes(d.role) ? d.role : '';
            // classList.toggle('') 会抛 DOMException,整个 update 中断,
            // 对话面板会一直"啥都不剩"并触发 WebView 自愈循环
            if (role) el.classList.add(role);
            el.replaceChildren();
            const inner = document.createElement('span'); inner.className = 'n-inner';
            const ico = document.createElement('span'); ico.className = 'n-ico';
            ico.textContent = role === 'ok' ? '✓' : role === 'error' ? '!' : 'i';
            inner.append(ico, document.createTextNode(d.text));
            el.append(inner);
            return;
        }
        if (d.kind === 2) {
            // 已并入回答气泡时 details 搬进了回答的 .main:
            // 优先复用那个节点,占位 article 保持隐藏,内容照常更新。
            // 注意作用域:本函数参数是 record,不存在 update() 里的 r
            let details = (record.details && record.details.isConnected)
                ? record.details : el.querySelector('details');
            if (!details) {
                details = document.createElement('details');
                details.className = 'thinking';
                details.append(document.createElement('summary'), document.createElement('div'));
                // 思考内容的容器类名必须与回答正文的 .content 区分开!
                // 两者同名时,回答渲染的 querySelector('.content') 会命中
                // 先插入的思考容器 —— 正文被渲染进思考块、气泡永远是空的
                // (本会话踩过的严重 bug)
                details.lastChild.className = 'thinking-body';
                // 折叠时绝不写正文:思考文本每秒 8 帧全量重设,隐藏状态下
                // 白白让浏览器对几万字做排版,面板会一直"忙",点开思考像卡住。
                // 展开时才灌入最新全文;展开期间只追加新增尾巴。
                details.addEventListener('toggle', function () {
                    if (!details.open) return;
                    const body = record.thinkingText || '';
                    if (details.lastChild.textContent !== body) {
                        details.lastChild.textContent = body;
                        record.renderedFullText = body;
                    }
                });
                // 思考阶段同样呈现模型头像(与回答一致的视觉结构)
                const s = skeleton(1);
                s.main.append(details);
                el.replaceChildren(s.row);
                record.details = details;
            }
            const summary = details.firstChild;
            const label = d.meta || '思考过程';
            const live = /中/.test(label);   // 连接中 / 思考中 → 转圈
            summary.replaceChildren();
            if (live) {
                const sp = document.createElement('span');
                sp.className = 'th-spin';
                summary.append(sp);
            }
            const b = document.createElement('b'); b.textContent = label;
            const chev = document.createElement('span'); chev.className = 'th-chev';
            summary.append(b, chev);
            // 思维链每 120ms touch 一次,全量转发:文本没变就不重设大文本节点
            const body = d.fullText || d.text;
            record.thinkingText = body;
            if (details.open && record.renderedFullText !== body) {
                const box = details.lastChild;
                const prev = record.renderedFullText || '';
                // 流式增长:只 appendData 新增尾巴,不整块重排几万字
                if (prev && body.length > prev.length && body.indexOf(prev) === 0
                    && box.firstChild && box.firstChild.nodeType === 3) {
                    box.firstChild.appendData(body.slice(prev.length));
                } else {
                    box.textContent = body;
                }
                record.renderedFullText = body;
            }
            return;
        }
        let parts = el.querySelector('.main');
        if (!parts) {
            const s = skeleton(d.kind);
            el.replaceChildren(s.row);
            s.main.append(s.actions, s.meta);
            parts = s.main;
            if (d.kind === 1)
                record.renderedLogo = (chrome.logo || '') + '|' + (chrome.logoDark || '');
        }
        // logo 迟到/换供应商:头像跟着重绘(skeleton 已就位,否则一直停在回退图标)
        if (d.kind === 1) {
            const logoKey = (chrome.logo || '') + '|' + (chrome.logoDark || '');
            if (record.renderedLogo !== logoKey) {
                record.renderedLogo = logoKey;
                fillAvatar(el.querySelector('.avatar'), 1);
            }
        }
        const content = parts.querySelector(':scope > .content');
        const preferLatex = mathMode === 'markdown' && !!d.preferLatex;
        // 历史消息里保存过的"📎 截图 …"行:图片本体已在气泡里,渲染时滤掉
        let shownText = d.text;
        if (d.kind === 0 && Array.isArray(d.images) && d.images.length) {
            const names = d.images.map(im => im.n || '').filter(Boolean);
            shownText = String(d.text).split('\n')
                .filter(line => !(line.includes('📎') && names.some(n => n && line.includes(n))))
                .join('\n');
        }
        if (record.renderedText !== shownText || record.renderedPreferLatex !== preferLatex || record.renderedMathMode !== mathMode) {
            if (d.kind === 0) content.textContent = shownText;
            else record.paintPromise = markdown(preferLatex ? window.msLatexPreference.normalize(d.text) : d.text, content);
            record.renderedText = shownText;
            record.renderedPreferLatex = preferLatex;
            record.renderedMathMode = mathMode;
            record.renderedImages = '';  // textContent 会清空内容,图片行必须重建
        }
        // 用户消息的图片附件(截图):显示原图
        const imgKey = (d.kind === 0 && Array.isArray(d.images))
            ? d.images.map(im => (im.n || '') + ':' + (im.src || '').length).join('|') : '';
        if (imgKey && record.renderedImages !== imgKey) {
            record.renderedImages = imgKey;
            let box = content.querySelector('.attach-imgs');
            if (!box) { box = document.createElement('div'); box.className = 'attach-imgs'; content.prepend(box); }
            box.replaceChildren();
            for (const im of d.images) {
                const img = document.createElement('img');
                img.className = 'attach-img'; img.src = im.src;
                img.alt = im.n || '图片'; img.title = im.n || '';
                box.append(img);
            }
        }
        content.classList.toggle('streaming', d.kind === 1 && !d.finalized);
        const actions = parts.querySelector('.actions'); actions.replaceChildren();
        if (d.kind === 0 || d.finalized) {
            actions.append(button('复制', 'copy'));
            if (d.kind === 0) actions.append(button('复制进询问框', 'askEdit'));
            if (d.kind === 1) {
                const b=button('重新生成', 'regenerate'); b.disabled=busy; actions.append(b);
                // 手动写入文档:把这条回复整体插入当前 Markdown 文档光标处
                // (PDF 标签不可用,由宿主校验并提示)
                const w=button('写入文档', 'writeDoc'); w.disabled=busy;
                w.title='把这条回复写入当前 Markdown 文档的光标处';
                actions.append(w);
            }
        }
        metaChips(parts.querySelector('.meta'), d.kind === 1 && d.finalized ? d.meta : '');
    }
    function scrollToBottom(force = false) {
        if (force) follow = true;
        requestAnimationFrame(() => {
            if (follow && !selectionActive())
                root.scrollTop = root.scrollHeight;
            latest.hidden = follow;
        });
    }
    /* ── chrome:顶栏 / 药丸 / 菜单 / 附件 ── */
    let lastLogoKey = null;
    let orbLogoKey = null;
    let lastModelSig = null;
    var menuPress = 0;        // 菜单内按下的指针数(按住期间禁止重建菜单)
    var menuRebuildWaiting = false;   // 按住期间被推迟的重建
    function applyChrome(c) {
        Object.assign(chrome, c);
        // logo 变化(迟到/切供应商):重绘全部 AI 消息头像
        const logoKey = (chrome.logo || '') + '|' + (chrome.logoDark || '');
        if (logoKey !== lastLogoKey) {
            const first = lastLogoKey === null;
            lastLogoKey = logoKey;
            if (!first)
                for (const r of records.values())
                    if (r.data && r.data.kind === 1) render(r);
        }
        // 品牌 orb(顶栏左上):跟随当前模型 logo,无 logo 回退星光图标
        const orbEl = document.querySelector('#orb');
        if (orbEl) {
            const oKey = logoKey + '|' + (chrome.logoKey || '');
            if (oKey !== orbLogoKey) {
                orbLogoKey = oKey;
                orbEl.classList.remove('haslogo', 'blackbg');
                orbEl.replaceChildren();
                if (chrome.logo) {
                    orbEl.classList.add('haslogo');
                    if (BLACK_BG.has(chrome.logoKey)) orbEl.classList.add('blackbg');
                    const addOrb = (cls, file) => {
                        if (!file) return;
                        const img = document.createElement('img');
                        img.className = cls; img.alt = '';
                        img.onerror = () => {
                            img.remove();
                            if (!orbEl.querySelector('img')) {
                                orbEl.classList.remove('haslogo', 'blackbg');
                                orbEl.innerHTML = '<i></i>';   // 双图失败 → 回星光
                            }
                        };
                        img.src = 'logos/' + encodeURIComponent(file);
                        orbEl.append(img);
                    };
                    addOrb('chl', chrome.logo);
                    addOrb('chd', chrome.logoDark);
                    if (!orbEl.querySelector('img'))
                        orbEl.innerHTML = '<i></i>';
                } else {
                    orbEl.innerHTML = '<i></i>';
                }
            }
        }
        document.body.classList.toggle('busy', busy);
        const brandModel = document.querySelector('#brandModel');
        const brandHint = document.querySelector('#brandHint');
        var capsHdr = (chrome.curBadges || []).slice();
        var ctxHdr = ctxOf(chrome.curModel || '');
        if (ctxHdr && capsHdr.indexOf(ctxHdr) < 0) capsHdr.push(ctxHdr);
        brandModel.textContent = chrome.hasProvider ? (stripCtx(chrome.modelText || 'AI 助手')
            + (busy ? ' · 生成中' : '')) : '未配置模型';
        if (chrome.hasProvider) appendCaps(brandModel, capsHdr);
        brandHint.textContent = chrome.hasProvider ? (busy ? '正在生成回复…' : '点击切换模型')
            : '点右上 ⚙ 打开模型设置';
        var capsPill = (chrome.curBadges || []).slice();
        var ctxPill = ctxOf(chrome.curModel || '');
        if (ctxPill && capsPill.indexOf(ctxPill) < 0) capsPill.push(ctxPill);
        document.querySelector('#pillModelText').textContent =
            chrome.hasProvider ? (chrome.curProvider + ' / ' + stripCtx(chrome.curModel)) : '未配置模型';
        (function () {
            var pill = document.querySelector('#pillModel');
            if (!pill) return;
            var chev = pill.querySelector('.chev');
            [].forEach.call(pill.querySelectorAll('.cap'), function (e) { e.remove(); });
            // 徽标:插在箭头前(紧跟文字)
            for (var i = capsPill.length - 1; i >= 0; --i) {
                var cap = capSpan(capsPill[i]);
                if (chev) pill.insertBefore(cap, chev);
                else pill.append(cap);
            }
            // 五角星 ↔ 供应商 logo:互斥显示的状态机(修"正方形堆积"
            // —— 旧逻辑在心跳推送里反复 insert/replace,且备份指针会被
            // logo tile 覆盖,导致星与方块同时出现)
            var star = pill.querySelector('.pi');
            if (chrome.logo) {
                if (pillKind !== 'logo' || pillLogoKey !== chrome.logoKey) {
                    var tile = logoTile(chrome.logo, chrome.logoDark, 'AI', 13, chrome.logoKey);
                    tile.classList.add('pi');
                    if (star) { pillStarBackup = star.tagName === 'svg' ? star : pillStarBackup; pill.replaceChild(tile, star); }
                    else pill.insertBefore(tile, pill.firstChild);
                    pillKind = 'logo';
                    pillLogoKey = chrome.logoKey || 'set';
                }
            } else if (pillKind === 'logo') {
                var t0 = pill.querySelector('.picon');
                if (t0) t0.remove();
                if (pillStarBackup) { pill.insertBefore(pillStarBackup, pill.firstChild); pillStarBackup = null; }
                pillKind = 'star';
            }
        })();
        const wm = WRITE_MODES.find(w => w.mode === chrome.writeMode) || WRITE_MODES[1];
        const writeText = document.querySelector('#pillWriteText');
        writeText.textContent = wm.label;
        document.querySelector('#pillWrite').dataset.mode = String(chrome.writeMode);
        renderAttachStrip();
        // 菜单开着时只在模型数据真正变化时才原位刷新,否则心跳推送会把它关掉;
        // 此前 fillModelMenu → openMenu 的切换语义会把开着的菜单"啪"地关掉
        if (menuOpenFor === 'model') {
            const sig = JSON.stringify([chrome.providers, chrome.curProvider, chrome.curModel,
                                        chrome.logo, chrome.logoDark, chrome.hasProvider]);
            if (sig !== lastModelSig) {
                lastModelSig = sig;
                // 菜单开着时绝不重建 DOM 子级:事件目标被替换是 Chromium
                // 渲染进程原生崩溃的触发点。内容等下次打开菜单时自然刷新。
            }
        }
    }
    function renderAttachStrip() {
        const strip = document.querySelector('#attachStrip');
        strip.replaceChildren();
        if (!chrome.attach.length) { strip.hidden = true; return; }
        strip.hidden = false;
        chrome.attach.forEach((a, i) => {
            const chip = document.createElement('span'); chip.className = 'attach-chip';
            if (a.kind === 'image' && a.thumb) {
                const img = document.createElement('img'); img.className = 'thumb'; img.src = a.thumb; img.alt = '';
                chip.append(img);
            } else {
                const ico = document.createElement('span'); ico.className = 'fico';
                ico.textContent = a.kind === 'image' ? '🖼' : '📄';
                chip.append(ico);
            }
            const nm = document.createElement('span'); nm.className = 'nm';
            nm.textContent = a.name; nm.title = a.name;
            const rm = document.createElement('button'); rm.className = 'rm'; rm.textContent = '✕';
            rm.title = '移除附件';
            rm.onclick = () => post({t:'chatRemoveAttach', kind:a.kind, index:i});
            chip.append(nm, rm); strip.append(chip);
        });
    }
    /* ── 下拉菜单 ── */
    let menuOpenFor = null;
    // 白色标品牌:需垫纯黑底才可见(Kimi/OpenAI/小米等)
    const BLACK_BG = new Set(['kimi', 'openai', 'xiaomimimo']);
    // 品牌 logo 块:明暗双图都进 DOM(CSS 按 data-theme 二选一)。有 logo 时
    // 无底色原样展示(白标品牌垫纯黑);双图都加载失败才露字母渐变兜底层。
    function logoTile(light, dark, letter, size, key) {
        const span = document.createElement('span');
        span.className = 'picon';
        span.style.width = span.style.height = size + 'px';
        const has = !!(light || dark);
        if (has) {
            span.classList.add('haslogo');
            if (BLACK_BG.has(key)) span.classList.add('blackbg');
            const fall = document.createElement('b');
            fall.className = 'pfall';
            fall.textContent = letter;
            span.append(fall);
            const add = (cls, file) => {
                if (!file) return;
                const img = document.createElement('img');
                img.className = cls;
                img.alt = '';
                img.onerror = () => {
                    img.remove();
                    if (!span.querySelector('img'))
                        span.classList.add('failed');  // 双图全失败 → 露出兜底层
                };
                img.src = 'logos/' + encodeURIComponent(file);
                span.append(img);
            };
            add('chl', light);
            add('chd', dark);
            return span;
        }
        // 无品牌:色相渐变字母
        span.style.fontSize = Math.round(size * .46) + 'px';
        let hash = 0;
        for (const ch of (letter || '?')) hash = (hash * 31 + ch.codePointAt(0)) >>> 0;
        const hue = hash % 360;
        span.style.background = `linear-gradient(135deg,hsl(${hue} 72% 58%),hsl(${(hue + 40) % 360} 72% 48%))`;
        span.textContent = letter;
        return span;
    }
    const API_BADGE = '<i class="apib">API</i>';
    document.addEventListener('pointerdown', function (e) {
        var panel = document.getElementById('menuPanel');
        if (panel && !panel.hidden && panel.contains(e.target)) { ++menuPress; window.__menuPressDepth = menuPress; }
    }, true);
    document.addEventListener('pointerup', function () {
        if (menuPress > 0) --menuPress;
        window.__menuPressDepth = menuPress;
        if (menuPress === 0) {
            var pend = window.__chatPendingPayload;
            window.__chatPendingPayload = null;
            if (pend) window.chatView && window.chatView.update(pend);

        }
    }, true);
    document.addEventListener('pointercancel', function () {
        if (menuPress > 0) --menuPress;
        menuRebuildWaiting = false;
    }, true);
    function closeMenu() {
        menuOpenFor = null;
        menuPress = 0;
        menuRebuildWaiting = false;
        const layer = document.querySelector('#menuLayer');
        layer.hidden = true;
        document.querySelectorAll('[aria-expanded]').forEach(el => el.removeAttribute('aria-expanded'));
    }
    function openMenu(forWhat, anchor, build, force) {
        const layer = document.querySelector('#menuLayer');
        const panel = document.querySelector('#menuPanel');
        if (!force && menuOpenFor === forWhat) { closeMenu(); return; }
        menuOpenFor = forWhat;
        panel.replaceChildren(); panel.classList.remove('mcols');
        build(panel);
        layer.hidden = false;
        anchor.setAttribute('aria-expanded', 'true');
        // 定位:锚点在下半屏 → 向上弹,否则向下
        const rect = anchor.getBoundingClientRect();
        panel.style.visibility = 'hidden'; panel.style.left = '0px'; panel.style.top = '0px';
        requestAnimationFrame(() => {
            const pw = panel.offsetWidth, ph = panel.offsetHeight;
            let x = Math.min(Math.max(8, rect.left + rect.width / 2 - pw / 2), innerWidth - pw - 8);
            let y, origin;
            if (rect.top > innerHeight / 2) { y = rect.top - ph - 8; origin = 'bottom'; }
            else { y = rect.bottom + 8; origin = 'top'; }
            panel.style.left = Math.round(x) + 'px';
            panel.style.top = Math.round(Math.max(8, y)) + 'px';
            panel.style.transformOrigin = origin + ' center';
            panel.style.visibility = 'visible';
        });
    }
    function menuItem(label, {checked = false, sub = '', danger = false, act} = {}) {
        const b = document.createElement('button');
        b.className = 'mi' + (danger ? ' danger' : '');
        b.setAttribute('role', 'menuitemradio');
        b.setAttribute('aria-checked', checked ? 'true' : 'false');
        const chk = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
        chk.setAttribute('class', 'chk'); chk.setAttribute('viewBox', '0 0 16 16');
        chk.innerHTML = '<path d="M3 8.5l3.2 3L13 4.5" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>';
        b.append(chk, document.createTextNode(label));
        if (sub) { const s = document.createElement('span'); s.className = 'sub'; s.textContent = sub; b.append(s); }
        b.onclick = () => { closeMenu(); act && act(); };
        return b;
    }
    const LEVEL_LABEL = { '': '关', low: '低', medium: '中', high: '高', max: '最高' };
    const levelName = (lv) => LEVEL_LABEL[lv] !== undefined ? LEVEL_LABEL[lv] : lv;
    function fillModelMenu(refreshIfOpen) {
        openMenu('model', document.querySelector('#pillModel'), panel => {
            const cols = document.createElement('div'); cols.className = 'mcols';
            const left = document.createElement('div'); left.className = 'mcol';
            const right = document.createElement('div'); right.className = 'mcol';
            left.append(Object.assign(document.createElement('div'),
                { className: 'mtitle', textContent: '我的模型' }));
            const avail = chrome.providers.filter(p => p.models && p.models.length);
            if (!avail.length)
                left.append(Object.assign(document.createElement('div'),
                    { className: 'mtitle', textContent: '(还没有可用模型)' }));
            let active = avail.some(p => p.name === chrome.curProvider)
                ? chrome.curProvider : (avail[0] && avail[0].name) || '';
            function showModels(providerName) {
                active = providerName;
                right.replaceChildren();
                const p = avail.find(x => x.name === providerName);
                if (!p) return;
                // 右栏头:图标 + 名称 + API 徽标
                const head = document.createElement('div'); head.className = 'mhead';
                head.append(logoTile(p.logo, p.logoDark, p.name.trim().charAt(0).toUpperCase() || '?', 20, p.key));
                const hn = document.createElement('span'); hn.className = 'nm'; hn.textContent = p.name;
                head.append(hn);
                head.insertAdjacentHTML('beforeend', API_BADGE);
                right.append(head);
                right.append(Object.assign(document.createElement('div'),
                    { className: 'mtitle', textContent: '模型' }));
                const cur = p.name === chrome.curProvider ? chrome.curModel : '';
                for (const m of p.models) {
                    const row = document.createElement('button');
                    row.className = 'mrow' + (m.id === cur ? ' on' : '');
                    row.setAttribute('role', 'menuitemradio');
                    row.setAttribute('aria-checked', m.id === cur ? 'true' : 'false');
                    const chk = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
                    chk.setAttribute('class', 'chk'); chk.setAttribute('viewBox', '0 0 16 16');
                    chk.innerHTML = '<path d="M3 8.5l3.2 3L13 4.5" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>';
                    const nm = document.createElement('span'); nm.className = 'nm'; nm.textContent = stripCtx(m.id); nm.title = m.id;
                    row.append(chk, nm);
                    var caps = (m.badges || []).slice();
                    var ctx = ctxOf(m.id);
                    if (ctx && caps.indexOf(ctx) < 0) caps.push(ctx);
                    for (var ci = 0; ci < caps.length; ++ci) row.append(capSpan(caps[ci]));
                    row.onclick = () => { closeMenu(); post({t:'chatPickModel', provider:providerName, model:m.id}); };
                    right.append(row);
                }
                // 思考强度:原生 range(浏览器原生控件,交互稳定性最高)
                right.append(Object.assign(document.createElement('div'), { className: 'msep' }));
                const levels = [''].concat(chrome.thinkLevels || []);
                const block = document.createElement('div'); block.className = 'think-block';
                const head2 = document.createElement('div'); head2.className = 'think-head';
                const t1 = document.createElement('span'); t1.textContent = '思考强度';
                const t2 = document.createElement('b'); t2.textContent = levelName(chrome.effort);
                head2.append(t1, t2); block.append(head2);
                const nlv = levels.length;
                const wrap = document.createElement('div'); wrap.className = 'trange-wrap';
                // 档位白点(纯装饰层,不拦截指针)
                const dots = document.createElement('div'); dots.className = 'trange-dots';
                for (let i = 0; i < nlv; i++) {
                    const d = document.createElement('i');
                    d.style.left = nlv > 1 ? 'calc(12px + (100% - 24px) * ' + (i / (nlv - 1)) + ')' : '12px';
                    dots.append(d);
                }
                // 最高档流动光带(装饰层,transform 动画)
                const flow = document.createElement('div'); flow.className = 'trange-flow';
                const range = document.createElement('input');
                range.type = 'range'; range.className = 'trange';
                range.min = '0'; range.max = String(Math.max(0, nlv - 1)); range.step = '1';
                let idx = levels.indexOf(chrome.effort);
                if (idx < 0) idx = nlv - 1;
                range.value = String(idx);
                const lay = () => {
                    const r = nlv > 1 ? idx / (nlv - 1) : 0;
                    wrap.style.setProperty('--pct', 'calc(12px + (100% - 24px) * ' + r + ')');
                    range.classList.toggle('off', idx === 0);
                    wrap.classList.toggle('max', nlv > 1 && idx === nlv - 1);
                    t2.textContent = levelName(levels[idx]);
                };
                lay();
                // 拖动中只更新视觉(input),松手才提交(change,原生控件语义)
                range.addEventListener('input', () => { idx = Number(range.value); lay(); });
                range.addEventListener('change', () => {
                    post({ t: 'chatSetEffort', level: levels[idx] });
                });
                wrap.append(dots, range, flow);
                block.append(wrap);
                right.append(block);
            }
            for (const p of avail) {
                const row = document.createElement('button');
                row.className = 'mrow' + (p.name === active ? ' on' : '');
                var t = logoTile(p.logo, p.logoDark, p.name.trim().charAt(0).toUpperCase() || '?', 20, p.key);
                if (p.key === 'openai') t.classList.add('bgdark');   // 白结垫黑底
                row.append(t);
                const nm = document.createElement('span'); nm.className = 'nm'; nm.textContent = p.name; nm.title = p.name;
                row.append(nm);
                row.insertAdjacentHTML('beforeend', API_BADGE);
                if (p.name === chrome.curProvider) {
                    const chk = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
                    chk.setAttribute('class', 'chk'); chk.setAttribute('viewBox', '0 0 16 16');
                    chk.innerHTML = '<path d="M3 8.5l3.2 3L13 4.5" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/>';
                    row.append(chk);
                }
                row.append(Object.assign(document.createElement('span'), {className:'arrow', textContent:'›'}));   // 样式见 chat.css .mrow .arrow(加大+靠右)
                row.onclick = () => showModels(p.name);
                left.append(row);
            }
            cols.append(left, right); panel.append(cols);
            panel.append(Object.assign(document.createElement('div'), {className:'msep'}));
            var mgmt = document.createElement('button');
            mgmt.className = 'mi center';
            mgmt.textContent = '管理模型';
            mgmt.onclick = () => post({t: 'chatManageModels'});
            panel.append(mgmt);
            showModels(active);
        });
    }
    function openWriteMenu() {
        openMenu('write', document.querySelector('#pillWrite'), panel => {
            const title = document.createElement('div'); title.className = 'mtitle';
            title.textContent = '写入模式'; panel.append(title);
            for (const w of WRITE_MODES)
                panel.append(menuItem(w.label + ' — ' + w.desc, {
                    checked: chrome.writeMode === w.mode,
                    act: () => post({t:'chatSetWrite', mode: w.mode})
                }));
        });
    }
    function openSettingsMenu(anchor) {
        openMenu('settings', anchor, panel => {
            panel.append(menuItem('模型设置', {act: () => post({t:'chatSettings'})}));
            panel.append(menuItem('AI 技能目录', {act: () => post({t:'chatSkills'})}));
            panel.append(Object.assign(document.createElement('div'), {className:'msep'}));
            panel.append(menuItem('导出对话', {act: () => post({t:'chatExport'})}));
        });
    }
    /* ── 输入区 ── */
    const inputHistory = [];
    let histIdx = -1, histDraft = '', composing = false;
    function autoSize() {
        input.style.height = 'auto';
        input.style.height = Math.min(input.scrollHeight, 168) + 'px';
    }
    function syncSendState() {
        const hasText = input.value.trim().length > 0;
        const hasAttach = chrome.attach.length > 0;
        sendBtn.disabled = !busy && !hasText && !hasAttach;
        sendBtn.classList.toggle('stop', busy);
        // SVGElement 没有 hidden 属性:必须走 HTML 的 hidden 属性,
        // 否则飞机图标不会隐藏(true 只挂在 JS 对象上)
        document.querySelector('#sendIcon').toggleAttribute('hidden', busy);
        document.querySelector('#stopIcon').hidden = !busy;
        sendBtn.title = busy ? '停止生成' : '发送';
    }
    function send(fromButton) {
        if (busy) {
            // 生成中:只有点击停止按钮才中断。Enter 直发曾与停止共用一个
            // 键位 —— 想追问的用户半截回答被冻结、打的问题直接消失
            if (fromButton) post({t:'chatStop'});
            else toast('正在生成中…点击 ■ 停止后重新发送');
            return;
        }
        const text = input.value.trim();
        const hasAttach = chrome.attach.length > 0;
        if (!text && !hasAttach) return;
        if (!chrome.hasProvider) {
            toast('没有连接服务器：请先配置模型');
            return;
        }
        if (text && (inputHistory.length === 0 || inputHistory[inputHistory.length - 1] !== text)) {
            inputHistory.push(text);
            if (inputHistory.length > 50) inputHistory.shift();
        }
        histIdx = -1; histDraft = '';
        input.value = ''; autoSize(); syncSendState();
        post({t:'chatAsk', text});
    }
    input.addEventListener('compositionstart', () => { composing = true; });
    input.addEventListener('compositionend', () => { composing = false; syncSendState(); });
    // 打字必须同步发送键状态:此前只调 autoSize,纯打字时按钮永远停在
    // 初始 disabled(灰)状态,鼠标点不动(Enter 直发掩盖了这个问题)
    input.addEventListener('input', () => { autoSize(); syncSendState(); });
    input.addEventListener('keydown', e => {
        if (e.key === 'Enter' && !e.shiftKey && !composing) {
            e.preventDefault();
            // 键盘 Enter 不承担"停止"职责(见 send);草稿保留,生成完
            // 后原样还在,不用重打
            send(false);
            return;
        }
        if (composing) return;
        if ((e.key === 'ArrowUp' || e.key === 'ArrowDown') && inputHistory.length) {
            const atStart = input.selectionStart === 0 && input.selectionEnd === 0;
            const atEnd = input.selectionStart === input.value.length && input.selectionEnd === input.value.length;
            if (e.key === 'ArrowUp' && (atStart || !input.value)) {
                if (histIdx < 0) histDraft = input.value;
                if (histIdx + 1 < inputHistory.length) {
                    ++histIdx;
                    input.value = inputHistory[inputHistory.length - 1 - histIdx];
                    input.setSelectionRange(input.value.length, input.value.length);
                    autoSize(); e.preventDefault();
                }
            } else if (e.key === 'ArrowDown' && histIdx >= 0) {
                --histIdx;
                input.value = histIdx < 0 ? histDraft : inputHistory[inputHistory.length - 1 - histIdx];
                input.setSelectionRange(input.value.length, input.value.length);
                autoSize(); e.preventDefault();
            }
        }
    });
    input.addEventListener('paste', e => {
        const items = e.clipboardData && e.clipboardData.items;
        if (!items) return;
        const images = [];
        for (const it of items) {
            if (it.kind === 'file' && /^image\/(png|jpeg|gif|webp)$/.test(it.type)) {
                const f = it.getAsFile();
                if (f) images.push(f);
            }
        }
        if (!images.length) return;
        e.preventDefault();
        // 超出上限的部分必须可见地拒绝:静默丢弃让用户以为全部粘贴成功
        if (images.length > 8)
            toast('一次最多粘贴 8 张图片,已忽略多余的 ' + (images.length - 8) + ' 张');
        images.slice(0, 8).forEach((f, i) => {
            const reader = new FileReader();
            reader.onload = () => {
                const comma = String(reader.result).indexOf(',');
                post({t:'chatAddImage', name: '截图 ' + new Date().toTimeString().slice(0,5) + (images.length > 1 ? '-' + (i+1) : ''),
                      mime: f.type, base64: String(reader.result).slice(comma + 1)});
            };
            reader.readAsDataURL(f);
        });
    });
    document.querySelector('#attachBtn').onclick = () => document.querySelector('#filePick').click();
    document.querySelector('#filePick').onchange = e => {
        for (const f of e.target.files) {
            const isImg = /\.(png|jpe?g|gif|webp|bmp)$/i.test(f.name);
            if (isImg) {
                if (f.size > 8 * 1024 * 1024) { toast('图片过大：单张最多 8 MB'); continue; }
                const reader = new FileReader();
                reader.onload = () => {
                    const comma = String(reader.result).indexOf(',');
                    const mime = f.type || 'image/png';
                    post({t:'chatAddImage', name: f.name, mime, base64: String(reader.result).slice(comma + 1)});
                };
                reader.readAsDataURL(f);
            } else {
                if (f.size > 256 * 1024) { toast('文本文件过大：最多 256 KB'); continue; }
                const reader = new FileReader();
                reader.onload = () => post({t:'chatAddText', name: f.name, text: String(reader.result)});
                reader.readAsText(f, 'utf-8');
            }
        }
        e.target.value = '';
    };
    // 按钮点击才能停止生成(鼠标路径);键盘 Enter 走 send(false) 只提示不中断
    sendBtn.onclick = () => send(true);
    /* ── 顶栏/药丸事件 ── */
    document.querySelector('#brand').onclick = () => { chrome.hasProvider ? fillModelMenu(false) : openSettingsMenu(document.querySelector('#brand')); };
    document.querySelector('#pillModel').onclick = () => { chrome.hasProvider ? fillModelMenu() : openSettingsMenu(document.querySelector('#pillModel')); };
    document.querySelector('#pillWrite').onclick = openWriteMenu;
    document.querySelector('[data-act="theme"]').onclick = () => post({t:'chatToggleTheme'});
    document.querySelector('[data-act="new"]').onclick = () => post({t:'chatNew'});
    document.querySelector('[data-act="settings"]').onclick = e => openSettingsMenu(e.currentTarget);
    document.querySelector('#menuLayer').addEventListener('mousedown', e => {
        if (e.target.id === 'menuLayer') closeMenu();
    });
    /* ── 英雄页 ── */
    function buildHero() {
        const hour = new Date().getHours();
        const greeting = hour < 6 ? '夜深了' : hour < 12 ? '上午好' : hour < 18 ? '下午好' : '晚上好';
        document.querySelector('#heroTitle').textContent = greeting + '，今天想写点什么？';
        const grid = document.querySelector('#heroGrid');
        grid.replaceChildren();
        for (const c of HERO_CARDS) {
            const card = document.createElement('button');
            card.className = 'hero-card';
            card.innerHTML = `<span class="hc-ico">${ICONS[c.ico]}</span><b></b><span class="hc-text"></span>`;
            card.querySelector('b').textContent = c.title;
            // 必须用专属类名取描述位:querySelector('span') 会命中图标容器,
            // 把描述写进 16px 的图标格 —— 整排卡片错位、字形竖排的根源
            card.querySelector('.hc-text').textContent = c.desc;
            card.onclick = () => {
                input.value = c.prompt; autoSize(); syncSendState();
                input.focus(); send();
            };
            card.onmousemove = e => {
                const r = card.getBoundingClientRect();
                card.style.setProperty('--mx', (e.clientX - r.left) + 'px');
                card.style.setProperty('--my', (e.clientY - r.top) + 'px');
            };
            grid.append(card);
        }
    }
    buildHero();
    /* ── 消息协议(C++ ChatWebView.update) ── */
    window.chatView = {
        scrollToBottom,
        setMathMode(mode) {
            const next = ['mathjax', 'dual'].indexOf(mode) >= 0 ? mode : 'markdown';
            if (mathMode === next) return;
            mathMode = next; window.msMathMode.setMode(next); window.msMathRenderer.invalidate();
            for (const record of records.values()) render(record);
            scrollToBottom();
        },
        setTheme(light) {
            try {
                if (!document.documentElement) return false;
                document.documentElement.dataset.theme = light ? 'light' : 'dark';
                chrome.light = !!light;
                const codeTheme = document.querySelector('#codeTheme');
                if (codeTheme)
                    codeTheme.href = `vditor/dist/js/highlight.js/styles/github${light?'':'-dark'}.min.css`;
                return true;
            } catch (_) {
                return false;
            }
        },
        setChrome(c) {
            if (typeof (c && c.busy) === 'boolean') busy = c.busy;
            applyChrome(c || {});
            syncSendState();
        },
        focusInput() { input.focus(); input.setSelectionRange(input.value.length, input.value.length); },
        setDraft(text) {
            input.value = text == null ? '' : String(text);
            autoSize(); syncSendState();
            input.focus(); input.setSelectionRange(input.value.length, input.value.length);
        },
        update(payload) {
            // 指针按住菜单(拖滑条)期间绝不做 DOM 更新:Chromium 在
            // 事件目标附近重绘/替换节点会原生崩溃。只保留最新包,松手应用
            if (window.__menuPressDepth > 0) {
                window.__chatPendingPayload = payload;
                return;
            }
            window.chatViewSequence = payload.sequence;
            if (payload.reset) { records.clear(); root.replaceChildren(); follow = true; }
            this.setMathMode(payload.mathMode);
            busy = payload.busy;
            document.body.classList.toggle('busy', busy);
            syncSendState();
            if (payload.chrome) applyChrome(payload.chrome);  // chrome 随 update 下发(重载后自动恢复)
            else applyChrome({});  // busy 变化刷新顶栏/按钮
            const theme = payload.light ? 'light' : 'dark';
            if (document.documentElement.dataset.theme !== theme) {
                document.documentElement.dataset.theme = theme;
                chrome.light = payload.light;
                document.querySelector('#codeTheme').href = `vditor/dist/js/highlight.js/styles/github${payload.light?'':'-dark'}.min.css`;
            }
            const empty = payload.count === 0;
            hero.hidden = !empty;
            root.hidden = empty;
            for (const [id,r] of records) if (id >= payload.count) { r.el.remove(); records.delete(id); }
            for (const data of payload.rows) {
                let r=records.get(data.id);
                if (!r) {
                    const el=document.createElement('article'); el.dataset.id=data.id;
                    r={el, data}; records.set(data.id,r); root.append(el);
                } else if (r.data.kind !== data.kind) {
                    r.el.replaceChildren();r.renderedText=undefined;
                }
                r.data=data;
                // 单行渲染异常不能拖垮整帧:否则一帧失败 → 宿主重建页面 →
                // 重新同步再失败,面板永远空白
                try { render(r); }
                catch (e) { post({ t: 'chatError', message: 'render id=' + data.id + ': ' + (e && e.message || e),
                    sequence: window.chatViewSequence ?? -1 }); }
            }
            // 思考块并入随后的回答(ChatGLM 式):折叠卡片收在回答正文上方、
            // 属于同一条消息;不再单独占一张卡片悬在消息流里。
            // 占位行隐藏(保留 id 供后续 meta 更新),details 搬进回答的 .main。
            for (const r of records.values()) {
                if (!r.data || r.data.kind !== 2 || !r.el.parentNode) continue;
                const next = r.el.nextElementSibling;
                const mergeable = next && next.classList.contains('assistant');
                if (!mergeable) {
                    // 重新生成:思考行复用了上一轮"已并入回答"的节点,
                    // 它的文章还带着 display:none。后一条回答已被删除,
                    // 不再满足并入条件 —— 必须恢复显示,否则正在思考/
                    // 连接中的提示完全不可见(用户以为点了没反应)
                    if (r.el.style.display === 'none') r.el.style.display = '';
                    continue;
                }
                const details = r.el.querySelector('details');
                const main = next.querySelector('.main');
                const content = main && main.querySelector(':scope > .content');
                if (details && main && content && details.parentNode !== main) {
                    main.insertBefore(details, content);
                    r.details = details;
                    r.el.style.display = 'none';
                }
            }
            root.querySelectorAll('[data-action="regenerate"]').forEach(b => { b.disabled=busy; });
            scrollToBottom();
            const ticket = ++paintTicket;
            Promise.all([...records.values()].map(r => r.paintPromise)).then(() =>
                window.msWaitForRender(root, () => window.msMathRenderer.pending(root))).then(() => {
                if (ticket === paintTicket) post({t:'chatRendered', count:records.size, sequence:payload.sequence});
            }, () => {
                if (ticket === paintTicket) post({t:'chatError', message:'Conversation rendering failed', sequence:payload.sequence});
            });
        }
    };
    window.addEventListener('scroll', () => {
        follow = root.scrollHeight - root.clientHeight - root.scrollTop < 60;
        latest.hidden = follow;
    }, {passive:true});
    root.addEventListener('scroll', () => {
        follow = root.scrollHeight - root.clientHeight - root.scrollTop < 60;
        latest.hidden = follow;
    }, {passive:true});
    latest.addEventListener('click', () => scrollToBottom(true));
    document.addEventListener('selectionchange', () => {
        if (!selectionActive()) for (const r of records.values()) if (r.pending) render(r);
    });
    document.addEventListener('click', e => {
        const link=e.target.closest('a');
        if (link) { e.preventDefault(); if (link.href) post({t:'chatLink',url:link.href}); return; }
        const b=e.target.closest('button'); if (!b) { context.hidden=true; return; }
        const record=records.get(Number(b.closest('article')?.dataset.id));
        switch (b.dataset.action) {
            case 'copy': copy(record.data.text); break;
            case 'askEdit':
                // 只把问题正文回填输入框,改完再发
                window.chatView.setDraft(record.data.text.replace(/\n+📎[^\n]*$/, ''));
                break;
            case 'copyCode': copy(b._copyText); break;
            case 'copyAll': copy(allMarkdown()); break;
            case 'copySelection': copy(b._copyText); break;
            case 'regenerate': post({t:'chatRegenerate',row:record.data.id}); break;
            case 'writeDoc': post({t:'chatWriteDoc',row:record.data.id}); break;
            case 'export': post({t:'chatExport'}); break;
        }
        context.hidden=true;
    });
    document.addEventListener('contextmenu', e => {
        if (e.target.closest('#messages') === null) return;
        e.preventDefault(); context.replaceChildren();
        const selected=getSelection().toString();
        const record=records.get(Number(e.target.closest('article')?.dataset.id));
        if (selected || record?.data.kind < 2) {
            const b=button(selected?'复制选中文字':'复制本条回复', 'copySelection');
            b.className='mi'; b._copyText=selected || record.data.text; context.append(b);
        }
        const all=button('复制全部对话','copyAll'); all.className='mi'; context.append(all);
        const exp=button('导出 Markdown','export'); exp.className='mi'; context.append(exp);
        context.hidden=false;
        context.style.left=Math.max(0,Math.min(e.clientX,innerWidth-context.offsetWidth-8))+'px';
        context.style.top=Math.max(0,Math.min(e.clientY,innerHeight-context.offsetHeight-8))+'px';
    });
    document.addEventListener('keydown', e => { if(e.key==='Escape') { context.hidden=true; closeMenu(); } });
    applyChrome({});
    syncSendState();
    // 默认主题交给 CSS :root(dark)与宿主引导脚本:这里无条件写 dark 会把
    // 宿主为浅色用户注入的 msChatInitialTheme 覆盖回去,首帧闪深色
    if (!window.msChatInitialTheme)
        document.documentElement.dataset.theme = 'dark';
    post({t:'chatReady'});
})();
