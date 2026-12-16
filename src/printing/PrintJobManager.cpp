// PrintJobManager.cpp — 通过 EnumJobs/GetJob 查询真实队列状态,1s 轮询。
// 任务完成后停止轮询(状态冻结为 Completed,不伪造后续进度)。

#include "PrintJobManager.h"

#include <QTimer>

namespace Pws {

PrintJobManager::PrintJobManager(QObject *parent)
    : QObject(parent)
{
    connect(&m_pollTimer, &QTimer::timeout, this, &PrintJobManager::pollSpoolers);
    m_pollTimer.setInterval(1000);
}

PrintJobManager::~PrintJobManager() = default;

void PrintJobManager::trackJob(quint32 jobId, const QString &printer,
                               const QString &docName, int pages, int copies)
{
    PrintJob j;
    j.jobId = jobId;
    j.printer = printer;
    j.docName = docName;
    j.pages = pages;
    j.copies = copies;
    j.state = JobState::Preparing;
    j.stateText = QStringLiteral("正在准备打印数据");
    m_jobs.append(j);
    if (!m_pollTimer.isActive())
        m_pollTimer.start();
}

void PrintJobManager::markSubmitted(quint32 jobId)
{
    for (auto &j : m_jobs)
        if (j.jobId == jobId) {
            j.state = JobState::Submitted;
            j.stateText = QStringLiteral("已提交系统队列");
            emit jobUpdated(j);
            break;
        }
}

bool PrintJobManager::cancelJob(quint32 jobId)
{
    for (const auto &j : m_jobs)
        if (j.jobId == jobId) {
            HANDLE h = nullptr;
            if (!OpenPrinterW((LPWSTR)j.printer.utf16(), &h, nullptr))
                return false;
            BOOL ok = FALSE;
            DWORD need = 0;
            GetJobW(h, jobId, 1, nullptr, 0, &need);
            std::vector<BYTE> buf(need ? need : 1);
            if (GetJobW(h, jobId, 1, buf.data(), (DWORD)buf.size(), &need)) {
                auto *ji = reinterpret_cast<JOB_INFO_1W *>(buf.data());
                ji->Status = JOB_STATUS_DELETING;
                ok = SetJobW(h, jobId, 1, buf.data(), 0);
            }
            ClosePrinter(h);
            if (ok) {
                for (auto &job : m_jobs)
                    if (job.jobId == jobId) {
                        job.state = JobState::Cancelled;
                        job.stateText = QStringLiteral("取消中");
                        emit jobUpdated(job);
                    }
            }
            return ok;
        }
    return false;
}

PrintJob PrintJobManager::job(quint32 jobId) const
{
    for (const auto &j : m_jobs)
        if (j.jobId == jobId)
            return j;
    return {};
}

QString PrintJobManager::stateTextOf(DWORD status, const PrintJob &job)
{
    if (status & JOB_STATUS_DELETING) return QStringLiteral("取消中");
    if (status & JOB_STATUS_ERROR) return QStringLiteral("失败");
    if (status & JOB_STATUS_OFFLINE) return QStringLiteral("打印机离线");
    if (status & JOB_STATUS_PAPEROUT) return QStringLiteral("缺纸");
    if (status & JOB_STATUS_BLOCKED_DEVQ) return QStringLiteral("设备阻塞");
    if (status & JOB_STATUS_PRINTING) return QStringLiteral("正在打印");
    if (status & JOB_STATUS_COMPLETE) return QStringLiteral("已完成");
    return job.stateText.isEmpty() ? QStringLiteral("排队中") : job.stateText;
}

void PrintJobManager::pollSpoolers()
{
    // 逐打印机 EnumJobs,把真实状态同步回活动任务
    bool anyActive = false;
    for (auto &j : m_jobs) {
        if (j.state == JobState::Cancelled || j.state == JobState::Failed
            || j.state == JobState::Completed)
            continue;
        anyActive = true;
        HANDLE h = nullptr;
        if (!OpenPrinterW((LPWSTR)j.printer.utf16(), &h, nullptr))
            continue;
        // 找到本任务在队列中的条目
        DWORD need = 0, got = 0;
        EnumJobsW(h, 0, 999, 1, nullptr, 0, &need, &got);
        std::vector<BYTE> buf(need ? need : 1);
        bool found = false;
        if (EnumJobsW(h, 0, 999, 1, buf.data(), (DWORD)buf.size(), &need, &got)) {
            auto *ji = reinterpret_cast<JOB_INFO_1W *>(buf.data());
            for (DWORD i = 0; i < got; ++i) {
                if (ji[i].JobId != j.jobId)
                    continue;
                found = true;
                m_seen[j.jobId] = true;
                const QString newText = stateTextOf(ji[i].Status, j);
                if (newText != j.stateText || ji[i].TotalPages != (DWORD)j.pages) {
                    j.stateText = newText;
                    if (ji[i].Status & JOB_STATUS_COMPLETE) {
                        j.state = JobState::Completed;
                        j.stateText = QStringLiteral("已完成");
                    } else if (ji[i].Status & JOB_STATUS_ERROR) {
                        j.state = JobState::Failed;
                        j.stateText = QStringLiteral("失败");
                    } else if (ji[i].Status & JOB_STATUS_PRINTING) {
                        j.state = JobState::Printing;
                    }
                    emit jobUpdated(j);
                }
                break;
            }
        }
        ClosePrinter(h);
        // 队列里已找不到:仅当曾见过该任务 → 系统已完成并清出队列;
        // 从未见过(尚在 spooler 注册窗口)保持 Preparing,不伪造完成
        if (!found && m_seen.value(j.jobId, false)) {
            j.state = JobState::Completed;
            j.stateText = QStringLiteral("已完成");
            emit jobUpdated(j);
        }
    }
    if (!anyActive)
        m_pollTimer.stop();
}

} // namespace Pws
