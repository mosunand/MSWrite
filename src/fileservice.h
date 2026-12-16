#pragma once

#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>

// ─────────────────────────────────────────────────────────────────────
// AppData:可移植数据根。配置/缓存/日志/AI 数据默认全部跟随 exe
// (不写 C 盘的注册表与 %APPDATA%),整体布局:
//
//   <exe>/MSWriteData/
//     mswrite.ini           ← 全部应用配置(原注册表,首启自动迁移)
//     ai-providers.json     ← AI 供应商 + API Key(原 %APPDATA%,首启迁入)
//     ai-session.json       ← AI 对话会话(同上)
//     logs/mswrite.log      ← 运行日志 / ai-doctor.txt / ai-smoke.txt
//     cache/webview-data/   ← WebView2 用户数据
//     cache/export-tmp/     ← 导出/打印临时页
//     documents/            ← 默认文档保存目录(用户可在设置里改到任意位置)
//     images/               ← 中央图片池(跟随"文档保存位置"派生)
//
// 绿色版:整个目录拷走即完成迁移,卸载不残留。
// ─────────────────────────────────────────────────────────────────────
namespace AppData {

QString rootDir();               // <exe>/MSWriteData
QString logDir();                // root/logs
QString cacheDir();              // root/cache
QString documentsDir();          // root/documents
QString iniPath();               // root/mswrite.ini
// 全局唯一配置入口(IniFormat;首次调用前请先 migrateOnce)
QSettings appSettings();
// 首次运行迁移:旧注册表配置 + %APPDATA% 的 AI 配置/会话 → 可移植目录。
// 幂等:ini 已存在即跳过。在 main() 里、任何设置读取之前调用。
void migrateOnce();

} // namespace AppData

// 便捷别名:全局可见的 AppSettings()(内部转调 AppData::appSettings)。
// 全项目所有配置读写统一走这个入口,不再出现裸 QSettings。
inline QSettings AppSettings() { return AppData::appSettings(); }

// 文件读写与用户偏好(配置统一存 MSWriteData/mswrite.ini,见 AppData 说明)
class FileService : public QObject
{
    Q_OBJECT
public:
    explicit FileService(QObject *parent = nullptr);

    // 源文件编码:读取时嗅探,保存时按原编码写回(GBK 老文档不会被改成 UTF-8)
    enum class Encoding { Utf8, Utf8Bom, Utf16LE, Utf16BE, Gbk };

    // 读取 Markdown:BOM -> UTF-16/UTF-8;无 BOM 先严格试 UTF-8,失败回退
    // GBK/GB18030(经 Win32 代码页,与系统 ACP 是否为 UTF-8 Beta 无关)。
    // encOut 回传嗅探结果;crlfOut 回传是否 CRLF 行尾(保存时原样保留,
    // 否则 Windows 老文档一保存整篇 diff)
    static QString readFile(const QString &path, bool *ok = nullptr,
                            Encoding *encOut = nullptr, bool *crlfOut = nullptr);
    static bool readBytes(const QString &path, qint64 limit, QByteArray *data);
    // 按指定编码写出(默认 UTF-8 无 BOM,与 Typora 一致)。
    // actualEnc(可选出参):实际落盘编码 —— GBK 文档出现无法表示的字符
    // (emoji/生僻字)时整体退回 UTF-8,调用方应同步自己的编码状态并提示,
    // 否则下次保存会按旧编码再震荡回去
    static bool writeFile(const QString &path, const QString &content,
                          Encoding enc = Encoding::Utf8,
                          Encoding *actualEnc = nullptr);
    // 以显式编码重新解码磁盘文件(不嗅探):"以编码重新打开"的乱码自救路径。
    // enc=Utf8/Bom 变体按对应方式解码;Gbk 走 Win32 代码页,解不动返回 ok=false
    static QString readFileWithEncoding(const QString &path, Encoding enc,
                                        bool *ok = nullptr, bool *crlfOut = nullptr);

    // 未命名文档的默认文件名:取文档开头首个非空行(跳过代码围栏整体,
    // 忽略公式定界符),剥掉 Markdown 标记(# / ** / $ / > / 列表等)。返回已清理
    // 的安全文件名;文档为空或没有可用行时返回空串(调用方回退默认名)。
    static QString titleFromMarkdown(const QString &markdown);
    // Windows 文件名清理:去非法字符/折叠空白/截断/去尾部点。幂等。
    static QString sanitizeFileName(QString name);

    static QStringList markdownFilters();

    // 最近文件(最多 10 条,读取时过滤已不存在的)
    void pushRecentFile(const QString &path);
    QStringList recentFiles() const;

    QString lastOpenedFile() const;
    void setLastOpenedFile(const QString &path);

    QString lastWorkspace() const;
    void setLastWorkspace(const QString &path);

    // 文档默认保存目录:用户可改;首次为 MSWriteData/documents(可移植根)
    QString defaultSaveDir() const;
    void setDefaultSaveDir(const QString &path);

    QString lastTheme() const;
    void setLastTheme(const QString &theme);
};
