#pragma once

#include <QVector>
#include <QWidget>

class QAction;
class QComboBox;
class QLabel;
class QToolButton;

namespace wp {

class CanvasView;
class Document;

// Slim strip under the canvas: art layer switcher, drawing aids toggles,
// zoom, rotation and mirror controls.
class CanvasBar : public QWidget {
    Q_OBJECT

public:
    CanvasBar(Document *doc, CanvasView *canvas, QWidget *parent = nullptr);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();
    void elideLayerText();
    QToolButton *makeToggle(const QString &iconName, const QString &tip);

    Document *m_doc;
    CanvasView *m_canvas;
    QToolButton *m_art[4] = {};
    QToolButton *m_onion = nullptr;
    QToolButton *m_lightTable = nullptr;
    QToolButton *m_grid = nullptr;
    QToolButton *m_mirror = nullptr;
    QToolButton *m_check = nullptr;
    QVector<QAction *> m_checkActions; // One per CheckView value after None
    QComboBox *m_zoom = nullptr;
    QLabel *m_rotation = nullptr;
    QLabel *m_layerLabel = nullptr;
    QString m_layerText; // The label shows it elided to the room there is
};

} // namespace wp
