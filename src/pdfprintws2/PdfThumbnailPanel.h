#pragma once
#include <QWidget>
#include <QPointer>
#include <QSet>
#include "PdfRenderService.h"
class QListWidget;
namespace Pws {
class PdfThumbnailPanel : public QWidget {
    Q_OBJECT
public:
    explicit PdfThumbnailPanel(QWidget *parent=nullptr);
    void setRenderService(PdfRenderService *service);
    void resetPages(int pages);
    void setCurrentPage(int page);
    void setThumbWidth(int width);
    void setSelectedPages(const std::vector<int> &pages);
signals:
    void pageClicked(int page);
protected:
    bool eventFilter(QObject *object,QEvent *event) override;
private:
    void requestVisible();
    QPointer<PdfRenderService> m_service;
    QListWidget *m_list=nullptr;
    QSet<int> m_pending,m_loaded;
    int m_thumbWidth=96;
};
}
