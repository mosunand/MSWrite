#pragma once
// PrintJobManager.h — 打印任务生命周期 + Windows 打印队列真实状态查询。
// 状态严格区分:应用提交 ≠ 系统接受 ≠ 系统完成 ≠ 纸张输出完成。
// token = 工作台内任务句柄;systemJobId = StartDoc 返回的队列作业 id。

#include <QObject>
#include <QString>
#include <QHash>
#include <QTimer>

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
    int token = 0;              // 工作台内句柄
    quint32 systemJobId = 0;    // 队列作业 id(StartDoc 返回;0 = 尚未提交)
    QString printer;
    QString docName;
    int pages = 0;
    int copies = 1;
    JobState state = JobState::Preparing;
    QString stateText;
    QString error;
    int sheetsDone = 0;
    int sheetsTotal = 0;
};

class PrintJobManager : public QObject {
    Q_OBJECT
public:
    explicit PrintJobManager(QObject *parent = nullptr);
    ~PrintJobManager() override;

    // 登记“准备中”任务,返回 token
    int trackPreparing(const QString &printer, const QString &docName, int pages, int copies);
    // StartDoc 成功:绑定系统作业 id
    void jobSubmitted(int token, quint32 systemJobId);
    // 渲染进度(每张纸)
    void jobProgress(int token, int sheetsDone, int sheetsTotal);
    // 最终状态(成功/失败/取消)
    void jobFinished(int token, JobState state, const QString &error);
    // 通过 SetJob 真实取消队列中的任务
    bool cancelSystemJob(int token);
    PrintJob job(int token) const;
    QVector<PrintJob> jobs() const { return m_jobs; }

signals:
    void jobUpdated(const Pws::PrintJob &job);

private slots:
    void pollSpoolers();

private:
    struct TrackInfo {
        QString printer;
        quint32 systemJobId = 0;
        bool seenInQueue = false;
        bool cancelRequested = false;   // 请求过取消:队列消失时判"已取消"而不是"已完成"
        int vanishedRounds = 0;         // 队列中消失的轮询轮数(外部删除/驱动清除的兜底)
    };

    static QString stateTextOf(DWORD status, const QString &fallback);

    QVector<PrintJob> m_jobs;
    QHash<int, TrackInfo> m_tracks;
    int m_nextToken = 1;
    QTimer m_pollTimer;
};

} // namespace Pws
