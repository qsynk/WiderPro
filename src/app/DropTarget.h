#pragma once

#include "panels/PanelRegistry.h"

#include <QObject>
#include <QPointF>
#include <QStringList>

#include <functional>

class QMimeData;

namespace wp {

// Lets the artist drop things on the window: pictures land where they are
// dropped, several can become layers, frames, or pages of a strip, and
// projects, layered files and brushes open. Also pasted pictures.
class DropTarget : public QObject {
    Q_OBJECT
public:
    // `open` opens a project file (and asks about unsaved changes).
    DropTarget(const AppContext &ctx, std::function<void(const QString &)> open);

    enum class Several { Layers, Frames, Pages };
    // Places pictures with their middle at `stage`; one undo step. Returns how
    // many could be read; `error` names the others.
    static int placeFiles(const AppContext &ctx, const QStringList &files, Several how,
        const QPointF *stage = nullptr, QString *error = nullptr);

    static bool takes(const QMimeData *mime);
    // Ctrl+V with a picture or picture files in the clipboard, where the
    // current layer cannot take it itself. False: nothing for us.
    static bool paste(const AppContext &ctx);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool drop(const QMimeData *mime, QWidget *on, const QPoint &pos);
    void showHint(bool on);

    AppContext m_ctx;
    std::function<void(const QString &)> m_open;
    QWidget *m_hint = nullptr;
};

} // namespace wp
