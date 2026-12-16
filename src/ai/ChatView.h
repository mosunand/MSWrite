#pragma once
// ai/ChatView.h — 聊天数据模型(极简列表)。
// 旧的原生气泡渲染链(ChatBubbleDelegate + AiMathPainter + AiMath)自
// WebView 化(v20)后零调用,2026-11-06 第 5 轮审查整体删除;聊天 UI 由
// ChatWebView(chat.html/chat.js)承担,这里只剩 ChatMsg/ChatModel。

#include <QAbstractListModel>
#include <QVector>

#include "ai/Types.h"

class QTextDocument;

struct ChatMsg {
    enum Kind { User, Assistant, Thinking, Notice };
    Kind kind = Notice;
    QString text;    // User:纯文本; Assistant:Markdown 源(流式时为原文)
    QString meta;    // Assistant:统计行; Thinking:"思考中 12s"
    QString role;    // Notice 语义色角色: muted|error|ok|accent|lavender|hero|herosub
    bool finalized = false; // Assistant:流式结束,按 Markdown 重建
    bool preferLatex = false; // 本条回复创建时的偏好,不会随之后的开关回退
    bool hero = false;      // Notice:大号标题(欢迎页)
    QString fullText;       // Thinking:完整思维链(展开用)
    bool expandable = false; // Thinking:可展开
    bool expanded = false;  // Thinking:当前展开
    QVector<AiAttach> images; // User:图片附件(面板内显示原图)
    int rev = 0;      // 内容修订号(流式每次 +1)
    int builtRev = -1;
    int builtFrame = -1;   // 动画帧(流式光标闪烁用)
    int builtTheme = -1;   // 主题(浅/深切换时重建)
    QTextDocument *doc = nullptr; // 历史遗留(旧代理用),析构归 ChatMsg
    ~ChatMsg();
};

class ChatModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ChatModel(QObject *parent = nullptr);
    ~ChatModel() override;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;

    ChatMsg *msgAt(int row) const;
    int append(ChatMsg::Kind kind, const QString &text, const QString &role = QString());
    void touch(int row);   // 行内容变更(流式更新/改 meta)
    void removeFrom(int row); // 删除 row 及之后所有行(重新生成用;尾部截断)
    void clearAll();

private:
    QVector<ChatMsg *> m_rows;
};
