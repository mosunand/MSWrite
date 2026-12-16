// PrintController.cpp — GDI 打印执行:DEVMODE 应用 + 栅格化出图。
// 质量策略:按驱动实际设备像素分区渲染，避免低分辨率整页图片再放大。
// 逐张纸 StartPage/EndPage;份数软件逐份;自动双面交 DEVMODE 由驱动翻面,
// 手动双面由控制器拆成两遍(全部正面 → 放纸 → 全部背面)。

#include "PrintController.h"
#include "PrintPageRenderer.h"
#include <QPdfWriter>
#include <QSaveFile>
#include <QPageSize>
#include <QPageLayout>

#include <QPdfDocument>
#include <QImage>
#include <QDebug>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <memory>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <windows.h>

namespace {

struct DevModeHolder {
    std::unique_ptr<DEVMODEW,decltype(&std::free)> dm{nullptr,&std::free};
    bool ok = false;
    QString err;
};

DevModeHolder fetchDevmode(const QString &printer)
{
    DevModeHolder out;
    HANDLE h = nullptr;
    if (!OpenPrinterW((LPWSTR)printer.utf16(), &h, nullptr)) {
        out.err = QStringLiteral("无法连接打印机队列");
        return out;
    }
    LONG need = DocumentPropertiesW(nullptr, h, (LPWSTR)printer.utf16(), nullptr, nullptr, 0);
    if (need <= 0) {
        ClosePrinter(h);
        out.err = QStringLiteral("无法读取打印机能力");
        return out;
    }
    out.dm.reset((DEVMODEW *)malloc((size_t)need));
    if (!out.dm || DocumentPropertiesW(nullptr, h, (LPWSTR)printer.utf16(),
                                       out.dm.get(), nullptr, DM_OUT_BUFFER) != IDOK) {
        ClosePrinter(h);
        out.dm.reset();
        out.err = QStringLiteral("无法读取打印机设置");
        return out;
    }
    ClosePrinter(h);
    out.ok = true;
    return out;
}

// QImage 直送 GDI。兼容性策略:
//  - 目标尺寸缩放先在 Qt 侧完成(SmoothTransformation),驱动只做 1:1 拷贝,
//    避免 HALFTONE/自定义拉伸在部分驱动(如 Print to PDF)上输出黑块;
//  - Format_RGB32(无 alpha 通道) + 底上行(正 biHeight),老驱动最稳。
bool blit(HDC hdc, const QImage &img, const QRect &dstPx)
{
    if (dstPx.isEmpty() || img.isNull() || img.size()!=dstPx.size()) return false;
    QImage src = img.convertToFormat(QImage::Format_RGB32);
    // Each supplied band already matches the printer pixel grid exactly.
    const QImage flipped = src.mirrored(false, true);   // GDI 默认底上行

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = flipped.width();
    bi.bmiHeader.biHeight = flipped.height();           // 正值 = bottom-up
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    // StartPage 会把拉伸模式重置为 BLACKONWHITE(src AND dst → 全黑),
    // 因此每次 blit 都要显式设置;COLORONCOLOR 在 1:1 时无副作用。
    SetStretchBltMode(hdc, COLORONCOLOR);
    const int rc = StretchDIBits(hdc, dstPx.x(), dstPx.y(), dstPx.width(), dstPx.height(),
                                 0, 0, flipped.width(), flipped.height(),
                                 flipped.constBits(), &bi, DIB_RGB_COLORS, SRCCOPY);
    return rc!=GDI_ERROR && rc>0;
}

// 一遍打印 = 若干张纸,每张纸一组页(0-based,按 N-up 顺序)
using Pass = std::vector<std::vector<int>>;

} // namespace

namespace Pws {

bool PrintController::run(QPdfDocument *doc, const PrintSettings &st,
                          const SheetPlan &plan, const QString &defaultPaper,
                          const ProgressFn &progress, const ReloadFn &reload,
                          QString *err, quint32 *jobOut)
{
    Q_UNUSED(defaultPaper);
    auto fail = [&](const QString &m) { if (err) *err = m; return false; };
    if (!doc || doc->pageCount() <= 0 || plan.sheets.empty()) return fail(QStringLiteral("没有可打印的内容"));
    if (st.printerName.isEmpty()) return fail(QStringLiteral("未选择打印机"));

    if (st.duplex == Duplex::Manual) {
        PrintSettings sideSettings=st;sideSettings.duplex=Duplex::Simplex;sideSettings.copies=1;
        SheetPlan front,back;
        for(const auto &sheet:plan.sheets) { front.sheets.push_back({sheet.pages,{},false}); }
        const bool anyBack=std::any_of(plan.sheets.begin(),plan.sheets.end(),[](const auto &sheet){return sheet.hasBack;});
        if(anyBack)for(auto it=plan.sheets.rbegin();it!=plan.sheets.rend();++it) back.sheets.push_back({it->hasBack?it->backPages:std::vector<int>{}, {}, false});
        // 注意:这里的 copy 循环是真实功能(copies>1 时逐份重复正反两遍,
        // sideSettings.copies 已置 1),与 simplex 路径那个恒 1 次的脚手架
        // 循环不是一回事 —— 切勿当死代码删除
        for(int copy=0;copy<qMax(1,st.copies);++copy) {
            // 进度连续化:递归 run() 各自从 0 计数,直接透传 progress 会
            // "放纸后从零重来"。按面数拼成一条 0→正面+反面的进度
            int baseDone = 0;
            const int faceTotal = int(front.sheets.size() + back.sheets.size());
            const auto sideProgress = [&progress, &baseDone, faceTotal](int done, int) {
                return progress ? progress(baseDone + done, faceTotal) : true;
            };
            if(!run(doc,sideSettings,front,defaultPaper,sideProgress,nullptr,err,jobOut)) return false;
            baseDone += int(front.sheets.size());
            if(!back.sheets.empty()) {
                if(!reload || !reload()) return fail(QStringLiteral("已取消"));
                if(!run(doc,sideSettings,back,defaultPaper,sideProgress,nullptr,err,jobOut)) return false;
            }
        }
        return true;
    }
    // ── DEVMODE:默认克隆 + 面板设置覆盖 ──
    DevModeHolder holder = fetchDevmode(st.printerName);
    if (!holder.ok) return fail(holder.err);
    if(!st.driverSettings.isEmpty()) {
        if(st.driverSettings.size()<int(sizeof(DEVMODEW)))return fail(QStringLiteral("打印机属性数据不完整，请重新打开打印机属性。"));
        DEVMODEW saved{};std::memcpy(&saved,st.driverSettings.constData(),sizeof(saved));
        if(saved.dmSize<sizeof(DEVMODEW) || saved.dmSize+saved.dmDriverExtra>st.driverSettings.size())return fail(QStringLiteral("打印机属性数据无效。"));
        holder.dm.reset(static_cast<DEVMODEW *>(std::malloc(size_t(st.driverSettings.size()))));
        if(!holder.dm)return fail(QStringLiteral("无法分配打印机设置。"));
        std::memcpy(holder.dm.get(),st.driverSettings.constData(),size_t(st.driverSettings.size()));
    }
    DEVMODEW *dm = holder.dm.get();

    dm->dmOrientation = st.landscape ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    dm->dmFields |= DM_ORIENTATION;

    if (!st.paperName.isEmpty()) {
        // 纸张名 → 驱动纸张码。必须用真实端口查询能力:部分驱动对空端口
        // 返回 -1(与 PrinterManager::caps 同一坑),查不到就静默按驱动
        // 当前纸出纸,用户选了 B5/Letter 却拿到默认纸
        const std::wstring dev = st.printerName.toStdWString();
        QString portName;
        HANDLE hTmp = nullptr;
        if (OpenPrinterW((LPWSTR)st.printerName.utf16(), &hTmp, nullptr)) {
            DWORD need2 = 0, got2 = 0;
            GetPrinterW(hTmp, 2, nullptr, 0, &need2);
            std::vector<BYTE> piBuf(need2 ? need2 : 1);
            if (GetPrinterW(hTmp, 2, piBuf.data(), (DWORD)piBuf.size(), &got2)
                && got2 >= sizeof(PRINTER_INFO_2W)) {
                portName = QString::fromWCharArray(
                    reinterpret_cast<PRINTER_INFO_2W *>(piBuf.data())->pPortName);
            }
            ClosePrinter(hTmp);
        }
        const std::wstring port = portName.toStdWString();
        const int n = (int)DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERNAMES, nullptr, nullptr);
        if (n > 0) {
            std::vector<wchar_t> names((size_t)n * 64);
            std::vector<WORD> codes((size_t)n);
            std::vector<POINT> sizes((size_t)n);
            DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERNAMES, names.data(), nullptr);
            DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERS, (wchar_t *)codes.data(), nullptr);
            DeviceCapabilitiesW(dev.c_str(), port.c_str(), DC_PAPERSIZE, (wchar_t *)sizes.data(), nullptr);
            bool matched = false;
            for (int i = 0; i < n; ++i) {
                if (QString::fromWCharArray(names.data() + (size_t)i * 64) == st.paperName) {
                    dm->dmPaperSize = (short)codes[(size_t)i];
                    // Named media uses the driver's dimensions. Length/width override it.
                    dm->dmFields &= ~(DM_PAPERLENGTH | DM_PAPERWIDTH);
                    dm->dmFields |= DM_PAPERSIZE;
                    matched = true;
                    break;
                }
            }
            if (!matched)
                qWarning() << "Mswrite: 打印纸张名未匹配驱动纸码,按驱动默认纸出:" << st.paperName;
        } else {
            qWarning() << "Mswrite: 打印机能力查询失败(端口" << portName
                       << "),纸张设置未生效:" << st.paperName;
        }
    }

    // 自动双面由 DEVMODE 交驱动翻面;手动双面由控制器分两遍
    if (st.duplex != Duplex::Manual) {
        if (st.duplex == Duplex::LongEdge)
            dm->dmDuplex = DMDUP_VERTICAL;
        else if (st.duplex == Duplex::ShortEdge)
            dm->dmDuplex = DMDUP_HORIZONTAL;
        else
            dm->dmDuplex = DMDUP_SIMPLEX;
    } else {
        dm->dmDuplex = DMDUP_SIMPLEX;   // 手动双面:两遍都是单面
    }
    dm->dmFields |= DM_DUPLEX;

    dm->dmFields |= DM_COLOR;
    dm->dmColor = st.color == ColorMode::Grayscale ? DMCOLOR_MONOCHROME : DMCOLOR_COLOR;
    // Standard retains the driver's explicit DPI and private normal settings.
    // Symbolic quality must not be mixed with a leftover explicit Y DPI.
    if(st.quality!=Quality::Standard || dm->dmPrintQuality==DMRES_DRAFT || dm->dmPrintQuality==DMRES_LOW){
        dm->dmPrintQuality=st.quality==Quality::Draft?DMRES_DRAFT:st.quality==Quality::High?DMRES_HIGH:DMRES_MEDIUM;
        dm->dmFields|=DM_PRINTQUALITY;dm->dmFields&=~DM_YRESOLUTION;dm->dmYResolution=0;
    }
    dm->dmCopies = 1;                 // 份数软件逐份(避免驱动重复)
    dm->dmFields |= DM_COPIES;
    dm->dmCollate = DMCOLLATE_FALSE;  // 软件层顺序天然逐份
    dm->dmFields |= DM_COLLATE;

    // One ordered face list for copies, collation and automatic duplex.
    const bool automaticDuplex=st.duplex==Duplex::LongEdge || st.duplex==Duplex::ShortEdge;
    const std::vector<Pass> passes{buildPrintFaceSequence(plan,st.copies,st.collate,automaticDuplex)};
    const int totalSheets=int(passes.front().size());
    // ── GDI 作业 ──
    HDC hdc = CreateDCW(L"WINSPOOL", (LPCWSTR)st.printerName.utf16(), nullptr, dm);
    if (!hdc) return fail(QStringLiteral("无法连接打印机(检查设备状态)"));

    const int dpiX = GetDeviceCaps(hdc, LOGPIXELSX);
    const int dpiY = GetDeviceCaps(hdc, LOGPIXELSY);
    const int sheetW = GetDeviceCaps(hdc, PHYSICALWIDTH);
    const int sheetH = GetDeviceCaps(hdc, PHYSICALHEIGHT);
    if(dpiX<=0 || dpiY<=0 || sheetW<=0 || sheetH<=0){DeleteDC(hdc);return fail(QStringLiteral("打印机返回了无效的分辨率或纸张尺寸。"));}
    qInfo("MSWrite print device raster: %d x %d DPI, %d x %d pixels, quality %d",dpiX,dpiY,sheetW,sheetH,int(st.quality));

    DOCINFOW di{};
    di.cbSize = sizeof(di);
    const QString jobName = QStringLiteral("Mswrite — %1").arg(
        st.docTitle.isEmpty() ? QStringLiteral("文档") : st.docTitle);
    di.lpszDocName = (LPCWSTR)jobName.utf16();
    if (!st.outputFile.isEmpty())
        di.lpszOutput = (LPCWSTR)st.outputFile.utf16();

    const int jobId = StartDocW(hdc, &di);
    if (jobId <= 0) {
        DeleteDC(hdc);
        return fail(QStringLiteral("打印作业启动失败(检查打印机状态)"));
    }
    if (jobOut) *jobOut = (quint32)jobId;

    // ── 逐张纸出图 ──
    int done = 0;
    bool cancelled = false, gdiFailed = false;
    QString gdiErr;
    // 份数已在 face 序列展开(buildPrintFaceSequence),设备层 dmCopies=1:
    // 这层 copy 循环恒为 1 次,是脚手架残留 —— 切勿把上界改成 st.copies,
    // 那会整篇重复打印;真要支持设备份数应改 face 序列
    for (int copy = 0; copy < 1 && !cancelled && !gdiFailed; ++copy) {
        for (size_t pi = 0; pi < passes.size() && !cancelled && !gdiFailed; ++pi) {
            for (const auto &group : passes[pi]) {
                if (progress && !progress(done, totalSheets)) { cancelled = true; break; }
                if (StartPage(hdc) <= 0) { gdiFailed = true; gdiErr = QStringLiteral("StartPage 失败"); break; }

                // 整页在 Qt 侧合成(白底 + 边距空白 + 各单元内容),
                // 单次全页 blit:不依赖驱动的带缓冲初始色,也不留未绘制区域。
                const QSizeF paperMm(sheetW * 25.4 / dpiX, sheetH * 25.4 / dpiY);
                const QSize pixels(sheetW,sheetH);
                for(int y=0;y<sheetH;y+=printBandHeight(sheetW)){
                    if(progress && !progress(done,totalSheets)){cancelled=true;break;}
                    const QRect band(0,y,sheetW,qMin(printBandHeight(sheetW),sheetH-y));
                    QImage pageImg=renderPrintBand(doc,group,st,pixels,paperMm,band,&gdiErr);
                    if(pageImg.isNull()){gdiFailed=true;break;}
                    if(!blit(hdc,pageImg,QRect(-GetDeviceCaps(hdc,PHYSICALOFFSETX),y-GetDeviceCaps(hdc,PHYSICALOFFSETY),band.width(),band.height()))){gdiFailed=true;gdiErr=QStringLiteral("打印图像提交失败。");break;}
                }
                if(cancelled || gdiFailed)break;
                if (EndPage(hdc) <= 0) { gdiFailed = true; gdiErr = QStringLiteral("EndPage 失败"); break; }
                ++done;
                if (progress) progress(done, totalSheets);
            }
            // 手动双面:第一遍结束 → 提示放纸
            if (!cancelled && !gdiFailed && passes.size() > 1 && pi + 1 < passes.size() && reload) {
                if (!reload()) { cancelled = true; break; }
            }
        }
    }

    if (cancelled || gdiFailed) AbortDoc(hdc);
    else if (EndDoc(hdc) <= 0) { gdiFailed = true; gdiErr = QStringLiteral("提交打印作业失败"); }
    DeleteDC(hdc);

    if (cancelled) return fail(QStringLiteral("已取消"));
    if (gdiFailed) return fail(gdiErr.isEmpty() ? QStringLiteral("打印过程中出错") : gdiErr);
    return true;
}

bool PrintController::exportPdf(QPdfDocument *doc, const PrintSettings &st,
                              const SheetPlan &plan, const ProgressFn &progress, QString *err)
{
    auto fail=[&](const QString &message) { if(err)*err=message; return false; };
    if(!doc || doc->pageCount()<=0 || plan.sheets.empty()) return fail(QStringLiteral("没有可导出的页面"));
    QSaveFile output(st.outputFile);
    if(!output.open(QIODevice::WriteOnly)) return fail(output.errorString());
    {
        QPdfWriter writer(&output);
        writer.setTitle(st.docTitle); writer.setCreator(QStringLiteral("Mswrite"));
        writer.setResolution(printPdfDpi(st.quality));
        QSizeF mm=st.paperSizeMm;
        if(st.landscape && mm.width()<mm.height()) mm.transpose();
        writer.setPageSize(QPageSize(mm,QPageSize::Millimeter));
        writer.setPageMargins(QMarginsF(0,0,0,0),QPageLayout::Millimeter);
        QPainter painter(&writer);
        painter.setRenderHint(QPainter::LosslessImageRendering,true);
        if(!painter.isActive()) return fail(QStringLiteral("无法创建 PDF"));
        int done=0;
        // Export a single document; copies and physical reloading are printer operations.
        for(const auto &sheet:plan.sheets) {
            std::vector<std::vector<int>> sides{sheet.pages};
            if(sheet.hasBack) sides.push_back(sheet.backPages);
            for(const auto &side:sides) {
                if(progress && !progress(done,plan.totalSheets)) return fail(QStringLiteral("已取消"));
                if(done && !writer.newPage()) return fail(QStringLiteral("PDF 写入失败"));
                for(int y=0;y<writer.height();y+=printBandHeight(writer.width())){
                    if(progress && !progress(done,plan.totalSheets))return fail(QStringLiteral("已取消"));
                    const QRect band(0,y,writer.width(),qMin(printBandHeight(writer.width()),writer.height()-y));
                    QString renderError;QImage image=renderPrintBand(doc,side,st,QSize(writer.width(),writer.height()),mm,band,&renderError);
                    if(image.isNull())return fail(renderError);
                    painter.drawImage(band.topLeft(),image);
                }
                ++done;
            }
        }
        painter.end();
    }
    return output.commit() || fail(output.errorString());
}

} // namespace Pws
