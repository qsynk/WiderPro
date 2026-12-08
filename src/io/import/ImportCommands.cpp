// File > Import commands: image as layer, image sequence, dropped file.

#include "app/ActionManager.h"
#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/import/ImageImport.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace wp {

namespace {

class ImportOptionsDialog : public QDialog {
    Q_OBJECT

public:
    ImportOptionsDialog(const QString &title, QWidget *parent)
        : QDialog(parent)
    {
        setWindowTitle(title);
        Preferences *prefs = Preferences::instance();
        m_options.fitToCamera = prefs->value(QStringLiteral("import/fit"), true).toBool();
        m_options.artLayer
            = ArtLayer(std::clamp(prefs->value(QStringLiteral("import/artLayer"), 1).toInt(), 0, 3));
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 8);
        auto *form = new OptionsForm(this);
        form->addCheck(tr("Fit to camera"), m_options.fitToCamera,
            [this](bool on) { m_options.fitToCamera = on; },
            tr("Scale the image to fit inside the camera frame."));
        QStringList arts;
        for (int i = 0; i < kArtLayerCount; ++i)
            arts << artLayerName(ArtLayer(i));
        form->addCombo(tr("Art layer"), arts, int(m_options.artLayer),
            [this](int i) { m_options.artLayer = ArtLayer(i); });
        root->addWidget(form);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    io::ImageImportOptions options() const { return m_options; }

    void remember() const
    {
        Preferences *prefs = Preferences::instance();
        prefs->setValue(QStringLiteral("import/fit"), m_options.fitToCamera);
        prefs->setValue(QStringLiteral("import/artLayer"), int(m_options.artLayer));
    }

private:
    io::ImageImportOptions m_options;
};

io::ImageImportOptions savedOptions()
{
    Preferences *prefs = Preferences::instance();
    io::ImageImportOptions o;
    o.fitToCamera = prefs->value(QStringLiteral("import/fit"), true).toBool();
    o.artLayer = ArtLayer(std::clamp(prefs->value(QStringLiteral("import/artLayer"), 1).toInt(), 0, 3));
    return o;
}

QString startDir()
{
    return Preferences::instance()->value(QStringLiteral("import/dir"),
        Preferences::instance()->lastDirectory()).toString();
}

void rememberDir(const QString &file)
{
    Preferences::instance()->setValue(
        QStringLiteral("import/dir"), QFileInfo(file).absolutePath());
}

void importImages(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    const QStringList files = QFileDialog::getOpenFileNames(
        ctx.window, QObject::tr("Import Image as Layer"), startDir(), io::imageFileFilter());
    if (files.isEmpty())
        return;
    rememberDir(files.first());
    ImportOptionsDialog dlg(QObject::tr("Import Image"), ctx.window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    dlg.remember();
    QString allErrors;
    ctx.doc->beginMacro(QObject::tr("Import Images"));
    for (const QString &f : io::naturalSorted(files)) {
        QString err;
        if (!io::importImageAsLayer(ctx.doc, f, dlg.options(), &err))
            allErrors += err + QLatin1Char('\n');
    }
    ctx.doc->endMacro();
    if (!allErrors.isEmpty())
        QMessageBox::warning(ctx.window, QObject::tr("Import"), allErrors.trimmed());
}

void importSequence(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    const QStringList picked = QFileDialog::getOpenFileNames(
        ctx.window, QObject::tr("Import Image Sequence"), startDir(), io::imageFileFilter());
    if (picked.isEmpty())
        return;
    rememberDir(picked.first());
    const QStringList files = io::naturalSorted(picked);
    ImportOptionsDialog dlg(QObject::tr("Import Image Sequence"), ctx.window);
    if (dlg.exec() != QDialog::Accepted)
        return;
    dlg.remember();
    bool extend = false;
    if (files.size() > ctx.doc->scene().frameCount) {
        QMessageBox box(QMessageBox::Question, QObject::tr("Import Image Sequence"),
            QObject::tr("The sequence has %1 images but the scene is %2 frames long.")
                .arg(files.size())
                .arg(ctx.doc->scene().frameCount),
            QMessageBox::NoButton, ctx.window);
        QAbstractButton *extendBtn = box.addButton(QObject::tr("Extend Scene"), QMessageBox::AcceptRole);
        QAbstractButton *trimBtn = box.addButton(QObject::tr("Import What Fits"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == extendBtn)
            extend = true;
        else if (box.clickedButton() != trimBtn)
            return;
    }
    QString err;
    if (!io::importImageSequence(ctx.doc, files, dlg.options(), extend, &err) && !err.isEmpty())
        QMessageBox::warning(ctx.window, QObject::tr("Import"), err);
}

void importDropped(const AppContext &ctx)
{
    if (!ctx.doc)
        return;
    QAction *a = ActionManager::instance()->action(QStringLiteral("file.importDropped"));
    const QString path = a ? a->data().toString() : QString();
    if (path.isEmpty())
        return;
    if (a)
        a->setData(QVariant());
    if (!io::isSupportedImageFile(path)) {
        QMessageBox::information(ctx.window, QObject::tr("Import"),
            QObject::tr("\"%1\" is not a supported image file.").arg(QFileInfo(path).fileName()));
        return;
    }
    QString err;
    if (!io::importImageAsLayer(ctx.doc, path, savedOptions(), &err))
        QMessageBox::warning(ctx.window, QObject::tr("Import"), err);
}

} // namespace

WP_REGISTER_COMMAND({ "file.importImage", QT_TRANSLATE_NOOP("wp::Commands", "Image as &Layer..."),
    "File/Import", 300, "Ctrl+I", [](const AppContext &ctx) { importImages(ctx); }, {}, {},
    "actions/import" })
WP_REGISTER_COMMAND({ "file.importSequence",
    QT_TRANSLATE_NOOP("wp::Commands", "Image &Sequence..."), "File/Import", 310, {},
    [](const AppContext &ctx) { importSequence(ctx); }, {}, {}, "actions/import" })
WP_REGISTER_COMMAND({ "file.importDropped", QT_TRANSLATE_NOOP("wp::Commands", "Import Dropped File"),
    "File/Import", 320, {}, [](const AppContext &ctx) { importDropped(ctx); } })

} // namespace wp

#include "ImportCommands.moc"
