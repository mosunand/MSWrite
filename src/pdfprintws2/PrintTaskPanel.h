#pragma once
// PrintTaskPanel.h — 底部可折叠打印任务面板:真实队列状态(EnumJobs 轮询)。

#include <QWidget>
#include <QVector>

#include "PrintJobManager.h"
#include <QPointer>

class QVBoxLayout;
class QLabel;
class QPushButton;

namespace Pws {

class PrintTaskPanel : public QWidget {
    Q_OBJECT
public:
    explicit PrintTaskPanel(QWidget *parent = nullptr);

    void setJobManager(PrintJobManager *mgr);
    int trackPreparing(const QString &printer, const QString &docName, int pages, int copies);
    void jobSubmitted(int token, quint32 systemJobId);
    void jobProgress(int token, int sheetsDone, int sheetsTotal);
    void jobFinished(int token, JobState state, const QString &error);
    bool expanded() const { return m_expanded; }
    void setExpanded(bool on);

signals:
    void cancelRequested(int token);

private slots:
    void toggleExpanded();
    void onJobUpdated(const Pws::PrintJob &job);

private:
    void rebuildRows();
    QWidget *makeRow(const Pws::PrintJob &job);

    QPointer<PrintJobManager> m_mgr = nullptr;
    QWidget *m_tableHead = nullptr;
    QWidget *m_host = nullptr;
    QVBoxLayout *m_rowsLay = nullptr;
    QLabel *m_countLabel = nullptr;
    QPushButton *m_toggleBtn = nullptr;
    QVector<PrintJob> m_jobs;
    bool m_expanded = false;
};

} // namespace Pws
