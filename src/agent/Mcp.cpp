#include "agent/Mcp.h"

#include "agent/Controls.h"
#include "agent/Journal.h"
#include "agent/Wpl.h"
#include "app/PlaybackController.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"

#include <QApplication>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>

#include <algorithm>

namespace wp::agent {
namespace {

    QJsonObject result(const QString &text, bool error = false)
    {
        return { { "content", QJsonArray { QJsonObject { { "type", "text" }, { "text", text } } } },
            { "isError", error } };
    }

    QJsonArray makeTools()
    {
        const QJsonObject str { { "type", "string" } };
        const QJsonObject num { { "type", "integer" } };
        auto tool
            = [](QString name, QString description, QJsonObject props, QJsonArray required = { }) {
                  QJsonObject schema { { "type", "object" }, { "properties", props },
                      { "required", required }, { "additionalProperties", false } };
                  return QJsonObject { { "name", name }, { "description", description },
                      { "inputSchema", schema } };
              };
        return { tool("wp_do",
                     "Draw a WPL batch or issue one desktop operation. See wp_help. Optional "
                     "expected revision.",
                     { { "script", str }, { "rev", str } }, { "script" }),
            tool("wp_get",
                "Read scene (default), layers, layer, frame, strokes, poses, context, brush or "
                "tool.",
                { { "what", str } }),
            tool("wp_see",
                "PNG frame/strip. 1-based, count 1..8, size 64..1024, region x y w h /1000, grid "
                "divisions.",
                { { "frame", num }, { "size", num }, { "count", num }, { "step", num },
                    { "region", str }, { "grid", num } }),
            tool("wp_help",
                "WPL syntax or desktop inventory: desktop, settings, tools, cmds, panels, brush, "
                "fx, gen.",
                { { "topic", str } }),
            tool("wp_log",
                "Next MCP script after step, default latest. Page by offset or find text after "
                "since.",
                { { "since", num }, { "offset", num }, { "find", str } }) };
    }

    const QJsonArray &tools()
    {
        static const QJsonArray list = makeTools();
        return list;
    }

    QJsonObject see(Document &doc, const QJsonObject &args)
    {
        const Scene &scene = doc.scene();
        const int first = args.value("frame").toInt(doc.currentFrame() + 1);
        const int size = args.value("size").toInt(512);
        const int count = args.value("count").toInt(1);
        const int step = args.value("step").toInt(1);
        if (first < 1 || count < 1 || count > 8 || size < 64 || size > 1024 || step < 1
            || first + qint64(count - 1) * step > scene.frameCount)
            return result("frame/size/count/step", true);
        // Crop in camera-grid space. Render only the requested rectangle so
        // a small region at high magnification never allocates a giant frame.
        int x = 0, y = 0, w = 1000, h = 1000;
        const auto region = args.value("region").toString();
        if (!region.isEmpty()) {
            const auto parts = region.simplified().split(' ');
            if (parts.size() != 4)
                return result("region x y w h", true);
            int *dest[] = { &x, &y, &w, &h };
            for (int i = 0; i < 4; ++i) {
                bool ok;
                *dest[i] = parts[i].toInt(&ok);
                if (!ok || *dest[i] < 0 || *dest[i] > 1000)
                    return result("region", true);
            }
            if (w < 1 || h < 1 || x + w > 1000 || y + h > 1000)
                return result("region", true);
        }
        const int grid = args.value("grid").toInt();
        if (grid < 0 || grid > 100)
            return result("grid divisions 0..100", true);
        const double width = scene.width * w / 1000., height = scene.height * h / 1000.;
        const double scale = double(size) / std::max(width, height);
        QImage strip;
        for (int i = 0; i < count; ++i) {
            const int f = first - 1 + i * step;
            QImage frame;
            if (region.isEmpty())
                frame = Renderer::renderFrame(scene, f, scale, false);
            else {
                if (scale > 64)
                    return result("region too small", true);
                frame = QImage(qMax(1, qRound(width * scale)), qMax(1, qRound(height * scale)),
                    QImage::Format_ARGB32_Premultiplied);
                frame.fill(scene.backgroundColor);
                QPainter p(&frame);
                p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
                p.setTransform(scene.cameraToOutput(f, scale)
                    * QTransform::fromTranslate(
                        -x * scene.width * scale / 1000., -y * scene.height * scale / 1000.));
                Renderer::Options options;
                options.drawBackground = false;
                options.output = true;
                Renderer::drawLayer(p, scene, *scene.root, f, options);
            }
            if (grid) {
                QPainter p(&frame);
                p.setPen(QPen(QColor(128, 128, 128, 180), 1, Qt::DashLine));
                for (int k = 1; k < grid; ++k) {
                    const double gx = (1000. * k / grid - x) * frame.width() / w;
                    const double gy = (1000. * k / grid - y) * frame.height() / h;
                    p.drawLine(QLineF(gx, 0, gx, frame.height()));
                    p.drawLine(QLineF(0, gy, frame.width(), gy));
                }
            }
            if (frame.isNull())
                return result("render failed", true);
            if (count == 1) {
                strip = frame;
            } else {
                if (!i) {
                    strip = QImage(frame.width() * count, frame.height(), QImage::Format_RGB32);
                    strip.fill(Qt::white);
                }
                QPainter painter(&strip);
                painter.drawImage(i * frame.width(), 0, frame);
            }
        }
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        if (!strip.save(&buffer, "PNG"))
            return result("encode failed", true);
        QJsonObject content { { "type", "image" }, { "mimeType", "image/png" },
            { "data", QString::fromLatin1(buffer.data().toBase64()) } };
        return { { "content", QJsonArray { content } } };
    }

} // namespace

QJsonObject McpSession::call(const QString &name, const QJsonObject &args)
{
    auto &doc = *m_ctx.doc;
    const auto &scene = doc.scene();
    if (name == "wp_do") {
        if (QApplication::activeModalWidget() || QApplication::mouseButtons() != Qt::NoButton
            || (m_ctx.playback && m_ctx.playback->isPlaying()))
            return result("busy", true);
        if (args.contains("rev")
            && args.value("rev").toString() != QString::number(doc.editSerial()))
            return result("stale revision", true);
        const auto script = args.value("script").toString();
        AgentScope origin(&doc);
        auto action = control(m_ctx, script);
        const auto reply = action ? *action : draw(doc, script, m_ctx.canvas, &m_library);
        if (reply.error)
            return result(reply.text, true);
        if (reply.text.startsWith("pending "))
            return result(reply.text);
        if (auto *journal = Journal::active(&doc))
            journal->note("wpl "
                + QString::fromUtf8(
                    QJsonDocument(QJsonArray { script }).toJson(QJsonDocument::Compact)));
        m_recent.append(QString::number(++m_step) + " " + script);
        if (m_recent.size() > 16)
            m_recent.removeFirst();
        return result(reply.text + " r" + QString::number(doc.editSerial()));
    }
    if (name == "wp_get") {
        const auto what = args.value("what").toString("scene");
        if (what == "context")
            return result(QString("r%1 L%2 F%3 %4 definitions log %5..%6")
                    .arg(doc.editSerial())
                    .arg(doc.currentLayerUid())
                    .arg(doc.currentFrame() + 1)
                    .arg(m_library.size())
                    .arg(m_step - m_recent.size() + 1)
                    .arg(m_step));
        if (what == "poses" || what.startsWith("poses ") || what == "layers"
            || what.startsWith("layers ")) {
            const bool layers = what.startsWith("layers");
            bool valid = true;
            int offset = what.contains(' ') ? what.section(' ', 1).toInt(&valid) : 0;
            auto list = scene.layersInOrder();
            auto names = m_library.keys();
            const int count = layers ? list.size() : names.size();
            if (!valid || offset < 0 || offset > count)
                return result("offset", true);
            QStringList rows;
            for (int i = offset; i < count && i < offset + 16; ++i) {
                if (layers) {
                    auto *l = list[i];
                    rows << QString("L%1 %2%3")
                                .arg(l->uid)
                                .arg(l->name.left(48))
                                .arg(l->isEffectivelyLocked() ? " locked" : "");
                } else
                    rows << names.at(i);
            }
            if (offset + 16 < count)
                rows << "more " + QString::number(offset + 16);
            return result(rows.join(layers ? '\n' : ' '));
        }
        if (what == "scene")
            return result(QString("%1x%2 %3fps %4f L%5 F%6 r%7")
                    .arg(scene.width)
                    .arg(scene.height)
                    .arg(scene.fps)
                    .arg(scene.frameCount)
                    .arg(doc.currentLayerUid())
                    .arg(doc.currentFrame() + 1)
                    .arg(doc.editSerial()));
        if (what == "frame") {
            const Drawing *cel = doc.currentDrawing();
            return result(QString("F%1 %2 %3 strokes")
                    .arg(doc.currentFrame() + 1)
                    .arg(cel ? cel->name : "-")
                    .arg(cel ? cel->layer(ArtLayer::Line).strokes.size() : 0));
        }
        const auto reply = inspect(m_ctx, what);
        return result(reply.text, reply.error);
    }
    if (name == "wp_see")
        return see(doc, args);
    if (name == "wp_help") {
        const auto topic = args.value("topic").toString("verbs");
        if (topic == "verbs")
            return result(syntax() + " See desktop, animation.");
        if (topic == "animation")
            return result(
                "F polygon xy...; O ellipse x1 y1 x2 y2. def NAME then path lines stores "
                "pose for this connection. vary NAME BASE y1,3=2 x2=-4 changes points. use NAME dx "
                "dy [scale%]; cycle A,B,... frames "
                "x y dx dy; tween A B frames x y dx dy (same topology, smooth). hold END "
                "extends current drawing. seq NAME A,B,... aliases a cycle list. wp_get poses.");
        const auto reply = reference(m_ctx, topic);
        return result(reply.text, reply.error);
    }
    if (name == "wp_log") {
        const int since = args.value("since").toInt(
            args.contains("find") ? m_step - int(m_recent.size()) : std::max(0, m_step - 1));
        if (since < 0 || since > m_step)
            return result("invalid step", true);
        const int start = m_step - int(m_recent.size());
        if (since < start)
            return result(QString("expired; earliest %1").arg(start + 1), true);
        const auto query = args.value("find").toString();
        if (!query.isEmpty()) {
            QStringList hits;
            for (int i = since - start; i < m_recent.size() && hits.size() < 8; ++i) {
                const auto &entry = m_recent.at(i);
                if (entry.contains(query, Qt::CaseInsensitive))
                    hits << entry.section('\n', 0, 0).left(64);
            }
            return result(hits.join('\n'));
        }
        const auto entry = m_recent.value(since - start);
        const int offset = args.value("offset").toInt(0);
        if (offset < 0 || offset > entry.size())
            return result("invalid offset", true);
        const auto page = entry.mid(offset, 512);
        return result(offset + page.size() < entry.size()
                ? page + QString("\nmore %1").arg(offset + page.size())
                : page);
    }
    return result("unknown tool", true);
}

QByteArray McpSession::receive(const QByteArray &request)
{
    QJsonParseError parse;
    const auto json = QJsonDocument::fromJson(request, &parse);
    const auto msg = json.object();
    const auto id = msg.value("id");
    QJsonObject response { { "jsonrpc", "2.0" },
        { "id", id.isUndefined() ? QJsonValue::Null : id } };
    auto fail = [&](int code, QString message) {
        response["error"] = QJsonObject { { "code", code }, { "message", message } };
    };
    const auto method = msg.value("method").toString();
    const auto params = msg.value("params").toObject();
    if (parse.error != QJsonParseError::NoError)
        fail(-32700, "parse");
    else if (!json.isObject() || msg.value("jsonrpc") != "2.0" || method.isEmpty()
        || (!id.isUndefined() && !id.isString() && !id.isDouble()))
        fail(-32600, "request");
    else if (id.isUndefined())
        return { };
    else if (method == "initialize") {
        m_initialized = true;
        response["result"] = QJsonObject { { "protocolVersion", "2025-11-25" },
            { "capabilities", QJsonObject { { "tools", QJsonObject { } } } },
            { "serverInfo", QJsonObject { { "name", "WiderPro" }, { "version", "0.1" } } } };
    } else if (method == "ping")
        response["result"] = QJsonObject { };
    else if (!m_initialized)
        fail(-32002, "initialize first");
    else if (method == "tools/list")
        response["result"] = QJsonObject { { "tools", tools() } };
    else if (method == "tools/call") {
        const auto name = params.value("name").toString();
        const auto args = params.value("arguments");
        QJsonObject schema;
        for (const auto &tool : tools())
            if (tool.toObject().value("name") == name)
                schema = tool.toObject().value("inputSchema").toObject();
        bool valid = !schema.isEmpty() && (args.isUndefined() || args.isObject());
        const auto props = schema.value("properties").toObject();
        const auto obj = args.toObject();
        for (const auto &key : schema.value("required").toArray())
            valid &= obj.contains(key.toString());
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            const auto type = props.value(it.key()).toObject().value("type");
            valid &= (type == "string" && it->isString())
                || (type == "integer" && it->isDouble() && it->toInt() == it->toDouble());
        }
        if (valid)
            response["result"] = call(name, obj);
        else
            fail(-32602, "tool arguments");
    } else {
        fail(-32601, "method");
    }
    return QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n';
}

} // namespace wp::agent
