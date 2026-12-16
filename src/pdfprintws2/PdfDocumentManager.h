#pragma once
// PdfDocumentManager.h — 工作台私有 QPdfDocument 生命周期与加载状态。
// 不与阅读器共享实例:工作台线程渲染与阅读器 QML 渲染互不干扰。

#include <QPdfDocument>
#include <QObject>
#include <QString>

namespace Pws {

class PdfDocumentManager : public QObject {
    Q_OBJECT
public:
    explicit PdfDocumentManager(QObject *parent = nullptr);

    enum class LoadState { Empty, Loading, Loaded, PasswordNeeded, Failed };
    Q_ENUM(LoadState)

    void open(const QString &path);          // 异步触发;结果经信号
    void loadWithPassword(const QString &password);
    void close();

    QPdfDocument *document() const { return m_doc; }
    LoadState state() const { return m_state; }
    QString path() const { return m_path; }
    QString title() const;                   // 文件名(队列显示)
    int pageCount() const;
    int currentPage() const { return m_currentPage; }
    void setCurrentPage(int page) { m_currentPage = page; }

signals:
    void stateChanged(Pws::PdfDocumentManager::LoadState state);
    void loadFailed(const QString &reason);
    void passwordRequired();
    void documentReady(int pageCount);

private:
    QPdfDocument *m_doc = nullptr;
    QString m_path;
    QString m_pendingPassword;
    LoadState m_state = LoadState::Empty;
    int m_currentPage = 0;
};

} // namespace Pws
