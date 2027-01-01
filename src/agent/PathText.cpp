#include "agent/PathText.h"

#include <QtMath>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace wp::agent {

namespace {

    constexpr double kPi = std::numbers::pi;

    class Reader {
    public:
        explicit Reader(const QString &text)
            : m_text(text)
        {
        }
        void space()
        {
            while (m_at < m_text.size()
                && (m_text[m_at].isSpace() || m_text[m_at] == QLatin1Char(',')))
                ++m_at;
        }
        bool atEnd()
        {
            space();
            return m_at >= m_text.size();
        }
        QChar command()
        {
            space();
            return m_at < m_text.size() && m_text[m_at].isLetter() ? m_text[m_at++] : QChar();
        }
        bool number(double *out)
        {
            space();
            const qsizetype from = m_at;
            if (m_at < m_text.size() && (m_text[m_at] == QLatin1Char('-') || m_text[m_at] == QLatin1Char('+')))
                ++m_at;
            bool point = false, digits = false;
            while (m_at < m_text.size()) {
                const QChar c = m_text[m_at];
                if (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
                    digits = true;
                else if (c == QLatin1Char('.') && !point)
                    point = true;
                else
                    break;
                ++m_at;
            }
            if (!digits) {
                m_at = from;
                return false;
            }
            bool ok = false;
            *out = QStringView(m_text).mid(from, m_at - from).toDouble(&ok);
            return ok && std::abs(*out) <= 1e6;
        }
        // The flags of an arc may stand without a space between them.
        bool flag(double *out)
        {
            space();
            if (m_at >= m_text.size()
                || (m_text[m_at] != QLatin1Char('0') && m_text[m_at] != QLatin1Char('1')))
                return false;
            *out = m_text[m_at++] == QLatin1Char('1');
            return true;
        }

    private:
        const QString &m_text;
        qsizetype m_at = 0;
    };

    // An elliptical arc as up to four cubic curves.
    void arc(QPainterPath &path, double rx, double ry, double turn, bool large, bool sweep, QPointF to)
    {
        const QPointF from = path.currentPosition();
        rx = std::abs(rx);
        ry = std::abs(ry);
        if (rx < 1e-9 || ry < 1e-9 || from == to) {
            path.lineTo(to);
            return;
        }
        const double phi = qDegreesToRadians(turn), c = std::cos(phi), s = std::sin(phi);
        const QPointF half = (from - to) / 2;
        const double x = c * half.x() + s * half.y(), y = -s * half.x() + c * half.y();
        // Radii that cannot reach the end grow until they do.
        const double grow = std::sqrt(x * x / (rx * rx) + y * y / (ry * ry));
        if (grow > 1) {
            rx *= grow;
            ry *= grow;
        }
        const double a = rx * rx * ry * ry, b = rx * rx * y * y + ry * ry * x * x;
        double k = b > 0 ? std::sqrt(std::max(0.0, (a - b) / b)) : 0;
        if (large == sweep)
            k = -k;
        const double cx = k * rx * y / ry, cy = -k * ry * x / rx;
        const QPointF centre(c * cx - s * cy + (from.x() + to.x()) / 2,
            s * cx + c * cy + (from.y() + to.y()) / 2);
        const double start = std::atan2((y - cy) / ry, (x - cx) / rx);
        double sweepAngle = std::atan2((-y - cy) / ry, (-x - cx) / rx) - start;
        if (sweep && sweepAngle < 0)
            sweepAngle += 2 * kPi;
        else if (!sweep && sweepAngle > 0)
            sweepAngle -= 2 * kPi;
        const int parts = std::max(1, int(std::ceil(std::abs(sweepAngle) / (kPi / 2) - 1e-9)));
        const double step = sweepAngle / parts, reach = 4.0 / 3 * std::tan(step / 4);
        const auto place = [&](double px, double py) {
            return centre + QPointF(c * rx * px - s * ry * py, s * rx * px + c * ry * py);
        };
        for (int i = 0; i < parts; ++i) {
            const double t0 = start + i * step, t1 = t0 + step;
            path.cubicTo(place(std::cos(t0) - reach * std::sin(t0), std::sin(t0) + reach * std::cos(t0)),
                place(std::cos(t1) + reach * std::sin(t1), std::sin(t1) - reach * std::cos(t1)),
                i + 1 == parts ? to : place(std::cos(t1), std::sin(t1)));
        }
    }

    bool failed(QString *error, const QString &why)
    {
        if (error)
            *error = why;
        return false;
    }

} // namespace

bool readPath(const QString &text, QPainterPath *path, QString *error)
{
    QPainterPath out;
    Reader in(text);
    QChar command, before;
    QPointF control, start; // Last control point; start of the subpath
    while (!in.atEnd()) {
        if (const QChar next = in.command(); !next.isNull())
            command = next;
        else if (command.isNull())
            return failed(error, QStringLiteral("a path starts with M x y"));
        else if (command == QLatin1Char('M'))
            command = QLatin1Char('L'); // More pairs after M are lines
        else if (command == QLatin1Char('m'))
            command = QLatin1Char('l');
        else if (command.toUpper() == QLatin1Char('Z'))
            return failed(error, QStringLiteral("numbers after Z"));
        const QChar kind = command.toUpper();
        const bool relative = command.isLower();
        if (out.elementCount() == 0 && kind != QLatin1Char('M'))
            return failed(error, QStringLiteral("a path starts with M x y"));
        const QPointF at = out.currentPosition();
        const QPointF base = relative ? at : QPointF();
        double v[7];
        const auto need = [&](int n) {
            for (int i = 0; i < n; ++i)
                if (!in.number(&v[i]))
                    return false;
            return true;
        };
        const auto point = [&](int i) { return base + QPointF(v[i], v[i + 1]); };
        bool good = true;
        switch (kind.unicode()) {
        case 'M':
            if ((good = need(2))) {
                start = point(0);
                out.moveTo(start);
            }
            break;
        case 'L':
            if ((good = need(2)))
                out.lineTo(point(0));
            break;
        case 'H':
            if ((good = need(1)))
                out.lineTo(base.x() + v[0], at.y());
            break;
        case 'V':
            if ((good = need(1)))
                out.lineTo(at.x(), base.y() + v[0]);
            break;
        case 'C':
            if ((good = need(6))) {
                control = point(2);
                out.cubicTo(point(0), control, point(4));
            }
            break;
        case 'S':
            if ((good = need(4))) {
                const bool smooth = before == QLatin1Char('C') || before == QLatin1Char('S');
                const QPointF first = smooth ? 2 * at - control : at;
                control = point(0);
                out.cubicTo(first, control, point(2));
            }
            break;
        case 'Q':
            if ((good = need(4))) {
                control = point(0);
                out.quadTo(control, point(2));
            }
            break;
        case 'T':
            if ((good = need(2))) {
                const bool smooth = before == QLatin1Char('Q') || before == QLatin1Char('T');
                control = smooth ? 2 * at - control : at;
                out.quadTo(control, point(0));
            }
            break;
        case 'A':
            good = need(3) && in.flag(&v[3]) && in.flag(&v[4]) && in.number(&v[5]) && in.number(&v[6]);
            if (good)
                arc(out, v[0], v[1], v[2], v[3] != 0, v[4] != 0, point(5));
            break;
        case 'Z':
            out.closeSubpath();
            out.moveTo(start);
            break;
        default:
            return failed(error, QStringLiteral("path command %1").arg(command));
        }
        if (!good)
            return failed(error, QStringLiteral("not enough numbers after %1").arg(command));
        before = kind;
        if (out.elementCount() > 20000)
            return failed(error, QStringLiteral("path too long (20000 points)"));
    }
    if (out.elementCount() < 2)
        return failed(error, QStringLiteral("a path needs at least two points"));
    *path = out;
    return true;
}

QString writePath(const QPainterPath &path, int decimals)
{
    QString out;
    QChar last;
    const auto number = [decimals](double v) {
        QString s = QString::number(v, 'f', decimals);
        if (s.contains(QLatin1Char('.'))) {
            while (s.endsWith(QLatin1Char('0')))
                s.chop(1);
            if (s.endsWith(QLatin1Char('.')))
                s.chop(1);
        }
        return s == QLatin1String("-0") ? QStringLiteral("0") : s;
    };
    const auto put = [&](QChar command, std::initializer_list<QPointF> points) {
        if (command != last || command == QLatin1Char('M'))
            out += command;
        last = command;
        for (const QPointF &p : points)
            for (double v : { p.x(), p.y() }) {
                const QString s = number(v);
                if (!out.isEmpty() && !out.back().isLetter() && !s.startsWith(QLatin1Char('-')))
                    out += QLatin1Char(' ');
                out += s;
            }
    };
    QPointF start;
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto e = path.elementAt(i);
        if (e.type == QPainterPath::MoveToElement) {
            // A lone point at the end is left over from closing the path.
            if (i + 1 < path.elementCount() && path.elementAt(i + 1).type != QPainterPath::MoveToElement)
                put(QLatin1Char('M'), { start = e });
        } else if (e.type == QPainterPath::CurveToElement && i + 2 < path.elementCount()) {
            put(QLatin1Char('C'), { e, path.elementAt(i + 1), path.elementAt(i + 2) });
            i += 2;
        } else {
            const bool ends = i + 1 >= path.elementCount()
                || path.elementAt(i + 1).type == QPainterPath::MoveToElement;
            if (ends && QPointF(e) == start) {
                out += QLatin1Char('Z');
                last = QLatin1Char('Z');
            } else {
                put(QLatin1Char('L'), { e });
            }
            continue;
        }
        const bool ends = i + 1 >= path.elementCount()
            || path.elementAt(i + 1).type == QPainterPath::MoveToElement;
        if (ends && i > 0 && path.elementAt(i).type == QPainterPath::CurveToDataElement
            && QPointF(path.elementAt(i)) == start) {
            out += QLatin1Char('Z');
            last = QLatin1Char('Z');
        }
    }
    return out;
}

} // namespace wp::agent
