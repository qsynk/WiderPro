# Canvas and playback performance plan

Goal: interactive work on 1000+ layer cuts at 1080p/4K: drawing latency
independent of layer count, smooth scrubbing, real-time 24 fps playback,
instant pan/zoom/rotate. GPU presentation is in place. The 3D viewport
and node compositor remain future work.

## Slow computers: measured limits (January 2027)

Four shared cores, software drawing, noisy by a factor of two; medians. Each
line is kept by a test with a limit (`tests/PerfSupport.h`).

| What | Before | After | Test |
|---|---|---|---|
| Pen sample, 4K, plain layer | 0.05 ms | 0.05 ms | `tst_speed`, `tst_pen_latency` |
| ... on a layer with a glow | 56 ms | 0.12 ms | `tst_speed` |
| ... on a layer with a mask | 32 ms | 0.06 ms | `tst_speed` |
| ... under a Multiply layer | 19 ms | 0.07 ms | `tst_speed` |
| ... on a clipped layer | 22 ms | 0.07 ms | `tst_speed` |
| ... with a blurred Screen layer above | 72 ms | 0.35 ms | `tst_speed` |
| Pan / zoom / turn, up to 1000 layers, one core | 2 / 6 / 11 ms | same | `tst_speed` |
| A held frame, 30 layers of cels at 1080p (drawing it: 23 ms) | 2 ms | 2-3 ms | `tst_speed` |
| Memory of one held 1600x900 frame | 5.8 MB | 0.3 MB | `tst_speed` |
| Most memory for held frames, 8 GB computer | 1024 MB | 300 MB | `tst_memory` |
| Empty program with a window, no graphics chip (from the second start) | 173 MB | 101 MB | by hand |
| Processor ticks in 5 s idle, and minimised | 0 | 0 | by hand |
| Window shown after start, files cached | 0.23 s | 0.23 s | by hand |
| Zoom blur of a small drawing at 1080p | 430 ms | 34 ms | `tst_effect_speed` |
| Canvas while a setting of a spin blur is dragged, 1600x900 | 76 ms | 24 ms (half size until let go) | `tst_speed` |

Memory of typical projects (`tst_memory`, without the graphics driver):

| Project | Memory | of which pictures of drawings | Goal |
|---|---|---|---|
| Empty | 76 MB | 0 | below 120 |
| A4 300 dpi, 30 painted layers | 375 MB | 343 MB (untouched parts take none) | below 600 |
| Webtoon 800 x 30000, 100 painted layers | 550 MB | 569 MB | below 600 |
| Animation, 500 bitmap cels (far ones packed) | 269 MB, before packing 806 MB | 250 MB unpacked and 2 MB packed, of 1082 MB | below 400 |
| Chapter of `tst_long_chapter` (a quarter built, vector), after drawing on | about 160 MB | none | below 600 |

Pictures of drawings far from the frame shown, and all those of projects in
other tabs, are packed in memory (`render/PixelKeeper`). The unpacked ones stay
within a limit that follows the computer (251 MB on the 16 GB computer measured
here). The cels of this table are simple shapes, so real line art packs less
well. Unpacking one painted cel (flat shapes and 40 lines over the whole frame,
`tst_memory unpackingTimes`) takes 2.2 ms at 1080p (576 KB packed) and 8 ms at
4K (1.4 MB packed).

Slowest effects of the library at 1080p, full of art, default settings, in
processor time (milliseconds of one core; four cores take about a third):

| Effect | Before | After | How |
|---|---|---|---|
| Spin blur | 1100 | 75 | two passes of a few places each, AVX2 |
| Zoom blur | 1000 | 45 | the same |
| Rough edges | 460 | 110 | flat places passed over, noise corners shared |
| Painting | 490 | 270 | one pass for a tiny blur, flat places, AVX2 |
| Pencil | 350 | 260 | smaller tables, one pass for a tiny blur, AVX2 |

Zoom and spin blur are as close to a smooth blur as reading every place was
(`wp-fx`, `centre.rs`); their faint stripes lie elsewhere. Painting, pencil and
rough edges differ by a level or two in a handful of pixels at most. Painting
and pencil are still above the aim of 60 ms on four cores.

Going to another workspace with 300 layers takes a quarter fewer instructions
(icons and the colour ring are kept, text is measured once, the interface size
is read once); what is left is mostly Qt laying out and showing widgets, and
each icon drawn for the first time. Caches let go when the computer runs low on
memory (on macOS this is left to the system).

Still to do: pack drawings that are far from the playhead (the animation row);
bitmaps in tiles, so that growing under the pen (10 to 30 ms a step at 4K here,
by the load) and a shared picture cost nothing. Both change how every part of
the program reaches the pixels, and want a time when nobody else edits those
files.

Drawing on a mixed layer renders a window around the pen with the reach of the
effects (`render/EffectSpill.h`). Effects whose picture depends on all of it
(grain, vignette, bloom, zoom blur, most distortions) still repaint in full.

## What the time is spent on (measured, December 2026)

callgrind on a 600-layer full redraw (1280x720, one wide antialiased stroke
per layer):

| Where | Share of the redraw |
|---|---|
| `QRasterPaintEngine::fill` (scanline rasterisation and blending) | ~97% |
| Outline building (`geom::strokeOutline`, cached per stroke) | ~2% |
| Stroke hashing, palette lookups, per-layer `QPainter` state | < 1% |

Per-layer overhead is not the problem. Speed comes from rasterising less
(caching unchanged layers, culling) and rasterising on every core. Creating
layers was quadratic (`Scene::uniqueLayerName` string building); that is fixed.

## Done

| Change | Result (600 layers, 4 cores) |
|---|---|
| Split caches below / current / above; `Document::changeScope()` | Current-layer stroke update 321 ms → 6 ms |
| Parallel band rendering (`Renderer::renderInBands`) | Full redraw 320 ms → ~155 ms; scales with cores |
| Clip culling in `drawArt`; empty-art early-out | Bands skip paths outside them |
| `Scene::findLayer` / `uniqueLayerName` | No full-list copies; linear naming |
| Band render review fixes: bounds table before bands, per-task caches on a pool that never expires | Same speed, memory no longer grows with cores |
| `Document::layerGeneration` (per-layer change stamps, never repeating) | Basis for cache validity |
| Static-run cache (`LayerRunCache`, step 1 below) | Frame change, 600 layers with 5% changing: 220 ms → 27 ms |
| Instant pan/zoom/rotate (step 2 below) | A pan step shows in ~3 ms; proper render when the view rests |
| Frame cache (part of step 4): final pictures of frames shown after a frame change | Revisiting frames is one blit; second playback loop real time |
| Run cache also takes layers with still effects (`effectChangesOverTime`) | 200 layers with blur/glow/shadow layers: frame change 180 → 62 ms |
| Run cache also takes rarely changing cels (≤ 2 changes, each held ≥ 12 frames), keyed by the cel shown | BG swaps and long holds no longer redrawn every frame |

Band rendering rules: only band-safe layers (`Renderer::canRenderInBands`:
drawing layers and plain containers). Effects, blend modes, adjustment layers
and generators keep the serial path until step 3 below. Band threads use
per-thread copies of fill paths (`QPainterPath` mutates shared data lazily).
`WIDERPRO_SERIAL_RENDER=1` disables banding.

## Next, in order

The order comes from three independent designs (CPU-first, GPU-first,
production-pipeline-first) scored by two reviewers (CPU-first 8/8,
pipeline 7/6.5, GPU 6/5) and corrected by the profile above.

1. **Static-run caches** (largest win for held-cel cuts) — done; see
   `src/canvas/LayerRunCache.h`. `WIDERPRO_VERIFY_CACHES=1` compares every
   painted frame with a direct render (tested in `tst_canvas`).
2. **Instant pan/zoom/rotate** — done (moved preview, refine when the view
   rests). Remaining: render only the exposed strips after a pan.
3. **Band-safe effects.** Offscreens limited to the layer's bounding box,
   pooled, with an effect margin (blur radius) so effect layers can be
   banded; parallel blur kernels.
4. **RAM frame cache + prefetch** for playback — the frame cache is done
   (frames are kept once shown); remaining: prefetch ahead of the playhead
   in the background: immutable, structurally
   shared scene snapshots (Qt implicit sharing) rendered by background
   threads around the playhead, a memory budget, frame hold instead of GUI
   stalls, and a cache bar on the timeline.
5. **Draft resolution while interacting**, with its own cache key.
6. **GPU backend (partial)**. The public Qt Quick scene graph composites
   premultiplied canvas planes and caches active-layer tiles. The CPU
   still rasterizes drawing geometry. See [measurements and device checks](GPU-PERFORMANCE.md).
   Profile reverse scrubbing and test native drivers, device loss and hybrid
   laptop selection before extending GPU rendering to vector fills or more effects.

## Rules for performance work

- `Renderer::drawLayer` stays the reference: export, thumbnails and the
  dropper use it, and every faster path has a parity test against it.
- Measure before and after (`tests/tst_canvas.cpp`); keep timing assertions
  relative, CI machines are noisy.
- Anything that renders off the GUI thread reads only immutable data or
  per-thread copies.
