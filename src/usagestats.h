#pragma once
// usagestats.h — 书写量统计(字/词,不是 token)。
//
// 统计口径(与 product 对齐):
//   · 以"同一文档相邻字数快照的正增量"累计当天书写量 —— 今天写 199、
//     明天删 20 再写到 219,明天只记 +40;删除不减计(不为负)。
//   · AI 写入、粘贴都算书写;图片不计(字数只来自正文文本)。
//   · 桌面端与 AI 同一个编辑器,所以 AI 写入天然被计入,无需单独埋点。
//
// 存储:MSWriteData/usage.bin —— 紧凑二进制(魔数 + 记录表),
// 每天 8 字节、一年不到 3KB;不解析 JSON、不写注册表、不影响正文性能。

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QString>

class QTimer;

class UsageStats : public QObject
{
    Q_OBJECT
public:
    explicit UsageStats(QObject *parent = nullptr);

    // 记录一次今日书写量的变化(正=新增留存,负=删除了今日内容;
    // delta<=0 的删除会扣减当日数字,全天下限钳到 0)
    void adjustToday(int delta);
    // 立即落盘(退出/关窗时调用;平时由 3s 防抖自动保存)
    void flush();

    // 页面渲染用快照(JSON),字段见 stats.js
    QJsonObject snapshot() const;

    quint32 totalWords() const;
    quint32 todayWords() const;

    static QString filePath();   // <exe>/MSWriteData/usage.bin

private:
    void load();
    void save();

    QMap<quint32, quint32> m_days;   // JulianDay → 当天字词数
    bool m_dirty = false;
    QTimer *m_saveTimer = nullptr;
};
