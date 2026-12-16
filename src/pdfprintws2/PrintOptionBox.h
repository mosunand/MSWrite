#pragma once
#include <QComboBox>
#include <QMenu>
#include <QPushButton>
#include <functional>

namespace Pws {
// Shared print dropdowns: readable popup rows with optional description lines.
class PrintComboBox : public QComboBox {
public:
    explicit PrintComboBox(QWidget *parent=nullptr);
    void showPopup() override;
};

class PrintOptionBox : public PrintComboBox {
public:
    explicit PrintOptionBox(QWidget *parent=nullptr);
    std::function<void()> popup;
    void describe(int index,const QString &text);
    void showPopup() override;
protected:
    void paintEvent(QPaintEvent *) override;
};

class PrintOptionMenu : public QMenu {
public:
    explicit PrintOptionMenu(QWidget *parent=nullptr);
    QMenu *addMenu(const QString &title);
protected:
    void showEvent(QShowEvent *event) override;
private:
    void updateTheme();
};

class PrintCommandButton : public QPushButton {
public:
    explicit PrintCommandButton(QWidget *parent=nullptr);
protected:
    void paintEvent(QPaintEvent *) override;
};
}
