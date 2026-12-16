// main.cpp — PDF 打印工作台入口。

#include "pdfprintws2/PdfPrintWorkspaceWindow.h"
#include "pdfprintws2/PdfDocumentManager.h"

#include <QApplication>
#include <QTranslator>
#include <QCommandLineParser>
#include <QFile>
#include <QFont>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QTranslator qtChinese;
    if(qtChinese.load(QStringLiteral(":/i18n/qtbase_zh_CN.qm"))) app.installTranslator(&qtChinese);
    app.setApplicationName(QStringLiteral("Mswrite PDF 打印"));
    app.setOrganizationName(QStringLiteral("Mswrite"));
    QFont uiFont(QStringLiteral("Microsoft YaHei UI"), 10);
    app.setFont(uiFont);

    Pws::PdfPrintWorkspaceWindow win;
    win.show();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Mswrite PDF 打印"));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("file"), QStringLiteral("要打印的 PDF 文件"));
    parser.process(app);
    const QStringList positional = parser.positionalArguments();
    if (!positional.isEmpty() && QFile::exists(positional.first()))
        win.openPath(positional.first());

    return app.exec();
}
