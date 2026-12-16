// PrintTaskPanel.cpp — 任务面板:行 = 文档/打印机/页数/份数/状态/操作。
// 状态来自 PrintJobManager(EnumJobs 真实轮询);取消走 SetJob。

#include "PrintTaskPanel.h"
#include "ThemeManager.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>

namespace Pws {

PrintTaskPanel::PrintTaskPanel(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("pwsTaskPanel"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 8, 14, 10);
    root->setSpacing(8);

    auto *head = new QHBoxLayout;
    auto *stackIco = new QLabel(this);
    stackIco->setPixmap(PwsTheme::PwsIcons::stack(PwsTheme::subTextColor()).pixmap(18, 18));
    head->addWidget(stackIco);
    auto *title = new QLabel(tr("打印任务"), this);
    title->setObjectName(QStringLiteral("pwsTaskTitle"));
    head->addWidget(title);
    m_countLabel = new QLabel(tr("(0)"), this);
    m_countLabel->setObjectName(QStringLiteral("pwsTaskTitle"));
    head->addWidget(m_countLabel);
    head->addStretch();
    m_toggleBtn = new QPushButton(this);
    m_toggleBtn->setObjectName(QStringLiteral("pwsGhost"));
    m_toggleBtn->setText(tr("展开 ▲"));
    m_toggleBtn->setCursor(Qt::PointingHandCursor);
    connect(m_toggleBtn, &QPushButton::clicked, this, &PrintTaskPanel::toggleExpanded);
    head->addWidget(m_toggleBtn);
    root->addLayout(head);

    m_tableHead = new QWidget(this);
    auto *headRow = new QHBoxLayout(m_tableHead);
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->setSpacing(12);
    const auto mkHead = [headRow](const QString &t, int w = 0) {
        auto *l = new QLabel(t);
        l->setObjectName(QStringLiteral("pwsTaskHead"));
        if (w > 0) l->setFixedWidth(w);
        headRow->addWidget(l, w > 0 ? 0 : 1);
    };
    mkHead(tr("文档名称"), 0);
    mkHead(tr("打印机"), 180);
    mkHead(tr("页面"), 60);
    mkHead(tr("份数"), 60);
    mkHead(tr("状态"), 0);
    mkHead(tr("操作"), 110);
    root->addWidget(m_tableHead);

    m_host = new QWidget(this);
    m_rowsLay = new QVBoxLayout(m_host);
    m_rowsLay->setContentsMargins(0, 0, 0, 0);
    m_rowsLay->setSpacing(6);
    root->addWidget(m_host);

    auto *empty = new QLabel(tr("暂无打印任务"), m_host);
    empty->setObjectName(QStringLiteral("pwsTaskHead"));
    empty->setAlignment(Qt::AlignCenter);
    m_rowsLay->addWidget(empty);
    m_rowsLay->addStretch();

    m_tableHead->setVisible(false);
    m_host->setVisible(false);
    m_toggleBtn->setText(tr("展开 ▲"));
}

void PrintTaskPanel::setJobManager(PrintJobManager *mgr)
{
    if (m_mgr)
        disconnect(m_mgr, nullptr, this, nullptr);
    m_mgr = mgr;
    if (m_mgr)
        connect(m_mgr, &PrintJobManager::jobUpdated, this, &PrintTaskPanel::onJobUpdated);
}

int PrintTaskPanel::trackPreparing(const QString &printer, const QString &docName,
                                   int pages, int copies)
{
    return m_mgr ? m_mgr->trackPreparing(printer,docName,pages,copies) : 0;
}

void PrintTaskPanel::jobSubmitted(int token, quint32 systemJobId)
{
    if (m_mgr) m_mgr->jobSubmitted(token, systemJobId);
}

void PrintTaskPanel::jobProgress(int token, int sheetsDone, int sheetsTotal)
{
    if (m_mgr) m_mgr->jobProgress(token, sheetsDone, sheetsTotal);
}

void PrintTaskPanel::jobFinished(int token, JobState state, const QString &error)
{
    if (m_mgr) m_mgr->jobFinished(token, state, error);
}

void PrintTaskPanel::setExpanded(bool on)
{
    if (m_expanded == on) return;
    m_expanded = on;
    if (m_tableHead) m_tableHead->setVisible(on);
    if (m_host) m_host->setVisible(on);
    m_toggleBtn->setText(on ? tr("收起 ▼") : tr("展开 ▲"));
}

void PrintTaskPanel::toggleExpanded()
{
    setExpanded(!m_expanded);
}

QWidget *PrintTaskPanel::makeRow(const PrintJob &job)
{
    auto *row = new QFrame(m_host);
    row->setObjectName(QStringLiteral("pwsTaskRow"));
    row->setProperty("taskToken", job.token);   // 增量更新用:按 token 定位行
    auto *l = new QHBoxLayout(row);
    l->setContentsMargins(10, 6, 10, 6);
    l->setSpacing(12);

    auto *name = new QLabel(job.docName, row);
    name->setObjectName(QStringLiteral("pwsTaskName"));
    l->addWidget(name, 1);

    auto *printer = new QLabel(job.printer, row);
    printer->setObjectName(QStringLiteral("pwsTaskMeta"));
    printer->setFixedWidth(180);
    l->addWidget(printer);

    auto *pages = new QLabel(QString::number(job.pages), row);
    pages->setObjectName(QStringLiteral("pwsTaskMeta"));
    pages->setFixedWidth(60);
    pages->setAlignment(Qt::AlignCenter);
    l->addWidget(pages);

    auto *copies = new QLabel(QString::number(job.copies), row);
    copies->setObjectName(QStringLiteral("pwsTaskMeta"));
    copies->setFixedWidth(60);
    copies->setAlignment(Qt::AlignCenter);
    l->addWidget(copies);

    auto *state = new QLabel(job.stateText, row);
    state->setObjectName(job.state == JobState::Completed ? QStringLiteral("pwsTaskStateOk")
        : job.state == JobState::Failed ? QStringLiteral("pwsTaskStateFail")
        : QStringLiteral("pwsTaskStateRunning"));
    state->setFixedWidth(110);
    l->addWidget(state);

    if (job.state == JobState::Preparing || job.state == JobState::Submitted
        || job.state == JobState::Printing) {
        auto *cancelBtn = new QPushButton(tr("取消"), row);
        cancelBtn->setObjectName(QStringLiteral("pwsGhost"));
        cancelBtn->setCursor(Qt::PointingHandCursor);
        const int token = job.token;
        connect(cancelBtn, &QPushButton::clicked, this, [this, token] {
            emit cancelRequested(token);
        });
        l->addWidget(cancelBtn);
    } else {
        auto *placeholder = new QLabel(row);
        placeholder->setFixedWidth(60);
        l->addWidget(placeholder);
    }
    return row;
}

void PrintTaskPanel::rebuildRows()
{
    QLayoutItem *it;
    while ((it = m_rowsLay->takeAt(0)) != nullptr) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    if (m_jobs.isEmpty()) {
        auto *empty = new QLabel(tr("暂无打印任务"), m_host);
        empty->setObjectName(QStringLiteral("pwsTaskHead"));
        empty->setAlignment(Qt::AlignCenter);
        m_rowsLay->addWidget(empty);
    } else {
        for (const auto &j : m_jobs)
            m_rowsLay->addWidget(makeRow(j));
    }
    m_rowsLay->addStretch();
    setExpanded(m_expanded);   // 恢复展开态
}

void PrintTaskPanel::onJobUpdated(const PrintJob &job)
{
    bool found=false;
    for(auto &existing:m_jobs) if(existing.token==job.token) {existing=job;found=true;break;}
    if(!found)m_jobs.append(job);
    m_countLabel->setText(tr("(%1)").arg(m_jobs.size()));
    setVisible(!m_jobs.isEmpty());

    // 增量更新:按 token 找已有行,原位刷新文本/状态色 —— 全量重建在
    // 长作业期间每个 band 事件都销毁重建全部行(闪烁 + CPU 空耗)。
    // 只有结构变化(新行/行消失/取消按钮出现或消失)才全量重建
    QWidget *row = nullptr;
    for (int i = 0; i < m_rowsLay->count(); ++i) {
        QLayoutItem *it = m_rowsLay->itemAt(i);
        QWidget *w = it ? it->widget() : nullptr;
        if (w && w->property("taskToken").toInt() == job.token) { row = w; break; }
    }
    const bool wantCancel = job.state == JobState::Preparing
        || job.state == JobState::Submitted || job.state == JobState::Printing;
    bool hasCancel = false;
    if (row) {
        const auto btns = row->findChildren<QPushButton *>();
        for (const auto *b : btns)
            if (b->objectName() == QStringLiteral("pwsGhost")) { hasCancel = true; break; }
        // 行内状态标签的三种 objectName 与这里匹配的"pwsTaskState"永不相等
        // —— 增量路径曾整段死代码:中途"已提交系统队列/正在打印"与状态色
        // 从不更新,只有终态触发全量重建才"跳变"到结果
        static const QString kStateNames[] = {
            QStringLiteral("pwsTaskStateOk"),
            QStringLiteral("pwsTaskStateFail"),
            QStringLiteral("pwsTaskStateRunning"),
        };
        const QString newName = job.state == JobState::Completed ? kStateNames[0]
            : job.state == JobState::Failed ? kStateNames[1] : kStateNames[2];
        for (auto *lb : row->findChildren<QLabel *>()) {
            const QString on = lb->objectName();
            const bool isState = on == newName
                || std::any_of(std::begin(kStateNames), std::end(kStateNames),
                               [&on](const QString &s) { return on == s; });
            if (isState) {
                lb->setText(job.stateText);
                if (on != newName) {
                    lb->setObjectName(newName);
                    lb->style()->unpolish(lb);
                    lb->style()->polish(lb);
                }
                break;
            }
        }
    }
    if (!row || hasCancel != wantCancel) { rebuildRows(); return; }
}

} // namespace Pws
