#pragma once

#include <QString>

namespace wp {

class Document;
class ToolManager;

// Nine places that keep a tool together with its brush, colour, size and
// opacity, so that one key brings all of them back.
constexpr int kToolSlotCount = 9;

void storeToolSlot(int number, const Document &doc, const ToolManager &tools); // 1..9
// False when nothing is kept there or its tool is gone.
bool recallToolSlot(int number, Document &doc, ToolManager &tools);
// "Brush, G-pen, 8 px", or empty.
QString toolSlotSummary(int number, const ToolManager &tools);

} // namespace wp
