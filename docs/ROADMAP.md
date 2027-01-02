# WiderPro roadmap

How the features of a professional studio animation suite (as catalogued in the
project's research paper) map onto WiderPro releases. Phase 1 is the complete
core for real paperless 2D animation; later phases add the studio-scale systems.

Legend: ✅ in Phase 1 · 🔶 partly in Phase 1 · ⏭ later phase

## Direction (December 2026)

- Six-month build, daily sessions. Focus: **studio-quality Japanese anime**
  (timesheet-centred genga/douga/shiage/satsuei pipeline), traditional
  hand-drawn, 2D+3D hybrid, compositing/VFX, 1000+ layer scenes, raw
  high-quality export and studio file interchange. See
  `docs/research/VIDEO-ANALYSIS.md`.
- 3D: built-in engine with our own UI; Blender's core may be used directly
  (personal project, public by the owner's choice; GPL is fine).
- GPU rendering through Qt RHI (D3D12/11, Metal, Vulkan/OpenGL).
- Canvas/playback performance for 1000+ layer cuts: see `docs/PERF-PLAN.md`.

## Delivered in v2 (December 2026)

- **Universal shell** (`docs/DESIGN-v2.md`): top bar with task pages (Draw,
  Animate, Timesheet, Paint, Composite, Export; Ctrl+1..6), tool options bar,
  command palette (Ctrl+Shift+P), radial menu (Tab / pen button hold), quick
  brush resize (Ctrl+Alt+drag), welcome screen with scene presets, cut info.
- **Layers panel** for 1000+ layers: thumbnails, cel sub-layers (rough,
  colour trace, notes), shy/solo, colour labels, search.
- **Japanese timesheet** (タイムシート): dialogue/cel/camera/memo columns, mouth
  shapes, in-between charts, XDTS import/export, timesheet PDF.
- **Satsuei**: diffusion, bloom, chromatic aberration, film grain, paper
  texture, vignette, motion blur, colour grade, outline, posterize; generator
  layers (para gradient, light leak, sparkles, fireworks, rain, speed lines,
  lens flare); Effects panel with presets; camera shake.
- **Studio files**: PSD/PSB import and export, OpenToonz scene import, 16-bit
  PNG/TIFF and OpenEXR export, layered PSD sequences, `.wpkg` packages.
- **Line & paint**: selective and segment erase, colour trace lines and their
  conversion to paint boundaries, annotation tool, key-colour onion skins
  with per-offset opacity, layout paper template, camera frames.
- **Performance**: parallel band rendering, split / run / frame caches,
  instant pan/zoom; see `docs/PERF-PLAN.md`.
- **Icons**: every tool and action redrawn, each with an active state.

## Delivered: brushes, pen pressure and Clip Studio-style UI (December 2026)

- **Brush engine** (`docs/BRUSHES.md`): presets with round or image tips,
  canvas-space paper grain, flow vs. opacity ceiling (per-stroke coverage),
  scatter, colour jitter, smudge, blur, behind and erase; size, opacity,
  flow, tip roundness and grain follow pen pressure, speed, tilt, barrel
  rotation, stroke direction, random or fade through editable curves.
  Vector art gets the same dynamics as variable-width strokes with tapers.
- **44 built-in brushes** in 9 groups (pens, pencils/charcoal/chalk, ink &
  markers, paint, watercolor, airbrush, blend, eraser, decoration), all
  generated in code; `.wpbrush` presets; Photoshop `.abr` import.
- **Pen pressure**: multi-point pressure curve, File > Pen Pressure
  Settings with draw-to-calibrate, Windows Ink / Wintab choice; tilt,
  rotation and timestamps reach the brushes.
- **Clip Studio-style UI**: Brushes panel with live stroke previews next to
  the tool rail, Brush Settings editor, vertical size/opacity sliders,
  Navigator, collapsible panel strips.
- **Audit**: an external audit and our review were verified with tests and
  fixed across tools, file parsers, timesheet, effects and UI.

## Delivered: projects of every kind (January 2027)

- **Start screen and kinds of project**: illustration, animation, webtoon,
  slides, or everything at once. Each has its own tools and panels; only
  animations have a timeline. Recent work with pictures, lost work first.
- **Webtoon**: one endless strip that is drawn and scrolled without seams,
  parts panel, strip export. **Slides**: notes, presenting, export.
  Pages of both go into an animation as layers that stay editable.
- **Camera tool**: held on the canvas, follows a layer or what one clicks
  (tracked by itself), moves as presets, depth, several cameras in a cut.
- **Brush studio**: brushes made on a sheet of their own, 21 new ones, import of
  seven more kinds of brush files. **Balloons** and editable text.
- **Pen**: a sample costs 0.05 to 0.4 ms at 4K (before: 5 to 9 ms); calibration,
  curve for each tablet, touch gestures.
- **Recording**: one click, ends complete, replay, video and dataset export.
- **Connected apps**: a fixed address without a key on this computer, a public
  one through a tunnel with sign-in, everything without questions.
- **Saving** in the background, only what changed; loading four times faster.

## Next (in order)

0. Clip Studio parity and studio workflow (205 in scope, see the phase below):
   High priority first, then Medium, then Low.
0b. MCP server, action recording and AI-ready dataset (phase below): WPL
   action language, built-in MCP server, recorder and exact replay, dataset
   format, opt-in consent; 3D modeling and CG backgrounds are covered too
   once the 3D phase lands. Model training comes later, outside the app.
1. Audio tracks, waveform, scrubbing and lip-sync (feeds the timesheet's
   dialogue and mouth-shape columns; Clip Studio's "Audio scrubbing").
   Material library panel (textures, image materials, brush tips) and
   textured vector brushes.
2. Node compositing view on top of the satsuei effects (Chapter 7–8).
3. **Partial** — [GPU presentation and performance](GPU-PERFORMANCE.md).
   Qt Quick composites canvas textures and reuses unchanged tiles. Eligible
   blurs can use OpenGL compute. Geometry still rasterizes on the CPU.
   Native graphics and hardware encoders need device validation. See
   [performance plan](PERF-PLAN.md) step 6.
4. Rigging: deformers, IK, constraints (Chapter 6); vector morphing.
5. In work: a 3D engine of our own in Rust (models, import, modelling, ink lines)
   in layers of every kind of project; symbols and storyboard.

## Phase: Clip Studio parity and studio workflow (205 in scope)

From the research doc "Clip Studio Paint EX vs WiderPro" (16 Dec 2026): 87 features
from Clip Studio Paint EX, 25 more from a second pass, 69 from other apps (Harmony,
TVPaint, OpenToonz, Krita, Procreate, Grease Pencil, Moho and others) and 25 from
artist forums. Each item was re-checked against the code on 16 Dec 2026 (one pass
reading the source, a second pass trying to refute every "exists" claim).

Build order: High, then Medium, then Low, each with tests. Ids (G1–G206) follow
the research doc and are used in commit messages.

**Deferred outside this phase** — G75, iPad and Android versions with cloud sync, is on hold by owner request. No agent is assigned. Keep the ID reserved for a future phase.

Legend: ⬜ missing, 🔶 partly there (the note says what exists), ✅ already there.

| Priority | Items | ⬜ | 🔶 | ✅ |
|---|---|---|---|---|
| High | 47 | 0 | 4 | 43 |
| Medium | 97 | 2 | 4 | 91 |
| Low | 61 | 5 | 8 | 48 |
| All | 205 | 7 | 16 | 182 |

### High priority (47)

| Id | Feature | From | Now | Notes |
|---|---|---|---|---|
| G1 | Layer masks (paint, invert, link, mask from selection) | CSP | ✅ | Reveal-all / hide-all masks painted with brush and eraser, enable, link, invert, delete, Convert Selection to Layer Mask (Layer > Mask menu; Layers-panel mask thumbnail still to come). |
| G2 | Clip to layer below | CSP | ✅ | Ctrl+Alt+G; base opacity and blend apply to the group, clipped adjustment layers change only their base (Layers-panel indicator still to come). |
| G3 | Lock transparent pixels | CSP | ✅ | Live in the brush and eraser, enforced for every bitmap edit on commit (Layer menu; Layers-panel button still to come). |
| G4 | Reference layer (other tools read its lines) | CSP | ✅ | The magic wand, paint fill, speedfill and anti-overflow read the editing layer, all visible layers or reference layers (`fillops::`, `selops::renderRefer`). Other tools (trace, gradient) do not refer yet. |
| G11 | Magic wand (auto select) with refer to other layers, close gap and tolerance | CSP | ✅ | Magic Wand tool (`tools/select/MagicWandTool`, `tools/SelectionOps`): refer to editing / all visible / reference layers, tolerance, close gap, area scaling, anti-alias, Shift / Alt / Shift+Alt modifiers. |
| G12 | Selection mask: add, subtract, intersect, grow, shrink, feather, invert, save as selection layer | CSP | ✅ | Persistent raster selection plus Layer > Selection Layer: Save Selection as Layer (hidden drawing layer flagged `selectionStore`, listed in the Layers panel, never rendered, saved in project files, keeps inverted selections) and Load Selection from Layer (`core/SelectionLayers`). |
| G14 | Mesh transformation | CSP | 🔶 | Mesh Transformation tool (`tools/select/MeshTransformTool`, `geom/MeshWarp`): N x M grid (default 4 x 4) over the selection or the current art; bilinear cell mapping, bilinear or bicubic bitmap resampling (selection respected), stroke points and fill paths mapped; Enter commits one undo step, Esc cancels. Bitmap preview while dragging is low resolution. Only the current art layer is warped (other art layers and sub-art of the drawing stay put), stroke widths are not scaled, vector art ignores the selection; a warp too large for memory is reported. |
| G19 | Anti-overflow (stroke stays inside the lines of a reference layer) | CSP | ✅ | Brush and Pencil "Stay inside lines" (reference layers or other visible layers): region from `stayinside::regionAt` at stroke start, then clipped live (RasterBrushStroke clip / pencil restore). Bitmap art only; the region is found on the UI thread at press (one frame render). |
| G20 | Vector magnet and post correction (stroke ends snap to nearby lines) | CSP | ✅ | Pencil and Brush vector options "Snap ends to lines" (radius in screen px, nearest point on strokes of the same art layer) and "Post correction" (simplify + smooth by strength), `geom/VectorMagnet`. |
| G30 | Adjust line width by brushing over lines | CSP | ✅ | Adjust Line Width tool (`tools/drawing/AdjustWidthTool`, `geom/LineWidth`): Thicken / Thin / Set width per point with falloff and pen pressure, one undo step per drag; vector art only. |
| G36 | Fill with refer to other layers and area scaling (fill spreads under anti-aliased lines) | CSP | ✅ | Paint tools: Refer to (editing / all visible / reference layers) for bitmap (render + wand region) and vector (strokes of those layers, also on an empty cell); Area scaling grows or shrinks bitmap and vector fills; Fill narrow areas option. |
| G37 | Remove dust, fill leftover and fill narrow areas | CSP | ✅ | Drawing > Clean Up: Remove Dust (with live count), Fill Leftover; Fill Narrow Areas is a paint option. Bitmap art; selection clipped; current drawing or cell selection, one undo step. Vector art is not cleaned. |
| G38 | Convert brightness to opacity | CSP | ✅ | Drawing > Clean Up > Convert Brightness to Opacity (threshold, keep colour or current colour; current drawing or cell range, one undo step). |
| G39 | Tone curve, Levels and Colour balance adjustments | CSP | ✅ | Tone Curve, Levels and Colour Balance layer effects (curve ParamSpec edited with the response-curve editor); render/Effects.cpp, tests/tst_effects_csp.cpp. |
| G54 | Radial and spin blur | CSP | ✅ | Radial Blur and Spin Blur layer effects (stage-space centre, capped samples). |
| G67 | Video import as a reference or rotoscope track (Create new from movie) | CSP | ✅ | File > Import > Video as Reference Layer and New Scene from Movie: ffmpeg raw RGBA pipe on a worker (progress, cancel), scene-fps nearest frame, range, every Nth frame, reference+draft layer, one undo step. |
| G68 | Export cels per layer as numbered files (A0001.png) and PaintMan output | CSP | ✅ | Export > Cels per layer: A0001 naming per drawing or exposure hold, PNG/TGA/TIFF(16-bit), alpha, camera or drawing-bounds crop, flat/folder/PaintMan layouts, timing.csv and XDTS. |
| G82 | Clip Studio .clip import | CSP | 🔶 | src/io/clip: CSFCHUNK container + embedded SQLite (Qt6::Sql), layer tree, name/visibility/opacity/blend/clip/lock/draft/reference, raster tiles to bitmap layers, placeholders for text/vector/filter/3D, TimeLine range and fps; File > Import and File > Open (new scene); one undo step. Hostile-input hardened: capped inflate (own decoder), pixel budgets, blob/row caps, cancellable worker-thread read with progress, drag-and-drop open. Tested on synthetic files only (no real .clip available); masks, animation cels and colour-type (palette/mono) layers not mapped. |
| G83 | TGA sequence export | CSP | ✅ | TGA sequence export (32-bit BGRA straight alpha, optional RLE), reader for round trips; also used by cels. |
| G88 | Merge down, merge selected, merge visible and flatten | CSP | ✅ | Layer > Merge: Merge Down, Merge Selected (timeline selection), Merge Visible, Flatten (`render/MergeLayers`): rendered through the real compositing path into bitmap art, one drawing per distinct combination of exposed drawings (timing kept), one undo step, refuses locked, hidden, draft, correction and selection layers and targets inside a group with opacity below 100, effects, mask or blend (they would apply twice); stops if the document changes meanwhile; at most 768 MB of merged art; retake flags kept. Flatten keeps drafts, corrections and selection stores out of the art and does not delete them. The target keeps its blend mode and clip flag; its opacity, mask and effects are baked in and reset. |
| G89 | Selection from layer (Ctrl-click a thumbnail; add, subtract or intersect) | CSP | ✅ | Selection menu commands and Ctrl(+Shift / Alt) click on a layer's icon or thumbnail. |
| G113 | Flipping and rolling preview: flip a range at a set speed, roll previous, current and next drawings, scrub by dragging, never moving the playhead | Harmony, CSP, Pencil2D | ✅ | Flip (Ctrl+Alt+F) and Roll (Ctrl+Alt+Shift+R) overlay in CanvasView over a neighbourhood or the cell-selection range, loop/ping-pong at scene fps, keys 1-3 and drag scrub for roll; playhead and Document untouched (`core/FlipSequence`). |
| G114 | Flip only keys, breakdowns or in-betweens, with keys for the non-drawing hand | Harmony | ✅ | Mark filters (keys, breakdowns, in-betweens, retakes) in flip, roll, onion skins and normal playback (`PlaybackController::setMarkFilter`, Animation > Flip Filter); Ctrl+Alt+1..9 jump to K1..K9. |
| G115 | Retake marks on drawings (retake key, breakdown, in-between) | Harmony | ✅ | `Drawing::retake` + `retakeRound` beside the K/B/I mark, Mark/Clear Retake commands and cell menu, "R" badge in timeline, xsheet and timesheet, saved optionally in .wpro, selectable by the filters. |
| G116 | Stepped evaluation of keyframes on 2s, 3s or N frames | Callipeg | ✅ | `AnimatedValue::step` (value at the start of its step, counted from the first key), `LayerTransform::setStep` (also the camera), Key Step in Layer Properties, Step menu in Function Curves, saved optionally. |
| G117 | Speedfill: colour by squiggles that fill enclosed zones and carry to other frames | TVPaint | ✅ | Speedfill tool: scribble fills every closed zone touched (vector and bitmap); carry to the next N drawings or the cell selection range. |
| G118 | Tone and highlight effect driven by a matte drawing (soft or hard shadow, bokashi) | Harmony | ✅ | Matte Tone / Highlight effect: matte layer picker, softness, kept inside own alpha; layers reading a matte are never cached or split apart. |
| G119 | Colour override effect (swap colours or palette per element without editing cels) | Harmony | ✅ | Colour Override effect: palette id remap applied while drawing (vector and exact/tolerant bitmap match), layer stays cacheable. |
| G120 | Peg-hole autocentering on scanned paper | OpenToonz | ✅ | Drawing > Clean Up > Align Peg Holes: blob detection of round/Acme 2- and 3-hole layouts at the top or bottom edge, rotate and move each drawing (all art layers) onto a reference (current drawing or fixed X/Y), batch over the cell range or layer on a worker, one undo step, dialog preview overlay (`tools/scan/ScanOps`). |
| G121 | Raster line clean-up for scans (line processing, despeckle, sharpness, paper removal) | OpenToonz | ✅ | Clean Up Scan dialog (white/black point, darkness, unsharp, despeckle via Remove Dust, binarise with kept anti-aliasing, colour), live preview on a worker, output to the Line art layer, saved presets, batch over cells on a worker. The preview runs on a reduced copy. |
| G122 | Colour line separation from scans (red, blue, green pencil lines kept as colour-trace lines) | OpenToonz | ✅ | Separate Colour Lines: configurable red/blue/green hue rules and tolerance go to the Colour Trace sub-layer as bitmap in the trace swatch colours, black/grey to the Line art layer, batch, one undo step. The trace bitmap is not converted to vector trace strokes. |
| G123 | Paint check views: gap, fill, ink, paint, transparency and black-background checks | OpenToonz | ✅ | View > Check Views and a canvas-bar menu: gap, fill, ink, paint, transparency and black background (`ViewOptions::checkView`, `Renderer::Options::checkView`); view-only, never split/banded, keyed in the run cache, verified with the cache verifier. Gap check treats regions cut by the viewport edge as outside. |
| G124 | Colour model viewer docked beside the canvas, linked to the palette | OpenToonz | ✅ | Colour Model panel: sheet stored in the project (undoable), zoom/pan, click picks the nearest solid swatch by palette id, Create Palette from Model (k-means or unique colours, capped at 64). |
| G125 | Fill, paint and erase across a range of cels in one action | OpenToonz | ✅ | Paint tools and Eraser: Apply to current drawing / cell selection range / all drawings, one undo step. The eraser repeats its swept dabs and lasso on the other drawings (hard-edged dabs on bitmaps). |
| G126 | Xsheet cell operations: reverse, random, autoexpose, roll up/down, each 2/3/4, reset step, fill-handle drag | OpenToonz | ✅ | `Document::applyCellOp`: Reverse, Random (seeded), Autoexpose, Roll Up/Down, Each 2/3/4, Reset Step as Timeline > Cell Operations and cell menus (one undo step); fill-handle drag in the timeline (`fillCellPattern`). Xsheet has the menu commands but no fill-handle drag. |
| G127 | Auto-colour generated in-betweens from the keys' fills | CACANi | ✅ | Drawing > Clean Up > Auto-Colour In-Betweens: unfilled closed regions of in-betweens (marked I or between two keys) are painted from the nearest key's fill (vector fills or bitmap paint) at the same position, one undo step, report of filled and left regions. Needs the lines to line up with the keys; no motion tracking. |
| G128 | Version compare: overlay or side by side of two takes | Kitsu, Photoshop | ✅ | Compare Drawings (two drawings of a layer) and Compare with Another Project (.wpro): overlay tint with opacity, difference, side by side, synced frame, read-only (`render/VersionCompare`, `panels/CompareDialog`). |
| G159 | Wrap-around (seamless tiling) canvas | Krita | ✅ | Per-layer `Layer::wrapAround` (Layer > Wrap-Around Canvas, optional tile size, default camera size; saved as optional keys). The canvas repeats the cel around its tile (`DrawingStyle::wrapTile`, canvas only, exports never tile). Bitmap edits through `DrawingEdit` run on a bitmap padded with the neighbouring tiles and `wrap::foldToTile` writes changes back modulo the tile, so brush, eraser, pencil and shape dabs wrap; fill results are folded too. Limits: a fill region is not joined across the edge, and the live stroke shows the wrapped part when the stroke is committed. |
| G160 | Shortcut presets that copy CSP, SAI, Harmony, TVPaint and Photoshop | Krita 5.2, forums | ✅ | Preferences > Shortcuts preset combo: WiderPro (defaults), Clip Studio Paint, Paint Tool SAI, Toon Boom Harmony, TVPaint, Photoshop. JSON id-to-key maps in `resources/shortcuts/`, applied in one step by `ShortcutPresets::apply` (preset wins, taken-over shortcuts are listed), still customisable. The maps are approximations of the other programs' tool keys. |
| G182 | Correction layers for the animation director and episode director, each with author, colour and date, switchable | Japanese studio interview | 🔶 | Layer > Corrections: New Correction Layer (role Animation Director / Episode Director / Chief Animator / custom, author, colour, date), drawn in its colour, left out of output (renders, PSD, XDTS, timesheet PDF) unless Layer > Corrections > Include Corrections in Output is on (`Scene::includeCorrectionsInOutput`), show / hide all or filter by author, a one-shot timesheet memo is written on creation (not kept in sync with renames or deletes), saved in project files (`core/CorrectionLayers`). |
| G183 | Studio spec checker: validate a cut against a studio preset before hand-off | ITmedia on anime studios | 🔶 | Scene > Studio Spec Check: JSON presets (TV, Web), canvas/fps/frames/names/empty cels/hidden/draft/palette/cut fields/line gaps, Go to buttons, gate before export and review. Gap check is a heuristic on open line ends; hidden rule means hidden but not draft. |
| G184 | Review package: line test, timesheet and notes in one bundle with approve or retake per cut | ITmedia on anime studios | ✅ | File > Review Package (folder or zip): line test, timesheet PDF, XDTS, notes.md, review.json; File > Import > Review Result marks retakes in one undo step. |
| G185 | Episode and cut manager: many cuts in one project, render the episode in one step | r/ClipStudio, Callipeg | ✅ | `.wpep` JSON episode (cut files, order, cut number, status, notes; `.wpro` unchanged) with File > Episode Manager: add / remove / reorder, open a cut, thumbnails and lengths read on a worker, summary sheet (text and CSV), batch render on a worker to one video (letterboxed to the first cut's size and fps) or per-cut files / sequences via the export pipeline. Renders the cut files on disk, so unsaved edits in the open cut are not included. |
| G186 | Apply an effect, adjustment or transform to a selected frame range at once | Clip Studio ASK, Krita bug 373305 | ✅ | Timeline > Apply Filter to Cels... and Transform Cels... (one undo step over the distinct drawings of the cell selection). |
| G187 | Ripple timeline: drag a cel's edge and later cels shift; switch off automatic exposure filling | Clip Studio ASK, Harmony and OpenToonz forums | ✅ | Timeline and Xsheet: dragging a hold's end edge ripples later cels (Ctrl: all layers, `Document::rippleCel`), the fill handle repeats the selected cells; the overwrite switch is a persisted Preference (`Preferences::overwriteCells`, applied to every scene, also in Preferences > General); hold-a-key flipping (`Preferences::flipHoldKey`, default backslash) flips while held and stops on release, next to the Flip toggle. |
| G188 | Long export in the background, in chunks, resumable, never crashing the editor | r/ClipStudio | ✅ | Export runs on a worker from a scene snapshot in chunks with status-bar progress and cancel; .part+rename, sidecar resume; video via a frame cache. MP4 can probe hardware encoders and retry in software. Resume uses the file or session identity. |
| G189 | Fills stay interactive on complex frames; heavy fills run in the background | Toon Boom forum, Procreate Dreams review | ✅ | Paint, Speedfill and clean-up commands run on a worker thread (`fillops::AsyncQueue`) and apply as one undo step; later clicks queue in order, Esc drops them, a fill is dropped if the document changed meanwhile. The "Stopped early" time budget is gone. |

### Medium priority (97)

G199 remains deferred pending lesson content.

| Id | Feature | From | Now | Notes |
|---|---|---|---|---|
| G5 | Draft layer flag | CSP | ✅ | Per-layer draft flag: shown while working, left out of exports; the wand ignores draft layers. |
| G6 | About 15 more blend modes: Linear burn, Subtract, Divide, Glow dodge, Add (glow), Vivid, Linear and Pin light, Hard mix, Hue, Saturation, Colour, Brightness, Darker and Lighter colour | CSP | ✅ | 28 drawing blend modes in Layers and Layer Properties. Extended modes use premultiplied compositing with non-separable hue, saturation, colour and brightness. PSD keys round-trip where available. Glow Dodge and Add (Glow) export as Colour Dodge and Linear Dodge. |
| G7 | File object layer (links an external PSD or image and reloads it) | CSP | ✅ | Link an image or flattened PSD/PSB, reload, relink or detach it. Saved pixels remain available offline. |
| G13 | Quick mask, selection pen and erase selection | CSP | ✅ | Q toggles the red mask and Selection Pen. Add or erase with adjustable size, Alt or the eraser tip. Each stroke is undoable. |
| G15 | Liquify (push, pinch, expand, twirl) | CSP | ✅ | Liquify has pressure-sensitive Push, Pinch, Expand and Twirl modes, Alt to reverse and one undo step per bitmap stroke. |
| G16 | Puppet warp | CSP | ✅ | Puppet Warp uses movable pins, a rigid moving least squares mesh, a pose preview and a single commit on the current bitmap or vector art layer. |
| G21 | Colour mixing ink: blend, running colour, smear, amount and density of paint, perceptual mixing | CSP | ✅ | Normal bitmap brushes offer Blend, Running colour and Smear. Presets save paint amount, density and optional Oklab mixing. |
| G22 | Gradient tool on bitmap or selection (linear, circle, freeform, dithering) | CSP | ✅ | Gradient tool fills bitmap selections or the camera area. Drag a linear or circular gradient or place freeform colour points. Supports swatch stops, dithering, alpha lock, cancellation and undo. |
| G23 | Smart Shape (hold to straighten a stroke into a line, curve or ellipse) | CSP | ✅ | Optional Pencil Smart Shape fits lines, quadratic curves and ellipses after a short hold, with a preview on bitmap and vector art. |
| G24 | Clip Studio .sut and .sutg brush import | CSP | 🔶 | Clip Studio .sut and .sutg importer supports SQLite sub-tools, groups, dynamics and embedded tips through File → Import and the brush library. Generated fixtures pass. Real brush compatibility still needs validation. |
| G31 | Redraw vector line and redraw line width | CSP | ✅ | Redraw Vector Line replaces a traced section of an open vector stroke or changes its pressure profile, with a preview and undo. |
| G32 | Simplify vector line | CSP | ✅ | Drawing → Vector Lines → Simplify Vector Line reduces selected stroke points at a chosen tolerance. |
| G33 | Connect vector lines | CSP | ✅ | Connect Vector Lines joins two selected open lines on the same art layer at their closest ends. The first stroke supplies the style. |
| G34 | Change brush, size or colour of existing vector lines | CSP | ✅ | Change Vector Line Style applies vector brush presets, width or the active colour to selected lines. |
| G40 | Gradient map, Binarization and Reverse gradient (invert) adjustments | CSP | ✅ | Gradient Map, Binarization and Invert Colours are editable layer effects and bitmap adjustments. Bitmap maps can use multi-stop gradient swatches. The editable map uses two colours. |
| G41 | Colour wheel ring (HSV and HLS) | CSP | ✅ | HSV and HSL wheels are available in the editor and a dockable panel. The panel also offers a triangular picker. |
| G42 | Colour history | CSP | ✅ | The Colour History dock and compact editor share recent RGBA colours. The dock stores 64 by default and the editor shows the latest 20. |
| G48 | Figure ruler (ellipse, circle, rectangle) | CSP | ✅ | Guides panel and Guide tool support movable, rotatable ellipse, circle and rectangle rulers with draggable size handles. Brush and Pencil snap from the first dab. |
| G49 | Curve ruler and ruler pen | CSP | ✅ | Draw freehand guides with Ruler Pen or create a smooth Curve Ruler in Guides. Drag points with Guide, Shift-drag to rotate. Rulers persist in projects and guide sets. |
| G50 | Special rulers: radial line, radial curve, concentric circle, parallel curve, multiple curve | CSP | ✅ | Radial lines and concentric circles follow the stroke start. Parallel curves translate through the start. Radial and multiple curves snap to one of 12 rotated or 11 spaced copies for the stroke. |
| G55 | Lens (depth) blur | CSP | ✅ | Drawing → Bitmap Filters offers circular lens blur up to 32 px with an optional depth map and focus control. |
| G56 | Distortions: wave, ripple, twirl, pinch, polar coordinates, fish-eye | CSP | ✅ | Distort an editable bitmap with wave, ripple, twirl, pinch, polar wrap or unwrap, and fish-eye. |
| G57 | Smart Smoothing upscaling | CSP | ✅ | Smart Smoothing uses bilateral filtering and edge-aware interpolation at 2–4× resolution, preserving stage bounds. |
| G58 | Extract lines and Convert to lines and tones from photos | CSP | ✅ | Extract transparent black lines or lines with a 45-degree halftone screen on a single bitmap. |
| G61 | Editable text layers (text stays text after commit) | CSP | ✅ | Text stores its source, style, placement and outlines in vector art. Click to revise after reopening. Ordinary bitmap art gets a new vector layer. Masks, selections and bitmap sublayers use baked text. |
| G62 | Vertical text, ruby and tate-chu-yoko | CSP | ✅ | Vertical columns read right to left. Ruby supports explicit ｜東京《とうきょう》 markup and tate-chu-yoko pairs isolated ASCII digits. Full Japanese punctuation shaping and line breaking remain outside this layout. |
| G69 | OpenToonz scene export | CSP | 🔶 | OpenToonz export writes a TNZ and raster PNG levels, preserving frame rate, holds, visibility and explicit gaps. Tahoma2D playback was checked. Native OpenToonz playback remains unverified. |
| G73 | History palette (list of steps, click to jump back) | CSP | ✅ | The History panel displays the undo stack and jumps between states. |
| G74 | Auto Actions (record and replay commands without code) | CSP | ✅ | Auto Actions records commands, supports editable sets and replays enabled steps in an undo macro. Dialog values are entered again on playback. |
| G84 | SVG export of vector art | CSP | ✅ | Export Frame as SVG writes camera-transformed visible vector fills and stroke outlines for one frame. Bitmaps, masks, blend modes and effects are omitted. |
| G90 | Merge visible to new layer (keeps the sources) | CSP | ✅ | Merge Visible to New Layer keeps the sources (`merge::mergeVisibleToNewLayer`). |
| G91 | Transfer to lower layer | CSP | ✅ | Layer > Transfer to Lower Layer composites the exposed cels into the drawing layer directly below. The source stays selected with its timing intact and its exposed drawings cleared. Unexposed drawings stay untouched. One undo step, with the same raster output as Merge Down. |
| G92 | Select the layer above or below by shortcut | CSP | ✅ | Ctrl+Up and Ctrl+Down step through timeline rows from the canvas. Collapsed children and filtered shy rows are skipped. Both shortcuts are remappable. |
| G93 | Rasterize vector art in place | CSP | ✅ | Layer > Rasterize Layer converts fills and strokes to bitmap art at drawing resolution, including unused drawings and unlocked sub-layers. Keeps timing and transforms. An oversized cel cancels the whole operation before any edit. |
| G94 | Pass-through blend mode for groups | CSP | ✅ | New groups default to Pass Through so child blends and adjustments use the parent backdrop. Choose Normal to isolate them. Group opacity and masks mix the result once. Group effects and clip groups still require isolation. |
| G95 | Select colour gamut (every pixel of a picked colour, across layers) | CSP | ✅ | Select Colour Gamut matches disconnected pixels by channel tolerance across the editing layer, visible layers or reference layers. Supports add, subtract and intersect. |
| G96 | Outline selection (stroke inside, on or outside the edge) | CSP | ✅ | Outline Selection creates a current-frame layer with an inside, centred or outside stroke in the current colour. It handles holes and inverted selections. |
| G97 | Convert to drawing colour (recolour every bitmap line of a layer) | CSP | ✅ | Layer > Convert to Drawing Colour recolours bitmap pixels throughout the layer, including unused drawings and unlocked sub-layers, preserving alpha and vector art. |
| G98 | Change image resolution (resample all art) | CSP | ✅ | Proportional resampling of the active timeline covers bitmap and vector art, masks, unused cels, sub-layers, pivots and animation curves. Cancellable with one undo step. |
| G99 | Change canvas size with an anchor point, and crop to selection | CSP | ✅ | Nine anchors and crop to a bounded selection, with off-canvas art retained and camera-aware positioning. |
| G100 | Monochrome layer expression and aliased pen (no anti-aliasing) | CSP, SAI | ✅ | Layer > Monochrome thresholds coverage and brightness to transparent, black or white before effects. The source art stays editable in colour. The brush engine also supports aliased pen tips. |
| G101 | Fix the current cel while browsing other cels | CSP | ✅ | Pin Current Cel in Scrub Frames holds the selected drawing while other layers advance. Changing tools releases the view-only pin. |
| G102 | Per-cel light table (pin chosen layers, files or frames as references for one drawing) | CSP | ✅ | View → Cel References pins up to eight embedded snapshots per drawing, from layers, frames or images. Each has visibility and opacity. Shift+L toggles the light table. The 2048 px previews are excluded from output. |
| G103 | Time stretch a range of cels, and change total frames or fps with retiming | CSP, OpenToonz | ✅ | Timeline → Stretch Cells shifts later cels and notes on selected columns. Retime Timeline scales exposures, layer and camera keys, shake range, notes and dialogue with optional duration preservation when changing fps. Reducing frames can drop exposures and merge keys. |
| G104 | Several timelines in one file | CSP | ✅ | Manage Timelines creates, duplicates, renames, switches and removes independent timelines. Projects and packages keep them all. |
| G105 | Camera path display with field guides on every frame | CSP | ✅ | View → Camera Path and Fields overlays the camera centre path, key labels, framing and crosshairs for every distinct pose, with the current field highlighted. Geometry is cached until a camera or scene settings change. |
| G106 | Erase on all layers at once | CSP | ✅ | Eraser > Apply to > All visible layers at this frame. Normal, lasso and segment erasing use each exposed drawing’s transform. Skips locked and hidden layers, respects solo and bitmap alpha locks, and commits one undo step. Use Erase all art layers to include all four art planes. |
| G129 | Onion skin that shows the neighbouring cut's last and first frames | TVPaint 12.1 | ✅ | Load Neighbouring Onion Skins reads the previous cut’s last frame and next cut’s first frame from an episode containing the saved cut. Session snapshots follow the onion range and clear when changing projects. |
| G130 | Onion skin that ignores peg and camera moves | Callipeg | ✅ | Ignore peg and camera motion in Onion Skin draws neighbouring cels in the current pose. |
| G131 | Drawing in an empty frame extends the previous exposure | Callipeg | ✅ | Optional Extend Previous Cel When Drawing fills gaps for Brush, Pencil, Stroke and Shape. The previous drawing is edited in place. Cancel restores the gap and redo history. Undo reverses the hold and edit together. |
| G132 | Split every exposure at its middle, ready for in-betweens | TVPaint | ✅ | Split Holds at Midpoints creates independent in-between copies for the second half of each complete selected hold, or across all frames of selected columns. Skips blanks and locked layers. |
| G133 | Split a held frame into two drawings | Procreate Dreams | ✅ | Split Hold at Playhead duplicates the active held drawing from the playhead to the end of that hold, leaving later exposures intact. |
| G134 | Layer picker (click art on the canvas to select its layer) | TVPaint | ✅ | Layer Picker tests rendered drawing pixels in stack order, accounting for transforms, visibility, solo and masks. Alt-click cycles through overlapping drawings. Effect halos are ignored. |
| G135 | Texture that follows a colour zone as it moves | TVPaint | ✅ | Follow colour zone anchors paper, charcoal or canvas grain to each visible connected region of a chosen RGB colour. Clipping and changes of shape can move the centre. |
| G136 | Light shading from volume and an animated light source | Harmony | ✅ | Volume Light animates a stage-space point light along a straight path over alpha or luminance relief. No cast shadows. |
| G137 | Pencil-line texture that moves during holds | Harmony | ✅ | Stroke Modifiers → Pencil grain varies the texture of solid-colour vector strokes during holds, with adjustable scale and frame interval. Geometry stays fixed. |
| G138 | Optimize palettes and drawings (remove unused, merge identical) | Harmony 25 | ✅ | Optimize Palettes and Drawings previews unused and duplicate entries before undoable cleanup. Chart anchors, different reference sets and animated strokes are protected against inappropriate merges. |
| G139 | Clean-up check view, presets and batch clean-up queue | OpenToonz | ✅ | Drawing > Check Drawings for Gaps and Specks looks through all cels for gaps in the lines, specks and unpainted areas, shows them one after the other and repairs what is safe (vector gaps get invisible lines, specks go, pinholes are painted). Gaps in painted lines are shown for closing by hand. MCP: cleanup, cleanup fix. |
| G140 | Scan straight into timesheet cells (TWAIN, feeder, crop box) | OpenToonz, RETAS | ✅ | [Scan into Cells](SCAN-TO-CELLS.md) on Windows supports TWAIN source selection, feeder batches, preview, cropping, blank skipping and one-step undo. Physical scanner verification pending. |
| G141 | Pick a fill colour from an onion-skinned drawing | OpenToonz | ✅ | Dropper and Paint can sample original colours from onion skins, including held cels, registered transforms and looped frames. |
| G142 | Match lines (merge a correction line pass into a cel) | OpenToonz | ✅ | Layer → Corrections → Match Lines merges correction artwork into target cels with transform mapping, selection clipping, optional hold splitting and undo. |
| G143 | Autopaint lines (a colour line takes its area's colour) | OpenToonz | ✅ | Drawing → Clean Up → Autopaint Lines uses surrounding paint to choose dominant, lighter or darker colours. Vector lines receive one swatch per stroke. |
| G144 | Visible in view but not rendered, per layer, and per-layer colour filter | OpenToonz | ✅ | Draft layers are seen but left out of exports and fills; each layer has its own colour filter (Layer Properties > colour). |
| G145 | Camera capture line test (webcam or DSLR into cells) | OpenToonz, Tahoma2D | ✅ | [Camera Line Test](CAMERA-CAPTURE.md) captures sequential webcam frames into empty cells with per-shot undo. Requires Qt Multimedia 6.8+. Physical camera checks pending. No tethered DSLR control. |
| G146 | Scrub frames by dragging in the canvas, cell preview tooltips | Tahoma2D | ✅ | Scrub Frames provides horizontal canvas scrubbing, Shift for finer steps and Esc to restore. Timeline and Xsheet tooltips show a thumbnail, drawing name and held frame range. |
| G147 | Open Cel Animation (OCA) import and export | Callipeg, Krita, Tahoma2D | ✅ | Raster OCA import and export with timed PNGs, holds, blank frames and layer visibility. Import supports nested groups and cropped frames. External documents, vector layers and group cropping are unsupported. |
| G148 | Time offset per layer (fixed frame, ping-pong, reverse) without editing exposures | Blender Grease Pencil | ✅ | Layer → Cel Playback maps a source range to a loop with offset, fixed frame, reverse or ping-pong for canvas and rendering. Normal restores direct editing. The original exposure sheet stays intact. |
| G149 | Stroke modifiers: build (draw-on), noise (line boil), thickness, dash | Blender Grease Pencil | ✅ | Stroke Modifiers applies draw-on, line boil, thickness and dash/gap lengths without changing the original points. Settings persist in the project. |
| G150 | Fill gap closing with visible helper lines, and fill outside | Blender Grease Pencil | ✅ | Gap helpers in the fill preview and outside fill for bitmaps and vector art. |
| G151 | Smart line boil on held drawings | Moho Pro 14 | ✅ | Deterministic line boil varies held strokes at a chosen frame interval and restarts with each exposure. The run cache skips these layers. |
| G152 | Liquid shapes (live blending of soft shapes) | Moho Pro 14 | ✅ | Layer → Add Effect → Liquid Shapes blends nearby silhouettes on layers or groups. Radius, threshold and edge softness remain editable. Rectangle and ellipse drags preview before release. |
| G153 | Performance recording (drag live, recorded as keys) | Procreate Dreams, Moho | ✅ | Transform → Record captures timed layer and peg drags at scene FPS. A private preview plays through pauses. Release commits one undo step, Esc discards. Up to 600 frames with transform step 1. Camera and pivot editing excluded. |
| G154 | Link to production trackers (publish previews and status to Kitsu or ShotGrid) | Kitsu | ⬜ | Start from the export writers for previews, plus a new network module. |
| G161 | Greyscale value-check view on a second view | Krita | ✅ | Navigator has an independent greyscale value check with Rec. 709 weights. It refreshes during playback and leaves canvas colour, alpha and exports intact. |
| G162 | Incremental save (one key saves _001, _002) | Krita | ✅ | Save Incremental (Ctrl+Alt+S) skips existing numbers and switches to the new project after a successful save. |
| G163 | Save guide sets to a file and reuse them in other cuts | Krita | ✅ | Guide sets export to a JSON file and import into any cut. |
| G164 | Guides limited to an area of the canvas | Krita | ✅ | Guides → Limit to rectangle uses selection bounds or a camera-sized area. Edit stage position and size. The overlay and snapping respect the rectangle. Symmetry uses the stroke start. Saved in projects and guide presets. |
| G165 | Colorize mask (flats from colour scribbles on rough bitmap lines) | Krita | ✅ | Colorize Mask keeps editable colour and transparent keys on a sub-layer. Update generates bitmap flats from rough lines or scanned art. Conversion validates all drawings before removing the mask. Synchronous, up to 4096 pixels per side and 16 MP. |
| G166 | Filter mask (an effect painted onto part of a layer, still editable) | Krita | ✅ | Layer → Filter Mask paints independent coverage for each editable effect. Supports feathered selections, linking, inversion, undo, resize and project round trips. Masks are static across the cut. |
| G167 | Colour harmony modes and gamut masks on the wheel | Procreate, Krita | ✅ | The dock offers seven harmony modes, Add Set and rotatable gamut masks. The inline editor also edits gradient stops. |
| G168 | Fill options: stop at darkest pixels, fill all similar colours, set the threshold by dragging | Krita 5.2, Procreate | ✅ | Drag tolerance, follow dark raster edges and fill matching colours across a drawing. |
| G169 | Brush rendering modes (glaze to heavy blending) and secondary-colour dynamics | Procreate | ✅ | Paint builds up as glaze, strong glaze or on itself; a second colour of the brush mixes in by pressure or chance. |
| G170 | Touch gestures: two-finger undo, three-finger redo and similar | Procreate | ✅ | Two fingers undo, three redo, three to the side copy and paste, a hold picks the colour, two move, zoom and turn with snapping. Each can be switched off in the touch settings. Tried with synthetic events only. |
| G171 | Canvas-only full-screen toggle | Procreate | ✅ | Canvas-Only Mode (Shift+Tab) and Canvas-Only Full Screen (F11) restore previous panel and window visibility on exit. |
| G172 | Content-aware fill | Photoshop | ✅ | Drawing → Bitmap Filters → Content-Aware Fill matches surrounding texture on the active bitmap. Supports feathered selections, layer transforms, cancellation and undo. Up to 16 MP of source and 1 MP selected. |
| G190 | Playback honesty: cache-fill bar, real-time indicator, reduced-resolution preview | Krita forum, r/ClipStudio | 🔶 | Frames ready to play show on the ruler, and while playing the canvas says how many frames a second are really shown. Reduced-resolution preview is open. |
| G191 | Per-drawing version history (restore any earlier state of one cel) | Toon Boom forum | ✅ | Earlier versions of each drawing are kept in the project within a limit (20 MB by default): Drawing > Earlier Versions of Drawing lists them with pictures and puts one back as one step. MCP: get versions, version keep/back/forget/limit. |
| G192 | Save integrity check and missing-file warning | OpenToonz group | ✅ | Native saves check embedded image encoding and complete writes. Opening verifies SHA-256 when present and reports missing linked sources across timelines. Packages use ZIP CRCs. |
| G193 | Adobe Animate .fla/.xfl import | Cartoon Brew | 🔶 | File → Import → Adobe Animate imports modern ZIP FLA and XFL as layered raster cels with holds, transforms and basic symbols. No legacy binary FLA, text, audio or tween interpolation. Native-project validation pending. |
| G194 | Cycle onion skin (first frame shows the last, for loops) | Krita bug 458862 | ✅ | Onion Skin → Cycle across first and last frames wraps the scene once, skips duplicate targets and uses the same neighbours for display and colour picking. Adjacent cut previews resume when disabled. |
| G195 | Onion skin by drawing count, not frame offset | OpenToonz group | ✅ | Onion skin can count drawings rather than frames, with a toggle. |
| G196 | Setting: drawing on a held exposure edits that drawing, never makes a new one | OpenToonz group | ✅ | Drawing on a held cell edits its drawing; empty cells get new drawings. |
| G197 | Selection survives view tools and tool switches; outline visible on dark art | OpenToonz group | ✅ | A selection stays across view tools and tool switches; its outline has a light edge under the dashes, so it shows on dark art. |
| G198 | Render-cost profiler per layer and effect | Toon Boom forum | ✅ | Render Profiler reports frame, layer and effect timings, complexity and parallel rendering limits at three scales. |
| G199 | Guided lessons for genga, douga and shiage inside the app | Procreate Dreams review, TVPaint forum | ⬜ | Start from the help dialog, adding a lesson page. |
| G200 | Role workspaces (douga, shiage) showing only that role's tools | ITmedia, Toon Boom forum | ✅ | Workspaces for key animation, in-between, painting and effects (Window > Pages): each shows only the tools and panels of that step; other tools keep their keys. MCP: workspace role-key, role-inbetween, role-paint or role-effects. |
| G201 | Clear no-generative-AI, local-data policy | Cartoon Brew | ✅ | Help → Local Data & AI Policy describes offline operation, local storage, telemetry and generative AI policy. |

### Low priority (61)

| Id | Feature | From | Now | Notes |
|---|---|---|---|---|
| G8 | Layer comps | CSP | ✅ | Layer sets (Layer > Sets): which layers are seen, and how strongly, under a name; one picture per set can be exported. |
| G9 | Live blend-mode preview on hover | CSP | ✅ | Hover or move through the blend list in Layers or Layer Properties for a temporary canvas preview. Closing discards it. Activation commits one undo step. |
| G10 | Delete empty or hidden layers in one go | CSP | ✅ | Layer > Delete Empty Layers / Delete Hidden Layers, one undo step. |
| G17 | Snap to objects and control points, Align/Distribute | CSP | ✅ | A moved selection and the corners of shapes catch edges, middles, line ends and equal gaps, shown with guide lines (View > Snap to Objects, Ctrl moves freely). Align and Distribute for layers are in Layer > Align. |
| G18 | Magnetic lasso and Selection Launcher | CSP | ✅ | Magnetic Lasso keeps to edges (drag round and let go, or set points by clicking). A bar under the selection deselects, inverts, grows, shrinks, fills, clears, copies to a new layer and moves (View > Selection Bar). |
| G25 | Spraying controls (particle size, density, deviation, direction) | CSP | ✅ | Brush studio: shapes by chance or order, count, scatter along and across the stroke, chance of size, strength, angle and colour, each of them also by pen pressure. |
| G26 | Watercolour edge | CSP | ✅ | Wet edge on any brush (Brush studio > More): a darker, denser rim at pen up; on for the two watercolour brushes. |
| G27 | Decoration ribbon and pattern brushes | CSP | ✅ | Brushes whose picture runs along the stroke (Brush studio > Shape): Chain, Lace, Rope and Stitches built in. |
| G28 | Copy stamp (clone) blender | CSP | ✅ | Clone Stamp tool (J) on raster layers: Alt-click the source, copy or heal (keeps the colour of where one paints), from this layer or all layers, with size, hardness and opacity. |
| G29 | Brush Size palette with preset size buttons | CSP | ✅ | Brush size palette with preset sizes pops up from the size label. |
| G35 | Pinch vector line | CSP | ✅ | Smooth Editor → Pinch line bends the nearest vector stroke along its length. Size sets the affected span. Sparse segments gain interpolated pressure and tilt samples. |
| G43 | Intermediate colour, Approximate colour and Colour mixing palettes | CSP | ✅ | Corners, two HSV directions and a saved paint pad with brush, knife and undo. |
| G44 | CMYK and Lab sliders, ICC embed, CMYK preview | CSP | 🔶 | Lab, LCh and CMYK sliders with a printable-range estimate. ICC embedding is still open. |
| G45 | Color Match | CSP | ✅ | Take over Colours matches a bitmap to a reference picture by statistics and palette. |
| G46 | Shading Assist | CSP | ✅ | Propose Shade builds Multiply and Screen layers from flat areas and a light angle. |
| G47 | Average-colour and screen eyedropper | CSP | ✅ | Linear-light area picks and desktop sampling where the system allows it. |
| G51 | Rotational symmetry with any number of lines | CSP | ✅ | Rotational guides support 2–360 sectors with an adjustable centre and angle, saved in projects and guide files. Pencil and Brush support vector and bitmap art. Bitmap Brush replays copies on release. |
| G52 | Ruler snap angle and scale divisions (equal, golden ratio) | CSP | ✅ | A ruler can also hold strokes at every N degrees from its angle, and show equal or golden-ratio marks (Guides panel; MCP: ruler). |
| G53 | Ruler linked to a layer | CSP | ✅ | A guide can be only for one layer or folder; other layers neither see it nor follow it (Guides panel; MCP: ruler layer=ID). |
| G59 | Sharpen and unsharp mask | CSP | ✅ | Drawing → Bitmap Filters → Sharpen and Unsharp Mask preserve alpha and respect feathered selections, layer transforms and held cels. |
| G60 | Noise, mosaic, crystallize, pencil drawing, retro film | CSP | ✅ | Noise, Mosaic, Crystallize, Pencil Drawing and Retro Film are among the effects. |
| G63 | Frame borders and balloons | CSP | ✅ | Panel tool (`src/comic`): drag a frame, cut straight or slanted with set gaps, move sides and corners (neighbours follow), join, rounded, hand-drawn or no line, ready layouts for pages and strips; each panel is a folder whose mask follows the frame. Balloons in `src/lettering`. |
| G64 | Screentones and tone layers | CSP | ✅ | Any drawing layer can be shown as screentone (Screentone panel, `src/comic/Tone`): dots, lines, crosses or sand by lines per inch and angle, density from the grey paint (a soft brush or gradient becomes dots) or even, sharp at every size; a selection can be filled with a new tone layer. The Screentone effect stays for turning pictures into print dots. |
| G65 | Multi-page story, Page Manager, webtoon, EPUB and print export | CSP | ✅ | Pages in every project: a webtoon is one endless strip, slides can be presented; pages panel, strip export as pictures or PDF, slides as PDF, pictures or video. CBZ and EPUB (fixed pages, either reading direction) export, CBZ import onto pages (`src/comic/Book`). |
| G66 | Speed and focus line tools as editable strokes | CSP | ✅ | Focus and speed line tools (`src/comic/EffectLines`): centre, round or box clear area, density, length, variation, pointed ends, bundles, bent along a curve, solid flash, rain; drawn as vector strokes on a layer the tool can take up and change again until it is turned into ordinary lines. The speed lines generator layer stays for animated ones. |
| G70 | Animated WebP and APNG export | CSP | ✅ | Export streams lossless RGBA WebP or APNG with per-frame timing, transparency, looping and cancellation. Distribution builds link libwebp statically. See [animated images](ANIMATED-IMAGES.md). |
| G71 | Exposure sheet as CSV | CSP | ✅ | Timeline → Export Timesheet as CSV writes UTF-8 rows for exposure timing, marks, retakes, dialogue and notes. See [exposure sheet fields](TIMESHEET-CSV.md). |
| G72 | Timelapse recording | CSP | ✅ | File → Timelapse Recording captures edits locally on request. Pause, resume, discard and export GIF or APNG. Temporary takes are limited to 1,800 frames, 128 MiB of compressed data and 960 px on the longest side. |
| G76 | Quick Access palette | CSP | ✅ | Quick Access panel (Window menu): the commands and tools the artist chose, in a grid; right click to move or remove. |
| G77 | Per-tool modifier key settings | CSP | ✅ | Tool options > Modifier keys: what Shift, Ctrl, Alt and Space do while the pen goes down, per tool (own, nothing, move/turn/zoom view, brush size, borrow another tool); the canvas says it while a key is held. Alt picks colours with brush, pencil and bucket. MCP: modifiers. |
| G78 | Information palette with work time | CSP | ✅ | Information panel: canvas, length, layers, file size and the time worked on the project (counted while there is input, saved with the project; MCP: wp_get scene). |
| G79 | Item Bank and Sub View image list | CSP | ✅ | The Library keeps pictures, textures, tones, brushes, palettes, 3D objects, looks, symbols and templates on the computer; the Reference panel holds a list of pictures to leaf through (Left/Right), also a whole folder. MCP: material ..., reference add/next/show. |
| G80 | Companion mode (phone as remote) | CSP | ⬜ | Start from the document signals as the state source to mirror. |
| G81 | Material asset store and sharing | CSP | ✅ | Library > Computer: folders, tags, search, favourites, filter by kind, drag to the canvas, import of folders, and a folder exported as one file (.wpmat) that others can import. No online store. MCP: material list/use/tag/keep/import/export. |
| G85 | WebP and BMP export | CSP | ✅ | File → Export Current Frame as Image writes lossless WebP with optional transparency or opaque BMP on the scene background. Both support cancellation before committing the output. |
| G86 | PDF and ibisPaint import | CSP | ⬜ | Start from raster import into layers, with the timesheet PDF writer as reference. |
| G87 | Export presets and watermark | CSP | ✅ | Save, load and delete named export presets. Flattened exports support a text watermark with five positions, three colours and adjustable opacity. Layered PSD and cel outputs keep their original artwork. |
| G107 | Delete outside selection | CSP | ✅ | Selection > Delete Outside Selection, on every visible drawing shown; paint and fills are cut at the edge, vector strokes go when wholly outside. |
| G108 | Rotate or flip the whole document permanently | CSP | ✅ | Scene > Rotate Canvas: quarter and half turns and mirroring of drawings, masks, movements, camera and paper of this page (guides stay). |
| G109 | Move canvas to line up with light-table references | CSP | ⬜ | Start from the stage-to-view mapping and the view options. |
| G110 | Split timeline view | CSP | ✅ | Timeline > Second Timeline View (or the button in the timeline bar) shows another part of the scene beside the first, with its own zoom and place. MCP: timeline split [frame] [width] | off. |
| G111 | Timeline labels over a frame range, with camera-instruction presets | CSP | ✅ | Camera instructions over a stretch of frames show on the timeline; right click the ruler for PAN, T.U., T.B., Follow, fades, Shake or own words (the timesheet's camera column; MCP: note). |
| G112 | Eyedropper source modes, skip draft or locked layers, loupe | CSP | ✅ | Dropper sources include reference layers and unlocked final art, with a loupe. |
| G155 | Move all drawings to one layer, or each to its own layer | TVPaint | ✅ | Layer > Each Drawing to Its Own Layer, and a folder of layers back into one layer, timing kept. |
| G156 | Lock cut length and markers | Harmony 25 | 🔶 | The length of a cut can be locked (Scene Settings; MCP: scene lock). Locking timeline markers is open. |
| G157 | Bounce and elastic interpolation presets | Moho Pro 14 | ✅ | Bounce and Elastic in the ease presets of the function curves, written as ordinary keys that can be moved. |
| G158 | TVPaint JSON export | OpenToonz | 🔶 | Generic XDTS JSON writer exists; no TVPaint-specific output. |
| G173 | Real wet-paint physics (flow, drying, drips) and paper height | Rebelle 7 | 🔶 | Paper grain texture masks brush strokes; no wet flow, drying or paper height. |
| G174 | Extra brush engines (sketch, grid, filter brush), dynamic brush, multibrush | Krita | ⬜ | Start from the tip-based brush preset and dab generation code. |
| G175 | Grain modes and metallic brush materials | Procreate | 🔶 | Grain has modes, contrast, and moves with the stroke or stays on the paper; no metal materials. |
| G176 | Colour to alpha (any colour becomes transparent) | Krita, SAI | ✅ | Colour to Transparent applies the existing Colour to Alpha effect to a drawing. |
| G177 | Transform mask (editable transform on a bitmap layer) | Krita | 🔶 | Layers have keyframed transforms; no transform mask keeping editable pixels. |
| G178 | Text on a path or in a shape, OpenType features | Krita 5.2 | ✅ | Text tool > Follow lines: a click on a line writes along it, inside a closed line the words wrap to the shape. Font features (ligatures, kerning, small capitals, figures, fractions, alternates, swashes) in the font options. MCP: txt ... along= inside= features=. |
| G179 | Layer list shows opacity and blend inline; favourite blend modes | Krita | 🔶 | Rows of the layer list show blend mode and opacity (bar and percent) when they differ from plain. Favourite blend modes are open. |
| G180 | Pen hover gestures and precise slider drag | Procreate | 🔶 | Dragging a number with the pen away from its row, or with Shift, moves it finely. Hover gestures are open. |
| G181 | AI disturbance on export (protects posted art from AI training) | ibisPaint X | ⬜ | Start from the export writers as a post-process step before writing. |
| G202 | Lag-free brush cursors and a choice of cursor shapes | OpenToonz group, Blender devtalk | ✅ | View > Brush Cursor: ring and cross, ring, ring and dot, dot or cross; the system cross never lags. |
| G203 | Loop switch separate from the playback range | Krita bug 458862 | ✅ | Loop is a separate flag from the playback range and has a toggle. |
| G204 | Remember UI state per workspace (splitters, last colour, last frame) | Toon Boom forum | ✅ | Panel layouts are kept per workspace, and a project opens again at the frame and colour it was left at. |
| G205 | Number fields: arrow-key steps, Shift for ×10, Tab between fields | Toon Boom forum | ✅ | Arrow keys step, Shift takes ten steps, Tab goes to the next field. |
| G206 | Loop a selected cel range with one key | Procreate Dreams review | ✅ | F8 starts looping the selected Timeline or Xsheet cells, including both endpoints. Animation → Clear Playback Range restores the full scene. |

## Phase: MCP server, action recording and AI-ready dataset

**Desktop integration, 2026-12-19** — The [MCP guide](MCP.md) describes
the implemented subset of the plan below. Window → MCP Settings offers
independent stdio and [Streamable HTTP](MCP-HTTP.md) controls. Both start
off. HTTP listens on 127.0.0.1 with a fresh bearer token and shows the
actual port after fallback. The stdio helper connects to an open app. The five tools support 2D drawing, poses, animation,
scene inspection and previews. Window → Training Data separately controls
local recording, checkpoint replay and dataset export. Some desktop actions
need human input. Full UI replay, 3D coverage and a training corpus remain
open.

From the doc "WiderPro MCP, action recording and AI model plan" (16 Dec
2026). Built after the Clip Studio parity phase. One action language
serves three jobs: what an AI sends to draw, what the recorder writes while
you draw, and what a future local model is trained on. Human and AI actions
take the same path into `Document`, so AI strokes update the viewport live,
one undo reverts an AI change, and any session replays stroke by stroke.
New code goes in `src/agent/`, tests in `tests/tst_agent_*.cpp`.

### WPL, the WiderPro line language

- One operation per line: a short verb, then positional arguments.
  Coordinates are integers on a 0–1000 grid over the camera frame (x right,
  y down; a `grid 4000` header for detail work); pressure is one digit 0–9.
- `S` stroke as absolute `x y p` points, `s` the same as deltas, `C` cubic
  Bezier chain with pressure at each knot (cheapest for clean line art),
  optional `t <ms>` drawing time after a stroke.
- `run <command id>` runs any registered command; `set <path> <value>`
  reaches any property through paths generated from layer properties,
  brush presets and ParamSpecs; editing verbs `mv`, `xf`, `del`, `dup`
  change existing strokes; `tool`, `br`, `sz`, `col`, `ly`, `fr`, `key`.
- Target cost: about 15–35 tokens a stroke (about 2,000 as JSON points).

### MCP server inside WiderPro (5 tools)

| Tool | Input | Returns |
|---|---|---|
| `wp_do` | WPL script | One short line per op: ok, new ids, or an error with the line number |
| `wp_get` | what to read (`scene`, `layer 12`, `brush`, `frame`, `strokes L12 A3`) | Compact text |
| `wp_see` | region, size (512 px default), optional grid overlay | PNG image, plus the grid scale |
| `wp_help` | topic (`verbs`, `brush`, `fx`, `cmds file.`) | Reference text generated from the registries |
| `wp_log` | since step | The recent action log in WPL |

- JSON-RPC on a `QLocalServer` in the app; a small `widerpro-mcp` stdio
  helper that MCP clients launch, which connects to the running app or
  starts WiderPro headless with `--mcp`. Target MCP 2025-11-25; keep state
  in explicit handles (scene ids), not sessions, for the 2026-07-28 revision.
- `wp_do` runs on the GUI thread and feeds strokes to the current tool as
  synthetic `ToolEvent`s (pressure, tilt, timing included), the same path a
  pen takes; each call is one undo macro. Errors return `isError: true`.
- Off until turned on, a visible indicator while a client is connected,
  and confirmation before anything that writes outside the project.

### Recording everything done in the desktop UI

| Tap | Where | Written |
|---|---|---|
| Pen and mouse on the canvas | where `CanvasView` builds the `ToolEvent` | Tool id; every sample with position, raw and mapped pressure, tilt, rotation, time; eraser tip; modifiers |
| Menu commands, shortcuts, palette, radial menu | `ActionManager` / `CommandRegistry` ids | `run <id>` with the trigger source |
| Panel edits and settings | `Document` methods and the undo stack; `BrushLibrary`; `Preferences` | `set <path> <value>` from before/after snapshot diffs; a JSON patch for `.wpbrush` changes |
| View and editing state | frame, layer, colour, view options, onion skin, pan/zoom/rotate | `fr`, `cur`, `view` lines, throttled |

- Log lines start with the ms since the previous line and who acted
  (`u` you, `a` an AI client); stroke ids (`S#118`) link to full-rate raw
  samples in `pen.bin`. Flushed every second (a crash loses at most a second).
- Exact replay: raw pressure plus the recorded pressure-curve version,
  per-stroke seeds for brush randomness, a project checkpoint at log start,
  and a drawing hash after each step (replay stops at the first mismatch).
- Snapshots: 512 px WebP after every stroke, full-resolution PNG at
  checkpoints; any other step is rebuilt by replay.
- Replay panel: re-feeds recorded events with original, compressed or fixed
  timing; pen-cursor overlay; stroke-by-stroke drawing videos through the
  FFmpeg export; synthetic human-like timing for AI strokes without timing.

### Training dataset format (100–200 tutorial projects)

```
widerpro-dataset/
  manifest.jsonl              one line per project: id, title, lesson, tags, hours, consent version
  p0042-cube-2pt-perspective/
    meta.json                 app and brush library versions, tablet, canvas size, fps, licence
    start.wpro, end.wpro      project checkpoints (plus one every 10 minutes)
    log.wpl                   every action with timing
    pen.bin.zst               raw pen samples, linked by stroke id
    snaps/000123.webp         canvas after step 123, 512 px
    full/000123.png           full-resolution frames at checkpoints
    notes.wpl                 notes on intent, anchored to steps
    labels.json               phase of each step range, ratings, kept or undone
```

Also captured: a note hotkey (intent, the source of planning text), a phase
dropdown (construction, rough, line art, flats, shadow, highlight, effects,
timing), kept-versus-undone strokes, an end-of-project rating and optional
A/B picks. Absolute paths, user and machine names are stripped; the dataset
stays local and exporting it is a separate, explicit action. Plan the
projects as a curriculum (lines and pressure, shapes, perspective, heads and
figures, clean-up, flats, cel shadow, lighting effects, animation basics).

### Consent (opt-in, off by default)

First-run screen, separate from any licence text, with this wording:

> **Help train drawing AI (optional)**
> WiderPro can record how you draw (pen strokes, pressure, tool and menu
> use, settings and canvas snapshots) and save it on this computer as
> training data for AI drawing models. Nothing leaves your computer unless
> you export or share it. Recording is off unless you turn it on. You can
> pause it at any time, turn it off per project, and delete everything it
> has recorded in Window > Training Data.
> [Turn on recording] [Not now]

The app works fully without it; a visible indicator while recording and a
pause hotkey; a per-project toggle, a viewer and one-button delete in
Window > Training Data; the consent version and date stored in each
project's `meta.json`; ask for age before enabling (or adults only); any
upload later is a separate consent with its own notice.

### Model work (later, once the dataset exists)

Fine-tune Qwen3.5-2B (drawing, about 1.2 GB at 4 bits) and Qwen3.5-4B
(planner with thinking on 8–16 GB cards), Gemma 4 E2B/E4B as the
alternative; vision input, tool calling with WPL inside `wp_do`, about
1,100 action tokens and a point head; a separate critic trained on kept/undone
strokes and A/B picks; large projects use project notes and search over
the action log instead of a 10M-token context. This lives in a separate
Python repo; the app only has to be ready for it (WPL, MCP, recorder,
dataset export). Training data: own projects, consenting contributors,
procedural exercises, CC BY data with attribution; no downloading of
YouTube content.

### 3D modeling and CG backgrounds in WPL

The MCP server, the recorder and the dataset also cover 3D, so the AI can
learn to build models and draw CG backgrounds inside WiderPro (3D layout
→ camera → render to the 2D canvas → line art and paint-over). The repo has
no 3D viewport yet: this part lands together with the 3D phase ("3D staging
and models", Blender core) and shapes its design.

- Record operations, not meshes. Every 3D edit is a named operation with
  parameters (the 3D engine is built around an undoable operation log),
  so a whole model is a short script and replay rebuilds it exactly.
- Compact 3D verbs, same line rules as 2D: `obj + cube` / `cyl` / `sph` /
  `plane` / `cone` / `torus` with sizes; `ext` (extrude), `ins` (inset),
  `bev` (bevel), `cut` (loop cut), `sub` (subdivide), `mir` (mirror),
  `bool + | - | &`, `arr` (array), `sol` (solidify); selections by
  index ranges or named groups (`sel f 3-8`, `sel grp roof`) instead of
  listing vertices; `mv` / `rot` / `scl` on the selection.
- Quantised coordinates: positions on a 0–1000 grid inside a stated
  bounding box (`box -5 0 -5 5 4 5`, scene units), angles in whole
  degrees, so typical operations cost a handful of tokens and a full
  background set (room, street, props) stays in the low thousands.
- Scene verbs: `cam` (position, target, lens, film offset for layout),
  `lt` (sun, point, area; colour, strength), `mat` (base colour from the
  palette, roughness, toon or flat shading, outline width), `env`
  (sky, fog), `inst` (place an instance), plus `run` and `set` paths for
  every 3D command and setting, generated from the same registries as 2D.
- 3D to 2D: `render L<id>` renders the camera view into a layer (flat
  colours, shadow and light passes, depth, line art from edges and
  creases), so the recorded log continues into the 2D paint-over of the
  background in the same file.
- Recording: the viewport is a fifth tap: operations, selection changes,
  transforms with gizmo drags merged into one line per drag, camera moves
  (throttled), materials, lights and renders, all as WPL with timing.
- Exact replay: operations are deterministic (fixed seeds for random
  scatter); a mesh hash after each operation, as for drawings.
- Visual dataset: a 512 px viewport snapshot after every operation, the
  camera render at checkpoints, and scene checkpoints (`.glb` plus the
  operation log) in the project folder, so the model learns from images
  as well as actions.
- MCP: `wp_see` can look through the 3D camera or any viewport angle;
  `wp_get` returns a compact scene outline (objects, groups, bounding
  boxes, operation counts) instead of mesh data.
- Curriculum additions: primitives and boolean props, modular buildings,
  rooms in 1/2/3-point perspective, streets and nature with instancing,
  lighting for time of day, render-and-paint-over BG passes.

### Build order (each step with its tests, CI green)

1. WPL core: parser, writer, grid mapping, `WplExecutor` (lines → ToolEvents,
   `run` calls and Document edits in one undo macro). Tests: parse/write
   round trip for every verb, line-numbered errors, fuzzing, a WPL stroke
   matches the same stroke drawn through the tool pixel for pixel.
2. Deterministic replay: per-stroke seeds, recorded pressure curve,
   checkpoints, drawing hashes. Tests: record and replay match at every
   step; changing the pressure curve later does not change replay; same
   hashes on all 5 CI platforms.
3. Recorder: the four taps, append-only log, `pen.bin.zst`, snapshots,
   indicator and pause hotkey. Tests: synthetic tablet events with known
   pressure and tilt appear unchanged; every command appears as `run <id>`;
   a slider drag is one `set` line; a brush edit is one patch; a killed
   session's log is still readable.
4. Consent and data controls. Tests: with consent off nothing is written;
   delete removes every file; no absolute path or user name in any export.
5. Replay panel and video. Tests: frame count matches the timing mode; the
   last video frame equals the final canvas render.
6. MCP server: listener, `widerpro-mcp` helper, the 5 tools, live drawing,
   indicator, confirmation. Tests: a scripted JSON-RPC client lists tools,
   draws a stroke with pressure, reads it back, gets an image; an invalid
   script returns `isError` with the line; one `wp_do` undoes in one step.
7. Full coverage: `set` paths and `wp_help` generated from the registries.
   Test: every command, tool and ParamSpec is reachable from WPL and
   recorded back to the same line.
7b. 3D coverage, built with the 3D phase: the 3D engine's operation log,
   the 3D verbs, the viewport tap, mesh hashes, viewport snapshots and
   `render` into 2D layers. Tests: a scripted model (a house with a
   boolean door and an array of windows) built through `wp_do` matches the
   same model built through the UI, hash for hash; a recorded 3D session
   replays exactly; a full background set stays within a fixed token
   budget; the rendered layer matches the camera view.
8. Dataset tools: note hotkey, phase dropdown, rating, A/B picker, export
   and a validator that replays every project.
9. Model prototype (separate repo).

Before any public release: the GPL question (the repo may use GPL code
such as Blender's core) must be settled, and the training notice stays an
opt-in choice.

## Chapter 2 — Workspace and views

| View | Status | Notes |
|---|---|---|
| Camera View | ✅ | Zoom/pan/rotate/mirror, camera frame mask, safe areas, onion skin, guides, grid / 12-16 field chart |
| Drawing View (isolated layer) | 🔶 | Light table + "highlight current art layer"; a separate isolated view is Phase 2 |
| Timeline | ✅ | Layer tree, exposures, keyframes, drag & drop, cell selection |
| Xsheet | ✅ | Vertical exposure sheet, typed cell entry, synced with the timeline |
| Tool Properties | ✅ | Context-sensitive options for every tool, presets |
| Colour View | ✅ | Palette list (priority, clone/duplicate), swatches, gradients, tint, protect, recolour |
| Library | ✅ | Templates (.wptl) with thumbnails, folders |
| Layer Properties | ✅ | Transform with per-channel keys, blend, opacity, art layer modes, effects |
| Reference View | ✅ | Images, zoom, mirror, eyedropper |
| Function View | ✅ | Graph editor with Bezier handles, ease presets |
| Onion Skin / Guides / Drawing Substitutions | ✅ | |
| Coordinate & Control Points view | ⏭ Phase 2 | Numeric key editing exists in Function View |
| Node View, Node Library | ⏭ Phase 3 | Compositing graph |
| Top / Side / Perspective 3D views | ⏭ Phase 4 | Multiplane 3D staging |
| Script Editor, Python console | ⏭ Phase 4 | Scripting API |
| Art Layer Manager (batch) | ⏭ Phase 2 | Per-layer art modes exist |
| Layers panel, Timesheet (Japanese), Effects panel, task pages | ✅ v2 | See "Delivered in v2" |

## Chapter 3 — Tools

✅ Select, Contour Editor, Smooth Editor, Perspective, Brush (vector + bitmap,
pressure), Pencil (variable width, caps/joins, line building), Text, Eraser
(vector + bitmap), Paint / Paint Unpainted / Repaint / Unpaint (click and lasso,
close-gap tolerance), Close Gap, Stroke, Line, Rectangle, Ellipse, Polyline,
Cutter, Dropper, Drawing Pivot, Zoom, Hand, Rotate View + Mirror View,
Transform (animate mode, peg selection, motion path), Onion Skin, Light Table,
Grid / Field Chart, spring-loaded shortcuts, remappable shortcuts.

⏭ Phase 2: Centerline Editor, Envelope, Pencil Editor, Pencil Line Retouch,
Edit Gradient/Texture gizmo, Stamp, Ink (segment recolour), Morphing tool,
Reposition All Drawings, Shift & Trace, separate Translate/Rotate/Scale/Skew
tools, Maintain Size, Spline Offset, Photoshop .abr brush import.

## Chapter 4 — Drawing engine and colour

| Feature | Status |
|---|---|
| Vector (contour + centreline) and bitmap art | ✅ |
| Textured vector brushes, paper texture, dual tip | ⏭ Phase 2 |
| Four art sub-layers (Overlay, Line, Colour, Underlay) | ✅ |
| Colour-ID palettes, priority list, cloned palettes, tint, protect, recolour | ✅ |
| Gradient swatches | ✅ (bitmap texture swatches ⏭ Phase 2) |
| Create Colour Art from Line Art | ⏭ Phase 2 |
| Pressure, tilt, stabiliser (average + pull string), pressure curve | ✅ |
| Drawing guides: ruler, square grid, isometric, 1/2/3-point perspective, symmetry (V/H/dual) | ✅ |
| Curvilinear 3/4/5-point and 360° guides | ⏭ Phase 2 |
| Scanning / vectorisation (Pix2vec) | ⏭ Phase 3 |

## Chapter 5 — Animation

| Feature | Status |
|---|---|
| Exposures: extend (F5), +/-, 1s/2s/3s/4s, insert/remove cells, cycles, ping-pong | ✅ |
| Drawing substitutions, K/B/I marks, onion-skin mark filter | ✅ |
| Keyframes: motion (smooth / linear) and stop-motion | ✅ |
| Function curves, Bezier ease, set ease for selected keys | ✅ |
| Pegs (transform parents), pivots, motion paths | ✅ |
| Camera animation (pan, zoom, roll) | ✅ |
| Breakdown Pose Assistant, Paste Special, 3D Path mode | ⏭ Phase 2 |
| Vector morphing with hints | ⏭ Phase 2 |
| Audio tracks, waveform, scrubbing, lip-sync chart | ⏭ Phase 2 |

## Chapter 6 — Rigging

✅ Pegs, nested groups, embedded drawing pivot, layer effects.
⏭ Phase 3: Auto-Patch, cutters/mattes as compositing, Z-nudging, sync layers,
action templates & pose copier, bone/curve/envelope/FFD/weighted deformers,
kinematic output, IK, constraints, master controllers.

## Chapters 7–8 — Compositing, FX, particles, 3D

✅ Per-layer blend modes and effects, adjustment layers, precomp groups, and
the v2 satsuei effects and generator layers. 🔶 16-bit and EXR export exist;
⏭ Phase 3: node-based compositing graph, matte/cutter nodes, 32-bit float
pipeline, OCIO. ⏭ Phase 4: simulated particle systems (v2 has procedural
particle generator layers), 3D
models, game engine export (Phase 1 already exports sprite sheets + JSON).

## Chapter 9 — Storyboarding

⏭ Phase 4: panels/scenes/sequences, animatic editing, captions, PDF export.

### Several projects in tabs

✅ `core/ProjectSession.h` holds an open project that is not in front: its pages,
its own undo history and where one was in it. `Document::exchange()` swaps one in
at once, without copying or writing. `app/tabs/ProjectTabs` knows what the window
needs for each: autosave file, saving, view, workspace. The strip is in the top
bar; layers dragged onto a tab are copied there; connected apps have `tab`,
`close` and `wp_get projects`. 🔶 Open: a recording ends at a switch and a new one
begins; hidden projects stay in memory whole (only their render caches go); the
tabs of the last time are not opened again at the start.

## Chapter 10 — Platform

| Feature | Status |
|---|---|
| C++20 / Qt 6, Windows x64 + ARM64, macOS universal, Linux x64 + ARM64 | ✅ |
| HiDPI, dark / light / midnight themes, workspaces | ✅ |
| JSON project format, templates, palettes, autosave + recovery | ✅ |
| Export: PNG sequence, GIF, sprite sheet, MP4 / MOV / WebM via FFmpeg | ✅ |
| Studio interchange: PSD/PSB, OpenToonz .tnz import, XDTS, 16-bit PNG/TIFF, OpenEXR, .wpkg | ✅ v2 |
| Command-line batch rendering | ⏭ Phase 2 |
| Installers (MSI/NSIS), code signing, notarisation | ⏭ Phase 2 |
| Database server / multi-user | ⏭ Not planned |
