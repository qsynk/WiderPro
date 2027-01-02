#include "BitmapFilters.h"
#include "ContentFill.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QImageReader>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QtConcurrent>

#include <algorithm>
#include <cmath>

namespace wp::filters {
namespace {
    const BitmapCanvas *target(const Document &d)
    {
        auto *cel = d.currentDrawing();
        if (!cel)
            return nullptr;
        if (auto sub = d.currentSubLayer()) {
            auto it = cel->subArt.find(sub);
            return it == cel->subArt.end() ? nullptr : &it->second.bitmap;
        }
        return &cel->layer(d.currentArtLayer()).bitmap;
    }
}
static bool sharpening(Kind kind)
{
    return kind == Kind::Sharpen || kind == Kind::Unsharp;
}
QString checkTarget(const Document &d, Kind kind)
{
    QString why;
    if (!d.canEditCurrentLayer(&why))
        return why;
    auto *l = d.currentLayer();
    if (d.editingMask() || l->selectionStore || (l->lockAlpha && !sharpening(kind))
        || !l->fileSource.isEmpty())
        return QObject::tr("Choose an editable, unlinked bitmap with alpha unlocked.");
    if (kind == Kind::ContentAware && !d.hasSelection())
        return QObject::tr("Select the part of the bitmap to replace.");
    if (d.hasSelection() && !sharpening(kind) && kind != Kind::ContentAware)
        return QObject::tr("Deselect first. This filter processes the entire bitmap.");
    if (auto sub = d.currentSubLayer()) {
        auto *def = l->subLayer(sub);
        if (def && def->editorOnly() && kind == Kind::ContentAware)
            return QObject::tr("Choose an art sub-layer.");
        if (!def || !def->visible || def->locked)
            return QObject::tr("Choose a visible, unlocked sub-layer.");
    }
    auto *b = target(d);
    if (!b || b->isNull() || !std::isfinite(b->scale) || b->scale <= 0)
        return QObject::tr("Select art containing bitmap pixels on the current cel.");
    return { };
}
bool apply(Document &d, const Result &r, const QString &label, Kind kind)
{
    if (!r.error.isEmpty() || r.pixels.isNull() || !checkTarget(d, kind).isEmpty()
        || ((sharpening(kind) || kind == Kind::ContentAware) && r.factor != 1) || r.factor < 1 || r.factor > 4
        || r.pixels.size() != target(d)->size() * r.factor)
        return false;
    Drawing copy = *d.currentDrawing();
    auto &b = d.currentSubLayer() ? copy.subArt.at(d.currentSubLayer()).bitmap
                                  : copy.layer(d.currentArtLayer()).bitmap;
    const BitmapCanvas before = b;
    b.setImage(r.pixels);
    if (d.hasSelection())
        clipBitmapToSelection(
            b, &before, d.selection(), d.currentLayer()->worldTransform(d.currentFrame()));
    if (before.image() == b.image())
        return true;
    b.scale /= r.factor;
    d.setDrawing(d.currentLayerUid(), copy, label);
    return true;
}

namespace {
    using K = Kind;
    bool configure(QWidget *parent, const QString &title, const QImage &src, Settings &s)
    {
        QDialog dlg(parent);
        dlg.setWindowTitle(title);
        auto *form = new QFormLayout(&dlg);
        auto *note = new QLabel(QObject::tr("Changes the current bitmap on all exposures of this "
                                            "drawing. Vector art is unchanged."));
        note->setWordWrap(true);
        form->addRow(note);
        auto *view = new QLabel;
        view->setFixedSize(340, 190);
        view->setAlignment(Qt::AlignCenter);
        form->addRow(view);
        // Texture filters need original pixels to preview line and dot sizes.
        // Warps and depth maps instead need the whole bitmap for registration.
        const bool detail = s.kind == K::Smooth || s.kind == K::Lines || sharpening(s.kind);
        const auto size = src.size().boundedTo(QSize(220, 160));
        QRect crop(QPoint(), size);
        crop.moveCenter(src.rect().center());
        auto thumb = detail ? src.copy(crop)
                            : src.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        form->addRow(new QLabel(detail ? QObject::tr("Preview of the centre on white")
                                       : QObject::tr("Scaled preview on white")));
        QTimer timer;
        timer.setSingleShot(true);
        timer.setInterval(90);
        QObject::connect(&timer, &QTimer::timeout, &dlg, [&] {
            auto settings = s;
            if (s.kind == K::Lens)
                settings.radius = std::max(
                    s.radius ? 1 : 0, qRound(s.radius * thumb.width() / double(src.width())));
            if (s.kind == K::Wave || s.kind == K::Ripple)
                settings.wavelength
                    = std::max(2, qRound(s.wavelength * thumb.width() / double(src.width())));
            const auto result = process(thumb, settings);
            if (!result.error.isEmpty()) {
                view->setText(result.error);
                return;
            }
            QImage paper(result.pixels.size(), QImage::Format_RGB32);
            paper.fill(Qt::white);
            QPainter(&paper).drawImage(0, 0, result.pixels);
            view->setPixmap(QPixmap::fromImage(
                paper.scaled(view->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
        });
        auto spin = [&](QString text, int &value, int min, int max) {
            auto *box = new QSpinBox;
            box->setRange(min, max);
            box->setValue(value);
            form->addRow(text, box);
            QObject::connect(box, &QSpinBox::valueChanged, &dlg, [&timer, &value](int n) {
                value = n;
                timer.start();
            });
            return box;
        };
        if (s.kind == K::Lens) {
            spin(QObject::tr("Maximum radius (px)"), s.radius, 0, 32);
            auto *focus = spin(QObject::tr("Focus (black 0 – white 255)"), s.focus, 0, 255);
            focus->setEnabled(false);
            auto *map = new QPushButton(QObject::tr("Choose depth map…"));
            form->addRow(map);
            QObject::connect(map, &QPushButton::clicked, &dlg, [&dlg, &s, map, focus, &timer] {
                if (!s.depth.isNull()) {
                    s.depth = { };
                    map->setText(QObject::tr("Choose depth map…"));
                    focus->setEnabled(false);
                    timer.start();
                    return;
                }
                auto path = QFileDialog::getOpenFileName(&dlg,
                    QObject::tr("Depth map — stretched to bitmap"), { },
                    QObject::tr("Images (*.png *.jpg *.jpeg *.bmp)"));
                if (path.isEmpty())
                    return;
                QImageReader reader(path);
                auto size = reader.size();
                if (size.isEmpty() || qint64(size.width()) * size.height() > 64000000
                    || (s.depth = reader.read()).isNull()) {
                    QMessageBox::warning(&dlg, dlg.windowTitle(),
                        QObject::tr("Choose a readable depth map up to 64 megapixels."));
                    return;
                }
                focus->setEnabled(true);
                map->setText(QObject::tr("Remove depth map"));
                timer.start();
            });
        } else if (s.kind == K::Wave) {
            auto *type = new QComboBox;
            type->addItems({ QObject::tr("Wave"), QObject::tr("Ripple"), QObject::tr("Twirl"),
                QObject::tr("Pinch"), QObject::tr("Polar coordinates"), QObject::tr("Fish-eye") });
            form->addRow(QObject::tr("Distortion"), type);
            spin(QObject::tr("Amount (%)"), s.amount, -100, 100);
            auto *wave = spin(QObject::tr("Wavelength (px)"), s.wavelength, 2, 2048);
            QObject::connect(
                type, &QComboBox::currentIndexChanged, &dlg, [&s, wave, &timer](int i) {
                    s.kind = K(int(K::Wave) + i);
                    wave->setEnabled(i < 2);
                    timer.start();
                });
            form->addRow(new QLabel(QObject::tr("Polar coordinates: +100 wraps, −100 unwraps.")));
        } else if (sharpening(s.kind)) {
            spin(QObject::tr("Amount (%)"), s.strength, 0, 500);
            if (s.kind == K::Unsharp) {
                spin(QObject::tr("Radius (px)"), s.radius, 1, 32);
                spin(QObject::tr("Threshold (0–255)"), s.threshold, 0, 255);
            }
            form->addRow(
                new QLabel(QObject::tr("Preview before selection clipping. Alpha is preserved.")));
        } else if (s.kind == K::Smooth) {
            spin(QObject::tr("Resolution multiplier"), s.factor, 2, 4);
            spin(QObject::tr("Edge-aware smoothing (%)"), s.smoothing, 0, 100);
            form->addRow(new QLabel(QObject::tr("Stage size stays unchanged.")));
        } else {
            auto *type = new QComboBox;
            type->addItems(
                { QObject::tr("Extract lines"), QObject::tr("Convert to lines and tones") });
            form->addRow(QObject::tr("Transparent ink"), type);
            spin(QObject::tr("Edge threshold"), s.threshold, 0, 255);
            auto *pitch = spin(QObject::tr("Tone spacing (px)"), s.spacing, 2, 128);
            pitch->setEnabled(false);
            QObject::connect(
                type, &QComboBox::currentIndexChanged, &dlg, [&s, pitch, &timer](int i) {
                    s.kind = i ? K::Tones : K::Lines;
                    pitch->setEnabled(i);
                    timer.start();
                });
        }
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(buttons);
        timer.start(0);
        return dlg.exec() == QDialog::Accepted;
    }

    void run(const AppContext &ctx, K kind, const QString &title)
    {
        if (!ctx.doc)
            return;
        auto &doc = *ctx.doc;
        auto error = checkTarget(doc, kind);
        if (!error.isEmpty()) {
            QMessageBox::warning(ctx.window, title, error);
            return;
        }
        auto serial = doc.editSerial();
        auto uid = doc.currentLayerUid();
        auto sub = doc.currentSubLayer();
        auto art = doc.currentArtLayer();
        auto frame = doc.currentFrame();
        const auto &bitmap = *target(doc);
        auto src = bitmap.image();
        const auto selection = doc.selection();
        const auto pixelToStage = QTransform::fromScale(bitmap.scale, bitmap.scale)
            * QTransform::fromTranslate(bitmap.origin.x(), bitmap.origin.y())
            * doc.currentLayer()->worldTransform(frame);
        Settings settings;
        settings.kind = kind;
        if (sharpening(kind)) {
            settings.radius = 2;
            settings.threshold = 0;
        }
        if (kind != K::ContentAware && !configure(ctx.window, title, src, settings))
            return;
        std::atomic_bool cancel { false };
        QFutureWatcher<Result> watcher;
        QProgressDialog bar(title, QObject::tr("Cancel"), 0, 0, ctx.window);
        bar.setWindowModality(Qt::WindowModal);
        bar.setMinimumDuration(0);
        QEventLoop loop;
        QObject::connect(&bar, &QProgressDialog::canceled, &loop, [&] { cancel.store(true); });
        QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
        bar.show();
        QObject::connect(&doc, &Document::selectionChanged, &loop, [&] { cancel.store(true); });
        watcher.setFuture(QtConcurrent::run([&] {
            return kind == K::ContentAware ? contentFill(src, selection, pixelToStage, &cancel)
                                           : process(src, settings, &cancel);
        }));
        if (!watcher.isFinished())
            loop.exec();
        watcher.waitForFinished();
        bar.reset();
        if (cancel.load())
            return;
        auto result = watcher.result();
        if (!result.error.isEmpty())
            QMessageBox::warning(ctx.window, title, result.error);
        else if (doc.editSerial() != serial || doc.currentLayerUid() != uid
            || doc.currentSubLayer() != sub || doc.currentArtLayer() != art
            || doc.currentFrame() != frame || !apply(doc, result, title, kind))
            QMessageBox::warning(
                ctx.window, title, QObject::tr("The target changed. The filter was not applied."));
    }
}
}
namespace wp {
WP_REGISTER_COMMAND({ "drawing.lensBlur", QT_TRANSLATE_NOOP("wp::Commands", "Lens Blur..."),
    "Drawing/Bitmap Filters", 510, { },
    [](const AppContext &c) { filters::run(c, filters::Kind::Lens, QObject::tr("Lens Blur")); } })
WP_REGISTER_COMMAND({ "drawing.distort", QT_TRANSLATE_NOOP("wp::Commands", "Distort..."),
    "Drawing/Bitmap Filters", 520, { },
    [](const AppContext &c) { filters::run(c, filters::Kind::Wave, QObject::tr("Distort")); } })
WP_REGISTER_COMMAND(
    { "drawing.smartSmoothing", QT_TRANSLATE_NOOP("wp::Commands", "Smart Smoothing..."),
        "Drawing/Bitmap Filters", 530, { }, [](const AppContext &c) {
            filters::run(c, filters::Kind::Smooth, QObject::tr("Smart Smoothing"));
        } })
WP_REGISTER_COMMAND(
    { "drawing.photoLines", QT_TRANSLATE_NOOP("wp::Commands", "Photo Lines and Tones..."),
        "Drawing/Bitmap Filters", 540, { }, [](const AppContext &c) {
            filters::run(c, filters::Kind::Lines, QObject::tr("Photo Lines and Tones"));
        } })
WP_REGISTER_COMMAND(
    { "drawing.contentAwareFill", QT_TRANSLATE_NOOP("wp::Commands", "Content-Aware Fill"),
        "Drawing/Bitmap Filters", 570, { }, [](const AppContext &c) {
            filters::run(c, filters::Kind::ContentAware, QObject::tr("Content-Aware Fill"));
        } })
WP_REGISTER_COMMAND({ "drawing.sharpen", QT_TRANSLATE_NOOP("wp::Commands", "Sharpen..."),
    "Drawing/Bitmap Filters", 550, { },
    [](const AppContext &c) { filters::run(c, filters::Kind::Sharpen, QObject::tr("Sharpen")); } })
WP_REGISTER_COMMAND({ "drawing.unsharpMask", QT_TRANSLATE_NOOP("wp::Commands", "Unsharp Mask..."),
    "Drawing/Bitmap Filters", 560, { }, [](const AppContext &c) {
        filters::run(c, filters::Kind::Unsharp, QObject::tr("Unsharp Mask"));
    } })
}
