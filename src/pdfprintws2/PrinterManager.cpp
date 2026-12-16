// PrinterManager.cpp — 打印机枚举、能力查询与驱动属性对话框。
// 数据全部来自真实系统(EnumPrinters/GetPrinter/DeviceCapabilities),
// 状态无法可靠读取时显示"状态未知",不伪造。

#include "PrinterManager.h"

#include <QApplication>
#include <algorithm>
#include <memory>
#include <cstdlib>
#include <cstring>

#include <windows.h>

namespace {

struct Caps {
    QString port;
    DWORD status = 0;
    bool valid = false;
    QStringList papers;
    std::vector<LONG> paperCodes;
    std::vector<QSizeF> paperSizes;   // mm
    bool duplex = false;
    bool color = false;
    DWORD defaultPaperCode = 0;
};

Caps caps(const QString &printer)
{
    Caps c;
    HANDLE h = nullptr;
    if (!OpenPrinterW((LPWSTR)printer.utf16(), &h, nullptr))
        return c;
    // PORT(PRINTER_INFO_2)+默认纸张
    DWORD need = 0, got = 0;
    GetPrinterW(h, 2, nullptr, 0, &need);
    std::vector<BYTE> piBuf(need ? need : 1);
    if (GetPrinterW(h, 2, piBuf.data(), (DWORD)piBuf.size(), &got) && got >= sizeof(PRINTER_INFO_2W)) {
        auto *pi = reinterpret_cast<PRINTER_INFO_2W *>(piBuf.data());
        c.valid = true;
        c.port = QString::fromWCharArray(pi->pPortName);
        c.status = pi->Status;
        if (pi->pDevMode) c.defaultPaperCode = pi->pDevMode->dmPaperSize;
    }
    ClosePrinter(h);

    const std::wstring dev = printer.toStdWString();
    const std::wstring port = c.port.toStdWString();
    auto dcount = [&](DWORD cap) { return (int)DeviceCapabilitiesW(dev.c_str(), port.c_str(), cap, nullptr, nullptr); };

    int n = dcount(DC_PAPERNAMES);
    if (n > 0) {
        std::vector<wchar_t> names((size_t)n * 64);
        std::vector<WORD> codes((size_t)n);
        std::vector<POINT> sizes((size_t)n);
        DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERNAMES, names.data(), nullptr);
        DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERS, (wchar_t *)codes.data(), nullptr);
        DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERSIZE, (wchar_t *)sizes.data(), nullptr);
        for (int i = 0; i < n; ++i) {
            c.papers << QString::fromWCharArray(names.data() + (size_t)i * 64);
            c.paperCodes.push_back(codes[(size_t)i]);
            c.paperSizes.emplace_back(sizes[(size_t)i].x / 10.0, sizes[(size_t)i].y / 10.0);
        }
    }
    c.duplex = dcount(DC_DUPLEX) > 0;
    c.color = dcount(DC_COLORDEVICE) == 1;
    return c;
}

QString statusTextOf(DWORD status)
{
    if (status == 0) return QStringLiteral("就绪");
    // 具体原因优先于笼统的 ERROR/BUSY:卡纸/缺纸被笼统状态遮住会误导用户
    if (status & PRINTER_STATUS_PAPER_JAM) return QStringLiteral("纸张卡住");
    if (status & PRINTER_STATUS_PAPER_OUT) return QStringLiteral("缺纸");
    if (status & PRINTER_STATUS_OFFLINE) return QStringLiteral("离线");
    if (status & PRINTER_STATUS_DOOR_OPEN) return QStringLiteral("舱门打开");
    if (status & PRINTER_STATUS_TONER_LOW) return QStringLiteral("墨粉不足");
    if (status & PRINTER_STATUS_ERROR) return QStringLiteral("错误");
    if (status & (PRINTER_STATUS_PRINTING | PRINTER_STATUS_IO_ACTIVE | PRINTER_STATUS_BUSY)) return QStringLiteral("忙碌");
    return QStringLiteral("状态未知");
}

} // namespace

namespace Pws {

QStringList PrinterManager::printerNames()
{
    QStringList out;
    DWORD need = 0, got = 0;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    EnumPrintersW(flags, nullptr, 2, nullptr, 0, &need, &got);
    std::vector<BYTE> buf(need ? need : 1);
    if (!EnumPrintersW(flags, nullptr, 2, buf.data(), (DWORD)buf.size(), &need, &got))
        return out;
    auto *pi = reinterpret_cast<PRINTER_INFO_2W *>(buf.data());
    for (DWORD i = 0; i < got; ++i)
        out << QString::fromWCharArray(pi[i].pPrinterName);
    return out;
}

QString PrinterManager::defaultPrinterName()
{
    wchar_t name[256] = {};
    DWORD size = 256;
    GetDefaultPrinterW(name, &size);
    return QString::fromWCharArray(name);
}

PrinterInfo PrinterManager::query(const QString &printer)
{
    PrinterInfo info;
    info.name = printer;
    const Caps c = caps(printer);
    info.valid = c.valid;
    for(int i=0;i<c.papers.size();++i) info.paperSizesMm.insert(c.papers[i],c.paperSizes[i]);
    info.port = c.port;
    info.duplexCapable = c.duplex;
    info.colorCapable = c.color;
    info.paperNames = c.papers;
    info.status = c.status;
    info.statusText = c.valid ? statusTextOf(c.status) : QStringLiteral("状态未知");
    // 默认纸张
    for (int i = 0; i < (int)c.paperCodes.size(); ++i)
        if (c.paperCodes[i] == (LONG)c.defaultPaperCode) {
            info.defaultPaper = c.papers[i];
            break;
        }
    return info;
}

QStringList PrinterManager::paperNames(const QString &printer) { return caps(printer).papers; }

QString PrinterManager::defaultPaperName(const QString &printer)
{
    const Caps c = caps(printer);
    for (int i = 0; i < (int)c.paperCodes.size(); ++i)
        if (c.paperCodes[i] == (LONG)c.defaultPaperCode)
            return c.papers.at(i);
    return QString();
}

QSizeF PrinterManager::paperSizeMm(const QString &printer, const QString &paperName)
{
    const Caps c = caps(printer);
    for (int i = 0; i < (int)c.papers.size(); ++i)
        if (c.papers[i] == paperName)
            return c.paperSizes[i];
    return QSizeF(210, 297);
}

bool PrinterManager::duplexSupported(const QString &printer) { return caps(printer).duplex; }

bool PrinterManager::showDriverDialog(const QString &printer, bool landscape, quintptr owner,
                                      bool *landscapeOut, QString *paperOut, int *duplexOut,
                                      QByteArray *driverSettings, int *colorOut, int *qualityOut)
{
    // DEVMODE 克隆 + DM_IN_PROMPT 驱动对话框(图二),属主窗口保证前台
    HANDLE h = nullptr;
    if (!OpenPrinterW((LPWSTR)printer.utf16(), &h, nullptr))
        return false;
    LONG need = DocumentPropertiesW(nullptr, h, (LPWSTR)printer.utf16(), nullptr, nullptr, 0);
    if (need <= 0) { ClosePrinter(h); return false; }
    std::unique_ptr<DEVMODEW,decltype(&std::free)> dm((DEVMODEW *)malloc(need),&std::free);
    if (!dm || DocumentPropertiesW(nullptr, h, (LPWSTR)printer.utf16(), dm.get(), nullptr, DM_OUT_BUFFER) != IDOK) {
        ClosePrinter(h); return false;
    }
    if(driverSettings && driverSettings->size()>=int(sizeof(DEVMODEW))) {
        DEVMODEW saved{};std::memcpy(&saved,driverSettings->constData(),sizeof(saved));
        if(saved.dmSize>=sizeof(DEVMODEW) && saved.dmSize+saved.dmDriverExtra<=driverSettings->size() && driverSettings->size()<=need)
            std::memcpy(dm.get(),driverSettings->constData(),size_t(driverSettings->size()));
    }
    const Caps initial=caps(printer);
    for(int i=0;i<initial.papers.size();++i)if(initial.papers[i]==*paperOut){dm->dmPaperSize=short(initial.paperCodes[i]);dm->dmFields&=~(DM_PAPERLENGTH|DM_PAPERWIDTH);dm->dmFields|=DM_PAPERSIZE;break;}
    if(duplexOut){dm->dmDuplex=*duplexOut==1?DMDUP_VERTICAL:*duplexOut==2?DMDUP_HORIZONTAL:DMDUP_SIMPLEX;dm->dmFields|=DM_DUPLEX;}
    if(colorOut){dm->dmColor=*colorOut==0?DMCOLOR_COLOR:DMCOLOR_MONOCHROME;dm->dmFields|=DM_COLOR;}
    dm->dmOrientation = landscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    dm->dmFields |= DM_ORIENTATION;
    HWND hwnd = owner ? reinterpret_cast<HWND>(owner) : nullptr;
    const LONG rc = DocumentPropertiesW(hwnd, h, (LPWSTR)printer.utf16(),
                                        dm.get(), dm.get(), DM_IN_PROMPT | DM_OUT_BUFFER);
    ClosePrinter(h);
    if (rc != IDOK) return false;

    if(driverSettings)*driverSettings=QByteArray(reinterpret_cast<const char *>(dm.get()),need);
    if(colorOut)*colorOut=dm->dmColor==DMCOLOR_MONOCHROME?1:0;
    if(qualityOut)*qualityOut=dm->dmPrintQuality==DMRES_DRAFT?0:dm->dmPrintQuality==DMRES_HIGH?2:1;
    const Caps c = caps(printer);
    *landscapeOut = dm->dmOrientation == DMORIENT_LANDSCAPE;
    for (int i = 0; i < (int)c.paperCodes.size(); ++i)
        if (c.paperCodes[i] == dm->dmPaperSize) { *paperOut = c.papers[i]; break; }
    *duplexOut = dm->dmDuplex == DMDUP_VERTICAL ? 1 : dm->dmDuplex == DMDUP_HORIZONTAL ? 2 : 0;
    return true;
}

} // namespace Pws
