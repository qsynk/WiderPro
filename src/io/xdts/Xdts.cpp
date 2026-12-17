#include "io/xdts/Xdts.h"

#include "core/Document.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <map>

namespace wp::xdts {

namespace {

const char kHeaderLine[] = "exchangeDigitalTimeSheet Save Data";
const QString kNull = QStringLiteral("SYMBOL_NULL_CELL");
const QString kHyphen = QStringLiteral("SYMBOL_HYPHEN");
constexpr int kMaxDuration = 100000;
constexpr qint64 kMaxCells = 5000000; // cel tracks x duration

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Xdts", s);
}

QJsonObject frameEntry(int frame, const QString &value)
{
    QJsonObject datum;
    datum[QStringLiteral("id")] = 0;
    datum[QStringLiteral("values")] = QJsonArray { value };
    QJsonObject f;
    f[QStringLiteral("frame")] = frame;
    f[QStringLiteral("data")] = QJsonArray { datum };
    return f;
}

QJsonObject track(int no, const QJsonArray &frames)
{
    QJsonObject t;
    t[QStringLiteral("trackNo")] = no;
    t[QStringLiteral("frames")] = frames;
    return t;
}

QJsonObject field(int id, const QJsonArray &tracks)
{
    QJsonObject f;
    f[QStringLiteral("fieldId")] = id;
    f[QStringLiteral("tracks")] = tracks;
    return f;
}

QString dialogueValue(const DialogueEntry &d)
{
    return d.speaker.isEmpty() ? d.text
                               : d.speaker + QStringLiteral("「") + d.text + QStringLiteral("」");
}

void splitDialogue(const QString &v, QString *speaker, QString *text)
{
    static const QRegularExpression re(QStringLiteral("^(.*?)「(.*)」$"),
        QRegularExpression::DotMatchesEverythingOption);
    const QRegularExpressionMatch m = re.match(v);
    if (m.hasMatch()) {
        *speaker = m.captured(1);
        *text = m.captured(2);
    } else {
        speaker->clear();
        *text = v;
    }
}

struct RawFrame {
    int frame;
    QString value;
};

// First value of every frame entry of a track, sorted by frame.
QVector<RawFrame> rawFrames(const QJsonObject &trackObj)
{
    QVector<RawFrame> out;
    for (const QJsonValue &fv : trackObj.value(QStringLiteral("frames")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const QJsonArray data = fo.value(QStringLiteral("data")).toArray();
        if (data.isEmpty())
            continue;
        const QJsonArray values = data.first().toObject().value(QStringLiteral("values")).toArray();
        if (values.isEmpty())
            continue;
        QString v;
        const QJsonValue first = values.first();
        v = first.isDouble() ? QString::number(first.toInt()) : first.toString();
        // Drop frames outside the supported range (also keeps maxFrame + 1 from overflowing).
        const double fr = fo.value(QStringLiteral("frame")).toDouble(-1);
        if (!(fr >= 0 && fr < kMaxDuration))
            continue;
        out.push_back({ int(fr), v });
    }
    std::stable_sort(out.begin(), out.end(),
        [](const RawFrame &a, const RawFrame &b) { return a.frame < b.frame; });
    return out;
}

} // namespace

QByteArray write(const Scene &scene)
{
    const QVector<Layer *> cols = scene.outputDrawingLayers();
    const int duration = scene.frameCount;

    QJsonArray celTracks;
    QJsonArray names;
    for (int i = 0; i < cols.size(); ++i) {
        const Layer *l = cols[i];
        QJsonArray frames;
        QString prev;
        for (int f = 0; f < duration; ++f) {
            const QString cur = f < l->exposure.size() ? l->exposure[f] : QString();
            if (f == 0 ? !cur.isEmpty() : cur != prev)
                frames.push_back(frameEntry(f, cur.isEmpty() ? kNull : cur));
            prev = cur;
        }
        celTracks.push_back(track(i, frames));
        names.push_back(l->name);
    }

    QJsonArray fields;
    fields.push_back(field(kFieldCell, celTracks));

    const Timesheet &ts = scene.timesheet;
    if (!ts.dialogue.isEmpty()) {
        QJsonArray frames;
        QVector<DialogueEntry> sorted = ts.dialogue;
        std::sort(sorted.begin(), sorted.end(),
            [](const DialogueEntry &a, const DialogueEntry &b) { return a.start < b.start; });
        for (int i = 0; i < sorted.size(); ++i) {
            const DialogueEntry &d = sorted[i];
            frames.push_back(frameEntry(d.start, dialogueValue(d)));
            const bool touchesNext = i + 1 < sorted.size() && sorted[i + 1].start <= d.end + 1;
            if (!touchesNext && d.end + 1 < duration)
                frames.push_back(frameEntry(d.end + 1, kNull));
        }
        fields.push_back(field(kFieldDialog, QJsonArray { track(0, frames) }));
    }
    if (!ts.cameraNotes.isEmpty()) {
        QJsonArray frames;
        for (auto it = ts.cameraNotes.cbegin(); it != ts.cameraNotes.cend(); ++it)
            frames.push_back(frameEntry(it.key(), it.value()));
        fields.push_back(field(kFieldCamera, QJsonArray { track(0, frames) }));
    }

    QJsonObject headerEntry;
    headerEntry[QStringLiteral("fieldId")] = kFieldCell;
    headerEntry[QStringLiteral("names")] = names;

    QJsonObject table;
    table[QStringLiteral("name")] = scene.cut.cut.isEmpty() ? QStringLiteral("Sheet 1") : scene.cut.cut;
    table[QStringLiteral("duration")] = duration;
    table[QStringLiteral("fields")] = fields;
    table[QStringLiteral("timeTableHeaders")] = QJsonArray { headerEntry };

    QJsonObject header;
    header[QStringLiteral("cut")] = scene.cut.cut;
    header[QStringLiteral("scene")] = scene.cut.scene;

    QJsonObject root;
    root[QStringLiteral("version")] = 5;
    root[QStringLiteral("header")] = header;
    root[QStringLiteral("timeTables")] = QJsonArray { table };

    QByteArray out(kHeaderLine);
    out += '\n';
    out += QJsonDocument(root).toJson(QJsonDocument::Indented);
    return out;
}

ImportResult read(Document *doc, const QByteArray &data)
{
    ImportResult res;
    const int brace = data.indexOf('{');
    if (brace < 0) {
        res.error = tr("This is not an XDTS timesheet.");
        return res;
    }
    QJsonParseError perr;
    const QJsonDocument jd = QJsonDocument::fromJson(data.mid(brace), &perr);
    if (!jd.isObject()) {
        res.error = tr("The timesheet could not be read: %1").arg(perr.errorString());
        return res;
    }
    const QJsonObject root = jd.object();
    const QJsonArray tables = root.value(QStringLiteral("timeTables")).toArray();
    if (tables.isEmpty()) {
        res.error = tr("The timesheet contains no time table.");
        return res;
    }
    const QJsonObject table = tables.first().toObject();

    // Track names from the header.
    QStringList names;
    for (const QJsonValue &hv : table.value(QStringLiteral("timeTableHeaders")).toArray()) {
        const QJsonObject h = hv.toObject();
        if (h.value(QStringLiteral("fieldId")).toInt() == kFieldCell) {
            for (const QJsonValue &n : h.value(QStringLiteral("names")).toArray())
                names << n.toString();
        }
    }

    struct CelTrack {
        QString name;
        QVector<QString> cells;
        QVector<RawFrame> raw;
    };
    QVector<CelTrack> cel;
    std::map<int, QVector<RawFrame>> dialogueTracks;
    QVector<RawFrame> camera;
    bool hasDialogue = false;
    bool hasCamera = false;

    int duration = std::max(1, table.value(QStringLiteral("duration")).toInt());
    int maxFrame = 0;
    for (const QJsonValue &fv : table.value(QStringLiteral("fields")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const int id = fo.value(QStringLiteral("fieldId")).toInt();
        for (const QJsonValue &tv : fo.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject to = tv.toObject();
            const int no = to.value(QStringLiteral("trackNo")).toInt();
            const QVector<RawFrame> raw = rawFrames(to);
            if (!raw.isEmpty())
                maxFrame = std::max(maxFrame, raw.last().frame);
            if (id == kFieldCell) {
                CelTrack t;
                t.name = no >= 0 && no < names.size() && !names[no].trimmed().isEmpty()
                    ? names[no].trimmed()
                    : QStringLiteral("Layer %1").arg(cel.size() + 1);
                // Tracks sharing a name must not be merged into one layer.
                const QString base = t.name;
                for (int n = 2;; ++n) {
                    bool clash = false;
                    for (const CelTrack &o : cel)
                        clash = clash || o.name == t.name;
                    if (!clash)
                        break;
                    t.name = QStringLiteral("%1 (%2)").arg(base).arg(n);
                }
                t.raw = raw; // Resolved below once the duration is known
                cel.push_back(t);
            } else if (id == kFieldDialog) {
                hasDialogue = true;
                if (dialogueTracks.find(no) == dialogueTracks.end())
                    dialogueTracks[no] = raw;
            } else if (id == kFieldCamera) {
                hasCamera = true;
                camera += raw;
            }
        }
    }
    duration = std::max(duration, maxFrame + 1);
    duration = std::min(duration, kMaxDuration);
    if (qint64(cel.size()) * duration > kMaxCells) {
        res.error = tr("The timesheet is too large to import.");
        return res;
    }

    for (int i = 0; i < cel.size(); ++i) {
        const QVector<RawFrame> raw = cel[i].raw;
        QVector<QString> cells(duration);
        QString cur;
        int next = 0;
        for (int f = 0; f < duration; ++f) {
            while (next < raw.size() && raw[next].frame <= f) {
                const QString &v = raw[next].value;
                if (v == kNull || v.isEmpty())
                    cur.clear();
                else if (v != kHyphen)
                    cur = v.trimmed();
                ++next;
            }
            cells[f] = cur;
        }
        cel[i].cells = cells;
    }

    // Dialogue entries.
    QVector<DialogueEntry> dialogue;
    if (hasDialogue && !dialogueTracks.empty()) {
        const QVector<RawFrame> &raw = dialogueTracks.begin()->second;
        for (int i = 0; i < raw.size(); ++i) {
            if (raw[i].value == kNull || raw[i].value == kHyphen || raw[i].value.isEmpty())
                continue;
            DialogueEntry d;
            d.uid = newUid();
            d.start = raw[i].frame;
            d.end = (i + 1 < raw.size() ? raw[i + 1].frame : duration) - 1;
            d.end = std::max(d.end, d.start);
            splitDialogue(raw[i].value, &d.speaker, &d.text);
            dialogue.push_back(d);
        }
    }
    QMap<int, QString> cameraNotes;
    for (const RawFrame &r : camera)
        if (r.value != kNull && r.value != kHyphen && !r.value.isEmpty())
            cameraNotes.insert(r.frame, r.value);

    // Apply as one undo step.
    doc->beginMacro(tr("Import XDTS"));
    const Scene &sc = doc->scene();
    if (duration > sc.frameCount)
        doc->setSceneSettings(sc.width, sc.height, sc.fps, duration, sc.backgroundColor);
    for (const CelTrack &t : cel) {
        Layer *l = nullptr;
        for (Layer *cand : doc->scene().drawingLayers())
            if (cand->name == t.name) {
                l = cand;
                break;
            }
        if (!l) {
            auto nl = std::make_unique<Layer>(LayerType::Drawing, t.name);
            Layer *root = doc->rootLayer();
            l = doc->insertLayer(std::move(nl), root->uid, int(root->children.size()),
                tr("Add Layer"));
        }
        if (!l || l->isEffectivelyLocked())
            continue;
        const Uid uid = l->uid;
        QStringList used;
        for (const QString &c : t.cells)
            if (!c.isEmpty() && !used.contains(c))
                used << c;
        for (const QString &n : used) {
            if (!doc->scene().findLayer(uid)->findDrawing(n)) {
                Drawing d;
                d.name = n;
                doc->setDrawing(uid, d, tr("New Drawing"));
            }
        }
        doc->setExposure(uid, t.cells, tr("Set Exposure"));
        ++res.layers;
    }
    if (hasDialogue || hasCamera) {
        doc->modifyTimesheet(tr("Import Timesheet"), [&](Timesheet &ts) {
            if (hasDialogue)
                ts.dialogue = dialogue;
            if (hasCamera)
                ts.cameraNotes = cameraNotes;
        });
    }
    const QJsonObject header = root.value(QStringLiteral("header")).toObject();
    if (!header.isEmpty()) {
        CutInfo ci = doc->scene().cut;
        const QString cut = header.value(QStringLiteral("cut")).toVariant().toString();
        const QString scene = header.value(QStringLiteral("scene")).toVariant().toString();
        if ((!cut.isEmpty() && cut != ci.cut) || (!scene.isEmpty() && scene != ci.scene)) {
            if (!cut.isEmpty())
                ci.cut = cut;
            if (!scene.isEmpty())
                ci.scene = scene;
            doc->setCutInfo(ci);
        }
    }
    doc->endMacro();
    res.ok = true;
    res.frames = duration;
    return res;
}

bool exportFile(const Scene &scene, const QString &path, QString *error)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(write(scene));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

ImportResult importFile(Document *doc, const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        ImportResult r;
        r.error = f.errorString();
        return r;
    }
    return read(doc, f.readAll());
}

} // namespace wp::xdts
