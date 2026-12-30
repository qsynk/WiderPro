#pragma once

#include "core/Layer.h"

namespace wp {

// The layer effects there are. The list lives in the Rust library
// (rust/crates/wp-fx/src/catalog.rs); the panels, menus, commands, the MCP
// server and the project files read it from here.
struct EffectInfo {
    LayerEffect::Type type;
    QString id; // "lensBlur", never changes
    QString name; // Translated, like all below
    QString group;
    QString tip; // One sentence
    QString words; // More words to find it by, not shown
    bool inRust = false; // Drawn by the Rust library, else by render/Effects.cpp
    QVector<ParamSpec> params;
    QVariantMap defaults;

    // Matches the text a user types to find an effect.
    bool matches(const QString &text) const;
};

const QVector<EffectInfo> &effectCatalog(); // By group, then as in the library
const QStringList &effectGroups();
const EffectInfo *effectInfo(LayerEffect::Type type); // Null when unknown
const EffectInfo *effectInfo(const QString &id);

} // namespace wp
