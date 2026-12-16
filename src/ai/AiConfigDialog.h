#pragma once
// ai/AiConfigDialog.h — AI 供应商配置(网页版 UI)。
// 界面全部由 resources/web/aiconfig.html + aiconfig.css + aiconfig-src.ts
// (esbuild → aiconfig.js)承担;C++ 只做 store 逻辑:校验/落盘/导入/当前项。
// 消息协议:页面 postMessage({t:'cfg', op:...});C++ runScript(mscfg.apply(state))。

#include <QDialog>
#include <QJsonObject>
#include <QString>

#include "ai/AiProviders.h"

class WebViewHost;

class AiConfigDialog : public QDialog {
    Q_OBJECT
public:
    explicit AiConfigDialog(AiProviderStore *store, QWidget *parent = nullptr,
                            const QString &theme = QStringLiteral("light"));
    ~AiConfigDialog() override;

private:
    void onMessage(const QJsonObject &obj);
    void pushState(const QString &statusText = QString(), bool error = false);
    QJsonObject stateJson(const QString &statusText, bool error) const;
    QString saveProvider(const QJsonObject &msg, bool asCurrent);   // 空 = 成功
    void applyCaptionFrame(const QColor &bg, const QColor &fg);

    AiProviderStore *store_ = nullptr;
    WebViewHost *view_ = nullptr;
    QString theme_;
    bool dark_ = false;
    QString selectedName_;
};
