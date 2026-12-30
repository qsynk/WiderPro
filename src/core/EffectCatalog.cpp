#include "core/EffectCatalog.h"

#include "widerpro_rs.h"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace wp {

namespace {

    QString tr(const QString &text)
    {
        return QCoreApplication::translate("wp::Effects", text.toUtf8().constData());
    }

    ParamSpec specOf(const QJsonObject &o, QVariant *def)
    {
        ParamSpec s;
        s.key = o.value("key").toString();
        s.label = tr(o.value("label").toString());
        const QString kind = o.value("kind").toString();
        const QJsonValue d = o.value("default");
        if (kind == QLatin1String("number")) {
            s.min = o.value("min").toDouble();
            s.max = o.value("max").toDouble();
            s.decimals = o.value("decimals").toInt();
            *def = d.toDouble();
        } else if (kind == QLatin1String("color")) {
            s.kind = ParamSpec::Kind::Color;
            *def = QColor::fromRgba(QRgb(d.toInteger()));
        } else if (kind == QLatin1String("flag")) {
            s.kind = ParamSpec::Kind::Bool;
            *def = d.toBool();
        } else if (kind == QLatin1String("choice")) {
            s.kind = ParamSpec::Kind::Choice;
            for (const QJsonValue &c : o.value("choices").toArray())
                s.choices << tr(c.toString());
            *def = d.toInt();
        } else if (kind == QLatin1String("curve")) {
            s.kind = ParamSpec::Kind::Curve;
            *def = QVariantList { QVariantList { 0.0, 0.0 }, QVariantList { 1.0, 1.0 } };
        } else if (kind == QLatin1String("layer")) {
            s.kind = ParamSpec::Kind::Layer;
            *def = QString();
        } else {
            s.kind = ParamSpec::Kind::ColorMap;
            *def = QVariantList();
        }
        return s;
    }

    struct Catalog {
        QVector<EffectInfo> effects;
        QStringList groups;
        QHash<int, int> byType;
        QHash<QString, int> byId;

        Catalog()
        {
            const QJsonObject o = QJsonDocument::fromJson(QByteArray(wp_fx_catalog())).object();
            const QJsonArray all = o.value("effects").toArray();
            for (const QJsonValue &g : o.value("groups").toArray()) {
                const QString group = g.toString();
                groups << tr(group);
                for (const QJsonValue &v : all) {
                    const QJsonObject e = v.toObject();
                    if (e.value("group").toString() == group)
                        add(e);
                }
            }
        }
        void add(const QJsonObject &e)
        {
            EffectInfo i;
            i.type = LayerEffect::Type(e.value("kind").toInt());
            i.id = e.value("id").toString();
            i.name = tr(e.value("name").toString());
            i.group = groups.last();
            i.tip = tr(e.value("tip").toString());
            i.words = tr(e.value("words").toString());
            i.inRust = e.value("here").toBool();
            for (const QJsonValue &p : e.value("params").toArray()) {
                QVariant def;
                i.params << specOf(p.toObject(), &def);
                i.defaults.insert(i.params.last().key, def);
            }
            byType.insert(int(i.type), int(effects.size()));
            byId.insert(i.id, int(effects.size()));
            effects << i;
        }
    };

    const Catalog &catalog()
    {
        static const Catalog c;
        return c;
    }

} // namespace

bool EffectInfo::matches(const QString &text) const
{
    const QStringList parts = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &part : parts)
        if (!name.contains(part, Qt::CaseInsensitive) && !words.contains(part, Qt::CaseInsensitive)
            && !group.contains(part, Qt::CaseInsensitive) && !tip.contains(part, Qt::CaseInsensitive))
            return false;
    return true;
}

const QVector<EffectInfo> &effectCatalog()
{
    return catalog().effects;
}

const QStringList &effectGroups()
{
    return catalog().groups;
}

const EffectInfo *effectInfo(LayerEffect::Type type)
{
    const auto it = catalog().byType.constFind(int(type));
    return it == catalog().byType.cend() ? nullptr : &catalog().effects[*it];
}

const EffectInfo *effectInfo(const QString &id)
{
    const auto it = catalog().byId.constFind(id);
    return it == catalog().byId.cend() ? nullptr : &catalog().effects[*it];
}

} // namespace wp
