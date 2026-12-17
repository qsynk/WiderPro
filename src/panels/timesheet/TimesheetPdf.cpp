#include "panels/timesheet/TimesheetPdf.h"

#include "core/Scene.h"
#include "panels/timesheet/TimesheetOps.h"
#include "panels/timesheet/TimesheetPaint.h"
#include "panels/timesheet/TimesheetPanel.h"

#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {

QString tr(const char *s)
{
    return QCoreApplication::translate("wp::Timesheet", s);
}

constexpr int kDpi = 300;
constexpr int kMargin = 130;
constexpr int kFrameColW = 130;
constexpr int kDialogueW = 190;
constexpr int kCelW = 250;
constexpr int kCameraW = 190;
constexpr int kMemoW = 230;
constexpr int kInfoH = 250;
constexpr int kHeaderH = 110;
constexpr int kMinRowH = 10;
constexpr int kScale = 3; // Screen pixels -> 300 DPI page pixels

struct PageLayout {
    int pageW = 0;
    int pageH = 0;
    int celsPerPage = 1;
    int rowsPerPage = 72;
    int pagesAcross = 1;
    int pagesDown = 1;
};

PageLayout computeLayout(const Scene &scene)
{
    PageLayout l;
    l.pageW = int(std::lround(210.0 / 25.4 * kDpi));
    l.pageH = int(std::lround(297.0 / 25.4 * kDpi));
    const int usable = l.pageW - 2 * kMargin - kFrameColW - kDialogueW - kCameraW - kMemoW;
    l.celsPerPage = std::max(1, usable / kCelW);
    const int maxRows = std::max(1, (l.pageH - kMargin - (kMargin + kInfoH + kHeaderH)) / kMinRowH);
    l.rowsPerPage = std::clamp(scene.timesheet.framesPerSheet / 2, 1, maxRows);
    const int cels = int(scene.outputDrawingLayers().size());
    l.pagesAcross = std::max(1, (cels + l.celsPerPage - 1) / l.celsPerPage);
    l.pagesDown = std::max(1, (scene.frameCount + l.rowsPerPage - 1) / l.rowsPerPage);
    return l;
}

SheetColors printColors()
{
    SheetColors c;
    c.paper = Qt::white;
    c.paperAlt = QColor(0xf3, 0xf3, 0xf3);
    c.text = QColor(0x11, 0x11, 0x11);
    c.dim = QColor(0x80, 0x80, 0x80);
    c.grid = QColor(0xd4, 0xd4, 0xd4);
    c.rule = QColor(0x90, 0x90, 0x90);
    c.heavy = QColor(0x20, 0x20, 0x20);
    c.hold = QColor(0x40, 0x40, 0x40);
    c.key = QColor(0xc0, 0x40, 0x20);
    c.breakdown = QColor(0x20, 0x60, 0xc0);
    c.inbetween = QColor(0x60, 0x60, 0x60);
    c.accent = QColor(0x20, 0x50, 0xa0);
    c.dialogueFill = QColor(0xf6, 0xf6, 0xf6);
    return c;
}

} // namespace

int timesheetPdfPageCount(const Scene &scene)
{
    const PageLayout l = computeLayout(scene);
    return l.pagesAcross * l.pagesDown;
}

bool exportTimesheetPdf(const Scene &scene, const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QPdfWriter writer(&file);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    writer.setResolution(kDpi);
    writer.setTitle(scene.cut.title.isEmpty() ? tr("Timesheet") : scene.cut.title);
    writer.setCreator(QStringLiteral("WiderPro"));

    const PageLayout L = computeLayout(scene);
    const SheetColors colors = printColors();
    const QVector<Layer *> cels = scene.outputDrawingLayers();
    const int fps = std::max(1, int(std::lround(scene.fps)));
    const int totalPages = L.pagesAcross * L.pagesDown;

    QPainter p(&writer);
    if (!p.isActive()) {
        if (error)
            *error = tr("Could not start the PDF writer.");
        return false;
    }

    const int tableTop = kMargin + kInfoH + kHeaderH;
    const int rowH = std::max(kMinRowH, (L.pageH - kMargin - tableTop) / L.rowsPerPage);

    QFont base = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    base.setPixelSize(std::max(10, int(rowH * 0.58)));
    QFont small = base;
    small.setPixelSize(std::max(8, int(rowH * 0.42)));
    QFont large = base;
    large.setPixelSize(std::max(14, int(rowH * 1.1)));
    large.setBold(true);

    int pageNo = 0;
    for (int down = 0; down < L.pagesDown; ++down) {
        for (int across = 0; across < L.pagesAcross; ++across) {
            if (pageNo > 0)
                writer.newPage();
            ++pageNo;
            const int f0 = down * L.rowsPerPage;
            const int f1 = std::min(scene.frameCount, f0 + L.rowsPerPage) - 1;
            const int c0 = across * L.celsPerPage;
            const int c1 = std::min(int(cels.size()), c0 + L.celsPerPage);
            const int celCount = c1 - c0;

            // --- Cut information block ---
            const int left = kMargin;
            const int right = L.pageW - kMargin;
            const QRect info(left, kMargin, right - left, kInfoH);
            p.setPen(QPen(colors.heavy, 3));
            p.setBrush(Qt::NoBrush);
            p.drawRect(info);
            p.setFont(large);
            p.drawText(QRect(info.left() + 14, info.top() + 8, info.width() - 28, 70),
                Qt::AlignVCenter | Qt::AlignLeft,
                scene.cut.title.isEmpty() ? tr("TIMESHEET") : scene.cut.title);
            const struct {
                QString label;
                QString value;
                int w;
            } cells[] = {
                { tr("EPISODE"), scene.cut.episode, 1 },
                { tr("SCENE"), scene.cut.scene, 1 },
                { tr("CUT"), scene.cut.cut, 1 },
                { tr("ARTIST"), scene.cut.artist, 2 },
                { tr("TIME"), secondsPlusFrames(scene.frameCount, scene.fps), 1 },
                { tr("SHEET"), QStringLiteral("%1 / %2").arg(pageNo).arg(totalPages), 1 },
            };
            int totalW = 0;
            for (const auto &c : cells)
                totalW += c.w;
            const int rowTopY = info.top() + 90;
            const int cellH = info.bottom() - rowTopY;
            p.setPen(QPen(colors.rule, 2));
            p.drawLine(info.left(), rowTopY, info.right(), rowTopY);
            int cx = info.left();
            for (const auto &c : cells) {
                const int w = info.width() * c.w / totalW;
                p.setPen(QPen(colors.rule, 2));
                if (cx > info.left())
                    p.drawLine(cx, rowTopY, cx, info.bottom());
                p.setFont(small);
                p.setPen(colors.dim);
                p.drawText(QRect(cx + 10, rowTopY + 4, w - 14, 40), Qt::AlignLeft | Qt::AlignVCenter,
                    c.label);
                p.setFont(base);
                p.setPen(colors.text);
                p.drawText(QRect(cx + 10, rowTopY + 44, w - 14, cellH - 48),
                    Qt::AlignLeft | Qt::AlignVCenter,
                    p.fontMetrics().elidedText(c.value, Qt::ElideRight, w - 20));
                cx += w;
            }

            // --- Column geometry ---
            struct Col {
                int x;
                int w;
            };
            const Col frameCol { left, kFrameColW };
            const Col dialogueCol { left + kFrameColW, kDialogueW };
            const int celX = dialogueCol.x + kDialogueW;
            const Col cameraCol { celX + celCount * kCelW, kCameraW };
            const Col memoCol { cameraCol.x + kCameraW, kMemoW };
            const int tableRight = memoCol.x + kMemoW;
            const int headTop = kMargin + kInfoH;

            // --- Column headers ---
            p.setBrush(colors.paperAlt);
            p.setPen(QPen(colors.heavy, 3));
            p.drawRect(QRect(left, headTop, tableRight - left, kHeaderH));
            p.setBrush(Qt::NoBrush);
            auto headerCell = [&](const Col &c, const QString &top, const QString &bottom) {
                p.setPen(colors.text);
                p.setFont(base);
                QFont bf = base;
                bf.setBold(true);
                p.setFont(bf);
                p.drawText(QRect(c.x, headTop + 6, c.w, kHeaderH / 2 - 4), Qt::AlignCenter, top);
                p.setFont(small);
                p.setPen(colors.dim);
                p.drawText(QRect(c.x + 4, headTop + kHeaderH / 2, c.w - 8, kHeaderH / 2 - 6),
                    Qt::AlignCenter, p.fontMetrics().elidedText(bottom, Qt::ElideRight, c.w - 12));
            };
            headerCell(frameCol, tr("FRAME"), QString());
            headerCell(dialogueCol, QStringLiteral("セリフ"), tr("Dialogue"));
            for (int i = 0; i < celCount; ++i) {
                headerCell({ celX + i * kCelW, kCelW }, TimesheetView::columnLetter(c0 + i),
                    cels[c0 + i]->name);
            }
            headerCell(cameraCol, QStringLiteral("カメラ"), tr("Camera"));
            headerCell(memoCol, QStringLiteral("メモ"), tr("Memo"));

            // --- Rows ---
            auto rowRect = [&](int frame, int x, int w) {
                return QRect(x, tableTop + (frame - f0) * rowH, w, rowH);
            };
            for (int f = f0; f <= f1; ++f) {
                const int y = tableTop + (f - f0) * rowH;
                const int rule = SheetGeometry { scene.timesheet.framesPerSheet, fps }.ruleAt(f);
                if (rule == 0 && (f - f0) % 2 == 1)
                    p.fillRect(QRect(left, y, tableRight - left, rowH), QColor(0xf8, 0xf8, 0xf8));
                p.setPen(QPen(rule == 2 ? colors.heavy : rule == 1 ? colors.rule : colors.grid,
                    rule == 2 ? 3 : 1));
                p.drawLine(left, y, tableRight, y);
                // Frame numbers; seconds + frames at every second.
                p.setFont(small);
                p.setPen(rule == 2 ? colors.text : colors.dim);
                p.drawText(rowRect(f, frameCol.x, frameCol.w - 14), Qt::AlignVCenter | Qt::AlignRight,
                    QString::number(f + 1));
                if (rule == 2) {
                    QFont bf = small;
                    bf.setBold(true);
                    p.setFont(bf);
                    p.setPen(colors.text);
                    p.drawText(rowRect(f, frameCol.x + 8, 70), Qt::AlignVCenter | Qt::AlignLeft,
                        secondsFramesLabel(f, fps));
                }
            }
            p.setPen(QPen(colors.heavy, 3));
            const int bottomY = tableTop + (f1 - f0 + 1) * rowH;
            p.drawLine(left, bottomY, tableRight, bottomY);

            // Dialogue
            p.setFont(base);
            for (const DialogueEntry &d : scene.timesheet.dialogue) {
                const int a = std::max(d.start, f0);
                const int b = std::min(d.end, f1);
                if (a <= b)
                    paintDialogue(p, d, a, b, dialogueCol.x, dialogueCol.w,
                        [&](int f) { return rowRect(f, dialogueCol.x, dialogueCol.w); }, colors);
            }
            // Cels
            for (int i = 0; i < celCount; ++i) {
                const Layer &l = *cels[c0 + i];
                const int x = celX + i * kCelW;
                p.setFont(base);
                for (int f = f0; f <= f1; ++f)
                    paintCelCell(p, l, f, rowRect(f, x, kCelW), colors, false);
                // Charts map frames to page-relative y; keep them inside this page's rows.
                p.save();
                p.setClipRect(QRect(x, tableTop, kCelW, (f1 - f0 + 1) * rowH));
                for (const InbetweenChart &ch : l.charts)
                    paintChart(p, l, ch, x + kCelW - kScale * (kCelNoteWidth + kCelChartWidth),
                        [&](int f) { return rowRect(f, x, kCelW); }, colors, false, kScale);
                p.restore();
            }
            // Camera and memo notes
            p.setFont(small);
            p.setPen(colors.text);
            for (int f = f0; f <= f1; ++f) {
                auto cam = scene.timesheet.cameraNotes.constFind(f);
                if (cam != scene.timesheet.cameraNotes.constEnd())
                    p.drawText(rowRect(f, cameraCol.x + 8, cameraCol.w - 12),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p.fontMetrics().elidedText(cam.value(), Qt::ElideRight, cameraCol.w - 14));
                auto memo = scene.timesheet.memos.constFind(f);
                if (memo != scene.timesheet.memos.constEnd())
                    p.drawText(rowRect(f, memoCol.x + 8, memoCol.w - 12),
                        Qt::AlignVCenter | Qt::AlignLeft,
                        p.fontMetrics().elidedText(memo.value(), Qt::ElideRight, memoCol.w - 14));
            }

            // Vertical column lines last, on top.
            p.setPen(QPen(colors.rule, 2));
            const int ty = tableTop;
            for (int x : { dialogueCol.x, celX, cameraCol.x, memoCol.x })
                p.drawLine(x, headTop, x, bottomY);
            for (int i = 1; i < celCount; ++i)
                p.drawLine(celX + i * kCelW, headTop, celX + i * kCelW, bottomY);
            p.setPen(QPen(colors.heavy, 3));
            p.drawLine(left, headTop, left, bottomY);
            p.drawLine(tableRight, headTop, tableRight, bottomY);
            p.drawLine(left, ty, tableRight, ty);
        }
    }
    p.end();
    file.close();
    return true;
}

} // namespace wp
