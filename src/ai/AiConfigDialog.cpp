// ai/AiConfigDialog.cpp — see ai/AiConfigDialog.h.
// 网页版 UI:宿主 WebView2 加载 aiconfig.html,业务(store 校验/落盘/导入)
// 全部留在 C++,经消息协议驱动。

#include "ai/AiConfigDialog.h"
#include "ai/AiDoctor.h"
#include "ai/ProviderLogos.h"
#include "fileservice.h"
#include "webviewhost.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QVBoxLayout>
#include <thread>
#include <cmath>
#include <windows.h>

namespace {

// 模型显示名:剥掉网关约定的上下文后缀([1M]/[128k]),能力用徽标呈现
QString displayModelId(const QString &id)
{
    static const QRegularExpression ctxTail(QStringLiteral("\\[(?:\\d+(?:\\.\\d+)?[kKmM])\\]\\s*$"));
    return QString(id).remove(ctxTail);
}

// 上下文窗口显示徽标:1000000/1048576 → 1M,131072 → 128k,400000 → 400k
QString ctxBadge(int tokens)
{
    if (tokens < 1000)   // 无意义的零头数值不画徽章
        return QString();
    // M 档:100 万 = 1M;刚超过仍算 1M;每超 25 万(25%)进一档:
    // 1.25M / 1.5M / 1.75M / 2M …(1000000 与 1048576 都显示 1M)
    if (tokens >= 1000000) {
        const int quarter = tokens / 250000;   // 每 25 万进一档
        const double m = quarter / 4.0;
        const QString text = quarter % 4 == 0 ? QString::number(quarter / 4)
                           : quarter % 2 == 0 ? QString::number(m, 'f', 1)
                           : QString::number(m, 'f', 2);
        return text + QStringLiteral("M");
    }
    if (tokens >= 999500) return QStringLiteral("1M");
    if (tokens % 1024 == 0) return QStringLiteral("%1k").arg(tokens / 1024);
    if (tokens >= 100000) return QStringLiteral("%1k").arg(qRound(tokens / 1000.0));
    return QString::number(tokens);
}

QString webRoot();   // 定义在下方(aiconfig.html 所在目录)

// 模型能力目录:优先项目根/exe 同级的 modelsetting.json(浅目录,用户可直接改);
// 兼容旧位置 resources/web/modelsetting.json。只读一次,随后随 state 下发前端。
QJsonObject modelCatalog()
{
    static QJsonObject cached;
    static bool loaded = false;
    if (loaded) return cached;
    loaded = true;
    QStringList candidates{
        QCoreApplication::applicationDirPath() + QStringLiteral("/modelsetting.json"),
        webRoot() + QStringLiteral("/modelsetting.json")
    };
#ifdef MSWRITE_SOURCE_DIR
    candidates.insert(1, QStringLiteral(MSWRITE_SOURCE_DIR) + QStringLiteral("/modelsetting.json"));
#endif
    for (const QString &path : candidates) {
        QFile f(path);
        if (!f.exists() || !f.open(QIODevice::ReadOnly))
            continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error == QJsonParseError::NoError && doc.isObject()) {
            cached = doc.object();
            return cached;
        }
    }
    return cached;
}

QString webRoot()
{
    const QString exe = QCoreApplication::applicationDirPath()
                        + QStringLiteral("/resources/web");
    if (QFileInfo::exists(exe + QStringLiteral("/aiconfig.html")))
        return exe;
#ifdef MSWRITE_SOURCE_DIR
    return QStringLiteral(MSWRITE_SOURCE_DIR) + QStringLiteral("/resources/web");
#else
    return exe;
#endif
}

} // namespace

// 表单 JSON → AiProvider(saveProvider / test 共用;定义在文件尾部)
static AiProvider providerFromJson(const QJsonObject &pj);

// 连接测试结论:一句话(完整诊断太啰嗦;404 只代表 /models 端点不支持)
static QString shortTestResult(const AiDoctor::Result &r, bool *ok)
{
    *ok = false;
    if (!r.sslSupported)
        return QObject::tr("连接失败:TLS 运行库不可用(所有 https 都会失败)");
    if (r.status <= 0) {
        QString e = r.error.trimmed();
        if (e.isEmpty()) e = QObject::tr("无响应(超时或地址不对)");
        if (e.size() > 80) e = e.left(80) + QStringLiteral("…");
        return QObject::tr("连接失败:%1").arg(e);
    }
    const QString head = QObject::tr("· 网关可达 · %1 ms").arg(r.latencyMs);
    if (r.status == 401 || r.status == 403)
        return QObject::tr("Key 无效或权限不足(HTTP %1) %2").arg(r.status).arg(head);
    if (r.status >= 200 && r.status < 300) {
        *ok = true;
        return QObject::tr("连接成功 · HTTP %1 %2").arg(r.status).arg(head);
    }
    *ok = true;   // 有任何 HTTP 响应 = 网络通
    if (r.status == 404)
        return QObject::tr("连接成功(/models 端点不支持,属正常) %1").arg(head);
    return QObject::tr("连接成功(HTTP %1) %2").arg(r.status).arg(head);
}

AiConfigDialog::AiConfigDialog(AiProviderStore *store, QWidget *parent, const QString &theme)
    : QDialog(parent)
    , store_(store)
    , theme_(theme)
    , dark_(theme == QLatin1String("dark"))
{
    setWindowTitle(tr("模型设置"));
    setMinimumSize(QSize(760, 480));
    resize(940, 640);
    setObjectName(QStringLiteral("aiConfigDialog"));
    const QColor bg(dark_ ? "#0d0d11" : theme == QLatin1String("paper") ? "#fffdf8" : "#f6f7fa");
    const QColor fg(dark_ ? "#e4e4e7" : "#253041");
    applyCaptionFrame(bg, fg);
    ProviderLogos::ensureOpenAiKnock();

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    view_ = new WebViewHost(this);
    lay->addWidget(view_);

    // 首帧主题:document 创建时写入,避免先闪一帧浅色再切主题
    const QString boot = QStringLiteral(
        "(function(){try{var t='%1';window.msCfgTheme=t;"
        "(document.documentElement||document).setAttribute('data-theme',t);}catch(e){}})();")
        .arg(theme_);
    view_->start(AppData::cacheDir() + QStringLiteral("/webview-data"),
                 QStringLiteral("aicfg.local"), QDir(webRoot()).absolutePath(),
                 QStringLiteral("https://aicfg.local/aiconfig.html?v=8"), boot);
    connect(view_, &WebViewHost::pageReady, this, [this] { pushState(); });
    connect(view_, &WebViewHost::message, this, &AiConfigDialog::onMessage);
}

AiConfigDialog::~AiConfigDialog() = default;

void AiConfigDialog::applyCaptionFrame(const QColor &bg, const QColor &fg)
{
    using SetAttribute = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    static auto setAttribute = dwm ? reinterpret_cast<SetAttribute>(
        GetProcAddress(dwm, "DwmSetWindowAttribute")) : nullptr;
    if (!setAttribute) return;
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    const BOOL useDark = dark_;
    const COLORREF caption = RGB(bg.red(), bg.green(), bg.blue());
    const COLORREF ink = RGB(fg.red(), fg.green(), fg.blue());
    setAttribute(hwnd, 20, &useDark, sizeof(useDark));
    setAttribute(hwnd, 35, &caption, sizeof(caption));
    setAttribute(hwnd, 36, &ink, sizeof(ink));
}

// ── C++ → 页面:整个状态 ─────────────────────────────────────────
void AiConfigDialog::pushState(const QString &statusText, bool error)
{
    if (!view_)
        return;
    const QJsonObject st = stateJson(statusText, error);
    view_->runScript(QStringLiteral("window.mscfg && window.mscfg.apply(%1);")
        .arg(QString::fromUtf8(QJsonDocument(st).toJson(QJsonDocument::Compact))));
}

QJsonObject AiConfigDialog::stateJson(const QString &statusText, bool error) const
{
    const QString current = store_->currentName();
    QJsonArray providers;
    for (const AiProvider &p : store_->all()) {
        if (p.protocol == Protocol::Unsupported)
            continue;   // 协议来源不支持的(桌面端导入等)不进列表
        const QString state = p.apiKey.trimmed().isEmpty() ? tr("未配置 API Key")
                            : p.effectiveModelId().trimmed().isEmpty() ? tr("未配置模型")
                            : p.baseUrl.trimmed().isEmpty() ? tr("未配置 API 地址")
                            : p.importedFrom.startsWith(QLatin1String("cc-switch:")) ? tr("来自 cc-switch")
                            : tr("本机配置");
        const bool on = p.name.compare(current, Qt::CaseInsensitive) == 0;
        const QString stateLine = on ? tr("当前 · %1").arg(state) : state;

        // 行 logo = 第一个启用模型自己的品牌(默认用第一个模型的);
        // 识别不到 → 供应商级 key
        QStringList ids;
        for (const AiModelCfg &m : p.models)
            if (m.enabled) ids << m.id;
        QString rowKey;
        for (const AiModelCfg &m : p.models) {
            if (!m.enabled) continue;
            rowKey = ProviderLogos::keyForModel(m.id);
            if (!rowKey.isEmpty()) break;
        }
        if (rowKey.isEmpty()) rowKey = ProviderLogos::keyFor(p.name, ids);
        QString file = ProviderLogos::file(rowKey, dark_);
        bool blackPad = rowKey == QLatin1String("kimi") || rowKey == QLatin1String("xiaomimimo");
        if (rowKey == QLatin1String("openai")) {
            // 白结抠底文件 + 黑圆角垫:深底方块在 20/30px 下糊成一团
            file = QStringLiteral("openai-knock.png");
            blackPad = true;
        }

        QJsonArray models;
        for (const AiModelCfg &m : p.models) {
            QJsonObject mo{
                {QStringLiteral("id"), m.id},
                {QStringLiteral("display"), displayModelId(m.id)},
                {QStringLiteral("contextWindow"), m.contextWindow},
                {QStringLiteral("maxOutput"), m.maxOutput},
                {QStringLiteral("smartConfig"), m.smartConfig},
                {QStringLiteral("thinkLevels"), QJsonArray::fromStringList(m.thinkLevels)},
                {QStringLiteral("inImage"), m.inImage},
                {QStringLiteral("inVideo"), m.inVideo},
                {QStringLiteral("inPdf"), m.inPdf},
                {QStringLiteral("capStructured"), m.capStructured},
                {QStringLiteral("capSearch"), m.capSearch},
                {QStringLiteral("capSystem"), m.capSystem},
                {QStringLiteral("enabled"), m.enabled},
                {QStringLiteral("isCurrent"), on && m.id == p.currentModel},   // 仅当前启用的供应商的当前模型标“当前”
            };
            models.append(mo);
        }

        providers.append(QJsonObject{
            {QStringLiteral("name"), p.name},
            {QStringLiteral("current"), on},
            {QStringLiteral("protocol"), protocolName(p.protocol)},
            {QStringLiteral("baseUrl"), p.baseUrl},
            {QStringLiteral("apiKey"), p.apiKey},
            {QStringLiteral("from"), p.importedFrom},
            {QStringLiteral("models"), models},
            {QStringLiteral("currentModel"), p.currentModel},
            {QStringLiteral("logo"), QJsonObject{{QStringLiteral("img"), file},
                                                 {QStringLiteral("blackPad"), blackPad}}},
            {QStringLiteral("stateLine"), stateLine},
        });
    }

    return QJsonObject{
        {QStringLiteral("theme"), theme_},
        {QStringLiteral("catalog"), modelCatalog()},
        {QStringLiteral("providers"), providers},
        {QStringLiteral("settings"), QJsonObject{
             {QStringLiteral("autoCc"), store_->autoImportCcSwitch()},
             {QStringLiteral("ccApp"), store_->ccSwitchApp()},
             {QStringLiteral("streamWrite"),
              AppSettings().value(QStringLiteral("aiStreamWrite"), true).toBool()},
             {QStringLiteral("filePath"),
              QDir::toNativeSeparators(AiProviderStore::defaultFilePath())}}},
        {QStringLiteral("status"), QJsonObject{{QStringLiteral("text"), statusText},
                                               {QStringLiteral("error"), error}}},
    };
}

// ── 页面 → C++:命令 ─────────────────────────────────────────────
void AiConfigDialog::onMessage(const QJsonObject &obj)
{
    if (obj.value(QStringLiteral("t")).toString() != QLatin1String("cfg"))
        return;
    const QString op = obj.value(QStringLiteral("op")).toString();

    if (op == QLatin1String("save") || op == QLatin1String("setCurrent")) {
        const QString err = saveProvider(obj, op == QLatin1String("setCurrent"));
        if (!err.isEmpty())
            pushState(err, true);
        else
            pushState(op == QLatin1String("setCurrent")
                          ? tr("当前配置:%1").arg(selectedName_)
                          : tr("已保存 %1").arg(selectedName_));
        return;
    }
    if (op == QLatin1String("delete")) {
        const QString name = obj.value(QStringLiteral("name")).toString();
        const QString err = store_->remove(name);
        if (!err.isEmpty()) {
            pushState(err, true);
            return;
        }
        selectedName_ = store_->currentName();
        pushState(tr("已删除 %1").arg(name));
        return;
    }
    if (op == QLatin1String("importMs")) {
        QString report;
        const int n = store_->importFromMsAgent(&report);
        pushState(report, n < 0);
        return;
    }
    if (op == QLatin1String("importCc")) {
        QString report;
        const int n = store_->importFromCcSwitch(&report);
        pushState(report, n < 0);
        return;
    }
    if (op == QLatin1String("autoCc")) {
        const bool on = obj.value(QStringLiteral("on")).toBool();
        const QString err = store_->setAutoImportCcSwitch(on);
        if (!err.isEmpty()) {
            pushState(err, true);
            return;
        }
        if (on) {
            QString report;
            const int n = store_->importFromCcSwitch(&report, true);
            pushState(report, n < 0);
        } else {
            pushState(tr("已关闭自动导入,已有配置保留"));
        }
        return;
    }
    if (op == QLatin1String("ccApp")) {
        const QString err = store_->setCcSwitchApp(obj.value(QStringLiteral("app")).toString());
        if (!err.isEmpty()) {
            pushState(err, true);
            return;
        }
        QString report;
        const int n = store_->importFromCcSwitch(&report, true);
        pushState(report, n < 0);
        return;
    }
    if (op == QLatin1String("streamWrite")) {
        AppSettings().setValue(QStringLiteral("aiStreamWrite"),
                               obj.value(QStringLiteral("on")).toBool());
        pushState(tr("已更新流式写入设置"));
        return;
    }
    if (op == QLatin1String("test")) {
        // 用页面当前表单(未保存也可测)+ 指定模型,后台线程跑连接自检
        AiProvider p = providerFromJson(obj.value(QStringLiteral("provider")).toObject());
        const QString model = obj.value(QStringLiteral("model")).toString();
        if (!model.isEmpty())
            p.currentModel = model;
        QPointer<AiConfigDialog> self(this);
        std::thread([self, p]() {
            const AiDoctor::Result r = AiDoctor::run(p);
            bool ok = false;
            const QString text = shortTestResult(r, &ok);
            QMetaObject::invokeMethod(self.data(), [self, text, ok]() {
                if (self)
                    self->pushState(text, !ok);
            }, Qt::QueuedConnection);
        }).detach();
        return;
    }
    if (op == QLatin1String("close")) {
        accept();
        return;
    }
}

// 表单 JSON → AiProvider(saveProvider / test 共用)
static AiProvider providerFromJson(const QJsonObject &pj)
{
    AiProvider p;
    p.name = pj.value(QStringLiteral("name")).toString().trimmed();
    p.protocol = protocolFromName(pj.value(QStringLiteral("protocol")).toString());
    p.baseUrl = pj.value(QStringLiteral("baseUrl")).toString().trimmed();
    p.apiKey = pj.value(QStringLiteral("apiKey")).toString().trimmed();
    p.currentModel = pj.value(QStringLiteral("currentModel")).toString();
    for (const QJsonValue &mv : pj.value(QStringLiteral("models")).toArray()) {
        const QJsonObject mo = mv.toObject();
        AiModelCfg c;
        c.id = mo.value(QStringLiteral("id")).toString().trimmed();
        if (c.id.isEmpty())
            continue;
        c.contextWindow = mo.value(QStringLiteral("contextWindow")).toInt();
        c.maxOutput = mo.value(QStringLiteral("maxOutput")).toInt();
        c.smartConfig = mo.value(QStringLiteral("smartConfig")).toBool(true);
        c.thinkLevels.clear();   // AiModelCfg 默认 {low,high}:先清再填,否则每次保存翻倍
        for (const QJsonValue &lv : mo.value(QStringLiteral("thinkLevels")).toArray())
            c.thinkLevels << lv.toString();
        c.inImage = mo.value(QStringLiteral("inImage")).toBool();
        c.inVideo = mo.value(QStringLiteral("inVideo")).toBool();
        c.inPdf = mo.value(QStringLiteral("inPdf")).toBool();
        c.capStructured = mo.value(QStringLiteral("capStructured")).toBool();
        c.capSearch = mo.value(QStringLiteral("capSearch")).toBool();
        c.capSystem = mo.value(QStringLiteral("capSystem")).toBool();
        c.enabled = mo.value(QStringLiteral("enabled")).toBool(true);
        p.models.append(c);
    }
    return p;
}

QString AiConfigDialog::saveProvider(const QJsonObject &msg, bool asCurrent)
{
    const QJsonObject pj = msg.value(QStringLiteral("provider")).toObject();
    AiProvider p = providerFromJson(pj);
    if (p.name.isEmpty())
        return tr("名称不能为空");
    if (p.protocol == Protocol::Unsupported)
        return tr("API 格式不支持");
    const bool creating = msg.value(QStringLiteral("creating")).toBool();
    const QString original = msg.value(QStringLiteral("originalName")).toString();
    if (!creating && !original.isEmpty()) {
        if (const AiProvider *old = store_->find(original)) {
            p.id = old->id;
            p.importedFrom = old->importedFrom;
            p.importedId = old->importedId;
            p.sourceConfig = old->sourceConfig;
            p.contextWindow = old->contextWindow;
        }
    }
    QString err = creating ? store_->add(p) : store_->upsert(p, original);
    if (!err.isEmpty())
        return err;
    if (asCurrent) {
        err = store_->setCurrent(p.name);
        if (!err.isEmpty())
            return err;
    }
    selectedName_ = p.name;
    return QString();
}
