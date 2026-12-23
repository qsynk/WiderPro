// File > Import > Clip Studio Brushes (.sut / .sutg)...

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "core/BrushLibrary.h"
#include "io/brushes/SutReader.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace wp {

namespace {

    void importSutCommand(const AppContext &ctx)
    {
        Preferences *prefs = Preferences::instance();
        const QStringList paths = QFileDialog::getOpenFileNames(ctx.window,
            QObject::tr("Import Clip Studio Brushes"),
            prefs->value(QStringLiteral("import/brushDir"), prefs->lastDirectory()).toString(),
            QObject::tr("Clip Studio Brushes (*.sut *.sutg);;All files (*)"));
        if (paths.isEmpty())
            return;
        prefs->setValue(QStringLiteral("import/brushDir"), QFileInfo(paths.first()).absolutePath());

        BrushLibrary *lib = BrushLibrary::instance();
        QStringList importedIds;
        QStringList allWarnings;
        QStringList errors;
        int unsaved = 0;

        for (const QString &path : paths) {
            QStringList fileWarnings;
            QString err;
            int failed = 0;
            const QStringList ids = importSutFile(path, lib, &fileWarnings, &err, &failed);
            unsaved += failed;
            importedIds += ids;
            for (const QString &w : fileWarnings)
                allWarnings << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), w);
            if (ids.isEmpty() && !err.isEmpty())
                errors << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), err);
        }

        if (importedIds.isEmpty()) {
            QMessageBox::warning(ctx.window, QObject::tr("Import Clip Studio Brushes"),
                errors.isEmpty()
                    ? QObject::tr("No brushes could be imported.")
                    : QObject::tr("Could not import brushes.\n%1").arg(errors.join(QLatin1Char('\n'))));
            return;
        }

        // Select the first imported preset for the appropriate tool and show the Brushes panel.
        if (const BrushPreset *first = lib->preset(importedIds.first())) {
            const QString toolId = first->blend == BrushBlend::Erase
                ? QStringLiteral("eraser")
                : QStringLiteral("brush");
            lib->setCurrentPresetId(toolId, first->id);
        }
        if (auto *w = qobject_cast<MainWindow *>(ctx.window)) {
            w->showPanel(QStringLiteral("brushes"));
            if (allWarnings.isEmpty() && errors.isEmpty()) {
                w->showStatus(QObject::tr("Imported %n Clip Studio brush(es)", "",
                    int(importedIds.size())));
            }
        }

        if (!allWarnings.isEmpty() || !errors.isEmpty()) {
            QStringList notes = errors;
            notes += allWarnings;
            QString text
                = QObject::tr("Imported %n brush(es) with some notes.", "", int(importedIds.size()));
            if (unsaved)
                text += QLatin1Char('\n')
                    + QObject::tr("%n brush(es) could not be saved and will be lost when the "
                                  "application closes.",
                        "", unsaved);
            QMessageBox box(unsaved ? QMessageBox::Warning : QMessageBox::Information,
                QObject::tr("Import Clip Studio Brushes"), text, QMessageBox::Ok, ctx.window);
            box.setDetailedText(notes.join(QLatin1Char('\n')));
            box.exec();
        }
    }

} // namespace

WP_REGISTER_COMMAND({ "file.importSut",
    QT_TRANSLATE_NOOP("wp::Commands", "Clip Studio Brushes (.sut / .sutg)..."), "File/Import", 337,
    {}, [](const AppContext &ctx) { importSutCommand(ctx); }, {}, {}, "actions/import" })

} // namespace wp
