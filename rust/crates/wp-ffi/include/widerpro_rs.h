// What the Qt application calls in the Rust library (rust/crates/wp-ffi).
#pragma once

#include <stddef.h>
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

// Finds the grey picture `what` (tw x th) inside `area` (w x h), both rows
// without gaps. out: left, top (between pixels) and likeness -1..1. `pull`
// prefers places near (expect_x, expect_y). 0: nothing to compare.
int32_t wp_track_find(const uint8_t *area, int32_t w, int32_t h, const uint8_t *what, int32_t tw,
    int32_t th, float expect_x, float expect_y, float pull, float *out);

/* Mean of the pixels around each one, in place: rx pixels to both sides, ry up
 * and down (0 to 1000), several times over. Edges repeat. Rows are `stride`
 * pixels apart. Uses all cores and the fastest instructions of the processor.
 * 0: the numbers do not fit. */
int32_t wp_box_blur(uint32_t *pixels, int32_t stride, int32_t w, int32_t h, int32_t rx, int32_t ry,
    int32_t passes);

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

// The project file (rust/crates/wp-project): compressed chunks, written beside
// the old file and moved over it at the end.
typedef struct WpPart {
    int32_t kind; // 0 bytes, 1 numbers, 2 pixels
    uint32_t a, b; // Numbers: b per row. Pixels: width, height
    const void *data; // Bytes, doubles or 32-bit pixels
    uint64_t len; // Bytes; numbers: how many; pixels: bytes from row to row
} WpPart;
typedef struct WpEntry { // Where a chunk lies in its file
    int32_t kind;
    uint64_t offset, stored, raw;
    uint32_t crc;
} WpEntry;
typedef struct WpError {
    int32_t code; // 1 disk full, 2 not allowed, 3 newer, 4 damaged, 5 exists, 6 other
    char text[200];
} WpError;
typedef struct WpPacked WpPacked; // A compressed chunk
typedef struct WpWriter WpWriter;
typedef struct WpReader WpReader;
typedef struct WpChunk WpChunk;

// Paths are UTF-8. `error` may be null.
WpPacked *wp_packed_new(const WpPart *parts, int32_t count, WpError *error);
void wp_packed_free(WpPacked *packed);
WpWriter *wp_writer_new(const char *path, WpError *error);
// The number of the new chunk; -2 on error.
int64_t wp_writer_add(WpWriter *writer, int32_t kind, const WpPacked *packed, WpError *error);
// The same for a chunk copied from another file; -1 when that does not hold it.
int64_t wp_writer_copy(WpWriter *writer, const char *source, const WpEntry *entry, WpError *error);
int32_t wp_writer_entry(const WpWriter *writer, uint32_t index, WpEntry *out);
// Frees the writer. Returns 1 when the file is in place.
int32_t wp_writer_finish(WpWriter *writer, int32_t keep_existing, WpError *error);
void wp_writer_free(WpWriter *writer); // Gives up
WpReader *wp_reader_open(const char *path, WpError *error);
uint32_t wp_reader_count(const WpReader *reader);
int32_t wp_reader_entry(const WpReader *reader, uint32_t index, WpEntry *out);
// Reads, checks and unpacks; several threads may do this at once.
WpChunk *wp_reader_read(const WpReader *reader, uint32_t index, WpError *error);
void wp_reader_free(WpReader *reader);
int32_t wp_chunk_part(const WpChunk *chunk, uint32_t index, WpPart *out);
void wp_chunk_free(WpChunk *chunk);

// The inner loops of the brush engine (rust/crates/wp-brush). Rows of a mask
// lie one after another. Pixel (x, y) of a mask is pixel (left + x, top + y)
// of the canvas grid, in which the stamp is centred on (cx, cy).
typedef struct WpRound {
    int32_t left, top;
    float cx, cy, cos, sin, inv_rx, inv_ry;
    float top_r; // Outer radius in tip radii
    float inv_ramp, hardness;
    int32_t soft_edge, antialias;
} WpRound;
typedef struct WpTip {
    int32_t left, top;
    float cx, cy, cos, sin, roundness;
    float half_w, half_h; // Half of the stamp in canvas pixels
    float to_x, to_y; // Picture pixels for one canvas pixel
    int32_t antialias, flip_x, flip_y;
} WpTip;
typedef struct WpInk {
    float r, g, b, a; // Premultiplied colour of the stamp, 0..255
    float alpha, cap, flow;
    int32_t mode; // 0 normal, 1 behind, 2 erase
    uint32_t rgb; // 0xffRRGGBB, for strokes of many colours
} WpInk;
void wp_brush_round_mask(float *mask, int32_t width, int32_t height, const WpRound *stamp);
void wp_brush_tip_mask(float *mask, int32_t width, int32_t height, const WpTip *stamp,
    const uint8_t *pixels, int32_t columns, int32_t rows, int32_t stride);
// Raises the coverage of `count` pixels by the mask, towards the ceiling of
// the ink, and lays the stroke over `orig`. `rgb` may be null.
void wp_brush_compose(uint32_t *out, const float *mask, float *cov, const uint32_t *orig,
    uint32_t *rgb, int32_t count, const WpInk *ink);
// Paper grain on a run of the mask: `grain` are the greys under it, 0..1.
// Mode 0 multiplies, 1 subtracts, 2 is hard.
void wp_brush_grain(float *mask, const float *grain, int32_t count, float strength, int32_t mode);
// Adds the colour under the mask, weighted by it: red, green, blue, alpha, weight.
void wp_brush_colour_sums(const float *mask, const uint32_t *pixels, int32_t count, double sums[5]);

// Trace tightly packed RGBA premultiplied pixels. All lengths are in source pixels.
typedef struct WpTraceOptions {
    uint32_t what, specks, gap, separate; // what: 1 lines, 2 areas, 3 both
    float tolerance, smooth; // 0.05..10 px, 0..1
} WpTraceOptions;
typedef struct WpTracePoint {
    float x, y, width;
} WpTracePoint;
// Kind 0/1: open/closed stroke, a curve through its points; 4/5: the same with
// sharp bends, straight from point to point. 2: first ring of a fill, 3: another ring
// (odd-even). A ring starts with a move then groups of three cubic points.
// The callback borrows the points until return. Return zero to stop.
typedef int32_t (*WpTraceSink)(void *context, uint32_t kind, uint32_t argb,
    const WpTracePoint *points, size_t count);
// 1 success, 0 stopped by sink, -1 invalid input, complexity limit or failure.
int32_t wp_trace_rgba(const uint8_t *pixels, size_t bytes, int32_t width, int32_t height,
    const WpTraceOptions *options, void *context, WpTraceSink sink);

#ifdef __cplusplus
}
#endif
