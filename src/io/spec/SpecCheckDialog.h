#pragma once

#include <QString>

class QWidget;

namespace wp {

class Document;

// When "check before export" is on (Preferences "spec/checkBeforeExport"), runs the chosen
// preset on the document and, if anything is wrong, shows the checker with Continue / Cancel.
// Returns false when the user cancels. Always true when the check is off or finds nothing.
bool specGateAllows(Document *doc, QWidget *parent);

} // namespace wp
