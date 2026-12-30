// What the Qt application calls in the Rust library (rust/crates/wp-ffi).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// How a picture lies on the stage.
typedef struct WpFxView {
    double ppu; // Pixels in one stage unit
    double to_pixel[6]; // m11 m12 m21 m22 dx dy, as in QTransform
    double frame; // From 0
    double fps;
    int32_t keep_alpha; // Not 0: the result stays inside the art
} WpFxView;

// All effects as JSON. The text lives as long as the program.
const char *wp_fx_catalog(void);

// Changes `pixels` (0xAARRGGBB, premultiplied, rows without gaps). `values` are
// the parameters in the order of the catalogue; a colour is its 0xAARRGGBB
// number. Returns 1 when done, 0 when the application draws this effect
// itself, -1 for wrong arguments or an internal error. The picture is
// unchanged unless the result is 1.
int32_t wp_fx_apply(int32_t kind, uint32_t *pixels, int32_t width, int32_t height,
    const double *values, int32_t count, const WpFxView *view);

// How many pixels the effect can carry colour away from the art, or -1 when
// it needs the complete picture.
double wp_fx_reach(int32_t kind, const double *values, int32_t count, const WpFxView *view);

// 1 when the effect changes from frame to frame without keyframes.
int32_t wp_fx_moves(int32_t kind, const double *values, int32_t count);

#ifdef __cplusplus
}
#endif
