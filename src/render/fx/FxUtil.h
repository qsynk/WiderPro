#pragma once

#include <QColor>
#include <QImage>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>

namespace wp::fx {

// ---- Hash noise (deterministic, platform independent) ---------------------

inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

inline uint32_t hash2(int32_t x, int32_t y, uint32_t seed = 0)
{
    return hash32(uint32_t(x) * 0x9E3779B1U ^ hash32(uint32_t(y) + seed * 0x85EBCA6BU + 0x1234567U));
}

inline uint32_t hash3(int32_t x, int32_t y, int32_t z, uint32_t seed = 0)
{
    return hash32(hash2(x, y, seed) + uint32_t(z) * 0xC2B2AE35U);
}

// Uniform in [0, 1).
inline float unit(uint32_t h)
{
    return float(h >> 8) * (1.0f / 16777216.0f);
}

inline float rand01(uint32_t seed, uint32_t index, uint32_t salt = 0)
{
    return unit(hash32(hash32(seed * 0x9E3779B1U + salt) ^ (index * 0x85EBCA6BU + 0x27D4EB2FU)));
}

inline float fade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

// 2D value noise in [0, 1].
float valueNoise(float x, float y, uint32_t seed);
// 3D value noise in [0, 1] (z is e.g. time).
float valueNoise3(float x, float y, float z, uint32_t seed);

// ---- Image helpers ----------------------------------------------------------

// Makes sure the image is premultiplied ARGB (detaches if converted).
void ensurePremultiplied(QImage &image);

// Runs fn(y0, y1) over row chunks on the thread pool.
void parallelRows(int height, const std::function<void(int, int)> &fn);
// Runs fn(x0, x1) over column bands.
void parallelBands(int width, int bandWidth, const std::function<void(int, int)> &fn);

// Blur with the given extent in pixels (three box passes ~ gaussian). Edge pixels repeat beyond the image.
void blur(QImage &image, double radiusPx);

// Box blur with the exact per-pass radii (horizontal, vertical), `passes` times.
void boxBlur(QImage &image, int radiusX, int radiusY, int passes);

inline int clamp255(int v)
{
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

// (a * b) / 255 rounded, for a, b in 0..255.
inline int mul255(int a, int b)
{
    const int t = a * b + 128;
    return (t + (t >> 8)) >> 8;
}

} // namespace wp::fx
