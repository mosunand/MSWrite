// ai/ChatView.cpp — see ai/ChatView.h.
// 旧的原生气泡渲染链(ChatBubbleDelegate + AiMathPainter + AiMath)自
// WebView 化(v20)后零调用,2026-11-06 第 5 轮审查整体删除;此处只保留
// ChatMsg/ChatModel(数据模型,AiChatDock/ChatWebView/test-chat-sync 使用)。

#include "ai/ChatView.h"

ChatMsg::~ChatMsg()
{
    delete doc;
}

// ---------------------------------------------------------------------------
// ChatModel
// ---------------------------------------------------------------------------

ChatModel::ChatModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

ChatModel::~ChatModel()
{
    clearAll();
}

int ChatModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant ChatModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    if (role == Qt::DisplayRole)
        return m_rows.at(index.row())->text;
    return {};
}

ChatMsg *ChatModel::msgAt(int row) const
{
    return (row >= 0 && row < m_rows.size()) ? m_rows[row] : nullptr;
}

int ChatModel::append(ChatMsg::Kind kind, const QString &text, const QString &role)
{
    beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size());
    auto *m = new ChatMsg;
    m->kind = kind;
    m->text = text;
    m->role = role;
    m_rows.push_back(m);
    endInsertRows();
    return m_rows.size() - 1;
}

void ChatModel::touch(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    ++m_rows[row]->rev;
    const QModelIndex i = index(row, 0);
    emit dataChanged(i, i);
}

void ChatModel::removeFrom(int row)
{
    if (row < 0 || row >= m_rows.size())
        return;
    beginRemoveRows(QModelIndex(), row, m_rows.size() - 1);
    for (int i = m_rows.size() - 1; i >= row; --i)
        delete m_rows[i];
    m_rows.resize(row);
    endRemoveRows();
}

void ChatModel::clearAll()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    qDeleteAll(m_rows);
    m_rows.clear();
    endResetModel();
}
