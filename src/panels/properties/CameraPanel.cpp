#include "panels/properties/CameraPanel.h"

#include "panels/properties/PropertyWidgets.h"
#include "widgets/OptionsForm.h"

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

namespace wp {

namespace {
    // Channels edited by each field (zoom drives ScaleX and ScaleY together).
    QVector<Channel> channelsOf(CameraPanel::Field f)
    {
        switch (f) {
        case CameraPanel::PanX:
            return { Channel::PosX };
        case CameraPanel::PanY:
            return { Channel::PosY };
        case CameraPanel::Zoom:
            return { Channel::ScaleX, Channel::ScaleY };
        default:
            return { Channel::Rotation };
        }
    }
} // namespace

CameraPanel::CameraPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_doc(ctx.doc)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    root->addWidget(scroll);

    auto *form = new OptionsForm;
    scroll->setWidget(form);
    form->addSection(tr("Camera"));
    struct Def {
        Field field;
        const char *label;
        double min, max;
        int dec;
        const char *suffix;
    };
    const Def defs[] = {
        { PanX, QT_TR_NOOP("Pan X"), -1e6, 1e6, 2, " px" },
        { PanY, QT_TR_NOOP("Pan Y"), -1e6, 1e6, 2, " px" },
        { Zoom, QT_TR_NOOP("Zoom"), 1, 100000, 1, " %" },
        { Roll, QT_TR_NOOP("Rotation"), -36000, 36000, 2, "°" },
    };
    for (const Def &d : defs) {
        auto *s = new KeyedSpin(d.min, d.max, d.dec, QString::fromUtf8(d.suffix), form);
        m_spins[d.field] = s;
        const Field fld = d.field;
        connect(s, &KeyedSpin::valueEdited, this, [this, fld](double v) {
            if (!m_updating)
                setField(fld, fld == Zoom ? v / 100.0 : v);
        });
        connect(s, &KeyedSpin::keyToggled, this, [this, fld]() { toggleKey(fld); });
        form->addWidget(tr(d.label), s);
    }
    auto *reset = new QPushButton(tr("Reset camera"));
    connect(reset, &QPushButton::clicked, this, [this]() { resetCamera(); });
    form->addFullWidthWidget(reset);

    form->addSection(tr("Scene"));
    m_info = new QLabel;
    m_info->setProperty("dim", true);
    m_info->setWordWrap(true);
    form->addFullWidthWidget(m_info);
    form->addStretch();

    if (m_doc) {
        connect(m_doc, &Document::cameraChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::currentFrameChanged, this, [this]() { refresh(); });
        connect(m_doc, &Document::documentReset, this, [this]() { refresh(); refreshInfo(); });
        connect(m_doc, &Document::sceneSettingsChanged, this, [this]() { refreshInfo(); });
    }
    refresh();
    refreshInfo();
}

double CameraPanel::fieldValue(Field field) const
{
    if (!m_doc)
        return 0;
    const LayerTransform &c = m_doc->scene().camera;
    const int f = m_doc->currentFrame();
    return c.channel(channelsOf(field).first()).valueAt(f);
}

void CameraPanel::refresh()
{
    if (!m_doc)
        return;
    const LayerTransform &c = m_doc->scene().camera;
    const int f = m_doc->currentFrame();
    m_updating = true;
    for (int i = 0; i < FieldCount; ++i) {
        const QVector<Channel> chans = channelsOf(Field(i));
        bool keyed = false, animated = false;
        for (Channel ch : chans) {
            keyed = keyed || c.channel(ch).hasKey(f);
            animated = animated || c.channel(ch).isAnimated();
        }
        const double v = c.channel(chans.first()).valueAt(f);
        m_spins[i]->setDisplay(i == Zoom ? v * 100.0 : v, keyed, animated);
    }
    m_updating = false;
}

void CameraPanel::refreshInfo()
{
    if (!m_doc)
        return;
    const Scene &s = m_doc->scene();
    m_info->setText(tr("%1 × %2 px  ·  %3 fps  ·  %4 frames")
                        .arg(s.width)
                        .arg(s.height)
                        .arg(s.fps, 0, 'g', 6)
                        .arg(s.frameCount));
}

void CameraPanel::setField(Field field, double value)
{
    if (!m_doc)
        return;
    const int f = m_doc->currentFrame();
    const bool animate = m_doc->viewOptions().animateMode;
    const QVector<Channel> chans = channelsOf(field);
    if (field == Zoom)
        value = std::max(0.01, value);
    m_doc->modifyCamera(
        tr("Change Camera"),
        [&](LayerTransform &t) {
            for (Channel ch : chans) {
                AnimatedValue &a = t.channel(ch);
                a.setValue(f, value, animate || a.isAnimated());
            }
        },
        QStringLiteral("camera-field-%1").arg(int(field)));
}

void CameraPanel::toggleKey(Field field)
{
    if (!m_doc)
        return;
    const int f = m_doc->currentFrame();
    const QVector<Channel> chans = channelsOf(field);
    bool has = false;
    for (Channel ch : chans)
        has = has || m_doc->scene().camera.channel(ch).hasKey(f);
    m_doc->modifyCamera(has ? tr("Delete Camera Keyframe") : tr("Insert Camera Keyframe"),
        [&](LayerTransform &t) {
            for (Channel ch : chans) {
                AnimatedValue &a = t.channel(ch);
                if (has)
                    a.removeKey(f);
                else
                    a.setKey(f, a.valueAt(f));
            }
        });
    refresh();
}

void CameraPanel::resetCamera()
{
    if (!m_doc)
        return;
    m_doc->modifyCamera(tr("Reset Camera"), [](LayerTransform &t) { t = LayerTransform(); });
}

WP_REGISTER_PANEL({ "camera", QT_TRANSLATE_NOOP("wp::Panels", "Camera"), Qt::RightDockWidgetArea,
    false, 25, "right-top", [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new CameraPanel(ctx, parent);
    } })

} // namespace wp
