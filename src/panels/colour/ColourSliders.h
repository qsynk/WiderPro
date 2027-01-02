#pragma once

#include <QColor>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <array>

class QVBoxLayout;
class QPushButton;

namespace wp {

namespace kit {
    class Choice;
}

// One channel of a colour: the bar shows what every position would give.
// Drag it, or click the number to type.
class ChannelSlider : public QWidget {
    Q_OBJECT

public:
    explicit ChannelSlider(QWidget *parent = nullptr);
    void setChannel(const QString &name, double max, const QString &suffix, double min = 0);
    void setValue(double value); // No signal
    double value() const { return m_value; }
    void setColours(const QVector<QColor> &colours); // Left to right
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void valueChanged(double value);
    void released();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    QRectF bar() const;
    void dragTo(double x);
    void editNumber();

    QString m_name, m_suffix;
    double m_min = 0, m_max = 1, m_value = 0;
    QVector<QColor> m_colours;
    bool m_dragging = false;
};

// The colour as numbers: RGB, HSV, HSL, CMYK, OKLCH or grey.
class ColourSliders : public QWidget {
    Q_OBJECT

public:
    enum class Model { Rgb, Hsv, Hsl, Cmyk, Oklch, Grey, Lab, Lch };
    using Channels = std::array<double, 4>;

    explicit ColourSliders(QWidget *parent = nullptr);

    static QStringList modelNames();
    static int channelCount(Model model);
    // Channels as shown: 0..255, degrees or percent.
    static Channels toChannels(Model model, const QColor &colour);
    static QColor fromChannels(Model model, const Channels &channels, int alpha = 255);

    Model model() const { return m_model; }
    void setModel(Model model);
    QColor colour() const;
    void setColour(const QColor &colour); // No signal

signals:
    void colourChanged(const QColor &colour);
    void released();
    void modelChanged(int model);

private:
    void refresh();

    Model m_model = Model::Hsv;
    // Kept as numbers: grey has no hue, but the slider must not jump.
    Channels m_channels {};
    int m_alpha = 255;
    kit::Choice *m_models;
    QPushButton *m_print;
    QVector<ChannelSlider *> m_sliders;
};

} // namespace wp
