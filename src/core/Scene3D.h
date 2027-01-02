#pragma once

// A 3D scene as a value: a thin owner of a handle of the engine
// (rust/crates/wp-3d). A Layer holds it as shared and unchanging; a change
// makes a new one (cheap, the engine shares what stays the same), so undo
// keeps the old one. Operations and paths: docs/3D.md.

#include "core/Types.h"

#include <QFont>
#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

struct WpSpace;

namespace wp {

class Document;

class Scene3D {
public:
    // An empty scene: one material, one sun, a camera.
    static std::shared_ptr<Scene3D> create();
    // From save(); null with the reason.
    static std::shared_ptr<Scene3D> load(const QByteArray &data, QString *error = nullptr);
    // From state() and the parts.
    static std::shared_ptr<Scene3D> loadParts(
        const QByteArray &state, const QVector<QByteArray> &parts, QString *error = nullptr);

    ~Scene3D();
    Scene3D(const Scene3D &) = delete;
    Scene3D &operator=(const Scene3D &) = delete;

    std::shared_ptr<Scene3D> clone() const;
    // A changed copy; null with the reason. `script`: one operation per line.
    std::shared_ptr<Scene3D> edited(const QString &script, QString *error = nullptr) const;
    // Changes this one: only for a copy nobody else holds yet.
    bool apply(const QString &script, QString *error = nullptr);

    quint64 revision() const; // Different after every change
    quint64 hash() const; // From the contents
    bool runs() const; // A clip runs with the timeline ("set frame N")
    // "outline", "object <id or name>", "mesh <id or name>", "selection".
    QJsonObject query(const QString &what, QString *error = nullptr) const;

    QByteArray save() const;
    QByteArray state() const;
    QVector<quint64> partNames() const; // Equal names: equal contents
    QByteArray part(int index) const;

    // Reads a model file into this copy. The report is JSON.
    bool importModel(const QString &path, const QString &options, QByteArray *report,
        QString *error, const std::function<bool(double)> &progress = {});
    bool exportModel(
        const QString &path, const QString &options, QByteArray *report, QString *error) const;
    // Letters of a font made solid, `height` and `depth` in metres.
    bool addText(const QString &text, const QFont &font, double height, double depth, double bevel,
        QString *error = nullptr);
    // Puts a painting of the camera's picture onto the textures of what shows
    // under it. Only for a copy nobody else holds yet. Objects painted, -1.
    int paintOnto(const QImage &painting, int side, QString *error = nullptr);
    // Texture pictures. id 0 adds one; gives the id, 0 on failure.
    int setPicture(int id, const QImage &picture, QString *error = nullptr);
    QImage picture(int id) const;

    const WpSpace *handle() const { return m_space; }

private:
    explicit Scene3D(WpSpace *space);
    WpSpace *m_space;
};

// Applies operations to the 3D scene of a layer, as one undo step (calls with
// the same non-empty mergeKey merge, as for a drag). False with the reason.
bool editScene3D(Document &document, Uid layer, const QString &script, const QString &text,
    QString *error = nullptr, const QString &mergeKey = {});

} // namespace wp
