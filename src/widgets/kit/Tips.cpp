#include "widgets/kit/Tips.h"

#include "app/Preferences.h"
#include "app/Theme.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QBuffer>
#include <QFile>
#include <QHelpEvent>
#include <QImage>
#include <QPalette>
#include <QPainter>
#include <QPointer>
#include <QSvgRenderer>
#include <QToolTip>
#include <QWidget>

namespace wp::kit {

namespace {

    class TipFilter : public QObject {
    public:
        using QObject::QObject;

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() != QEvent::ToolTip)
                return false;
            auto *widget = qobject_cast<QWidget *>(watched);
            const QString picture = widget ? widget->property("wpTipPicture").toString() : QString();
            if (picture.isEmpty()
                || !Preferences::instance()->value("interface/tipPictures", true).toBool())
                return false;
            QToolTip::showText(static_cast<QHelpEvent *>(event)->globalPos(),
                tipWithPicture(widget->toolTip(), picture), widget);
            return true;
        }
    };

} // namespace

QString tipWithPicture(const QString &text, const QString &picture)
{
    QFile file(QStringLiteral(":/icons/tips/%1.svg").arg(picture));
    if (!file.open(QIODevice::ReadOnly))
        return text;
    QByteArray svg = file.readAll();
    // Drawn in the text colour of the theme.
    svg.replace("currentColor", QToolTip::palette().color(QPalette::ToolTipText).name().toLatin1());
    QSvgRenderer renderer(svg);
    const QSize size(px(144), px(72));
    QImage image(size * 2, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        renderer.render(&painter);
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    QString words = text.toHtmlEscaped();
    words.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    return QStringLiteral("<qt>%1<br><img width=\"%2\" height=\"%3\" src=\"data:image/png;base64,%4\"></qt>")
        .arg(words)
        .arg(size.width())
        .arg(size.height())
        .arg(QString::fromLatin1(png.toBase64()));
}

void setTipPicture(QWidget *widget, const QString &picture)
{
    static QPointer<TipFilter> filter;
    if (!filter && qApp) {
        filter = new TipFilter(qApp);
        qApp->installEventFilter(filter);
    }
    widget->setProperty("wpTipPicture", picture);
}

} // namespace wp::kit
