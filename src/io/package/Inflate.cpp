#include "Inflate.h"

#include <algorithm>
#include <iterator>

namespace wp::io {
namespace {
// Minimal zlib inflate with a hard output cap (a hostile stream cannot expand
// beyond maxOut; qUncompress has no such bound).
struct Bits {
    const unsigned char *p;
    qint64 n;
    qint64 pos = 0;
    quint32 buf = 0;
    int cnt = 0;
    bool eof = false;
    int get(int need)
    {
        while (cnt < need) {
            if (pos >= n) {
                eof = true;
                return 0;
            }
            buf |= quint32(p[pos++]) << cnt;
            cnt += 8;
        }
        const int v = int(buf & ((1u << need) - 1));
        buf >>= need;
        cnt -= need;
        return v;
    }
};

struct Huff {
    short count[16] = {};
    short symbol[320] = {};
    bool build(const unsigned char *len, int n)
    {
        std::fill(std::begin(count), std::end(count), short(0));
        for (int i = 0; i < n; ++i)
            ++count[len[i]];
        int left = 1;
        for (int l = 1; l < 16; ++l) {
            left = (left << 1) - count[l];
            if (left < 0)
                return false;
        }
        short offs[16];
        offs[1] = 0;
        for (int l = 1; l < 15; ++l)
            offs[l + 1] = short(offs[l] + count[l]);
        for (int i = 0; i < n; ++i)
            if (len[i])
                symbol[offs[len[i]]++] = short(i);
        return true;
    }
    int decode(Bits &b) const
    {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= b.get(1);
            if (b.eof)
                return -1;
            const int c = count[l];
            if (code - c < first)
                return symbol[index + (code - first)];
            index += c;
            first += c;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

bool inflateBlock(Bits &b, QByteArray &out, qint64 maxOut, const Huff &lit, const Huff &dist)
{
    static const short lbase[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
        59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short lext[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
        4, 5, 5, 5, 5, 0 };
    static const short dbase[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
        513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short dext[] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
        10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = lit.decode(b);
        if (sym < 0)
            return false;
        if (sym < 256) {
            if (out.size() >= maxOut)
                return false;
            out.append(char(sym));
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29)
                return false;
            const int len = lbase[sym] + b.get(lext[sym]);
            const int ds = dist.decode(b);
            if (ds < 0 || ds >= 30)
                return false;
            const int d = dbase[ds] + b.get(dext[ds]);
            if (b.eof || d > out.size() || out.size() + len > maxOut)
                return false;
            for (int i = 0; i < len; ++i)
                out.append(out[out.size() - d]);
        }
    }
}

}

bool inflateRaw(const char *z, qint64 n, qint64 maxOut, QByteArray *out, bool exact)
{
    out->clear();
    Bits b { reinterpret_cast<const unsigned char *>(z), n };
    out->reserve(int(maxOut));
    int last = 0;
    do {
        last = b.get(1);
        const int type = b.get(2);
        if (b.eof)
            return false;
        if (type == 0) {
            b.buf = 0;
            b.cnt = 0;
            if (b.pos + 4 > b.n)
                return false;
            const int len = b.p[b.pos] | (b.p[b.pos + 1] << 8);
            const int nlen = b.p[b.pos + 2] | (b.p[b.pos + 3] << 8);
            b.pos += 4;
            if (len != (~nlen & 0xffff) || b.pos + len > b.n || out->size() + len > maxOut)
                return false;
            out->append(reinterpret_cast<const char *>(b.p + b.pos), len);
            b.pos += len;
        } else if (type == 1 || type == 2) {
            Huff lit, dist;
            unsigned char lengths[320] = {};
            if (type == 1) {
                int i = 0;
                for (; i < 144; ++i) lengths[i] = 8;
                for (; i < 256; ++i) lengths[i] = 9;
                for (; i < 280; ++i) lengths[i] = 7;
                for (; i < 288; ++i) lengths[i] = 8;
                lit.build(lengths, 288);
                unsigned char dl[30];
                std::fill(std::begin(dl), std::end(dl), (unsigned char)5);
                dist.build(dl, 30);
            } else {
                const int nlen = b.get(5) + 257, ndist = b.get(5) + 1, ncode = b.get(4) + 4;
                if (b.eof || nlen > 286 || ndist > 30)
                    return false;
                static const unsigned char order[19]
                    = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
                unsigned char cl[19] = {};
                for (int i = 0; i < ncode; ++i)
                    cl[order[i]] = (unsigned char)b.get(3);
                Huff ch;
                if (b.eof || !ch.build(cl, 19))
                    return false;
                int idx = 0;
                while (idx < nlen + ndist) {
                    const int sym = ch.decode(b);
                    if (sym < 0)
                        return false;
                    if (sym < 16) {
                        lengths[idx++] = (unsigned char)sym;
                    } else {
                        int rep, val = 0;
                        if (sym == 16) {
                            if (idx == 0)
                                return false;
                            val = lengths[idx - 1];
                            rep = 3 + b.get(2);
                        } else if (sym == 17) {
                            rep = 3 + b.get(3);
                        } else {
                            rep = 11 + b.get(7);
                        }
                        if (b.eof || idx + rep > nlen + ndist)
                            return false;
                        while (rep--)
                            lengths[idx++] = (unsigned char)val;
                    }
                }
                if (lengths[256] == 0 || !lit.build(lengths, nlen) || !dist.build(lengths + nlen, ndist))
                    return false;
            }
            if (!inflateBlock(b, *out, maxOut, lit, dist) || b.eof)
                return false;
        } else {
            return false;
        }
    } while (!last);
    return !exact || b.pos == b.n;
}

bool inflateCapped(const char *z, qint64 n, qint64 maxOut, QByteArray *out)
{
    out->clear();
    if (n < 3 || (((unsigned char)z[0] & 0x0f) != 8) || ((((unsigned char)z[0] << 8) | (unsigned char)z[1]) % 31) != 0
        || ((unsigned char)z[1] & 0x20))
        return false;
    return inflateRaw(z + 2, n - 2, maxOut, out, false);
}
}
