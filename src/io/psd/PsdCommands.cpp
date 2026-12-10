// File > Import > Photoshop Document, File > Export Frame as Layered PSD.

#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "io/psd/PsdScene.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

class PsdImportDialog : public QDialog {
    Q_OBJECT

public:
    PsdImportDialog(const QString &fileName, const io::psd::PsdDocument &psd, QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(tr("Import Photoshop Document"));
        setMinimumWidth(420);
        Preferences *prefs = Preferences::instance();
        m_options.mode = io::PsdImportMode(
            std::clamp(prefs->value(QStringLiteral("import/psdMode"), 0).toInt(), 0, 2));
        m_options.resizeScene = prefs->value(QStringLiteral("import/psdResize"), true).toBool();
        m_options.extendScene = prefs->value(QStringLiteral("import/psdExtend"), true).toBool();

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 8);
        auto *form = new OptionsForm(this);
        root->addWidget(form);

        int groups = 0, layers = 0;
        for (const io::psd::PsdLayer &l : psd.layers) {
            if (l.kind == io::psd::LayerKind::GroupOpen || l.kind == io::psd::LayerKind::GroupClosed)
                ++groups;
            else if (l.kind == io::psd::LayerKind::Normal)
                ++layers;
        }
        form->addSection(tr("File"));
        auto *info = form->addNote(tr("%1\n%2 x %3 px, %4 bit%5, %6 layers, %7 groups")
                .arg(fileName)
                .arg(psd.width)
                .arg(psd.height)
                .arg(psd.depth)
                .arg(psd.large ? tr(" (PSB)") : QString())
                .arg(layers)
                .arg(groups));
        info->setWordWrap(true);

        form->addSection(tr("Import as"));
        m_mode = form->addCombo(tr("Mode"),
            { tr("Layers (one drawing layer per PSD layer)"),
                tr("Animation cels (groups A, B, C... with drawings 1, 2, 3...)"),
                tr("Flattened (a single layer)") },
            int(m_options.mode), [this](int i) {
                m_options.mode = io::PsdImportMode(i);
                updateNote();
            });
        m_note = form->addNote({});
        m_note->setWordWrap(true);
        form->addSection(tr("Scene"));
        form->addCheck(tr("Resize the scene to the document"), m_options.resizeScene,
            [this](bool on) { m_options.resizeScene = on; },
            tr("Otherwise the image is scaled to fit inside the current scene."));
        m_extend = form->addCheck(tr("Extend the scene to fit all drawings"), m_options.extendScene,
            [this](bool on) { m_options.extendScene = on; },
            tr("Animation cels: make the scene long enough to expose every drawing."));
        form->addStretch();
        updateNote();

        auto *buttons = new QDialogButtonBox(this);
        auto *ok = buttons->addButton(tr("Import"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
        ok->setDefault(true);
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    io::PsdImportOptions options() const { return m_options; }

    void remember() const
    {
        Preferences *prefs = Preferences::instance();
        prefs->setValue(QStringLiteral("import/psdMode"), int(m_options.mode));
        prefs->setValue(QStringLiteral("import/psdResize"), m_options.resizeScene);
        prefs->setValue(QStringLiteral("import/psdExtend"), m_options.extendScene);
    }

private:
    void updateNote()
    {
        switch (m_options.mode) {
        case io::PsdImportMode::Layers:
            m_note->setText(tr("Names, opacity, visibility, blend modes and groups are kept."));
            break;
        case io::PsdImportMode::AnimationCels:
            m_note->setText(tr("Each top-level group becomes a drawing layer; its layers, bottom to "
                               "top, are drawings 1, 2, 3... exposed one per frame."));
            break;
        case io::PsdImportMode::Flatten:
            m_note->setText(tr("All visible layers are merged into one drawing."));
            break;
        }
        m_extend->setEnabled(m_options.mode == io::PsdImportMode::AnimationCels);
    }

    io::PsdImportOptions m_options;
    QLabel *m_note = nullptr;
    QWidget *m_mode = nullptr;
    QCheckBox *m_extend = nullptr;
};

class PsdExportDialog : public QDialog {
    Q_OBJECT

public:
    explicit PsdExportDialog(QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(tr("Export Frame as Layered PSD"));
        setMinimumWidth(380);
        Preferences *prefs = Preferences::instance();
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 8);
        auto *form = new OptionsForm(this);
        root->addWidget(form);
        form->addSection(tr("Format"));
        m_depth = form->addCombo(tr("Bit depth"), { tr("8 bit per channel"), tr("16 bit per channel") },
            prefs->value(QStringLiteral("export/psd16"), true).toBool() ? 1 : 0, [](int) {});
        m_scale = form->addCombo(tr("Size"), { tr("50 %"), tr("100 %"), tr("200 %") },
            prefs->value(QStringLiteral("export/psdScale"), 1).toInt(), [](int) {});
        form->addNote(tr("One PSD layer per drawing layer, rendered through the camera, with "
                         "names, opacity, visibility, blend modes and groups. Layer effects are "
                         "not included."));
        form->addStretch();
        auto *buttons = new QDialogButtonBox(this);
        auto *ok = buttons->addButton(tr("Choose File..."), QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
        ok->setDefault(true);
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    int depth() const { return m_depth->currentIndex() == 1 ? 16 : 8; }
    double scale() const
    {
        static const double scales[] = { 0.5, 1.0, 2.0 };
        return scales[std::clamp(m_scale->currentIndex(), 0, 2)];
    }
    void remember() const
    {
        Preferences::instance()->setValue(QStringLiteral("export/psd16"), depth() == 16);
        Preferences::instance()->setValue(QStringLiteral("export/psdScale"), m_scale->currentIndex());
    }

private:
    QComboBox *m_depth = nullptr;
    QComboBox *m_scale = nullptr;

};

QString startDir()
{
    return Preferences::instance()
        ->value(QStringLiteral("import/dir"), Preferences::instance()->lastDirectory())
        .toString();
}

void importPsdCommand(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    const QString path = QFileDialog::getOpenFileName(ctx.window,
        QObject::tr("Import Photoshop Document"), startDir(),
        QObject::tr("Photoshop Documents (*.psd *.psb);;All files (*)"));
    if (path.isEmpty())
        return;
    Preferences::instance()->setValue(
        QStringLiteral("import/dir"), QFileInfo(path).absolutePath());

    io::psd::PsdDocument psd;
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool read = io::psd::readPsdFile(path, &psd, &error);
    QApplication::restoreOverrideCursor();
    if (!read) {
        QMessageBox::warning(ctx.window, QObject::tr("Import Photoshop Document"),
            QObject::tr("Could not import %1.\n%2").arg(QFileInfo(path).fileName(), error));
        return;
    }
    PsdImportDialog dlg(QFileInfo(path).fileName(), psd, ctx.window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    dlg.remember();

    io::PsdImportReport report;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = io::importPsdDocument(
        ctx.doc, psd, QFileInfo(path).completeBaseName(), dlg.options(), &report, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Import Photoshop Document"), error);
        return;
    }
    if (ctx.canvas)
        ctx.canvas->update();
    if (!report.warnings.isEmpty()) {
        QMessageBox box(QMessageBox::Information, QObject::tr("Import Photoshop Document"),
            QObject::tr("Imported %1 layers and %2 groups with some notes.")
                .arg(report.layers)
                .arg(report.groups),
            QMessageBox::Ok, ctx.window);
        box.setDetailedText(report.warnings.join(QLatin1Char('\n')));
        box.exec();
    } else if (auto *w = qobject_cast<MainWindow *>(ctx.window)) {
        w->showStatus(QObject::tr("Imported %1 layers, %2 drawings from %3")
                          .arg(report.layers)
                          .arg(report.drawings)
                          .arg(QFileInfo(path).fileName()));
    }
}

void exportPsdCommand(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    PsdExportDialog dlg(ctx.window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    dlg.remember();
    const Document *doc = ctx.doc;
    QString dir = doc->filePath().isEmpty()
        ? Preferences::instance()
              ->value(QStringLiteral("export/dir"), Preferences::instance()->lastDirectory())
              .toString()
        : QFileInfo(doc->filePath()).absolutePath();
    QString base = doc->filePath().isEmpty() ? doc->scene().name
                                             : QFileInfo(doc->filePath()).completeBaseName();
    if (base.trimmed().isEmpty())
        base = QObject::tr("frame");
    const int frame = doc->currentFrame();
    const QString suggested
        = QStringLiteral("%1/%2_%3.psd").arg(dir, base).arg(frame + 1, 4, 10, QLatin1Char('0'));
    QString path = QFileDialog::getSaveFileName(ctx.window, QObject::tr("Export Layered PSD"),
        suggested, QObject::tr("Photoshop Document (*.psd);;Large Document (*.psb)"));
    if (path.isEmpty())
        return;
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != QLatin1String("psd") && suffix != QLatin1String("psb"))
        path += QStringLiteral(".psd");
    Preferences::instance()->setValue(QStringLiteral("export/dir"), QFileInfo(path).absolutePath());

    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = io::exportLayeredPsd(doc->scene(), frame, dlg.depth(),
        QFileInfo(path).suffix().toLower() == QLatin1String("psb"), dlg.scale(), path, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(ctx.window, QObject::tr("Export Layered PSD"), error);
        return;
    }
    if (auto *w = qobject_cast<MainWindow *>(ctx.window))
        w->showStatus(QObject::tr("Exported %1").arg(QFileInfo(path).fileName()));
}

} // namespace

WP_REGISTER_COMMAND({ "file.importPsd",
    QT_TRANSLATE_NOOP("wp::Commands", "Photoshop Document (PSD/PSB)..."), "File/Import", 330, {},
    [](const AppContext &ctx) { importPsdCommand(ctx); }, {}, {}, "actions/import" })
WP_REGISTER_COMMAND({ "file.exportPsd",
    QT_TRANSLATE_NOOP("wp::Commands", "Export Frame as Layered PSD..."), "File", 540, {},
    [](const AppContext &ctx) { exportPsdCommand(ctx); }, {}, {}, "actions/export" })

} // namespace wp

#include "PsdCommands.moc"
