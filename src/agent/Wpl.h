#pragma once

#include <QMap>
#include <QString>

namespace wp {
class Document;
class CanvasView;

namespace agent {

    struct Reply {
        QString text;
        bool error = false;
    };

    // GUI thread only. One script addresses one layer and is one undo unit.
    Reply draw(Document &doc, const QString &script, CanvasView *canvas = nullptr,
        QMap<QString, QString> *library = nullptr);
    QString syntax();

} // namespace agent
} // namespace wp
