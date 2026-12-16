#pragma once
// statswindow.h — 「使用统计」独立窗口。
// 界面全部由网页承担(resources/web/stats.html + stats.js + stats.css),
// C++ 只做两件事:宿主 WebView2、把 UsageStats 的快照经脚本下发;
// 主题切换与主程序联动(浅色/夜间/纸白)。

#include <QJsonObject>
#include <QString>
#include <QWidget>

class WebViewHost;

class StatsWindow : public QWidget
{
    Q_OBJECT
public:
    // webDir = resources/web 目录;theme = light/dark/paper
    StatsWindow(const QString &webDir, const QString &theme, QWidget *parent = nullptr);

    void setTheme(const QString &theme);
    void setStats(const QJsonObject &stats);   // 数据下发 → 页面渲染
    void persistGeometry();                    // 退出前保存窗口几何(不走 closeEvent 时)
    bool isReady() const { return m_ready; }   // 页面已渲染(可无黑屏亮窗)
    void setShowOnReady();                     // 就绪后自动亮窗(首次打开消黑屏)

protected:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void applyCaptionFrame(bool dark);   // 标题栏:20 深色开关 + 35/36 底色文字色

private:
    WebViewHost *m_view = nullptr;
    QString m_theme;
    QJsonObject m_pending;
    bool m_ready = false;
    bool m_showOnReady = false;   // 页面就绪前用户已点开:就绪后自动亮窗(消黑屏)

    void push();
};
