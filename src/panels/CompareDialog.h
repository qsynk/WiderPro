#pragma once

#include "render/VersionCompare.h"

#include <QDialog>

#include <memory>

class QComboBox;
class QLabel;
class QSlider;
class QSpinBox;

namespace wp {

class Document;

// Version compare window (G128): two takes of the same layer, or the open
// project against another .wpro file, as overlay / difference / side by side.
// The frame is synced between both takes; neither document is modified.
class CompareDialog : public QDialog {
    Q_OBJECT

public:
    // Two drawings of the current layer of `doc`.
    static CompareDialog *forDrawings(Document *doc, const QString &drawingA,
        const QString &drawingB, QWidget *parent = nullptr);
    // The open project (A) against the scene in `other` (B).
    static CompareDialog *forFile(
        Document *doc, std::unique_ptr<Scene> other, QWidget *parent = nullptr);

    QImage result() const { return m_result; }
    void setMode(CompareOptions::Mode mode);
    void setOpacity(double opacity);
    void setFrame(int frame);

private:
    CompareDialog(Document *doc, QWidget *parent);
    void build();
    void refresh();
    CompareTake takeA() const;
    CompareTake takeB() const;

    Document *m_doc;
    std::unique_ptr<Scene> m_other; // File mode
    Uid m_layer = 0;
    QString m_nameA, m_nameB;
    int m_frame = 0;
    CompareOptions m_options;
    QImage m_result;
    QLabel *m_view = nullptr;
    QLabel *m_info = nullptr;
    QComboBox *m_mode = nullptr;
    QSlider *m_opacity = nullptr;
    QSpinBox *m_frameSpin = nullptr;
};

} // namespace wp
