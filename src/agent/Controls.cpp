#include "agent/Controls.h"
#include "agent/CameraOps.h"
#include "agent/PageOps.h"
#include "agent/Ids.h"

#include "agent/Journal.h"
#include "agent/Objects.h"
#include "agent/Windows.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/shell/PageManager.h"
#include "app/Preferences.h"
#include "app/prefs/SettingsCatalog.h"
#include "canvas/CanvasView.h"
#include "core/BrushLibrary.h"
#include "core/Document.h"
#include "panels/timesheet/TimesheetOps.h"
#include "core/EaseShapes.h"
#include "core/EffectParams.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"

#include <QJsonDocument>
#include <QMessageBox>
#include <QTimer>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>

#include <cmath>

namespace wp::agent {
namespace {
    const QStringList channels
        = { "x", "y", "z", "rot", "sx", "sy", "skew", "px", "py", "opacity" };
    const QMap<QString, bool Layer::*> flags
        = { { "visible", &Layer::visible }, { "locked", &Layer::locked }, { "shy", &Layer::shy },
              { "clip", &Layer::clipToBelow }, { "lockAlpha", &Layer::lockAlpha },
              { "reference", &Layer::reference }, { "draft", &Layer::draft },
              { "mono", &Layer::monochrome }, { "wrap", &Layer::wrapAround } };

    Reply bad(QString msg = "invalid arguments")
    {
        return { msg, true };
    }
    Reply ok(QString extra = { })
    {
        return { extra.isEmpty() ? "ok" : "ok " + extra };
    }

    // The names that are meant: those that share the most with what was sent.
    QString near(const QString &wrong, QStringList all, int most = 6)
    {
        const QString w = wrong.toLower();
        const auto score = [&w](const QString &name) {
            const QString n = name.toLower();
            int best = 0;
            for (int i = 0; i < w.size(); ++i)
                while (i + best < w.size() && n.contains(w.mid(i, best + 1)))
                    ++best;
            return best;
        };
        std::stable_sort(all.begin(), all.end(),
            [&](const QString &a, const QString &b) { return score(a) > score(b); });
        // Only those that are close: a long list of guesses helps nobody.
        const int least = all.isEmpty() ? 0 : std::max<int>({ 3, score(all.first()) - 2, int(w.size()) / 2 });
        while (!all.isEmpty() && (all.size() > most || score(all.last()) < least))
            all.removeLast();
        return all.join(QLatin1Char(' '));
    }

    QString like(const QString &names) { return names.isEmpty() ? QString() : ". Near: " + names; }

    Reply page(QStringList rows, int offset = 0)
    {
        if (offset < 0 || offset > rows.size())
            return bad("offset");
        QStringList out;
        int size = 0;
        for (int i = offset; i < rows.size(); ++i) {
            if (size > 768) {
                out << "more @" + QString::number(i);
                break;
            }
            out << rows[i].left(256);
            size += out.last().size() + 1;
        }
        return { out.join('\n') };
    }

    template <typename T> Reply specs(const QString &id, int offset)
    {
        QStringList rows;
        for (auto type : T::allTypes()) {
            const auto n = QString::number(int(type));
            if (id.isEmpty())
                rows << n + " " + T::typeName(type);
            else if (id == n) {
                for (const auto &s : T::paramSpecs(type)) {
                    using K = ParamSpec::Kind;
                    QString kind;
                    switch (s.kind) {
                    case K::Number:
                        kind = QString("%1..%2").arg(s.min).arg(s.max);
                        break;
                    case K::Choice:
                        kind = s.choices.join('|');
                        break;
                    case K::Bool:
                        kind = "0|1";
                        break;
                    case K::Color:
                        kind = "#AARRGGBB";
                        break;
                    case K::Curve:
                        kind = "[[x,y],...]";
                        break;
                    case K::Layer:
                        kind = "uid";
                        break;
                    case K::ColorMap:
                        kind = "[{from,toId,to},...]";
                        break;
                    }
                    rows << s.key + " " + kind;
                }
                return page(rows, offset);
            }
        }
        return id.isEmpty() ? page(rows, offset) : bad("no type " + id + ". wp_help fx or gen without a number lists them");
    }

    std::optional<QVariant> convert(const ParamSpec &s, const QString &v, Document &doc)
    {
        using K = ParamSpec::Kind;
        bool valid;
        const double n = v.toDouble(&valid);
        switch (s.kind) {
        case K::Number:
            if (valid && std::isfinite(n) && n >= s.min && n <= s.max
                && (s.decimals || n == std::floor(n)))
                return n;
            break;
        case K::Choice: {
            const int i = s.choices.indexOf(v);
            if (i >= 0)
                return s.choicesAreKeys ? QVariant(v) : QVariant(i);
            break;
        }
        case K::Color:
            if (QColor(v).isValid())
                return QColor(v).name(QColor::HexArgb);
            break;
        case K::Bool:
            if (v == "0" || v == "1")
                return v == "1";
            break;
        case K::Layer: {
            const Uid uid = ids::find(doc, v);
            valid = uid || v == "0";
            if (valid
                && (!uid
                    || (doc.layer(uid) && uid != doc.currentLayerUid()
                        && doc.layer(uid) != doc.rootLayer())))
                return layerRefToString(uid);
            break;
        }
        case K::Curve: {
            const auto array = QJsonDocument::fromJson(v.toUtf8()).array();
            if (array.size() < 2 || array.size() > 128)
                break;
            double x = -1;
            for (auto p : array) {
                const auto a = p.toArray();
                if (a.size() != 2 || a[0].toDouble(-1) <= x || a[0].toDouble() > 1
                    || a[1].toDouble(-1) < 0 || a[1].toDouble() > 1)
                    return { };
                x = a[0].toDouble();
                if (x < 0)
                    return { };
            }
            return array.toVariantList();
        }
        case K::ColorMap: {
            const auto json = QJsonDocument::fromJson(v.toUtf8());
            auto pairs = colorOverridesFromVariant(json.toVariant());
            if (json.isArray() && pairs.size() == json.array().size())
                return colorOverridesToVariant(pairs);
            break;
        }
        }
        return { };
    }

    template <class T>
    bool assign(T &effect, const QString &key, const QString &value, Document &doc)
    {
        for (const auto &s : T::paramSpecs(effect.type)) {
            if (s.key != key)
                continue;
            if (auto val = convert(s, value, doc)) {
                effect.params.insert(key, *val);
                return true;
            }
        }
        return false;
    }

    // Keep dialogs out of the socket dispatch stack. A pending operation is valid
    // for this document revision only. Never synthesize an answer to a dialog.
    Reply confirm(AppContext c, QString label, std::function<void()> apply)
    {
        if (!c.window)
            return bad("this needs the window of the program");
        if (!Preferences::instance()->value("mcp/ask", false).toBool()) {
            // After the answer is on its way: a command may open a dialog and
            // not return before that is closed.
            QTimer::singleShot(0, c.doc, [c, label, apply] {
                AgentScope scope(c.doc);
                if (auto *log = Journal::active(c.doc))
                    log->note(label);
                withOwnDialogs(apply);
            });
            return { "ok" };
        }
        auto *box = new QMessageBox(QMessageBox::Question, QObject::tr("Local MCP"),
            QObject::tr("Allow this MCP request?\n%1").arg(label),
            QMessageBox::Yes | QMessageBox::No, c.window);
        box->setTextFormat(Qt::PlainText);
        box->setDefaultButton(QMessageBox::No);
        box->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(c.doc, &Document::documentReset, box, &QDialog::reject);
        QObject::connect(box, &QDialog::finished, c.doc,
            [c, label, apply, rev = c.doc->editSerial()](int result) {
                if (result == QMessageBox::Yes && rev == c.doc->editSerial()) {
                    AgentScope scope(c.doc);
                    if (auto *log = Journal::active(c.doc))
                        log->note(label);
                    apply();
                }
            });
        box->open();
        return { "pending desktop approval" };
    }

    const QMap<QString, bool ViewOptions::*> views = { { "lightTable", &ViewOptions::lightTable },
        { "showGrid", &ViewOptions::showGrid }, { "snapToGrid", &ViewOptions::snapToGrid },
        { "snapToObjects", &ViewOptions::snapToObjects },
        { "showSafeAreas", &ViewOptions::showSafeAreas },
        { "showCameraMask", &ViewOptions::showCameraMask },
        { "showInvisibleStrokes", &ViewOptions::showInvisibleStrokes },
        { "showGuides", &ViewOptions::showGuides },
        { "alignWithGuides", &ViewOptions::alignWithGuides },
        { "animateMode", &ViewOptions::animateMode },
        { "overwriteCells", &ViewOptions::overwriteCells },
        { "autoCreateDrawing", &ViewOptions::autoCreateDrawing },
        { "showCurrentArtLayerOnly", &ViewOptions::showCurrentArtLayerOnly },
        { "hideShyLayers", &ViewOptions::hideShyLayers } };

    // Never enumerate raw QSettings. File history, shortcuts and consent are private.
    QVariantMap preferences()
    {
        auto *p = Preferences::instance();
        return { { "appearance/theme", p->theme() }, { "interface/touch", kit::touch() },
            { "appearance/uiScale", p->uiScale() }, { "pen/useWintab", p->useWintab() },
            { "pen/stabilizerMode", p->stabilizerMode() },
            { "pen/stabilizerAmount", p->stabilizerAmount() },
            { "editing/overwriteCells", p->overwriteCells() },
            { "editing/undoLimit", p->undoLimit() },
            { "editing/autosaveMinutes", p->autosaveMinutes() },
            { "scene/width", p->defaultWidth() }, { "scene/height", p->defaultHeight() },
            { "scene/fps", p->defaultFps() }, { "scene/frames", p->defaultFrameCount() },
            { "onion/previous", p->onionPreviousColor() }, { "onion/next", p->onionNextColor() },
            { "interface/favourites", p->value("interface/favourites", QString()).toString() } };
    }
    Reply setPreference(AppContext c, const QString &key, const QString &text)
    {
        if (key == "pen/pressureCurve") {
            ParamSpec spec;
            spec.kind = ParamSpec::Kind::Curve;
            if (auto curve = convert(spec, text, *c.doc)) {
                auto response = curveFromVariant(*curve);
                return confirm(c, "set pref.pen/pressureCurve " + text,
                    [response] { Preferences::instance()->setPressureCurve(response); });
            }
            return bad("pref.pen/pressureCurve wants [[0,0],[0.5,0.7],[1,1]]: points x,y from 0 to 1");
        }
        // Every setting of the settings window, by its id there.
        for (const Setting &s : settingsCatalog()) {
            if (s.id != key || !s.set)
                continue;
            QVariant value;
            bool number = false;
            const double n = text.toDouble(&number);
            if (s.type == Setting::Type::Toggle && (text == "0" || text == "1")) {
                value = text == "1";
            } else if (s.type == Setting::Type::Choice) {
                int i = number && n == std::floor(n) ? int(n) : -1;
                for (int k = 0; i < 0 && k < s.choices.size(); ++k)
                    if (s.choices[k].compare(text, Qt::CaseInsensitive) == 0)
                        i = k;
                if (i >= 0 && i < s.choices.size())
                    value = i;
            } else if (s.type == Setting::Type::Slider && number && n >= s.min && n <= s.max) {
                value = n;
            } else if (s.type == Setting::Type::Colour && readColor(text).isValid()) {
                value = readColor(text);
            }
            if (!value.isValid())
                return bad("pref." + key + " takes "
                    + (s.type == Setting::Type::Toggle ? QString("0|1")
                              : s.type == Setting::Type::Choice ? s.choices.join('|')
                              : s.type == Setting::Type::Slider ? QString("%1..%2").arg(s.min).arg(s.max)
                                                                : QString("#RRGGBB")));
            return confirm(c, "set pref." + key + " " + text, [set = s.set, value] { set(value); });
        }
        auto v = preferences().value(key);
        if (!v.isValid())
            {
            QStringList all = preferences().keys();
            for (const Setting &s : settingsCatalog())
                all << s.id;
            return bad("no preference " + key + like(near(key, all)) + " (wp_get prefs WORD)");
        }
        if (v.typeId() == QMetaType::Bool && (text == "0" || text == "1"))
            v = text == "1";
        else if (v.typeId() == QMetaType::QColor && QColor(text).isValid())
            v = QColor(text);
        else if (key == "interface/favourites" && text.size() <= 2000
            && QRegularExpression("^[A-Za-z0-9._,-]*$").match(text).hasMatch())
            v = text == "-" ? QString() : text;
        else if (key == "appearance/theme"
            && QStringList { "dark", "light", "midnight" }.contains(text))
            v = text;
        else {
            static const QMap<QString, QPair<double, double>> ranges
                = { { "appearance/uiScale", { .75, 2 } }, { "pen/stabilizerMode", { 0, 2 } },
                      { "pen/stabilizerAmount", { 0, 1 } }, { "editing/undoLimit", { 1, 10000 } },
                      { "editing/autosaveMinutes", { 0, 120 } }, { "scene/width", { 16, 8192 } },
                      { "scene/height", { 16, 8192 } }, { "scene/frames", { 1, 24000 } },
                      { "scene/fps", { 1, 120 } } };
            bool valid;
            auto n = text.toDouble(&valid);
            auto [lo, hi] = ranges.value(key);
            if (!valid || !ranges.contains(key) || !(n >= lo && n <= hi)
                || (v.typeId() == QMetaType::Int && std::floor(n) != n))
                return bad(QStringLiteral("%1 cannot be %2. It is %3 now%4").arg(key, text.left(40), preferences().value(key).toString(),
                    ranges.contains(key) ? QStringLiteral(", %1..%2").arg(ranges.value(key).first).arg(ranges.value(key).second) : QString()));
            v = v.typeId() == QMetaType::Int ? QVariant(int(n)) : QVariant(n);
        }
        return confirm(c, "set pref." + key + " " + text,
            [key, v] { Preferences::instance()->setValue(key, v); });
    }

    void brushFields(QJsonObject obj, QString prefix, QStringList &rows)
    {
        for (auto i = obj.begin(); i != obj.end(); ++i) {
            const QString key = prefix + i.key();
            if (i->isObject())
                brushFields(i->toObject(), key + ".", rows);
            else if (i->isBool() || i->isDouble())
                rows << key + "=" + i->toVariant().toString();
        }
    }

    // A preset's file leaves out what it does not use; a client must still find
    // and set these.
    QJsonObject withOptional(QJsonObject json)
    {
        auto tip = json["tip"].toObject();
        if (!tip.contains("ribbon"))
            tip["ribbon"] = false;
        json["tip"] = tip;
        if (!json.contains("build"))
            json["build"] = 0;
        if (!json.contains("wetEdge"))
            json["wetEdge"] = 0;
        if (!json.contains("wetEdgeWidth"))
            json["wetEdgeWidth"] = 6;
        return json;
    }

    bool brushEdit(QJsonObject &obj, QStringList path, QString text)
    {
        if (path.size() > 10 || path.isEmpty())
            return false;
        const QString k = path.takeFirst();
        auto v = obj.value(k);
        if (!path.isEmpty()) {
            auto child = v.toObject();
            if (!brushEdit(child, path, text))
                return false;
            obj[k] = child;
        } else if (v.isBool() && (text == "0" || text == "1"))
            obj[k] = text == "1";
        else if (v.isDouble() && k != "version") {
            bool valid;
            double n = text.toDouble(&valid);
            if (!valid || !std::isfinite(n) || std::abs(n) > 10000)
                return false;
            obj[k] = n;
        } else
            return false;
        return true;
    }

    Reply changeSettings(AppContext c, QString key, QString text)
    {
        const QString label = "set " + key + " " + text;
        if (key.startsWith("pref."))
            return setPreference(c, key.mid(5), text);
        if (key.startsWith("view.") && (text == "1" || text == "0")) {
            auto view = c.doc->viewOptions();
            key.remove(0, 5);
            if (!views.contains(key))
                return bad("no view." + key + ". There are: " + QStringList(views.keys()).join(' '));
            view.*views.value(key) = text == "1";
            c.doc->setViewOptions(view);
            return ok();
        }
        if (key.startsWith("brush.")) {
            auto *lib = BrushLibrary::instance();
            auto *preset = lib->preset(lib->currentPresetId("brush", "pen"));
            if (!preset)
                return bad("no brush is chosen: br ID first (wp_help brush)");
            auto json = withOptional(preset->toJson());
            if (!brushEdit(json, key.mid(6).split('.'), text))
                return bad("no brush field " + key.mid(6) + " with such a value. wp_get brush lists them; switches are 0|1");
            auto parsed = BrushPreset::fromJson(json);
            if (!parsed || withOptional(parsed->toJson()) != withOptional(json))
                return bad("the brush does not take " + text.left(40) + " for " + key.mid(6) + ". wp_get brush shows what it has");
            return confirm(
                c, label + " (" + preset->id + ")", [lib, parsed] { lib->updatePreset(*parsed); });
        }
        auto *t = c.tools ? c.tools->currentTool() : nullptr;
        if (!t || !key.startsWith("tool."))
            return bad("set tool.|brush.|view.|pref.|layer.|fx.N.|gen. KEY VALUE, not " + key);
        key.remove(0, 5);
        auto dir = std::make_shared<QTemporaryDir>();
        if (!dir->isValid())
            return bad("no room for a temporary file");
        auto ini = std::make_shared<QSettings>(dir->filePath("tool.ini"), QSettings::IniFormat);
        t->saveSettings(*ini);
        if (!ini->allKeys().contains(key))
            return bad("the " + t->id() + " tool has no " + key + ". It has: " + near(key, ini->allKeys(), 12) + " (wp_get tool)");
        auto value = ini->value(key);
        if (value.typeId() == QMetaType::Bool && (text == "1" || text == "0"))
            value = text == "1";
        else if (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::Double) {
            bool valid;
            double n = text.toDouble(&valid);
            if (!valid || !std::isfinite(n) || n < 0 || n > 1000
                || (value.typeId() == QMetaType::Int && n != std::floor(n)))
                return bad("tool." + key + " takes a number 0..1000, now " + value.toString());
            value = value.typeId() == QMetaType::Int ? QVariant(int(n)) : QVariant(n);
        } else
            return bad("tool." + key + " cannot be set from a client");
        ini->setValue(key, value);
        return confirm(c, label + " (" + t->id() + ")", [dir, ini, tool = QPointer<Tool>(t)] {
            if (tool && dir->isValid())
                tool->loadSettings(*ini);
        });
    }

    Reply gesture(AppContext c, QStringList args)
    {
        Tool *t = c.tools ? c.tools->currentTool() : nullptr;
        if (!t || !c.canvas)
            return bad("pen needs a tool: tool ID (wp_help tools)");
        auto &d = *c.doc;
        if (d.currentLayer() && d.currentLayer()->isEffectivelyLocked())
            return bad("the layer is locked. lay . -lock unlocks it");
        const int stride = args.takeFirst() == "pen" ? 3 : 7;
        const QString form = stride == 3 ? QStringLiteral("pen x y pressure0..9 ..., at most 4096 points")
                                         : QStringLiteral("tablet x y pressure0..9 tiltX tiltY rotation milliseconds ...");
        if (args.isEmpty() || args.size() % stride || args.size() > stride * 4096)
            return bad(form);
        QVector<ToolEvent> events;
        const auto &s = d.scene();
        bool valid;
        auto map = s.cameraToOutput(d.currentFrame()).inverted(&valid);
        if (!valid)
            return bad("the camera of this frame cannot be undone into the page: cam sx/sy is 0");
        for (int i = 0; i < args.size(); i += stride) {
            double a[7] = { };
            for (int j = 0; j < stride; j++) {
                a[j] = args[i + j].toDouble(&valid);
                if (!valid || !std::isfinite(a[j]) || std::abs(a[j]) > 1000000)
                    return bad(form);
            }
            if (a[2] < 0 || a[2] > 9 || std::abs(a[3]) > 90 || std::abs(a[4]) > 90
                || std::abs(a[5]) > 360 || a[6] < 0 || std::abs(a[0]) > 4000
                || std::abs(a[1]) > 4000)
                return bad(form);
            ToolEvent e;
            e.stagePos = map.map(QPointF(a[0] * s.width / 1000, a[1] * s.height / 1000));
            e.viewPos = c.canvas->mapToView(e.stagePos);
            e.pressure = e.rawPressure = a[2] / 9;
            e.isTablet = true;
            e.tiltX = a[3];
            e.tiltY = a[4];
            e.rotation = a[5];
            e.timestampMs = (events.isEmpty() ? 0 : events.last().timestampMs)
                + (stride == 3 ? 8 : qint64(a[6]));
            events << e;
        }
        // A tool that cannot draw here says why in the status bar.
        const auto before = d.editSerial();
        QString said;
        QObject listener;
        QObject::connect(c.tools, &ToolManager::message, &listener,
            [&](const QString &message) { said = message; });
        wp::agent::Journal::dispatch(t, &Tool::press, events.first());
        for (int i = 1; i < events.size(); ++i) {
            events[i].button = Qt::NoButton;
            wp::agent::Journal::dispatch(t, &Tool::move, events[i]);
        }
        auto e = events.last();
        e.button = Qt::LeftButton;
        e.buttons = Qt::NoButton;
        wp::agent::Journal::dispatch(t, &Tool::release, e);
        c.canvas->update();
        if (!said.isEmpty() && d.editSerial() == before)
            return bad(said);
        return ok();
    }
} // namespace

std::optional<QVariant> effectValue(
    LayerEffect::Type type, const QString &key, const QString &text, Document &doc)
{
    for (const auto &s : LayerEffect::paramSpecs(type)) {
        if (s.key != key)
            continue;
        if (s.kind == ParamSpec::Kind::Color) {
            const QColor c = readColor(text);
            return c.isValid() ? std::optional<QVariant>(c) : std::nullopt;
        }
        if (s.kind == ParamSpec::Kind::Choice) {
            // The number of the choice is fine too, and so are small letters.
            bool ok = false;
            const int n = text.toInt(&ok);
            for (int i = 0; i < s.choices.size(); ++i)
                if ((ok && n == i) || QString(s.choices[i]).remove(QLatin1Char(' ')).compare(text, Qt::CaseInsensitive) == 0)
                    return i;
            return {};
        }
        return convert(s, text, doc);
    }
    return {};
}

Reply reference(AppContext c, const QString &topic)
{
    auto args = topic.simplified().split(' ');
    int offset = 0;
    if (args.last().startsWith('@'))
        offset = args.takeLast().mid(1).toInt();
    auto op = args.value(0), id = args.value(1);
    QStringList rows;
    if (op == "fx")
        return specs<LayerEffect>(id, offset);
    if (op == "gen")
        return specs<GeneratorSettings>(id, offset);
    if (op == "tools" && c.tools) {
        for (auto *t : c.tools->tools())
            if (t->id().startsWith(id))
                rows << t->id();
    } else if (op == "cmds") {
        for (auto &cmd : CommandRegistry::commands())
            if (cmd.id.startsWith(id))
                rows << cmd.id;
    } else if (op == "panels") {
        for (auto &p : PanelRegistry::panels())
            rows << p.id;
    } else if (op == "brush") {
        for (auto *b : BrushLibrary::instance()->allPresets())
            if (b->id.startsWith(id))
                rows << b->id + " " + b->name;
    } else if (op == "settings") {
        return { "set tool.KEY|brush.KEY|view.KEY|pref.KEY VALUE (wp_get tool/brush/view/prefs); "
                 "set layer.name|"
            + flags.keys().join('|')
            + " VALUE; fx+ TYPE; gen TYPE; set fx.INDEX.KEY|gen.KEY VALUE; key|cam FRAME "
            + channels.join('|') + " VALUE [smooth|linear|hold|bounce|elastic]; scene lock|unlock" };
    } else if (op == "desktop") {
        return { "Single op: tool ID; pen (x y p)+; tablet (x y p tiltX tiltY rotation dt)+; "
                 "view fit|pan dx dy|zoom N|rotate N|mirror 0/1; workspace NAME|save|reset; onion prev next opacity; cancel; "
                 "br ID; run ID; panel ID; fr N; ly ID; art line|colour|over|under; scene W H FPS LENGTH; "
                 "add drawing|group|peg|adjustment|generator NAME; mv ID dx dy; xf ID a b c d tx "
                 "ty (local units); dup ID; del ID; undo; redo. Help "
                 "settings/tools/cmds/panels/brush/fx/gen [ID or prefix] [@offset]." };
    } else
        return bad("no help topic " + op + ". Topics: layers brushes selection shading animation rig comic nodes lettering 3d files desktop settings tools cmds panels brush fx gen");
    return page(rows, offset);
}

Reply inspect(AppContext c, const QString &what)
{
    auto &d = *c.doc;
    auto a = what.simplified().split(' ');
    int offset = 0;
    if (a.last().startsWith('@'))
        offset = a.takeLast().mid(1).toInt();
    auto op = a.value(0);
    auto *l = a.size() > 1
        ? d.layer(ids::find(d, a[1]))
        : d.currentLayer();
    QStringList rows;
    if (op == "tool" && c.tools && c.tools->currentTool()) {
        auto *t = c.tools->currentTool();
        rows << t->id();
        QTemporaryDir dir;
        if (!dir.isValid())
            return bad("settings unavailable");
        QSettings settings(dir.filePath("tool.ini"), QSettings::IniFormat);
        t->saveSettings(settings);
        for (auto &k : settings.allKeys()) {
            const auto v = settings.value(k);
            if (v.typeId() == QMetaType::Bool || v.typeId() == QMetaType::Int
                || v.typeId() == QMetaType::Double)
                rows << k + "=" + v.toString();
        }
    } else if (op == "brush") {
        auto *lib = BrushLibrary::instance();
        auto *b = lib->preset(a.value(1, lib->currentPresetId("brush", "pen")));
        if (!b)
            return bad("no brush " + a.value(1) + ". wp_help brush lists them");
        rows << b->id;
        brushFields(withOptional(b->toJson()), { }, rows);
    } else if (op == "prefs") {
        rows << "pen/pressureCurve="
                + QString::fromUtf8(QJsonDocument(Preferences::instance()->pressureCurve().toJson())
                        .toJson(QJsonDocument::Compact));
        const auto settings = preferences();
        for (auto i = settings.begin(); i != settings.end(); ++i)
            rows << i.key() + "=" + i.value().toString();
        for (const Setting &s : settingsCatalog())
            if (s.get)
                rows << s.id + "=" + (s.type == Setting::Type::Colour ? s.get().value<QColor>().name()
                                                                       : s.get().toString());
        if (a.size() > 1) {
            const QString wanted = a.mid(1).join(' ');
            rows.removeIf([&](const QString &row) { return !row.contains(wanted, Qt::CaseInsensitive); });
        }
    } else if (op == "view") {
        if (auto *w = qobject_cast<MainWindow *>(c.window); w && w->pages()) {
            QStringList names;
            for (const PageDef &p : w->pages()->pages())
                names << p.id;
            rows << "workspace=" + w->pages()->currentPage() + " of " + names.join(' ');
        }
        for (auto i = views.begin(); i != views.end(); ++i)
            rows << i.key() + "=" + QString::number(d.viewOptions().*i.value());
    } else if (op == "layer" && l && l != d.rootLayer()) {
        rows << QString("%1 %2 %3").arg(ids::layer(d, l->uid)).arg(layerTypeName(l->type), l->name.left(64));
        for (auto i = flags.begin(); i != flags.end(); ++i)
            rows << i.key() + "=" + QString::number(l->*i.value());
        auto show = [&](QString path, const auto &effect) {
            rows << path + "=" + QString::number(int(effect.type));
            for (auto i = effect.params.begin(); i != effect.params.end(); ++i) {
                auto v = QJsonDocument(QJsonArray { QJsonValue::fromVariant(i.value()) })
                             .toJson(QJsonDocument::Compact);
                rows << path + "." + i.key() + "=" + QString::fromUtf8(v.mid(1, v.size() - 2));
            }
        };
        if (l->type == LayerType::Generator)
            show("gen", l->generator);
        for (int i = 0; i < l->effects.size(); i++)
            show("fx." + QString::number(i), l->effects[i]);
    } else if (op == "strokes" && l && l->isDrawingLayer()) {
        auto *cel = l->findDrawing(a.value(2, l->exposure.value(d.currentFrame())));
        if (!cel)
            return bad("no drawing there");
        for (auto &stroke : cel->layer(d.currentArtLayer()).strokes)
            rows << QString("%1 %2pt w%3")
                        .arg(ids::of(d, stroke.uid))
                        .arg(stroke.points.size())
                        .arg(stroke.width);
    } else
        return bad("no such thing to get: " + what.left(40) + ". The wp_get description lists them");
    return page(rows, offset);
}

std::optional<Reply> control(AppContext c, const QString &script)
{
    const auto line = script.trimmed();
    if (line.contains('\n'))
        return { };
    if (line.size() > 65536)
        return bad("a line has 65536 letters at most");
    const auto a = line.simplified().split(' ');
    auto op = a.first(), id = a.value(1);
    auto &d = *c.doc;
    auto *l = d.currentLayer();
    bool valid;
    int n = id.toInt(&valid);
    auto label = QObject::tr("MCP edit");
    if (isPageOperation(op))
        return pageOperation(c, line);
    if (op == "workspace") {
        auto *w = qobject_cast<MainWindow *>(c.window);
        if (!w || !w->pages())
            return bad("this needs the window of the program");
        QStringList names;
        for (const PageDef &p : w->pages()->pages())
            names << p.id;
        const QString name = line.section(' ', 1).trimmed();
        if (name == "reset")
            w->resetPage();
        else if (name == "save")
            w->savePageLayout();
        else {
            const PageDef *found = nullptr;
            for (const PageDef &p : w->pages()->pages())
                if (p.id.compare(name, Qt::CaseInsensitive) == 0 || p.title.compare(name, Qt::CaseInsensitive) == 0)
                    found = &p;
            if (!found)
                return bad("workspace " + names.join('|') + "|save|reset. It is " + w->pages()->currentPage() + " now");
            w->switchPage(found->id);
        }
        return ok(w->pages()->currentPage());
    }
    if (isCameraOperation(line))
        return cameraOperation(c, line, d.currentFrame());
    if (op == "run" && a.size() == 2) {
        // Agreements and who has access are for the person at the computer.
        if (id.startsWith("training.") || id == "window.mcp")
            return bad("only the person may do this, in the window");
        QStringList known;
        for (const auto &cmd : CommandRegistry::commands()) {
            known << cmd.id;
            if (cmd.id != id)
                continue;
            if (!cmd.run || !c.window)
                return bad("run " + id + " needs the window of the program");
            if (cmd.enabled && !cmd.enabled(c))
                return bad(id + " is greyed out now: it needs another kind of layer or project, or a selection");
            return confirm(c, line, [c, cmd] {
                if (!cmd.enabled || cmd.enabled(c))
                    cmd.run(c);
            });
        }
        return bad("no command " + id + like(near(id, known)) + " (wp_help cmds lists all)");
    }
    if (op == "view" && c.canvas) {
        if (id == "fit" && a.size() == 2)
            c.canvas->resetView();
        else {
            bool okX, okY;
            double x = a.value(2).toDouble(&okX), y = a.value(3).toDouble(&okY);
            const Reply form = bad("view fit | pan DX DY | zoom 0..100 | rotate -360..360 | mirror 0|1");
            if (!okX || !std::isfinite(x))
                return form;
            if (id == "pan" && a.size() == 4 && okY && std::abs(x) <= 100000
                && std::abs(y) <= 100000)
                c.canvas->panBy({ x, y });
            else if (id == "zoom" && a.size() == 3 && x > 0 && x <= 100)
                c.canvas->setZoom(x);
            else if (id == "rotate" && a.size() == 3 && std::abs(x) <= 360)
                c.canvas->setRotation(x);
            else if (id == "mirror" && a.size() == 3 && (x == 0 || x == 1))
                c.canvas->setMirrored(x == 1);
            else
                return form;
        }
        return ok();
    }
    if (op == "onion" && a.size() == 4) {
        bool okNext, okAlpha;
        int next = a[2].toInt(&okNext);
        double opacity = a[3].toDouble(&okAlpha);
        if (!valid || !okNext || !okAlpha || n < 0 || n > 20 || next < 0 || next > 20
            || !(opacity >= 0 && opacity <= 1))
            return bad("onion PREVIOUS NEXT OPACITY: 0..20 0..20 0..1");
        auto o = d.onionSkin();
        o.previous = n;
        o.next = next;
        o.enabled = n + next > 0;
        o.opacity = opacity;
        d.setOnionSkin(o);
        return ok();
    }
    if (op == "panel" && a.size() == 2) {
        if (auto *w = qobject_cast<MainWindow *>(c.window))
            for (auto &p : PanelRegistry::panels())
                if (p.id == id) {
                    w->showPanel(id);
                    return ok();
                }
        QStringList known;
        for (auto &p : PanelRegistry::panels())
            known << p.id;
        return bad("no panel " + id + like(near(id, known)) + " (wp_help panels)");
    }
    if (op == "undo" || op == "redo") {
        auto *stack = d.undoStack();
        if (a.size() != 1)
            return bad(op + " stands alone: one step a line");
        if (!(op == "undo" ? stack->canUndo() : stack->canRedo()))
            return bad("there is nothing to " + op);
        if (op == "undo")
            stack->undo();
        else
            stack->redo();
        return ok();
    }
    // A camera instruction over frames (timeline and timesheet): note FROM TO TEXT|-
    if (op == "note" && a.size() >= 4) {
        const int from = a.value(1).toInt(&valid);
        bool okTo = false;
        const int to = a.value(2).toInt(&okTo);
        QString text = a.mid(3).join(' ');
        if (!valid || !okTo || from < 1 || to < from || to > d.scene().frameCount || text.size() > 80)
            return bad("note FROM TO TEXT|-");
        if (text == "-")
            text.clear();
        timesheet::setNote(&d, timesheet::NoteColumn::Camera, from - 1, to - 1, text);
        return ok();
    }
    // The cut's length stays as it is, whatever is done.
    if (op == "scene" && a.size() == 2 && (id == "lock" || id == "unlock")) {
        CutInfo cut = d.scene().cut;
        cut.lengthLocked = id == "lock";
        d.setCutInfo(cut);
        return ok();
    }
    if (op == "scene" && a.size() == 5) {
        int h = a[2].toInt(), len = a[4].toInt();
        double fps = a[3].toDouble();
        if (n < 16 || n > 8192 || h < 16 || h > 8192 || !(fps >= 1 && fps <= 120)
            || len < d.scene().frameCount || len > 24000)
            return bad(QStringLiteral("scene W H FPS FRAMES: 16..8192, fps 1..120, frames %1..24000 (never fewer)").arg(d.scene().frameCount));
        d.setSceneSettings(n, h, fps, len, d.scene().backgroundColor);
        return ok();
    }
    if (op == "tool" && a.size() == 2 && c.tools && c.tools->tool(id)) {
        c.tools->setCurrentTool(id);
        return ok();
    }
    if (op == "br" && a.size() == 2 && BrushLibrary::instance()->preset(id))
        return confirm(
            c, line, [id] { BrushLibrary::instance()->setCurrentPresetId("brush", id); });
    if (op == "pen" || op == "tablet")
        return gesture(c, a);
    if (op == "cancel" && a.size() == 1 && c.tools && c.tools->currentTool()) {
        c.tools->currentTool()->cancel();
        return ok();
    }
    if (op == "hold" && a.size() == 2) {
        if (!d.canEditCurrentLayer() || !d.currentDrawing() || n <= d.currentFrame() + 1
            || n > d.scene().frameCount || !l->fileSource.isEmpty()
            || l->playback.mode != CelPlayback::Mode::Normal)
            return bad(QStringLiteral("hold END: keeps this frame's drawing until a later frame, %1..%2")
                    .arg(d.currentFrame() + 2).arg(d.scene().frameCount));
        for (int i = d.currentFrame() + 1; i < n; ++i)
            if (!l->exposure.value(i).isEmpty())
                return bad(QStringLiteral("F%1 has a drawing of its own: hold %1 at most").arg(i + 1));
        d.exposeDrawing(l->uid, d.currentFrame() + 1, n - 1, d.currentDrawing()->name);
        return ok();
    }
    if (op == "art" && a.size() == 2) {
        const int level = artLevel(id);
        if (level < 0)
            return bad("art line|colour|over|under");
        d.setCurrentArtLayer(ArtLayer(level));
        return ok();
    }
    if (op == "fr" && a.size() == 2 && n >= 1 && n <= d.scene().frameCount) {
        d.setCurrentFrame(n - 1);
        return ok();
    }
    if (op == "ly" && a.size() == 2) {
        const Uid uid = ids::find(d, id);
        if (!uid || !d.layer(uid) || d.layer(uid) == d.rootLayer())
            return bad("no layer " + id + ". wp_get layers lists them");
        d.setCurrentLayer(uid);
        return ok();
    }
    if (op == "add" && a.size() >= 3) {
        const QStringList types = { "drawing", "peg", "group", "adjustment", "generator" };
        int type = types.indexOf(id);
        auto name = a.mid(2).join(' ');
        if (type < 0 || name.size() > 128)
            return bad("add drawing|peg|group|adjustment|generator NAME");
        auto *layer = d.addLayer(LayerType(type), name, d.rootLayer()->uid, 0);
        if (!layer)
            return bad("the layer could not be made");
        d.setCurrentLayer(layer->uid);
        return ok(ids::layer(d, layer->uid));
    }
    if (!QStringList { "mv", "del", "dup", "xf", "key", "cam", "fx+", "gen", "set" }.contains(op))
        return { };
    auto value = a.mid(2).join(' ');
    if (op == "set"
        && (id.startsWith("pref.") || id.startsWith("tool.") || id.startsWith("brush.")
            || id.startsWith("view.")))
        return changeSettings(c, id, value);
    if (op != "cam"
        && (!l || l == d.rootLayer()
            || (l->isEffectivelyLocked()
                && !(op == "set" && id == "layer.locked" && value == "0" && l->locked
                    && (!l->parent || !l->parent->isEffectivelyLocked())))))
        return bad(l && l != d.rootLayer() ? "the layer is locked. lay . -lock unlocks it" : "choose a layer first: ly ID");
    if (op == "key" || op == "cam") {
        int ch = channels.indexOf(a.value(2));
        double v = a.value(3).toDouble(&valid);
        const QString how = a.value(4, "smooth");
        // bounce and elastic: how the value arrives from the key before.
        const int shape = QStringList { "bounce", "elastic" }.indexOf(how);
        int interp = shape >= 0 ? 0 : QStringList { "smooth", "linear", "hold" }.indexOf(how);
        if (ch < 0 || n < 1 || n > d.scene().frameCount || !valid || !std::isfinite(v)
            || std::abs(v) > 100000 || interp < 0 || a.size() > 5
            || (ch == 9 && (v < 0 || v > 100)))
            return bad(op + " FRAME " + channels.join('|') + " VALUE [smooth|linear|hold|bounce|elastic]; FRAME 1.."
                + QString::number(d.scene().frameCount) + ", opacity 0..100");
        auto change = [=](LayerTransform &t) {
            auto &track = t.channel(Channel(ch));
            track.setKey(n - 1, v);
            track.setInterpolation(n - 1, Interpolation(interp));
            const int before = shape >= 0 ? track.previousKeyFrame(n - 1) : -1;
            if (before >= 0)
                for (const Keyframe &k :
                    ease::keys(*track.key(before), *track.key(n - 1), ease::Shape(shape)))
                    track.setKey(k);
        };
        if (op == "cam")
            d.modifyCamera(label, change);
        else
            d.modifyTransform(l->uid, label, change);
        return ok();
    }
    if (op == "fx+" && a.size() == 2 && valid
        && LayerEffect::allTypes().contains(LayerEffect::Type(n))) {
        int index = l->effects.size();
        d.modifyLayer(l->uid, label,
            [=](Layer &layer) { layer.effects << LayerEffect::create(LayerEffect::Type(n)); });
        return ok(QString::number(index));
    }
    if (op == "gen" && a.size() == 2 && valid && l->type == LayerType::Generator
        && GeneratorSettings::allTypes().contains(GeneratorSettings::Type(n))) {
        d.modifyLayer(l->uid, label, [=](Layer &layer) {
            layer.generator = GeneratorSettings::create(GeneratorSettings::Type(n));
        });
        return ok();
    }
    if (op == "set" && !value.isEmpty()) {
        auto path = id.split('.');
        if (id == "layer.name" && value.size() <= 128)
            d.modifyLayer(l->uid, label, [=](Layer &layer) { layer.name = value; });
        else if (path.size() == 2 && path.first() == "layer" && flags.contains(path.last())
            && (value == "0" || value == "1"))
            d.modifyLayer(l->uid, label,
                [=](Layer &layer) { layer.*flags.value(path.last()) = value == "1"; });
        else if (path.size() == 2 && path.first() == "gen" && l->type == LayerType::Generator) {
            auto gen = l->generator;
            if (!assign(gen, path.last(), value, d))
                return bad("no such generator parameter or value. wp_get layer lists them");
            d.modifyLayer(l->uid, label, [=](Layer &layer) { layer.generator = gen; });
        } else if (path.size() == 3 && path.first() == "fx") {
            int i = path[1].toInt(&valid);
            if (!valid || i < 0 || i >= l->effects.size())
                return bad(QStringLiteral("the layer has %1 effects, numbered from 0").arg(l->effects.size()));
            auto fx = l->effects[i];
            if (path.last() == "enabled" && (value == "0" || value == "1"))
                fx.enabled = value == "1";
            else if (!assign(fx, path.last(), value, d))
                return bad("no such parameter or value. wp_help fx " + QString::number(int(fx.type)) + " lists them");
            d.modifyLayer(l->uid, label, [=](Layer &layer) { layer.effects[i] = fx; });
        } else
            return bad("set layer.name TEXT | layer." + QStringList(flags.keys()).join('|') + " 0|1 | gen.KEY | fx.N.KEY VALUE");
        return ok();
    }
    if (op != "mv" && op != "xf" && op != "dup" && op != "del")
        return bad("wp_help settings shows the form of " + op);
    if (!d.canEditCurrentLayer() || !d.currentDrawing() || d.currentSubLayer()
        || l->exposure.count(d.currentDrawing()->name) > 1)
        return bad(op + " needs an editable drawing that is held only once; move|cp|rm IDS work anywhere");
    auto cel = *d.currentDrawing();
    auto &art = cel.layer(d.currentArtLayer());
    auto *stroke = art.findStroke(ids::find(d, id));
    if (!stroke || a.size() != (op == "mv" ? 4 : op == "xf" ? 8 : 2))
        return bad("mv ID DX DY, xf ID a b c d tx ty, dup ID, del ID: ID is a stroke of this drawing (wp_get objs)");
    QString extra;
    if (op == "del")
        art.strokes.removeAt(stroke - art.strokes.data());
    else if (op == "dup") {
        auto copy = *stroke;
        copy.uid = newUid();
        extra = ids::of(d, copy.uid);
        art.strokes.append(copy);
    } else {
        QVector<double> p;
        for (auto &token : a.mid(2)) {
            double x = token.toDouble(&valid);
            if (!valid || !std::isfinite(x) || std::abs(x) > 100000)
                return bad("\"" + token.left(20) + "\" is not a number");
            p.append(x);
        }
        const auto transform = op == "mv" ? QTransform::fromTranslate(p[0], p[1])
                                          : QTransform(p[0], p[1], p[2], p[3], p[4], p[5]);
        for (auto &pt : stroke->points) {
            pt.pos = transform.map(pt.pos);
            if (std::abs(pt.pos.x()) > 1000000 || std::abs(pt.pos.y()) > 1000000)
                return bad("that moves points too far off the page");
        }
    }
    d.setDrawing(l->uid, cel, label);
    return ok(extra);
}
} // namespace wp::agent
