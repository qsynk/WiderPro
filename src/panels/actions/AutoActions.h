#pragma once

// Auto Actions (G74): record sequences of menu/tool commands and replay them
// without code inside a single undoable macro step.

#include "panels/PanelRegistry.h"

#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace wp {

struct AutoActionStep {
    QString commandId; // CommandRegistry or ActionManager id (e.g. "layer.newDrawing")
    QString label; // Human-readable fallback label
    bool enabled = true;

    QJsonObject toJson() const;
    static std::optional<AutoActionStep> fromJson(const QJsonObject &obj);
};

struct AutoAction {
    QString id;
    QString name;
    QVector<AutoActionStep> steps;

    QJsonObject toJson() const;
    static std::optional<AutoAction> fromJson(const QJsonObject &obj);
};

struct AutoActionSet {
    QString id;
    QString name;
    QVector<AutoAction> actions;

    QJsonObject toJson() const;
    static std::optional<AutoActionSet> fromJson(const QJsonObject &obj);
};

class AutoActionStore : public QObject {
    Q_OBJECT

public:
    explicit AutoActionStore(QObject *parent = nullptr);
    ~AutoActionStore() override;

    // Storage file path (defaults to <AppDataLocation>/auto_actions.json).
    void setStoragePath(const QString &path);
    QString storagePath() const { return m_storagePath; }

    bool load(QString *error = nullptr);
    bool save(QString *error = nullptr) const;

    // Import / export a single set as JSON.
    bool exportSet(int setIndex, const QString &path, QString *error = nullptr) const;
    int importSet(const QString &path, QString *error = nullptr);

    const QVector<AutoActionSet> &sets() const { return m_sets; }
    int addSet(const QString &name);
    bool removeSet(int setIndex);
    bool renameSet(int setIndex, const QString &name);

    int addAction(int setIndex, const QString &name);
    int duplicateAction(int setIndex, int actionIndex);
    bool removeAction(int setIndex, int actionIndex);
    bool renameAction(int setIndex, int actionIndex, const QString &name);

    bool appendStep(int setIndex, int actionIndex, const AutoActionStep &step);
    bool setStepEnabled(int setIndex, int actionIndex, int stepIndex, bool enabled);
    bool moveStep(int setIndex, int actionIndex, int fromIndex, int toIndex);
    bool removeStep(int setIndex, int actionIndex, int stepIndex);

    // Command filtering and display names.
    static bool isRecordableCommand(const QString &commandId);
    static QString commandDisplayName(const QString &commandId);

    // Recording: hooks QAction::triggered on ActionManager actions while active.
    bool isRecording() const { return m_recording; }
    int recordingSetIndex() const { return m_recSet; }
    int recordingActionIndex() const { return m_recAction; }
    bool startRecording(int setIndex, int actionIndex);
    void stopRecording();
    // Records one command directly if recording is active and command is recordable.
    bool recordCommand(const QString &commandId, const QString &label = {});

    // Playback: runs all enabled steps inside a single Document macro undo step.
    // Re-entrant calls are ignored (returns 0). Returns the number of executed steps.
    bool isPlaying() const { return m_playing; }
    int play(int setIndex, int actionIndex, const AppContext &ctx, QStringList *errors = nullptr);
    int play(const AutoAction &action, const AppContext &ctx, QStringList *errors = nullptr);

signals:
    void changed();
    void recordingChanged(bool recording);
    void stepRecorded(int setIndex, int actionIndex, const wp::AutoActionStep &step);

private:
    void ensureDefaultSet();
    bool validAction(int setIndex, int actionIndex) const;
    void disconnectRecording();

    QString m_storagePath;
    QVector<AutoActionSet> m_sets;

    bool m_recording = false;
    int m_recSet = -1;
    int m_recAction = -1;
    QVector<QMetaObject::Connection> m_recordConns;

    bool m_playing = false;
};

} // namespace wp
