// ToolTextStream 回归:流式工具参数可能在任意位置切断。
// 重点覆盖"键/冒号/开引号跨帧"导致的 `{` 泄漏(用户文档里每个 Insert
// 调用多一行 `{`、流式文本永远匹配不上最终参数的根因)。
#include "ai/ToolTextStream.h"

#include <QByteArray>
#include <QString>
#include <QTextStream>

static int g_fail = 0;

static void check(const char *name, bool ok, const QString &detail = QString())
{
    QTextStream out(stdout);
    if (ok) {
        out << "PASS " << name << "\n";
    } else {
        ++g_fail;
        out << "FAIL " << name;
        if (!detail.isNull()) out << " | " << detail;
        out << "\n";
    }
}

int main()
{
    // 1. 冒号与开引号分属不同帧:此前会把 `{` 当正文吐出
    {
        ToolTextStream s;
        check("split-after-colon/first", s.feed("{\"text\":", false).isEmpty(),
              s.text());
        check("split-after-colon/quote+body", s.feed("\"## 标题", false) == QStringLiteral("## 标题"),
              s.text());
        check("split-after-colon/close", s.feed("\"}", false).isEmpty(), s.text());
        check("split-after-colon/full", s.text() == QStringLiteral("## 标题"), s.text());
    }
    // 2. 键本身跨帧
    {
        ToolTextStream s;
        check("split-key/first", s.feed("{\"te", false).isEmpty(), s.text());
        check("split-key/rest", s.feed("xt\":\"正文\"}", false) == QStringLiteral("正文"), s.text());
    }
    // 3. JSON 转义:引号/换行/反斜杠
    {
        ToolTextStream s;
        s.feed("{\"text\":\"a\\\"b\\nc\\\\d\"}", false);
        check("escapes", s.text() == QStringLiteral("a\"b\nc\\d"), s.text());
    }
    // 4. UTF-8 多字节字符跨帧(中 = E4 B8 AD)
    {
        ToolTextStream s;
        s.feed(QByteArray("{\"text\":\"\xE4\xB8", 11), false);
        const QString added = s.feed(QByteArray("\xAD\"}", 3), false);
        check("utf8-split", added == QStringLiteral("中") && s.text() == QStringLiteral("中"),
              s.text());
    }
    // 5. \uXXXX 转义
    {
        ToolTextStream s;
        s.feed("{\"text\":\"\\u4e2d\\u6587\"}", false);
        check("unicode-escape", s.text() == QStringLiteral("中文"), s.text());
    }
    // 6. 累计帧(replace=true):整体替换,不重复
    {
        ToolTextStream s;
        check("replace/first", s.feed("{\"text\":\"abc\"}", true) == QStringLiteral("abc"), s.text());
        check("replace/second", s.feed("{\"text\":\"abcdef\"}", true) == QStringLiteral("abcdef"), s.text());
        check("replace/text", s.text() == QStringLiteral("abcdef"), s.text());
    }
    // 7. 收尾引号之后不再吐字
    {
        ToolTextStream s;
        s.feed("{\"text\":\"abc\"}", false);
        check("after-close", s.feed("{\"other\":\"xxx\"}", false).isEmpty(), s.text());
        check("after-close/text", s.text() == QStringLiteral("abc"), s.text());
    }
    return g_fail ? 1 : 0;
}
