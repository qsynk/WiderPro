#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QElapsedTimer>
#include <QPainterPath>
#include <QVariantMap>

namespace wp {

// Round eraser. Vector art: cuts strokes and fills (protected colours are
// skipped). Bitmap art: soft DestinationOut dabs.
class EraserTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double size = 20.0; // Stage units
        double minSizeRatio = 0.2;
        bool pressureSize = true;
        bool allArtLayers = false;
        double hardness = 0.8; // Bitmap only
    };

    QString id() const override { return QStringLiteral("eraser"); }
    QString name() const override { return tr("Eraser"); }
    Category category() const override { return Category::Drawing; }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+E")); }
    QString description() const override { return tr("Erase strokes, fills and bitmap pixels."); }
    double brushCursorSize() const override { return m_settings.size; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    const Settings &settings() const { return m_settings; }
    QVariantMap toVariant() const;
    void fromVariant(const QVariantMap &m);

private:
    void processPoint(const QPointF &stagePos, float pressure);
    bool eraseVector(ArtContent &art, const QPainterPath &area);
    void eraseBitmap(ArtContent &art, const QPointF &localCentre, double localRadius);

    Settings m_settings;
    DrawingEdit m_edit;
    QVector<ArtLayer> m_targets;
    QPointF m_lastLocal;
    bool m_hasLast = false;
    double m_dabCarry = 0;
    bool m_changed = false;
    bool m_active = false;
    bool m_dirty = false; // Changes not yet announced to the canvas
    QElapsedTimer m_touchTimer;
};

} // namespace wp
