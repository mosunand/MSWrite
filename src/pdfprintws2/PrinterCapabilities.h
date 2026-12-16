#pragma once
// PrinterCapabilities.h — 打印机能力摘要(由 PrinterManager::query 填充)。

#include <QString>
#include <QStringList>

namespace Pws {

struct PrinterCapabilities {
    QString name;
    QString statusText;        // 就绪/离线/忙碌/错误/状态未知
    bool duplexCapable = false;
    bool colorCapable = false;
    QStringList paperNames;
    QString defaultPaper;

    // "A4 | 支持双面 | 彩色" 式能力摘要
    QString summary() const
    {
        QStringList parts;
        if (!defaultPaper.isEmpty())
            parts << defaultPaper;
        if (duplexCapable)
            parts << QStringLiteral("支持双面");
        if (colorCapable)
            parts << QStringLiteral("彩色");
        else
            parts << QStringLiteral("黑白");
        return parts.join(QStringLiteral(" | "));
    }
};

} // namespace Pws
