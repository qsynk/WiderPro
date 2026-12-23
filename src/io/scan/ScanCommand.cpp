#include "ScanCommand.h"

#include "ScanCells.h"
#include "app/CommandRegistry.h"
#include "core/Document.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QRegion>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace wp::scan {
namespace {
    // A dedicated worker owns the entire native session, including its Windows
    // message loop. Closing the progress window requests cooperative cancellation.
    class Wait final : public QDialog {
    public:
        Wait(QWidget *owner, const QString &title, int count)
            : QDialog(owner)
        {
            setWindowTitle(title);
            setObjectName("scanProgress");
            auto *layout = new QVBoxLayout(this);
            bar = new QProgressBar;
            bar->setRange(0, count);
            layout->addWidget(bar);
            button = new QPushButton(tr("Cancel"));
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, this, &Wait::reject);
            setMinimumWidth(320);
        }
        void reject() override
        {
            cancel.store(true);
            button->setEnabled(false);
            button->setText(tr("Cancelling… waiting for the scanner"));
        }
        void page(int number)
        {
            QMetaObject::invokeMethod(
                this, [this, number] { bar->setValue(number); }, Qt::QueuedConnection);
        }
        bool work(const std::function<void()> &job)
        {
            std::unique_ptr<QThread> thread(QThread::create(job));
            connect(thread.get(), &QThread::finished, this, &QDialog::accept, Qt::QueuedConnection);
            thread->start();
            exec();
            thread->wait();
            return !cancel.load();
        }
        std::atomic_bool cancel { false };

    private:
        QProgressBar *bar;
        QPushButton *button;
    };

    QSpinBox *spin(const char *name, int maximum, int value, int minimum = 1)
    {
        auto *box = new QSpinBox;
        box->setObjectName(QString::fromLatin1(name));
        box->setRange(minimum, maximum);
        box->setValue(value);
        return box;
    }
    QDialogButtonBox *actions(QDialog &d, const QString &label)
    {
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText(label);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        return buttons;
    }
    bool configure(
        const AppContext &c, const std::vector<Device> &devices, Plan &plan, std::string &id)
    {
        QDialog d(c.window);
        d.setObjectName("scanOptions");
        d.setWindowTitle(QObject::tr("Scan into Cells"));
        auto *form = new QFormLayout(&d);
        auto *source = new QComboBox;
        source->setObjectName("scanner");
        for (const auto &device : devices)
            source->addItem(
                QString::fromLocal8Bit(device.label.data(), qsizetype(device.label.size())));
        form->addRow(QObject::tr("Scanner"), source);
        auto *layer = new QLabel(c.doc->currentLayer()->name);
        layer->setTextFormat(Qt::PlainText);
        form->addRow(QObject::tr("Target layer (Line art)"), layer);
        auto *start = spin("firstFrame", c.doc->scene().frameCount, plan.start + 1);
        auto *hold = spin("holdFrames", 100, 1);
        auto *feeder = new QCheckBox(QObject::tr("Use document feeder"));
        feeder->setObjectName("feeder");
        auto *pages = spin("pageLimit", 100, 1);
        pages->setEnabled(false);
        auto *fit = new QCheckBox(QObject::tr("Fit each crop to camera size"));
        fit->setChecked(true);
        form->addRow(QObject::tr("First frame"), start);
        form->addRow(QObject::tr("Frames per page"), hold);
        form->addRow(feeder);
        form->addRow(QObject::tr("Maximum pages"), pages);
        form->addRow(fit);
        auto *hint = new QLabel;
        hint->setWordWrap(true);
        hint->setMinimumWidth(320);
        form->addRow(hint);
        auto *buttons = actions(d, QObject::tr("Scan…"));
        form->addRow(buttons);
        auto refresh = [&] {
            plan.start = start->value() - 1;
            plan.hold = hold->value();
            plan.limit = feeder->isChecked() ? pages->value() : 1;
            plan.feeder = feeder->isChecked();
            const auto error = validate(*c.doc, plan);
            hint->setText(error.isEmpty()
                    ? QObject::tr("Frames %1–%2 must be empty. Review and crop before insertion. "
                                  "The batch limit is 64 megapixels; later pages are left out.")
                          .arg(plan.start + 1)
                          .arg(plan.start + plan.limit * plan.hold)
                    : error);
            buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        };
        QObject::connect(feeder, &QCheckBox::toggled, &d, [&](bool on) {
            pages->setEnabled(on);
            refresh();
        });
        for (auto *box : { start, hold, pages })
            QObject::connect(box, &QSpinBox::valueChanged, &d, refresh);
        refresh();
        if (d.exec() != QDialog::Accepted)
            return false;
        id = devices.at(source->currentIndex()).id;
        plan.fit = fit->isChecked();
        return true;
    }

    class Preview final : public QWidget {
    public:
        QImage image;
        QRect crop;
        std::function<void(QRect)> select;
        Preview()
        {
            setMinimumSize(400, 270);
            setCursor(Qt::CrossCursor);
            setObjectName("scanPreview");
        }

    protected:
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), palette().dark());
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            auto area = display();
            p.drawImage(area, image);
            if (crop.isNull())
                return;
            const auto dx = area.width() / image.width(), dy = area.height() / image.height();
            QRectF box(area.left() + crop.x() * dx, area.top() + crop.y() * dy, crop.width() * dx,
                crop.height() * dy);
            p.save();
            p.setClipRegion(QRegion(area.toAlignedRect()).subtracted(QRegion(box.toAlignedRect())));
            p.setOpacity(.65);
            p.fillRect(rect(), palette().shadow());
            p.restore();
            p.setPen(QPen(palette().highlight(), 2));
            p.drawRect(box);
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            if (e->button() == Qt::LeftButton && display().contains(e->position())) {
                anchor = pixel(e->position());
                dragging = true;
            }
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (dragging)
                dragTo(pixel(e->position()));
        }
        void mouseReleaseEvent(QMouseEvent *e) override
        {
            if (dragging && e->button() == Qt::LeftButton) {
                dragTo(pixel(e->position()));
                dragging = false;
            }
        }

    private:
        void dragTo(QPoint end)
        {
            select(QRect(QPoint(std::min(anchor.x(), end.x()), std::min(anchor.y(), end.y())),
                QPoint(std::max(anchor.x(), end.x()), std::max(anchor.y(), end.y()))));
        }
        QRectF display() const
        {
            QRectF r(QPointF(), QSizeF(image.size()).scaled(size(), Qt::KeepAspectRatio));
            r.moveCenter(QRectF(rect()).center());
            return r;
        }
        QPoint pixel(QPointF pos) const
        {
            const auto area = display();
            pos -= area.topLeft();
            return { std::clamp(int(pos.x() * image.width() / area.width()), 0, image.width() - 1),
                std::clamp(int(pos.y() * image.height() / area.height()), 0, image.height() - 1) };
        }
        QPoint anchor;
        bool dragging = false;
    };
    bool review(QWidget *owner, const Batch &batch, const Plan &plan, QRect &crop, bool &skip)
    {
        QDialog d(owner);
        d.setObjectName("scanReview");
        d.setWindowTitle(QObject::tr("Review Scanned Pages"));
        auto *form = new QVBoxLayout(&d);
        auto *info = new QLabel(
            QObject::tr("Received %1 of up to %2 pages. Drag one crop box for all pages or keep "
                        "full pages. Insert from frame %3, holding each drawing for %4 frame(s).")
                .arg(batch.received)
                .arg(plan.limit)
                .arg(plan.start + 1)
                .arg(plan.hold));
        info->setWordWrap(true);
        form->addWidget(info);
        if (!batch.warning.isEmpty()) {
            auto *notice = new QLabel(batch.warning);
            notice->setObjectName("scanNotice");
            notice->setWordWrap(true);
            form->addWidget(notice);
        }
        auto *preview = new Preview;
        form->addWidget(preview, 1);
        auto *row = new QHBoxLayout;
        auto *page = spin("page", batch.received, 1);
        auto *full = new QPushButton(QObject::tr("Reset to full pages"));
        auto *dimensions = new QLabel;
        row->addWidget(new QLabel(QObject::tr("Page")));
        row->addWidget(page);
        row->addWidget(dimensions);
        row->addStretch();
        row->addWidget(full);
        form->addLayout(row);
        auto *bounds = new QHBoxLayout;
        auto *x = spin("cropX", 16383, 0, 0);
        auto *y = spin("cropY", 16383, 0, 0);
        auto *w = spin("cropWidth", 16384, 1);
        auto *h = spin("cropHeight", 16384, 1);
        for (auto *box : { x, y, w, h })
            bounds->addWidget(box);
        x->setPrefix(QObject::tr("X "));
        y->setPrefix(QObject::tr("Y "));
        w->setPrefix(QObject::tr("W "));
        h->setPrefix(QObject::tr("H "));
        form->addLayout(bounds);
        auto *white
            = new QCheckBox(QObject::tr("Skip white crops (all RGB channels at least 250)"));
        white->setObjectName("skipWhite");
        form->addWidget(white);
        auto *warning = new QLabel;
        form->addWidget(warning);
        auto *buttons = actions(d, QObject::tr("Insert into cells"));
        form->addWidget(buttons);
        bool updating = false;
        auto change = [&](QRect r) {
            updating = true;
            crop = r;
            auto a = r.isNull() ? preview->image.rect() : r;
            x->setValue(a.x());
            y->setValue(a.y());
            w->setValue(a.width());
            h->setValue(a.height());
            preview->crop = r;
            preview->update();
            const bool ok = r.isNull()
                || std::all_of(batch.pages.begin(), batch.pages.end(),
                    [&](const auto &img) { return img.rect().contains(r); });
            warning->setText(ok ? QString() : QObject::tr("The crop must fit inside every page."));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
            updating = false;
        };
        preview->select = change;
        for (auto *box : { x, y, w, h })
            QObject::connect(box, &QSpinBox::valueChanged, &d, [&] {
                if (!updating)
                    change({ x->value(), y->value(), w->value(), h->value() });
            });
        auto showPage = [&](int i) {
            preview->image = batch.pages.at(i - 1);
            dimensions->setText(
                QObject::tr("%1 × %2 px").arg(preview->image.width()).arg(preview->image.height()));
            change(crop);
        };
        QObject::connect(page, &QSpinBox::valueChanged, &d, showPage);
        QObject::connect(full, &QPushButton::clicked, &d, [&] { change({ }); });
        showPage(1);
        if (d.exec() != QDialog::Accepted)
            return false;
        skip = white->isChecked();
        return true;
    }
}
void run(const AppContext &c, Scanner &scanner)
{
    if (!c.doc)
        return;
    auto warn = [&](const QString &message) {
        if (message.isEmpty())
            return false;
        QMessageBox::warning(c.window, QObject::tr("Scan into Cells"), message);
        return true;
    };
    auto plan = target(*c.doc);
    // Allow the user to move off an occupied current cell in the options dialog.
    QString why;
    if (!c.doc->canEditCurrentLayer(&why)) {
        warn(why);
        return;
    }
    std::vector<Device> devices;
    Result result;
    Wait listing(c.window, QObject::tr("Finding scanners…"), 0);
    if (!listing.work([&] { result = scanner.devices(devices, listing.cancel); })
        || result.status == Status::Cancelled || warn(describe(result)))
        return;
    if (devices.empty()) {
        warn(QObject::tr("No TWAIN scanners found. Check the scanner and driver architecture."));
        return;
    }
    if (plan.revision != c.doc->editSerial() || plan.layer != c.doc->currentLayerUid()) {
        warn(QObject::tr("The document changed. Start again."));
        return;
    }
    std::string id;
    if (!configure(c, devices, plan, id) || warn(validate(*c.doc, plan)))
        return;
    Batch batch;
    Wait scanning(c.window, QObject::tr("Scanning pages…"), plan.limit);
    if (!scanning.work([&] {
            batch = acquire(scanner, id, plan, scanning.cancel, [&](int n) { scanning.page(n); });
        })
        || batch.cancelled || warn(batch.error))
        return;
    QRect crop;
    bool skip = false;
    if (!review(c.window, batch, plan, crop, skip))
        return;
    Wait cropping(c.window, QObject::tr("Preparing scanned pages…"), 0);
    if (!cropping.work([&] { batch = prepare(std::move(batch), crop, skip, cropping.cancel); })
        || batch.cancelled || warn(batch.error))
        return;
    warn(commit(*c.doc, plan, batch));
}
#ifdef Q_OS_WIN
WP_REGISTER_COMMAND({ "timesheet.scanCells", QT_TRANSLATE_NOOP("wp::Commands", "Scan into Cells…"),
    "Timeline", 720, { }, [](const AppContext &c) {
        Twain scanner;
        run(c, scanner);
    } })
#endif
}
