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

// The pixels of one undo step: what differs between two pictures of the same
// size (0xAARRGGBB, `stride` pixels from row to row), small.
typedef struct WpPatch WpPatch;

// Null for wrong arguments.
WpPatch *wp_patch_new(const uint32_t *before, int32_t before_stride, const uint32_t *after,
    int32_t after_stride, int32_t width, int32_t height);
// Turns the picture into the one after (1) or before (0) the step. Returns 1,
// or 0 when it could not be done; the picture is unchanged then.
int32_t wp_patch_apply(const WpPatch *patch, uint32_t *pixels, int32_t stride, int32_t width,
    int32_t height, int32_t after);
int64_t wp_patch_bytes(const WpPatch *patch);
void wp_patch_free(WpPatch *patch);

// How much memory all undo steps together may use. The oldest ones above that
// move to a file in `dir` (null: the system's folder for temporary files),
// which disappears with the program.
void wp_undo_budget(int64_t bytes, const char *dir);
int64_t wp_undo_usage(int32_t disk);

#ifdef __cplusplus
}
#endif
