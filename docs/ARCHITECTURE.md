# WiderPro architecture guide

C++20, Qt 6 Widgets (Qt 6.5+; CI uses 6.8.3), CMake. Namespace `wp`. Targets Windows
(x64 + ARM64, MSVC), macOS (universal) and Linux.

## Build and test (Linux)

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Every `.cpp`/`.h` under `src/` is compiled automatically (glob), and every
`tests/tst_*.cpp` becomes a test executable. **Never edit `src/CMakeLists.txt`
to add files.** Re-run the configure step after adding new files.

## Source layout

| Folder | What lives there |
|---|---|
| `src/core` | Data model: `Scene`, `Layer`, `Drawing` (4 art layers), `Palette` (colour ids), `AnimatedValue`/`LayerTransform`, `Guide`, `Document` (undoable operations + signals), `Commands` |
| `src/geom` | Pure geometry: stroke outlines, smoothing, clipping (`StrokeGeometry`), paint-bucket region detection (`FillAlgorithm`) |
| `src/render` | `Renderer`: draws drawings/layers/onion skins, applies layer effects, renders output frames and thumbnails; parallel band rendering (`canRenderInBands`, `renderInBands`). `Effects`/`Generators` and `render/fx/`: satsuei effects and procedural layers |
| `src/io` | Project/template/palette files (`ProjectIO`), import and export. Studio formats: `io/psd` (PSD/PSB), `io/opentoonz` (.tnz import), `io/exr`, `io/package` (.wpkg), `io/xdts` (timesheet exchange) |
| `src/canvas` | `CanvasView` (the Camera View: navigation, tablet input, overlays, render caches) and `LayerRunCache` |
| `src/tools` | `Tool` base class, `ToolManager`, `ToolRegistry`, `ToolSupport` (DrawingEdit, Stabilizer) and the tools |
| `src/panels` | Panels and `PanelRegistry` |
| `src/guides` | Drawing guide maths/painting (`GuideMath`) |
| `src/widgets` | Reusable widgets. `widgets/kit`: the controls everything is made of, see `docs/UI.md`. `OptionsForm`: settings as rows |
| `src/app` | `MainWindow`, `Application`, `Theme`/`icon()`, `Preferences`, `ActionManager`, `CommandRegistry`, `PlaybackController`, `BuiltinCommands`. `app/shell`: the window around the canvas: `ToolStrip`, `QuickBar`, `CanvasFrame`, `PanelHost` with its layouts (`PageManager`), `TopBar`, command palette (Ctrl+Shift+P), radial menu, quick resize. `app/welcome`: the start screen, recent projects and sizes per kind |
| `resources/icons` | SVG icons, auto-embedded as `:/icons/<path>.svg` |

## Extension points (no central file to edit)

**Tool** – subclass `wp::Tool` (see `tools/BrushTool.*` as the reference) and add
`WP_REGISTER_TOOL(MyTool)` inside `namespace wp` in the `.cpp`. Give it an
`id()`, `name()`, `category()`, `order()`, optional `defaultShortcut()` and an
icon at `resources/icons/tools/<id>.svg`. The toolbar, the Drawing > Tools menu,
shortcuts (spring-loaded), the option card and the Options panel pick it up
automatically. `ToolStrip::defaultSlots()` puts tools of one family behind one
button.

**Panel** – a `QWidget` plus, in the `.cpp`:

```cpp
WP_REGISTER_PANEL({"timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"),
                   Qt::BottomDockWidgetArea, /*visible*/ true, /*order*/ 10, /*tabGroup*/ "bottom",
                   [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * {
                       return new TimelinePanel(ctx, parent);
                   }})
```

`PanelHost` creates a panel when it is first shown. `PageManager::builtinPages()`
says which panels a workspace shows and where. A panel opened from the menu goes
to where it was last, or to the area given here.

**Menu command** – register in any `.cpp`:

```cpp
WP_REGISTER_COMMAND({"file.export", QT_TRANSLATE_NOOP("wp::Commands", "&Export..."), "File", 520,
                     "Ctrl+E", [](const wp::AppContext &ctx) { ... },
                     /*enabled*/ {}, /*checked*/ {}, /*icon*/ "actions/export"})
```

Menus: `File Edit View Drawing Animation Timeline Layer Scene Window Help`, with
optional submenus (`"File/Import"`). Items are sorted by `order`; each hundred is a
separator group. Shortcuts are portable text (`"Ctrl+Shift+E"`) or
`QKeySequence::StandardKey`. Never construct a `QKeySequence` at static-init time.

Reserved command orders: File 100-299 (new/open/save), 300-399 Import,
500-599 Export, 900 Quit. Check `app/BuiltinCommands.cpp` for ids and
shortcuts already in use before adding new ones.

## Coordinates

* **Stage** (scene) coordinates: pixels at 100% camera, origin at the camera
  centre, +y down. `Scene::cameraRect()` is the camera frame.
* **Drawing (local)** coordinates: a layer's art space.
  `layer.worldTransform(frame)` maps local → stage; tools use
  `DrawingEdit::toLocal()`.
* **View** coordinates: `CanvasView` widget pixels.
  `canvas->stageToView()` / `viewToStage()`; `canvas->viewScale()` = view px per
  stage unit. Tool overlays are painted in view coordinates.

## Changing data: always through `Document`

* Read freely from `doc->scene()`. **Write only through `Document` methods** so the
  change is undoable and signals fire.
* Drawing edits: use `DrawingEdit` (see `tools/ToolSupport.h`): `begin()`, edit
  `edit.art()` in place (call `edit.touch()` to repaint), then `commit(tr("..."))`
  or `cancel()`. It creates a drawing on an empty cell in the same undo step.
* Whole-drawing replacement: `doc->setDrawing(layerUid, drawing, text)`.
* Layer properties / effects: `doc->modifyLayer(uid, text, fn, mergeKey)`.
* Transform/keyframes: `doc->setChannelValue`, `insertKeyframe`, `removeKeyframes`,
  `setKeyInterpolation`, `modifyTransform(uid, text, fn, mergeKey)`.
* Palettes: `doc->modifyPalettes(text, fn, mergeKey)`. Camera: `modifyCamera`.
  Guides: `modifyGuides`. Exposure: `setExposure`, `exposeDrawing`,
  `extendExposure`, `increaseExposure`, ... Drawings: `createDrawing`,
  `renameDrawing`, `deleteDrawing`, `setDrawingMark`. Layers: `addLayer`,
  `insertLayer`, `removeLayer`, `duplicateLayer`, `moveLayer`.
* Pass a `mergeKey` (e.g. `"opacity-slider"`) for continuous edits such as slider
  drags so they become one undo step.
* Several operations as one undo step: `doc->beginMacro(text)` ... `endMacro()`.
* Non-undoable editing state: current frame/layer/art layer/colour,
  `ViewOptions`, `OnionSkinSettings`, `CellSelection` (timeline selection).

Signals to listen to (`Document`): `sceneChanged` (repaint), `layersChanged`
(tree), `layerChanged(uid)`, `drawingChanged(uid, name)`, `exposureChanged(uid)`,
`paletteChanged`, `cameraChanged`, `guidesChanged`, `sceneSettingsChanged`,
`documentReset` (new/open: rebuild everything), `currentFrameChanged`,
`currentLayerChanged`, `currentArtLayerChanged`, `currentColorChanged`,
`viewOptionsChanged`, `onionSkinChanged`, `cellSelectionChanged`.

## Projects and timelines

The active `Scene` owns the inactive scenes in `otherTimelines`. Switching
moves the scene objects without changing layer addresses. Timeline operations
are undoable so commands from earlier edits run against the correct tree.
A duplicate keeps internal IDs for matte and timesheet references. A document
reset invalidates view caches when switching, even if IDs match.

A `.wpro` file is a container (`io/ProjectContainer`, crate `wp-project`): one
compressed chunk with its own checksum per drawing and per mask picture, then
the rest of the project, then an index. The JSON inside is the one `ProjectIO`
makes (`io/ProjectHooks.h` takes out the coordinates, pictures and drawings),
so a new field only needs adding there. A `SaveCache` lets the next save copy
the chunks of drawings that did not change. It knows them by their shared data:
a member added to `Drawing`, `ArtContent` or `BitmapCanvas` must be added to the
comparison in `ProjectContainer.cpp`, which stops compiling until it is.
The window writes through `app/ProjectSaver` on a thread of its own.

Older files are that JSON as text and still open (version 1 for single
timelines, 2 for multiple; the optional SHA-256 field covers the compact JSON
with the field omitted). Local file-object paths are relative to the project folder
on disk and absolute in memory. Opening a project uses embedded artwork.
Only an explicit reload or relink reads the source image.

Canvas size and resolution changes operate on the active timeline. Camera-space
anchor displacements move the top-level layers and stage-space masks once.
Resolution changes prepare the scaled art before committing one undo macro.
The temporary bitmap budget is 512 MiB. Cancellation discards the prepared art.

## Vector stroke editing and rendering

`geom/VectorLines` fits freehand geometry, joins endpoints, edits sections
and evaluates non-destructive stroke modifiers. Selection commands use the
Select tool's art slots, including the active sub-layer, and one `DrawingEdit`
per operation. Redraw previews leave the drawing unchanged until release.

`DrawingStyle` carries the exposure frame into the renderer. For animated
strokes, age is measured from `Layer::exposureStart`. Line boil uses a
deterministic seed derived from the stroke ID and age. Animated strokes skip
the static layer run cache. Unmodified strokes keep the outline cache.
Standalone thumbnails show the completed line without motion.

## Selection area

`Document::selection()` is a raster `SelectionMask` (`core/Selection.h`, stage
coordinates, Alpha8 + origin + scale), separate from the Select tool's lifted
items. Change it only with `setSelection` / `clearSelection` (one undo step,
`selectionChanged`); it is not saved in project files. Bitmap edits are
clipped to it: `RasterBrushStroke::setClip` live (soft edges blend), and
`DrawingEdit::commit` as a net for every other bitmap tool (skipped when a tool
clipped live: `setSelectionClippedLive`). Operations (wand, from layer, invert,
grow, mask from selection) live in `tools/SelectionOps.h`. The
**Selection menu** (`app/SelectionCommands.cpp`, commands `selection.*`) exposes
them: Select All, Deselect, Invert, Grow / Shrink / Feather, Selection from
Layer (replace / add / subtract / intersect) and Convert Selection to Layer Mask.

## Layer masks and clipping

`Layer::mask` (`std::optional<LayerMask>`, `core/Layer.h`) is a per-layer raster
mask: `art.bitmap` alpha marks where the mask differs from its base state
`outsideVisible` (reveal all / hide all), `enabled` switches it off without
deleting it, `linked` makes it follow the layer's transform (otherwise it sits
in stage coordinates). It is edited with the bitmap tools while
`Document::editingMask()` is on (brush reveals, eraser hides via
`DrawingEdit::maskInvertsPaint()`); `Layer::hasActiveMask()` is what the
renderer tests. `Layer::clipToBelow` clips a layer to the alpha of the layer
under it. Both are changed only through `Document::modifyLayer` (undoable); the
commands live in `app/LayerSettingsCommands.cpp` (`layer.addMask`,
`layer.editMask`, `layer.invertMask`, `layer.clipToBelow`, ...).

## Layer compositing and art conversion

* Keep existing numeric `BlendMode` values stable in project files. The first
  13 modes use Qt composition. `render/LayerBlend` combines the extended modes
  with the destination image, accounting for both alpha values and opacity.
  It also thresholds monochrome art before effects without modifying the cel.
* New folders default to Pass Through. A Normal group with child blends uses
  its own surface. Pass Through lets children see the parent backdrop. A mask
  or reduced opacity mixes the before and after images once. Effects on the
  group itself and clip groups use isolated surfaces. The canvas must keep composited groups together.
* `app/LayerArtCommands` prepares all drawings before converting art in a
  single undo macro. `merge::transferDown` reuses the timing-aware merge
  renderer and empties the upper layer’s exposed drawings in the same macro.
* `fillops::ApplyTo::VisibleLayers` collects editable drawings at the playhead.
  The eraser previews its path and applies it in drawing-local coordinates on
  release. This also works when the active cell is empty.
* Exercise these paths with `tst_layer_art`, `tst_canvas` and `tst_clip_import`.

## Merging, selection layers and correction layers

* **Merge** (`render/MergeLayers.h`, Layer > Merge): renders the source layers
  through `Renderer::drawLayer` (filter = the sources) once per distinct
  combination of exposed drawings (per frame when a transform is animated)
  into bitmap art of the target layer's Line art layer, one undo macro each.
  The target's opacity, mask and effects are baked in and reset.
* **Selection layers**: `Layer::selectionStore` drawing layers (hidden, never
  rendered, saved) hold a selection as bitmap alpha in stage coordinates
  (`core/SelectionLayers.h`).
* **Correction layers**: `Layer::correction` (`CorrectionInfo`: role, author,
  colour, date). Tinted on the canvas, skipped by output renders unless
  `Renderer::Options::includeCorrections` (`core/CorrectionLayers.h`).
* **Mesh Transformation** (`geom/MeshWarp.h`, `tools/MeshWarpOps.h`), vector
  magnet / post correction (`geom/VectorMagnet.h`) and Adjust Line Width
  (`geom/LineWidth.h`) keep their maths in `geom/` so tests need no canvas.

## Wrap-around layers, shortcut presets, episodes

`Layer::wrapAround` (G159, optional `wrapTileWidth/Height`, 0 = camera size)
makes a layer tile: `Renderer::drawCel` repeats it on the canvas when
`DrawingStyle::wrapTile` is set (never for `Options::output`), and
`DrawingEdit` pads the edited bitmap with the neighbouring tiles (`core/WrapTile`)
then folds changes back modulo the tile on commit; `FillOps` folds its results
the same way. Shortcut presets (G160) are JSON id-to-key maps in
`resources/shortcuts/` applied by `app/ShortcutPresets`. An episode (G185) is a
`.wpep` JSON file listing cut `.wpro` files (`io/episode/Episode`); the manager
dialog reads cut details and renders the episode on worker threads from the
files on disk.

## Colours, palettes, art layers

Art never stores RGB: strokes and fills hold a `ColorId`; the colour comes from
`scene.palettes.colorOf(id)` / `brushOf(id, rect)`. The first palette in the list
that defines an id wins (cloned palettes keep ids → day/night swaps). Protected
swatches (`Swatch::isProtected`) must not be painted over or erased.

Each `Drawing` has four `ArtContent`s in render order Underlay, Colour, Line,
Overlay (`ArtLayer` enum). Each art layer of a layer is `ArtMode::Vector` or
`ArtMode::Bitmap` (`layer.artMode[int(artLayer)]`). Vector art = `strokes`
(`StrokeType::Brush/Pencil/Invisible`) + `fills` (`FillRegion` paths). Bitmap art =
`bitmap` (`BitmapCanvas`, grows with `ensureCovers`).

## Symbols, library, storyboard

A **symbol** is a timeline that is no page (`Scene::symbol`, `core/Symbols`),
kept in `otherTimelines`, so saving, undo, snapshots and recordings treat it like
any timeline; `pages::names` leaves it out. A layer of `LayerType::Instance`
shows one by id (`Layer::instance`, `core/SymbolInstance.h`). `Scene::book` on an
inactive timeline points to the scene that holds the symbols: call
`symbols::link` after adding, removing or swapping timelines. Instances are
drawn from the symbol's own art; `render/SymbolPictures` shares one rendered
picture among the instances of a folder for one pass only. Code that walks
`drawingLayers()` does not see instances. `tools/symbols` has entering and
leaving (`SymbolEditing`), `panels/library` the panel and the built-in symbols,
`geom/ShapeInbetween` the shape in-betweens, `core/Storyboard` the shots (each a
page).

## Canvas render caches (read before touching rendering or `Document`)

The canvas stays interactive on 1000+ layer cuts through caches that all rely
on `Document` notifications. A scene change that does not go through a
`Document` method (or at least a `notify*` call) leaves stale pixels on screen.

* **Change generations**: every notify stamps the layer it is scoped to (or
  the whole scene) via `Document::layerGeneration(uid)` / `sceneGeneration()`.
  Scope a notify to a layer only when the change affects that layer alone.
* **Split caches** (`CanvasView`): layers below / the current layer / above.
  A change scoped to the current layer re-renders only that layer (~5 ms).
* **Run cache** (`LayerRunCache`): runs of 4+ layers that look the same on
  every frame are rendered once; frame changes only draw the others. Keyed by
  members, their generations (incl. parents) and the view, so never stale.
  Layers inside a group that composites on its own are never cached.
* **Frame cache** (`CanvasView`): final pictures of frames shown after a frame
  change; cleared on any content, view, option, current-layer or size change.
* **Moved-view preview**: pan/zoom/rotate draw the cached images moved along,
  and the canvas renders properly once the view rests (`viewMoved()`).
  Use `invalidate()` for anything that changes content or options.
* **Band rendering**: layers without offscreen compositing are rasterised in
  horizontal bands on `Renderer::renderThreadPool()`. Code reachable from
  `Renderer::drawLayer` must only read shared data (no lazy caches, no
  non-const container access); `QPainterPath` objects shared between threads
  must be per-thread copies (see `bandSafePath`).
* Debug switches: `WIDERPRO_SERIAL_RENDER=1`, `WIDERPRO_NO_RUN_CACHE=1`,
  `WIDERPRO_NO_FRAME_CACHE=1`, and `WIDERPRO_VERIFY_CACHES=1`, which compares
  every painted frame with a direct render and warns about stale caches (run
  it after adding code that changes the scene). Plan and measurements: `docs/PERF-PLAN.md`.

## UI style

* Clean and minimal. Use the theme: `Theme::colors()` for custom painting,
  `wp::icon("tools/brush")` for icons (SVG, strokes drawn in `#d0d4dc`, which is
  recoloured per theme). Don't hard-code dark/light colours.
* Build option panels with `OptionsForm` (`addSection`, `addSlider`, `addCheck`,
  `addCombo`, `addButtonRow`, `addColor`).
* All user-visible text through `tr()` / `QCoreApplication::translate`.
* Bars next to the canvas go in a `ClipBox` so they clip instead of widening
  the canvas column (which would squeeze every dock).
* Tools can provide `createOptionsBar()` (3–6 most used options, shown above
  the canvas); the full set stays in Tool Properties.
* Pages (Draw, Animate, Timesheet, Paint, Composite, Export, Ctrl+1..6; Webtoon, Slides, Studio) are
  defined in `PageManager::builtinPages()` by panel id.
* Panels that use Delete/Copy/Paste/Enter themselves must accept the
  `QEvent::ShortcutOverride` for those keys while they have focus, otherwise the
  global Edit actions (which go to the canvas tool) fire instead.

## Portability rules (Windows/MSVC, macOS, Linux)

* No `M_PI` (use `std::numbers::pi`), no GCC-only extensions, no VLAs, no `and`/`or`
  keyword spellings, no `__attribute__`. `#include` what you use.
* Use Qt file/path APIs (`QDir`, `QFileInfo`, `QStandardPaths`), never hard-coded
  separators or Unix paths.
* Long-running work (export) must not freeze the UI: use `QProgressDialog` with
  `processEvents`, or `QtConcurrent`.
* Code style: `.clang-format` (WebKit-based, 100 columns). Member variables `m_name`.

## Tests

Add `tests/tst_<area>.cpp` (QtTest, `QTEST_MAIN`). Tests run headless
(`QT_QPA_PLATFORM=offscreen`). Test logic (Document operations, geometry,
import/export) rather than pixels where possible.

## Anime production model (v2)

* **Cel sub-layers**: `Layer::subLayers` (`SubLayerDef`: name, role Normal /
  Rough / ColourTrace / Notes, anchor art layer, vector/bitmap, visible, locked,
  opacity) are shared by every drawing of the layer; each drawing stores their
  content in `Drawing::subArt[uid]`. `Document::currentSubLayer()` (0 = the art
  layer itself) is what `DrawingEdit::art()` edits. `Renderer::drawCel` draws a
  drawing with its sub-layers; Notes (and Rough, unless asked) are left out of
  renders (`Renderer::Options::output`). APIs: `addSubLayer`, `removeSubLayer`,
  `modifySubLayer`, `setCurrentSubLayer`.
* **Timesheet**: `Scene::timesheet` (dialogue entries, camera notes, memos;
  `Document::modifyTimesheet`), per-layer `cellNotes` (mouth shapes, marks) and
  `charts` (in-between charts) via `modifyLayer`; `Scene::cut` (`CutInfo`,
  `Document::setCutInfo`); `secondsPlusFrames()`.
* **Layer types**: `Adjustment` (its effects apply to everything below it in
  the same parent) and `Generator` (`Layer::generator`, rendered by
  `render/Generators.cpp`). Groups/pegs with effects or a blend mode composite
  like precomps. `Layer::shy`, `ViewOptions::hideShyLayers`,
  `ViewOptions::soloLayer`.
* **Effects**: `LayerEffect::Type` covers basic and compositing effects;
  extended ones are implemented in `render/Effects.cpp`
  (`applyExtendedEffect`). `LayerEffect::paramSpecs(type)` and
  `GeneratorSettings::paramSpecs(type)` describe parameters (`ParamSpec`: key,
  label, kind Number/Color/Bool/Choice/Curve/Layer/ColorMap, range; Curve is a
  `ResponseCurve` point list, Layer another layer's uid picked in the UI, ColorMap
  colour override pairs, see `core/EffectParams.h`) so panels build editors
  generically.
* **Camera**: `Scene::cameraMatrixAt(frame)` is the camera that is on at that
  frame, with its follow rig and `cameraShake`; use it (not `camera.matrixAt`)
  wherever the rendered camera is needed. `core/CameraRig` holds the rest
  (follow, further cameras and switches, ready-made moves); changes go through
  `Document::modifyCameraState`. The followed path is worked out once and dropped
  on every document change. A layer's `PosZ` is its distance: `worldTransform`
  applies the parallax, so canvas, tools and export agree. `tools/camera` has
  the tool, looking through, tracking (Rust `wp_track_find`) and the views.
* **Tool options bar**: tools may implement `Tool::createOptionsBar()` (one
  compact row of their most used options).
