// Export dialog and the "file.export" / "file.exportFrame" commands.

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "core/Document.h"
#include "io/export/ExportWriters.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {

using io::ExportFormat;

class ExportDialog : public QDialog {
    Q_OBJECT

public:
    ExportDialog(Document *doc, bool frameOnly, QWidget *parent)
        : QDialog(parent)
        , m_doc(doc)
        , m_frameOnly(frameOnly)
    {
        setWindowTitle(frameOnly ? tr("Export Current Frame") : tr("Export"));
        setMinimumWidth(440);
        Preferences *prefs = Preferences::instance();
        const Scene &scene = doc->scene();
        const int maxFrame = std::max(1, scene.frameCount);

        if (frameOnly)
            m_formats = { ExportFormat::SinglePng, ExportFormat::SingleJpeg };
        else
            m_formats = { ExportFormat::PngSequence, ExportFormat::SinglePng,
                ExportFormat::SingleJpeg, ExportFormat::Gif, ExportFormat::SpriteSheet,
                ExportFormat::VideoMp4, ExportFormat::VideoMov, ExportFormat::VideoWebm,
                ExportFormat::PngSequence16, ExportFormat::TiffSequence16,
                ExportFormat::ExrSequence, ExportFormat::PsdSequence };
        QStringList names;
        for (ExportFormat f : m_formats)
            names << io::exportFormatName(f);

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 8);
        auto *form = new OptionsForm(this);
        root->addWidget(form);

        const int savedFormat = prefs->value(QStringLiteral("export/format"), 0).toInt();
        int startIndex = 0;
        for (int i = 0; i < m_formats.size(); ++i)
            if (int(m_formats[i]) == savedFormat)
                startIndex = i;

        form->addSection(tr("Format"));
        m_format = form->addCombo(tr("Format"), names, startIndex, [this](int) { formatChanged(); });

        // Range
        form->addSection(tr("Frames"));
        m_range = form->addCombo(
            tr("Range"), { tr("All frames"), tr("Current frame"), tr("Custom") }, frameOnly ? 1 : 0,
            [this](int) { updateEnabled(); });
        auto *rangeRow = new QWidget(this);
        auto *rh = new QHBoxLayout(rangeRow);
        rh->setContentsMargins(0, 0, 0, 0);
        m_from = new QSpinBox(rangeRow);
        m_to = new QSpinBox(rangeRow);
        for (QSpinBox *sb : { m_from, m_to })
            sb->setRange(1, maxFrame);
        m_from->setValue(1);
        m_to->setValue(maxFrame);
        rh->addWidget(m_from);
        rh->addWidget(new QLabel(tr("to"), rangeRow));
        rh->addWidget(m_to);
        form->addWidget(tr("From / to"), rangeRow);
        connect(m_from, &QSpinBox::valueChanged, this, [this](int v) {
            if (m_to->value() < v)
                m_to->setValue(v);
        });
        connect(m_to, &QSpinBox::valueChanged, this, [this](int v) {
            if (m_from->value() > v)
                m_from->setValue(v);
        });

        // Size
        form->addSection(tr("Size"));
        m_scale = new QSpinBox(this);
        m_scale->setRange(5, 800);
        m_scale->setSuffix(QStringLiteral(" %"));
        m_scale->setValue(prefs->value(QStringLiteral("export/scale"), 100).toInt());
        m_sizeLabel = new QLabel(this);
        m_sizeLabel->setProperty("dim", true);
        auto *sizeRow = new QWidget(this);
        auto *sh = new QHBoxLayout(sizeRow);
        sh->setContentsMargins(0, 0, 0, 0);
        sh->addWidget(m_scale);
        sh->addWidget(m_sizeLabel, 1);
        form->addWidget(tr("Scale"), sizeRow);
        connect(m_scale, &QSpinBox::valueChanged, this, [this](int) { updateSize(); });

        form->addSection(tr("Options"));
        m_transparent = form->addCheck(tr("Transparent background"),
            prefs->value(QStringLiteral("export/transparent"), false).toBool(), [](bool) {});
        m_gifLoop = form->addCheck(tr("GIF: loop forever"),
            prefs->value(QStringLiteral("export/gifLoop"), true).toBool(), [](bool) {});
        m_gifDither = form->addCheck(tr("GIF: dithering"),
            prefs->value(QStringLiteral("export/gifDither"), true).toBool(), [](bool) {});
        m_columns = new QSpinBox(this);
        m_columns->setRange(0, 256);
        m_columns->setSpecialValueText(tr("Auto"));
        m_columns->setValue(prefs->value(QStringLiteral("export/sheetColumns"), 0).toInt());
        form->addWidget(tr("Sheet columns"), m_columns);
        m_padding = new QSpinBox(this);
        m_padding->setRange(0, 64);
        m_padding->setSuffix(QStringLiteral(" px"));
        m_padding->setValue(prefs->value(QStringLiteral("export/sheetPadding"), 2).toInt());
        form->addWidget(tr("Sheet padding"), m_padding);
        m_trim = form->addCheck(tr("Trim transparent margins"),
            prefs->value(QStringLiteral("export/sheetTrim"), false).toBool(), [](bool) {});

        m_tiffLzw = form->addCheck(tr("TIFF 16-bit: LZW compression"),
            prefs->value(QStringLiteral("export/tiffLzw"), true).toBool(), [](bool) {},
            tr("Smaller files; every TIFF reader supports it."));
        m_exrZip = form->addCheck(tr("OpenEXR: ZIP compression"),
            prefs->value(QStringLiteral("export/exrZip"), true).toBool(), [](bool) {},
            tr("Lossless. Colour is written as linear light, premultiplied, 16-bit half float."));
        m_psdDepth = form->addCombo(tr("Layered PSD depth"), { tr("8 bit"), tr("16 bit") },
            prefs->value(QStringLiteral("export/psd16"), true).toBool() ? 1 : 0, [](int) {});

        form->addSection(tr("Output"));
        auto *pathRow = new QWidget(this);
        auto *ph = new QHBoxLayout(pathRow);
        ph->setContentsMargins(0, 0, 0, 0);
        m_path = new QLineEdit(pathRow);
        auto *browse = new QPushButton(tr("Browse..."), pathRow);
        ph->addWidget(m_path, 1);
        ph->addWidget(browse);
        form->addWidget(tr("File"), pathRow);
        connect(browse, &QPushButton::clicked, this, &ExportDialog::browse);

        m_path->setText(defaultPath());
        form->addStretch();

        auto *buttons = new QDialogButtonBox(this);
        auto *ok = buttons->addButton(tr("Export"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
        ok->setDefault(true);
        root->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &ExportDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        formatChanged();
    }

    io::ExportSettings settings() const
    {
        io::ExportSettings s;
        s.format = currentFormat();
        const int last = std::max(0, m_doc->scene().frameCount - 1);
        switch (m_range->currentIndex()) {
        case 0:
            s.from = 0;
            s.to = last;
            break;
        case 1:
            s.from = s.to = std::clamp(m_doc->currentFrame(), 0, last);
            break;
        default:
            s.from = m_from->value() - 1;
            s.to = m_to->value() - 1;
            break;
        }
        s.scale = m_scale->value() / 100.0;
        s.transparent = m_transparent->isChecked();
        s.gifLoop = m_gifLoop->isChecked();
        s.gifDither = m_gifDither->isChecked();
        s.sprite.columns = m_columns->value();
        s.sprite.padding = m_padding->value();
        s.sprite.trim = m_trim->isChecked();
        s.tiffLzw = m_tiffLzw->isChecked();
        s.exrZip = m_exrZip->isChecked();
        s.psd16 = m_psdDepth->currentIndex() == 1;
        s.path = m_path->text().trimmed();
        return s;
    }

    void accept() override
    {
        if (m_path->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, windowTitle(), tr("Choose an output file first."));
            return;
        }
        // Make sure the file name carries the right extension.
        const ExportFormat f = currentFormat();
        QString path = m_path->text().trimmed();
        const QString ext = io::exportFormatExtension(f);
        if (!io::exportFormatIsSequence(f) && f != ExportFormat::SpriteSheet
            && QFileInfo(path).suffix().compare(ext, Qt::CaseInsensitive) != 0
            && !(f == ExportFormat::SingleJpeg
                && QFileInfo(path).suffix().compare(QStringLiteral("jpeg"), Qt::CaseInsensitive)
                    == 0))
            path = io::stripExtension(path) + QLatin1Char('.') + ext;
        m_path->setText(path);

        const io::ExportSettings s = settings();
        QString probe = s.path;
        if (io::exportFormatIsSequence(f))
            probe = io::sequenceFileName(s.path, s.from, ext);
        if (QFileInfo::exists(probe)) {
            const auto r = QMessageBox::question(this, windowTitle(),
                tr("\"%1\" already exists. Replace it?").arg(QFileInfo(probe).fileName()));
            if (r != QMessageBox::Yes)
                return;
        }
        Preferences *prefs = Preferences::instance();
        prefs->setValue(QStringLiteral("export/format"), int(f));
        prefs->setValue(QStringLiteral("export/scale"), m_scale->value());
        prefs->setValue(QStringLiteral("export/transparent"), m_transparent->isChecked());
        prefs->setValue(QStringLiteral("export/gifLoop"), m_gifLoop->isChecked());
        prefs->setValue(QStringLiteral("export/gifDither"), m_gifDither->isChecked());
        prefs->setValue(QStringLiteral("export/sheetColumns"), m_columns->value());
        prefs->setValue(QStringLiteral("export/sheetPadding"), m_padding->value());
        prefs->setValue(QStringLiteral("export/sheetTrim"), m_trim->isChecked());
        prefs->setValue(QStringLiteral("export/tiffLzw"), m_tiffLzw->isChecked());
        prefs->setValue(QStringLiteral("export/exrZip"), m_exrZip->isChecked());
        prefs->setValue(QStringLiteral("export/psd16"), m_psdDepth->currentIndex() == 1);
        prefs->setValue(QStringLiteral("export/dir"), QFileInfo(s.path).absolutePath());
        QDialog::accept();
    }

private:
    ExportFormat currentFormat() const
    {
        return m_formats.value(m_format->currentIndex(), ExportFormat::PngSequence);
    }

    QString baseName() const
    {
        const Document *d = m_doc;
        QString n = d->filePath().isEmpty() ? d->scene().name : QFileInfo(d->filePath()).completeBaseName();
        n = n.trimmed();
        if (n.isEmpty())
            n = tr("animation");
        return n;
    }

    QString defaultPath() const
    {
        Preferences *prefs = Preferences::instance();
        QString dir = m_doc->filePath().isEmpty()
            ? prefs->value(QStringLiteral("export/dir"), prefs->lastDirectory()).toString()
            : QFileInfo(m_doc->filePath()).absolutePath();
        if (dir.isEmpty())
            dir = QDir::homePath();
        return QDir(dir).filePath(baseName() + QLatin1Char('.') + io::exportFormatExtension(currentFormat()));
    }

    void formatChanged()
    {
        // Keep the folder and name, swap the extension.
        const QString cur = m_path->text().trimmed();
        const QString ext = io::exportFormatExtension(currentFormat());
        if (!cur.isEmpty())
            m_path->setText(io::stripExtension(cur) + QLatin1Char('.') + ext);
        updateEnabled();
        updateSize();
    }

    void updateEnabled()
    {
        const ExportFormat f = currentFormat();
        const bool single = f == ExportFormat::SinglePng || f == ExportFormat::SingleJpeg;
        m_range->setEnabled(!single && !m_frameOnly);
        m_from->setEnabled(!single && !m_frameOnly && m_range->currentIndex() == 2);
        m_to->setEnabled(m_from->isEnabled());
        m_transparent->setEnabled(io::exportFormatSupportsAlpha(f));
        m_gifLoop->setEnabled(f == ExportFormat::Gif);
        m_gifDither->setEnabled(f == ExportFormat::Gif);
        const bool sheet = f == ExportFormat::SpriteSheet;
        m_columns->setEnabled(sheet);
        m_padding->setEnabled(sheet);
        m_trim->setEnabled(sheet);
        m_tiffLzw->setEnabled(f == ExportFormat::TiffSequence16);
        m_exrZip->setEnabled(f == ExportFormat::ExrSequence);
        m_psdDepth->setEnabled(f == ExportFormat::PsdSequence);
    }

    void updateSize()
    {
        const QSize sz
            = io::exportSize(m_doc->scene(), m_scale->value() / 100.0, io::exportFormatIsVideo(currentFormat()));
        m_sizeLabel->setText(tr("%1 x %2 px").arg(sz.width()).arg(sz.height()));
    }

    void browse()
    {
        const ExportFormat f = currentFormat();
        const QString ext = io::exportFormatExtension(f);
        const QString filter = tr("%1 (*.%2)").arg(io::exportFormatName(f), ext);
        const QString chosen = QFileDialog::getSaveFileName(this, tr("Export To"), m_path->text(), filter, nullptr,
            QFileDialog::DontConfirmOverwrite);
        if (!chosen.isEmpty())
            m_path->setText(chosen);
    }

    Document *m_doc;
    bool m_frameOnly;
    QVector<ExportFormat> m_formats;
    QComboBox *m_format = nullptr;
    QComboBox *m_range = nullptr;
    QSpinBox *m_from = nullptr;
    QSpinBox *m_to = nullptr;
    QSpinBox *m_scale = nullptr;
    QLabel *m_sizeLabel = nullptr;
    QCheckBox *m_transparent = nullptr;
    QCheckBox *m_gifLoop = nullptr;
    QCheckBox *m_gifDither = nullptr;
    QSpinBox *m_columns = nullptr;
    QSpinBox *m_padding = nullptr;
    QCheckBox *m_trim = nullptr;
    QCheckBox *m_tiffLzw = nullptr;
    QCheckBox *m_exrZip = nullptr;
    QComboBox *m_psdDepth = nullptr;
    QLineEdit *m_path = nullptr;
};

void runExport(const AppContext &ctx, bool frameOnly)
{
    if (!ctx.doc)
        return;
    QWidget *parent = ctx.window;
    ExportDialog dlg(ctx.doc, frameOnly, parent);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const io::ExportSettings s = dlg.settings();

    QProgressDialog progress(QObject::tr("Exporting..."), QObject::tr("Cancel"), 0,
        std::max(1, s.to - s.from + 1), parent);
    progress.setWindowTitle(QObject::tr("Export"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);
    QApplication::processEvents();

    QString error;
    bool cancelled = false;
    const bool ok = io::exportScene(
        ctx.doc->scene(), s,
        [&](int done, int total) {
            progress.setMaximum(total);
            progress.setValue(done);
            QApplication::processEvents();
            return !progress.wasCanceled();
        },
        &error, &cancelled);
    progress.close();
    if (cancelled)
        return;
    if (!ok) {
        QMessageBox::warning(parent, QObject::tr("Export"), error);
        return;
    }
    QMessageBox box(QMessageBox::Information, QObject::tr("Export"), QObject::tr("Export finished."), QMessageBox::Ok, parent);
    QPushButton *reveal = box.addButton(QObject::tr("Show in Folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == reveal)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(s.path).absolutePath()));
}

} // namespace

WP_REGISTER_COMMAND({ "file.export", QT_TRANSLATE_NOOP("wp::Commands", "&Export..."), "File", 520,
    "Ctrl+E", [](const AppContext &ctx) { runExport(ctx, false); }, {}, {}, "actions/export" })
WP_REGISTER_COMMAND({ "file.exportFrame",
    QT_TRANSLATE_NOOP("wp::Commands", "Export Current Frame as Image..."), "File", 530,
    "Ctrl+Shift+E", [](const AppContext &ctx) { runExport(ctx, true); }, {}, {}, "actions/export" })

} // namespace wp

#include "ExportDialog.moc"
