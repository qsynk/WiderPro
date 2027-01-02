#pragma once
#include "agent/Wpl.h"
namespace wp::agent {
bool isRigOperation(const QString &verb);
Reply rigOperation(Document &doc, const QString &line, int frame, double grid);
QString describeRig(const Document &doc);
QString rigHelp();
}
