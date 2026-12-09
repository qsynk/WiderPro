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
  (private personal project, GPL is fine).
- GPU rendering through Qt RHI (D3D12/11, Metal, Vulkan/OpenGL).
- Canvas/playback performance for 1000+ layer cuts: see `docs/PERF-PLAN.md`.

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

🔶 Phase 1 has per-layer blend modes and effects (blur, glow, drop shadow,
colour adjust, tint). ⏭ Phase 3: node-based compositing graph, matte/cutter
nodes, full filter library, 16/32-bit HDR, OCIO. ⏭ Phase 4: particles, 3D
models, game engine export (Phase 1 already exports sprite sheets + JSON).

## Chapter 9 — Storyboarding

⏭ Phase 4: panels/scenes/sequences, animatic editing, captions, PDF export.

## Chapter 10 — Platform

| Feature | Status |
|---|---|
| C++20 / Qt 6, Windows x64 + ARM64, macOS universal, Linux x64 + ARM64 | ✅ |
| HiDPI, dark / light / midnight themes, workspaces | ✅ |
| JSON project format, templates, palettes, autosave + recovery | ✅ |
| Export: PNG sequence, GIF, sprite sheet, MP4 / MOV / WebM via FFmpeg | ✅ |
| Command-line batch rendering | ⏭ Phase 2 |
| Installers (MSI/NSIS), code signing, notarisation | ⏭ Phase 2 |
| Database server / multi-user | ⏭ Not planned |
