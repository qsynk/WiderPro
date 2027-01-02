#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// The shot's node graph for connected clients:
//   node+ TYPE [NAME] [layer=ID of=n1,n2 key=value INPUT=nID into=nID]
//                                                    a new node: its id comes back
//   node ID [key=value name=TEXT off on delete] [@frame]
//   link FROM TO [below|above|mask|picture|1-4]
//   unlink TO [input]
//   nodes make|remove|tidy|look NAME
bool isNodeOperation(const QString &verb);
// `frame` is where @frame is not given and keys are set.
Reply nodeOperation(const AppContext &ctx, const QString &line, int frame);
// `wp_get nodes`: a line a node, from `offset` on.
Reply listNodes(Document &doc, int offset);

} // namespace wp::agent
