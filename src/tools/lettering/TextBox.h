#pragma once

#include <QPlainTextEdit>

namespace wp {

// The field words are typed into, beside what they are for. Ctrl+Enter
// finishes, Esc drops what was typed; the owner decides what both mean.
class TextBox : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit TextBox(QWidget *canvas);
    // Below `area` (canvas coordinates), above it where there is no room.
    void place(const QRectF &area);

signals:
    void done(bool keep);

protected:
    bool event(QEvent *event) override;

private:
    QRectF m_area;
};

} // namespace wp
