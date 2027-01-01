#pragma once

#include <QString>

class QWidget;

namespace wp::kit {

// A small drawing under the tooltip, for what is hard to say in words.
// `picture` is a file in resources/icons/tips without ".svg"; empty removes it.
// The preference "interface/tipPictures" switches all of them off.
void setTipPicture(QWidget *widget, const QString &picture);

// The tooltip as it is shown: the text, with the picture under it.
QString tipWithPicture(const QString &text, const QString &picture);

} // namespace wp::kit
