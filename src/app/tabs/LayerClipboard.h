#pragma once

#include "core/Types.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace wp {

class Document;

// Layers taken from one project to another: with their drawings, the colours
// they use and the symbols they show. The first step towards projects in tabs;
// it works between two windows of the program through the clipboard.
namespace layerclipboard {

    inline constexpr const char *kMime = "application/x-widerpro-layers";

    // The chosen layers as bytes; empty when there is nothing to take.
    QByteArray copy(const Document &doc, const QVector<Uid> &layers);
    // Puts them above the current layer, as one undo step. Returns the new
    // layers; empty with `error` set when the bytes cannot be pasted here.
    QVector<Uid> paste(Document &doc, const QByteArray &bytes, QString *error = nullptr);

} // namespace layerclipboard

} // namespace wp
