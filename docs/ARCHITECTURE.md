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
| `src/render` | `Renderer`: draws drawings/layers/onion skins, applies layer effects, renders output frames and thumbnails |
| `src/io` | Project/template/palette files (`ProjectIO`), import and export |
| `src/canvas` | `CanvasView` (the Camera View: navigation, tablet input, overlays) and `CanvasBar` |
| `src/tools` | `Tool` base class, `ToolManager`, `ToolRegistry`, `ToolSupport` (DrawingEdit, Stabilizer) and the tools |
| `src/panels` | Dockable panels ("views") and `PanelRegistry` |
| `src/guides` | Drawing guide maths/painting (`GuideMath`) |
| `src/widgets` | Reusable widgets (`OptionsForm`, `SliderSpin`, ...) |
| `src/app` | `MainWindow`, `Application`, `Theme`/`icon()`, `Preferences`, `ActionManager`, `CommandRegistry`, `PlaybackController`, `BuiltinCommands` |
| `resources/icons` | SVG icons, auto-embedded as `:/icons/<path>.svg` |

## Extension points (no central file to edit)

**Tool** – subclass `wp::Tool` (see `tools/BrushTool.*` as the reference) and add
`WP_REGISTER_TOOL(MyTool)` inside `namespace wp` in the `.cpp`. Give it an
`id()`, `name()`, `category()`, `order()`, optional `defaultShortcut()` and an
icon at `resources/icons/tools/<id>.svg`. The toolbar, the Drawing > Tools menu,
shortcuts (spring-loaded) and the Tool Properties panel pick it up automatically.

**Panel** – a `QWidget` plus, in the `.cpp`:

```cpp
WP_REGISTER_PANEL({"timeline", QT_TRANSLATE_NOOP("wp::Panels", "Timeline"),
                   Qt::BottomDockWidgetArea, /*visible*/ true, /*order*/ 10, /*tabGroup*/ "bottom",
                   [](const wp::AppContext &ctx, QWidget *parent) -> QWidget * {
                       return new TimelinePanel(ctx, parent);
                   }})
```

Panels in the same `tabGroup` are tabbed together. Existing groups:
`"right-top"` (Tool Properties, Layer Properties), `"right-bottom"` (Colour,
Library, Reference, Onion Skin, Guides), `"bottom"` (Timeline, Xsheet, Function
Curves, Drawing Substitutions).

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

## UI style

* Clean and minimal. Use the theme: `Theme::colors()` for custom painting,
  `wp::icon("tools/brush")` for icons (SVG, strokes drawn in `#d0d4dc`, which is
  recoloured per theme). Don't hard-code dark/light colours.
* Build option panels with `OptionsForm` (`addSection`, `addSlider`, `addCheck`,
  `addCombo`, `addButtonRow`, `addColor`).
* All user-visible text through `tr()` / `QCoreApplication::translate`.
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
  label, kind Number/Color/Bool/Choice, range) so panels build editors
  generically.
* **Camera**: `Scene::cameraMatrixAt(frame)` includes `Scene::cameraShake`;
  use it (not `camera.matrixAt`) wherever the rendered camera is needed.
* **Tool options bar**: tools may implement `Tool::createOptionsBar()` (one
  compact row of their most used options).
