#pragma once

#include "core/Document.h"

#include <QPointer>
#include <QWidget>

#include <vector>

class QLineEdit;
class QMenu;
class QToolButton;

namespace wp {

class SliderSpin;

// Ready-made sub-layer setups offered by "Add sub-layer".
struct SubLayerPreset {
    const char *name; // Untranslated (QT_TRANSLATE_NOOP("wp::SubLayers"))
    SubLayerDef::Role role;
    ArtLayer anchor;
    ArtMode mode;
    double opacity;
};
const std::vector<SubLayerPreset> &subLayerPresets();
// Adds preset `index` to `layer` as one undo step, makes it the edit target and
// returns its uid (0 on failure).
Uid addSubLayerPreset(Document *doc, Uid layer, int index);

// The rows of the cel panel: the four fixed art layers and the layer's
// sub-layers, each placed in front of its anchor art layer (front to back).
class SubLayersList : public QWidget {
    Q_OBJECT

public:
    static constexpr int kRowHeight = 26;
    struct Row {
        bool isArt = true;
        ArtLayer art = ArtLayer::Line;
        Uid uid = 0; // Sub-layer uid
    };

    explicit SubLayersList(Document *doc, QWidget *parent = nullptr);

    void rebuild();
    int rowCount() const { return int(m_rows.size()); }
    Row rowAt(int row) const { return m_rows.at(size_t(row)); }
    // Row of the current edit target (art layer, or sub-layer when one is current).
    int currentRow() const;
    void activateRow(int row); // Selects the edit target like a click
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    void renameSubLayer(Uid uid);
    void removeSubLayer(Uid uid);
    void setSubLayerAnchor(Uid uid, ArtLayer anchor);
    void setSubLayerMode(Uid uid, ArtMode mode);
    void setArtMode(ArtLayer art, ArtMode mode);

signals:
    void currentTargetChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool event(QEvent *) override;

private:
    enum class Hit { None, Row, Mode, Visible, Lock };
    Hit hitTest(const QPoint &pos, int *row) const;
    QRect modeRect(int row) const;
    QRect visibleRect(int row) const;
    QRect lockRect(int row) const;
    void endRename(bool accept);

    QPointer<Document> m_doc;
    std::vector<Row> m_rows;
    int m_hover = -1;
    Uid m_renaming = 0;
    QLineEdit *m_editor = nullptr;
};

// Collapsible "Cel sub-layers" section: header with the add menu, the list and
// the opacity of the selected sub-layer.
class SubLayersSection : public QWidget {
    Q_OBJECT

public:
    explicit SubLayersSection(Document *doc, QWidget *parent = nullptr);

    SubLayersList *list() const { return m_list; }
    bool isExpanded() const { return m_expanded; } // What the user wants
    void setExpanded(bool expanded);
    // Too little room for the layers: only the header stays until there is
    // room again, or the user opens it all the same.
    void setSqueezed(bool squeezed);
    bool showsList() const { return m_expanded && !m_squeezed; }
    int openHeight() const; // With the list shown

private:
    void syncOpacity();
    void refreshIcons();
    void apply();

    QPointer<Document> m_doc;
    bool m_expanded = true;
    bool m_squeezed = false;
    bool m_tight = false; // The last verdict on the room
    bool m_updating = false;
    QToolButton *m_toggle = nullptr;
    QToolButton *m_add = nullptr;
    QWidget *m_body = nullptr;
    SubLayersList *m_list = nullptr;
    QWidget *m_opacityRow = nullptr;
    SliderSpin *m_opacity = nullptr;
};

} // namespace wp
