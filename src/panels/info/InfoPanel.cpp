// What the project is made of and how long it has been worked on (G78).

#include "app/SessionState.h"
#include "core/Document.h"
#include "core/Layer.h"
#include "core/Scene.h"
#include "panels/PanelRegistry.h"

#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QTimer>
#include <QWidget>

namespace wp {

namespace {

    class InfoPanel final : public QWidget {
        Q_DECLARE_TR_FUNCTIONS(wp::InfoPanel)

    public:
        InfoPanel(Document *doc, QWidget *parent)
            : QWidget(parent)
            , m_doc(doc)
        {
            setObjectName(QStringLiteral("infoPanel"));
            auto *form = new QFormLayout(this);
            form->setContentsMargins(10, 8, 10, 8);
            const auto row = [this, form](const char *name, const QString &label) {
                auto *value = new QLabel(this);
                value->setObjectName(QLatin1String(name));
                value->setWordWrap(true);
                auto *title = new QLabel(label, this);
                title->setProperty("dim", true);
                form->addRow(title, value);
                return value;
            };
            m_size = row("size", tr("Canvas"));
            m_length = row("length", tr("Length"));
            m_layers = row("layers", tr("Layers"));
            m_file = row("file", tr("File"));
            m_work = row("work", tr("Worked on"));
            // Looked at now and then: nothing here needs to be instant.
            auto *timer = new QTimer(this);
            connect(timer, &QTimer::timeout, this, [this] {
                if (isVisible())
                    refresh();
            });
            timer->start(2000);
            refresh();
        }

    protected:
        void showEvent(QShowEvent *event) override
        {
            refresh();
            QWidget::showEvent(event);
        }

    private:
        void refresh()
        {
            const Scene &s = m_doc->scene();
            m_size->setText(QStringLiteral("%1 \u00d7 %2").arg(s.width).arg(s.height));
            m_length->setText(tr("%1 frames, %2 fps").arg(s.frameCount).arg(s.fps));
            int drawings = 0;
            const auto layers = s.drawingLayers();
            for (const Layer *l : layers)
                drawings += int(l->drawings.size());
            m_layers->setText(tr("%1, with %2 drawings").arg(layers.size()).arg(drawings));
            const QFileInfo file(m_doc->filePath());
            m_file->setText(m_doc->filePath().isEmpty() || !file.exists()
                    ? tr("Not saved yet")
                    : QStringLiteral("%1 (%2)").arg(file.fileName(), QLocale().formattedDataSize(file.size())));
            m_work->setText(WorkClock::text(workedSeconds(*m_doc)));
        }

        Document *m_doc;
        QLabel *m_size, *m_length, *m_layers, *m_file, *m_work;
    };

} // namespace

} // namespace wp

WP_REGISTER_PANEL({ "info", QT_TRANSLATE_NOOP("wp::Panels", "Information"), Qt::RightDockWidgetArea,
    false, 61, "quick", [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * {
        return new wp::InfoPanel(ctx.doc, parent);
    } })
