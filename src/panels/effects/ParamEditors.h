#pragma once

#include "core/Layer.h"

#include <QVariantMap>

#include <functional>

namespace wp {

class Document;
class OptionsForm;

// Builds an editor row for every ParamSpec of an effect (numbers, colours,
// choices, tone curves, layer pickers, colour override pairs). `set`
// receives (key, value) on every edit. `doc` supplies the layer list and the
// palettes for the pickers (may be null: those editors then stay empty).
// Shared by the Effects panel, the layer properties panel and the "Apply
// Filter to Cels" dialog.
void addEffectParamEditors(OptionsForm *form, const QVector<ParamSpec> &specs,
    const QVariantMap &values, const Document *doc,
    const std::function<void(const QString &, const QVariant &)> &set);

} // namespace wp
