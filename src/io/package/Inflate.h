#pragma once

#include <QByteArray>

namespace wp::io {
// ZIP carries raw DEFLATE. A zlib stream also has a header and trailing checksum.
bool inflateRaw(const char *z, qint64 n, qint64 maxOut, QByteArray *out, bool exact = true);
bool inflateCapped(const char *z, qint64 n, qint64 maxOut, QByteArray *out);
}
