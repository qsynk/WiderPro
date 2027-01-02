// Export dialog and the "file.export" / "file.exportFrame" commands.

#include "app/CommandRegistry.h"
#include "io/export/AnimatedImage.h"
#include "app/Preferences.h"
#include "app/StatusTask.h"
#include "core/Document.h"
#include "io/export/BackgroundExport.h"
#include "io/spec/SpecCheckDialog.h"
#include "io/export/ExportWriters.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QUuid>
#include <QDialogButtonBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QScrollArea>
#include <QVariantMap>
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
        // A drawing, a strip or slides do not move: only pictures of the page.
        m_still = scene.kind != ProjectKind::Animation;
        if (m_still)
            setWindowTitle(tr("Export"));

        if (frameOnly || m_still)
            m_formats = { ExportFormat::SinglePng, ExportFormat::SingleJpeg,
                ExportFormat::SingleWebp, ExportFormat::SingleBmp };
        else
            m_formats = { ExportFormat::PngSequence, ExportFormat::SinglePng,
                ExportFormat::SingleJpeg, ExportFormat::SingleWebp, ExportFormat::SingleBmp,
                ExportFormat::Gif, ExportFormat::SpriteSheet,
                ExportFormat::VideoMp4, ExportFormat::VideoMov, ExportFormat::VideoWebm,
                ExportFormat::PngSequence16, ExportFormat::TiffSequence16,
                ExportFormat::ExrSequence, ExportFormat::PsdSequence, ExportFormat::TgaSequence,
                ExportFormat::CelSequence, ExportFormat::Apng, ExportFormat::AnimatedWebp };
        QStringList names;
        for (ExportFormat f : m_formats)
            names << (m_still ? io::exportFormatExtension(f).toUpper() : io::exportFormatName(f));

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 8);
        auto *form = new OptionsForm(this);
        auto *scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setWidget(form);
        root->addWidget(scroll);
        resize(600, 680);
        addPresets(form);

        const int savedFormat = prefs->value(formatKey(), 0).toInt();
        int startIndex = 0;
        for (int i = 0; i < m_formats.size(); ++i)
            if (int(m_formats[i]) == savedFormat)
                startIndex = i;

        form->addSection(tr("Format"));
        m_format = form->addCombo(tr("Format"), names, startIndex, [this](int) { formatChanged(); });
        m_format->setObjectName("exportFormat");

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
        m_gifLoop = form->addCheck(tr("Loop animation forever"),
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

        m_tgaRle = form->addCheck(tr("TGA: run-length compression"),
            prefs->value(QStringLiteral("export/tgaRle"), false).toBool(), [](bool) {},
            tr("Smaller files for flat colour; 32-bit with alpha either way."));
        const io::CelExportOptions cel = savedCelOptions();
        m_celFormat = form->addCombo(tr("Cels: file format"),
            { tr("PNG"), tr("TGA (32-bit)"), tr("TIFF (16-bit)") }, int(cel.format), [](int) {});
        m_celNaming = form->addCombo(tr("Cels: one file per"),
            { tr("Drawing (A0001)"), tr("Exposure hold (by start frame)") }, int(cel.naming),
            [](int) {});
        m_celCrop = form->addCombo(tr("Cels: image area"),
            { tr("Camera frame"), tr("Drawing bounds") }, int(cel.crop), [](int) {});
        m_celLayout = form->addCombo(tr("Cels: layout"),
            { tr("Flat folder"), tr("Folder per layer"), tr("PaintMan (folder per layer + timing)") },
            int(cel.layout), [](int) {});
        m_celXdts = form->addCheck(tr("Cels: also write the timesheet (XDTS)"), cel.writeXdts,
            [](bool) {}, tr("A timing.csv is written with the cels. For cels the file name picks the output folder."));

        form->addSection(tr("Watermark (flattened outputs only)"));
        m_mark = new QLineEdit(this);
        m_mark->setObjectName("watermarkText");
        m_mark->setMaxLength(128);
        m_mark->setPlaceholderText(tr("Leave empty for no watermark"));
        form->addWidget(tr("Text"), m_mark);
        m_position = form->addCombo(tr("Position"),
            { tr("Top left"), tr("Top right"), tr("Center"), tr("Bottom left"), tr("Bottom right") },
            int(io::MarkPosition::BottomRight), [](int) {});
        m_color = form->addCombo(tr("Text color"), { tr("Gray"), tr("White"), tr("Black") },
            0, [](int) {});
        m_opacity = new QSpinBox(this);
        m_opacity->setObjectName("watermarkOpacity");
        m_opacity->setRange(0, 100);
        m_opacity->setValue(50);
        m_opacity->setSuffix(tr(" %"));
        form->addWidget(tr("Opacity"), m_opacity);

        form->addSection(tr("Process"));
        m_background = form->addCheck(tr("Export in the background"),
            prefs->value(QStringLiteral("export/background"), true).toBool(), [](bool) {},
            tr("Keeps the editor usable. An interrupted export resumes where it stopped."));
        m_specCheck = form->addCheck(tr("Check the studio spec first"),
            prefs->value(QStringLiteral("spec/checkBeforeExport"), false).toBool(), [](bool) {},
            tr("Runs the chosen spec preset (Scene > Studio Spec Check) before exporting."));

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
        switch (io::exportFormatIsSingle(s.format) ? 1 : m_range->currentIndex()) {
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
        s.tgaRle = m_tgaRle->isChecked();
        s.cel = celOptions();
        if (m_mark->isEnabled())
            s.watermark = { m_mark->text(), io::MarkPosition(m_position->currentIndex()),
                m_opacity->value(), m_color->currentIndex() == 1 ? Qt::white
                    : m_color->currentIndex() == 2 ? Qt::black : Qt::darkGray };
        s.contentKey = contentKey();
        s.path = m_path->text().trimmed();
        return s;
    }

    bool background() const { return m_background->isChecked(); }
    bool specCheck() const { return m_specCheck->isChecked(); }

    io::CelExportOptions celOptions() const
    {
        io::CelExportOptions c;
        c.format = io::CelFileFormat(m_celFormat->currentIndex());
        c.naming = io::CelNaming(m_celNaming->currentIndex());
        c.crop = io::CelCrop(m_celCrop->currentIndex());
        c.layout = io::CelLayout(m_celLayout->currentIndex());
        c.writeXdts = m_celXdts->isChecked();
        c.tgaRle = m_tgaRle->isChecked();
        return c;
    }

    // Identifies the scene content for resuming an interrupted background export.
    QString contentKey() const
    {
        if (!m_doc->filePath().isEmpty() && !m_doc->isModified())
            return m_doc->filePath() + QLatin1Char('@')
                + QString::number(QFileInfo(m_doc->filePath()).lastModified().toMSecsSinceEpoch())
                + QLatin1Char('@') + QString::number(QFileInfo(m_doc->filePath()).size());
        // The serial restarts at 0 on every launch, so it is only meaningful together with a
        // per-process nonce: an unsaved or modified document never resumes across restarts.
        static const QString nonce = QUuid::createUuid().toString(QUuid::WithoutBraces);
        return QStringLiteral("session:") + nonce + QLatin1Char(':') + m_doc->filePath()
            + QLatin1Char(':') + QString::number(m_doc->editSerial());
    }

    void accept() override
    {
        if (m_path->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, windowTitle(), tr("Choose an output file first."));
            return;
        }
        // Make sure the file name carries the right extension.
        const ExportFormat f = currentFormat();
        if ((f == ExportFormat::AnimatedWebp || f == ExportFormat::SingleWebp)
            && !io::animatedWebpAvailable()) {
            QMessageBox::warning(this, windowTitle(),
                tr("WebP requires libwebp. Install the library or choose another format."));
            return;
        }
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
        const bool resumable = io::exportResumeStatus(m_doc->scene(), s).available;
        if (f != ExportFormat::CelSequence && !resumable && QFileInfo::exists(probe)) {
            const auto r = QMessageBox::question(this, windowTitle(),
                tr("\"%1\" already exists. Replace it?").arg(QFileInfo(probe).fileName()));
            if (r != QMessageBox::Yes)
                return;
        }
        Preferences *prefs = Preferences::instance();
        prefs->setValue(formatKey(), int(f));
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
        prefs->setValue(QStringLiteral("export/tgaRle"), m_tgaRle->isChecked());
        prefs->setValue(QStringLiteral("export/background"), m_background->isChecked());
        prefs->setValue(QStringLiteral("spec/checkBeforeExport"), m_specCheck->isChecked());
        prefs->setValue(QStringLiteral("export/celFormat"), m_celFormat->currentIndex());
        prefs->setValue(QStringLiteral("export/celNaming"), m_celNaming->currentIndex());
        prefs->setValue(QStringLiteral("export/celCrop"), m_celCrop->currentIndex());
        prefs->setValue(QStringLiteral("export/celLayout"), m_celLayout->currentIndex());
        prefs->setValue(QStringLiteral("export/celXdts"), m_celXdts->isChecked());
        prefs->setValue(QStringLiteral("export/dir"), QFileInfo(s.path).absolutePath());
        QDialog::accept();
    }

private:
    // Only reusable output options belong here. Paths, range, studio checks and
    // execution mode remain specific to the current export.
    void transferPreset(QVariantMap &data, bool load)
    {
        auto check = [&](const QString &key, QCheckBox *box) {
            if (load)
                box->setChecked(data.value(key, box->isChecked()).toBool());
            else
                data.insert(key, box->isChecked());
        };
        auto spin = [&](const QString &key, QSpinBox *box) {
            if (load)
                box->setValue(data.value(key, box->value()).toInt());
            else
                data.insert(key, box->value());
        };
        auto combo = [&](const QString &key, QComboBox *box) {
            if (load)
                box->setCurrentIndex(std::clamp(data.value(key, box->currentIndex()).toInt(),
                    0, box->count() - 1));
            else
                data.insert(key, box->currentIndex());
        };
        if (load) {
            m_format->setCurrentIndex(m_formats.indexOf(ExportFormat(data.value("format").toInt())));
            m_mark->setText(data.value("text").toString());
        } else {
            data.insert("format", int(currentFormat()));
            data.insert("text", m_mark->isEnabled() ? m_mark->text() : QString());
        }
        spin("scale", m_scale);
        check("alpha", m_transparent);
        check("loop", m_gifLoop);
        check("dither", m_gifDither);
        spin("columns", m_columns);
        spin("padding", m_padding);
        check("trim", m_trim);
        check("lzw", m_tiffLzw);
        check("zip", m_exrZip);
        combo("depth", m_psdDepth);
        check("rle", m_tgaRle);
        combo("celFormat", m_celFormat);
        combo("celNaming", m_celNaming);
        combo("celCrop", m_celCrop);
        combo("celLayout", m_celLayout);
        check("xdts", m_celXdts);
        combo("position", m_position);
        combo("color", m_color);
        spin("opacity", m_opacity);
    }

    void addPresets(OptionsForm *form)
    {
        const QString key = QStringLiteral("export/presetsV1");
        auto *row = new QWidget(this);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *names = new QComboBox(row);
        names->setObjectName("exportPreset");
        names->setEditable(true);
        names->setInsertPolicy(QComboBox::NoInsert);
        names->lineEdit()->setMaxLength(80);
        names->lineEdit()->setPlaceholderText(tr("Choose or enter a name"));
        auto refresh = [this, key, names]() {
            names->clear();
            const auto presets = Preferences::instance()->value(key).toMap();
            for (auto it = presets.begin(); it != presets.end(); ++it) {
                const int format = it.value().toMap().value("format", -1).toInt();
                if (m_formats.contains(ExportFormat(format)))
                    names->addItem(it.key());
            }
            names->setCurrentIndex(-1);
        };
        refresh();
        layout->addWidget(names, 1);
        auto *save = new QPushButton(tr("Save"), row);
        save->setObjectName("saveExportPreset");
        auto *remove = new QPushButton(tr("Delete"), row);
        layout->addWidget(save);
        layout->addWidget(remove);
        form->addWidget(tr("Preset"), row);
        connect(names, &QComboBox::activated, this, [this, names, key](int index) {
            auto data = Preferences::instance()->value(key).toMap().value(names->itemText(index)).toMap();
            if (m_formats.contains(ExportFormat(data.value("format", -1).toInt())))
                transferPreset(data, true);
        });
        auto change = [this, names, key, refresh](bool erase) {
            const QString name = names->currentText().trimmed();
            auto *prefs = Preferences::instance();
            auto presets = prefs->value(key).toMap();
            if (name.isEmpty() || (erase && !presets.contains(name)))
                return;
            if (presets.contains(name) && QMessageBox::question(this, tr("Export preset"),
                    erase ? tr("Delete preset “%1”?").arg(name) : tr("Replace preset “%1”?").arg(name),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
            if (erase) {
                presets.remove(name);
            } else {
                QVariantMap data;
                transferPreset(data, false);
                presets.insert(name, data);
            }
            prefs->setValue(key, presets);
            refresh();
            if (!erase)
                names->setCurrentText(name);
        };
        connect(save, &QPushButton::clicked, this, [change] { change(false); });
        connect(remove, &QPushButton::clicked, this, [change] { change(true); });
    }

    QLineEdit *m_mark = nullptr;
    QComboBox *m_position = nullptr;
    QComboBox *m_color = nullptr;
    QSpinBox *m_opacity = nullptr;

    ExportFormat currentFormat() const
    {
        return m_formats.value(m_format->currentIndex(), ExportFormat::PngSequence);
    }

    static io::CelExportOptions savedCelOptions()
    {
        Preferences *prefs = Preferences::instance();
        io::CelExportOptions c;
        c.format = io::CelFileFormat(std::clamp(prefs->value(QStringLiteral("export/celFormat"), 0).toInt(), 0, 2));
        c.naming = io::CelNaming(std::clamp(prefs->value(QStringLiteral("export/celNaming"), 0).toInt(), 0, 1));
        c.crop = io::CelCrop(std::clamp(prefs->value(QStringLiteral("export/celCrop"), 0).toInt(), 0, 1));
        c.layout = io::CelLayout(std::clamp(prefs->value(QStringLiteral("export/celLayout"), 1).toInt(), 0, 2));
        c.writeXdts = prefs->value(QStringLiteral("export/celXdts"), false).toBool();
        return c;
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
        const bool single = io::exportFormatIsSingle(f);
        m_range->setEnabled(!single && !m_frameOnly && !m_still);
        m_from->setEnabled(!single && !m_frameOnly && m_range->currentIndex() == 2);
        m_to->setEnabled(m_from->isEnabled());
        m_transparent->setEnabled(io::exportFormatSupportsAlpha(f));
        m_gifLoop->setEnabled(f == ExportFormat::Gif || f == ExportFormat::Apng
            || f == ExportFormat::AnimatedWebp);
        m_gifDither->setEnabled(f == ExportFormat::Gif);
        const bool sheet = f == ExportFormat::SpriteSheet;
        m_columns->setEnabled(sheet);
        m_padding->setEnabled(sheet);
        m_trim->setEnabled(sheet);
        m_tiffLzw->setEnabled(f == ExportFormat::TiffSequence16);
        m_exrZip->setEnabled(f == ExportFormat::ExrSequence);
        m_psdDepth->setEnabled(f == ExportFormat::PsdSequence);
        m_tgaRle->setEnabled(f == ExportFormat::TgaSequence || f == ExportFormat::CelSequence);
        const bool cels = f == ExportFormat::CelSequence;
        const bool flat = !cels && f != ExportFormat::PsdSequence;
        m_mark->setEnabled(flat);
        m_position->setEnabled(flat);
        m_color->setEnabled(flat);
        m_opacity->setEnabled(flat);
        for (QWidget *w : { static_cast<QWidget *>(m_celFormat), static_cast<QWidget *>(m_celNaming),
                 static_cast<QWidget *>(m_celCrop), static_cast<QWidget *>(m_celLayout),
                 static_cast<QWidget *>(m_celXdts) })
            w->setEnabled(cels);
        showUsed();
    }

    // Only the rows that mean something for the chosen format.
    void showUsed()
    {
        // A row made by addWidget holds its control; the others are the control.
        for (QWidget *w : { static_cast<QWidget *>(m_transparent), static_cast<QWidget *>(m_gifLoop),
                 static_cast<QWidget *>(m_gifDither), static_cast<QWidget *>(m_trim),
                 static_cast<QWidget *>(m_tiffLzw), static_cast<QWidget *>(m_exrZip),
                 static_cast<QWidget *>(m_psdDepth), static_cast<QWidget *>(m_tgaRle),
                 static_cast<QWidget *>(m_celFormat), static_cast<QWidget *>(m_celNaming),
                 static_cast<QWidget *>(m_celCrop), static_cast<QWidget *>(m_celLayout),
                 static_cast<QWidget *>(m_celXdts) })
            w->setVisible(w->isEnabled());
        m_columns->parentWidget()->setVisible(m_columns->isEnabled());
        m_padding->parentWidget()->setVisible(m_padding->isEnabled());
        // The frames of the scene, with their heading.
        QWidget *frames = m_range->parentWidget();
        const bool some = !m_still && !io::exportFormatIsSingle(currentFormat());
        const int at = frames->parentWidget()->layout()->indexOf(frames);
        frames->setVisible(some);
        if (at > 0)
            frames->parentWidget()->layout()->itemAt(at - 1)->widget()->setVisible(some);
        m_specCheck->setVisible(!m_still);
    }

    QString formatKey() const
    {
        return m_still ? QStringLiteral("export/stillFormat") : QStringLiteral("export/format");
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
    bool m_still = false;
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
    QCheckBox *m_tgaRle = nullptr;
    QComboBox *m_celFormat = nullptr;
    QComboBox *m_celNaming = nullptr;
    QComboBox *m_celCrop = nullptr;
    QComboBox *m_celLayout = nullptr;
    QCheckBox *m_celXdts = nullptr;
    QCheckBox *m_background = nullptr;
    QCheckBox *m_specCheck = nullptr;
    QLineEdit *m_path = nullptr;
};

QPointer<io::ExportJob> g_activeJob;

// Starts the export on a worker thread (from a snapshot of the scene) with a progress
// indicator and Cancel in the status bar.
void runBackgroundExport(const AppContext &ctx, const io::ExportSettings &s)
{
    QWidget *parent = ctx.window;
    if (g_activeJob && g_activeJob->isRunning()) {
        QMessageBox::information(parent, QObject::tr("Export"),
            QObject::tr("Another export is still running. Wait for it or cancel it first."));
        return;
    }
    bool resume = true;
    const io::ResumeStatus rs = io::exportResumeStatus(ctx.doc->scene(), s);
    if (rs.available) {
        QMessageBox box(QMessageBox::Question, QObject::tr("Export"),
            QObject::tr("An earlier export of this scene stopped after %1 of %2 frames.")
                .arg(rs.done)
                .arg(rs.total),
            QMessageBox::NoButton, parent);
        QAbstractButton *resumeBtn = box.addButton(QObject::tr("Resume"), QMessageBox::AcceptRole);
        QAbstractButton *restartBtn = box.addButton(QObject::tr("Start Over"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == restartBtn)
            resume = false;
        else if (box.clickedButton() != resumeBtn)
            return;
    }
    auto *job = new io::ExportJob(ctx.doc->scene(), s, resume, parent);
    g_activeJob = job;
    auto *task = new StatusTask(ctx.window, QObject::tr("Exporting..."), [job]() { job->cancel(); });
    QObject::connect(job, &io::ExportJob::progress, task,
        [task](int done, int total) { task->setProgress(done, total); });
    QObject::connect(job, &io::ExportJob::finished, parent,
        [job, task, parent, path = s.path](bool ok, bool cancelled, const QString &error) {
            if (cancelled)
                task->finish(QObject::tr("Export cancelled. Run it again to resume."));
            else if (ok)
                task->finish(QObject::tr("Export finished: %1").arg(QFileInfo(path).fileName()));
            else {
                task->finish(QObject::tr("Export failed."));
                QMessageBox::warning(parent, QObject::tr("Export"), error);
            }
            job->deleteLater();
        });
    job->start();
}

void runExport(const AppContext &ctx, bool frameOnly)
{
    if (!ctx.doc)
        return;
    QWidget *parent = ctx.window;
    ExportDialog dlg(ctx.doc, frameOnly, parent);
    if (dlg.exec() != QDialog::Accepted)
        return;
    const io::ExportSettings s = dlg.settings();
    if (dlg.specCheck() && !specGateAllows(ctx.doc, parent))
        return;

    if (dlg.background() && !frameOnly) {
        runBackgroundExport(ctx, s);
        return;
    }

    QProgressDialog progress(QObject::tr("Exporting..."), QObject::tr("Cancel"), 0,
        std::max(1, s.to - s.from + 1), parent);
    progress.setWindowTitle(QObject::tr("Export"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoReset(false);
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
