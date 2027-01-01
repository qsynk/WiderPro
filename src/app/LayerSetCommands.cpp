// Layer sets: save which layers are seen under a name, and export them.

#include "app/CommandRegistry.h"
#include "app/LayerSets.h"
#include "app/MainWindow.h"

#include <QFileDialog>
#include <QMainWindow>
#include <QMessageBox>
#include <QObject>

namespace {

void exportSets(const wp::AppContext &c)
{
    const QString folder = QFileDialog::getExistingDirectory(
        c.window, QObject::tr("Export One Picture per Layer Set"));
    if (folder.isEmpty())
        return;
    QString error;
    const QStringList written = wp::layersets::exportPictures(*c.doc, folder, &error);
    if (written.isEmpty())
        QMessageBox::warning(c.window, QObject::tr("Layer Sets"), error);
    else if (auto *window = qobject_cast<wp::MainWindow *>(c.window))
        window->showStatus(written.size() == 1
                ? QObject::tr("1 picture written.")
                : QObject::tr("%n pictures written.", nullptr, int(written.size())),
            4000);
}

} // namespace

WP_REGISTER_COMMAND({ "layer.saveSet", QT_TRANSLATE_NOOP("wp::Commands", "Save Layer Set"),
    "Layer/Sets", 700, {}, [](const wp::AppContext &c) { wp::layersets::save(*c.doc, {}); },
    [](const wp::AppContext &c) { return c.doc != nullptr; } })

WP_REGISTER_COMMAND({ "layer.exportSets",
    QT_TRANSLATE_NOOP("wp::Commands", "Export Layer Sets as Pictures…"), "Layer/Sets", 701, {},
    exportSets,
    [](const wp::AppContext &c) { return c.doc && !c.doc->scene().layerSets.isEmpty(); } })
