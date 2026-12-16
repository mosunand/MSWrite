#pragma once
// ai/ProviderLogos.h — 供应商品牌 logo 解析。
// 素材约定(docs/logo,随 resources/web/logos 分发):文件名无 (1) 后缀=浅色用,
// 带 (1) 后缀=深色用;只有一只时浅色/深色共用。识别不到品牌时返回空串,
// 调用方回退到生成的字母图标。key→文件名映射保持用户原始命名
// (K-color.png / K.png 两族 + 各自的 (1) 深色变体)。

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPixmap>
#include <QString>
#include <QStringList>

class ProviderLogos {
public:
    // 品牌 key:按供应商名与模型 id 里的品牌词识别(名字优先级高于模型)
    static QString keyFor(const QString &name, const QStringList &modelIds)
    {
        static const struct { const char *key; const char *tokens; } table[] = {
            { "deepseek",   "deepseek ds-" },          // DS-中转
            { "zhipu",      "zhipu glm bigmodel 智谱" }, // zcode(glm-5.3)、bigmodel-api
            { "openai",     "openai gpt chatgpt" },     // Horizon(gpt-6-astra)、GPT
            { "claude",     "claude" },
            { "kimi",       "kimi moonshot" },
            { "doubao",     "doubao 豆包" },
            { "grok",       "grok xai" },
            { "hunyuan",    "hunyuan 腾讯 tencent hy3" },
            { "minimax",    "minimax abab" },
            { "stepfun",    "stepfun 阶跃 step-" },
            { "copilot",    "copilot github" },
            { "microsoft",  "microsoft azure" },
            { "xiaomimimo", "xiaomi mimo 小米" },
        };
        const QString hay = (name + QLatin1Char(' ') + modelIds.join(QLatin1Char(' '))).toLower();
        for (const auto &row : table) {
            const QStringList toks = QString::fromUtf8(row.tokens).split(QLatin1Char(' '), Qt::SkipEmptyParts);
            for (const QString &t : toks)
                if (hay.contains(t))
                    return QLatin1String(row.key);
        }
        return QString();
    }

    // 单模型 id 的品牌 key(药丸/行 logo 按「当前选用的模型」走)
    static QString keyForModel(const QString &modelId)
    {
        return keyFor(QString(), QStringList{ modelId });
    }

    static QString dir()
    {
        const QString exe = QCoreApplication::applicationDirPath()
                            + QStringLiteral("/resources/web/logos");
        if (QDir(exe).exists())
            return exe;
#ifdef MSWRITE_SOURCE_DIR
        const QString src = QStringLiteral(MSWRITE_SOURCE_DIR)
                            + QStringLiteral("/resources/web/logos");
        if (QDir(src).exists())
            return src;
#endif
        return QString();
    }

    // openai.png = 白结+深底:生成一份抠掉深底的 openai-knock.png
    // (白结+透明),供菜单黑圆角垫/配置页小图标使用。幂等,文件缺失或过期才生成
    static void ensureOpenAiKnock()
    {
        const QString dir = ProviderLogos::dir();
        if (dir.isEmpty()) return;
        const QDir d(dir);
        const QString src = d.filePath(QStringLiteral("openai.png"));
        const QString dst = d.filePath(QStringLiteral("openai-knock.png"));
        QFileInfo srcInfo(src);
        if (!srcInfo.exists()) return;
        QFileInfo dstInfo(dst);
        if (dstInfo.exists() && dstInfo.lastModified() >= srcInfo.lastModified()) return;
        QPixmap pm(src);
        if (pm.isNull()) return;
        QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
        if (img.isNull()) return;
        const QRgb bg = img.pixel(0, 0);
        for (int y = 0; y < img.height(); ++y) {
            QRgb *px = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int diff = qAbs(qRed(px[x]) - qRed(bg)) + qAbs(qGreen(px[x]) - qGreen(bg))
                                 + qAbs(qBlue(px[x]) - qBlue(bg));
                if (diff < 90) px[x] = 0;
            }
        }
        QPixmap::fromImage(img).save(dst, "PNG");
    }

    // dark=true 优先带 (1) 的深色文件;一侧缺失时用另一侧兜底;返回文件名(不含目录)
    static QString file(const QString &key, bool dark)
    {
        if (key.isEmpty())
            return {};
        const QString d = dir();
        if (d.isEmpty())
            return {};
        QStringList order;
        const QStringList darkNames = {
            QStringLiteral("%1-color (1).png"), QStringLiteral("%1 (1).png") };
        const QStringList lightNames = {
            QStringLiteral("%1-color.png"), QStringLiteral("%1.png") };
        if (dark)
            order << darkNames << lightNames;
        else
            order << lightNames << darkNames;
        for (const QString &pattern : order) {
            const QString n = pattern.arg(key);
            if (QFile::exists(d + QLatin1Char('/') + n))
                return n;
        }
        return QString();
    }
};
