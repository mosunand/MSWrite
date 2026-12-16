#pragma once
// PdfThumbnailCache.h — 缩略图缓存:按 (文档代际, 页码, 宽度) 键控,
// 上限自动淘汰,线程安全(QMutex)。

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QPixmap>

namespace Pws {

class PdfThumbnailCache {
public:
    static PdfThumbnailCache &instance()
    {
        static PdfThumbnailCache c;
        return c;
    }

    void setGeneration(quint64 gen)
    {
        QMutexLocker lk(&m_mutex);
        if (gen != m_generation) {
            m_cache.clear();
            m_generation = gen;
        }
    }
    quint64 generation() const { QMutexLocker lk(&m_mutex); return m_generation; }

    bool contains(int page, int width)
    {
        QMutexLocker lk(&m_mutex);
        return m_cache.contains(key(page, width));
    }
    QPixmap get(int page, int width)
    {
        QMutexLocker lk(&m_mutex);
        return m_cache.object(key(page, width)) ? *m_cache.object(key(page, width)) : QPixmap();
    }
    void put(int page, int width, const QPixmap &pm)
    {
        QMutexLocker lk(&m_mutex);
        m_cache.insert(key(page, width), new QPixmap(pm), qMax(1, (int)(pm.size().width() * pm.size().height() * 0.5)));
    }

private:
    PdfThumbnailCache() { m_cache.setMaxCost(120 * 1024 * 1024 / 4); }  // ~120MB 等效像素
    qint64 key(int page, int width) const { return (qint64(m_generation) << 32) ^ (qint64(page) * 100000 + width); }

    QCache<qint64, QPixmap> m_cache;
    quint64 m_generation = 0;
    mutable QMutex m_mutex;
};

} // namespace Pws
