// PdfDocumentManager.cpp — 文档加载状态机:空/加载中/已载/需要密码/失败。

#include "PdfDocumentManager.h"

namespace Pws {

PdfDocumentManager::PdfDocumentManager(QObject *parent)
    : QObject(parent)
    , m_doc(new QPdfDocument(this))
{
    connect(m_doc, &QPdfDocument::pageCountChanged, this, [this](int) {
        if (m_state != LoadState::Loaded) {
            m_state = LoadState::Loaded;
            emit stateChanged(m_state);
            emit documentReady(pageCount());
        }
    });
    connect(m_doc, &QPdfDocument::passwordRequired, this, [this] {
        m_state = LoadState::PasswordNeeded;
        emit stateChanged(m_state);
        emit passwordRequired();
    });
}

void PdfDocumentManager::open(const QString &path)
{
    m_doc->close();
    m_doc->setPassword(QString());
    m_currentPage = 0;
    m_path = path;
    m_state = LoadState::Loading;
    emit stateChanged(m_state);
    const auto err = m_doc->load(path);
    // pageCountChanged 信号驱动 Loaded;这里只处理失败分支
    if (err != QPdfDocument::Error::None) {
        m_state = LoadState::Failed;
        emit stateChanged(m_state);
        QString reason;
        switch (err) {
        case QPdfDocument::Error::Unknown: reason = QStringLiteral("无法打开该文件"); break;
        case QPdfDocument::Error::IncorrectPassword:
            m_state = LoadState::PasswordNeeded;
            emit stateChanged(m_state);
            emit passwordRequired();
            return;
        default: reason = QStringLiteral("文件格式不支持或已损坏"); break;
        }
        emit loadFailed(reason);
    }
}

void PdfDocumentManager::loadWithPassword(const QString &password)
{
    if (m_path.isEmpty()) return;
    m_state = LoadState::Loading;
    emit stateChanged(m_state);
    m_doc->setPassword(password);
    const auto err = m_doc->load(m_path);
    if (err != QPdfDocument::Error::None) {
        m_state = LoadState::Failed;
        emit stateChanged(m_state);
        emit loadFailed(QStringLiteral("密码错误或文件无法打开"));
    }
}

void PdfDocumentManager::close()
{
    m_doc->close();
    m_path.clear();
    m_currentPage = 0;
    m_state = LoadState::Empty;
    emit stateChanged(m_state);
}

QString PdfDocumentManager::title() const
{
    return m_path.section('/', -1).section('\\', -1);
}

int PdfDocumentManager::pageCount() const
{
    return m_doc->pageCount();
}

} // namespace Pws
