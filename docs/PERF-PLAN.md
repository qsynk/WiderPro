# Canvas and playback performance plan

Goal: interactive work on 1000+ layer cuts at 1080p/4K: drawing latency
independent of layer count, smooth scrubbing, real-time 24 fps playback,
instant pan/zoom/rotate. Later: GPU rendering, the 3D viewport and node
compositing on the same foundation.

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

Band rendering rules: only band-safe layers (`Renderer::canRenderInBands`:
drawing layers and plain containers). Effects, blend modes, adjustment layers
and generators keep the serial path until step 3 below. Band threads use
per-thread copies of fill paths (`QPainterPath` mutates shared data lazily).
`WIDERPRO_SERIAL_RENDER=1` disables banding.

## Next, in order

The order comes from three independent designs (CPU-first, GPU-first,
production-pipeline-first) scored by two reviewers (CPU-first 8/8,
pipeline 7/6.5, GPU 6/5) and corrected by the profile above.

1. **Static-run caches** (largest win for held-cel cuts). Generalise the
   three-way split: maximal z-runs of layers that do not change over the
   playback/scrub range are cached as images; only changing layers are
   rasterised per frame. The edited layer is always dynamic. Needs per-layer
   generations in `Document` (layer, drawing, exposure, palette, structure)
   and fingerprint validation on lookup, so a stale hit is impossible, plus a
   debug check that compares with a full render. Expected: frame change in a
   typical cut (5% of layers changing) ~10–20 ms at 1000 layers.
2. **Instant pan/zoom/rotate.** Draw the previous images shifted/scaled at
   once, then refine after the gesture settles (short timer), rendering only
   exposed strips for pans.
3. **Band-safe effects.** Offscreens limited to the layer's bounding box,
   pooled, with an effect margin (blur radius) so effect layers can be
   banded; parallel blur kernels.
4. **RAM frame cache + prefetch** for playback: immutable, structurally
   shared scene snapshots (Qt implicit sharing) rendered by background
   threads around the playhead, a memory budget, frame hold instead of GUI
   stalls, and a cache bar on the timeline.
5. **Draft resolution while interacting**, with its own cache key.
6. **GPU backend (Qt RHI)** behind a `RenderBackend` seam: a backend-neutral
   flat frame description (items with transform, opacity, blend, effects,
   bounds), GPU compositing of layer textures first, GPU vector fills later.
   Spike `QRhiWidget` on Windows (D3D11/12), macOS (Metal) and Linux
   (Vulkan/GL) before committing. This is also the base for the 3D viewport
   and the node compositor.

## Rules for performance work

- `Renderer::drawLayer` stays the reference: export, thumbnails and the
  dropper use it, and every faster path has a parity test against it.
- Measure before and after (`tests/tst_canvas.cpp`); keep timing assertions
  relative, CI machines are noisy.
- Anything that renders off the GUI thread reads only immutable data or
  per-thread copies.
