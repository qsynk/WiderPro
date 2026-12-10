#pragma once

#include <QWidget>

namespace wp {

// Shows one widget at its preferred width (or wider), clipped at the right
// edge when there is less room, instead of squeezing it or making its
// parent wider. Bars above and below the canvas use it so that they never
// impose their width on the canvas column and the docked panels.
class ClipBox : public QWidget {
public:
    explicit ClipBox(QWidget *content, QWidget *parent = nullptr);

    QWidget *content() const { return m_content; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    QWidget *m_content;
};

} // namespace wp
