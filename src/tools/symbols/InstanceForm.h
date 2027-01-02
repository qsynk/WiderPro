#pragma once

#include "core/Types.h"

#include <QImage>
#include <QPointer>
#include <QVector>
#include <QWidget>

#include <functional>

namespace wp {

class Document;
class Layer;
class OptionsForm;
class SliderSpin;

namespace kit {
    class PillRow;
}

// The frames of a symbol as small pictures; a click chooses one.
class FramePicker : public QWidget {
    Q_OBJECT

public:
    explicit FramePicker(QWidget *parent = nullptr);

    // `frames` of the symbol with their pictures; `current` is marked.
    void setFrames(const QVector<int> &frames, const QVector<QImage> &pictures, int current);
    void setCurrent(int frame);
    int count() const { return int(m_frames.size()); }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

signals:
    void picked(int frame);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QRectF cell(int index, int width) const;
    int columns(int width) const;

    QVector<int> m_frames;
    QVector<QImage> m_pictures;
    int m_current = 0;
};

// How the current instance layer plays its symbol. Hidden for other layers.
class InstanceForm : public QWidget {
    Q_OBJECT

public:
    InstanceForm(Document *doc, QWidget *parent = nullptr);
    void refresh();

private:
    const Layer *instance() const;
    void change(const QString &text, const std::function<void(Layer &)> &fn, const QString &key = {});
    void pick(int frame);
    void updatePictures();

    QPointer<Document> m_doc;
    OptionsForm *m_form;
    kit::PillRow *m_play;
    SliderSpin *m_speed;
    SliderSpin *m_first;
    FramePicker *m_picker;
    QWidget *m_keys;
    quint64 m_picturesOf = 0; // What the pictures were made from
    bool m_updating = false;
    int m_drag = 0;
};

} // namespace wp
