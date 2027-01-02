// What the Qt application calls in the Rust library (rust/crates/wp-ffi).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Colour tools. Tightly packed premultiplied 0xAARRGGBB. Arrays must not
// overlap. n counts pixels. Status is 1 on success, 0 on invalid input.
// Spaces: sRGB, linear, Lab, LCh, OKLab, HSV, CMYK. Hue in degrees.
// RGB, ink amounts, saturation and value are fractions.
int32_t wp_colour_convert(uint32_t src, uint32_t dst, double v[4]);
double wp_colour_distance(uint32_t a, uint32_t b);
uint32_t wp_colour_mix(uint32_t a, uint32_t b, double t);
uint32_t wp_colour_average(const uint32_t *src, size_t n);
size_t wp_colour_palette(const uint32_t *src, size_t n, uint32_t *out, size_t capacity);
// Flags 1 match palette, 2 keep skin, 4 keep dark lines.
int32_t wp_colour_transfer(uint32_t *dst, size_t n, const uint32_t *reference, size_t count,
    double strength, uint32_t flags);
int32_t wp_colour_shade(const uint32_t *src, size_t n, size_t width, double angle, size_t steps,
    int32_t soft, uint32_t *dark, uint32_t *light);
// Flags 1 darkest, 2 all similar, 4 outside. out is n bytes, 255 selected,
// 2 gap helper, 0 elsewhere. seed is a pixel offset.
int32_t wp_colour_fill(const uint32_t *src, size_t n, size_t width, size_t seed,
    uint8_t tolerance, size_t gap, uint32_t flags, uint8_t *out);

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

// Zoom or spin blur of `pixels` around (cx, cy) in pixels: with `spin`,
// `extent` is the angle of the arc in radians, otherwise the share of the
// distance to the centre that is covered. At least `samples` places for each
// pixel. Returns 1, or -1 when the call is wrong.
int32_t wp_fx_centre_blur(uint32_t *pixels, int32_t width, int32_t height, double cx, double cy,
    int32_t spin, double extent, int32_t samples);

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

// Sound. Positions count 48 kHz stereo frames, end points are exclusive.
// All arrays belong to the caller. Keep sources alive during each call.
typedef struct WpSound WpSound;
typedef struct WpPeak { int16_t low, high; uint16_t rms; } WpPeak;
typedef struct WpSpeech { uint16_t rms, shape; } WpSpeech;
typedef struct WpSoundKey { uint64_t at; uint32_t gain; } WpSoundKey;
typedef struct WpSoundClip {
    const WpSound *source;
    uint64_t start, from, to, fade_in, fade_out;
    uint64_t fade_in_offset, fade_out_offset;
    const WpSoundKey *keys; // Sorted by source position
    int32_t key_count;
    uint32_t gain; // Thousandths
} WpSoundClip;
typedef struct WpSoundTrack {
    const WpSoundClip *clips;
    int32_t count;
    uint32_t gain;
    int32_t mute, solo;
} WpSoundTrack;
WpSound *wp_sound_decode(const uint8_t *bytes, int64_t length, WpError *error);
void wp_sound_free(const WpSound *source);
uint64_t wp_sound_frames(const WpSound *source);
WpPeak wp_sound_peak(const WpSound *source, uint64_t from, uint64_t to);
// Writes frames * 2 interleaved values. Returns 1 on success.
int32_t wp_sound_mix(const WpSoundTrack *tracks, int32_t count, uint64_t first,
    int16_t *stereo, int32_t frames);
// One picture frame of mixed audio. Shapes in order: closed, small, open, wide, round, teeth.
WpSpeech wp_sound_speech(const int16_t *stereo, int32_t frames);

typedef struct WpPacked WpPacked; // A compressed chunk
typedef struct WpWriter WpWriter;
typedef struct WpReader WpReader;
typedef struct WpChunk WpChunk;

// Paths are UTF-8. `error` may be null.
WpPacked *wp_packed_new(const WpPart *parts, int32_t count, WpError *error);
void wp_packed_free(WpPacked *packed);
// The compressed bytes of a chunk (as long as `packed` lives), and back.
const uint8_t *wp_packed_bytes(const WpPacked *packed, uint64_t *len, uint64_t *raw);
WpChunk *wp_chunk_unpack(const uint8_t *data, uint64_t len, uint64_t raw);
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

// ---------------------------------------------------------------------------
// The 3D engine (rust/crates/wp-3d). The operations, the render settings and
// the file formats are described in docs/3D.md.
//
// A WpSpace is a whole 3D scene. Cloning is cheap (parts are shared until
// changed): keep the old one to undo. One space may be read (rendered, picked,
// saved) by several threads at once, but not changed while it is read.
// Coordinates are in metres, y up, right-handed. Angles are degrees.
// Pictures are 0xAARRGGBB with colours multiplied by alpha, rows from the top
// (QImage::Format_ARGB32_Premultiplied). Calls that can fail give 0 or null and
// say why in `error`, which may be null. Nothing throws or unwinds.
typedef struct WpSpace WpSpace;
typedef struct WpBuf WpBuf; // Bytes owned by the library
typedef struct WpLines WpLines; // Paths on the picture

const uint8_t *wp_buf_data(const WpBuf *buf);
uint64_t wp_buf_len(const WpBuf *buf);
void wp_buf_free(WpBuf *buf);

// An empty scene with one material, one sun and a camera.
WpSpace *wp_space_new(void);
WpSpace *wp_space_clone(const WpSpace *space);
void wp_space_free(WpSpace *space);
// Applies operations, one per line ("obj + cube", "bev 0.05 2" ...), all or
// none. 1: done.
int32_t wp_space_apply(WpSpace *space, const char *script, WpError *error);
// Different after every change, also across clones (for caches).
uint64_t wp_space_revision(const WpSpace *space);
// From the contents: equal scenes have equal hashes on every system.
uint64_t wp_space_hash(const WpSpace *space);
// 1 when a clip runs with the timeline: pictures then take "frame N" among
// their values.
int32_t wp_space_runs(const WpSpace *space);
// JSON, UTF-8 without a closing 0. `what`: "outline", "bones <id or name>",
// "object <id or name>",
// "mesh <id or name>", "selection".
WpBuf *wp_space_query(const WpSpace *space, const char *what, WpError *error);

// WpSpaceView.flags
#define WP_VIEW_NO_LINES 1u
#define WP_VIEW_NO_SHADOW 2u
#define WP_VIEW_GRID 4u // The ground grid of a viewport
#define WP_VIEW_NO_SKY 8u
#define WP_VIEW_DRAFT 16u // One sample per pixel, for dragging
typedef struct WpSpaceView {
    int32_t width, height;
    uint32_t flags;
    // 0: the camera of the scene and the seven numbers after it are unused.
    int32_t own_camera;
    double eye[3], target[3];
    double lens; // Focal length in mm on a frame 24 mm high
    double ortho; // Above 0: no perspective, this many metres high
    double shift_x, shift_y; // In picture heights
    double roll;
    double line_scale; // Line widths are multiplied by this
} WpSpaceView;
// Each picture that is not null is drawn; each holds width * height entries.
typedef struct WpSpaceImages {
    uint32_t *color; // The finished picture; transparent where nothing is
    uint32_t *flat; // Base colours alone
    uint32_t *shade; // Toon shade alone, to multiply over `flat`
    uint32_t *shadow; // Cast shadows alone, to multiply
    uint32_t *lines; // Ink lines alone
    uint32_t *normals;
    uint32_t *ids; // Object numbers, not colours
    uint32_t *ao; // Occlusion, grey, to multiply
    float *depth; // Metres from the camera; infinity where nothing is
} WpSpaceImages;
// `values` (may be null): "path value" lines that stand for the animation at
// one frame, such as "obj/Cube/rot/y 40" (paths: docs/3D.md).
int32_t wp_space_render(const WpSpace *space, const WpSpaceView *view, const char *values,
    const WpSpaceImages *out, WpError *error);

// WpLine.kind: ink lines of wp_space_lines ...
#define WP_LINE_SILHOUETTE 0
#define WP_LINE_CREASE 1
#define WP_LINE_BORDER 2
#define WP_LINE_INTERSECTION 3
#define WP_LINE_MATERIAL 4
// ... and of wp_space_overlay, where `object` is the number of the vertex,
// face or bone shown.
#define WP_LINE_EDGE 100
#define WP_LINE_EDGE_CHOSEN 101
#define WP_LINE_VERTEX 102
#define WP_LINE_VERTEX_CHOSEN 103
#define WP_LINE_FACE_CHOSEN 104
#define WP_LINE_BONE 105
typedef struct WpLine {
    const float *points; // x, y pairs in pixels
    const float *widths; // One per point
    uint32_t count; // Points
    int32_t kind;
    uint32_t object;
} WpLine;
// The visible ink lines as paths, hidden parts removed.
WpLines *wp_space_lines(
    const WpSpace *space, const WpSpaceView *view, const char *values, WpError *error);
// Edges, points, chosen parts and bones of one object, for drawing handles.
WpLines *wp_space_overlay(const WpSpace *space, const WpSpaceView *view, const char *values,
    uint32_t object, WpError *error);
uint32_t wp_lines_count(const WpLines *lines);
// The pointers live as long as `lines`.
int32_t wp_lines_get(const WpLines *lines, uint32_t index, WpLine *out);
void wp_lines_free(WpLines *lines);

typedef struct WpHit {
    uint32_t object; // 0: nothing there
    uint32_t face; // Of the mesh with its modifiers
    uint32_t vertex, edge_a, edge_b; // Nearest to the pixel
    int32_t bone; // A bone near the pixel, or -1
    uint32_t bone_object;
    double point[3], normal[3];
    double uv[2];
    double distance;
} WpHit;
// What is at pixel (x, y). 1: `out` is filled.
int32_t wp_space_pick(const WpSpace *space, const WpSpaceView *view, const char *values, double x,
    double y, WpHit *out, WpError *error);
// The ray through pixel (x, y): where it starts and its direction (length 1).
int32_t wp_space_ray(const WpSpace *space, const WpSpaceView *view, const char *values, double x,
    double y, double from[3], double dir[3]);
// Paints a picture of the view's size (premultiplied) onto the textures of
// what shows under it; `side` is the size of a new texture. The number of
// objects painted, -1 with `error`.
int32_t wp_space_paint_onto(WpSpace *space, const WpSpaceView *view, const uint32_t *pixels,
    uint32_t side, WpError *error);
// out: pixel x, y and metres ahead. 0: behind the camera.
int32_t wp_space_project(const WpSpace *space, const WpSpaceView *view, const char *values,
    const double point[3], double out[3]);

// Pictures for textures. id 0 adds one; another id replaces it (painting on a
// model). Gives the id; put it on a material with "mat <id> picture=<n>".
uint32_t wp_space_picture_set(WpSpace *space, uint32_t id, const uint32_t *pixels, int32_t width,
    int32_t height, WpError *error);
// Null when there is none. Valid until the space changes.
const uint32_t *wp_space_picture(const WpSpace *space, uint32_t id, int32_t *width, int32_t *height);

// Model files. Import reads GLB, glTF, VRM, FBX, OBJ, STL and PLY into a new
// group of the scene; options: "scale=2 up=z ground=1". Export writes GLB, OBJ
// or STL; options: "selected=1". Both give a report as JSON (counts and
// "notes": what was changed or left out). `progress` may be null; 0 cancels.
typedef int32_t (*WpProgressFn)(void *user, double done);
WpBuf *wp_space_import(WpSpace *space, const char *path, const char *options,
    WpProgressFn progress, void *user, WpError *error);
WpBuf *wp_space_export(
    const WpSpace *space, const char *path, const char *options, WpError *error);

// Everything as one block of bytes, and back.
WpBuf *wp_space_save(const WpSpace *space, WpError *error);
WpSpace *wp_space_load(const uint8_t *data, uint64_t len, WpError *error);
// For project files: a small part with the settings and poses, and one part for
// each mesh and picture. A part of the same name has the same contents, so it
// need not be written again.
WpBuf *wp_space_state(const WpSpace *space, WpError *error);
WpBuf *wp_space_part_names(const WpSpace *space, WpError *error); // uint64, little endian
WpBuf *wp_space_part(const WpSpace *space, uint32_t index, WpError *error);
typedef struct WpSlice {
    const uint8_t *data;
    uint64_t len;
} WpSlice;
WpSpace *wp_space_load_parts(const uint8_t *state, uint64_t len, const WpSlice *parts,
    uint32_t count, WpError *error);

// 2D rigs. Points in drawing units, turns in clockwise radians. All calls
// return one on success. The caller owns disjoint buffers for the call.
typedef struct WpRigPoint { double x, y; } WpRigPoint;
typedef struct WpBone {
    WpRigPoint a, b;
    int32_t parent, order;
    double radius, low, high, turn, scale;
} WpBone;
typedef struct WpRigPose { WpRigPoint a, b; double turn, scale; } WpRigPose;
typedef struct WpPin {
    WpRigPoint goal;
    int32_t end, links, bend, stretch, first, last;
} WpPin;
typedef struct WpSpring { double stiffness, damping, gravity, wind; } WpSpring;
typedef struct WpRigGrid {
    WpRigPoint origin;
    double dx, dy;
    int32_t width, height;
} WpRigGrid;
typedef struct WpWeights { uint32_t first, second; double mix, amount; } WpWeights;
typedef struct WpRaster { int32_t width, height, x, y; } WpRaster;
// n bones and poses. A non-null pin also updates the bones' local turns and scales.
int32_t wp_rig_pose(WpBone *bones, int32_t n, const WpPin *pin, int32_t frame, WpRigPose *poses);
int32_t wp_rig_step(const WpBone *bone, WpRigPose goal, WpRigPoint previous, WpRigPoint current,
    WpSpring spring, double seconds, double *turn);
// width * height vertices, each with one mask byte, weight pair and output point.
int32_t wp_rig_bind(const WpBone *bones, int32_t n, WpRigGrid grid, const uint8_t *mask, WpWeights *out);
int32_t wp_rig_grid(const WpBone *bones, const WpRigPose *poses, int32_t n, WpRigGrid grid,
    const WpWeights *weights, WpRigPoint *out);
// Tightly packed straight RGBA (8/16 bits per channel) or premultiplied with
// alpha last (32/64 bits per pixel). Output may be a tile.
int32_t wp_rig_warp(const void *src, WpRaster input, void *dst, WpRaster output, int32_t bits,
    WpRigGrid grid, const WpRigPoint *nodes);

// Painted pictures kept small in memory (32 bits per pixel, rows of `stride`
// pixels), without loss.
typedef struct WpPixels WpPixels;
// Null when the sizes are wrong or memory runs out.
WpPixels *wp_pixels_new(const uint32_t *px, int32_t stride, int32_t w, int32_t h);
// `px` has to be all zero. 1: restored; 0: not, and `px` is of no use.
int32_t wp_pixels_restore(const WpPixels *pixels, uint32_t *px, int32_t stride);
uint64_t wp_pixels_bytes(const WpPixels *pixels);
void wp_pixels_free(WpPixels *pixels);

// Rain, fire, smoke and water as drawn shapes (wp-nature). The same for the
// same numbers on every computer.
typedef struct WpNature {
    uint32_t kind, tones, seed;
    double width, height, amount, size, speed, wind, ground, time;
} WpNature;
// For each shape: tone, takes an outline, line width (0: filled), alpha, number
// of points, the points. Free with wp_nature_free; null when there is none.
float *wp_nature_shapes(const WpNature *p, size_t *len);
void wp_nature_free(float *data, size_t len);

#ifdef __cplusplus
}
#endif
