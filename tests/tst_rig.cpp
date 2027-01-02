#include "PerfSupport.h"
#include "TestSupport.h"
#include "agent/RigAgent.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Symbols.h"
#include "core/rig/Bend.h"
#include "core/rig/Rig.h"
#include "io/ProjectContainer.h"
#include "io/ProjectIO.h"
#include "panels/functions/FunctionCurvesPanel.h"
#include "panels/timeline/CelThumbs.h"
#include "render/Renderer.h"
#include "tools/ToolManager.h"
#include "tools/rig/RigTool.h"

#include <QJsonArray>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace wp;
namespace {
Rig arm()
{
    Rig r;
    r.joints.append(Joint { "Shoulder", { 44, -32 }, { 120, -32 } });
    r.joints.append(Joint { "Elbow", { 120, -32 }, { 196, -32 }, 0 });
    r.resetCache();
    return r;
}
void character(Document &doc)
{
    doc.setSceneSettings(560, 480, 24, 50, QColor("#fff3d9"));
    auto *l = doc.currentLayer();
    Drawing d;
    d.name = "1";
    auto &b = d.layer(ArtLayer::Colour).bitmap;
    b.origin = { -228, -204 };
    b.setImage(QImage(456, 416, QImage::Format_ARGB32_Premultiplied));
    b.edit().fill(Qt::transparent);
    QPainter p(&b.edit());
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(-b.origin);
    QColor ink("#222444"), skin("#ffb57b"), mint("#27c5aa"), rose("#f65156"), white("#fffbeb");
    auto line = [&](QPointF a, QPointF z, int w, QColor c) {
        p.setPen(QPen(ink, w + 7, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, z);
        p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, z);
    };
    auto dot = [&](int x, int y, int radius, QColor c) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPoint(x, y), radius, radius);
    };
    line({ -70, -142 }, { -128, -78 }, 31, ink);
    dot(-70, -142, 21, rose);
    for (int i : { -1, 1 }) {
        line({ i * 24., 49 }, { i * 36., 166 }, 26, ink);
        line({ i * 36., 166 }, { i * 55., 167 }, 24, rose);
    }
    line({ -38, -31 }, { -105, 42 }, 30, mint);
    dot(-105, 42, 14, skin);
    line({ 44, -32 }, { 193, -32 }, 31, mint);
    dot(197, -32, 19, ink);
    dot(197, -32, 15, skin);
    line({ 170, -45 }, { 170, -19 }, 5, white);
    p.setPen(QPen(ink, 5));
    p.setBrush(mint);
    p.drawRoundedRect(QRectF(-54, -49, 108, 122), 31, 31);
    p.setBrush(rose);
    p.drawRoundedRect(QRectF(-45, -57, 90, 29), 12, 12);
    dot(0, -109, 66, ink);
    dot(0, -99, 53, skin);
    dot(-27, -142, 28, ink);
    dot(15, -151, 30, ink);
    dot(46, -136, 14, ink);
    for (int i : { -1, 1 }) {
        dot(i * 20, -101, 5, ink);
        dot(i * 31, -87, 6, rose);
    }
    p.setPen(QPen(ink, 4));
    p.drawArc(QRectF(-10, -95, 20, 16), -175 * 16, 170 * 16);
    dot(0, 15, 23, ink);
    dot(0, 15, 19, white);
    dot(0, 15, 10, rose);
    p.end();
    doc.setDrawing(l->uid, d, "Character");
    doc.setExposure(l->uid, QVector<QString>(50, d.name), "Hold");
}
}
class TestRig : public QObject {
    Q_OBJECT
private slots:
    void pictures()
    {
        Document doc;
        character(doc);
        auto *l = doc.currentLayer();
        auto shot = [&](int f) { return Renderer::renderFrame(doc.scene(), f); };
        const auto rest = shot(12);
        Rig r = arm();
        r.joints << Joint { "Hair", { -70, -142 }, { -128, -78 } };
        doc.setRig(l->uid, r, "Rest");
        QCOMPARE(shot(12), rest);
        auto turned = r;
        turned.joints[2].swing = true;
        turned.joints[2].spring.wind = -60;
        QVERIFY(turned.pull(12, { { 132, -113 }, 1, 2, -1, 0, 12, 12 }));
        const auto target = turned.at(12).poses[1].b;
        QVERIFY(QLineF(rig::point(target), QPointF(132, -113)).length() < .001);
        doc.setRig(l->uid, turned, "Pull");
        auto posed = shot(12);
        QVERIFY(posed != rest);
        QCOMPARE(posed.pixelColor(412, 127), QColor("#ffb57b"));
        // Compare the painted area in a moving disc around the elbow. Both
        // ends of the disc cut the sleeve away from the shoulder and cuff.
        auto area = [](const QImage &image, QPointF elbow) {
            elbow += QPointF(280, 240);
            int covered = 0;
            const auto paper = image.pixelColor(0, 0);
            const auto box = QRectF(elbow - QPointF(30, 30), QSizeF(60, 60)).toAlignedRect();
            for (int y = box.top(); y <= box.bottom(); ++y)
                for (int x = box.left(); x <= box.right(); ++x) {
                    auto d = QPointF(x + .5, y + .5) - elbow;
                    if (QPointF::dotProduct(d, d) > 900)
                        continue;
                    auto c = image.pixelColor(x, y);
                    if (std::max(
                            { std::abs(c.red() - paper.red()), std::abs(c.green() - paper.green()),
                                std::abs(c.blue() - paper.blue()) })
                        > 20)
                        ++covered;
                }
            return covered;
        };
        const int straightArea = area(rest, r.joints[0].b);
        const int bentArea = area(posed, rig::point(l->rig->at(12).poses[0].b));
        QVERIFY(straightArea > 2000);
        QVERIFY(std::abs(bentArea - straightArea) < straightArea * .04);
        if (const auto dir = qEnvironmentVariable("WP_RIG_PICTURES"); !dir.isEmpty()) {
            QVERIFY(rest.save(dir + "/rest.png"));
            QVERIFY(posed.save(dir + "/pull.png"));
            QVERIFY(shot(6).save(dir + "/half.png"));
        }
        doc.undoStack()->undo();
        QCOMPARE(shot(12), rest);
        doc.undoStack()->redo();
        QCOMPARE(shot(12), posed);
        auto off = turned;
        off.enabled = false;
        doc.setRig(l->uid, off, "Off");
        QCOMPARE(shot(12), rest);
        doc.undoStack()->undo();
        QTemporaryDir dir;
        auto path = dir.filePath("rig.wpro");
        QString error;
        QVERIFY2(io::saveProject(doc.scene(), path, { }, &error), qPrintable(error));
        auto loaded = io::loadProject(path, nullptr, nullptr, &error);
        QVERIFY2(loaded, qPrintable(error));
        for (int f : { 21, 1, 9, 12, 0, 17, 1 })
            QCOMPARE(Renderer::renderFrame(*loaded, f), shot(f));
        auto json = io::sceneToJson(doc.scene());
        auto scene = json["scene"].toObject();
        auto layers = scene["layers"].toArray();
        auto layer = layers[0].toObject();
        layer["rig"] = QJsonObject { { "joints", QJsonArray { 123 } } };
        layers[0] = layer;
        scene["layers"] = layers;
        json["scene"] = scene;
        QVERIFY(!io::sceneFromJson(json, &error));
        QVERIFY(!error.isEmpty());
    }
    void vectorAndKeys()
    {
        Document doc;
        wptest::useVectorArt(doc);
        auto *l = doc.currentLayer();
        Drawing d;
        d.name = "1";
        VectorStroke s;
        s.uid = newUid();
        s.color = freeColor(Qt::black);
        s.width = 16;
        s.points = { { { 44, -32 } }, { { 196, -32 } } };
        d.layer(ArtLayer::Line).strokes << s;
        doc.setDrawing(l->uid, d, "Line");
        doc.setExposure(l->uid, QVector<QString>(48, d.name), "Hold");
        Rig r = arm();
        r.joints[1].key(10, 80);
        doc.setRig(l->uid, r, "Bend");
        auto posed = rig::bend(*l, d, 10);
        QVERIFY(posed);
        const auto &out = posed->layer(ArtLayer::Line).strokes[0];
        QCOMPARE(out.width, s.width);
        QVERIFY(out.points.size() > 10);
        QVERIFY(out.points.last().pos.y() > 30);
        QCOMPARE(s.points.last().pos, QPointF(196, -32));
        QVERIFY(rig::hasKey(*l, 10));
        AppContext ctx;
        ctx.doc = &doc;
        FunctionCurvesPanel curves(ctx);
        const int channel = FunctionCurvesPanel::kRigBase + 1;
        QVERIFY(curves.listedChannels().contains(channel));
        curves.selectKey({ channel, 10 });
        QCOMPARE(curves.moveKeys(3, 5), 3);
        QCOMPARE(l->rig->joints[1].angle(13), 85.);
        doc.undoStack()->undo();
        QCOMPARE(l->rig->joints[1].angle(10), 80.);
        rig::moveKeys(doc, *l, 10, 13);
        QVERIFY(rig::hasKey(*l, 13));
        doc.removeKeyframes(l->uid, 13);
        QVERIFY(!rig::hasKey(*l, 13));
        doc.undoStack()->undo();
        QVERIFY(rig::hasKey(*l, 13));
    }
    void cutoutAndPoses()
    {
        Document doc;
        auto *folder = doc.addLayer(LayerType::Group, "Body");
        auto *child = doc.addLayer(LayerType::Drawing, "Hand", folder->uid);
        auto *other = doc.addLayer(LayerType::Drawing, "Arm", folder->uid);
        Rig r = arm();
        r.poses["Straight"] = r.angles(0);
        r.joints[1].key(9, 90);
        r.poses["Up"] = r.angles(9);
        r.apply(12, r.poses["Straight"], r.poses["Up"], .5, true);
        QCOMPARE(r.joints[1].angle(12), -45.);
        auto &z = r.joints[1].keys.channel(Channel::PosZ);
        z.setKey(0, -1);
        z.setKey(9, 1);
        r.paint << PaintWeight { { 70, -32 }, 25, 0 };
        doc.setRig(folder->uid, r, "Bend");
        doc.attachJoint(child->uid, 1);
        doc.attachJoint(other->uid, 0);
        QVERIFY(QLineF(child->worldTransform(9).map(QPointF(196, -32)), QPointF(120, 44)).length()
            < .001);
        auto first = [&](int f) {
            return folder->children.at(size_t(rig::order(*folder, f).first())).get();
        };
        QCOMPARE(first(0), other);
        QCOMPARE(first(9), child);
        doc.undoStack()->undo();
        QCOMPARE(other->rigidJoint, -1);
        const auto packed = rig::toJson(r);
        auto copy = rig::fromJson(packed);
        QVERIFY(copy && copy->valid());
        QCOMPARE(rig::toJson(*copy), packed);
        auto damaged = packed;
        damaged["pins"] = "broken";
        QVERIFY(!rig::fromJson(damaged)->valid());
    }
    void riggedThumbnails()
    {
        Document doc;
        character(doc);
        auto *l = doc.currentLayer();
        Rig r = arm();
        r.joints[1].key(12, -80);
        doc.setRig(l->uid, r, "Bend");
        CelThumbs thumbs(&doc);
        auto image = [&](int f) { return thumbs.get(l, "1", QSize(90, 80), f).toImage(); };
        QTRY_VERIFY_WITH_TIMEOUT(!image(0).isNull(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!image(12).isNull(), 5000);
        QVERIFY(image(0) != image(12));
        const auto bent = image(12);
        doc.undoStack()->undo();
        QTRY_VERIFY_WITH_TIMEOUT(!image(12).isNull(), 5000);
        QVERIFY(bent != image(12));
    }
    void cacheAndSymbols()
    {
        Document doc;
        character(doc);
        auto *l = doc.currentLayer();
        Rig r = arm();
        r.joints[1].key(9, -70);
        doc.setRig(l->uid, r, "Key");
        CanvasView::setCacheVerification(true);
        auto guard = qScopeGuard([] { CanvasView::setCacheVerification(false); });
        int before = CanvasView::cacheMismatches();
        CanvasView canvas(&doc);
        canvas.resize(640, 530);
        auto check = [&]() {
            for (int f : { 0, 9, 2, 9, 0 }) {
                doc.setCurrentFrame(f);
                (void)canvas.grab();
            }
        };
        check();
        QString error;
        auto *instance = symbols::make(doc, { l->uid }, "Wave", &error);
        QVERIFY2(instance, qPrintable(error));
        QVERIFY(!symbols::isStill(doc.scene(), instance->instance));
        QVERIFY(Renderer::renderFrame(doc.scene(), 0) != Renderer::renderFrame(doc.scene(), 9));
        check();
        QCOMPARE(CanvasView::cacheMismatches(), before);
        auto package = symbols::package(doc.scene(), instance->instance.symbol);
        QVERIFY(package);
        QTemporaryDir dir;
        const auto path = dir.filePath("Wave.wpsym");
        QVERIFY2(io::saveScene(*package, path, &error), qPrintable(error));
        auto read = io::loadScene(path);
        QVERIFY(read);
        Document other;
        other.setSceneSettings(560, 480, 24, 50, QColor("#fff3d9"));
        const auto id = symbols::bring(other, *read);
        QVERIFY(id);
        QVERIFY(symbols::place(other, id));
        for (int f : { 0, 9, 2 })
            QCOMPARE(
                Renderer::renderFrame(other.scene(), f), Renderer::renderFrame(doc.scene(), f));
    }
    void swingAndPins()
    {
        Rig r = arm();
        r.joints[1].swing = true;
        r.joints[0].key(8, 35);
        r.pins << WpPin { { 122, 22 }, 1, 2, 1, 0, 12, 40 };
        auto fresh = r;
        fresh.resetCache();
        const auto last = r.at(143);
        for (int i : { 11, 12, 40, 45, 143, 0, 3, 130 }) {
            const auto a = r.at(i);
            fresh.resetCache();
            const auto b = fresh.at(i);
            QCOMPARE(a.poses[1].b.x, b.poses[1].b.x);
            QCOMPARE(a.poses[1].b.y, b.poses[1].b.y);
            if (i == 12 || i == 40)
                QVERIFY(QLineF(rig::point(a.poses[1].b), QPointF(122, 22)).length() < .001);
        }
        QCOMPARE(last.poses[1].b.x, r.at(143).poses[1].b.x);
    }
    void script()
    {
        Document doc;
        const auto n = doc.undoStack()->count();
        const auto r = agent::draw(doc,
            "rig+ arm 410 400 510 400\nbone hand arm 610 400\nfr 12\npose arm 25\npose hand at 565 "
            "350\npin hand 565 350 12 40");
        QVERIFY2(!r.error, qPrintable(r.text));
        auto *l = doc.currentLayer();
        QVERIFY(l->rig);
        QCOMPARE(l->rig->joints.size(), 2);
        QVERIFY(l->rig->joints[1].keys.hasKeyAt(11));
        QVERIFY(agent::describeRig(doc).contains("pin 2 12..40"));
        QCOMPARE(doc.undoStack()->count(), n + 1);
        doc.undoStack()->undo();
        QVERIFY(!l->rig);
        QVERIFY(agent::draw(doc, "rig+ arm 410 400 510 400\nbone hand missing 610 400").error);
        QVERIFY(!l->rig);
    }
    void toolGesture()
    {
        Document doc;
        character(doc);
        CanvasView canvas(&doc);
        canvas.resize(640, 520);
        const auto original = Renderer::renderFrame(doc.scene(), 0);
        ToolManager tools(&doc, &canvas);
        auto *tool = dynamic_cast<RigTool *>(tools.tool("rig"));
        QVERIFY(tool);
        tools.setCurrentTool(tool);
        auto event = [&](QPointF pos) {
            ToolEvent e;
            e.button = Qt::LeftButton;
            e.stagePos = pos;
            e.viewPos = canvas.mapToView(pos);
            return e;
        };
        for (auto pos : { QPointF(44, -32), QPointF(120, -32), QPointF(196, -32) }) {
            tool->press(event(pos));
            tool->release(event(pos));
        }
        auto *l = doc.currentLayer();
        QVERIFY(l->rig);
        QCOMPARE(l->rig->joints.size(), 2);
        tool->setMode(RigTool::Pull);
        auto count = doc.undoStack()->count();
        tool->press(event({ 196, -32 }));
        tool->move(event({ 166, -73 }));
        tool->move(event({ 149, -96 }));
        tool->release(event({ 132, -113 }));
        QCOMPARE(doc.undoStack()->count(), count + 1);
        QVERIFY(QLineF(rig::point(l->rig->at(0).poses[1].b), QPointF(132, -113)).length() < .01);
        tool->setMode(RigTool::Rest);
        QVERIFY(tool->restPreview());
        QCOMPARE(Renderer::renderFrame(*tool->restPreview(), 0), original);
        QVERIFY(Renderer::renderFrame(doc.scene(), 0) != original);
        doc.undoStack()->undo();
        QVERIFY(l->rig->frames().isEmpty());
        tool->setMode(RigTool::Weights);
        tool->press(event({ 160, -32 }));
        tool->move(event({ 167, -30 }));
        tool->release(event({ 167, -30 }));
        QVERIFY(l->rig->paint.size() >= 2);
        doc.undoStack()->undo();
        QVERIFY(l->rig->paint.isEmpty());
        tool->setMode(RigTool::Pull);
        Theme::apply(QStringLiteral("dark"));
        std::unique_ptr<QWidget> panel(tool->createOptionsWidget(nullptr));
        panel->resize(240, 570);
        panel->show();
        QCoreApplication::processEvents();
        if (const auto dir = qEnvironmentVariable("WP_RIG_PICTURES"); !dir.isEmpty())
            QVERIFY(panel->grab().save(dir + "/panel.png"));
    }
    void fullHD()
    {
        if (!qEnvironmentVariableIsSet("WP_RIG_BENCH"))
            QSKIP("Set WP_RIG_BENCH to measure the mesh");
        Drawing d;
        auto &b = d.layer(ArtLayer::Line).bitmap;
        b.setImage(QImage(1920, 1080, QImage::Format_ARGB32_Premultiplied));
        b.edit().fill(QColor("#784536"));
        Document doc;
        auto *l = doc.currentLayer();
        Rig r;
        for (int i = 0; i < 20; ++i) {
            Joint j;
            j.a = { 100. + 86 * i, 540 };
            j.b = j.a + QPointF(86, 0);
            j.parent = i - 1;
            j.radius = 110;
            j.key(0, i == 10 ? 12 : 0);
            r.joints << j;
        }
        doc.setRig(l->uid, r, "Rig");
        int count = 0;
        auto render = [&]() {
            if (rig::bend(*l, d, 0, QRectF(0, 0, 1920, 1080)))
                ++count;
        };
        render();
        QVector<double> times;
        for (int i = 0; i < 21; ++i)
            times << double(wptest::bestNs(1, render)) / 1.e6;
        QCOMPARE(count, 22);
        std::sort(times.begin(), times.end());
        qInfo() << "Full HD ms, best / median / worst" << times.first() << times[10]
                << times.last();
    }
};
QTEST_MAIN(TestRig)
#include "tst_rig.moc"
