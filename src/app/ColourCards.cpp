#include "app/ColourOps.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "widerpro_rs.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QImageReader>
#include <QLabel>
#include <QMainWindow>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>

namespace wp {
namespace {
    using Operation = ColourJob::Operation;
    using Values = ColourJob;
    struct Images {
        QImage main, light, preview;
    };
    const std::uint32_t *pixels(const QImage &a)
    {
        return reinterpret_cast<const std::uint32_t *>(a.constBits());
    }
    std::uint32_t *writable(QImage &a)
    {
        return reinterpret_cast<std::uint32_t *>(a.bits());
    }

    Images makeImages(QImage src, const Values &v, QSize size, QTransform transform)
    {
        Images out;
        if (src.isNull() || qint64(src.width()) * src.height() > 40000000)
            return { };
        src = src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const auto n = std::size_t(src.width()) * std::size_t(src.height());
        if (v.op == Operation::Match) {
            QImageReader reader(v.file);
            reader.setAutoTransform(true);
            const QSize original = reader.size();
            if (!original.isValid() || qint64(original.width()) * original.height() > 64000000)
                return { };
            if (original.width() > 1024 || original.height() > 1024)
                reader.setScaledSize(original.scaled(1024, 1024, Qt::KeepAspectRatio));
            const QImage ref = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (ref.isNull())
                return { };
            out.main = src.copy();
            if (!wp_colour_transfer(writable(out.main), n, pixels(ref),
                    std::size_t(ref.width()) * ref.height(), v.strength,
                    (v.palette ? 1u : 0u) | (v.skin ? 2u : 0u) | (v.lines ? 4u : 0u)))
                return { };
        } else if (v.op == Operation::Shade) {
            out.main = QImage(src.size(), src.format());
            out.light = QImage(src.size(), src.format());
            if (!wp_colour_shade(pixels(src), n, std::size_t(src.width()), v.angle,
                    std::size_t(v.steps), v.soft, writable(out.main), writable(out.light)))
                return { };
        } else {
            out.main = src.copy();
            const double values[] = { double(v.colour.rgb()), 0., 1. };
            WpFxView view { };
            view.ppu = 1.;
            view.to_pixel[0] = view.to_pixel[3] = 1.;
            if (wp_fx_apply(68, writable(out.main), src.width(), src.height(), values, 3, &view)
                != 1)
                return { };
        }
        if (!size.isEmpty()) {
            out.preview = QImage(size, QImage::Format_ARGB32_Premultiplied);
            out.preview.fill(Qt::transparent);
            QPainter p(&out.preview);
            p.setTransform(transform);
            if (v.op == Operation::Remove) {
                const int step = 12;
                for (int y = 0; y < src.height(); y += step)
                    for (int x = 0; x < src.width(); x += step)
                        p.fillRect(QRect(x, y, std::min(step, src.width() - x),
                                       std::min(step, src.height() - y)),
                            (x / step + y / step) % 2 ? Qt::lightGray : Qt::white);
            }
            p.drawImage(0, 0, out.main);
            if (!out.light.isNull())
                p.drawImage(0, 0, out.light);
        }
        return out;
    }

    bool canProcess(const AppContext &c)
    {
        if (!c.doc || !c.doc->canEditCurrentLayer() || c.doc->editingMask()
            || c.doc->currentSubLayer() || !c.doc->currentDrawing())
            return false;
        return !c.doc->currentDrawing()->layer(c.doc->currentArtLayer()).bitmap.isNull();
    }

    // The result as layers above, or in place of the drawing.
    void commitImages(Document &doc, const Values &v, const Images &result, const QString &title)
    {
        const auto *l = doc.currentLayer();
        const auto slot = doc.currentArtLayer();
        const auto *original = doc.currentDrawing();
        const auto &source = original->layer(slot).bitmap;
        if (v.op == Operation::Remove || (v.op == Operation::Match && !v.above)) {
            Drawing d = *original;
            d.layer(slot).bitmap.setImage(result.main);
            doc.setDrawing(l->uid, d, title);
        } else {
            auto add = [&](const QString &name, const QImage &image, BlendMode mode) {
                auto layer = std::make_unique<Layer>(LayerType::Drawing, name);
                layer->blend = mode;
                layer->transform = l->transform;
                layer->exposure = l->exposure;
                for (auto &cell : layer->exposure)
                    if (cell != original->name)
                        cell.clear();
                auto &d = layer->drawings[original->name];
                d.name = original->name;
                d.pivot = original->pivot;
                d.layer(slot).bitmap = { image, source.origin, source.scale };
                doc.insertLayer(std::move(layer), l->parent->uid, l->indexInParent(), title);
            };
            doc.beginMacro(title);
            if (v.op == Operation::Shade) {
                add(QObject::tr("Light"), result.light, BlendMode::Screen);
                add(QObject::tr("Shade"), result.main, BlendMode::Multiply);
            } else
                add(QObject::tr("Colour correction"), result.main, BlendMode::Normal);
            doc.endMacro();
        }
    }

    class ColourCard final : public kit::Card {
        AppContext ctx;
        Values v;
        QString title;
        QPointer<QLabel> preview;
        QLabel *message;
        QPushButton *apply;
        QTimer delay;
        QFutureWatcher<Images> watcher;
        Images result;
        quint64 serial;
        bool stale = false;
        bool committing = false;

        void refresh()
        {
            stale = true;
            apply->setEnabled(false);
            if (preview)
                preview->hide();
            delay.start(100);
        }

        void start()
        {
            if (watcher.isRunning() || !isVisible() || !canProcess(ctx)
                || (v.op == Operation::Match && v.file.isEmpty()))
                return;
            stale = false;
            auto *doc = ctx.doc;
            serial = doc->editSerial();
            const auto &b = doc->currentDrawing()->layer(doc->currentArtLayer()).bitmap;
            QTransform map;
            map.translate(b.origin.x(), b.origin.y());
            map.scale(b.scale, b.scale);
            map *= doc->currentLayer()->worldTransform(doc->currentFrame());
            if (ctx.canvas)
                map *= ctx.canvas->stageToView();
            const QSize size = ctx.canvas ? ctx.canvas->size() : QSize();
            message->setText(tr("Preparing preview…"));
            watcher.setFuture(QtConcurrent::run([src = b.image(), values = v, size, map] {
                return makeImages(src, values, size, map);
            }));
        }

        void finish()
        {
            if (!isVisible())
                return;
            if (stale) {
                delay.start(1);
                return;
            }
            result = watcher.result();
            const bool ready = !result.main.isNull();
            apply->setEnabled(ready);
            message->setText(ready ? tr("Preview of the current art layer")
                                   : tr("Check the picture and its size."));
            if (ready && preview && ctx.canvas) {
                preview->setGeometry(ctx.canvas->rect());
                preview->setPixmap(QPixmap::fromImage(result.preview));
                preview->show();
                preview->raise();
            }
        }

        void commit()
        {
            auto &doc = *ctx.doc;
            if (stale || serial != doc.editSerial() || !canProcess(ctx) || result.main.isNull()) {
                dismiss();
                return;
            }
            committing = true;
            commitImages(doc, v, result, title);
            dismiss();
        }

        void dragEnterEvent(QDragEnterEvent *event) override
        {
            if (v.op == Operation::Match && event->mimeData()->urls().value(0).isLocalFile())
                event->acceptProposedAction();
        }

        void dropEvent(QDropEvent *event) override
        {
            const QString path = event->mimeData()->urls().value(0).toLocalFile();
            if (v.op == Operation::Match && !path.isEmpty()) {
                event->acceptProposedAction();
                v.file = path;
                refresh();
            }
        }

    public:
        ColourCard(const AppContext &c, Operation op, const QString &text)
            : kit::Card(c.window)
            , ctx(c)
            , v([op] { Values chosen; chosen.op = op; return chosen; }())
            , title(text)
            , serial(c.doc->editSerial())
        {
            if (ctx.canvas) {
                preview = new QLabel(ctx.canvas);
                preview->setAttribute(Qt::WA_TransparentForMouseEvents);
                connect(ctx.canvas, &CanvasView::viewChanged, this, &ColourCard::refresh);
            }
            setObjectName("colourCard");
            setAcceptDrops(op == Operation::Match);
            auto *f = new OptionsForm;
            f->setMinimumWidth(kit::px(265));
            f->addSection(title);
            if (op == Operation::Match) {
                auto *choose = new QPushButton(tr("Choose reference picture…"));
                f->addFullWidthWidget(choose);
                connect(choose, &QPushButton::clicked, this, [this] {
                    setPinned(true);
                    const auto path
                        = QFileDialog::getOpenFileName(this, tr("Choose reference picture"));
                    setPinned(false);
                    if (!path.isEmpty()) {
                        v.file = path;
                        refresh();
                    }
                });
                f->addSlider(
                    tr("Strength"), 0, 100, 75, 0,
                    [this](double n) {
                        v.strength = n / 100.;
                        refresh();
                    },
                    tr("%"));
                f->addButtonRow(tr("Match"), { tr("Statistics"), tr("Palette") }, 0, [this](int i) {
                    v.palette = i == 1;
                    refresh();
                });
                f->addCheck(tr("Keep skin tones"), false, [this](bool on) {
                    v.skin = on;
                    refresh();
                });
                f->addCheck(tr("Keep dark lines"), true, [this](bool on) {
                    v.lines = on;
                    refresh();
                });
                f->addCheck(tr("New layer above"), true, [this](bool on) { v.above = on; });
            } else if (op == Operation::Shade) {
                f->addSlider(
                    tr("Light direction"), -180, 180, v.angle, 0,
                    [this](double n) {
                        v.angle = qRound(n);
                        refresh();
                    },
                    tr("°"));
                f->addSlider(tr("Steps"), 1, 12, v.steps, 0, [this](double n) {
                    v.steps = qRound(n);
                    refresh();
                });
                f->addCheck(tr("Soft border"), false, [this](bool on) {
                    v.soft = on;
                    refresh();
                });
            } else {
                f->addColor(tr("Make transparent"), v.colour, [this](QColor c) {
                    v.colour = c;
                    refresh();
                });
            }
            message = f->addNote(tr("Choose a picture or drop it here."));
            apply = new QPushButton(title);
            apply->setObjectName("colourApply");
            apply->setEnabled(false);
            f->addFullWidthWidget(apply);
            connect(apply, &QPushButton::clicked, this, &ColourCard::commit);
            delay.setSingleShot(true);
            connect(&delay, &QTimer::timeout, this, &ColourCard::start);
            connect(&watcher, &QFutureWatcher<Images>::finished, this, &ColourCard::finish);
            connect(this, &kit::Card::closed, this, [this] {
                if (preview)
                    preview->hide();
                deleteLater();
            });
            auto changed = [this] {
                if (!committing)
                    dismiss();
            };
            connect(ctx.doc, &Document::currentFrameChanged, this, changed);
            connect(ctx.doc, &Document::currentLayerChanged, this, changed);
            connect(ctx.doc, &Document::currentArtLayerChanged, this, changed);
            connect(ctx.doc, &Document::sceneChanged, this, changed);
            setContent(f);
            openAt(QRect(
                c.canvas ? c.canvas->mapTo(parentWidget(), QPoint()) : QPoint(), QSize(1, 1)));
            if (op != Operation::Match)
                refresh();
        }
        ~ColourCard() override { delete preview.data(); }
    };
    void showCard(const AppContext &c, Operation op, const QString &text)
    {
        if (c.window && canProcess(c))
            new ColourCard(c, op, text);
    }
}
QString applyColourJob(Document &doc, const ColourJob &job)
{
    AppContext c;
    c.doc = &doc;
    if (!canProcess(c))
        return QObject::tr("This works on painted art: choose a bitmap drawing with pixels.");
    const auto &b = doc.currentDrawing()->layer(doc.currentArtLayer()).bitmap;
    const Images result = makeImages(b.image(), job, {}, {});
    if (result.main.isNull())
        return QObject::tr("Check the picture and its size.");
    commitImages(doc, job, result, job.op == Operation::Match ? QObject::tr("Take over colours")
            : job.op == Operation::Shade ? QObject::tr("Propose shade") : QObject::tr("Colour to transparent"));
    return {};
}

WP_REGISTER_COMMAND({ "drawing.takeColours",
    QT_TRANSLATE_NOOP("wp::Commands", "Take over Colours..."), "Drawing", 704, { },
    [](const AppContext &c) { showCard(c, Operation::Match, QObject::tr("Take over colours")); },
    canProcess })
WP_REGISTER_COMMAND(
    { "drawing.shade", QT_TRANSLATE_NOOP("wp::Commands", "Propose Shade..."), "Drawing", 705, { },
        [](const AppContext &c) { showCard(c, Operation::Shade, QObject::tr("Propose shade")); },
        canProcess })
WP_REGISTER_COMMAND({ "drawing.colourTransparent",
    QT_TRANSLATE_NOOP("wp::Commands", "Colour to Transparent..."), "Drawing", 706, { },
    [](const AppContext &c) {
        showCard(c, Operation::Remove, QObject::tr("Colour to transparent"));
    },
    canProcess })
}
