#include "app/Preferences.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "core/Palette.h"
#include "panels/PanelRegistry.h"
#include "widerpro_rs.h"
#include "widgets/OptionsForm.h"

#include <QHBoxLayout>
#include <QImage>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace wp {
namespace {
    QColor blend(QColor a, QColor b, double t)
    {
        return QColor::fromRgb(wp_colour_mix(a.rgb(), b.rgb(), t));
    }

    class Swatches final : public QWidget {
    public:
        Document *doc;
        bool nearColour;
        int horizontal = 0, vertical = 2;
        std::array<QColor, 4> corners { QColor(255, 210, 100), QColor(214, 74, 64),
            QColor(32, 140, 150), QColor(66, 48, 118) };
        Swatches(Document *d, bool near, QWidget *parent)
            : QWidget(parent)
            , doc(d)
            , nearColour(near)
        {
            setMinimumHeight(kit::px(130));
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            connect(doc, &Document::currentColorChanged, this, [this] { update(); });
            connect(doc, &Document::paletteChanged, this, [this] { update(); });
        }
        QColor colour(int x, int y) const
        {
            const double u = x / 8., v = y / 8.;
            if (!nearColour)
                return blend(blend(corners[0], corners[1], u), blend(corners[2], corners[3], u), v);
            const auto c = doc->scene().palettes.colorOf(doc->currentColor());
            std::array<double, 3> hsv { std::max(c.hsvHue(), 0) / 360., c.hsvSaturationF(),
                c.valueF() };
            hsv[horizontal] += (u - .5) * (horizontal == 0 ? .4 : 1.);
            hsv[vertical] += (.5 - v) * (vertical == 0 ? .4 : 1.);
            return QColor::fromHsvF(float(hsv[0] - std::floor(hsv[0])),
                float(std::clamp(hsv[1], 0., 1.)), float(std::clamp(hsv[2], 0., 1.)));
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            for (int y = 0; y < 9; ++y)
                for (int x = 0; x < 9; ++x) {
                    QRect r(QPoint(x * width() / 9, y * height() / 9),
                        QPoint((x + 1) * width() / 9 - 1, (y + 1) * height() / 9 - 1));
                    p.fillRect(r, colour(x, y));
                    if (nearColour && x == 4 && y == 4) {
                        p.setPen(Theme::colors().accentText);
                        p.drawRect(r.adjusted(1, 1, -2, -2));
                    }
                }
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            doc->setCurrentColor(freeColor(colour(std::clamp(e->pos().x() * 9 / width(), 0, 8),
                std::clamp(e->pos().y() * 9 / height(), 0, 8))));
        }
    };

    class MixingPad final : public QWidget {
        Document *doc;
        QImage paint;
        QList<QImage> history;
        QPoint last;
        QColor carried;
        bool dragging = false;
        void save()
        {
            Preferences::instance()->setValue("colour/mixingPad", paint);
            update();
        }
        void remember()
        {
            if (history.size() == 16)
                history.pop_front();
            history.append(paint);
        }
        QPoint pixel(QPoint pos) const
        {
            return { std::clamp(pos.x() * paint.width() / width(), 0, paint.width() - 1),
                std::clamp(pos.y() * paint.height() / height(), 0, paint.height() - 1) };
        }
        // Close together and soft at the rim, so that a stroke has no steps. The
        // knife takes up what it passes over and lays it down again.
        void dab(QPoint centre)
        {
            constexpr int r = 9;
            if (mode == 1)
                carried = blend(carried, paint.pixelColor(centre), .07);
            for (int y = -r; y <= r; ++y)
                for (int x = -r; x <= r; ++x) {
                    const QPoint pt = centre + QPoint(x, y);
                    const double rim = std::clamp(r + .5 - std::sqrt(double(x * x + y * y)), 0., 3.) / 3.;
                    if (rim <= 0 || !paint.rect().contains(pt))
                        continue;
                    paint.setPixelColor(pt, blend(paint.pixelColor(pt), carried, rim * (mode == 1 ? .3 : .55)));
                }
        }

    public:
        int mode = 0;
        explicit MixingPad(Document *d, QWidget *parent)
            : QWidget(parent)
            , doc(d)
        {
            setObjectName("mixingPad");
            paint = Preferences::instance()->value("colour/mixingPad").value<QImage>();
            if (paint.size() != QSize(192, 144) || paint.format() != QImage::Format_RGB32) {
                paint = QImage(192, 144, QImage::Format_RGB32);
                paint.fill(Qt::white);
            }
            setMinimumHeight(kit::px(140));
            setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        }
        void clear()
        {
            remember();
            paint.fill(Qt::white);
            save();
        }
        void undo()
        {
            if (!history.isEmpty()) {
                paint = history.takeLast();
                save();
            }
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(rect(), paint);
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            last = pixel(e->pos());
            if (mode == 2 || e->button() == Qt::RightButton) {
                doc->setCurrentColor(freeColor(paint.pixelColor(last)));
                return;
            }
            remember();
            dragging = true;
            carried = mode == 1 ? paint.pixelColor(last)
                                : doc->scene().palettes.colorOf(doc->currentColor());
            dab(last);
            update();
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (!dragging)
                return;
            const QPoint to = pixel(e->pos());
            QLineF line(last, to);
            const int count = std::max(1, int(std::ceil(line.length() / 1.5)));
            for (int i = 1; i <= count; ++i)
                dab(line.pointAt(double(i) / count).toPoint());
            last = to;
            update();
        }
        void mouseReleaseEvent(QMouseEvent *) override
        {
            if (dragging) {
                dragging = false;
                save();
            }
        }
    };

    QWidget *neighbours(const AppContext &ctx, QWidget *parent)
    {
        auto *form = new OptionsForm(parent);
        auto *pages = new QStackedWidget;
        form->addButtonRow(QObject::tr("Palette"),
            { QObject::tr("Corners"), QObject::tr("Near"), QObject::tr("Mix") }, 0,
            [pages](int i) { pages->setCurrentIndex(i); });
        auto *first = new OptionsForm;
        auto *grid = new Swatches(ctx.doc, false, first);
        const QStringList labels { QObject::tr("Top left"), QObject::tr("Top right"),
            QObject::tr("Bottom left"), QObject::tr("Bottom right") };
        for (int i = 0; i < 4; ++i)
            first->addColor(labels[i], grid->corners[i], [grid, i](const QColor &c) {
                grid->corners[i] = c;
                grid->update();
            });
        first->addFullWidthWidget(grid);
        pages->addWidget(first);
        auto *second = new OptionsForm;
        auto *nearGrid = new Swatches(ctx.doc, true, second);
        const QStringList axes { QObject::tr("Hue"), QObject::tr("Saturation"),
            QObject::tr("Value") };
        second->addCombo(QObject::tr("Across"), axes, 0, [nearGrid](int n) {
            nearGrid->horizontal = n;
            nearGrid->update();
        });
        second->addCombo(QObject::tr("Up"), axes, 2, [nearGrid](int n) {
            nearGrid->vertical = n;
            nearGrid->update();
        });
        second->addFullWidthWidget(nearGrid);
        pages->addWidget(second);
        auto *third = new OptionsForm;
        auto *pad = new MixingPad(ctx.doc, third);
        third->addButtonRow(QObject::tr("Tool"),
            { QObject::tr("Brush"), QObject::tr("Knife"), QObject::tr("Pick") }, 0,
            [pad](int n) { pad->mode = n; });
        third->addFullWidthWidget(pad);
        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        auto *undo = new QPushButton(QObject::tr("Undo"));
        auto *clear = new QPushButton(QObject::tr("Clear"));
        line->addWidget(undo);
        line->addWidget(clear);
        QObject::connect(undo, &QPushButton::clicked, pad, &MixingPad::undo);
        QObject::connect(clear, &QPushButton::clicked, pad, &MixingPad::clear);
        third->addFullWidthWidget(row);
        pages->addWidget(third);
        form->addFullWidthWidget(pages);
        return form;
    }
}
WP_REGISTER_PANEL({ "neighbours", QT_TRANSLATE_NOOP("wp::Panels", "Colour Neighbours"),
    Qt::RightDockWidgetArea, false, 33, "right-bottom", neighbours })
}
