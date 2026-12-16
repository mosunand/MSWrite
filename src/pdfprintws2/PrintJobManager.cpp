// PrintJobManager.cpp — 通过 EnumJobs/GetJob 查询真实队列状态,1s 轮询。
// 任务完成判定:必须先在队列中“见过”该作业,队列中消失才算系统完成;
// 尚未注册进队列(渲染准备阶段)时保持 Preparing,不伪造完成。

#include "PrintJobManager.h"

#include <QTimer>
#include <vector>

namespace Pws {

PrintJobManager::PrintJobManager(QObject *parent)
    : QObject(parent)
{
    connect(&m_pollTimer, &QTimer::timeout, this, &PrintJobManager::pollSpoolers);
    m_pollTimer.setInterval(1000);
}

PrintJobManager::~PrintJobManager() = default;

int PrintJobManager::trackPreparing(const QString &printer, const QString &docName,
                                    int pages, int copies)
{
    const int token = m_nextToken++;
    PrintJob j;
    j.token = token;
    j.printer = printer;
    j.docName = docName;
    j.pages = pages;
    j.copies = copies;
    j.state = JobState::Preparing;
    j.stateText = QStringLiteral("正在准备打印数据");
    m_jobs.append(j);
    TrackInfo ti; ti.printer = printer;
    m_tracks.insert(token, ti);
    emit jobUpdated(j);
    if (!m_pollTimer.isActive())
        m_pollTimer.start();
    return token;
}

void PrintJobManager::jobSubmitted(int token, quint32 systemJobId)
{
    for (auto &j : m_jobs)
        if (j.token == token) {
            j.systemJobId = systemJobId;
            if (j.state == JobState::Preparing) {
                j.state = JobState::Submitted;
                j.stateText = QStringLiteral("已提交系统队列");
                emit jobUpdated(j);
            }
            if (m_tracks.contains(token))
                m_tracks[token].systemJobId = systemJobId;
            break;
        }
}

void PrintJobManager::jobProgress(int token, int sheetsDone, int sheetsTotal)
{
    for (auto &j : m_jobs)
        if (j.token == token) {
            j.sheetsDone = sheetsDone;
            j.sheetsTotal = sheetsTotal;
            if (j.state == JobState::Submitted || j.state == JobState::Preparing) {
                j.state = JobState::Printing;
                j.stateText = QStringLiteral("正在打印");
            }
            emit jobUpdated(j);
            break;
        }
}

void PrintJobManager::jobFinished(int token, JobState state, const QString &error)
{
    for (auto &j : m_jobs)
        if (j.token == token) {
            // 终态不回退(轮询兜底先到时防"已完成"闪回);唯一例外:用户
            // 主动取消(已取消)可以纠正先到的"已完成"
            const bool terminal = j.state == JobState::Completed
                || j.state == JobState::Cancelled || j.state == JobState::Failed;
            if (terminal && !(state == JobState::Cancelled && j.state == JobState::Completed))
                return;
            j.state = state;
            j.stateText = state == JobState::Completed ? QStringLiteral("已完成")
                : state == JobState::Cancelled ? QStringLiteral("已取消")
                : QStringLiteral("失败");
            j.error = error;
            emit jobUpdated(j);
            break;
        }
}

bool PrintJobManager::cancelSystemJob(int token)
{
    // 先记取消请求:作业可能还没进系统队列(Preparing),也可能随即被
    // spooler 清掉 —— 轮询看到"队列消失"时要据此判"已取消"而非"已完成"
    if (m_tracks.contains(token))
        m_tracks[token].cancelRequested = true;
    const TrackInfo ti = m_tracks.value(token);
    if (ti.systemJobId == 0)
        return false;   // 尚未进入系统队列:取消由 PrintController 的取消标志处理
    HANDLE h = nullptr;
    if (!OpenPrinterW((LPWSTR)ti.printer.utf16(), &h, nullptr))
        return false;
    BOOL ok = SetJobW(h, ti.systemJobId, 0, nullptr, JOB_CONTROL_CANCEL);
    // JOB_CONTROL_CANCEL 已是队列取消命令;此前还有一段 GetJobW 取回
    // JOB_INFO_1W 改本地副本 Status 却从不写回的死代码,已删
    ClosePrinter(h);
    return ok;
}

PrintJob PrintJobManager::job(int token) const
{
    for (const auto &j : m_jobs)
        if (j.token == token)
            return j;
    return {};
}

QString PrintJobManager::stateTextOf(DWORD status, const QString &fallback)
{
    if (status & JOB_STATUS_DELETING) return QStringLiteral("取消中");
    if (status & JOB_STATUS_ERROR) return QStringLiteral("失败");
    if (status & JOB_STATUS_OFFLINE) return QStringLiteral("打印机离线");
    if (status & JOB_STATUS_PAPEROUT) return QStringLiteral("缺纸");
    if (status & JOB_STATUS_BLOCKED_DEVQ) return QStringLiteral("设备阻塞");
    if (status & JOB_STATUS_PRINTING) return QStringLiteral("正在打印");
    if (status & JOB_STATUS_COMPLETE) return QStringLiteral("已完成");
    return fallback;
}

void PrintJobManager::pollSpoolers()
{
    bool anyActive = false;
    for (auto &j : m_jobs) {
        if (j.state == JobState::Cancelled || j.state == JobState::Failed
            || j.state == JobState::Completed)
            continue;
        const TrackInfo ti = m_tracks.value(j.token);
        if (ti.systemJobId == 0) {
            anyActive = true;      // 仍在准备阶段
            continue;
        }
        anyActive = true;
        HANDLE h = nullptr;
        if (!OpenPrinterW((LPWSTR)j.printer.utf16(), &h, nullptr))
            continue;
        DWORD need = 0, got = 0;
        EnumJobsW(h, 0, 999, 1, nullptr, 0, &need, &got);
        std::vector<BYTE> buf(need ? need : 1);
        bool found = false;
        if (EnumJobsW(h, 0, 999, 1, buf.data(), (DWORD)buf.size(), &need, &got)) {
            auto *ji = reinterpret_cast<JOB_INFO_1W *>(buf.data());
            for (DWORD i = 0; i < got; ++i) {
                if (ji[i].JobId != ti.systemJobId)
                    continue;
                found = true;
                m_tracks[j.token].seenInQueue = true;
                const QString newText = stateTextOf(ji[i].Status, j.stateText);
                if (newText != j.stateText) {
                    j.stateText = newText;
                    if (ji[i].Status & JOB_STATUS_COMPLETE)
                        j.state = JobState::Completed;
                    else
                        // JOB_STATUS_ERROR 不进终态:脱机/卡纸/缺纸常见且瞬态,
                        // spooler 恢复后作业照常打印;标成失败会诱导用户重打(双份)
                        j.state = JobState::Printing;
                    emit jobUpdated(j);
                }
                break;
            }
        }
        ClosePrinter(h);
        // 曾见过且队列中消失:请求过取消 → 已取消;否则先按"已离开队列"等待
        // worker 的 jobFinished 终态(一两秒内会到),多轮未回才兜底判完成。
        // 直接标完成会把"用户/驱动删除的作业"谎报为已完成:m_printing 被
        // 提前复位 → 关窗护栏失效(渲染线程仍持有裸 cancelFlag 指针)与重复打印
        if (!found && m_tracks.value(j.token).seenInQueue) {
            TrackInfo &ti = m_tracks[j.token];
            ti.vanishedRounds++;
            if (ti.cancelRequested) {
                j.state = JobState::Cancelled;
                j.stateText = QStringLiteral("已取消");
                emit jobUpdated(j);
            } else if (ti.vanishedRounds >= 15) {
                j.state = JobState::Completed;
                j.stateText = QStringLiteral("已完成");
                emit jobUpdated(j);
            } else if (j.stateText != QStringLiteral("已离开系统队列，等待最终状态")) {
                j.stateText = QStringLiteral("已离开系统队列，等待最终状态");
                emit jobUpdated(j);
            }
        }
    }
    if (!anyActive)
        m_pollTimer.stop();
}

} // namespace Pws
