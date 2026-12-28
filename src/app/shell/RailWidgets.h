#pragma once

#include <QWidget>

namespace wp {

class Document;

// The current and the second colour at the bottom of the tool strip. A click on
// the front one asks for the colour card, on the one behind swaps them.
class ColourChips : public QWidget {
    Q_OBJECT

public:
    explicit ColourChips(Document *doc, QWidget *parent = nullptr);
    QSize sizeHint() const override;

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QRectF front() const;
    QRectF back() const;

    Document *m_doc;
};

} // namespace wp
