// A cut whose length is locked keeps it (G156).
#include "core/Document.h"
#include "io/ProjectIO.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace wp;

class tst_LengthLock : public QObject {
    Q_OBJECT

private slots:
    void aLockedCutKeepsItsLength()
    {
        Document doc;
        doc.resetScene(Scene::createDefault());
        const int frames = doc.scene().frameCount;
        CutInfo cut = doc.scene().cut;
        cut.lengthLocked = true;
        doc.setCutInfo(cut);
        const Scene &s = doc.scene();
        doc.setSceneSettings(s.width, s.height, s.fps, frames + 40, s.backgroundColor);
        QCOMPARE(doc.scene().frameCount, frames);
        // Other settings still change.
        doc.setSceneSettings(640, 360, s.fps, frames + 40, s.backgroundColor);
        QCOMPARE(doc.scene().width, 640);
        QCOMPARE(doc.scene().frameCount, frames);

        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("locked.wpro"));
        QString error;
        QVERIFY2(io::saveScene(doc.scene(), path, &error), qPrintable(error));
        const auto back = io::loadScene(path, &error);
        QVERIFY2(back != nullptr, qPrintable(error));
        QVERIFY(back->cut.lengthLocked);
    }
};

QTEST_MAIN(tst_LengthLock)
#include "tst_length_lock.moc"
