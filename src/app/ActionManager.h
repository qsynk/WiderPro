#pragma once

#include <QAction>
#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QPointer>

namespace wp {

// Registry of every named command, so shortcuts can be remapped in
// Preferences > Keyboard Shortcuts and saved between sessions.
class ActionManager : public QObject {
    Q_OBJECT

public:
    struct Info {
        QString id; // "file.save", "tool.brush", "timeline.extendExposure"
        QString category; // "File", "Tools", "Timeline"...
        QKeySequence defaultShortcut;
        QPointer<QAction> action;
    };

    static ActionManager *instance();

    // Creates (or returns) the action `id`. The saved shortcut override, if
    // any, replaces `shortcut`. `parent` owns the action (default: the manager).
    QAction *add(const QString &id, const QString &text, const QKeySequence &shortcut,
        const QString &category, QObject *parent = nullptr);
    QAction *action(const QString &id) const;
    QList<Info> all() const;

    void setShortcut(const QString &id, const QKeySequence &shortcut); // Saves the override
    // A command may have several keys; the first is the one that is shown.
    QList<QKeySequence> shortcuts(const QString &id) const;
    void setShortcuts(const QString &id, const QList<QKeySequence> &keys);
    QList<QKeySequence> defaultShortcuts(const QString &id) const;
    void resetShortcut(const QString &id);
    void resetAll();
    // Id of another action already using `shortcut`, or empty.
    QString conflict(const QKeySequence &shortcut, const QString &exceptId = {}) const;

signals:
    void shortcutsChanged();

private:
    ActionManager();
    QHash<QString, Info> m_actions;
    QStringList m_order;
};

} // namespace wp
