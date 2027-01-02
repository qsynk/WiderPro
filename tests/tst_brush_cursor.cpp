// The artist chooses what follows the pen (G202).
#include "canvas/BrushCursor.h"

#include <QImage>
#include <QPainter>
#include <QStandardPaths>
#include <QtTest>

using namespace wp;

class tst_BrushCursor : public QObject {
    Q_OBJECT

    static QImage drawn()
    {
        QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        brushcursor::paint(p, QPointF(32, 32), 20, 1, 0);
        return img;
    }

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void eachShapeShowsItsParts()
    {
        using S = brushcursor::Shape;
        const auto ring = [](const QImage &i) { return qAlpha(i.pixel(32, 12)) > 0 || qAlpha(i.pixel(32, 11)) > 0; };
        const auto dot = [](const QImage &i) { return qAlpha(i.pixel(32, 32)) > 0; };
        for (const auto &[shape, hasRing, hasDot, system] :
            { std::tuple { S::OutlineCross, true, false, Qt::CrossCursor },
                std::tuple { S::Outline, true, false, Qt::BlankCursor },
                std::tuple { S::OutlineDot, true, true, Qt::BlankCursor },
                std::tuple { S::Dot, false, true, Qt::BlankCursor },
                std::tuple { S::Cross, false, false, Qt::CrossCursor } }) {
            brushcursor::setShape(shape);
            const QImage img = drawn();
            QCOMPARE(ring(img), hasRing);
            QCOMPARE(dot(img), hasDot);
            QCOMPARE(brushcursor::pointer().shape(), system);
        }
        brushcursor::setShape(S::OutlineCross);
    }
};

QTEST_MAIN(tst_BrushCursor)
#include "tst_brush_cursor.moc"
