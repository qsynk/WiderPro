#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// Symbols for connected clients:
//   sym+ NAME [of=ID,ID]      the current layer (or those) become a symbol
//   sym NAME at X Y [scale=1 turn=0 flip loop|once|swing|hold=F speed=1 from=1]
// A name of a symbol that comes with the program brings that one.
bool isSymbolOperation(const QString &verb);
// X and Y are on the page: 0..grid both ways, as marks are.
Reply symbolOperation(const AppContext &ctx, const QString &line, int frame, double grid);
// `wp_get symbols`: one short line a symbol, from `offset` on.
Reply listSymbols(Document &doc, int offset);

} // namespace wp::agent
