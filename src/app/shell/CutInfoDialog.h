#pragma once

#include "core/Timesheet.h"

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace wp {

class Document;

// Cut Information: the production slate of the scene (title, episode, part,
// scene, cut, artist, memo). Applying it is one undo step.
class CutInfoDialog : public QDialog {
    Q_OBJECT

public:
    explicit CutInfoDialog(Document *doc, QWidget *parent = nullptr);

    CutInfo info() const; // Values currently in the fields
    void setInfo(const CutInfo &info);
    // Writes the fields to the document if they differ. Returns true when it did.
    bool apply();

    // "C.068 · A" style text for the top bar chip ("" when nothing is set).
    static QString chipText(const CutInfo &info);

    void accept() override;

private:
    Document *m_doc;
    QLineEdit *m_title;
    QLineEdit *m_episode;
    QLineEdit *m_part;
    QLineEdit *m_scene;
    QLineEdit *m_cut;
    QLineEdit *m_artist;
    QPlainTextEdit *m_memo;
    QCheckBox *m_slate;
    QLabel *m_duration;
};

} // namespace wp
