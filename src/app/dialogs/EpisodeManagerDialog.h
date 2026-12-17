#pragma once

#include "io/episode/Episode.h"

#include <QDialog>
#include <QFuture>
#include <QImage>
#include <QVector>

#include <atomic>

class QLineEdit;
class QPushButton;
class QTableWidget;

namespace wp {

// Episode and cut manager (G185): the cuts of an episode (.wpep) with number,
// status, notes, thumbnail and length; add / remove / reorder, open a cut,
// batch render the episode and a summary sheet. Cut details are read on a
// worker thread from the cut files.
class EpisodeManagerDialog : public QDialog {
    Q_OBJECT

public:
    explicit EpisodeManagerDialog(QWidget *parent = nullptr);
    ~EpisodeManagerDialog() override;

    const io::Episode &episode() const { return m_episode; }
    QString episodePath() const { return m_path; }
    bool isModified() const { return m_modified; }
    const QVector<io::EpisodeCutInfo> &infos() const { return m_infos; }

    void setEpisode(const io::Episode &ep, const QString &path = {});
    bool openEpisode(const QString &path, QString *error = nullptr);
    bool saveEpisodeTo(const QString &path, QString *error = nullptr);
    void setTitle(const QString &title);

    // Editing (also used by the tests). Return the new index or -1.
    int addCut(const QString &file);
    bool removeCut(int index);
    bool moveCut(int index, int delta);
    void setCutField(int index, const QString &cutNumber, const QString &status, const QString &notes);

    // Reads every cut's details on a worker; blocks (spinning the event loop)
    // until they arrived. For tests.
    bool waitForInfo(int timeoutMs = 20000);
    bool infoPending() const { return m_pending > 0; }

    QString summaryText() const;
    QString summaryCsv() const;

    // Starts the batch render on a worker. Returns false (message in *error)
    // when it cannot start. `finished` is emitted on the GUI thread.
    bool startRender(const io::EpisodeRenderSettings &settings, QString *error = nullptr);
    bool renderRunning() const { return m_rendering; }
    void cancelRender() { m_cancel = true; }
    bool waitForRender(int timeoutMs = 60000);
    const io::EpisodeRenderResult &lastRender() const { return m_lastRender; }

signals:
    void openCutRequested(const QString &path);
    void renderProgress(int done, int total);
    void renderFinished(bool ok);

private:
    QString episodeDir() const;
    void rebuildTable();
    void refreshInfo(int index = -1); // -1: every cut
    void markModified();
    void updateTitleBar();
    int currentRow() const;
    void onAddCuts();
    void onRender();
    void onSummary();
    void onOpenCut();
    bool maybeSave();

    io::Episode m_episode;
    QVector<io::EpisodeCutInfo> m_infos; // Parallel to m_episode.cuts
    QString m_path;
    bool m_modified = false;
    bool m_loading = false;
    int m_pending = 0; // Info reads in flight

    QLineEdit *m_title = nullptr;
    QTableWidget *m_table = nullptr;
    QPushButton *m_renderBtn = nullptr;

    QVector<QFuture<void>> m_workers; // Every worker started here; the destructor joins them
    std::atomic<bool> m_cancel { false };
    bool m_rendering = false;
    io::EpisodeRenderResult m_lastRender;
};

} // namespace wp
