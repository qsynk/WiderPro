#include "TestSupport.h"

#include "core/SoundTrack.h"
#include "core/Storyboard.h"
#include "io/ProjectIO.h"
#include "panels/storyboard/StoryboardPanel.h"
#include "render/Renderer.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

namespace {

// One drawing layer whose square moves to the right over the shot.
void moving(Document &doc)
{
    Layer *l = doc.scene().layersInOrder().first();
    l->artMode.fill(ArtMode::Vector);
    Drawing d;
    d.name = QStringLiteral("1");
    FillRegion fill;
    fill.uid = newUid();
    fill.path.addRect(QRectF(-400, -50, 100, 100));
    fill.color = freeColor(Qt::black);
    d.layer(ArtLayer::Line).fills << fill;
    l->drawings[d.name] = d;
    l->exposure = QVector<QString>(doc.scene().frameCount, d.name);
    doc.setCurrentLayer(l->uid);
    doc.modifyTransform(l->uid, QStringLiteral("key"), [](LayerTransform &t) {
        t.channel(Channel::PosX).setKey(0, 0);
        t.channel(Channel::PosX).setKey(47, 470);
        t.channel(Channel::PosX).setInterpolation(0, Interpolation::Linear);
    });
}

bool painted(const QImage &img, double x)
{
    return qGray(img.pixel(int((x + 960) / 4), 135)) < 128;
}

} // namespace

class TestStoryboard : public QObject {
    Q_OBJECT

private slots:
    void splitGoesOnWhereItWas();
    void joinPlaysBoth();
    void soundGoesAlong();
    void textsAndLengthsAreKept();
    void theCameraMoveIsShown();
    void animaticAndPdf();
    void panelListsTheShots();
};

void TestStoryboard::splitGoesOnWhereItWas()
{
    Document doc;
    moving(doc);
    const QImage at30 = Renderer::renderFrame(doc.scene(), 30, 0.25);
    const QString first = doc.scene().timelineName;
    QVERIFY(!storyboard::split(doc, 0));
    QVERIFY(storyboard::split(doc, 20));
    QCOMPARE(storyboard::shots(doc).size(), 2);
    QCOMPARE(doc.currentPage(), 1);
    QCOMPARE(doc.scene().frameCount, 28);
    QCOMPARE(Renderer::renderFrame(doc.scene(), 10, 0.25), at30);
    QCOMPARE(storyboard::shot(doc, first)->frameCount, 20);
    doc.undoStack()->undo();
    QCOMPARE(storyboard::shots(doc).size(), 1);
    QCOMPARE(doc.scene().frameCount, 48);
    QCOMPARE(Renderer::renderFrame(doc.scene(), 30, 0.25), at30);
}

void TestStoryboard::joinPlaysBoth()
{
    Document doc;
    moving(doc);
    QVector<QImage> want;
    for (const int f : { 5, 25, 40 })
        want << Renderer::renderFrame(doc.scene(), f, 0.25);
    QVERIFY(storyboard::split(doc, 20));
    storyboard::setText(doc, doc.scene().timelineName, storyboard::Text::Dialogue, QStringLiteral("Wait."));
    QString why;
    QVERIFY2(storyboard::join(doc, 0, &why), qPrintable(why));
    QCOMPARE(storyboard::shots(doc).size(), 1);
    QCOMPARE(doc.scene().frameCount, 48);
    QCOMPARE(doc.scene().shotDialogue, QStringLiteral("Wait."));
    int i = 0;
    for (const int f : { 5, 25, 40 })
        QCOMPARE(Renderer::renderFrame(doc.scene(), f, 0.25), want[i++]);
    doc.undoStack()->undo();
    QCOMPARE(storyboard::shots(doc).size(), 2);
    QVERIFY(!storyboard::join(doc, 1, &why));
}

void TestStoryboard::soundGoesAlong()
{
    // Two seconds of a rising tone, over two seconds of picture.
    QByteArray wave("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0\0\x77\1\0\2\0\x10\0data\0\0\0\0", 44);
    for (int i = 0; i < 96000; ++i) {
        const int v = (i * (i / 4000 + 3) * 40) % 20000 - 10000;
        wave += char(v & 255);
        wave += char((v >> 8) & 255);
    }
    const auto length = [&wave](int at, quint32 v) {
        for (int i = 0; i < 4; ++i)
            wave[at + i] = char((v >> (8 * i)) & 255);
    };
    length(4, quint32(wave.size() - 8));
    length(40, quint32(wave.size() - 44));
    QString why;
    const auto source = SoundSource::decode(wave, &why);
    QVERIFY2(source, qPrintable(why));
    Document doc;
    doc.setSceneSettings(640, 360, 24, 48, Qt::white);
    SoundClip clip { source, 0, 0, source->samples };
    clip.fadeIn = clip.fadeOut = 60000; // Across the cut
    doc.setSound({ { QStringLiteral("Voice"), { clip } } }, QStringLiteral("sound"));
    const SoundTracks before = doc.scene().sound;
    const auto heard = [](const SoundTracks &tracks, qint64 from) {
        QVector<int16_t> out(2 * 48000);
        mixSound(tracks, from, 48000, out.data());
        return out;
    };
    const auto first = heard(before, 0), second = heard(before, 48000);
    QVERIFY(first != second);

    QVERIFY(storyboard::split(doc, 24));
    QCOMPARE(heard(doc.scene().sound, 0), second);
    QCOMPARE(heard(storyboard::shot(doc, storyboard::shots(doc).first())->sound, 0), first);
    const storyboard::Animatic animatic(doc);
    QCOMPARE(heard(animatic.sound().sound, 0), first);
    QCOMPARE(heard(animatic.sound().sound, 48000), second);

    QVERIFY2(storyboard::join(doc, 0, &why), qPrintable(why));
    QCOMPARE(doc.scene().sound.size(), 1);
    QCOMPARE(heard(doc.scene().sound, 0), first);
    QCOMPARE(heard(doc.scene().sound, 48000), second);
    doc.undoStack()->undo();
    doc.undoStack()->undo();
    QCOMPARE(doc.scene().sound, before);
}

void TestStoryboard::textsAndLengthsAreKept()
{
    Document doc;
    const QString first = doc.scene().timelineName;
    doc.addPage(0);
    // The one that is not open.
    QVERIFY(storyboard::setText(doc, first, storyboard::Text::Action, QStringLiteral("Runs")));
    QVERIFY(storyboard::setText(doc, first, storyboard::Text::Action, QStringLiteral("Runs away")));
    QVERIFY(storyboard::setLength(doc, first, 72));
    QCOMPARE(storyboard::shot(doc, first)->shotAction, QStringLiteral("Runs away"));
    QCOMPARE(storyboard::shot(doc, first)->frameCount, 72);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.wpro"));
    QVERIFY(io::saveScene(doc.scene(), path));
    Document other;
    other.resetScene(io::loadScene(path), path);
    QCOMPARE(storyboard::shot(other, first)->shotAction, QStringLiteral("Runs away"));
    doc.undoStack()->undo(); // The length
    QCOMPARE(storyboard::shot(doc, first)->frameCount, 48);
    doc.undoStack()->undo(); // The typing, as one
    QVERIFY(storyboard::shot(doc, first)->shotAction.isEmpty());
}

void TestStoryboard::theCameraMoveIsShown()
{
    Document doc;
    QPolygonF from, to;
    QVERIFY(!storyboard::cameraMove(doc.scene(), 0.25, &from, &to));
    doc.modifyCamera(QStringLiteral("pan"), [](LayerTransform &camera) {
        camera.channel(Channel::PosX).setKey(0, 0);
        camera.channel(Channel::PosX).setKey(47, 400);
    });
    QVERIFY(storyboard::cameraMove(doc.scene(), 0.25, &from, &to));
    QVERIFY(std::abs(to.boundingRect().center().x() - from.boundingRect().center().x() - 100) < 0.5);
}

void TestStoryboard::animaticAndPdf()
{
    Document doc;
    moving(doc);
    QVERIFY(storyboard::split(doc, 12));
    const storyboard::Animatic animatic(doc);
    QCOMPARE(animatic.shotCount(), 2);
    QCOMPARE(animatic.frameCount(), 48);
    QCOMPARE(animatic.shotAt(11), 0);
    QCOMPARE(animatic.shotAt(12), 1);
    const QImage a = animatic.frame(0, QSize(480, 270)), b = animatic.frame(40, QSize(480, 270));
    QVERIFY(painted(a, -350));
    QVERIFY(painted(b, 50));
    QTemporaryDir dir;
    for (const auto layout : { storyboard::Layout::Grid, storyboard::Layout::Rows, storyboard::Layout::Large }) {
        const QString path = dir.filePath(QStringLiteral("board%1.pdf").arg(int(layout)));
        QString why;
        QVERIFY2(storyboard::exportPdf(doc, path, layout, &why), qPrintable(why));
        QVERIFY(QFileInfo(path).size() > 1000);
    }
}

void TestStoryboard::panelListsTheShots()
{
    Document doc;
    AppContext ctx;
    ctx.doc = &doc;
    StoryboardPanel panel(ctx);
    doc.addPage(0);
    doc.renamePage(1, QStringLiteral("The chase"));
    panel.refresh();
    QCOMPARE(panel.names().size(), 2);
    QCOMPARE(panel.names().at(1), QStringLiteral("The chase"));
    panel.resize(340, 800);
    panel.show();
    panel.playAnimatic(true);
    QVERIFY(panel.isPlaying());
    panel.playAnimatic(false);
    QVERIFY(!panel.isPlaying());
}

QTEST_MAIN(TestStoryboard)
#include "tst_storyboard.moc"
