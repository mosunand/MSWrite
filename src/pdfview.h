#pragma once
// pdfview.h — PDF 阅读标签页:连续滚动 + 缩放 + 页码导航 + 目录书签 + 搜索。
// 与 WebViewHost(MD 编辑器)平级,挂在 MainWindow 的 m_stack 里。

#include <QWidget>
#include <QImage>
#include <QElapsedTimer>

class QPdfDocument;
class QQuickWidget;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QToolButton;
class QTreeView;
class QSplitter;
class QTimer;
class PdfPrintPage;

class PdfViewWidget : public QWidget {
    Q_OBJECT
public:
    explicit PdfViewWidget(QWidget *parent = nullptr);
    ~PdfViewWidget() override;

    bool load(const QString &path);  // false = 加载失败
    QString path() const { return m_path; }
    int pageCount() const;
    int currentPage() const;         // 0-based

    void zoomIn();                    // +10%
    void zoomOut();                   // -10%
    void zoomFitWidth();              // 适配宽度(默认)
    void zoomFitPage();              // 适配整页
    void goToPage(int page);         // 0-based

    QWidget *takeReaderToolbar(QWidget *parent);
    QWidget *readerToolbar() const { return m_toolbar; }

    // MainWindow 菜单的"大纲"面板不适用 PDF;这个面板独立弹/收
    void toggleOutline();
    bool hasOutline() const;

    // 打印工作台入口:打开独立打印窗口(携带当前文档与页码)
    void togglePrintView();

    // 搜索(面板内 Ctrl+F)
    void startSearch();
    void searchNext();
    void searchPrev();
    void copySelection();
    void selectAll();
    QString selectedText() const;
    QString pageText(int page) const;
    QImage pageImage(int page) const;
    void setTheme(const QString &theme);

signals:
    void pageChanged(int page, int total); // 状态栏联动
    void zoomChanged(double factor);        // 状态栏联动
    void aiSelectionRequested(const QString &text, int page, bool translate);
    void printWorkspaceRequested(const QString &path, const QString &title, int currentPage);

protected:
    // Ctrl+滚轮缩放 + PageUp/Down/Home/End 键盘翻页
    bool eventFilter(QObject *obj, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void updateNavUi();
    void updateSearchUi();

private:
    void rebuildOutline();
    void runSearch(const QString &text);
    void closeSearch();
    void fitOutlineWidth();
    void updateRenderQuality();
    void saveReadMemory();      // 防抖落盘:当前页码 + 缩放(pdfpage/ pdfzoom/)

    QPdfDocument *m_doc = nullptr;
    QQuickWidget *m_view = nullptr;
    QToolButton *m_printBtn = nullptr;

    // 工具栏
    QLabel *m_pageLabel = nullptr;
    QToolButton *m_prevBtn = nullptr;
    QToolButton *m_nextBtn = nullptr;
    QSpinBox *m_pageSpin = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QWidget *m_toolbar = nullptr;
    QToolButton *m_outlineBtn = nullptr;
    QToolButton *m_fitWidthBtn = nullptr;
    QToolButton *m_fitPageBtn = nullptr;

    // 目录侧栏
    QWidget *m_outlinePanel = nullptr;
    QTreeView *m_outlineTree = nullptr;
    QSplitter *m_splitter = nullptr;
    QTimer *m_outlineTimer = nullptr;
    QTimer *m_qualityTimer = nullptr;
    int m_wheelAccum = 0;              // Ctrl+滚轮缩放的角度累积(触控板捏合平滑)
    QElapsedTimer m_lastWheelTick;     // 上次缩放手势时刻(清残量用)
    bool m_manualOutlineWidth = false;
    bool m_sizingOutline = false;

    // 搜索栏
    QWidget *m_searchBar = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_searchInfo = nullptr;
    QPushButton *m_searchNextBtn = nullptr;
    QPushButton *m_searchPrevBtn = nullptr;

    QString m_path;
    bool m_toolbarHosted = false;
    bool m_loaded = false;
    bool m_spinGuard = false;
    // 阅读记忆:按文件路径记住上次页码与缩放,重开自动恢复
    // (m_restored 门禁:恢复完成前的 UI 刷新不得覆盖已存的记忆)
    QTimer *m_readMemTimer = nullptr;
    bool m_restored = false;
};
