#pragma once
#include <QObject>
#include <QPixmap>
#include <QImage>
#include "PrintSettings.h"
#include <vector>
namespace Pws {
// One worker owns one PDF. Navigation never renders on the UI thread.
class PdfRenderService : public QObject {
    Q_OBJECT
public:
    explicit PdfRenderService(QObject *parent=nullptr);
    ~PdfRenderService() override;
    void attach(const QString &path,const QString &password=QString());
    void detach();
    bool ready() const;
    int pageCount() const;
    void requestPage(int page,int width,const QString &tag=QString());
    quint64 requestPreview(const std::vector<int> &pages,const PrintSettings &settings,
                           QSize pixels,QSizeF paperMm);
signals:
    void pageRendered(int page,const QPixmap &image,const QString &tag);
    void readyChanged(bool ready);
    void previewClipped(quint64 request, bool clipped);
    void previewRendered(quint64 request,const QImage &image,qint64 milliseconds,bool cached);
private:
    class Impl;
    Impl *d;
};
}
