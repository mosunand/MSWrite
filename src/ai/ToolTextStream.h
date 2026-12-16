// 流式写入:从工具参数(部分 JSON)中增量提取 "text" 字段。
// 参数按字节流到达,可能在任何位置切断(含 UTF-8 多字节 / JSON 转义),
// 因此只在序列完整时消费,并保存扫描位置避免重复解析。
// 独立成头文件:解码边界条件多(键/冒号/开引号跨帧、转义跨帧、UTF-8
// 跨帧),由 scripts/tests/test-tool-stream.cpp 做回归。
#ifndef MSWRITE_TOOLTEXTSTREAM_H
#define MSWRITE_TOOLTEXTSTREAM_H

#include <QByteArray>
#include <QString>
#include <QChar>

class ToolTextStream {
public:
    // 返回本次新增的已解码文本(replace=true:整体替换,用于 Gemini/Responses)
    QString feed(const QByteArray &data, bool replace)
    {
        if (replace) {
            raw_.clear(); scanPos_ = 0; keyPos_ = -1; text_.clear(); done_ = false; started_ = false;
        }
        raw_ += data;
        if (keyPos_ < 0) {
            keyPos_ = raw_.indexOf("\"text\"");
            if (keyPos_ < 0)
                return {};                       // 参数还没到 "text" 键
        }
        if (!started_) {
            // 键、冒号、开引号必须都到齐才算进入正文。此前 keyPos_ 一找到
            // 就置位,若冒号/开引号还没下发,下一次 feed 会跳过初始化、
            // 从 raw_ 第 0 字节开始解码 —— 把 `{` 当正文写进文档,还会
            // 停在 JSON 的第一个引号上,导致流式文本永远匹配不上最终参数
            // (用户文档里每个 Insert 调用多一行 `{`)
            const int colon = raw_.indexOf(':', keyPos_ + 6);
            if (colon < 0)
                return {};
            const int quote = raw_.indexOf('"', colon + 1);
            if (quote < 0)
                return {};
            scanPos_ = quote + 1;
            started_ = true;
        }
        QString added;
        while (scanPos_ < raw_.size() && !done_) {
            const char c = raw_.at(scanPos_);
            if (c == '"') { done_ = true; ++scanPos_; break; }
            if (c == '\\') {
                if (scanPos_ + 1 >= raw_.size())
                    break;                       // 等转义序列到齐
                const char e = raw_.at(scanPos_ + 1);
                if (e == 'u') {
                    if (scanPos_ + 6 > raw_.size())
                        break;                   // \uXXXX 未到齐
                    const uint u = hex4(scanPos_ + 2);
                    if (u == 0xFFFFFFFFu) { scanPos_ += 2; continue; } // 畸形序列:跳过
                    uint cp = u;
                    int need = 6;
                    if (u >= 0xD800u && u <= 0xDBFFu) {
                        if (scanPos_ + 12 > raw_.size())
                            break;               // 等代理对的后半
                        if (raw_.at(scanPos_ + 6) == '\\' && raw_.at(scanPos_ + 7) == 'u') {
                            const uint lo = hex4(scanPos_ + 8);
                            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + ((u - 0xD800u) << 10) + (lo - 0xDC00u);
                                need = 12;
                            }
                        }
                    }
                    if (cp > 0xFFFFu) {
                        // Qt 的 high/lowSurrogate 期望【完整码点】(内部自带
                        // -0x10000 偏置):传减过的值会双重相减,emoji 高代理
                        // 算错变乱码
                        added += QChar(QChar::highSurrogate(cp));
                        added += QChar(QChar::lowSurrogate(cp));
                    } else {
                        added += QChar(ushort(cp));
                    }
                    scanPos_ += need;
                    continue;
                }
                switch (e) {
                case 'n': added += QLatin1Char('\n'); break;
                case 't': added += QLatin1Char('\t'); break;
                case 'r': added += QLatin1Char('\r'); break;
                case 'b': added += QLatin1Char('\b'); break;
                case 'f': added += QLatin1Char('\f'); break;
                default:  added += QChar::fromLatin1(e); break; // \" \\ \/ 等
                }
                scanPos_ += 2;
                continue;
            }
            // 普通字节段:只消费完整的 UTF-8 序列(流可能在字符中间切断)
            const int start = scanPos_;
            while (scanPos_ < raw_.size()) {
                const auto b = static_cast<unsigned char>(raw_.at(scanPos_));
                if (b == '"' || b == '\\')
                    break;
                int need = 1;
                if (b >= 0xF0) need = 4;
                else if (b >= 0xE0) need = 3;
                else if (b >= 0xC0) need = 2;
                if (scanPos_ + need > raw_.size())
                    break;                       // 多字节字符未完整,等下一段
                scanPos_ += need;
            }
            if (scanPos_ > start)
                added += QString::fromUtf8(raw_.mid(start, scanPos_ - start));
            else
                break;
        }
        text_ += added;
        return added;
    }
    const QString &text() const { return text_; }

private:
    uint hex4(int at) const
    {
        uint v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = raw_.at(at + i);
            int d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return 0xFFFFFFFFu;
            v = v * 16u + uint(d);
        }
        return v;
    }

    QByteArray raw_;
    int scanPos_ = 0;
    int keyPos_ = -1;
    bool started_ = false;
    bool done_ = false;
    QString text_;
};

#endif // MSWRITE_TOOLTEXTSTREAM_H
