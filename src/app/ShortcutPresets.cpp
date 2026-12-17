#include "app/ShortcutPresets.h"

#include "app/ActionManager.h"
#include "app/Preferences.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>

namespace wp {

QVector<ShortcutPresetInfo> ShortcutPresets::all()
{
    return {
        { QStringLiteral("widerpro"), QCoreApplication::translate("wp::ShortcutPresets", "WiderPro") },
        { QStringLiteral("csp"),
            QCoreApplication::translate("wp::ShortcutPresets", "Clip Studio Paint") },
        { QStringLiteral("sai"),
            QCoreApplication::translate("wp::ShortcutPresets", "Paint Tool SAI") },
        { QStringLiteral("harmony"),
            QCoreApplication::translate("wp::ShortcutPresets", "Toon Boom Harmony") },
        { QStringLiteral("tvpaint"), QCoreApplication::translate("wp::ShortcutPresets", "TVPaint") },
        { QStringLiteral("photoshop"),
            QCoreApplication::translate("wp::ShortcutPresets", "Photoshop") },
    };
}

QString ShortcutPresets::resourcePath(const QString &presetId)
{
    return QStringLiteral(":/shortcuts/%1.json").arg(presetId);
}

QMap<QString, QString> ShortcutPresets::load(const QString &presetId, bool *ok)
{
    if (ok)
        *ok = false;
    QMap<QString, QString> out;
    bool known = false;
    for (const ShortcutPresetInfo &p : all())
        known = known || p.id == presetId;
    if (!known)
        return out;
    QFile f(resourcePath(presetId));
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return out;
    const QJsonObject obj = doc.object();
    for (auto it = obj.begin(); it != obj.end(); ++it)
        if (it.value().isString())
            out.insert(it.key(), it.value().toString());
    if (ok)
        *ok = true;
    return out;
}

ShortcutPresetReport ShortcutPresets::apply(const QString &presetId, ActionManager *am)
{
    ShortcutPresetReport rep;
    bool ok = false;
    const QMap<QString, QString> map = load(presetId, &ok);
    if (!ok || !am)
        return rep;
    am->resetAll();
    // Clear the preset's commands first so keys can move between them.
    for (auto it = map.begin(); it != map.end(); ++it)
        if (am->action(it.key()))
            am->setShortcut(it.key(), QKeySequence());
    for (auto it = map.begin(); it != map.end(); ++it) {
        if (!am->action(it.key())) {
            rep.missing << it.key();
            continue;
        }
        const QKeySequence seq(it.value(), QKeySequence::PortableText);
        if (seq.isEmpty())
            continue;
        const QString other = am->conflict(seq, it.key());
        if (!other.isEmpty() && !map.contains(other)) {
            am->setShortcut(other, QKeySequence());
            rep.conflicts << QStringLiteral("%1|%2|%3").arg(other, it.value(), it.key());
        }
        am->setShortcut(it.key(), seq);
        ++rep.applied;
    }
    Preferences::instance()->setValue(QStringLiteral("shortcuts/presetId"), presetId);
    rep.ok = true;
    return rep;
}

QString ShortcutPresets::current()
{
    return Preferences::instance()->value(QStringLiteral("shortcuts/presetId")).toString();
}

} // namespace wp
