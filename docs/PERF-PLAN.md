# Canvas and playback performance plan

Goal: interactive work on 1000+ layer cuts at 1080p/4K: drawing latency
independent of layer count, smooth scrubbing, real-time 24 fps playback,
instant pan/zoom/rotate. GPU presentation is in place. The 3D viewport
and node compositor remain future work.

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
