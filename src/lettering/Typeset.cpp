#include "lettering/Typeset.h"

#include "agent/PathText.h"

#include <QApplication>
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QPolygonF>
#include <QRegularExpression>
#include <QSet>
#include <QTextBoundaryFinder>
#include <QRawFont>
#include <QTextLayout>
#include <QTransform>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace wp::lettering {

namespace {

    constexpr double kFine = 8.0; // Letters are shaped this much larger, then scaled down

    // One grapheme occupies one vertical cell. A short number is typeset
    // horizontally in that cell (tate-chu-yoko).
    double verticalRun(QPainterPath &out, const QString &str, const QFont &font, bool combine)
    {
        const double em = font.pixelSize();
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, str);
        double y = 0;
        for (qsizetype start = 0; start < str.size();) {
            qsizetype end = finder.toNextBoundary();
            if (end <= start)
                break;
            auto digit = [&](qsizetype i) {
                return i >= 0 && i < str.size() && str[i] >= QLatin1Char('0')
                    && str[i] <= QLatin1Char('9');
            };
            if (combine && end == start + 1 && !digit(start - 1) && digit(start) && digit(end)
                && !digit(end + 1)) {
                ++end;
                finder.setPosition(end);
            }
            QPainterPath glyph;
            glyph.addText(QPointF(), font, str.mid(start, end - start));
            const auto bounds = glyph.boundingRect();
            if (!bounds.isEmpty()) {
                const double fit = std::min(1., em / std::max(bounds.width(), bounds.height()));
                QTransform t;
                t.translate(em / 2, y + em / 2);
                t.scale(fit, fit);
                t.translate(-bounds.center().x(), -bounds.center().y());
                out.addPath(t.map(glyph));
            }
            y += em * (1 + font.letterSpacing() / std::max(1.0, em));
            start = end;
        }
        return y;
    }

    // Columns from right to left, and readings above or beside their words
    // (Aozora syntax: ｜漢字《かんじ》). Lines break only where the text does.
    QPainterPath columns(const QString &text, const TextStyle &style, const QFont &f)
    {
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        QFont small = f;
        small.setPixelSize(std::max(1, f.pixelSize() / 2));
        const QFontMetricsF fm(f);
        const auto lines = text.split(QLatin1Char('\n'));
        const bool vertical = style.vertical;
        const double em = f.pixelSize();
        static const QRegularExpression ruby(QStringLiteral("[｜|]([^｜|《》]+)《([^《》]+)》"));
        const bool readings = style.ruby && ruby.match(text).hasMatch();
        const double gap = (vertical ? em : fm.lineSpacing()) * style.leading + (readings ? em * .6 : 0);
        QVector<QPair<QPainterPath, double>> runs;
        double longest = 0;
        for (const auto &line : lines) {
            QPainterPath run;
            double pos = 0;
            auto append = [&](const QString &base, const QString &reading) {
                if (base.isEmpty())
                    return;
                auto shape = [&](QPainterPath &out, const QString &str, const QFont &face) {
                    if (str.isEmpty())
                        return 0.;
                    if (vertical)
                        return verticalRun(out, str, face, style.combineDigits);
                    const QFontMetricsF metrics(face);
                    out.addText(QPointF(0, metrics.ascent()), face, str);
                    return double(metrics.horizontalAdvance(str));
                };
                QPainterPath body, note;
                const double length = shape(body, base, f);
                const double extra = shape(note, reading, small);
                const double span = std::max(length, extra);
                const double a = pos + (span - length) / 2;
                const double b = pos + (span - extra) / 2;
                body.translate(vertical ? QPointF(0, a) : QPointF(a, readings ? em * .6 : 0));
                note.translate(vertical ? QPointF(em, b) : QPointF(b, 0));
                run.addPath(body);
                run.addPath(note);
                pos += span;
            };
            qsizetype last = 0;
            if (readings) {
                auto matches = ruby.globalMatch(line);
                while (matches.hasNext()) {
                    const auto match = matches.next();
                    append(line.mid(last, match.capturedStart() - last), { });
                    append(match.captured(1), match.captured(2));
                    last = match.capturedEnd();
                }
            }
            append(line.mid(last), { });
            runs.append(qMakePair(run, pos));
            longest = std::max(longest, pos);
        }
        for (int i = 0; i < runs.size(); ++i) {
            const double align = (longest - runs[i].second) * style.align / 2.;
            const QPointF origin
                = vertical ? QPointF((runs.size() - 1 - i) * gap, align) : QPointF(align, i * gap);
            path.addPath(runs[i].first.translated(origin));
        }
        return path;
    }

    bool isHangul(char32_t c)
    {
        return (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F);
    }
    bool isEastAsian(char32_t c)
    {
        return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF)
            || (c >= 0x20000 && c <= 0x3FFFF);
    }

    // The pieces a line can be broken between. Words stay whole (Korean ones
    // too: they are written with spaces); Japanese and Chinese break between
    // characters, but not before closing marks.
    QStringList pieces(const QString &paragraph)
    {
        static const QString closing = QStringLiteral("、。，．！？）」』】〉》…・ぁぃぅぇぉっゃゅょァィゥェォッャュョー");
        static const QString opening = QStringLiteral("（「『【〈《");
        QStringList out;
        QString piece;
        char32_t before = 0;
        const QList<uint> codes = paragraph.toUcs4();
        for (const uint code : codes) {
            const char32_t c = char32_t(code);
            const QString ch = QString::fromUcs4(&c, 1);
            bool cut = false;
            if (!piece.isEmpty() && !(c == u' ')) {
                if (before == u' ' || before == u'-' || before == u'—' || before == u'–')
                    cut = true;
                else if ((isEastAsian(c) || isEastAsian(before)) && !isHangul(c) && !isHangul(before)
                    && !(c < 0x10000 && closing.contains(QChar(ushort(c))))
                    && !(before < 0x10000 && opening.contains(QChar(ushort(before)))))
                    cut = true;
            }
            if (cut) {
                out << piece;
                piece.clear();
            }
            piece += ch;
            before = c;
        }
        out << piece;
        return out;
    }

    QStringList graphemes(const QString &text)
    {
        QStringList out;
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
        for (qsizetype start = 0, end; (end = finder.toNextBoundary()) > start; start = end)
            out << text.mid(start, end - start);
        return out;
    }

    // Horizontal lines, measured with the large font. All lengths are its.
    struct Composer {
        // A word (or one character of a script without spaces), measured once.
        struct Piece {
            QString text;
            double full = 0, shown = 0; // With and without the spaces after it
        };
        QFont font;
        QFontMetricsF fm;
        double lineHeight, glyphHeight, track;
        QVector<QVector<Piece>> paragraphs;

        Composer(const QString &text, const TextStyle &style)
            : font(fontFor(style, style.size * kFine))
            , fm(font)
            , lineHeight(std::max(1.0, fm.lineSpacing() * style.leading))
            , glyphHeight(fm.ascent() + fm.descent())
            , track(font.letterSpacing())
        {
            const auto lines = text.split(QLatin1Char('\n'));
            for (const QString &line : lines) {
                QVector<Piece> out;
                const QStringList parts = pieces(line);
                for (const QString &part : parts)
                    out << measured(part);
                paragraphs << out;
            }
        }

        Piece measured(const QString &text) const
        {
            Piece p { text, fm.horizontalAdvance(text), 0 };
            QString t = text;
            while (t.endsWith(QLatin1Char(' ')))
                t.chop(1);
            p.shown = t.size() == text.size() ? p.full : fm.horizontalAdvance(t);
            return p;
        }

        double width(const QString &line) const
        {
            QString t = line;
            while (t.endsWith(QLatin1Char(' ')))
                t.chop(1);
            return t.isEmpty() ? 0 : fm.horizontalAdvance(t) - track;
        }

        // Fills lines of the given widths. False when more than `most` lines
        // would be needed or a word is wider than its line.
        template <class Width> bool fill(const Width &widthOf, int most, bool split, QStringList *out) const
        {
            out->clear();
            for (const QVector<Piece> &paragraph : paragraphs) {
                QString line;
                double used = 0;
                const auto fitsIn = [&](const Piece &p) {
                    return used + p.shown - track <= widthOf(int(out->size()));
                };
                const auto take = [&](const Piece &p) {
                    line += p.text;
                    used += p.full;
                };
                const auto next = [&]() {
                    *out << line;
                    line.clear();
                    used = 0;
                    return out->size() < most;
                };
                for (const Piece &piece : paragraph) {
                    if (fitsIn(piece)) {
                        take(piece);
                        continue;
                    }
                    if (!line.isEmpty() && !next())
                        return false;
                    if (fitsIn(piece)) {
                        take(piece);
                        continue;
                    }
                    if (!split)
                        return false;
                    const QStringList parts = graphemes(piece.text);
                    for (const QString &part : parts) {
                        const Piece one = measured(part);
                        if (!line.isEmpty() && !fitsIn(one) && !next())
                            return false;
                        take(one);
                    }
                }
                *out << line;
                if (out->size() > most)
                    return false;
            }
            return true;
        }

        // The top of line `i` of `n`, with the block centred on the origin.
        double top(int i, int n) const { return -((n - 1) * lineHeight + glyphHeight) / 2 + i * lineHeight; }

        double widthIn(const Region &r, bool ellipse, int i, int n) const
        {
            const double t = top(i, n);
            const double far = std::max(std::abs(t), std::abs(t + glyphHeight));
            if (far > r.b * kFine + 0.5)
                return 0;
            if (!ellipse)
                return 2 * r.a * kFine;
            const double y = std::min(1.0, far / (r.b * kFine));
            return 2 * r.a * kFine * std::sqrt(1 - y * y);
        }

        // Wraps into the region; false when it cannot be done.
        bool compose(const Region &given, const TextStyle &style, QStringList *out) const
        {
            Region r = given;
            bool ellipse = r.ellipse;
            if (ellipse && style.align != 1) {
                // Lines with one straight edge: a rectangle within the oval.
                r.a *= 0.74;
                r.b *= 0.74;
                ellipse = false;
            }
            if (style.italic) // Letters lean out on both sides
                r.a = std::max(1.0, r.a - style.size * 0.12);
            const int most = int(std::floor((2 * r.b * kFine - glyphHeight) / lineHeight)) + 1;
            for (int n = std::max(1, int(paragraphs.size())); n <= std::min(most, 400); ++n) {
                QStringList lines;
                const auto widths = [&](int i) { return widthIn(r, ellipse, std::min(i, n - 1), n); };
                if (!fill(widths, n, false, &lines))
                    continue;
                // Even lines: the narrowest setting that needs no more of them.
                if (style.align == 1 && lines.size() > 1) {
                    double lo = 0.4, hi = 1.0;
                    const int count = int(lines.size());
                    for (int k = 0; k < 7; ++k) {
                        const double f = (lo + hi) / 2;
                        QStringList tried;
                        if (fill([&](int i) { return widths(i) * f; }, count, false, &tried)
                            && tried.size() <= count) {
                            hi = f;
                            lines = tried;
                        } else {
                            lo = f;
                        }
                    }
                }
                // Fewer lines than the block was planned for move to the middle,
                // where there is at least as much room.
                *out = lines;
                return true;
            }
            return false;
        }
    };

    QString shownText(const QString &text, const TextStyle &style)
    {
        return style.upper ? text.toUpper() : text;
    }

    bool inside(const Region &r, const QRectF &box)
    {
        for (const QPointF &p : { box.topLeft(), box.topRight(), box.bottomLeft(), box.bottomRight() }) {
            const double x = p.x() / std::max(1e-6, r.a), y = p.y() / std::max(1e-6, r.b);
            if (r.ellipse ? x * x + y * y > 1.0 : std::max(std::abs(x), std::abs(y)) > 1.0)
                return false;
        }
        return true;
    }

    // The words along a curve, glyph by glyph, so that ligatures and other
    // features of the font stay. One line: line ends are spaces.
    QPainterPath alongCurve(const QString &text, const TextStyle &style, const QFont &font,
        const QPainterPath &curve, bool *overflow)
    {
        QString line = text;
        line.replace(QLatin1Char('\n'), QLatin1Char(' '));
        QTextLayout layout(line, font);
        layout.beginLayout();
        QTextLine first = layout.createLine();
        first.setLineWidth(1e9);
        layout.endLayout();
        const double length = curve.length(), width = first.naturalTextWidth(), base = first.ascent();
        const double start = (length - width) * style.align / 2.0;
        QPainterPath out;
        out.setFillRule(Qt::WindingFill);
        const auto runs = layout.glyphRuns();
        for (const QGlyphRun &run : runs) {
            const QRawFont raw = run.rawFont();
            const auto glyphs = run.glyphIndexes();
            const auto places = run.positions();
            const auto advances = raw.advancesForGlyphIndexes(glyphs);
            for (int i = 0; i < glyphs.size(); ++i) {
                const double half = advances.value(i).x() / 2;
                const double at = start + places[i].x() + half;
                if (at < 0 || at > length) {
                    *overflow = true;
                    continue;
                }
                const double t = curve.percentAtLength(at);
                QTransform to;
                to.translate(curve.pointAtPercent(t).x(), curve.pointAtPercent(t).y());
                to.rotate(-curve.angleAtPercent(t));
                to.translate(-half, places[i].y() - base);
                out.addPath(to.map(raw.pathForGlyph(glyphs[i])));
            }
        }
        return out;
    }

    // Where a level line crosses the shape, as pairs: the inside (even-odd).
    QVector<std::pair<double, double>> spansAt(const QList<QPolygonF> &outline, double y)
    {
        QVector<double> at;
        for (const QPolygonF &poly : outline)
            for (int i = 0; i < poly.size(); ++i) {
                const QPointF a = poly[i], b = poly[(i + 1) % poly.size()];
                if ((a.y() <= y) != (b.y() <= y))
                    at << a.x() + (y - a.y()) / (b.y() - a.y()) * (b.x() - a.x());
            }
        std::sort(at.begin(), at.end());
        QVector<std::pair<double, double>> out;
        for (int i = 0; i + 1 < at.size(); i += 2)
            out.append({ at[i], at[i + 1] });
        return out;
    }

    // The widest stretch that is inside from `top` to `bottom`.
    std::pair<double, double> room(const QList<QPolygonF> &outline, double top, double bottom)
    {
        auto spans = spansAt(outline, top);
        for (const double y : { (top + bottom) / 2, bottom }) {
            QVector<std::pair<double, double>> both;
            for (const auto &a : std::as_const(spans))
                for (const auto &b : spansAt(outline, y))
                    if (const double l = std::max(a.first, b.first), r = std::min(a.second, b.second); r > l)
                        both.append({ l, r });
            spans = both;
        }
        std::pair<double, double> best { 0, 0 };
        for (const auto &s : std::as_const(spans))
            if (s.second - s.first > best.second - best.first)
                best = s;
        return best;
    }

    // Words from the top of the shape down, each line as wide as the shape is
    // there. `slack` is left free at the top.
    bool pour(const Composer &c, const TextStyle &style, const QList<QPolygonF> &outline, const QRectF &box,
        double slack, QPainterPath *out, QStringList *lines, double *used)
    {
        out->clear();
        out->setFillRule(Qt::WindingFill);
        lines->clear();
        const double margin = c.font.pixelSize() * 0.15;
        double y = box.top() + margin + slack;
        bool all = true;
        for (const auto &paragraph : c.paragraphs) {
            int i = 0;
            do {
                std::pair<double, double> span { 0, 0 };
                // Down until the next word has room.
                const double first = i < paragraph.size() ? paragraph[i].shown - c.track : 0;
                while (y + c.glyphHeight <= box.bottom() + 0.5) {
                    span = room(outline, y, y + c.glyphHeight);
                    if (span.second - span.first - 2 * margin >= first)
                        break;
                    y += c.lineHeight / 4;
                }
                if (y + c.glyphHeight > box.bottom() + 0.5) {
                    all = all && i >= paragraph.size();
                    break;
                }
                QString line;
                double taken = 0;
                while (i < paragraph.size()
                    && taken + paragraph[i].shown - c.track <= span.second - span.first - 2 * margin) {
                    line += paragraph[i].text;
                    taken += paragraph[i++].full;
                }
                while (line.endsWith(QLatin1Char(' ')))
                    line.chop(1);
                if (!line.isEmpty()) {
                    const double w = c.width(line);
                    const double x = span.first + margin + (span.second - span.first - 2 * margin - w) * style.align / 2.0;
                    out->addText(QPointF(x, y + c.fm.ascent()), c.font, line);
                    *used = y + c.glyphHeight - box.top();
                }
                *lines << line;
                y += c.lineHeight;
            } while (i < paragraph.size());
        }
        return all;
    }

} // namespace

QFont fontFor(const TextStyle &style, double pixelSize)
{
    const QString family = style.family.isEmpty() ? QApplication::font().family() : style.family;
    QFont f(family);
    f.setFamilies({ family, QStringLiteral("Noto Sans CJK KR"), QStringLiteral("Malgun Gothic"),
        QStringLiteral("Apple SD Gothic Neo"), QStringLiteral("Noto Sans CJK JP"), QStringLiteral("Yu Gothic"),
        QStringLiteral("Meiryo"), QStringLiteral("Hiragino Sans"), QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Microsoft YaHei") });
    f.setPixelSize(std::max(1, int(std::lround(pixelSize))));
    f.setBold(style.bold);
    f.setItalic(style.italic);
    f.setHintingPreference(QFont::PreferNoHinting);
    if (style.tracking != 0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, f.pixelSize() * style.tracking / 100.0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    for (const QString &word : style.features.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const QByteArray name = word.section(QLatin1Char('='), 0, 0).toLatin1();
        bool ok = true;
        const uint value = word.contains(QLatin1Char('=')) ? word.section(QLatin1Char('='), 1).toUInt(&ok) : 1;
        if (const auto tag = QFont::Tag::fromString(QString::fromLatin1(name)); tag && ok)
            f.setFeature(*tag, value);
    }
#endif
    return f;
}

QString missingGlyphs(const QString &text, const TextStyle &style)
{
    const QFont font = fontFor(style, 64);
    const auto shape = [&font](const QString &letter) {
        QPainterPath path;
        path.addText(QPointF(), font, letter);
        return path;
    };
    QString missing;
    QSet<uint> seen;
    const QList<uint> codes = shownText(text, style).toUcs4();
    for (const uint code : codes) {
        const char32_t c = char32_t(code);
        // Line ends, spaces and marks that only steer others need no picture.
        if (seen.contains(code) || QChar::isSpace(c) || QChar::category(c) == QChar::Other_Format
            || (c >= 0xFE00 && c <= 0xFE0F))
            continue;
        seen.insert(code);
        const QString one = QString::fromUcs4(&c, 1);
        QTextLayout layout(one, font);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        const auto runs = layout.glyphRuns();
        bool drawn = !runs.isEmpty(), listed = true;
        for (const QGlyphRun &run : runs) {
            drawn = drawn && !run.glyphIndexes().contains(0);
            listed = listed && !run.rawFont().fontTable("cmap").isEmpty();
        }
        if (drawn) {
            const QPainterPath path = shape(one);
            drawn = !path.isEmpty(); // Pictures of a colour font cannot become shapes
            // Where no font has it, some systems draw a box of their own and call
            // it a glyph like any other. Old fonts without a list of their
            // characters look the same from here, but for what they draw.
            if (drawn && !listed)
                drawn = path != shape(QString::fromUcs4(U"\U0010FFFD"));
        }
        if (!drawn)
            missing += one;
    }
    return missing;
}

bool fits(const QString &text, const TextStyle &style, const Region &region)
{
    const QString shown = shownText(text, style);
    if (shown.trimmed().isEmpty())
        return true;
    if (style.vertical || style.ruby) {
        const QPainterPath path = columns(shown, style, fontFor(style, style.size * kFine));
        const QRectF box = QTransform::fromScale(1 / kFine, 1 / kFine).mapRect(path.boundingRect());
        return inside(region, box.translated(-box.center()));
    }
    QStringList lines;
    return Composer(shown, style).compose(region, style, &lines);
}

Typeset setType(const QString &text, const TextStyle &style, const Region *region, double wrapWidth)
{
    Typeset out;
    out.letters.setFillRule(Qt::WindingFill);
    const QString shown = shownText(text, style);
    out.missing = missingGlyphs(text, style);
    const QTransform down = QTransform::fromScale(1 / kFine, 1 / kFine);
    if (style.vertical || style.ruby) {
        const QPainterPath path = down.map(columns(shown, style, fontFor(style, style.size * kFine)));
        out.letters = path;
        out.lines = shown.split(QLatin1Char('\n'));
        if (region) {
            out.letters = path.translated(-path.boundingRect().center());
            out.overflow = !path.isEmpty() && !inside(*region, out.letters.boundingRect());
        }
        return out;
    }
    const QTransform up = QTransform::fromScale(kFine, kFine);
    QPainterPath along;
    if (!region && !style.curve.isEmpty() && agent::readPath(style.curve, &along, nullptr) && along.length() > 0) {
        bool over = false;
        out.letters = down.map(alongCurve(shown, style, fontFor(style, style.size * kFine), up.map(along), &over));
        out.lines = QStringList { shown };
        out.overflow = over;
        return out;
    }
    const Composer c(shown, style);
    const double limit = wrapWidth * kFine;
    if (QPainterPath into; !region && !style.shape.isEmpty() && agent::readPath(style.shape, &into, nullptr)) {
        const QPainterPath large = up.map(into);
        const QList<QPolygonF> outline = large.toSubpathPolygons();
        const QRectF box = large.boundingRect();
        QPainterPath letters;
        double used = 0;
        const bool all = pour(c, style, outline, box, 0, &letters, &out.lines, &used);
        // Then in the middle, when it still all fits there.
        if (all && used > 0 && box.height() - used > c.lineHeight / 4) {
            QPainterPath middle;
            QStringList lines;
            double there = 0;
            if (pour(c, style, outline, box, (box.height() - used) / 2, &middle, &lines, &there)) {
                letters = middle;
                out.lines = lines;
            }
        }
        out.letters = down.map(letters);
        out.overflow = !all;
        return out;
    }
    if (region) {
        if (!c.compose(*region, style, &out.lines)) {
            out.overflow = !shown.trimmed().isEmpty();
            const double wide = std::max(2 * region->a * kFine, c.fm.horizontalAdvance(QLatin1Char('W')));
            c.fill([wide](int) { return wide; }, 100000, true, &out.lines);
        }
    } else if (wrapWidth > 0) {
        c.fill([limit](int) { return limit; }, 100000, true, &out.lines);
    } else {
        out.lines = shown.split(QLatin1Char('\n'));
    }
    const int n = int(out.lines.size());
    double longest = 0;
    for (const QString &line : std::as_const(out.lines))
        longest = std::max(longest, c.width(line));
    const double reference = region || limit <= 0 ? longest : std::max(limit, longest);
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (int i = 0; i < n; ++i) {
        QString line = out.lines[i];
        while (line.endsWith(QLatin1Char(' ')))
            line.chop(1);
        if (line.isEmpty())
            continue;
        const double left = (region ? -longest / 2 : 0) + (reference - c.width(line)) * style.align / 2.0;
        const double top = region ? c.top(i, n) : i * c.lineHeight;
        path.addText(QPointF(left, top + c.fm.ascent()), c.font, line);
    }
    out.letters = down.map(path);
    return out;
}

void writeStyle(const TextStyle &style, QJsonObject &o)
{
    // The first of these are the ones the text tool has always written.
    o["family"] = style.family;
    o["size"] = style.size;
    o["bold"] = style.bold;
    o["italic"] = style.italic;
    o["align"] = style.align;
    o["spacing"] = style.leading;
    o["vertical"] = style.vertical;
    o["ruby"] = style.ruby;
    o["combineDigits"] = style.combineDigits;
    if (style.tracking != 0)
        o["tracking"] = style.tracking;
    if (style.upper)
        o["upper"] = true;
    if (style.edge > 0)
        o["edge"] = style.edge;
    if (!style.features.isEmpty())
        o["features"] = style.features;
    if (!style.curve.isEmpty())
        o["curve"] = style.curve;
    if (!style.shape.isEmpty())
        o["shape"] = style.shape;
}

TextStyle readStyle(const QJsonObject &o)
{
    TextStyle s;
    s.family = o.value("family").toString();
    s.size = std::clamp(o.value("size").toDouble(48), 4., 2000.);
    s.bold = o.value("bold").toBool();
    s.italic = o.value("italic").toBool();
    s.align = std::clamp(o.value("align").toInt(), 0, 2);
    s.leading = std::clamp(o.value("spacing").toDouble(1.), .5, 3.);
    s.vertical = o.value("vertical").toBool();
    s.ruby = o.value("ruby").toBool();
    s.combineDigits = o.value("combineDigits").toBool(true);
    s.tracking = std::clamp(o.value("tracking").toDouble(), -20., 100.);
    s.upper = o.value("upper").toBool();
    s.edge = std::clamp(o.value("edge").toDouble(), 0., 200.);
    s.features = o.value("features").toString().left(400);
    s.curve = o.value("curve").toString().left(200000);
    s.shape = o.value("shape").toString().left(200000);
    return s;
}

} // namespace wp::lettering
