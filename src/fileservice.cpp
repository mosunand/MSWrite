#include "fileservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStringConverter>
#include <QTextStream>
#include <QDateTime>

#include <algorithm>
#include <QRegularExpression>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

// ---------------------------------------------------------------------------
// AppData:可移植数据根(布局见 fileservice.h)。绿色软件约定:
// 一切配置/缓存/日志跟随 exe,卸载不残留,整个目录拷走即完成迁移。
// ---------------------------------------------------------------------------
namespace AppData {

QString rootDir()
{
    // MSWRITE_DATA_DIR 覆盖:测试进程据此把整个数据根隔离到临时目录,
    // 不会写坏真实 build/MSWriteData(单一入口的收益之一)
    const QString override = qEnvironmentVariable("MSWRITE_DATA_DIR");
    if (!override.isEmpty()) {
        QDir().mkpath(override);
        return override;
    }
    // exe 同级 MSWriteData:文档/配置/缓存的公共根
    const QString dir = QCoreApplication::applicationDirPath()
                        + QStringLiteral("/MSWriteData");
    QDir().mkpath(dir);
    return dir;
}

QString logDir()
{
    const QString dir = rootDir() + QStringLiteral("/logs");
    QDir().mkpath(dir);
    return dir;
}

QString cacheDir()
{
    const QString dir = rootDir() + QStringLiteral("/cache");
    QDir().mkpath(dir);
    return dir;
}

QString documentsDir()
{
    const QString dir = rootDir() + QStringLiteral("/documents");
    QDir().mkpath(dir);
    return dir;
}

QString iniPath()
{
    return rootDir() + QStringLiteral("/mswrite.ini");
}

// 全局唯一配置入口:INI 文件(原先是注册表 HKCU\Software\Mswrite)
QSettings appSettings()
{
    return QSettings(iniPath(), QSettings::IniFormat);
}

void migrateOnce()
{
    logDir();
    cacheDir();
    QSettings ini(iniPath(), QSettings::IniFormat);
    if (!ini.allKeys().isEmpty())
        return;                    // 已是可移植布局(或老用户早已用上 ini):跳过

    // ① 注册表 → mswrite.ini。旧版默认 QSettings() = 组织/应用 Mswrite/Mswrite,
    //    即 HKCU\Software\Mswrite\Mswrite;按键全量搬移,注册表原件保留不删
    //    (迁移成功后可手动清理,程序不再回头读它)
    QSettings reg(QSettings::NativeFormat, QSettings::UserScope,
                  QStringLiteral("Mswrite"), QStringLiteral("Mswrite"));
    const QStringList regKeys = reg.allKeys();
    for (const QString &key : regKeys)
        ini.setValue(key, reg.value(key));
    if (!regKeys.isEmpty())
        qWarning() << "Mswrite: 已迁移注册表配置" << regKeys.size() << "项 →" << iniPath();

    // ② %APPDATA%/Mswrite 的 AI 配置/会话 → MSWriteData 根(目标存在则不动)
    const QString legacyAppData = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"))
                                + QStringLiteral("/Mswrite");
    static const char *kLegacyFiles[] = { "ai-providers.json", "ai-session.json" };
    for (const char *name : kLegacyFiles) {
        const QString src = legacyAppData + QLatin1Char('/') + QLatin1String(name);
        const QString dst = rootDir() + QLatin1Char('/') + QLatin1String(name);
        if (QFileInfo(src).isFile() && !QFileInfo(dst).exists()) {
            if (QFile::copy(src, dst))
                qWarning() << "Mswrite: 已迁移" << name << "→" << dst;
        }
    }
    ini.sync();
}

} // namespace AppData

namespace {
constexpr int kMaxRecent = 10;
constexpr qint64 kMaxDocumentBytes = 64 * 1024 * 1024;

QByteArray encodeWith(const QString &text, QStringConverter::Encoding enc)
{
    QStringEncoder encoder(enc);
    return encoder(text);
}

// 本地编码(GBK/GB18030)解码。必须走 Win32 显式代码页:
// 本机 ACP 是 65001(Windows"UTF-8 全球语言支持"Beta),QStringConverter::System
// 在这里就是 UTF-8,拿它解 GBK 只会得到一片 U+FFFD —— 老文档照旧被毁。
// 54936(GB18030)是 GBK 的超集,能同时吃下 GBK 与 GB18030 文本;
// 取不到再退 936(纯 GBK)。
QString decodeLegacy(const QByteArray &raw, bool *valid)
{
    *valid = true;
    if (raw.isEmpty())
        return {};
#ifdef Q_OS_WIN
    for (UINT cp : { 54936u, 936u }) {
        const int n = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS,
                                          raw.constData(), int(raw.size()), nullptr, 0);
        if (n <= 0)
            continue;
        std::wstring w(size_t(n), L'\0');
        if (MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, raw.constData(), int(raw.size()),
                                w.data(), n) > 0)
            return QString::fromWCharArray(w.data(), n);
    }
#endif
    *valid = false;
    return {};
}

QByteArray encodeLegacy(const QString &text, bool *usedUtf8 = nullptr)
{
    if (usedUtf8) *usedUtf8 = false;
    if (text.isEmpty())
        return {};
#ifdef Q_OS_WIN
    // 关键:必须用 WC_NO_BEST_FIT_CHARS 询问"能否无损表示"。
    // 若按默认标志(0)询问,Win32 会把任何字符一律当成功,只是把无法表示的
    // 字符替换成 '?' 再返回长度 —— emoji/生僻字会静默毁掉,而保存照常"成功"。
    // GB18030 严格校验 UTF-16；GBK 检查 usedDefault，均拒绝静默替换。
    const auto *w = reinterpret_cast<const wchar_t *>(text.utf16());
    for (UINT cp : { 54936u, 936u }) {
        // GB18030 requires null default-character pointers; GBK needs a flag
        // preventing best-fit substitution. Win32 rejects mixing those rules.
        const DWORD flags = cp == 54936u ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
        BOOL usedDefault = FALSE;
        BOOL *used = cp == 54936u ? nullptr : &usedDefault;
        int n = WideCharToMultiByte(cp, flags, w, int(text.size()), nullptr, 0, nullptr, used);
        if (n <= 0)
            continue;
        QByteArray out(n, Qt::Uninitialized);
        if (WideCharToMultiByte(cp, flags, w, int(text.size()),
                                out.data(), n, nullptr, used) > 0
            && !usedDefault)
            return out;
        // 有字符无法表示(usedDefault)或直接失败:换下一个代码页,都不行则退回 UTF-8
    }
#endif
    // 有字符无法表示(usedDefault)或直接失败:两个代码页都不行则退回 UTF-8。
    // 必须把回退报给调用方 —— 否则调用方仍记着 GBK、磁盘已是 UTF-8,
    // 下次保存按旧编码再震荡回去(此函数是匿名命名空间,出参足矣)
    if (usedUtf8) *usedUtf8 = true;
    return text.toUtf8();
}

// QStringEncoder 对 UTF-16/32 默认会再写一份 BOM;我们自己已经在
// writeFile 里预置了 FF FE / FE FF,再走 Encoder 就会双重 BOM,重开多一个 U+FEFF。
QByteArray encodeUtf16(const QString &text, bool bigEndian)
{
    const int n = text.size();
    QByteArray out(n * 2, Qt::Uninitialized);
    const ushort *src = text.utf16();
    auto *dst = reinterpret_cast<unsigned char *>(out.data());
    for (int i = 0; i < n; ++i) {
        const ushort u = src[i];
        if (bigEndian) {
            dst[i * 2]     = static_cast<unsigned char>(u >> 8);
            dst[i * 2 + 1] = static_cast<unsigned char>(u & 0xff);
        } else {
            dst[i * 2]     = static_cast<unsigned char>(u & 0xff);
            dst[i * 2 + 1] = static_cast<unsigned char>(u >> 8);
        }
    }
    return out;
}
} // namespace

FileService::FileService(QObject *parent)
    : QObject(parent)
{
}

bool FileService::readBytes(const QString &path, qint64 limit, QByteArray *data)
{
    if (!data) return false;
    data->clear();
    if (limit < 0 || limit > kMaxDocumentBytes || !QFileInfo(path).isFile()) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return false;
    const QByteArray bytes = file.read(limit + 1);
    if (file.error() != QFile::NoError || bytes.size() > limit || !file.atEnd()) return false;
    *data = bytes;
    return true;
}

QString FileService::readFile(const QString &path, bool *ok, Encoding *encOut, bool *crlfOut)
{
    if (ok) *ok = false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (ok) *ok = false;
        return {};
    }
    // Refuse huge/nonregular files and incomplete reads instead of treating
    // their partial data as a successfully opened document eligible for save.
    if (!QFileInfo(path).isFile() || f.size() > kMaxDocumentBytes) return {};
    QByteArray raw = f.read(kMaxDocumentBytes + 1);
    if (f.error() != QFile::NoError || raw.size() > kMaxDocumentBytes || !f.atEnd()) return {};
    Encoding enc = Encoding::Utf8;
    QString text;

    // BOM 常量必须带显式长度:const char* 构造 QByteArray 会在 \x00 处
    // 截断 —— "\x00\x00\xFE\xFF" 实际是空前缀,startsWith("") 恒真,
    // 所有普通文件都会掉进 UTF-32BE 分支被拒开(MswriteCoreTests 抓到的
    // P0,四轮逐行精读都没看见,因为字面量"看起来"是对的)
    static const QByteArray kUtf32LeBom("\xFF\xFE\x00\x00", 4);
    static const QByteArray kUtf32BeBom("\x00\x00\xFE\xFF", 4);
    if (raw.startsWith("\xEF\xBB\xBF")) {
        enc = Encoding::Utf8Bom;
        QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        text = decoder(raw.mid(3));
        if (decoder.hasError()) return {};
    } else if (raw.startsWith(kUtf32LeBom)) {
        // UTF-32LE 的 BOM 以 FF FE 开头,必须先于 UTF-16LE 判定,否则
        // 整篇解成夹 NUL 的"成功"乱码并按 UTF-16 重写坏文件
        enc = Encoding::Utf8;   // 无 UTF-32 落盘格式:内容无损转 UTF-8 保存
        QStringDecoder decoder(QStringConverter::Utf32LE, QStringConverter::Flag::Stateless);
        text = decoder(raw.mid(4));
        if (decoder.hasError()) return {};
    } else if (raw.startsWith(kUtf32BeBom)) {
        enc = Encoding::Utf8;
        QStringDecoder decoder(QStringConverter::Utf32BE, QStringConverter::Flag::Stateless);
        text = decoder(raw.mid(4));
        if (decoder.hasError()) return {};
    } else if (raw.startsWith("\xFF\xFE")) {
        if ((raw.size() - 2) % 2 != 0) return {};
        enc = Encoding::Utf16LE;
        QStringDecoder decoder(QStringConverter::Utf16LE, QStringConverter::Flag::Stateless);
        text = decoder(raw.mid(2));
        if (decoder.hasError()) return {};
    } else if (raw.startsWith("\xFE\xFF")) {
        if ((raw.size() - 2) % 2 != 0) return {};
        enc = Encoding::Utf16BE;
        QStringDecoder decoder(QStringConverter::Utf16BE, QStringConverter::Flag::Stateless);
        text = decoder(raw.mid(2));
        if (decoder.hasError()) return {};
    } else {
        // 无 BOM:先按 UTF-8 严格解码,失败说明不是 UTF-8(中文 Windows 上
        // 多为 GBK/936),回退系统 ANSI 代码页 —— 否则整个文件会变乱码,
        // 且保存时按乱码写回,原文件被永久破坏
        QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        text = utf8(raw);
        if (utf8.hasError()) {
            // 无 BOM 的 UTF-16(老程序导出常见):采样前 8KB 按 0x00 字节的
            // 奇偶分布判字节序 —— ASCII 区高位 0 落在奇数位(LE)/偶数位(BE)。
            // 判定用相对占优(一侧 > 4×另一侧且自身 ≥12.5%)而非绝对占比:
            // emoji 等代理对的低位 0x00 会落在"另一侧",绝对阈值会漏判
            const qsizetype sample = qMin<qsizetype>(raw.size(), 8192) & ~qsizetype(1);
            qsizetype evenZero = 0, oddZero = 0;
            for (qsizetype i = 0; i < sample; i += 2) {
                if (raw[i] == '\0') ++evenZero;
                if (raw[i + 1] == '\0') ++oddZero;
            }
            const bool looksLe = sample > 0 && oddZero > 4 * evenZero && oddZero * 4 > sample / 2;
            const bool looksBe = sample > 0 && evenZero > 4 * oddZero && evenZero * 4 > sample / 2;
            if (looksLe || looksBe) {
                if (raw.size() % 2 != 0) return {};   // 奇数长度无法整字解码
                enc = looksLe ? Encoding::Utf16LE : Encoding::Utf16BE;
                QStringDecoder decoder(looksLe ? QStringConverter::Utf16LE
                                               : QStringConverter::Utf16BE,
                                       QStringConverter::Flag::Stateless);
                text = decoder(raw);
                if (decoder.hasError()) return {};
            } else {
                // 既不是 UTF-8 也不是无 BOM 的 UTF-16 → 按 GBK/GB18030 解。
                // GB18030 几乎能"合法"吃下任意字节流(Big5/Shift-JIS/1252 会
                // 解出满屏乱码),自动保存再写回就把乱码固化、原文件被毁。
                // 防御:GBK 解出的文本必须"像中文文档"—— 含 CJK 或至少
                // 不含高密度替换符/罕见垃圾字符;解出来可疑就拒开并提示
                // 用"以编码重新打开"自救,绝不带乱码进入可保存状态
                enc = Encoding::Gbk;
                bool valid = false;
                text = decodeLegacy(raw, &valid);
                if (!valid) return {};
                qsizetype cjk = 0, suspect = 0;
                const qsizetype n = text.size();
                for (qsizetype i = 0; i < n; ++i) {
                    const char16_t ch = text.at(i).unicode();
                    if ((ch >= 0x4E00 && ch <= 0x9FFF) || (ch >= 0x3400 && ch <= 0x4DBF))
                        ++cjk;
                    else if (ch >= 0xE000 && ch <= 0xF8FF)   // 私用区:GBK 误解的典型产物
                        ++suspect;
                }
                // 纯 ASCII/短文件别误杀:无 CJK 且长度可观、或替换符密度高 → 可疑
                const bool suspicious = n > 512 && cjk == 0
                    && (suspect * 100 > n || !text.isValidUtf16());
                if (suspicious) return {};
            }
        }
    }

    if (!text.isValidUtf16()) return {};
    // 二进制防线:解码"成功"的文本里出现 NUL 或高密度控制符(排除
    // \t\n\r\f\v)只可能是可执行文件等被误当文档打开 —— 拒绝比乱码安全,
    // 同时兜住 GBK 误判流与无 BOM 嗅探的漏网
    {
        qsizetype bad = 0;
        const qsizetype n = text.size();
        for (qsizetype i = 0; i < n; ++i) {
            const char16_t ch = text.at(i).unicode();
            if (ch == 0 || (ch < 0x20 && ch != 0x09 && ch != 0x0A
                            && ch != 0x0D && ch != 0x0C && ch != 0x0B))
                ++bad;
        }
        if (bad * 50 > n) return {};   // 控制符 >2% 拒绝
    }
    // Inspect decoded text: UTF-16 stores a zero byte between CR and LF.
    if (crlfOut) *crlfOut = text.contains(QStringLiteral("\r\n"));
    if (ok) *ok = true;
    if (encOut) *encOut = enc;
    return text;
}

bool FileService::writeFile(const QString &path, const QString &content, Encoding enc,
                            Encoding *actualEnc)
{
    if (actualEnc) *actualEnc = enc;
    if (content.size() > kMaxDocumentBytes || !content.isValidUtf16()) return false;
    QByteArray raw;
    bool gbkFellBack = false;
    switch (enc) {
    case Encoding::Utf8Bom:
        raw = QByteArray("\xEF\xBB\xBF", 3) + encodeWith(content, QStringConverter::Utf8);
        break;
    case Encoding::Utf16LE:
        raw = QByteArray("\xFF\xFE", 2) + encodeUtf16(content, false);
        break;
    case Encoding::Utf16BE:
        raw = QByteArray("\xFE\xFF", 2) + encodeUtf16(content, true);
        break;
    case Encoding::Gbk:
        raw = encodeLegacy(content, &gbkFellBack);
        if (gbkFellBack && actualEnc)
            *actualEnc = Encoding::Utf8;   // GBK 写不下(emoji 等):整体退 UTF-8
        break;
    case Encoding::Utf8:
        raw = content.toUtf8();
        break;
    default:
        return false; // An invalid enum must not produce an empty successful save.
    }

    // 先写临时文件再原子替换:断电/杀进程时不会留下被截断的半成品覆盖原稿
    if (raw.size() > kMaxDocumentBytes) return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    if (f.write(raw) != raw.size())
        return false;
    return f.commit();
}

// 以显式编码重新解码磁盘文件(不嗅探):"以编码重新打开"的乱码自救。
// 返回空串 + ok=false 表示该编码解不动;文本可解但仍是乱码由用户自己
// 换编码再试 —— 本函数只保证"不会写出比磁盘更差的内容"
QString FileService::readFileWithEncoding(const QString &path, Encoding enc,
                                          bool *ok, bool *crlfOut)
{
    if (ok) *ok = false;
    if (crlfOut) *crlfOut = false;
    QByteArray raw;
    if (!readBytes(path, kMaxDocumentBytes, &raw) || raw.isEmpty())
        return {};
    // 剥 BOM:显式编码路径下 BOM 只影响解码起点,不参与编码判定
    if (enc == Encoding::Utf8Bom) {
        if (raw.startsWith("\xEF\xBB\xBF")) raw.remove(0, 3);
    } else if (enc == Encoding::Utf16LE || enc == Encoding::Utf16BE) {
        if ((enc == Encoding::Utf16LE && raw.startsWith("\xFF\xFE"))
            || (enc == Encoding::Utf16BE && raw.startsWith("\xFE\xFF")))
            raw.remove(0, 2);
    }
    QString text;
    switch (enc) {
    case Encoding::Utf8:
    case Encoding::Utf8Bom: {
        QStringDecoder d(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        text = d(raw);
        if (d.hasError()) return {};
        break;
    }
    case Encoding::Utf16LE:
    case Encoding::Utf16BE: {
        if (raw.size() % 2 != 0) return {};
        QStringDecoder d(enc == Encoding::Utf16LE ? QStringConverter::Utf16LE
                                                   : QStringConverter::Utf16BE,
                         QStringConverter::Flag::Stateless);
        text = d(raw);
        if (d.hasError()) return {};
        break;
    }
    case Encoding::Gbk: {
        bool valid = false;
        text = decodeLegacy(raw, &valid);
        if (!valid) return {};
        break;
    }
    default:
        return {};
    }
    if (!text.isValidUtf16()) return {};
    if (crlfOut) *crlfOut = text.contains(QStringLiteral("\r\n"));
    if (ok) *ok = true;
    return text;
}

QStringList FileService::markdownFilters()
{
    return { QStringLiteral("Markdown 与 PDF (*.md *.markdown *.mdown *.txt *.pdf)"),
             QStringLiteral("Markdown 文档 (*.md *.markdown *.mdown *.txt)"),
             QStringLiteral("PDF 文档 (*.pdf)"),
             QStringLiteral("所有文件 (*.*)") };
}

// ---------------------------------------------------------------------------
// 默认文件名:文档开头正文 → 安全文件名
// ---------------------------------------------------------------------------

QString FileService::sanitizeFileName(QString name)
{
    // \x00 不能进 PCRE 模式串(C 字符串截断):NUL 单独删,控制字符从 \x01 起。
    // 先折叠空白(\s 含 tab/LF/CR,如 "空白\t制表" → "空白 制表"),再删残余控制符
    static const QRegularExpression blanks(QStringLiteral("\\s+"));
    static const QRegularExpression illegal(
        QStringLiteral("[\\\\/:*?\"<>|\\x01-\\x1f]"));
    name.remove(QChar(0));
    name.replace(blanks, QStringLiteral(" "));
    name.remove(illegal);
    name = name.trimmed();
    if (name.size() > 60) {
        int length = 60;
        if (name.at(length - 1).isHighSurrogate()) --length;
        name = name.left(length).trimmed();
    }
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    static const QRegularExpression reserved(QStringLiteral(
        "^(?:CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(?:\\.|$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(name).hasMatch()) name.prepend(QLatin1Char('_'));
    return name;
}

QString FileService::titleFromMarkdown(const QString &markdown)
{
    if (markdown.isEmpty())
        return {};
    // 只看开头:标题候选不会埋在 64KB 之后;超大文档不必全文扫描
    QString prefix = markdown.left(64 * 1024);
    prefix.remove(QChar(0xfeff));
    static const QRegularExpression comments(QStringLiteral("<!--[\\s\\S]*?(?:-->|$)"));
    prefix.remove(comments);
    static const QRegularExpression frontMatter(QStringLiteral(
        "^---[ \\t]*\\r?\\n[\\s\\S]*?\\n(?:---|\\.\\.\\.)[ \\t]*(?:\\r?\\n|$)"));
    prefix.remove(frontMatter);
    const QStringList lines = prefix.split(QRegularExpression(QStringLiteral("\\r\\n|[\\r\\n]")));

    // 行首块级标记:可重复组合(# 标题、> 引用、- 列表、1. 有序、[x] 任务)
    static const QRegularExpression lead(QStringLiteral(
        "^(?:#{1,6}\\s+|>\\s?|[-*+]\\s+|\\d{1,9}[.)]\\s+|\\[[ xX]\\]\\s+)+"));
    // 行内标记(顺序重要:先链接后 HTML,先定界符后通配)
    static const QRegularExpression image(
        QStringLiteral("!\\[([^\\]]*)\\]\\([^)]*\\)"));
    static const QRegularExpression link(
        QStringLiteral("\\[([^\\]]*)\\]\\([^)]*\\)"));
    static const QRegularExpression htmlTag(QStringLiteral("<[^>]*>"));
    static const QRegularExpression boldUnder(QStringLiteral("__([^_]+)__"));
    static const QRegularExpression italUnder(QStringLiteral("_([^_\\s]+)_"));
    static const QRegularExpression displayMath(QStringLiteral("\\$\\$([^$]+)\\$\\$"));
    static const QRegularExpression inlineMath(QStringLiteral("\\$([^$]+)\\$"));
    static const QRegularExpression closingHeading(QStringLiteral("\\s+#+\\s*$"));
    static const QRegularExpression markersOnly(QStringLiteral("^[\\s#*_~`$>+\\-=]+$"));
    static const QRegularExpression referenceLink(QStringLiteral("!?\\[([^\\]]+)\\]\\[[^\\]]*\\]"));

    bool inFence = false;
    QChar fenceChar;
    int fenceLength = 0;
    static const QRegularExpression fenceOpen(QStringLiteral("^(`{3,}|~{3,})"));

    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (inFence) {
            // 闭合:行首同类字符长度不小于开围栏,且之后无其他内容
            int len = 0;
            while (len < line.size() && line.at(len) == fenceChar)
                ++len;
            if (len >= fenceLength && line.mid(len).trimmed().isEmpty())
                inFence = false;
            continue;
        }
        const auto fence = fenceOpen.match(line);
        if (fence.hasMatch()) {
            inFence = true;
            fenceChar = line.at(0);
            fenceLength = fence.captured(1).size();
            continue;
        }
        if (line == QLatin1String("$$")) {
            continue;
        }
        if (line.isEmpty() || markersOnly.match(line).hasMatch())
            continue;

        QString t = line;
        t.remove(lead);
        if (line.startsWith(QLatin1Char('#'))) t.remove(closingHeading);
        t.replace(image, QStringLiteral("\\1"));
        t.replace(link, QStringLiteral("\\1"));
        t.replace(referenceLink, QStringLiteral("\\1"));
        t.remove(htmlTag);
        t.replace(displayMath, QStringLiteral("\\1"));
        t.replace(inlineMath, QStringLiteral("\\1"));
        t.replace(boldUnder, QStringLiteral("\\1"));
        t.replace(italUnder, QStringLiteral("\\1"));
        t.remove(QLatin1Char('*'));
        t.remove(QLatin1Char('~'));
        t.remove(QLatin1Char('`'));
        t.remove(QLatin1Char('$'));
        t.remove(QChar(0x200b));
        const QString name = sanitizeFileName(t);
        if (!name.isEmpty())
            return name;
        // 整行剥完为空(纯标记行/空公式):继续找下一行
    }
    return {};
}

void FileService::pushRecentFile(const QString &path)
{
    QSettings s = AppSettings();
    QStringList files = s.value(QStringLiteral("recentFiles")).toStringList();
    // Windows 路径大小写/分隔符不敏感:C:\a.md 与 C:/a.md 是同一文件,
    // 不归一去重会产生重复项;顺带把已不存在的死项清掉,别让它们挤掉活项
    const QString norm = QDir::fromNativeSeparators(path);
    for (auto it = files.begin(); it != files.end();) {
        const bool same = QDir::fromNativeSeparators(*it).compare(norm, Qt::CaseInsensitive) == 0;
        if (same || !QFileInfo::exists(*it))
            it = files.erase(it);
        else
            ++it;
    }
    files.prepend(path);
    while (files.size() > kMaxRecent)
        files.removeLast();
    s.setValue(QStringLiteral("recentFiles"), files);
}

QStringList FileService::recentFiles() const
{
    QSettings s = AppSettings();
    QStringList files = s.value(QStringLiteral("recentFiles")).toStringList();
    // 过滤已删除的文件
    files.erase(std::remove_if(files.begin(), files.end(),
                               [](const QString &p) { return !QFileInfo::exists(p); }),
                files.end());
    return files;
}

QString FileService::lastOpenedFile() const
{
    return AppSettings().value(QStringLiteral("lastFile")).toString();
}

void FileService::setLastOpenedFile(const QString &path)
{
    AppSettings().setValue(QStringLiteral("lastFile"), path);
}

QString FileService::lastWorkspace() const
{
    return AppSettings().value(QStringLiteral("workspace")).toString();
}

void FileService::setLastWorkspace(const QString &path)
{
    AppSettings().setValue(QStringLiteral("workspace"), path);
}

// 文档默认保存目录:用户改过的用所选;否则 MSWriteData/documents(可移植根)
QString FileService::defaultSaveDir() const
{
    QString dir = AppSettings().value(QStringLiteral("saveDir")).toString();
    if (!dir.isEmpty() && QDir(dir).mkpath(QStringLiteral(".")))
        return QDir::fromNativeSeparators(dir);
    // 默认:可移植数据根的 documents 子目录(用户可在设置里改到任意位置)
    return AppData::documentsDir();
}

void FileService::setDefaultSaveDir(const QString &path)
{
    AppSettings().setValue(QStringLiteral("saveDir"), path);
}

QString FileService::lastTheme() const
{
    // 空 = 用户从未手动选过主题,由调用方按系统深浅决定
    return AppSettings().value(QStringLiteral("theme")).toString();
}

void FileService::setLastTheme(const QString &theme)
{
    AppSettings().setValue(QStringLiteral("theme"), theme);
}
