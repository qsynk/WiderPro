#include "widgets/kit/InlineEdit.h"

#include <QFocusEvent>
#include <QKeyEvent>
#include <QLocale>

#include <cmath>
#include <utility>

namespace wp::kit {

namespace {

    // sum := product { (+|-) product }, product := part { (*|/) part }
    class Sum {
    public:
        explicit Sum(const QString &text)
            : m_text(text)
        {
        }
        double value(bool *ok)
        {
            const double v = sum();
            space();
            *ok = m_good && m_at == m_text.size() && std::isfinite(v);
            return *ok ? v : 0;
        }

    private:
        double sum()
        {
            double v = product();
            for (;;) {
                if (take(QLatin1Char('+')))
                    v += product();
                else if (take(QLatin1Char('-')))
                    v -= product();
                else
                    return v;
            }
        }
        double product()
        {
            double v = part();
            for (;;) {
                if (take(QLatin1Char('*')))
                    v *= part();
                else if (take(QLatin1Char('/')))
                    v /= part();
                else
                    return v;
            }
        }
        double part()
        {
            if (++m_depth > 40) { // Only a paste by mistake is nested like this
                m_good = false;
                return 0;
            }
            double v = 0;
            if (take(QLatin1Char('-'))) {
                v = -part();
            } else if (take(QLatin1Char('+'))) {
                v = part();
            } else if (take(QLatin1Char('('))) {
                v = sum();
                m_good = take(QLatin1Char(')')) && m_good;
            } else {
                space();
                const qsizetype from = m_at;
                while (m_at < m_text.size() && (m_text[m_at].isDigit() || m_text[m_at] == QLatin1Char('.')))
                    ++m_at;
                bool ok = false;
                v = QLocale::c().toDouble(m_text.mid(from, m_at - from), &ok);
                m_good = m_good && ok;
            }
            --m_depth;
            return v;
        }
        void space()
        {
            while (m_at < m_text.size() && m_text[m_at].isSpace())
                ++m_at;
        }
        bool take(QLatin1Char c)
        {
            space();
            if (m_at >= m_text.size() || m_text[m_at] != c)
                return false;
            ++m_at;
            return true;
        }

        QString m_text;
        qsizetype m_at = 0;
        int m_depth = 0;
        bool m_good = true;
    };

} // namespace

double parseNumber(const QString &text, bool *ok, const QString &suffix)
{
    QString t = text.trimmed();
    const QString unit = suffix.trimmed();
    if (!unit.isEmpty())
        t.remove(unit, Qt::CaseInsensitive);
    t.replace(QLatin1Char(','), QLatin1Char('.'));
    bool good = false;
    const double v = Sum(t).value(&good);
    if (ok)
        *ok = good;
    return v;
}

InlineEdit *InlineEdit::open(QWidget *host, const QRect &where, const QString &text, Done done)
{
    auto *e = new InlineEdit(host, std::move(done));
    e->setText(text);
    e->setGeometry(where);
    e->selectAll();
    e->show();
    e->setFocus(Qt::MouseFocusReason);
    return e;
}

InlineEdit::InlineEdit(QWidget *host, Done done)
    : QLineEdit(host)
    , m_hostType(host->metaObject())
    , m_done(std::move(done))
{
    setAlignment(Qt::AlignCenter);
}

InlineEdit::~InlineEdit()
{
    m_done = {};
}

void InlineEdit::finish(bool apply)
{
    if (std::exchange(m_finished, true))
        return;
    const Done done = std::exchange(m_done, {});
    const QString result = text();
    // A control that is destroyed with the field open hides it in ~QWidget, when
    // its own members are gone already. By then it is a plain QWidget again.
    const bool hostAlive = parent() && parent()->metaObject() == m_hostType;
    hide();
    deleteLater();
    if (apply && done && hostAlive)
        done(result);
}

void InlineEdit::keyPressEvent(QKeyEvent *event)
{
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // Taken here: the control below would open the field again.
        event->accept();
        finish(true);
        break;
    case Qt::Key_Escape:
        event->accept();
        finish(false);
        break;
    default:
        QLineEdit::keyPressEvent(event);
    }
}

void InlineEdit::focusOutEvent(QFocusEvent *event)
{
    QLineEdit::focusOutEvent(event);
    if (event->reason() != Qt::PopupFocusReason) // Its own context menu
        finish(true);
}

} // namespace wp::kit
