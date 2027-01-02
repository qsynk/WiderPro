#include "app/sound/Mouth.h"

#include "app/CommandRegistry.h"
#include "core/Document.h"
#include "panels/timeline/CelThumbs.h"
#include "widerpro_rs.h"
#include "widgets/OptionsForm.h"
#include "widgets/kit/Kit.h"

#include <QComboBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QSignalBlocker>
#include <QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace wp {

MouthPlan analyseMouth(SoundTrack track, double fps, int frames)
{
    MouthPlan plan;
    int end = 0;
    plan.first = frames;
    for (const auto &c : track.clips) {
        plan.first = std::min(plan.first,
            int(std::min<double>(frames, std::floor((c.start + .5) * fps / soundRate))));
        end = std::max(
            end, int(std::min<double>(frames, std::ceil((c.end() - .5) * fps / soundRate))));
    }
    track.mute = false;
    const SoundTracks source { track };
    QVector<int16_t> block;
    for (int f = plan.first; f < std::min(end, frames); ++f) {
        const auto at = soundSample(f, fps);
        const int count = int(soundSample(f + 1, fps) - at);
        block.resize(count * 2);
        if (!mixSound(source, at, count, block.data()))
            return { };
        const auto speech = wp_sound_speech(block.constData(), count);
        plan.shapes.append(speech.shape);
        plan.levels.append(speech.rms);
    }
    return plan;
}

namespace {
    QStringList mouths()
    {
        return { QObject::tr("Closed"), QObject::tr("Small"), QObject::tr("Open"),
            QObject::tr("Wide"), QObject::tr("Round"), QObject::tr("Teeth") };
    }
}

bool applyMouth(Document &doc, Uid layer, const MouthPlan &plan, const QStringList &drawings,
    const QString &speaker)
{
    auto *l = doc.layer(layer);
    if (!l || !l->isDrawingLayer() || l->isEffectivelyLocked() || drawings.size() != 6
        || plan.first < 0 || plan.shapes.isEmpty()
        || plan.first + plan.shapes.size() > l->exposure.size())
        return false;
    for (const auto &name : drawings)
        if (!l->drawings.contains(name))
            return false;
    auto exposure = l->exposure;
    for (int i = 0; i < plan.shapes.size(); ++i) {
        const auto shape = plan.shapes[i];
        if (shape < 0 || shape >= drawings.size())
            return false;
        exposure[plan.first + i] = drawings[shape];
    }
    const auto label = QObject::tr("Mouth from Sound");
    const auto names = mouths();
    doc.beginMacro(label);
    doc.setExposure(layer, exposure, label);
    doc.modifyTimesheet(label, [&](Timesheet &sheet) {
        // Retain any words the artist has already entered.
        QVector<bool> used(exposure.size());
        for (const auto &line : std::as_const(sheet.dialogue))
            for (int f = std::max(0, line.start); f <= line.end && f < used.size(); ++f)
                used[f] = true;
        for (int i = 0; i < plan.shapes.size();) {
            const auto shape = plan.shapes[i];
            const int start = plan.first + i;
            if (!shape || used[start]) {
                ++i;
                continue;
            }
            do {
                ++i;
            } while (i < plan.shapes.size() && plan.shapes[i] == shape && !used[plan.first + i]);
            sheet.dialogue.append(
                DialogueEntry { newUid(), start, plan.first + i - 1, speaker, names[shape] });
        }
        std::stable_sort(sheet.dialogue.begin(), sheet.dialogue.end(),
            [](const auto &a, const auto &b) { return a.start < b.start; });
    });
    doc.endMacro();
    return true;
}

namespace {
    class MouthForm final : public OptionsForm {
        Document *doc;
        QVector<Uid> layers;
        QComboBox *track, *layer;
        std::array<QComboBox *, 6> shapes { };
        kit::SliderBar *frame;
        QLabel *preview, *note;
        QPushButton *apply;
        CelThumbs *thumbs;
        MouthPlan plan;
        int request = 0;

        void showFrame()
        {
            if (plan.shapes.isEmpty() || layer->currentIndex() < 0)
                return;
            auto *l = doc->layer(layers[layer->currentIndex()]);
            if (!l)
                return;
            const int index = std::clamp(
                qRound(frame->value()) - 1 - plan.first, 0, int(plan.shapes.size() - 1));
            const auto shape = plan.shapes[index];
            const auto drawing = shapes[size_t(shape)]->currentText();
            note->setText(tr("%1 · %2 · %3%")
                    .arg(mouths()[shape], drawing)
                    .arg(qRound(plan.levels[index] * 100. / 32768)));
            preview->setPixmap(thumbs->get(l, drawing, preview->size()));
        }
        void fillLayer(int index)
        {
            if (index < 0)
                return;
            auto *l = doc->layer(layers[index]);
            if (!l)
                return;
            const auto drawings = l->drawingNames();
            for (int i = 0; i < 6; ++i) {
                auto *combo = shapes[size_t(i)];
                const QSignalBlocker block(combo);
                combo->clear();
                combo->addItems(drawings);
                combo->setCurrentIndex(std::min(i, int(drawings.size() - 1)));
            }
            showFrame();
        }
        void analyse(int index)
        {
            if (index < 0)
                return;
            apply->setEnabled(false);
            plan = { };
            preview->clear();
            note->setText(tr("Reading sound…"));
            const auto &scene = doc->scene();
            auto *job = new QFutureWatcher<MouthPlan>(this);
            connect(job, &QFutureWatcher<MouthPlan>::finished, this, [this, job, id = ++request] {
                job->deleteLater();
                if (id != request)
                    return;
                plan = job->result();
                if (plan.shapes.isEmpty()) {
                    note->setText(tr("No sound in this range."));
                    return;
                }
                apply->setEnabled(true);
                frame->setValue(plan.first + 1);
                showFrame();
            });
            job->setFuture(
                QtConcurrent::run(analyseMouth, scene.sound[index], scene.fps, scene.frameCount));
        }

    public:
        MouthForm(Document *d, kit::Card *card)
            : doc(d)
        {
            thumbs = new CelThumbs(doc, this);
            addSection(tr("Mouth from Sound"));
            QStringList tracks, names;
            for (const auto &t : doc->scene().sound)
                tracks << t.name;
            for (auto *l : doc->scene().drawingLayers())
                if (!l->isEffectivelyLocked() && !l->drawings.empty()) {
                    layers << l->uid;
                    names << l->name;
                }
            if (names.isEmpty()) {
                addNote(tr("Draw the mouth shapes on an unlocked layer first."));
                return;
            }
            track = addCombo(tr("Sound"), tracks, 0, [this](int i) { analyse(i); });
            layer = addCombo(tr("Layer"), names, 0, [this](int i) { fillLayer(i); });
            const auto labels = mouths();
            for (int i = 0; i < 6; ++i)
                shapes[size_t(i)] = addCombo(labels[i], { }, -1, [this](int) { showFrame(); });
            preview = new QLabel;
            preview->setFixedSize(kit::px(120), kit::px(72));
            addFullWidthWidget(preview);
            note = addNote({ });
            frame = addSlider(tr("Preview frame"), 1, std::max(2, doc->scene().frameCount), 1, 0,
                [this](double) { showFrame(); });
            apply = new QPushButton(tr("Apply Exposures"));
            addFullWidthWidget(apply);
            connect(thumbs, &CelThumbs::ready, this, [this] { showFrame(); });
            connect(apply, &QPushButton::clicked, this, [this, card] {
                QStringList drawings;
                for (auto *c : shapes)
                    drawings << c->currentText();
                if (applyMouth(
                        *doc, layers[layer->currentIndex()], plan, drawings, track->currentText()))
                    card->dismiss();
                else
                    note->setText(tr("Check the layer and its drawings."));
            });
            fillLayer(0);
            analyse(0);
        }
    };
    void openMouth(const AppContext &ctx)
    {
        if (!ctx.window || !ctx.doc || ctx.doc->scene().sound.isEmpty())
            return;
        auto *card = new kit::Card(ctx.window);
        QObject::connect(card, &kit::Card::closed, card, &QObject::deleteLater);
        QObject::connect(ctx.doc, &Document::documentReset, card, &kit::Card::dismiss);
        QObject::connect(ctx.doc, &Document::soundChanged, card, &kit::Card::dismiss);
        QObject::connect(ctx.doc, &Document::sceneSettingsChanged, card, &kit::Card::dismiss);
        QObject::connect(ctx.doc, &Document::layersChanged, card, &kit::Card::dismiss);
        auto *form = new MouthForm(ctx.doc, card);
        form->setMinimumWidth(kit::px(250));
        card->setContent(form);
        card->openAt(QRect(kit::px(40), kit::px(50), 1, 1));
    }
}
WP_REGISTER_COMMAND(
    { "animation.mouthFromSound", QT_TRANSLATE_NOOP("wp::Commands", "Mouth from Sound"),
        "Animation", 475, { }, openMouth, [](const AppContext &ctx) {
            return ctx.doc && ctx.doc->scene().kind == ProjectKind::Animation
                && !ctx.doc->scene().sound.isEmpty();
        } })
} // namespace wp
