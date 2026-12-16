(function (root) {
    'use strict';
    function validMath(body) {
        if (!body.trim()) return false;
        if (!root.katex) return true;
        try { root.katex.renderToString(body, { throwOnError: true }); return true; }
        catch (_) { return false; }
    }
    function edits(source, convertCode = true, decodeMath = false) {
        const changes = [];
        function display(body) {
            const formula = /^\$\$(?!\$)([\s\S]+?)\$\$$/.exec(body.trim());
            return formula && !formula[1].includes('$$') && validMath(formula[1])
                ? '$$\n' + formula[1].trim() + '\n$$' : null;
        }
        // Fences and inline code are literal unless a complete fence contains
        // only one valid display formula. Delimiter lengths must match.
        function inline(text, offset) {
            let masked = text.replace(/^[^\n]*/gm, line => /^(?: {4}|\t)/.test(quoted(line).text)
                ? ' '.repeat(line.length) : line);
            masked = masked.replace(/(?<!`)(`+)(?!`)([\s\S]*?)(?<!`)\1(?!`)/g, (match, ticks, body, index) => {
                const math = display(body);
                if (math && convertCode) {
                    // 引用块里的 `$$…$$` 不转换:display 是块级,强行换行会
                    // 逃出引用块并劈裂段落(fence 路径有逐行加前缀,这里没有)
                    const lineStart = text.lastIndexOf('\n', index) + 1;
                    if (quoted(text.slice(lineStart, index)).prefix)
                        return ' '.repeat(match.length);
                    changes.push({ start:offset+index, end:offset+index+match.length,
                        text:'\n\n'+math+'\n\n' });
                }
                return ' '.repeat(match.length);
            });
            masked = masked.replace(/(?<![\\$])(\${1,2})(?!\$)[\s\S]*?(?<![\\$])\1(?!\$)/g,
                match => ' '.repeat(match.length));
            if (decodeMath) {
                // HTML2Md inserts zero-width guards around HTML <strong>.
                // They prevent emphasis around an inline formula from parsing.
                // Remove only this paired guard on the rich clipboard path.
                const guardedStrong = /\u200b\*\*(?!\*)([^\r\n]+?)\*\*(?!\*)\u200b/g;
                let guarded;
                while ((guarded = guardedStrong.exec(masked))) {
                    const start = guarded.index, end = start + guarded[0].length;
                    if (!text.slice(start + 3, end - 3).trim()) continue;
                    changes.push({ start:offset+start, end:offset+start+1, text:'' });
                    changes.push({ start:offset+end-1, end:offset+end, text:'' });
                }
                const strong = /(?<![\\*])\\\*\\\*([^\r\n]+?)\\\*\\\*(?!\*)/g;
                let emphasis;
                while ((emphasis = strong.exec(masked))) {
                    const start = emphasis.index, end = start + emphasis[0].length;
                    const body = text.slice(start + 4, end - 4);
                    if (!body.trim()) continue;
                    // Change only the delimiters so math edits inside bold
                    // text remain independent and keep their original offsets.
                    changes.push({ start:offset+start,
                        end:offset+start+4, text:'**' });
                    changes.push({ start:offset+end-4,
                        end:offset+end, text:'**' });
                }
            }
            const pair = /(?<![\\$])(\\{1,2})\$([^$\r\n]+?)\1\$(?![$\w])/g;
            let match;
            while ((match = pair.exec(masked))) {
                // HTML2Md also escapes underscores and LaTeX backslashes.
                // Decode them only for rich-text math, never literal code.
                const body = decodeMath ? match[2].replace(/\\([!"#$%&'()*+,\-./:;<=>?@[\\\]^_`{|}~])/g, '$1') : match[2];
                if (validMath(body)) changes.push({ start: offset + match.index,
                    end: offset + match.index + match[0].length, text: '$' + body + '$' });
            }
            // 富文本路径的 display 公式:HTML2Md 把 $$x$$ 转义成 \$\$x\$\$,
            // 上面 pair 的体内不允许 $,吃不到 —— 单独还原为 $$ 块
            const disp = /(?<![\\$])\\\$\\\$([^$\r\n]+?)\\\$\\\$(?!\$)/g;
            while ((match = disp.exec(masked))) {
                // display 是块级:引用/列表/缩进容器内不转换(会逃出容器,
                // 劈裂结构) —— 与 code-span 分支同策略
                const lineStart = text.lastIndexOf('\n', match.index) + 1;
                const head = text.slice(lineStart, match.index);
                if (/^\s{0,3}>/.test(head) || /^\s*(?:[-+*]|\d{1,9}[.)])\s/.test(head)
                    || /^ {4}/.test(head))
                    continue;
                const body = decodeMath
                    ? match[1].replace(/\\([!"#$%&'()*+,\-./:;<=>?@[\\\]^_`{|}~])/g, '$1')
                    : match[1];
                if (validMath(body)) changes.push({ start: offset + match.index,
                    end: offset + match.index + match[0].length,
                    text: '$$\n' + body + '\n$$' });
            }
        }
        const lines = source.match(/[^\n]*\n|[^\n]+$/g) || [];
        function quoted(line) {
            let prefix = '', marker;
            while ((marker = /^ {0,3}>[ \t]?/.exec(line))) {
                prefix += marker[0]; line = line.slice(marker[0].length);
            }
            return { prefix, depth:(prefix.match(/>/g) || []).length, text:line };
        }
        let offset = 0, proseStart = 0;
        for (let i = 0; i < lines.length; i++) {
            const first = quoted(lines[i]);
            const opening = /^ {0,3}(`{3,}|~{3,})[^\n]*\n?$/.exec(first.text);
            if (opening) {
                inline(source.slice(proseStart, offset), proseStart);
                // \r? 必须:文件是 CRLF 时(readFile 保真不归一)闭合围栏
                // 永远匹配不上,围栏后的全部修复会静默失效
                const closing = new RegExp('^ {0,3}' + opening[1][0] + '{' + opening[1].length + ',}[ \\t]*\\r?\\n?$');
                let j = i + 1;
                while (j < lines.length) {
                    const line = quoted(lines[j]);
                    if (line.depth === first.depth && closing.test(line.text)) break;
                    j++;
                }
                if (j === lines.length) return changes.sort((a,b) => a.start-b.start);
                const length = lines.slice(i, j + 1).join('').length;
                const fenceIndent = /^ */.exec(first.text)[0];   // 围栏行自身缩进(列表内)
                const bodyLines = lines.slice(i + 1, j).map(quoted);
                const body = bodyLines.every(line => line.depth === first.depth)
                    ? bodyLines.map(line => line.text).join('').trim() : '';
                const formula = display(body);
                if (formula && convertCode)
                    changes.push({ start: offset, end: offset + length,
                        text: formula.split('\n').map(line => first.prefix + fenceIndent + line).join('\n')
                            + (lines[j].endsWith('\n') ? '\n' : '') });
                offset += length; proseStart = offset; i = j;
            } else {
                offset += lines[i].length;
            }
        }
        inline(source.slice(proseStart), proseStart);
        return changes.sort((a,b) => a.start-b.start);
    }
    function changes(source, previous) {
        let start = 0, end = source.length;
        if (typeof previous === 'string') {
            while (start < previous.length && start < source.length && previous[start] === source[start]) start++;
            let a = previous.length, b = source.length;
            while (a > start && b > start && previous[a - 1] === source[b - 1]) { a--; b--; }
            end = b;
            if (start === end) return [];
        }
        return edits(source).filter(change => change.start < end && change.end > start);
    }
    function normalize(source, previous) {
        const pending = changes(source, previous);
        for (let i = pending.length - 1; i >= 0; i--) {
            const change = pending[i];
            source = source.slice(0, change.start) + change.text + source.slice(change.end);
        }
        return source;
    }
    function normalizeClipboard(source, preferLatex) {
        const pending = edits(source, !!preferLatex, true);
        for (let i = pending.length - 1; i >= 0; i--) {
            const change = pending[i];
            source = source.slice(0, change.start) + change.text + source.slice(change.end);
        }
        return source;
    }
    const api = { normalize, edits, changes, normalizeClipboard };
    root.msLatexPreference = api;
    if (typeof module !== 'undefined') module.exports = api;
})(typeof window === 'undefined' ? globalThis : window);
