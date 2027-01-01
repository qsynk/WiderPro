#pragma once

#include "lettering/Typeset.h"

#include <functional>

namespace wp {
class OptionsForm;

// The rows for a font, the same in the text tool and the balloon tool.
// `changed(true)` while a slider is still being dragged.
void addLetterRows(OptionsForm &form, lettering::TextStyle &style,
    const std::function<void(bool more)> &changed);

} // namespace wp
