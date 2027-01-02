#pragma once

#include <QColor>
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace wp {

class Document;

// Scene name, resolution, frame rate, length and background colour.
class SceneSettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SceneSettingsDialog(Document *doc, QWidget *parent = nullptr);

    // Writes the dialog values into the document (one undo step for the
    // settings; the name is not undoable).
    void apply();

    // Programmatic access (used by tests)
    void setValues(const QString &name, int width, int height, double fps, int frames,
        const QColor &background);
    int widthValue() const;
    int heightValue() const;
    double fpsValue() const;
    int frameCountValue() const;
    QColor backgroundValue() const { return m_background; }
    void setAspectLocked(bool locked);

    static QString presetName(int index);

private:
    void load();
    void presetChanged(int index);
    void sizeEdited(bool widthChanged);
    void updateSeconds();
    void updatePresetFromSize();
    void setBackground(const QColor &c);
    void setFpsText(double fps);

    Document *m_doc;
    QLineEdit *m_name;
    QComboBox *m_preset;
    QSpinBox *m_width;
    QSpinBox *m_height;
    QCheckBox *m_lock;
    QComboBox *m_fps;
    QSpinBox *m_frames;
    QCheckBox *m_lengthLock = nullptr;
    QLabel *m_seconds;
    QPushButton *m_bgButton;
    QColor m_background;
    double m_aspect = 16.0 / 9.0;
    bool m_updating = false;
};

} // namespace wp
