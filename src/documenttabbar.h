#pragma once
#include <QWidget>
#include <QPointer>
#include <QTabBar>
#include <QVector>

// Native tabs share one lane; inactive titles overlap when space is limited.
class DocumentTabBar : public QWidget {
    Q_OBJECT
public:
    explicit DocumentTabBar(QWidget *parent=nullptr);
    void setThemePalette(const QPalette &palette);
    const QPalette &themePalette() const { return m_themePalette; }
    int addTab(const QString &text);
    void removeTab(int index);
    void moveTab(int from,int to);
    int count() const { return m_tabs.size(); }
    int currentIndex() const { return m_current; }
    QString tabText(int index) const;
    void setTabText(int index,const QString &text);
    QString tabToolTip(int index) const;
    void setTabToolTip(int index,const QString &tip);
    QWidget *tabButton(int index,QTabBar::ButtonPosition position) const;
    void setTabButton(int index,QTabBar::ButtonPosition position,QWidget *button);
    QRect tabRect(int index) const;
    int rowCount() const { return m_tabs.isEmpty()?0:1; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
public slots:
    void setCurrentIndex(int index);
signals:
    void currentChanged(int index);
    void tabCloseRequested(int index);
    void tabMoved(int from,int to);
    void createRequested();     // 双击标签栏空白处新建标签(Chrome/Typora 习惯)
protected:
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched,QEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
private:
    struct Tab { QString text,tip;QPointer<QWidget> button;quint64 id=0; };
    struct Row { QTabBar *bar=nullptr;int first=0;int count=0;QRect exposed;quint64 id=0; };
    QPalette m_themePalette;
    QVector<Tab> m_tabs;
    QVector<Row> m_rows;
    QTabBar *m_measure=nullptr;
    int m_current=-1;
    quint64 m_nextId=0,m_pressedId=0;
    QPoint m_pressPosition;
    bool m_rebuilding=false;
    void relayout();
    void updateSelection();
    QVector<int> tabWidths() const;
    int rowHeight() const;
    int tabAt(const QPoint &position) const;
};
