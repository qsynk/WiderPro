#include "core/EffectParams.h"

#include <algorithm>

namespace wp {

QVariantList curveToVariant(const ResponseCurve &curve)
{
    QVariantList out;
    for (const QPointF &p : curve.points())
        out.push_back(QVariantList { p.x(), p.y() });
    return out;
}

ResponseCurve curveFromVariant(const QVariant &value)
{
    QVector<QPointF> pts;
    for (const QVariant &v : value.toList()) {
        const QVariantList xy = v.toList();
        if (xy.size() >= 2)
            pts.push_back(QPointF(xy[0].toDouble(), xy[1].toDouble()));
    }
    return ResponseCurve(pts);
}

QString layerRefToString(Uid uid)
{
    return uid ? QString::number(uid, 16) : QString();
}

Uid layerRefFromString(const QVariant &value)
{
    bool ok = false;
    const Uid uid = value.toString().toULongLong(&ok, 16);
    return ok ? uid : 0;
}

QVariantList colorOverridesToVariant(const QVector<ColorOverridePair> &pairs)
{
    QVariantList out;
    for (const ColorOverridePair &p : pairs) {
        QVariantMap m { { "from", QString::number(p.from, 16) } };
        if (p.toId)
            m["toId"] = QString::number(p.toId, 16);
        else
            m["to"] = p.toColor.name(QColor::HexArgb);
        out.push_back(m);
    }
    return out;
}

QVector<ColorOverridePair> colorOverridesFromVariant(const QVariant &value)
{
    QVector<ColorOverridePair> out;
    for (const QVariant &v : value.toList()) {
        const QVariantMap m = v.toMap();
        bool ok = false;
        ColorOverridePair p;
        p.from = m.value("from").toString().toULongLong(&ok, 16);
        if (!ok || !p.from)
            continue;
        if (m.contains("toId")) {
            p.toId = m.value("toId").toString().toULongLong(&ok, 16);
            if (!ok)
                p.toId = 0;
        }
        if (!p.toId) {
            p.toColor = QColor(m.value("to").toString());
            if (!p.toColor.isValid())
                continue;
        }
        out.push_back(p);
    }
    return out;
}

Uid matteLayerOf(const LayerEffect &effect)
{
    if (!effect.enabled || effect.type != LayerEffect::Type::MatteTone)
        return 0;
    return layerRefFromString(effect.params.value(QStringLiteral("matte")));
}

bool layerReadsOtherLayers(const Layer &layer)
{
    return std::any_of(layer.effects.begin(), layer.effects.end(),
        [](const LayerEffect &e) { return matteLayerOf(e) != 0; });
}

bool treeReadsOtherLayers(const Layer &root)
{
    if (layerReadsOtherLayers(root))
        return true;
    return std::any_of(root.children.begin(), root.children.end(),
        [](const std::unique_ptr<Layer> &c) { return treeReadsOtherLayers(*c); });
}

int choiceParam(const QVariantMap &params, const QString &key, const QStringList &choices, int def)
{
    const QVariant v = params.value(key);
    if (!v.isValid())
        return def;
    if (v.typeId() == QMetaType::QString) {
        const int i = int(choices.indexOf(v.toString()));
        return i >= 0 ? i : def;
    }
    return std::clamp(v.toInt(), 0, std::max(0, int(choices.size()) - 1));
}

} // namespace wp
