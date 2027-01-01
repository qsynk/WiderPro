#include "lettering/Styles.h"

#include "app/Preferences.h"
#include "lettering/Lettering.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace wp::lettering {

namespace {

    const QString kKey = QStringLiteral("lettering/styles");

    QString tr(const char *text) { return QCoreApplication::translate("wp::Lettering", text); }

    NamedStyle made(const char *id, const QString &name, Shape shape, double size)
    {
        NamedStyle s;
        s.id = QString::fromLatin1(id);
        s.name = name;
        s.builtIn = true;
        s.look.shape = shape;
        s.look.style.size = size;
        s.look.fill = freeColor(Qt::white);
        s.look.line = freeColor(Qt::black);
        s.look.ink = freeColor(Qt::black);
        return s;
    }

    QJsonArray saved()
    {
        return QJsonDocument::fromJson(Preferences::instance()->value(kKey).toString().toUtf8()).array();
    }

    void keep(const QJsonArray &list)
    {
        Preferences::instance()->setValue(
            kKey, QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)));
    }

} // namespace

QVector<NamedStyle> styles()
{
    QVector<NamedStyle> out;
    out << made("speech", tr("Speech"), Shape::Oval, 28);
    out << made("thought", tr("Thought"), Shape::Cloud, 28);
    NamedStyle shout = made("shout", tr("Shout"), Shape::Burst, 36);
    shout.look.style.bold = true;
    shout.look.lineWidth = 4;
    out << shout;
    NamedStyle whisper = made("whisper", tr("Whisper"), Shape::Whisper, 22);
    whisper.look.lineWidth = 2;
    whisper.look.ink = freeColor(QColor(70, 70, 70));
    out << whisper;
    NamedStyle narration = made("narration", tr("Narration"), Shape::Box, 24);
    narration.look.padding = 14;
    narration.look.lineWidth = 2;
    out << narration;
    NamedStyle sfx = made("sfx", tr("Sound effect"), Shape::None, 72);
    sfx.look.style.bold = true;
    sfx.look.style.upper = true;
    sfx.look.style.edge = 5;
    sfx.look.edgeInk = freeColor(Qt::white);
    sfx.look.fit = Fit::Balloon;
    out << sfx;
    const auto own = saved();
    for (const auto &v : own) {
        const QJsonObject o = v.toObject();
        NamedStyle s;
        s.name = s.id = o.value("name").toString();
        s.look = balloonFromJson(o.value("look").toObject());
        if (!s.name.isEmpty())
            out << s;
    }
    return out;
}

const Balloon &plainLook()
{
    static const Balloon look = made("speech", QString(), Shape::Oval, 28).look;
    return look;
}

void saveStyle(const QString &name, const Balloon &look, const PaletteList &palettes)
{
    Balloon b = look;
    for (ColorId *c : { &b.fill, &b.line, &b.ink, &b.edgeInk })
        if (*c && !isFreeColor(*c))
            *c = freeColor(palettes.colorOf(*c));
    b.text.clear();
    b.tails.clear();
    b.link.clear();
    b.id.clear();
    removeStyle(name);
    QJsonArray list = saved();
    list << QJsonObject { { "name", name }, { "look", toJson(b) } };
    keep(list);
}

void removeStyle(const QString &name)
{
    QJsonArray list = saved();
    for (qsizetype i = list.size(); i-- > 0;)
        if (list[i].toObject().value("name").toString() == name)
            list.removeAt(i);
    keep(list);
}

Balloon styled(const Balloon &balloon, const Balloon &look)
{
    Balloon b = look;
    b.id = balloon.id;
    b.link = balloon.link;
    b.text = balloon.text;
    b.size = balloon.size;
    b.tails = balloon.tails;
    if (b.shape == Shape::Box || b.shape == Shape::None)
        b.tails.clear();
    else if (b.tails.isEmpty() && (balloon.shape == Shape::Box || balloon.shape == Shape::None))
        b.tails = startTails(b.shape, b.size);
    return b;
}

QVector<Tail> startTails(Shape shape, const QSizeF &size, double width)
{
    if (shape == Shape::Box || shape == Shape::None)
        return {};
    Tail t;
    t.tip = { -size.width() * 0.24, size.height() * 0.86 };
    t.bend = size.height() * 0.06;
    t.width = width > 0 ? width : std::clamp(std::min(size.width(), size.height()) * 0.2, 14.0, 60.0);
    return { t };
}

} // namespace wp::lettering
