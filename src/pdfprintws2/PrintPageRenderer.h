#pragma once
#include "PrintSettings.h"
#include <QPdfDocument>
#include <QImage>
#include <QPainter>
#include <QTransform>
#include <QPdfDocumentRenderOptions>
#include <limits>
#include <vector>
#include <cmath>
namespace Pws {
struct PrintPlacement {QRectF cell,content;bool rotated=false;};
inline PrintPlacement placePrintPage(QSizeF points,const PrintSettings &st,QSize pixels,QSizeF paperMm,int index) {
    PrintPlacement placed;if(points.isEmpty() || paperMm.isEmpty())return placed;
    const double unitX=pixels.width()/paperMm.width(),unitY=pixels.height()/paperMm.height();
    const double margin=st.marginPreset==MarginPreset::None?0:st.marginPreset==MarginPreset::Narrow?12.7:25.4;
    MarginsMm m{margin,margin,margin,margin};if(st.marginPreset==MarginPreset::Custom)m=st.customMargins;
    QRectF area(m.left*unitX,m.top*unitY,pixels.width()-(m.left+m.right)*unitX,pixels.height()-(m.top+m.bottom)*unitY);if(area.isEmpty())return placed;
    int cols=1,rows=1;switch(st.pagesPerSheet){case 2:cols=2;break;case 4:cols=rows=2;break;case 6:cols=3;rows=2;break;case 9:cols=rows=3;break;case 16:cols=rows=4;break;}
    placed.cell=QRectF(area.x()+(index%cols)*area.width()/cols,area.y()+(index/cols)*area.height()/rows,area.width()/cols,area.height()/rows);
    QSizeF natural(points.width()/72*25.4*unitX,points.height()/72*25.4*unitY);
    placed.rotated=st.autoRotate && ((natural.width()>natural.height())!=(placed.cell.width()>placed.cell.height()));if(placed.rotated)natural.transpose();
    const double fit=qMin(placed.cell.width()/natural.width(),placed.cell.height()/natural.height());
    const double scale=st.scaleMode==ScaleMode::FitPrintable?fit:st.scaleMode==ScaleMode::ShrinkLarge?qMin(1.,fit):st.scaleMode==ScaleMode::Custom?st.customScalePercent/100.:1.;
    const QSizeF size=natural*scale;QPointF origin=placed.cell.topLeft();if(st.autoCenter)origin+=QPointF((placed.cell.width()-size.width())/2,(placed.cell.height()-size.height())/2);placed.content=QRectF(origin,size);return placed;
}
inline bool printSideWouldClip(QPdfDocument *doc,const std::vector<int> &pages,const PrintSettings &st,QSizeF paperMm) {
    const QSize testPixels(qRound(paperMm.width()*10),qRound(paperMm.height()*10));
    for(int i=0;i<int(pages.size());++i){const auto p=placePrintPage(doc->pagePointSize(pages[i]),st,testPixels,paperMm,i);if(!p.cell.adjusted(-.5,-.5,.5,.5).contains(p.content))return true;}return false;
}
inline QImage renderPrintSide(QPdfDocument *doc,const std::vector<int> &pages,const PrintSettings &st,QSize pixels,QSizeF paperMm) {
    QImage result(pixels,QImage::Format_RGB32);result.fill(Qt::white);QPainter painter(&result);painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for(int i=0;i<int(pages.size()) && i<qMax(1,st.pagesPerSheet);++i){auto placement=placePrintPage(doc->pagePointSize(pages[i]),st,pixels,paperMm,i);if(placement.content.isEmpty())continue;
        QSize requested(qMax(1,qRound(placement.rotated?placement.content.height():placement.content.width())),qMax(1,qRound(placement.rotated?placement.content.width():placement.content.height())));if(requested.width()>5000 || requested.height()>5000)requested.scale(QSize(5000,5000),Qt::KeepAspectRatio);
        QImage image=doc->render(pages[i],requested);if(image.isNull())continue;if(placement.rotated)image=image.transformed(QTransform().rotate(90));
        if(st.color==ColorMode::Grayscale){QImage opaque(image.size(),QImage::Format_RGB32);opaque.fill(Qt::white);{QPainter white(&opaque);white.drawImage(0,0,image);}image=opaque.convertToFormat(QImage::Format_Grayscale8);}
        painter.save();painter.setClipRect(placement.cell);painter.drawImage(placement.content,image);painter.restore();
    }return result;
}
// Render only a device-pixel band; source pages retain the full target scale.
// Preview's image-size budget must never limit physical print resolution.
inline QImage renderPrintBand(QPdfDocument *doc,const std::vector<int> &pages,const PrintSettings &st,
                             QSize fullPixels,QSizeF paperMm,QRect band,QString *error=nullptr) {
    auto fail=[&](const QString &message){if(error)*error=message;return QImage();};
    if(!doc || fullPixels.isEmpty() || band.isEmpty() || !QRect(QPoint(),fullPixels).contains(band))return fail(QStringLiteral("打印分区尺寸无效。"));
    QImage result(band.size(),QImage::Format_RGB32);if(result.isNull())return fail(QStringLiteral("无法分配打印分区内存。"));result.fill(Qt::white);
    QPainter painter(&result);painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for(int i=0;i<int(pages.size()) && i<qMax(1,st.pagesPerSheet);++i){
        if(pages[i]<0 || pages[i]>=doc->pageCount())return fail(QStringLiteral("打印页码无效。"));
        const auto placed=placePrintPage(doc->pagePointSize(pages[i]),st,fullPixels,paperMm,i);
        if(placed.content.isEmpty())return fail(QStringLiteral("打印页面尺寸无效。"));
        const QRectF visible=placed.content.intersected(placed.cell).intersected(QRectF(band));if(visible.isEmpty())continue;
        const QSizeF requested=placed.rotated?QSizeF(placed.content.height(),placed.content.width()):placed.content.size();
        if(requested.width()>std::numeric_limits<int>::max()-4 || requested.height()>std::numeric_limits<int>::max()-4)return fail(QStringLiteral("打印缩放比例过大。"));
        const QSize scaled(qMax(1,qCeil(requested.width())),qMax(1,qCeil(requested.height())));
        QTransform map;
        if(placed.rotated){map.translate(placed.content.right(),placed.content.top());map.rotate(90);map.scale(placed.content.height()/scaled.width(),placed.content.width()/scaled.height());}
        else {map.translate(placed.content.left(),placed.content.top());map.scale(placed.content.width()/scaled.width(),placed.content.height()/scaled.height());}
        const QRect source=map.inverted().mapRect(visible).toAlignedRect().adjusted(-1,-1,1,1).intersected(QRect(QPoint(),scaled));
        if(source.isEmpty())continue;
        QPdfDocumentRenderOptions options;options.setScaledSize(scaled);
        // Qt 6.8.3 uses QRect::right/bottom (inclusive) for the matrix extent.
        // The extra endpoint keeps its matrix exactly at the requested scale.
        options.setScaledClipRect(QRect(source.topLeft(),source.size()+QSize(1,1)));
        QImage image=doc->render(pages[i],source.size(),options);
        if(image.isNull())return fail(QStringLiteral("PDF 页面渲染失败，已停止打印。"));
        if(st.color==ColorMode::Grayscale){QImage white(image.size(),QImage::Format_RGB32);white.fill(Qt::white);{QPainter p(&white);p.drawImage(0,0,image);}image=white.convertToFormat(QImage::Format_Grayscale8);}
        painter.save();painter.translate(-band.topLeft());painter.setClipRect(visible);painter.setTransform(map,true);painter.drawImage(source.topLeft(),image);painter.restore();
    }
    return result;
}
inline int printBandHeight(int width){return qBound(1,int((16LL*1024*1024)/(qMax(1,width)*4LL)),256);}
inline int printPdfDpi(Quality quality){return quality==Quality::Draft?300:quality==Quality::High?1200:600;}

}
