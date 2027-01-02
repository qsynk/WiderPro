#include "core/Scene3D.h"

#include "core/Document.h"
#include "widerpro_rs.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QPainterPath>
#include <QStringList>

#include <cstring>

namespace wp {

namespace {

    using Buffer = std::unique_ptr<WpBuf, decltype(&wp_buf_free)>;

    QByteArray bytes(WpBuf *raw)
    {
        const Buffer buf(raw, wp_buf_free);
        if (!buf)
            return {};
        return QByteArray(reinterpret_cast<const char *>(wp_buf_data(buf.get())),
            qsizetype(wp_buf_len(buf.get())));
    }

    void say(QString *error, const WpError &why)
    {
        if (error)
            *error = QString::fromUtf8(why.text);
    }

    const uint8_t *raw(const QByteArray &b)
    {
        return reinterpret_cast<const uint8_t *>(b.constData());
    }

    int keepGoing(void *user, double done)
    {
        const auto &progress = *static_cast<const std::function<bool(double)> *>(user);
        return !progress || progress(done) ? 1 : 0;
    }

} // namespace

Scene3D::Scene3D(WpSpace *space)
    : m_space(space)
{
}

Scene3D::~Scene3D()
{
    wp_space_free(m_space);
}

std::shared_ptr<Scene3D> Scene3D::create()
{
    return std::shared_ptr<Scene3D>(new Scene3D(wp_space_new()));
}

std::shared_ptr<Scene3D> Scene3D::load(const QByteArray &data, QString *error)
{
    WpError why {};
    WpSpace *space = wp_space_load(raw(data), uint64_t(data.size()), &why);
    if (!space) {
        say(error, why);
        return nullptr;
    }
    return std::shared_ptr<Scene3D>(new Scene3D(space));
}

std::shared_ptr<Scene3D> Scene3D::loadParts(
    const QByteArray &state, const QVector<QByteArray> &parts, QString *error)
{
    QVector<WpSlice> slices;
    slices.reserve(parts.size());
    for (const QByteArray &p : parts)
        slices.append({ raw(p), uint64_t(p.size()) });
    WpError why {};
    WpSpace *space = wp_space_load_parts(
        raw(state), uint64_t(state.size()), slices.constData(), uint32_t(slices.size()), &why);
    if (!space) {
        say(error, why);
        return nullptr;
    }
    return std::shared_ptr<Scene3D>(new Scene3D(space));
}

std::shared_ptr<Scene3D> Scene3D::clone() const
{
    return std::shared_ptr<Scene3D>(new Scene3D(wp_space_clone(m_space)));
}

std::shared_ptr<Scene3D> Scene3D::edited(const QString &script, QString *error) const
{
    auto next = clone();
    return next->apply(script, error) ? next : nullptr;
}

bool Scene3D::apply(const QString &script, QString *error)
{
    WpError why {};
    if (wp_space_apply(m_space, script.toUtf8().constData(), &why))
        return true;
    say(error, why);
    return false;
}

quint64 Scene3D::revision() const
{
    return wp_space_revision(m_space);
}

bool Scene3D::runs() const
{
    return wp_space_runs(m_space) != 0;
}

int Scene3D::paintOnto(const QImage &painting, int side, QString *error)
{
    WpSpaceView view {};
    view.width = painting.width();
    view.height = painting.height();
    view.line_scale = 1.0;
    const QImage image = painting.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull() || image.bytesPerLine() != qsizetype(image.width()) * 4) {
        if (error)
            *error = QStringLiteral("there is no painting");
        return -1;
    }
    WpError why {};
    const int painted = wp_space_paint_onto(m_space, &view,
        reinterpret_cast<const uint32_t *>(image.constBits()), uint32_t(side), &why);
    if (painted < 0)
        say(error, why);
    return painted;
}

quint64 Scene3D::hash() const
{
    return wp_space_hash(m_space);
}

QJsonObject Scene3D::query(const QString &what, QString *error) const
{
    WpError why {};
    WpBuf *answer = wp_space_query(m_space, what.toUtf8().constData(), &why);
    if (!answer)
        say(error, why);
    return QJsonDocument::fromJson(bytes(answer)).object();
}

QByteArray Scene3D::save() const
{
    WpError why {};
    return bytes(wp_space_save(m_space, &why));
}

QByteArray Scene3D::state() const
{
    WpError why {};
    return bytes(wp_space_state(m_space, &why));
}

QVector<quint64> Scene3D::partNames() const
{
    WpError why {};
    const QByteArray names = bytes(wp_space_part_names(m_space, &why));
    QVector<quint64> out(names.size() / 8);
    // Little endian, as are all systems the program runs on.
    if (!out.isEmpty())
        std::memcpy(out.data(), names.constData(), size_t(out.size()) * 8);
    return out;
}

QByteArray Scene3D::part(int index) const
{
    WpError why {};
    return bytes(wp_space_part(m_space, uint32_t(index), &why));
}

bool Scene3D::importModel(const QString &path, const QString &options, QByteArray *report,
    QString *error, const std::function<bool(double)> &progress)
{
    WpError why {};
    WpBuf *answer = wp_space_import(m_space, path.toUtf8().constData(),
        options.toUtf8().constData(), keepGoing,
        const_cast<std::function<bool(double)> *>(&progress), &why);
    if (!answer) {
        say(error, why);
        return false;
    }
    const QByteArray text = bytes(answer);
    if (report)
        *report = text;
    return true;
}

bool Scene3D::exportModel(
    const QString &path, const QString &options, QByteArray *report, QString *error) const
{
    WpError why {};
    WpBuf *answer = wp_space_export(
        m_space, path.toUtf8().constData(), options.toUtf8().constData(), &why);
    if (!answer) {
        say(error, why);
        return false;
    }
    const QByteArray text = bytes(answer);
    if (report)
        *report = text;
    return true;
}

bool Scene3D::addText(const QString &text, const QFont &font, double height, double depth,
    double bevel, QString *error)
{
    QFont big(font);
    big.setPixelSize(200);
    QPainterPath path;
    path.addText(0, 0, big, text);
    const QRectF bounds = path.boundingRect();
    if (bounds.height() <= 0) {
        if (error)
            *error = QCoreApplication::translate("wp::Scene3D", "There is nothing to write.");
        return false;
    }
    const double k = height / bounds.height();
    // Each closed piece is an outline; those inside an odd number of others
    // are holes of the smallest one round them.
    const QList<QPolygonF> pieces = path.toSubpathPolygons();
    const auto inside = [&](int a, int b) {
        return a != b && !pieces[a].isEmpty()
            && pieces[b].containsPoint(pieces[a].first(), Qt::OddEvenFill);
    };
    const auto points = [&](const QPolygonF &p) {
        QStringList out;
        for (const QPointF &q : p)
            out << QStringLiteral("%1,%2")
                       .arg((q.x() - bounds.center().x()) * k, 0, 'f', 5)
                       .arg((bounds.bottom() - q.y()) * k, 0, 'f', 5);
        return out.join(QLatin1Char(';'));
    };
    QVector<int> level(pieces.size(), 0);
    for (int i = 0; i < pieces.size(); ++i)
        for (int j = 0; j < pieces.size(); ++j)
            level[i] += inside(i, j) ? 1 : 0;
    QStringList script;
    for (int i = 0; i < pieces.size(); ++i) {
        if (level[i] % 2 != 0 || pieces[i].size() < 3)
            continue;
        QStringList holes;
        for (int j = 0; j < pieces.size(); ++j)
            if (level[j] == level[i] + 1 && inside(j, i) && pieces[j].size() >= 3)
                holes << points(pieces[j]);
        QString line = QStringLiteral("obj + outline name=Letter pts=%1 depth=%2 bevel=%3")
                           .arg(points(pieces[i]))
                           .arg(depth)
                           .arg(bevel);
        if (!holes.isEmpty())
            line += QStringLiteral(" holes=") + holes.join(QLatin1Char('|'));
        script << line;
    }
    return apply(script.join(QLatin1Char('\n')), error);
}

int Scene3D::setPicture(int id, const QImage &picture, QString *error)
{
    const QImage image = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    // A 32-bit image has no gaps between its rows.
    WpError why {};
    const uint32_t made = wp_space_picture_set(m_space, uint32_t(id),
        reinterpret_cast<const uint32_t *>(image.constBits()), image.width(), image.height(), &why);
    if (!made)
        say(error, why);
    return int(made);
}

QImage Scene3D::picture(int id) const
{
    int32_t w = 0, h = 0;
    const uint32_t *pixels = wp_space_picture(m_space, uint32_t(id), &w, &h);
    if (!pixels)
        return {};
    return QImage(reinterpret_cast<const uchar *>(pixels), w, h, w * 4,
        QImage::Format_ARGB32_Premultiplied)
        .copy();
}

bool editScene3D(Document &document, Uid layer, const QString &script, const QString &text,
    QString *error, const QString &mergeKey)
{
    const Layer *l = document.scene().findLayer(layer);
    if (!l || !l->generator.space) {
        if (error)
            *error = QCoreApplication::translate("wp::Scene3D", "This is not a 3D layer.");
        return false;
    }
    std::shared_ptr<const Scene3D> next = l->generator.space->edited(script, error);
    if (!next)
        return false;
    document.modifyLayer(layer, text, [&](Layer &x) { x.generator.space = next; }, mergeKey);
    return true;
}

} // namespace wp
