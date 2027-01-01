#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QMainWindow;
class QProgressBar;
class QPushButton;
class QWidget;

namespace wp {

// Shows `widget` where the window tells what is going on, until it is deleted.
void showIndicator(QMainWindow *window, QWidget *widget);

// A progress indicator with a Cancel button in the main window's status bar, for work that
// runs in the background (exports, video import). Deleted by finish().
class StatusTask : public QObject {
    Q_OBJECT
public:
    StatusTask(QMainWindow *window, const QString &label, std::function<void()> onCancel);
    ~StatusTask() override;

    void setProgress(int done, int total);
    // Removes the indicator and shows `message` in the status bar for a few seconds.
    void finish(const QString &message);

private:
    QPointer<QMainWindow> m_window;
    QWidget *m_widget = nullptr;
    QProgressBar *m_bar = nullptr;
    QPushButton *m_cancel = nullptr;
};

} // namespace wp
