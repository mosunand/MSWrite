#pragma once
// PrintJobManager.h — 打印任务生命周期 + Windows 打印队列真实状态查询。
// 状态严格区分:应用提交 ≠ 系统接受 ≠ 系统完成 ≠ 纸张输出完成。

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

#include <windows.h>

namespace Pws {

enum class JobState {
    Preparing,        // 正在准备打印数据
    Submitted,        // 已提交系统队列
    Printing,         // 系统报告正在打印
    Completed,        // 系统报告已完成
    Cancelled,        // 已取消
    Failed,           // 失败
    Unknown           // 状态未知
};

struct PrintJob {
    quint32 jobId = 0;          // 系统作业 id(StartDoc 返回)
    QString printer;            // 打印机名
    QString docName;            // 文档名
    int pages = 0;
    int copies = 1;
    JobState state = JobState::Preparing;
    QString stateText;
    QString error;
    int pagesDone = 0;
};

class PrintJobManager : public QObject {
    Q_OBJECT
public:
    explicit PrintJobManager(QObject *parent = nullptr);
    ~PrintJobManager() override;

    // 注册一个新任务(StartDoc 成功后由 PrintController 回调)
    void trackJob(quint32 jobId, const QString &printer,
                  const QString &docName, int pages, int copies);
    // 应用层确认完成(数据已全部提交给队列)
    void markSubmitted(quint32 jobId);
    // 通过 SetJob 真实取消队列中的任务
    bool cancelJob(quint32 jobId);
    PrintJob job(quint32 jobId) const;

signals:
    void jobUpdated(const Pws::PrintJob &job);
    void jobRemoved(quint32 jobId);

private slots:
    void pollSpoolers();

private:
    static QString stateTextOf(DWORD status, const Pws::PrintJob &job);

    QVector<PrintJob> m_jobs;   // 活动任务(完成后保留在列表,由 UI 清理)
    QTimer m_pollTimer;
    QHash<quint32, bool> m_seen;   // 任务是否已被系统队列见过(防提前报完成)
};

} // namespace Pws
