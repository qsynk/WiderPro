#include "io/review/ReviewPackage.h"

#include "core/Document.h"
#include "io/package/ZipFile.h"
#include "io/xdts/Xdts.h"
#include "panels/timesheet/TimesheetPdf.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>

#include <algorithm>

namespace wp::io {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::io::Review", s);
}

constexpr int kMaxReviewBytes = 4 << 20;
constexpr int kMaxReviewItems = 5000;

bool writeBytes(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

QString cutId(const Scene &scene)
{
    if (!scene.cut.cut.trimmed().isEmpty())
        return scene.cut.cut.trimmed();
    return scene.name.trimmed().isEmpty() ? QStringLiteral("cut") : scene.name.trimmed();
}

QJsonObject cutJson(const CutInfo &c)
{
    return QJsonObject { { "title", c.title }, { "episode", c.episode }, { "part", c.part },
        { "scene", c.scene }, { "cut", c.cut }, { "artist", c.artist }, { "memo", c.memo } };
}

struct RetakeMark {
    QString layer;
    QString drawing;
    int round = 0;
    int frame = 0; // First frame exposing it
};

QVector<RetakeMark> collectRetakes(const Scene &scene)
{
    QVector<RetakeMark> out;
    for (const Layer *l : scene.drawingLayers()) {
        for (const QString &name : l->drawingNames()) {
            const Drawing *d = l->findDrawing(name);
            if (!d || !d->retake)
                continue;
            int frame = 0;
            for (int f = 0; f < l->exposure.size(); ++f)
                if (l->exposure[f] == name) {
                    frame = f;
                    break;
                }
            out.push_back({ l->name, name, d->retakeRound, frame });
        }
    }
    return out;
}

QString notesMarkdown(const Scene &scene, const QVector<RetakeMark> &retakes,
    const QVector<SpecViolation> &violations, bool specRan, const QString &specName)
{
    const CutInfo &c = scene.cut;
    QString s;
    s += QStringLiteral("# %1\n\n").arg(tr("Cut notes"));
    s += QStringLiteral("## %1\n\n").arg(tr("Cut information"));
    auto line = [&](const QString &k, const QString &v) {
        s += QStringLiteral("- %1: %2\n").arg(k, v.isEmpty() ? QStringLiteral("-") : v);
    };
    line(tr("Title"), c.title);
    line(tr("Episode"), c.episode);
    line(tr("Part"), c.part);
    line(tr("Scene"), c.scene);
    line(tr("Cut"), c.cut);
    line(tr("Artist"), c.artist);
    line(tr("Memo"), c.memo);
    line(tr("Length"),
        QStringLiteral("%1 (%2 frames, %3 fps)")
            .arg(secondsPlusFrames(scene.frameCount, scene.fps))
            .arg(scene.frameCount)
            .arg(scene.fps));
    line(tr("Canvas"), QStringLiteral("%1 x %2").arg(scene.width).arg(scene.height));

    s += QStringLiteral("\n## %1\n\n").arg(tr("Retakes"));
    if (retakes.isEmpty())
        s += tr("No drawings are marked for retake.\n");
    for (const RetakeMark &r : retakes)
        s += QStringLiteral("- %1 / %2 (frame %3%4)\n")
                 .arg(r.layer, r.drawing)
                 .arg(r.frame + 1)
                 .arg(r.round > 0 ? tr(", round %1").arg(r.round) : QString());

    s += QStringLiteral("\n## %1\n\n").arg(tr("Corrections and notes"));
    bool any = false;
    for (const Layer *l : scene.drawingLayers()) {
        for (const SubLayerDef &sd : l->subLayers) {
            if (sd.role != SubLayerDef::Role::Notes)
                continue;
            QStringList with;
            for (const QString &name : l->drawingNames()) {
                const Drawing *d = l->findDrawing(name);
                if (!d)
                    continue;
                const auto it = d->subArt.find(sd.uid);
                if (it != d->subArt.end() && !it->second.isEmpty())
                    with << name;
            }
            if (!with.isEmpty()) {
                any = true;
                s += QStringLiteral("- %1 / %2: %3 %4\n")
                         .arg(l->name, sd.name, tr("notes drawn on drawings"), with.join(QStringLiteral(", ")));
            }
        }
        for (auto it = l->cellNotes.constBegin(); it != l->cellNotes.constEnd(); ++it) {
            any = true;
            s += QStringLiteral("- %1, frame %2: %3\n").arg(l->name).arg(it.key() + 1).arg(it.value());
        }
    }
    for (auto it = scene.timesheet.memos.constBegin(); it != scene.timesheet.memos.constEnd(); ++it) {
        any = true;
        s += QStringLiteral("- %1, frame %2: %3\n").arg(tr("Memo")).arg(it.key() + 1).arg(it.value());
    }
    for (auto it = scene.timesheet.cameraNotes.constBegin(); it != scene.timesheet.cameraNotes.constEnd();
         ++it) {
        any = true;
        s += QStringLiteral("- %1, frame %2: %3\n").arg(tr("Camera")).arg(it.key() + 1).arg(it.value());
    }
    if (!any)
        s += tr("None.\n");

    if (specRan) {
        s += QStringLiteral("\n## %1\n\n").arg(tr("Spec check: %1").arg(specName));
        if (violations.isEmpty())
            s += tr("No violations.\n");
        for (const SpecViolation &v : violations)
            s += QStringLiteral("- [%1] %2\n")
                     .arg(v.severity == SpecSeverity::Error ? tr("error") : tr("warning"), v.message);
    }
    return s;
}

QJsonArray retakesJson(const QVector<RetakeMark> &retakes)
{
    QJsonArray a;
    for (const RetakeMark &r : retakes)
        a.append(QJsonObject { { "layer", r.layer }, { "drawing", r.drawing },
            { "frame", r.frame + 1 }, { "round", r.round }, { "note", QString() } });
    return a;
}

} // namespace

bool writeReviewPackage(const Scene &scene, const ReviewOptions &o, const ProgressFn &progress,
    ReviewResult *resultOut)
{
    ReviewResult res;
    auto done = [&](bool ok) {
        res.ok = ok;
        if (resultOut)
            *resultOut = res;
        return ok;
    };
    auto fail = [&](const QString &msg) {
        res.error = msg;
        return done(false);
    };
    if (o.path.trimmed().isEmpty())
        return fail(tr("Choose where to write the review package."));

    if (o.runSpecCheck) {
        res.violations = checkSpec(scene, o.spec);
        if (o.abortOnSpecErrors) {
            int errors = 0;
            for (const SpecViolation &v : res.violations)
                if (v.severity == SpecSeverity::Error)
                    ++errors;
            if (errors)
                return fail(tr("The cut breaks %1 rule(s) of the spec \"%2\". Fix them or turn off "
                               "\"stop on errors\".")
                                .arg(errors)
                                .arg(o.spec.name));
        }
    }

    const bool zip = o.path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive);
    QTemporaryDir staging;
    QString dir = o.path;
    if (zip) {
        if (!staging.isValid())
            return fail(tr("Could not create a temporary folder."));
        dir = staging.path();
    }
    if (!QDir().mkpath(dir))
        return fail(tr("Could not create the output folder."));
    // Never destroy a returned (reviewer-edited) review.json: keep it under a numbered name.
    if (!zip) {
        const QString existing = QDir(dir).filePath(QStringLiteral("review.json"));
        if (QFileInfo::exists(existing)) {
            QString backup;
            for (int i = 1; i < 10000; ++i) {
                backup = QDir(dir).filePath(QStringLiteral("review.previous-%1.json").arg(i));
                if (!QFileInfo::exists(backup))
                    break;
            }
            if (!QFile::rename(existing, backup))
                return fail(tr("Could not keep the existing review.json."));
        }
    }
    const QDir root(dir);

    const int frames = std::max(1, scene.frameCount);
    const int steps = frames + 4;
    int stepsDone = 0;
    auto report = [&](int n) {
        stepsDone = n;
        if (progress && !progress(n, steps)) {
            res.cancelled = true;
            return false;
        }
        return true;
    };

    // Line test.
    QString lineTestRef;
    if (o.lineTest != LineTestKind::None) {
        ExportSettings s;
        s.from = 0;
        s.to = frames - 1;
        s.scale = std::clamp(o.lineTestScale, 0.05, 4.0);
        const bool wantVideo = o.lineTest == LineTestKind::Mp4 && !findFfmpeg().isEmpty();
        if (wantVideo) {
            s.format = ExportFormat::VideoMp4;
            s.path = root.filePath(QStringLiteral("linetest.mp4"));
            lineTestRef = QStringLiteral("linetest.mp4");
        } else {
            s.format = ExportFormat::PngSequence;
            s.path = root.filePath(QStringLiteral("linetest/linetest.png"));
            lineTestRef = QStringLiteral("linetest/");
        }
        res.lineTestIsVideo = wantVideo;
        QString err;
        bool cancelled = false;
        const bool ok = exportScene(
            scene, s,
            [&](int d, int) { return report(d); }, &err, &cancelled);
        if (cancelled || res.cancelled) {
            res.cancelled = true;
            return done(false);
        }
        if (!ok)
            return fail(err);
    }
    stepsDone = frames;

    if (o.timesheetPdf) {
        QString err;
        if (!exportTimesheetPdf(scene, root.filePath(QStringLiteral("timesheet.pdf")), &err))
            return fail(err.isEmpty() ? tr("Could not write the timesheet PDF.") : err);
    }
    if (!report(stepsDone + 1)) {
        return done(false);
    }
    if (o.xdts && !writeBytes(root.filePath(QStringLiteral("timesheet.xdts")), xdts::write(scene)))
        return fail(tr("Could not write the XDTS file."));
    if (!report(stepsDone + 1))
        return done(false);

    const QVector<RetakeMark> retakes = collectRetakes(scene);
    if (!writeBytes(root.filePath(QStringLiteral("notes.md")),
            notesMarkdown(scene, retakes, res.violations, o.runSpecCheck, o.spec.name).toUtf8()))
        return fail(tr("Could not write the notes."));
    if (o.runSpecCheck) {
        QString rep;
        for (const SpecViolation &v : res.violations)
            rep += QStringLiteral("%1\t%2\t%3\n")
                       .arg(v.severity == SpecSeverity::Error ? QStringLiteral("error")
                                                              : QStringLiteral("warning"),
                           v.rule, v.message);
        if (rep.isEmpty())
            rep = QStringLiteral("OK\n");
        if (!writeBytes(root.filePath(QStringLiteral("spec-report.txt")), rep.toUtf8()))
            return fail(tr("Could not write the spec report."));
    }

    QJsonObject specJson;
    if (o.runSpecCheck) {
        int errors = 0, warnings = 0;
        for (const SpecViolation &v : res.violations)
            (v.severity == SpecSeverity::Error ? errors : warnings)++;
        specJson = QJsonObject { { "preset", o.spec.name }, { "errors", errors },
            { "warnings", warnings } };
    }
    const QJsonObject cutEntry {
        { "id", cutId(scene) },
        { "name", scene.name },
        { "status", QStringLiteral("pending") }, // pending | approved | retake
        { "comment", QString() },
        { "retakes", retakesJson(retakes) }, // Add {"layer","drawing"} or {"frame","note"} entries
    };
    QJsonObject review {
        { "format", "widerpro-review" },
        { "version", kReviewFormatVersion },
        { "app", "WiderPro" },
        { "generated", QDateTime::currentDateTimeUtc().toString(Qt::ISODate) },
        { "scene", scene.name },
        { "width", scene.width },
        { "height", scene.height },
        { "fps", scene.fps },
        { "frames", scene.frameCount },
        { "cut", cutJson(scene.cut) },
        { "lineTest", lineTestRef },
        { "instructions",
            "Set each cut's status to \"approved\" or \"retake\" and write a comment. To mark "
            "retakes, list {\"layer\", \"drawing\"} or {\"frame\" (1-based), \"note\"} entries "
            "in \"retakes\"." },
        { "cuts", QJsonArray { cutEntry } },
    };
    if (o.runSpecCheck)
        review.insert(QStringLiteral("specCheck"), specJson);
    if (!writeBytes(root.filePath(QStringLiteral("review.json")),
            QJsonDocument(review).toJson(QJsonDocument::Indented)))
        return fail(tr("Could not write review.json."));

    // File list (relative, sorted).
    QStringList files;
    QDirIterator it(dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        files << root.relativeFilePath(it.filePath());
    }
    std::sort(files.begin(), files.end());

    if (zip) {
        QSaveFile out(o.path);
        if (!out.open(QIODevice::WriteOnly))
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(o.path)));
        ZipWriter zw(&out);
        for (const QString &rel : files) {
            QFile f(root.filePath(rel));
            if (!f.open(QIODevice::ReadOnly) || f.size() >= (qint64(1) << 31))
                return fail(tr("Could not add %1 to the zip.").arg(rel));
            if (!zw.add(rel, f.readAll()))
                return fail(zw.error());
        }
        if (!zw.finish() || !out.commit())
            return fail(tr("Could not write %1").arg(QDir::toNativeSeparators(o.path)));
    }
    res.files = files;
    report(steps);
    return done(true);
}

// ---- Reading ------------------------------------------------------------------

ReviewFile parseReview(const QByteArray &json)
{
    ReviewFile r;
    if (json.size() > kMaxReviewBytes) {
        r.error = tr("The review file is too large.");
        return r;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (!doc.isObject()) {
        r.error = tr("review.json is not valid JSON.");
        return r;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String("widerpro-review")) {
        r.error = tr("This is not a WiderPro review file.");
        return r;
    }
    const QJsonArray cuts = root.value(QStringLiteral("cuts")).toArray();
    for (int i = 0; i < cuts.size() && i < kMaxReviewItems; ++i) {
        const QJsonObject c = cuts[i].toObject();
        ReviewCut cut;
        cut.id = c.value(QStringLiteral("id")).toString().left(200);
        cut.name = c.value(QStringLiteral("name")).toString().left(200);
        cut.status = c.value(QStringLiteral("status")).toString().trimmed().toLower();
        if (cut.status != QLatin1String("approved") && cut.status != QLatin1String("retake"))
            cut.status = QStringLiteral("pending");
        cut.comment = c.value(QStringLiteral("comment")).toString().left(4000);
        const QJsonArray rts = c.value(QStringLiteral("retakes")).toArray();
        for (int k = 0; k < rts.size() && k < kMaxReviewItems; ++k) {
            const QJsonObject o = rts[k].toObject();
            ReviewRetake rt;
            rt.layer = o.value(QStringLiteral("layer")).toString().left(200);
            rt.drawing = o.value(QStringLiteral("drawing")).toString().left(200);
            const int fr = o.value(QStringLiteral("frame")).toInt(0); // 1-based in the file
            rt.frame = fr > 0 && fr < 10000000 ? fr - 1 : -1;
            rt.note = o.value(QStringLiteral("note")).toString().left(2000);
            if ((!rt.layer.isEmpty() && !rt.drawing.isEmpty()) || rt.frame >= 0)
                cut.retakes.push_back(rt);
        }
        r.cuts.push_back(cut);
    }
    r.ok = true;
    return r;
}

ReviewFile loadReviewFile(const QString &path)
{
    ReviewFile bad;
    QFileInfo fi(path);
    if (fi.isDir()) {
        fi = QFileInfo(QDir(path).filePath(QStringLiteral("review.json")));
    } else if (path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            bad.error = tr("Could not open %1").arg(QDir::toNativeSeparators(path));
            return bad;
        }
        ZipReader zr;
        QByteArray data;
        QString err;
        if (!zr.open(&f, &err) || !zr.read(QStringLiteral("review.json"), &data, &err)) {
            bad.error = err.isEmpty() ? tr("The zip has no review.json.") : err;
            return bad;
        }
        return parseReview(data);
    }
    QFile f(fi.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly)) {
        bad.error = tr("Could not open %1").arg(QDir::toNativeSeparators(fi.absoluteFilePath()));
        return bad;
    }
    return parseReview(f.read(kMaxReviewBytes + 1));
}

ReviewApplyResult applyReview(Document *doc, const ReviewFile &review)
{
    ReviewApplyResult out;
    if (!doc || !review.ok || review.cuts.isEmpty())
        return out;
    const Scene &scene = doc->scene();
    const ReviewCut *cut = nullptr;
    for (const ReviewCut &c : review.cuts)
        if (!c.id.isEmpty() && (c.id == scene.cut.cut.trimmed() || c.id == scene.name.trimmed())) {
            cut = &c;
            break;
        }
    if (!cut && review.cuts.size() == 1)
        cut = &review.cuts.first();
    if (!cut || cut->status != QLatin1String("retake"))
        return out;

    // Gather what to mark first, so that an unchanged scene pushes no undo entry.
    struct Mark {
        Uid layer;
        QString drawing;
    };
    QVector<Mark> marks;
    auto addMark = [&](const Layer *l, const QString &name) {
        const Drawing *d = l->findDrawing(name);
        if (!d || d->retake)
            return;
        for (const Mark &m : marks)
            if (m.layer == l->uid && m.drawing == name)
                return;
        marks.push_back({ l->uid, name });
    };
    for (const ReviewRetake &r : cut->retakes) {
        if (r.frame >= 0 && (r.layer.isEmpty() || r.drawing.isEmpty())) {
            for (const Layer *l : scene.drawingLayers()) {
                if (l->draft)
                    continue;
                const QString n = l->drawingNameAt(r.frame);
                if (!n.isEmpty())
                    addMark(l, n);
            }
            continue;
        }
        const Layer *found = nullptr;
        for (const Layer *l : scene.drawingLayers())
            if (l->name == r.layer) {
                found = l;
                break;
            }
        if (!found || !found->findDrawing(r.drawing))
            out.unmatched << r.layer + QLatin1Char('/') + r.drawing;
        else
            addMark(found, r.drawing);
    }

    // The cut-level retake goes into the memo so it is visible even without drawing marks.
    CutInfo info = scene.cut;
    const QString comment = cut->comment.trimmed();
    const QString memoLine = comment.isEmpty() ? QStringLiteral("RETAKE")
                                               : QStringLiteral("RETAKE: ") + comment;
    bool memo = !info.memo.contains(memoLine);
    if (memo)
        info.memo = info.memo.isEmpty() ? memoLine : info.memo + QLatin1Char('\n') + memoLine;

    if (marks.isEmpty() && !memo)
        return out;
    doc->beginMacro(tr("Apply Review"));
    for (const Mark &m : marks)
        doc->setDrawingRetake(m.layer, m.drawing, true);
    if (memo)
        doc->setCutInfo(info);
    doc->endMacro();
    out.drawingsMarked = int(marks.size());
    out.memoChanged = memo;
    return out;
}

} // namespace wp::io
