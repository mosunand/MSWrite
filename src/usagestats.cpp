// usagestats.cpp — see usagestats.h.

#include "usagestats.h"
#include "fileservice.h"

#include <QDataStream>
#include <QDate>
#include <QFile>
#include <QJsonArray>
#include <QSaveFile>
#include <QTimer>

#include <cstring>

// 读取容错上限:单日字词数超出视为损坏条目丢弃(防 usage.bin 被改写后
// 统计页显示天文数字/累加回绕)
static constexpr quint32 kMaxPlausibleDayWords = 5'000'000;

namespace {
// 文件格式(小端):
//   magic "MSWU"(4B) + version u8(1) + pad(3)
//   count u32
//   count × { jd u32, words u32 }   (jd = Julian Day,words = 当天字词数)
constexpr char kMagic[4] = { 'M', 'S', 'W', 'U' };
constexpr quint8 kVersion = 1;
constexpr quint32 kMaxDays = 20000;   // 防御:畸形文件不得撑爆内存
} // namespace

UsageStats::UsageStats(QObject *parent)
    : QObject(parent)
{
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(3000);   // 防抖:连续输入只落盘一次
    connect(m_saveTimer, &QTimer::timeout, this, &UsageStats::save);
    load();
}

QString UsageStats::filePath()
{
    return AppData::rootDir() + QStringLiteral("/usage.bin");
}

void UsageStats::load()
{
    QFile f(filePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    QDataStream in(&f);
    in.setByteOrder(QDataStream::LittleEndian);
    char magic[4] = {};
    in.readRawData(magic, 4);
    if (memcmp(magic, kMagic, 4) != 0)
        return;
    quint8 version = 0;
    in >> version;
    in.skipRawData(3);
    if (version != kVersion)
        return;
    quint32 count = 0;
    in >> count;
    if (count > kMaxDays)
        return;
    for (quint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        quint32 day = 0, words = 0;
        in >> day >> words;
        if (day > 0 && words > 0 && words <= kMaxPlausibleDayWords) {
            const quint64 sum = quint64(m_days.value(day)) + words;   // 容错:重复日累加,饱和防回绕
            m_days[day] = quint32(qMin<quint64>(sum, kMaxPlausibleDayWords));
        }
    }
}

void UsageStats::save()
{
    if (!m_dirty)
        return;
    // 原子写:先写临时文件再提交,断电不会留下半截记录。
    // 注意:脏标记必须在提交成功后才清 —— 提前清了,open/commit 失败时
    // 本次及之前的累计既没落盘又失去重试资格,统计静默丢失
    QSaveFile f(filePath());
    if (!f.open(QIODevice::WriteOnly)) {
        qWarning() << "usage.bin 写入失败(打开临时文件)";
        return;
    }
    QDataStream out(&f);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData(kMagic, 4);
    out << kVersion;
    out.writeRawData("\0\0\0", 3);
    out << quint32(m_days.size());
    for (auto it = m_days.cbegin(); it != m_days.cend(); ++it)
        out << quint32(it.key()) << quint32(it.value());
    if (!f.commit()) {
        qWarning() << "usage.bin 提交失败";
        return;
    }
    m_dirty = false;
}

void UsageStats::adjustToday(int delta)
{
    if (delta == 0)
        return;
    const quint32 day = quint32(QDate::currentDate().toJulianDay());
    qint64 value = qint64(m_days.value(day)) + delta;
    if (value < 0)
        value = 0;   // 删过头(基准重置等边缘):全天不低于 0
    if (value > qint64(kMaxPlausibleDayWords))
        value = kMaxPlausibleDayWords;   // 与 load 的损坏上限对称:超限即封顶,避免落盘后整日被丢
    if (value == qint64(m_days.value(day)))
        return;
    m_days[day] = quint32(value);
    m_dirty = true;
    if (!m_saveTimer->isActive())
        m_saveTimer->start();
}

void UsageStats::flush()
{
    m_saveTimer->stop();
    save();
}

quint32 UsageStats::totalWords() const
{
    quint32 total = 0;
    for (quint32 n : m_days)
        total += n;
    return total;
}

quint32 UsageStats::todayWords() const
{
    return m_days.value(quint32(QDate::currentDate().toJulianDay()));
}

QJsonObject UsageStats::snapshot() const
{
    const quint32 today = quint32(QDate::currentDate().toJulianDay());
    quint32 total = 0, peak = 0, peakDay = 0;
    for (auto it = m_days.cbegin(); it != m_days.cend(); ++it) {
        total += it.value();
        if (it.value() > peak) {
            peak = it.value();
            peakDay = it.key();
        }
    }

    // 当前连续天数:今天有记录从今天起算,否则从昨天起算(spec 同参考图)
    quint32 cursor = m_days.value(today) > 0 ? today : today - 1;
    int current = 0;
    while (cursor > 0 && m_days.value(cursor) > 0) {
        ++current;
        --cursor;
    }

    // 最长连续天数:一次线性扫描
    int longest = 0, run = 0;
    bool havePrev = false;
    quint32 prevDay = 0;
    for (auto it = m_days.cbegin(); it != m_days.cend(); ++it) {
        if (it.value() == 0)
            continue;
        run = (havePrev && it.key() == prevDay + 1) ? run + 1 : 1;
        longest = qMax(longest, run);
        prevDay = it.key();
        havePrev = true;
    }

    // 近一年活动:只发送非零日(页面按日期补零)
    QJsonArray days;
    quint32 yearTotal = 0;
    int activeDays = 0;
    const quint32 from = today > 364 ? today - 364 : 0;
    for (quint32 d = from; d <= today; ++d) {
        const quint32 n = m_days.value(d);
        if (!n)
            continue;
        days.append(QJsonArray{ int(d), int(n) });
        yearTotal += n;
        ++activeDays;
    }

    QJsonObject o;
    o.insert(QStringLiteral("total"), qint64(total));
    o.insert(QStringLiteral("today"), int(m_days.value(today)));
    o.insert(QStringLiteral("peak"), int(peak));
    o.insert(QStringLiteral("peakDay"), int(peakDay));
    o.insert(QStringLiteral("streakCurrent"), current);
    o.insert(QStringLiteral("streakLongest"), longest);
    o.insert(QStringLiteral("yearTotal"), qint64(yearTotal));
    o.insert(QStringLiteral("activeDays"), activeDays);
    o.insert(QStringLiteral("todayJulian"), int(today));
    o.insert(QStringLiteral("days"), days);
    return o;
}
