#include "app/StatusTask.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QProgressBar>
#include <QPushButton>
#include <QStatusBar>

#include <algorithm>

namespace wp {

StatusTask::StatusTask(QMainWindow *window, const QString &label, std::function<void()> onCancel)
    : QObject(window)
    , m_window(window)
{
    if (!window || !window->statusBar())
        return;
    m_widget = new QWidget(window);
    auto *h = new QHBoxLayout(m_widget);
    h->setContentsMargins(0, 0, 0, 0);
    auto *text = new QLabel(label, m_widget);
    text->setProperty("dim", true);
    m_bar = new QProgressBar(m_widget);
    m_bar->setRange(0, 0); // Busy until the first progress report
    m_bar->setFixedWidth(160);
    m_bar->setTextVisible(true);
    m_cancel = new QPushButton(tr("Cancel"), m_widget);
    m_cancel->setFlat(true);
    h->addWidget(text);
    h->addWidget(m_bar);
    h->addWidget(m_cancel);
    connect(m_cancel, &QPushButton::clicked, this, [this, onCancel]() {
        m_cancel->setEnabled(false);
        if (onCancel)
            onCancel();
    });
    window->statusBar()->addPermanentWidget(m_widget);
}

StatusTask::~StatusTask()
{
    if (m_widget) {
        if (m_window && m_window->statusBar())
            m_window->statusBar()->removeWidget(m_widget);
        delete m_widget;
    }
}

void StatusTask::setProgress(int done, int total)
{
    if (!m_bar)
        return;
    m_bar->setRange(0, std::max(1, total));
    m_bar->setValue(std::clamp(done, 0, std::max(1, total)));
}

void StatusTask::finish(const QString &message)
{
    if (m_window && m_window->statusBar())
        m_window->statusBar()->showMessage(message, 6000);
    deleteLater();
}

} // namespace wp
