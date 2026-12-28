#pragma once

#include <QLineEdit>

#include <functional>

namespace wp::kit {

// A number as people type it: "12,5", "50 %", "16*2+4", with + - * / and
// brackets. `suffix` is the unit of the field and may be left out.
double parseNumber(const QString &text, bool *ok, const QString &suffix = {});

// A text field that a control opens on top of itself for one change. Enter or
// a click elsewhere hands over the text, Escape drops it, and then the field
// is gone. It is safe to destroy the control while the field is open.
class InlineEdit : public QLineEdit {
    Q_OBJECT

public:
    using Done = std::function<void(const QString &text)>;
    static InlineEdit *open(QWidget *host, const QRect &where, const QString &text, Done done);
    ~InlineEdit() override;
    // Hands over the text now, or drops it.
    void finish(bool apply);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    InlineEdit(QWidget *host, Done done);

    const QMetaObject *m_hostType;
    Done m_done;
    bool m_finished = false;
};

} // namespace wp::kit
