#pragma once

// Hue-ring colour wheel supporting HSV and HLS colour models (G41), colour
// harmony guides and rotatable gamut masks (G167).

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QPolygonF>
#include <QVector>
#include <QWidget>

namespace wp {

class ColourWheel : public QWidget {
    Q_OBJECT

public:
    enum class Model {
        HSV, // Hue, Saturation, Value
        HLS, // Hue, Lightness, Saturation (HSL)
    };

    enum class InnerShape {
        Square, // Inscribed saturation/value(lightness) square (Clip Studio style)
        Triangle, // Equilateral hue-rotated triangle (Krita / Procreate style)
    };

    enum class Harmony {
        None,
        Complementary,
        Analogous,
        Triadic,
        SplitComplementary,
        Tetradic,
        Monochromatic,
    };

    enum class GamutMask {
        None,
        AtmosphericTriad,
        Complementary,
        MoodAccent,
        DominantHue,
        Triad,
    };

    explicit ColourWheel(QWidget *parent = nullptr);

    // Current colour (alpha preserved from setColor). No signal emitted.
    void setColor(const QColor &color);
    QColor color() const;

    // Direct model coordinates: h in [0, 360), s in [0, 1], vl (V in HSV, L in HLS) in [0, 1].
    void setComponents(double h, double s, double vl);
    double hue() const { return m_h; }
    double saturation() const { return m_s; }
    double valueOrLightness() const { return m_vl; }

    Model model() const { return m_model; }
    void setModel(Model model);

    InnerShape innerShape() const { return m_shape; }
    void setInnerShape(InnerShape shape);

    Harmony harmony() const { return m_harmony; }
    void setHarmony(Harmony harmony);

    GamutMask gamutMask() const { return m_gamut; }
    void setGamutMask(GamutMask mask);

    double gamutRotation() const { return m_gamutRotation; }
    void setGamutRotation(double degrees);

    bool constrainToGamut() const { return m_constrainGamut; }
    void setConstrainToGamut(bool on);

    // Pure colour-model, harmony and gamut-mask helpers (also used by UI & tests).
    static QColor colorFromModel(Model model, double h, double s, double vl, double alpha = 1.0);
    static void colorToModel(
        const QColor &c, Model model, double *h, double *s, double *vl, double fallbackHue = 0.0);
    static QVector<QColor> harmonyColors(const QColor &base, Harmony mode, Model model);
    static QString harmonyName(Harmony mode);
    static QString gamutMaskName(GamutMask mask);

    // Normalized disc-space polygon (radius 0..1, 0 deg = top clockwise) for the gamut mask.
    static QPolygonF gamutPolygon(GamutMask mask, double rotationDegrees);
    bool isInGamut(const QColor &c) const;
    QColor clampToGamut(const QColor &c) const;

    // Convenience: harmony colours for the current selection & model.
    QVector<QColor> currentHarmonyColors() const;

    QSize sizeHint() const override { return { 230, 230 }; }
    QSize minimumSizeHint() const override { return { 150, 150 }; }

signals:
    void colorChanged(const QColor &color);
    void released();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Geometry {
        QPointF center;
        double outerR = 0.0;
        double innerR = 0.0;
        QRect squareRect;
        QPointF triHue;
        QPointF triWhite;
        QPointF triBlack;
    };

    Geometry geometry() const;
    void rebuildRingCache(const Geometry &g);
    void rebuildInnerCache(const Geometry &g);
    void pickAt(const QPointF &pos);
    QPointF innerHandlePos(const Geometry &g) const;
    void pickInnerSquare(const Geometry &g, const QPointF &pos);
    void pickInnerTriangle(const Geometry &g, const QPointF &pos);
    void applyGamutConstraint();

    // Disc-space conversion: hue 0 deg at top, increasing clockwise.
    static QPointF hueSatToDisc(double hueDeg, double sat);
    static void discToHueSat(const QPointF &pt, double *hueDeg, double *sat);
    static QPointF nearestPointInPolygon(const QPolygonF &poly, const QPointF &pt);

    Model m_model = Model::HSV;
    InnerShape m_shape = InnerShape::Square;
    Harmony m_harmony = Harmony::None;
    GamutMask m_gamut = GamutMask::None;
    double m_gamutRotation = 0.0;
    bool m_constrainGamut = false;

    double m_h = 0.0; // 0..360
    double m_s = 0.0; // 0..1
    double m_vl = 0.0; // Value (HSV) or Lightness (HLS), 0..1
    double m_alpha = 1.0;

    enum class Drag { None, Ring, Inner } m_drag = Drag::None;

    QImage m_ringCache;
    QSize m_ringCacheSize;
    GamutMask m_ringCacheGamut = GamutMask::None;
    double m_ringCacheGamutRot = -1.0;
    // Rings drawn for other sizes: workspaces give the wheel different room,
    // and going back and forth need not draw them again.
    struct Ring {
        QSize size;
        GamutMask gamut;
        double rotation;
        QImage picture;
    };
    QVector<Ring> m_rings; // Newest first, a few

    QImage m_innerCache;
    QSize m_innerCacheSize;
    int m_innerCacheHue = -1;
    Model m_innerCacheModel = Model::HSV;
    InnerShape m_innerCacheShape = InnerShape::Square;
    GamutMask m_innerCacheGamut = GamutMask::None;
    double m_innerCacheGamutRot = -1.0;
};

} // namespace wp
