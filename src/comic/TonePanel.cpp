#include "app/CommandRegistry.h"
#include "comic/Tone.h"
#include "core/Document.h"
#include "panels/PanelRegistry.h"
#include "tools/select/SelectionSupport.h"
#include "widgets/OptionsForm.h"

#include <QCoreApplication>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

namespace wp::comic {

namespace {

    bool takesTone(const Document &doc)
    {
        const Layer *l = doc.currentLayer();
        return l && l->isDrawingLayer() && !l->isEffectivelyLocked();
    }

    // The tone of the current layer, as a panel that follows it.
    class TonePanel : public QScrollArea {
    public:
        TonePanel(const AppContext &ctx, QWidget *parent)
            : QScrollArea(parent)
            , m_doc(ctx.doc)
        {
            setWidgetResizable(true);
            setFrameShape(QFrame::NoFrame);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            const auto again = [this]() {
                if (isVisible())
                    later();
            };
            connect(m_doc, &Document::currentLayerChanged, this, again);
            connect(m_doc, &Document::documentReset, this, again);
            connect(m_doc, &Document::selectionChanged, this, again);
            connect(m_doc, &Document::layerChanged, this, [this, again](Uid uid) {
                // Its own sliders need no new rows.
                if (uid == m_doc->currentLayerUid() && !m_changing)
                    again();
            });
        }

    protected:
        void showEvent(QShowEvent *e) override
        {
            rebuild();
            QScrollArea::showEvent(e);
        }

    private:
        static QString tr(const char *text) { return QCoreApplication::translate("wp::Comic", text); }

        void later()
        {
            if (m_pending)
                return;
            m_pending = true;
            QTimer::singleShot(0, this, [this]() {
                m_pending = false;
                rebuild();
            });
        }

        void change(const std::function<void(Tone &)> &fn, const QString &key)
        {
            const Layer *l = m_doc->currentLayer();
            auto tone = l ? toneOf(*l) : std::nullopt;
            if (!tone)
                return;
            fn(*tone);
            m_changing = true;
            setTone(*m_doc, l->uid, tone, key.isEmpty() ? QString() : QStringLiteral("tone-%1-%2").arg(l->uid).arg(key));
            m_changing = false;
        }

        void rebuild()
        {
            auto *f = new OptionsForm;
            const Layer *l = m_doc->currentLayer();
            const auto tone = l ? toneOf(*l) : std::nullopt;
            if (takesTone(*m_doc)) {
                const Uid uid = l->uid;
                f->addCheck(tr("Show this layer as screentone"), tone.has_value(), [this, uid](bool on) {
                    setTone(*m_doc, uid, on ? std::optional<Tone>(Tone()) : std::nullopt);
                });
            } else {
                f->addNote(tr("Choose a drawing layer to show it as screentone."));
            }
            f->addFullWidthWidget(sel::actionRow(f,
                { m_doc->hasSelection() ? tr("Fill the selection with tone") : tr("New tone layer") }, {},
                [this](int) { addToneLayer(*m_doc, m_last, m_grey); }));
            if (m_doc->hasSelection())
                f->addSlider(tr("Grey of the fill"), 5, 100, m_grey, 0, [this](double v) { m_grey = v; },
                    tr(" %"));
            if (tone) {
                m_last = *tone;
                f->addButtonRow(tr("Pattern"), Tone::patternNames(), int(tone->pattern), [this](int i) {
                    change([i](Tone &t) { t.pattern = Tone::Pattern(i); }, {});
                });
                f->addSlider(tr("Lines per inch"), 5, 150, tone->lpi, 0,
                    [this](double v) { change([v](Tone &t) { t.lpi = v; }, QStringLiteral("lpi")); });
                f->addSlider(tr("Angle"), 0, 180, tone->angle, 0,
                    [this](double v) { change([v](Tone &t) { t.angle = v; }, QStringLiteral("angle")); },
                    QStringLiteral("°"));
                f->addButtonRow(tr("Density"), { tr("From the grey"), tr("Even") }, tone->density < 0 ? 0 : 1,
                    [this](int i) {
                        change([i](Tone &t) { t.density = i ? 30 : -1; }, {});
                        later();
                    });
                if (tone->density >= 0)
                    f->addSlider(tr("Amount"), 0, 100, tone->density, 0,
                        [this](double v) { change([v](Tone &t) { t.density = v; }, QStringLiteral("density")); },
                        tr(" %"));
                f->addColor(tr("Ink"), tone->colour,
                    [this](const QColor &c) { change([c](Tone &t) { t.colour = c; }, QStringLiteral("colour")); });
                f->addSlider(tr("Page resolution"), 72, 1200, tone->dpi, 0,
                    [this](double v) { change([v](Tone &t) { t.dpi = v; }, QStringLiteral("dpi")); },
                    tr(" dpi"));
                f->addNote(tr("Paint in grey: darker grey makes bigger dots. White takes the tone away."));
            }
            f->addStretch();
            setWidget(f);
        }

        Document *m_doc;
        Tone m_last;
        double m_grey = 40;
        bool m_pending = false, m_changing = false;
    };

} // namespace

WP_REGISTER_PANEL({ "screentone", QT_TRANSLATE_NOOP("wp::Panels", "Screentone"), Qt::RightDockWidgetArea, false, 75,
    "right-bottom", [](const AppContext &ctx, QWidget *parent) -> QWidget * { return new TonePanel(ctx, parent); } })

WP_REGISTER_COMMAND({ "layer.screentone", QT_TRANSLATE_NOOP("wp::Commands", "Show as Screentone"), "Layer", 640, {},
    [](const AppContext &c) {
        const Layer *l = c.doc->currentLayer();
        setTone(*c.doc, l->uid, hasTone(*l) ? std::nullopt : std::optional<Tone>(Tone()));
    },
    [](const AppContext &c) { return takesTone(*c.doc); },
    [](const AppContext &c) {
        const Layer *l = c.doc->currentLayer();
        return l && hasTone(*l);
    } })

WP_REGISTER_COMMAND({ "layer.newScreentone", QT_TRANSLATE_NOOP("wp::Commands", "New Screentone Layer"), "Layer", 641,
    {}, [](const AppContext &c) { addToneLayer(*c.doc, Tone()); } })

} // namespace wp::comic
