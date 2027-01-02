#pragma once

// Furniture and scenery made here from plain solids, each as one object, and
// objects of one's own kept for every project.

#include <QString>
#include <QVector>

namespace wp {
class Document;
}

namespace wp::space {

struct Prop {
    QString id;
    QString name;
    bool own = false;
};

// The built-in ones, then one's own.
QVector<Prop> props();
// One object into the 3D layer, in one undo step. Returns its number, 0 with
// `error` on failure.
int insertProp(Document &doc, const QString &id, QString *error = nullptr);
// Keeps the object under `name` for all projects.
bool saveObject(Document &doc, int object, const QString &name, QString *error = nullptr);
bool removeObject(const QString &id);
void setPropFolder(const QString &folder); // For tests

} // namespace wp::space
