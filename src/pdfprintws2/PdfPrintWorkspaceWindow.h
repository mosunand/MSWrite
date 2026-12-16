#pragma once
// PdfPrintWorkspaceWindow.h — PDF 打印工作台独立窗口(参考图主界面)。
// 结构:客户区标题行 + [缩略图 | 预览 | 设置] + 底部操作栏 + 任务面板。
// 支持 PDF 文件拖入与命令行路径打开。

#include <QWidget>
#include <QPointer>

#include "PrintSettings.h"
#include "PrintLayoutEngine.h"

class QLabel;
class QToolButton;
class QPushButton;
class QVBoxLayout;

namespace Pws {

class PrintWorkspace;

class PdfPrintWorkspaceWindow : public QWidget {
    Q_OBJECT
public:
    explicit PdfPrintWorkspaceWindow(QWidget *parent = nullptr);
    void setTheme(const QString &theme);
    bool isBusy() const;
signals:
    void closeRequested();
public:
    void openPath(const QString &path);      // 外部/命令行入口
    void setActivePage(int page);            // 0-based(阅读器联动)

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void chooseFile();
    void showHelp();
    void toggleTheme();

private:
    void buildUi();
    void updateTitle();


    PrintWorkspace *m_ws = nullptr;
    QWidget *m_wsHost = nullptr;
    QVBoxLayout *m_root = nullptr;
    QLabel *m_fileLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_logo = nullptr;
    QToolButton *m_closeBtn = nullptr;
    QToolButton *m_helpBtn = nullptr;
    QToolButton *m_themeBtn = nullptr;
    bool m_dark = false;
    bool m_embedded = false;
    int m_pendingPage = 0;
};

} // namespace Pws
