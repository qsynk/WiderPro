#pragma once

#include "agent/Wpl.h"

namespace wp::agent {

// `check` and `wp_get check [FRAME]`: what is usually wrong with a picture, a
// short line each: objects outside the page, art that is not seen, outlines
// with a gap, balloons whose words do not fit. Only the one frame is looked
// at, so a huge project takes no longer than a small one.
Reply checkPicture(Document &doc, const QString &words);

} // namespace wp::agent
