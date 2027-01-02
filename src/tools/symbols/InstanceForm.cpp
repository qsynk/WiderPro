#include "tools/symbols/InstanceForm.h"

#include "core/Document.h"
#include "core/Symbols.h"
#include "tools/symbols/SymbolEditing.h"
#include "widgets/OptionsForm.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kMostPictures = 48;
}

FramePicker::FramePicker(QWidget *parent)
    : QWidget(parent)
{
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void FramePicker::setFrames(const QVector<int> &frames, const QVector<QImage> &pictures, int current)
{
    m_frames = frames;
    m_pictures = pictures;
    m_current = current;
    updateGeometry();
    update();
}

void FramePicker::setCurrent(int frame)
{
    m_current = frame;
    update();
}

int FramePicker::columns(int width) const
{
    return std::max(1, width / kit::px(56));
}

QRectF FramePicker::cell(int index, int width) const
{
    const int n = columns(width);
    const double w = double(width) / n;
    const double h = w * 0.75;
    return QRectF((index % n) * w, (index / n) * h, w, h).adjusted(1, 1, -1, -1);
}

int FramePicker::heightForWidth(int width) const
{
    const int n = columns(width);
    const int rows = (count() + n - 1) / n;
    return int(rows * (double(width) / n) * 0.75 + 0.5);
}

QSize FramePicker::sizeHint() const
{
    return QSize(kit::px(220), heightForWidth(kit::px(220)));
}

void FramePicker::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    // The frame in force: the last shown one that is not after it.
    int marked = -1;
    for (int i = 0; i < m_frames.size(); ++i)
        if (m_frames[i] <= m_current)
            marked = i;
    for (int i = 0; i < m_frames.size(); ++i) {
        const QRectF r = cell(i, width());
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(245, 245, 245));
        p.drawRoundedRect(r, kit::px(3), kit::px(3));
        const QImage &img = m_pictures.value(i);
        if (!img.isNull()) {
            const QSizeF fit = QSizeF(img.size()).scaled(r.size() - QSizeF(4, 4), Qt::KeepAspectRatio);
            p.drawImage(QRectF(r.center() - QPointF(fit.width(), fit.height()) / 2.0, fit), img);
        }
        if (i == marked) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(kit::selected(), kit::px(2)));
            p.drawRoundedRect(r.adjusted(1, 1, -1, -1), kit::px(3), kit::px(3));
        }
    }
}

void FramePicker::mousePressEvent(QMouseEvent *event)
{
    for (int i = 0; i < count(); ++i)
        if (cell(i, width()).contains(event->position()))
            emit picked(m_frames[i]);
}

InstanceForm::InstanceForm(Document *doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_form = new OptionsForm(this);
    layout->addWidget(m_form);
    m_play = m_form->addButtonRow(QString(), { tr("Loop"), tr("Once"), tr("Swing"), tr("Frame") }, 0,
        [this](int index) {
            const SymbolInstance::Play play = index == 0 ? SymbolInstance::Play::Loop
                : index == 1                             ? SymbolInstance::Play::Once
                : index == 2                             ? SymbolInstance::Play::PingPong
                                                         : SymbolInstance::Play::Single;
            const Layer *l = instance();
            const Scene *sym = l ? symbols::find(m_doc->scene(), l->instance.symbol) : nullptr;
            if (!sym)
                return;
            const int shown = l->instance.localFrame(m_doc->currentFrame(), sym->frameCount);
            change(tr("How the Symbol Plays"), [play, shown](Layer &x) {
                x.instance.play = play;
                if (play == SymbolInstance::Play::Single)
                    x.instance.frame = shown; // Stays on what is seen
            });
        });
    m_speed = m_form->addSlider(tr("Speed"), 0.1, 4, 1, 2, [this](double v) {
        change(tr("Symbol Speed"), [v](Layer &x) { x.instance.speed = std::max(0.05, v); },
            QStringLiteral("symbol-speed%1").arg(m_drag));
    });
    m_speed->setDefaultValue(1);
    m_first = m_form->addSlider(tr("Starts at frame"), 1, 2, 1, 0, [this](double v) {
        change(tr("First Frame"), [v](Layer &x) { x.instance.first = int(v) - 1; },
            QStringLiteral("symbol-first%1").arg(m_drag));
    });
    for (SliderSpin *s : { m_speed, m_first })
        connect(s, &SliderSpin::editingFinished, this, [this] { ++m_drag; });
    m_picker = new FramePicker(m_form);
    connect(m_picker, &FramePicker::picked, this, &InstanceForm::pick);
    m_form->addFullWidthWidget(m_picker);
    m_keys = m_form->addCheck(
        tr("Changes over time"), false,
        [this](bool on) {
            const Layer *l = instance();
            if (!l)
                return;
            const int shown = l->instance.frame;
            change(tr("Symbol Frames"), [on, shown](Layer &x) {
                if (on) {
                    x.instance.keys = { { 0, shown } };
                } else if (!x.instance.keys.isEmpty()) {
                    x.instance.frame = x.instance.keys.first();
                    x.instance.keys.clear();
                }
            });
        },
        tr("A picture chosen now holds from this frame on."));

    auto *row = new QWidget(m_form);
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(kit::px(4));
    const auto button = [&](const char *icon, const QString &tip, const std::function<void()> &run) {
        auto *b = new kit::IconButton(QString::fromLatin1(icon), tip, row);
        connect(b, &QToolButton::clicked, this, run);
        rl->addWidget(b);
    };
    button("symbols/edit", tr("Edit the symbol\nAll its copies follow."), [this] {
        if (const Layer *l = instance())
            SymbolEditing::of(*m_doc).enter(l->uid);
    });
    button("symbols/mirror", tr("Mirror"), [this] {
        if (const Layer *l = instance())
            m_doc->modifyTransform(l->uid, tr("Mirror"),
                [](LayerTransform &t) { t.channel(Channel::ScaleX).mapValues(-1, 0); });
    });
    button("symbols/unique", tr("Make unique\nThis one gets a symbol of its own."), [this] {
        if (const Layer *l = instance())
            symbols::makeUnique(*m_doc, l->uid);
    });
    button("symbols/unpack", tr("Turn into layers"), [this] {
        if (const Layer *l = instance())
            symbols::unpack(*m_doc, l->uid);
    });
    rl->addStretch();
    m_form->addFullWidthWidget(row);

    connect(doc, &Document::currentLayerChanged, this, &InstanceForm::refresh);
    connect(doc, &Document::layersChanged, this, &InstanceForm::refresh);
    connect(doc, &Document::layerChanged, this, &InstanceForm::refresh);
    connect(doc, &Document::documentReset, this, &InstanceForm::refresh);
    connect(doc, &Document::currentFrameChanged, this, &InstanceForm::refresh);
    refresh();
}

const Layer *InstanceForm::instance() const
{
    const Layer *l = m_doc ? m_doc->currentLayer() : nullptr;
    return l && l->type == LayerType::Instance ? l : nullptr;
}

void InstanceForm::change(
    const QString &text, const std::function<void(Layer &)> &fn, const QString &key)
{
    const Layer *l = instance();
    if (l && !m_updating && !l->isEffectivelyLocked())
        m_doc->modifyLayer(l->uid, text, fn, key);
}

void InstanceForm::pick(int frame)
{
    const int now = m_doc ? m_doc->currentFrame() : 0;
    change(tr("Choose the Picture"), [frame, now](Layer &x) {
        x.instance.play = SymbolInstance::Play::Single;
        if (x.instance.keys.isEmpty())
            x.instance.frame = frame;
        else
            x.instance.keys.insert(now, frame);
    });
}

void InstanceForm::updatePictures()
{
    const Layer *l = instance();
    const Scene *sym = l ? symbols::find(m_doc->scene(), l->instance.symbol) : nullptr;
    if (!sym)
        return;
    // Symbols change only while they are open, which loads the project anew.
    const quint64 of = qHashMulti(size_t(1), sym->symbolId, m_doc->sceneGeneration());
    if (of == m_picturesOf)
        return;
    m_picturesOf = of;
    // One picture for each frame that looks different from the one before.
    QVector<int> frames;
    QVector<QImage> pictures;
    const QSize size(kit::px(96), kit::px(72));
    QImage last;
    for (int f = 0; f < sym->frameCount && frames.size() < kMostPictures; ++f) {
        const QImage img = symbols::picture(m_doc->scene(), *sym, f, size, QColor(245, 245, 245));
        if (img == last)
            continue;
        last = img;
        frames << f;
        pictures << img;
    }
    m_picker->setFrames(frames, pictures, 0);
}

void InstanceForm::refresh()
{
    const Layer *l = instance();
    setVisible(l != nullptr);
    if (!l)
        return;
    const Scene *sym = symbols::find(m_doc->scene(), l->instance.symbol);
    m_updating = true;
    const SymbolInstance &i = l->instance;
    const bool still = i.play == SymbolInstance::Play::Single;
    m_play->setCurrent(i.play == SymbolInstance::Play::Loop ? 0
            : i.play == SymbolInstance::Play::Once          ? 1
            : i.play == SymbolInstance::Play::PingPong      ? 2
                                                            : 3);
    const int length = sym ? sym->frameCount : 1;
    m_speed->setVisible(!still);
    m_speed->setValue(i.speed);
    m_first->setVisible(!still);
    m_first->setEnabled(length > 1);
    m_first->setRange(1, std::max(2, length));
    m_first->setValue(i.first + 1);
    m_picker->setVisible(still);
    m_keys->setVisible(still);
    static_cast<QCheckBox *>(m_keys)->setChecked(!i.keys.isEmpty());
    if (still) {
        updatePictures();
        m_picker->setCurrent(i.localFrame(m_doc->currentFrame(), length));
    }
    m_updating = false;
}

} // namespace wp
