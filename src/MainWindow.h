#pragma once

#include <QMainWindow>

class QLabel;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    // One-line description of this build, e.g. "Qt 6.8.3 · Ubuntu 24.04 (x86_64)".
    static QString buildInfo();

private slots:
    void showAbout();

private:
    void createMenus();
};
