#include "app/space/SpaceBeside.h"

#include "app/MainWindow.h"
#include "app/StatusTask.h"
#include "core/Document.h"
#include "tools/ToolManager.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThread>

namespace wp::space {

void tell(const AppContext &ctx, const QString &text)
{
    if (ctx.tools)
        emit ctx.tools->message(text, 5000);
}

Cancel beside(const AppContext &ctx, const QString &label, std::function<void()> work,
    std::function<void(bool cancelled)> then)
{
    auto cancel = std::make_shared<std::atomic_bool>(false);
    QPointer<StatusTask> status;
    if (auto *window = qobject_cast<MainWindow *>(ctx.window))
        status = new StatusTask(window, label, [cancel] { *cancel = true; });
    const QPointer<Document> doc = ctx.doc;
    QThread *thread = QThread::create(std::move(work));
    QObject::connect(thread, &QThread::finished, qApp, [thread, status, doc, cancel, then] {
        thread->deleteLater();
        if (status)
            status->deleteLater();
        if (doc)
            then(cancel->load());
    });
    thread->start();
    return cancel;
}

} // namespace wp::space
