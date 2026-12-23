#pragma once
#include "Scanner.h"
#include "core/Types.h"

#include <QImage>
#include <QVector>

namespace wp {
class Document;
namespace scan {
    struct Plan {
        Uid layer = 0;
        quint64 revision = 0;
        int start = 0;
        int hold = 1;
        int limit = 1;
        bool feeder = false;
        bool fit = true;
    };
    struct Batch {
        QVector<QImage> pages;
        int received = 0;
        QString error;
        QString warning; // Why a usable batch is incomplete.
        bool cancelled = false;
        bool ready() const { return !cancelled && error.isEmpty() && !pages.isEmpty(); }
    };
    QString describe(Result result);
    Plan target(const Document &doc);
    QString validate(const Document &doc, const Plan &plan);
    Batch acquire(Scanner &scanner, const std::string &id, const Plan &plan,
        const std::atomic_bool &cancel, const std::function<void(int)> &progress = { });
    // An unset crop keeps each complete page. Coordinates are native pixels.
    Batch prepare(Batch batch, const QRect &crop, bool skipWhite, const std::atomic_bool &cancel);
    QString commit(Document &doc, const Plan &plan, const Batch &batch);
}
}
