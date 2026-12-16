#include "PdfRenderService.h"
#include "PrintPageRenderer.h"
#include <QCache>
#include <QDataStream>
#include <QIODevice>
#include <QElapsedTimer>
#include <QThread>
#include <atomic>
#include <memory>

namespace Pws {
struct RenderEpoch {
    std::atomic<quint64> document{0};
    std::atomic<quint64> preview{0};
};

class PdfRenderWorker : public QObject {
    Q_OBJECT
public:
    explicit PdfRenderWorker(std::shared_ptr<RenderEpoch> epoch):m_epoch(std::move(epoch)) {
        m_doc=new QPdfDocument(this);
        m_cache.setMaxCost(64*1024*1024);
    }
    void open(const QString &path,const QString &password,quint64 epoch) {
        if(epoch!=m_epoch->document.load())return;
        m_cache.clear();m_doc->close();m_doc->setPassword(password);
        const bool ok=m_doc->load(path)==QPdfDocument::Error::None;
        emit opened(epoch,ok?m_doc->pageCount():0);
    }
    void thumbnail(int page,int width,const QString &tag,quint64 epoch) {
        if(epoch!=m_epoch->document.load() || page<0 || page>=m_doc->pageCount())return;
        const QString key=QStringLiteral("t:%1:%2").arg(page).arg(width);
        QImage image;
        if(auto *cached=m_cache.object(key))image=*cached;
        else {
            const auto pt=m_doc->pagePointSize(page);
            if(pt.isEmpty())return;
            image=m_doc->render(page,QSize(width,qMax(1,qRound(width*pt.height()/pt.width()))));
            if(!image.isNull())m_cache.insert(key,new QImage(image),int(image.sizeInBytes()));
        }
        if(epoch==m_epoch->document.load())emit thumbnailReady(epoch,page,image,tag);
    }
    void preview(std::vector<int> pages,PrintSettings settings,QSize pixels,QSizeF paperMm,
                 quint64 epoch,quint64 request) {
        if(epoch!=m_epoch->document.load() || request!=m_epoch->preview.load())return;
        QByteArray bytes;QDataStream key(&bytes,QIODevice::WriteOnly);
        key<<pixels<<paperMm<<settings.pagesPerSheet<<int(settings.color)<<int(settings.scaleMode)<<settings.customScalePercent
           <<int(settings.marginPreset)<<settings.customMargins.top<<settings.customMargins.bottom
           <<settings.customMargins.left<<settings.customMargins.right<<settings.autoCenter<<settings.autoRotate;
        for(int page:pages)key<<page;
        const QString cacheKey=QString::fromLatin1(bytes.toHex());
        QElapsedTimer timer;timer.start();QImage image;
        const bool cached=m_cache.contains(cacheKey);
        if(cached)image=*m_cache.object(cacheKey);
        else {
            image=renderPrintSide(m_doc,pages,settings,pixels,paperMm);
            m_cache.insert(cacheKey,new QImage(image),int(image.sizeInBytes()));
        }
        if(epoch==m_epoch->document.load() && request==m_epoch->preview.load())
        {
            emit previewReady(epoch,request,image,timer.elapsed(),cached);
            emit clipped(epoch,request,printSideWouldClip(m_doc,pages,settings,paperMm));
        }
    }
signals:
    void clipped(quint64 epoch,quint64 request,bool clipped);
    void opened(quint64 epoch,int pages);
    void thumbnailReady(quint64 epoch,int page,const QImage &image,const QString &tag);
    void previewReady(quint64 epoch,quint64 request,const QImage &image,qint64 milliseconds,bool cached);
private:
    QPdfDocument *m_doc;
    QCache<QString,QImage> m_cache;
    std::shared_ptr<RenderEpoch> m_epoch;
};

class PdfRenderService::Impl {
public:
    std::shared_ptr<RenderEpoch> epoch=std::make_shared<RenderEpoch>();
    QThread *thread=nullptr;
    PdfRenderWorker *worker=nullptr;
    bool ready=false;
    int pages=0;
};

PdfRenderService::PdfRenderService(QObject *parent):QObject(parent),d(new Impl) {
    d->thread=new QThread;
    d->worker=new PdfRenderWorker(d->epoch);
    d->worker->moveToThread(d->thread);
    connect(d->thread,&QThread::finished,d->worker,&QObject::deleteLater);
    connect(d->thread,&QThread::finished,d->thread,&QObject::deleteLater);
    connect(d->worker,&PdfRenderWorker::opened,this,[this](quint64 epoch,int pages) {
        if(epoch!=d->epoch->document.load())return;
        d->pages=pages;d->ready=pages>0;emit readyChanged(d->ready);
    });
    connect(d->worker,&PdfRenderWorker::thumbnailReady,this,[this](quint64 epoch,int page,const QImage &image,const QString &tag) {
        if(epoch==d->epoch->document.load() && !image.isNull())emit pageRendered(page,QPixmap::fromImage(image),tag);
    });
    connect(d->worker,&PdfRenderWorker::previewReady,this,[this](quint64 epoch,quint64 request,const QImage &image,qint64 elapsed,bool cached) {
        if(epoch==d->epoch->document.load() && request==d->epoch->preview.load())emit previewRendered(request,image,elapsed,cached);
    });
    connect(d->worker,&PdfRenderWorker::clipped,this,[this](quint64 epoch,quint64 request,bool clipped){if(epoch==d->epoch->document.load() && request==d->epoch->preview.load())emit previewClipped(request,clipped);});
    d->thread->start(QThread::LowPriority);
}
PdfRenderService::~PdfRenderService() {
    ++d->epoch->document;++d->epoch->preview;
    d->thread->quit();
    d->thread->wait(); // Only workspace destruction joins; page and document changes remain asynchronous.
    delete d->thread;
    delete d;
}
void PdfRenderService::attach(const QString &path,const QString &password) {
    const auto epoch=++d->epoch->document;++d->epoch->preview;
    d->ready=false;d->pages=0;emit readyChanged(false);
    auto *worker=d->worker;
    QMetaObject::invokeMethod(worker,[worker,path,password,epoch]{worker->open(path,password,epoch);},Qt::QueuedConnection);
}
void PdfRenderService::detach(){attach(QString());}
bool PdfRenderService::ready() const{return d->ready;}
int PdfRenderService::pageCount() const{return d->pages;}
void PdfRenderService::requestPage(int page,int width,const QString &tag) {
    if(!d->ready || width<=0)return;
    auto *worker=d->worker;const auto epoch=d->epoch->document.load();
    QMetaObject::invokeMethod(worker,[worker,page,width,tag,epoch]{worker->thumbnail(page,width,tag,epoch);},Qt::QueuedConnection);
}
quint64 PdfRenderService::requestPreview(const std::vector<int> &pages,const PrintSettings &settings,QSize pixels,QSizeF paperMm) {
    const auto request=++d->epoch->preview;
    if(!d->ready)return request;
    auto *worker=d->worker;const auto epoch=d->epoch->document.load();
    QMetaObject::invokeMethod(worker,[worker,pages,settings,pixels,paperMm,epoch,request]{worker->preview(pages,settings,pixels,paperMm,epoch,request);},Qt::QueuedConnection);
    return request;
}
}
#include "PdfRenderService.moc"
