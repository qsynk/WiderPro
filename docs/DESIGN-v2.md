# WiderPro v2 — universal interface and anime production features

WiderPro does not copy one application. It combines what professionals praise
in each (see `research/VIDEO-ANALYSIS.md`) into one consistent, clean
interface aimed at studio-quality anime, hand-drawn animation, 2D+3D work and
compositing.

| Borrowed from | Idea |
|---|---|
| DaVinci Resolve, Blender | Task **pages** (Draw / Animate / Timesheet / Paint / Composite / Export) switchable from the top bar |
| Photoshop, Clip Studio, Krita | **Contextual tool options bar** above the canvas; Layers panel with thumbnails; quick brush resize by dragging |
| Clip Studio Paint | **Cel sub-layers** (animation folders), 3D reference models |
| OpenToonz, Harmony (Japanese workspace) | **Vertical timesheet** with dialogue / camera / memo columns; selective eraser by colour; palette-based ink & paint |
| Krita | **Onion skin bars** you drag; pin layers to the timeline |
| TVPaint | Light table with opacity curve; paper-like brush feel |
| After Effects | **Adjustment layers**, precomp groups, null/peg rigs, satsuei effects, shy/solo layers, colour labels |
| VS Code, Figma, Blender (F3) | **Command palette** (Ctrl+Shift+P; Ctrl+K is Motion Key) to run anything by name |
| Krita pop-up palette, Blender pie menus | **Radial menu** for pen users (hold Tab) |
| Spine, Animate | Local / Parent / World transform modes, bones, symbols |

## 1. Layout

```
┌───────────────────────────────────────────────────────────────────────────┐
│ ≡ File Edit View … │ C.068 · A │ ↶ ↷ │  Draw  Animate  Timesheet  Paint  Composite  Export │ ⌘⇧P │
├───┬───────────────────────────────────────────────────────────┬───────────┤
│   │ [tool options bar: size ▬▬●  opacity ▬●  stabilizer ▾ …]  │ Colour    │
│ T │                                                           │ Swatches  │
│ o │                       canvas                              ├───────────┤
│ o │                                                           │ Layers    │
│ l │                                                           │ (+ cel    │
│ s │  frame 12 · 0+12 · A3                          37%  0° ⇋  │ sub-lyrs) │
├───┴───────────────────────────────────────────────────────────┴───────────┤
│ Timeline  /  Timesheet  /  Function curves                                   │
└───────────────────────────────────────────────────────────────────────────┘
```

* **Top bar** (one row, 40 px): menus on the left; cut chip (title / C.068 / part)
  that opens Cut Information; undo/redo; **page tabs** in the centre; command
  palette and settings on the right.
* **Pages** are named layouts (panel visibility, dock positions, preferred
  tool) stored per user: **Draw** (canvas large, layers + colour + timeline), **Animate**
  (timeline + onion skin + substitutions), **Timesheet** (vertical exposure
  sheet on the left, canvas right), **Paint** (palette, colour trace tools,
  references), **Composite** (layers with effects, effect stack, camera), **Export**
  (export settings + preview). The user can modify and save each page.
* **Tool rail** (left, 44 px): grouped flyout buttons with a small corner
  triangle showing more tools; foreground/background colour chips at the bottom.
* **Tool options bar** (above canvas, 34 px): the active tool's 3–6 most used
  options inline; "more…" opens Tool Properties.
* **Canvas HUD** (`CanvasBar`): frame, seconds+frames, layer name, drawing name
  (A3) and the art mode of the current sub-layer (bitmap / vector); the four
  sub-layer buttons (Overlay, Line, Colour, Underlay) show and switch the
  current sub-layer; zoom, rotation, mirror, onion, light table at the bottom bar.
* **Right column**: Colour + Swatches, Layers (scene stack and the current
  cel's sub-layers), Properties (layer, effects), Tool Properties.
* **Bottom**: Timeline (horizontal) with tabs for Function Curves, Drawing
  Substitutions; the Timesheet page shows the vertical sheet instead.

## 2. Design system

* Spacing scale 4 / 8 / 12 / 16 / 24 px. Control height 26 px, tool rail
  buttons 36 px, icons 20 px (rail 22 px), panel headers 28 px.
* Type: system UI font; body 12 px; secondary 11 px dim; section headers 10.5 px
  uppercase, letter-spaced; numbers tabular.
* Dark theme: canvas surround `#141518`, panels `#1d1e22`, raised `#25272c`,
  borders `#2e3036`, text `#e1e3e8`, dim `#8b909c`, accent `#4f8cff`.
  Semantic: key `#f5b13d`, breakdown `#5aa0ff`, in-between `#9aa0ab`, trace red
  `#ff5252`, trace blue `#4f8cff`, trace green `#3ccf7a`, warning `#f59e0b`.
* Minimal chrome: no heavy borders, 6–8 px radius on popups, tab underline for
  the active tab, hover backgrounds instead of outlines.

## 3. Feature modules (v2)

### A. Shell: pages, top bar, options bar, command palette, radial menu
Page system with built-in presets and user-saved layouts; top bar widget in the
menu bar corner; contextual tool options bar (tools implement `createOptionsBar()`);
command palette (fuzzy search over every action, tool, panel and page, with
shortcut hints, recent first); radial menu (hold Tab: 8 slots of tools/brush
presets, configurable); quick brush resize (Ctrl+Alt drag) and opacity
(Ctrl+Alt+Shift drag) with on-canvas feedback; flyout corner triangles; welcome
screen with recent files and scene presets ("TV anime 1920×1080 24 fps",
"Layout A4 @ 200 dpi 2338×1653", "Vertical short 1080×1920", "4K film").

### B. Layers panel
Photoshop/CSP-style stack for the scene (tree with groups/pegs), thumbnails,
visibility, lock, opacity, blend, colour labels, solo, **shy** (hidden from the
timeline), search/filter, and the current cel's sub-layers (add Rough / Clean /
Colour Trace / Shadow / Notes presets, reorder, anchor, vector/bitmap, opacity).
Must stay fast with 1000+ layers (model/view, lazy thumbnails).

### C. Timesheet
Paper-style vertical exposure sheet: sheet of 144 frames (6 s) with second and
half-second rules; columns Dialogue | cels A–F… | Camera | Memo; typing entry,
holds drawn as lines, seconds+frames counter; mouth-shape notation in cells;
in-between charts attached to key drawings; XDTS import/export; print/export to
PDF.

### D. Satsuei compositing
Implement every new effect type (diffusion, bloom, chromatic aberration, film
grain, paper texture, vignette, motion blur, colour grade, outline, posterize)
and generator (noise, light leak, particles with presets, speed lines, lens
flare) with presets ("Anime diffusion", "Sunlight para", "Night glow",
"Fireworks", "Sparkles", "Rain"); an Effects panel showing the stack of the
selected layer; camera-shake UI.

### E. Studio files and raw package
PSD/PSB layered import and export, OpenToonz scene import, 16-bit PNG/TIFF and
EXR sequences, layered PSD per frame, and a self-contained **`.wpkg` package**
(project + every asset, lossless) with File > Save as Package (.wpkg).

### F. Line and paint workflow
Selective eraser (only the chosen colour), colour-trace lines (red/blue/green)
with "convert trace lines to paint boundaries", annotation tools (arcs / path of
action / spacing marks / notes in Notes sub-layers), colour-coded onion skin per
key, layout paper template generator from Cut Information.

### G. Performance for 1000+ layers
Per-layer render caching keyed on content revision and frame, redraw only the
edited layer while drawing, lazy thumbnails, profiling scene with 1000 layers.
