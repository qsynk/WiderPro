#include "agent/Ids.h"

#include "agent/Journal.h"
#include "core/Document.h"

#include <QHash>

#include <algorithm>

namespace wp::agent::ids {
namespace {

    class Numbers : public QObject {
    public:
        static Numbers *of(const Document &doc)
        {
            auto *owner = const_cast<Document *>(&doc);
            for (QObject *child : owner->children())
                if (auto *numbers = dynamic_cast<Numbers *>(child))
                    return numbers;
            return new Numbers(owner);
        }

        int number(Uid uid)
        {
            int &n = m_numbers[uid];
            if (!n) {
                m_uids << uid;
                n = int(m_uids.size());
                // A recording has the scripts, which use these numbers.
                if (auto *journal = Journal::active(m_doc))
                    journal->note(QStringLiteral("id %1 %2").arg(n).arg(uid));
            }
            return n;
        }

        Uid uid(quint64 number) const
        {
            return number >= 1 && number <= quint64(m_uids.size()) ? m_uids[qsizetype(number - 1)] : 0;
        }

    private:
        explicit Numbers(Document *doc)
            : QObject(doc)
            , m_doc(doc)
        {
            connect(doc, &Document::projectReplaced, this, [this]() {
                m_numbers.clear();
                m_uids.clear();
            });
        }

        Document *m_doc;
        QHash<Uid, int> m_numbers;
        QVector<Uid> m_uids;
    };

} // namespace

QString of(const Document &doc, Uid uid)
{
    return QString::number(Numbers::of(doc)->number(uid));
}

QString layer(const Document &doc, Uid uid)
{
    return QLatin1Char('L') + of(doc, uid);
}

QString ranges(const Document &doc, const QVector<Uid> &uids)
{
    QVector<int> n;
    n.reserve(uids.size());
    Numbers *numbers = Numbers::of(doc);
    for (const Uid uid : uids)
        n << numbers->number(uid);
    std::sort(n.begin(), n.end());
    n.erase(std::unique(n.begin(), n.end()), n.end());
    QStringList out;
    for (qsizetype i = 0; i < n.size();) {
        qsizetype j = i;
        while (j + 1 < n.size() && n[j + 1] == n[j] + 1)
            ++j;
        out << (i == j ? QString::number(n[i]) : QStringLiteral("%1-%2").arg(n[i]).arg(n[j]));
        i = j + 1;
        if (out.size() >= 24 && i < n.size()) {
            out << QStringLiteral("... (%1 in all, tag or last)").arg(n.size());
            break;
        }
    }
    return out.join(QLatin1Char(','));
}

Uid find(const Document &doc, const QString &text)
{
    bool ok = false;
    const quint64 n = (text.startsWith(QLatin1Char('L')) ? text.mid(1) : text).toULongLong(&ok);
    if (!ok)
        return 0;
    // Complete ones are random numbers of 64 bits, so these cannot meet.
    const Uid uid = Numbers::of(doc)->uid(n);
    return uid ? uid : n > 0xffffffffu ? Uid(n) : 0;
}

} // namespace wp::agent::ids
