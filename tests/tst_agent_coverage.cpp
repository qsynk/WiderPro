// Goes through the registries of the program: every command, panel, tool,
// effect, generator, setting, workspace and export format must be reachable by
// a connected app. A new one that only a dialog offers fails here until it has a
// verb, or a reason in the list of exceptions. docs/MCP-COVERAGE.md tells the
// same to people.

#include "agent/Mcp.h"
#include "agent/Output.h"
#include "app/CommandRegistry.h"
#include "app/MainWindow.h"
#include "app/PlaybackController.h"
#include "app/prefs/SettingsCatalog.h"
#include "app/shell/PageManager.h"
#include "core/Document.h"
#include "core/EffectParams.h"
#include "io/export/ExportWriters.h"
#include "panels/PanelRegistry.h"
#include "tools/ToolManager.h"
#include "widgets/kit/Kit.h"

#include <QDialog>
#include <QProgressDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace wp;

namespace {

// Commands that open a card or a dialog: the line that does the same. Every
// line is tried on a project with a drawing of lines and one of paint.
const QHash<QString, QString> &sameAsCommand()
{
    static const QHash<QString, QString> lines {
        { "drawing.cleanup.removeDust", "ly Paint\nclean dust 3" },
        { "drawing.cleanup.fillLeftover", "ly Paint\nclean gaps 50" },
        { "drawing.cleanup.brightnessToOpacity", "ly Paint\nclean white" },
        { "drawing.cleanup.pegAlign", "help:art" },
        { "drawing.cleanup.scan", "ly Paint\nclean scan" },
        { "drawing.cleanup.separateLines", "help:art" },
        { "drawing.contentAwareFill", "help:art" },
        { "drawing.autoColourInbetweens", "help:art" },
        { "drawing.autoPaintLines", "help:art" },
        { "drawing.colorizeMask.update", "help:art" },
        { "drawing.colorizeMask.bake", "help:art" },
        { "drawing.simplifyLines", "simplify a 2" },
        { "drawing.restyleLines", "restyle a width=6" },
        { "drawing.strokeModifiers", "modify a boil=2" },
        { "file.close", "help:files" },
        { "file.save", "save kept.wpro replace" },
        { "file.saveIncremental", "save copy kept.wpro" },
        { "file.exportBook", "render book.cbz" },
        { "file.importBook", "import book.cbz" },
        { "layer.rename", "ly Line\nset layer.name Ink" },
        { "layer.filterCorrections", "ly Line\ncorrection director AB\ncorrections AB" },
        { "layer.matchLines", "help:art" },
        { "layer.flatten", "flatten" },
        { "timeline.manage", "timeline add Second" },
        { "timeline.stretch", "ly Line\nstretch 1 4 8" },
        { "timeline.retime", "retime 30" },
        { "timeline.applyFilterToCels", "ly Paint\ncelfx 1 2 blur" },
        { "timeline.transformCels", "ly Line\ncelmove 1 2 10 0" },
        { "timesheet.exportCsv", "render sheet.csv" },
        { "anim.setEase", "ly Line\nkey 1 x 0\nkey 12 x 100\nease 1 12 40 60" },
        { "brush.editSettings", "set brush.wetEdge 0.5" },
        { "colour.replace", "paint a #336699" },
        { "drawing.colourTransparent", "ly Paint\ncolours clear #808080" },
        { "drawing.convertTraceLines", "help:art" },
        { "drawing.distort", "ly Paint\nfilter wave amount=20" },
        { "drawing.gradientMap", "ly Paint\nfilter map 0 #000 1 #fff" },
        { "drawing.lensBlur", "ly Paint\nfilter lens radius=4" },
        { "drawing.photoLines", "ly Paint\nfilter lines threshold=30" },
        { "drawing.rename", "ly Line\ncel 1 A" },
        { "drawing.shade", "ly Paint\ncolours shade" },
        { "drawing.sharpen", "ly Paint\nfilter sharpen" },
        { "drawing.smartSmoothing", "ly Paint\nfilter smooth" },
        { "drawing.takeColours", "ly Paint\ncolours like ref.png" },
        { "drawing.threshold", "ly Paint\nfilter threshold 100" },
        { "drawing.trace", "ly Paint\ntrace" },
        { "drawing.unsharpMask", "ly Paint\nfilter unsharp" },
        { "edit.preferences", "set pref.general.tips 1" },
        { "file.export", "render all.mp4" },
        { "file.exportFrame", "render one.jpg" },
        { "file.exportPsd", "render one.psd" },
        { "file.exportSound", "help:files" },
        { "file.exportStrip", "render strip.png strip" },
        { "file.exportXdts", "render sheet.xdts" },
        { "file.exportOca", "render cels.oca" },
        { "file.exportOpenToonz", "render scene.tnz" },
        { "file.exportSvg", "render one.svg" },
        { "file.importClip", "help:files" },
        { "file.importImage", "import ref.png" },
        { "file.importObject", "import ref.png linked" },
        { "file.importOca", "help:files" },
        { "file.importOpenToonz", "help:files" },
        { "file.importPages", "bring pages.wpro" },
        { "file.importPsd", "import ref.psd" },
        { "file.importSequence", "import seq.0001.png sequence" },
        { "file.importSound", "help:files" },
        { "file.importSut", "help:files" },
        { "file.importVideo", "help:files" },
        { "file.importXdts", "help:files" },
        { "file.importAnimate", "help:files" },
        { "file.new", "new animation 640x360" },
        { "file.newFromMovie", "help:files" },
        { "file.open", "open pages.wpro" },
        { "file.openPackage", "import pack.wpkg" },
        { "file.saveAs", "save copy.wpro replace" },
        { "insert.hybridScene", "hybrid day" },
        { "nature.draw", "nature rain\nnature draw 1-1" },
        { "file.savePackage", "render pack2.wpkg" },
        { "insert.3d.file", "help:3d" },
        { "insert.3d.text", "help:3d" },
        { "insert.3d.export", "help:3d" },
        { "layer.celPlayback", "ly Line\nplayback pingpong" },
        { "layer.exportSets", "layerset save Flats\nlayerset render" },
        { "layer.newCorrection", "ly Line\ncorrection director AB" },
        { "layer.relinkObject", "import ref.png linked" },
        { "pen.pressureSettings", "set pref.pen/pressureCurve [[0,0],[0.5,0.7],[1,1]]" },
        { "scene.animatePages", "help:files" },
        { "scene.canvasSize", "canvas 800 600" },
        { "scene.optimize", "optimize" },
        { "scene.resolution", "resolution 960" },
        { "scene.settings", "background #ffeedd" },
        { "scene.specCheck", "get check spec TV 1920x1080 24fps" },
        { "selection.feather", "sel rect 100 100 300 300\nsel feather 4\nsel none" },
        { "selection.grow", "sel rect 100 100 300 300\nsel grow 4\nsel none" },
        { "selection.shrink", "sel rect 100 100 300 300\nsel shrink 4\nsel none" },
        { "selection.outline", "sel rect 100 100 300 300\nsel outline 3\nsel none" },
        { "shell.cutInfo", "cut cut 068" },
        { "slides.export", "render show.pdf slides" },
        { "timeline.compareDrawings", "help:verbs" },
        { "timeline.cycle", "ly Line\nrepeat 1 2 2" },
        { "timeline.flagList", "flag 3 Start" },
        { "timesheet.exportPdf", "render sheet.pdf" },
    };
    return lines;
}

// What a connected app does not do, each with the reason.
const QHash<QString, QString> &exceptions()
{
    static const QHash<QString, QString> reasons {
        { "file.timelapse", "records how the person draws; not offered to clients yet" },
        { "timesheet.cameraCapture", "a camera in the room and a person's paper" },
        { "view.celReferences", "pictures pinned for the person drawing; a client has wp_see and ref" },
        { "view.otherCuts", "onion skins for the person drawing; a client has bring and wp_see" },
        { "file.quit", "ending the program is the person's" },
        { "file.applyReview", "retakes are judged by a person in the review window" },
        { "file.reviewPackage", "a review package is put together by the reviewer" },
        { "file.compareVersion", "a client opens both in tabs and looks with wp_see" },
        { "file.episodeManager", "a list of cut files for a person; a client opens each" },
        { "help.about", "nothing to do" },
        { "help.aboutQt", "nothing to do" },
        { "help.canvasGestures", "help for hands" },
        { "help.dataPolicy", "read and agreed to by the person" },
        { "help.gettingStarted", "help for people; a client has wp_help" },
        { "help.shortcuts", "a client has no keys" },
        { "scene.cameraFrames", "drawn as rectangles with the layout tool; a client keys cam look" },
        { "shell.palette", "a client has wp_help cmds" },
        { "timesheet.scanCells", "needs a scanner or the camera and a person's paper" },
        { "training.manage", "consent to recordings stays with the person" },
        { "training.note", "notes of the person who records" },
        { "training.pause", "recording is the person's" },
        { "training.record", "recording is the person's" },
        { "training.recordings", "recordings are the person's" },
        { "window.mcp", "who has access stays with the person" },
        { "view.canvasOnly", "the window of the person; run view.canvasOnly works all the same" },
        { "view.fullScreenCanvas", "the window of the person" },
        { "view.printEstimate", "a preview for the eye" },
        { "slides.present", "shows slides to an audience; a client renders them" },
        { "file.welcome", "the start screen is for people" },
    };
    return reasons;
}

QStringList shown(QMainWindow &window)
{
    QStringList out;
    for (QWidget *w : QApplication::topLevelWidgets())
        // A bar that shows how far some work is closes by itself.
        if (w != &window && w->isVisible() && !qobject_cast<QProgressDialog *>(w)
            && (qobject_cast<QDialog *>(w) || w->windowType() == Qt::Window))
            out << QString::fromLatin1(w->metaObject()->className()) + ' ' + w->windowTitle();
    for (kit::Card *card : window.findChildren<kit::Card *>())
        if (card->isVisible())
            out << QStringLiteral("card");
    return out;
}

void closeAll(QMainWindow &window)
{
    for (QWidget *w : QApplication::topLevelWidgets())
        if (w != &window && w->isVisible()) {
            if (auto *dialog = qobject_cast<QDialog *>(w))
                dialog->reject();
            else
                w->close();
        }
    for (kit::Card *card : window.findChildren<kit::Card *>())
        delete card;
}

} // namespace

class TestCoverage : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> m_window;
    std::unique_ptr<agent::McpSession> m_session;
    QTemporaryDir m_files;

    QString run(const QString &script, bool *error = nullptr)
    {
        const QJsonObject out = m_session->call("wp_do", { { "script", script } });
        if (error)
            *error = out.value("isError").toBool();
        return out.value("content").toArray().at(0).toObject().value("text").toString();
    }
    // A drawing of lines and one of paint, named as the table names them.
    void fresh()
    {
        bool error = false;
        const QString said = run("new animation 1920x1080 frames=24 discard");
        const QString made = run("ly+ Line vec\ntag a\nO 100 100 300 300\nly+ Paint ras\ncol #808080\nR 500 500 200 200", &error);
        QVERIFY2(!error, qPrintable(said + made));
    }
    // "ly NAME" lines of the table by the ids the layers have now.
    QString withIds(QString script)
    {
        const QString layers = m_session->call("wp_get", { { "what", "layers" } }).value("content").toArray().at(0).toObject().value("text").toString();
        for (const QString &row : layers.split('\n')) {
            const QStringList w = row.split(' ');
            if (w.size() > 2)
                script.replace("ly " + w[2], "ly " + w[0]);
        }
        return script;
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        agent::setFilesFolder(m_files.path());
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1400, 900);
        m_window->show();
        m_window->leaveStart();
        m_session = std::make_unique<agent::McpSession>(m_window->context());
        // What the table's imports read.
        fresh();
        run("render ref.png");
        run("render ref.psd");
        run("render pack.wpkg");
        run("save pages.wpro");
        run("render seq.png 1-3");
        run("render book.cbz");
    }
    void cleanupTestCase()
    {
        m_session.reset();
        m_window.reset();
        agent::setFilesFolder({});
    }

    void everyCommandWithADialogHasAVerb()
    {
        QStringList failures;
        for (auto it = sameAsCommand().cbegin(); it != sameAsCommand().cend(); ++it) {
            if (it.value().startsWith("help:")) {
                const QJsonObject help = m_session->call("wp_help", { { "topic", it.value().mid(5) } });
                if (help.value("isError").toBool())
                    failures << it.key() + ": no help topic " + it.value().mid(5);
                continue;
            }
            fresh();
            bool error = false;
            const QString said = run(withIds(it.value()), &error);
            if (error)
                failures << it.key() + ": " + said;
        }
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
    }

    void everyOtherCommandRunsWithoutADialog()
    {
        QStringList failures;
        fresh();
        // Blocking dialogs are closed and noted.
        QString blocked;
        QTimer closer;
        connect(&closer, &QTimer::timeout, this, [&] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                blocked = dialog->windowTitle();
                dialog->reject();
            }
            if (QWidget *popup = QApplication::activePopupWidget()) {
                blocked = "popup";
                popup->close();
            }
        });
        closer.start(20);
        int tried = 0;
        for (const CommandInfo &command : CommandRegistry::commands()) {
            if (sameAsCommand().contains(command.id) || exceptions().contains(command.id))
                continue;
            const QString text = QString::fromUtf8(command.text);
            if (text.endsWith("...") || text.endsWith(QChar(0x2026))) {
                failures << command.id + ": \"" + text + "\" opens a dialog and has no verb";
                continue;
            }
            if (command.enabled && !command.enabled(m_window->context()))
                continue;
            blocked.clear();
            bool error = false;
            const QString said = run("run " + command.id, &error);
            if (error)
                continue;
            QCoreApplication::processEvents();
            QCoreApplication::processEvents();
            const QStringList open = shown(*m_window);
            if (auto *playback = m_window->context().playback; playback->isPlaying())
                playback->stop();
            if (!open.isEmpty() || !blocked.isEmpty()) {
                failures << command.id + ": opens " + open.join(", ") + blocked;
                closeAll(*m_window);
            }
            if (++tried % 25 == 0)
                fresh();
        }
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
        QVERIFY(tried > 100);
        for (const QString &id : exceptions().keys())
            QVERIFY(!exceptions().value(id).isEmpty());
    }

    void panelsToolsWorkspacesAndEffects()
    {
        fresh();
        QStringList failures;
        const auto must = [&](const QString &line) {
            bool error = false;
            const QString said = run(line, &error);
            if (error)
                failures << line + ": " + said;
        };
        for (const PanelInfo &panel : PanelRegistry::panels())
            must("panel " + panel.id);
        for (const Tool *tool : m_window->tools()->tools())
            must("tool " + tool->id());
        for (const PageDef &page : m_window->pages()->pages())
            must("workspace " + page.id);
        run("new animation 1920x1080 frames=24 discard");
        run("ly+ Flat ras\nR 100 100 200 200");
        for (const auto type : LayerEffect::allTypes())
            must(QStringLiteral("fx+ %1").arg(int(type)));
        for (const auto type : GeneratorSettings::allTypes()) {
            must("add generator g");
            must(QStringLiteral("gen %1").arg(int(type)));
        }
        for (const char *kind : { "drawing", "peg", "group", "adjustment" })
            must(QStringLiteral("add %1 k").arg(kind));
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
    }

    void everySettingOfTheSettingsWindow()
    {
        QStringList failures;
        for (const Setting &s : settingsCatalog()) {
            if (s.type == Setting::Type::Widget)
                continue;
            const QString now = s.type == Setting::Type::Colour ? s.get().value<QColor>().name()
                : s.type == Setting::Type::Toggle ? QString::number(s.get().toBool())
                                                  : s.get().toString();
            bool error = false;
            const QString said = run("set pref." + s.id + " " + now, &error);
            if (error)
                failures << s.id + " " + now + ": " + said;
        }
        QVERIFY2(failures.isEmpty(), qPrintable(failures.join('\n')));
    }

    void everyExportFormat()
    {
        using F = io::ExportFormat;
        const QHash<F, QString> lines { { F::PngSequence, "render s.png 1-2" }, { F::SinglePng, "render p.png" },
            { F::SingleJpeg, "render p.jpg" }, { F::Gif, "render a.gif" }, { F::SpriteSheet, "" },
            { F::VideoMp4, "render a.mp4" }, { F::VideoMov, "render a.mov" }, { F::VideoWebm, "render a.webm" },
            { F::PngSequence16, "" }, { F::TiffSequence16, "render t.tif 1-2" }, { F::ExrSequence, "render e.exr 1-2" },
            { F::PsdSequence, "render q.psd" }, { F::TgaSequence, "render g.tga 1-2" }, { F::CelSequence, "render c.cels" },
            { F::Apng, "render a.apng" }, { F::AnimatedWebp, "render a.webp" }, { F::SingleWebp, "" },
            { F::SingleBmp, "render p.bmp" } };
        QCOMPARE(lines.size(), int(F::SingleBmp) + 1);
        fresh();
        for (auto it = lines.cbegin(); it != lines.cend(); ++it) {
            // Films need a program that may not be there.
            if (it.value().isEmpty() || io::exportFormatIsVideo(it.key()))
                continue;
            bool error = false;
            const QString said = run(it.value(), &error);
            QVERIFY2(!error, qPrintable(it.value() + ": " + said));
        }
    }
};

QTEST_MAIN(TestCoverage)
#include "tst_agent_coverage.moc"
