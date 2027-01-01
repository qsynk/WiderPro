#include "TraceOps.h"
#include "app/CommandRegistry.h"
#include "canvas/CanvasView.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QComboBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <cstdint>
#include <memory>
#include <utility>

namespace wp::trace {
namespace {
    class Preview final : public QWidget {
    public:
        explicit Preview(CanvasView *canvas)
            : QWidget(canvas)
        {
            setAttribute(Qt::WA_TransparentForMouseEvents);
        }
        QImage image;
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            auto tint = palette().window().color();
            tint.setAlpha(185);
            p.fillRect(rect(), tint);
            p.drawImage(0, 0, image);
        }
    };

    class TraceCard final : public kit::Card {
        QPointer<Document> doc;
        QPointer<CanvasView> canvas;
        QPointer<Preview> overlay;
        Settings settings;
        OptionsForm *form;
        QLabel *status;
        QPushButton *convert;
        QTimer delay, progress;
        QFutureWatcher<bool> watcher;
        std::shared_ptr<Job> active;
        bool applying = false;
        bool committing = false;

        void refresh()
        {
            if (applying)
                return;
            if (active)
                active->cancelled = true;
            if (overlay)
                overlay->hide();
            delay.start(120);
        }

        void start()
        {
            if (!doc || !isVisible() || (!applying && !canvas))
                return;
            if (active)
                return; // finished() will pick up the latest settings.
            active = capture(*doc, settings, !applying);
            if (!active) {
                status->setText(tr("Choose a bitmap drawing or a selection."));
                enableOptions();
                return;
            }
            if (!applying) {
                active->previewSize = canvas->size();
                active->toView = canvas->stageToView();
            }
            status->setText(applying ? tr("Tracing drawings…") : tr("Tracing preview…"));
            progress.start(150);
            watcher.setFuture(QtConcurrent::run([job = active] {
                try {
                    return job->run();
                } catch (...) {
                    return false;
                }
            }));
        }

        void enableOptions()
        {
            applying = false;
            form->setEnabled(true);
            convert->setEnabled(true);
        }

        void finished()
        {
            progress.stop();
            const auto job = std::move(active);
            if (!isVisible() || !doc)
                return;
            if (job->cancelled) {
                if (!delay.isActive())
                    start();
                return;
            }
            committing = watcher.result() && applying;
            if (committing && job->apply(*doc)) {
                dismiss();
                return;
            }
            committing = false;
            if (watcher.result() && !applying && overlay && canvas) {
                overlay->setGeometry(canvas->rect());
                overlay->image = job->preview;
                overlay->show();
                overlay->raise();
                overlay->update();
                status->setText(tr("Preview of the current drawing"));
            } else
                status->setText(tr("No trace. Check the drawing, colours and size."));
            enableOptions();
        }

    public:
        explicit TraceCard(const AppContext &c)
            : kit::Card(c.window)
            , doc(c.doc)
            , canvas(c.canvas)
        {
            if (canvas)
                overlay = new Preview(canvas);
            auto *content = new QWidget;
            auto *layout = new QVBoxLayout(content);
            form = new OptionsForm;
            form->setMinimumWidth(kit::px(275));
            layout->addWidget(form);
            form->addSection(tr("Turn into Vector Lines"));
            settings.scope = doc->hasSelection() ? Scope::Selection : Scope::Current;
            auto *scope = form->addCombo(tr("Apply to"),
                { tr("Current drawing"), tr("Selection"), tr("All drawings") }, int(settings.scope),
                [this](int i) {
                    settings.scope = Scope(i);
                    refresh();
                });
            scope->setObjectName("traceScope");
            form->addButtonRow(
                tr("What"), { tr("Lines"), tr("Areas"), tr("Both") }, 0, [this](int i) {
                    settings.options.what = std::uint32_t(i + 1);
                    refresh();
                });
            form->addSlider(tr("Detail"), 0, 100, 70, 0, [this](double v) {
                settings.options.tolerance = float(2.25 - v * 0.02);
                refresh();
            });
            form->addSlider(tr("Smoothness"), 0, 100, 50, 0, [this](double v) {
                settings.options.smooth = float(v / 100);
                refresh();
            });
            form->addSlider(
                tr("Close gaps up to"), 0, 128, 0, 0,
                [this](double v) {
                    settings.options.gap = std::uint32_t(v);
                    refresh();
                },
                tr(" px"));
            form->addSlider(
                tr("Ignore specks below"), 0, 500, 3, 0,
                [this](double v) {
                    settings.options.specks = std::uint32_t(v);
                    refresh();
                },
                tr(" px²"));
            form->addButtonRow(tr("Line width"), { tr("As drawn"), tr("Even") }, 0, [this](int i) {
                settings.even = i != 0;
                refresh();
            });
            form->addCombo(tr("Colours"),
                { tr("As drawn"), tr("Current colour"), tr("One layer for each colour") }, 0,
                [this](int i) {
                    settings.colours = Colours(i);
                    refresh();
                });
            status = form->addNote(tr("Preview of the current drawing"));
            auto *buttons = new QHBoxLayout;
            layout->addLayout(buttons);
            auto *cancel = new QPushButton(tr("Cancel"));
            cancel->setObjectName("traceCancel");
            convert = new QPushButton(tr("Turn into Vector Lines"));
            convert->setObjectName("traceConvert");
            buttons->addWidget(cancel);
            buttons->addWidget(convert);
            setContent(content);
            delay.setSingleShot(true);
            connect(&delay, &QTimer::timeout, this, &TraceCard::start);
            connect(&progress, &QTimer::timeout, this, [this] {
                if (active && applying)
                    status->setText(tr("Drawing %1 of %2")
                            .arg(active->done.load())
                            .arg(int(active->inputs.size())));
            });
            connect(&watcher, &QFutureWatcher<bool>::finished, this, &TraceCard::finished);
            connect(cancel, &QPushButton::clicked, this, &kit::Card::dismiss);
            connect(convert, &QPushButton::clicked, this, [this] {
                delay.stop();
                applying = true;
                convert->setEnabled(false);
                form->setEnabled(false);
                if (active)
                    active->cancelled = true;
                else
                    start();
            });
            connect(this, &kit::Card::closed, this, [this] {
                if (active)
                    active->cancelled = true;
                if (overlay)
                    overlay->hide();
                deleteLater();
            });
            if (canvas)
                connect(canvas, &CanvasView::viewChanged, this, &TraceCard::refresh);
            connect(doc, &Document::sceneChanged, this, [this] {
                if (!committing)
                    dismiss();
            });
            connect(doc, &Document::currentFrameChanged, this, [this] {
                if (applying)
                    dismiss();
                else
                    refresh();
            });
            connect(doc, &Document::currentLayerChanged, this, [this] {
                if (!committing)
                    dismiss();
            });
            connect(doc, &Document::currentColorChanged, this, &TraceCard::refresh);
            openAt(QRect(canvas ? canvas->mapTo(parentWidget(), QPoint()) : QPoint(), QSize(1, 1)));
            refresh();
        }
        ~TraceCard() override
        {
            if (active)
                active->cancelled = true;
            delete overlay.data();
        }
    };
}
WP_REGISTER_COMMAND({ "drawing.trace",
    QT_TRANSLATE_NOOP("wp::Commands", "Turn into Vector Lines..."), "Drawing", 701, { },
    [](const AppContext &c) {
        if (c.window && c.doc)
            new TraceCard(c);
    },
    [](const AppContext &c) { return c.doc && available(*c.doc); } })
}
