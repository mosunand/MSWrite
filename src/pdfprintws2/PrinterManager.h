#pragma once
// PrinterManager.h — 打印机发现与能力查询(win32 打印假脱机 API)。

#include <QString>
#include <QHash>
#include <QByteArray>
#include <QStringList>
#include <QSizeF>
#include <QtGlobal>

namespace Pws {

struct PrinterInfo {
    bool valid = false;
    QHash<QString,QSizeF> paperSizesMm;
    QString name;
    QString port;
    bool isDefault = false;
    bool duplexCapable = false;
    bool colorCapable = false;
    QStringList paperNames;
    QStringList largePapers;    // 大于 A4 的纸张(能力摘要用,可空)
    quint32 status = 0;         // PRINTER_STATUS_* 原始值
    QString statusText;         // 就绪/离线/忙碌/错误/状态未知
    QString defaultPaper;       // 驱动默认纸张名

    // "A4 | 支持双面 | 彩色" 式能力摘要
    QString summary() const
    {
        QStringList parts;
        if (!defaultPaper.isEmpty()) parts << defaultPaper;
        if (duplexCapable) parts << QStringLiteral("支持双面");
        parts << (colorCapable ? QStringLiteral("彩色") : QStringLiteral("黑白"));
        return parts.join(QStringLiteral(" | "));
    }
};

class PrinterManager {
public:
    static QStringList printerNames();
    static QString defaultPrinterName();
    static PrinterInfo query(const QString &printer);
    static QStringList paperNames(const QString &printer);
    static QString defaultPaperName(const QString &printer);   // 驱动默认纸张名
    static QSizeF paperSizeMm(const QString &printer, const QString &paperName); // 未知名→A4
    static bool duplexSupported(const QString &printer);
    // 打开驱动属性对话框(属主窗口保证前台)。用户确定 → 回填,取消 → false。
    static bool showDriverDialog(const QString &printer, bool landscape, quintptr owner,
                                 bool *landscapeOut, QString *paperOut, int *duplexOut,
                                 QByteArray *driverSettings=nullptr, int *colorOut=nullptr, int *qualityOut=nullptr);
};

} // namespace Pws
