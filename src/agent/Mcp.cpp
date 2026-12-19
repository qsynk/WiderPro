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

    QJsonArray tools()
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
            tool("wp_get", "Read scene (default), layers, layer, frame, strokes, brush or tool.",
                { { "what", str } }),
            tool("wp_see", "PNG of frame or strip. 1-based; count 1..8, size 64..1024 per frame.",
                { { "frame", num }, { "size", num }, { "count", num }, { "step", num } }),
            tool("wp_help",
                "WPL syntax or desktop inventory: desktop, settings, tools, cmds, panels, brush, "
                "fx, gen.",
                { { "topic", str } }),
            tool("wp_log", "Next MCP script after step, default latest. Page by character offset.",
                { { "since", num }, { "offset", num } }) };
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
        const double scale = double(size) / std::max(scene.width, scene.height);
        QImage strip;
        for (int i = 0; i < count; ++i) {
            const auto frame = Renderer::renderFrame(scene, first - 1 + i * step, scale, false);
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
        if (what == "poses")
            return result(m_library.keys().join(' '));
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
        if (what == "layers") {
            QStringList rows;
            for (auto *layer : scene.layersInOrder()) {
                if (rows.size() >= 64) {
                    rows << "...";
                    break;
                }
                rows << QString("L%1 %2%3")
                            .arg(layer->uid)
                            .arg(layer->name.left(64))
                            .arg(layer->isEffectivelyLocked() ? " locked" : "");
            }
            return result(rows.join('\n'));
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
            return result("F polygon xy...; O ellipse x1 y1 x2 y2. def NAME then path lines stores "
                          "pose for this connection. use NAME dx dy [scale%]; cycle A,B,... frames "
                          "x y dx dy; tween A B frames x y dx dy (same topology, smooth). hold END "
                          "extends current drawing. wp_get poses.");
        const auto reply = reference(m_ctx, topic);
        return result(reply.text, reply.error);
    }
    if (name == "wp_log") {
        const int since = args.value("since").toInt(std::max(0, m_step - 1));
        if (since < 0 || since > m_step)
            return result("invalid step", true);
        const int start = m_step - int(m_recent.size());
        if (since < start)
            return result(QString("expired; earliest %1").arg(start + 1), true);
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
