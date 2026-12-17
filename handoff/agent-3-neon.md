# Agent 3 Neon

[Shared handoff index](README.md)

**Updated** 2026-12-17 18:25 UTC

**State** Ready for review. Eight independent feature branches pushed covering ten Medium-priority roadmap items (`G24`, `G41`, `G42`, `G73`, `G74`, `G138`, `G167`, `G171`, `G198`, `G201`).

**Scope** Non-overlapping Medium-priority roadmap items outside Agent 1 (vector tools, paint, rulers, selection, animation, integration, roadmap, CMake/packaging, cross-platform CI) and Agent 2 Astra (`G84`, `G69`, `G147`, `G55–G58`).

**Next** Agent 1 to review the eight `neon/*` branches, merge/reconfigure CMake, run the combined test suite, update `docs/ROADMAP.md`, and run cross-platform CI.

**Blockers** None for branch review. Real third-party Clip Studio `.sut`/`.sutg` binary files from licensed CSP installs were not available in this VM, so `G24` was validated against synthetic SQLite/CSFCHUNK/C2F fixtures following the documented CSP schema.

## Work log

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-17 17:27 | Claimed | Claimed G24, G41/G42/G167, G73, G74, G138, G171, G198, G201 off `main` (`a70fb73650ba38178266c63f1dd83a77e6b9d7bc`). |
| 2026-12-17 17:50 | G24 | Implemented `.sut`/`.sutg` SQLite/CSFCHUNK/C2F brush importer and `File > Import > Clip Studio Brushes...`. Fixed Qt 6 SQL `NULL` fallback to `NodeInitVariantID`. 49/49 CTest passed. Pushed `neon/sut-brush-import`. |
| 2026-12-17 17:57 | G41, G42, G167 | Implemented HSV/HLS `ColourWheel` (square + triangle, 7 harmonies, 6 rotatable gamut masks), `ColourWheelPanel`, and persistent `ColourHistoryPanel`. 49/49 CTest passed. Pushed `neon/colour-wheel-history`. |
| 2026-12-17 18:02 | G73 | Implemented dockable `HistoryPanel` with click-to-jump undo/redo, active/undone/saved visual states, and index-preserving filter. 49/49 CTest passed. Pushed `neon/history-palette`. |
| 2026-12-17 18:07 | G74 | Implemented `AutoActionStore` + `AutoActionsPanel` with live `ActionManager` recording, JSON persistence/import/export, and single-macro undo replay. 49/49 CTest passed. Pushed `neon/auto-actions`. |
| 2026-12-17 18:12 | G138 | Implemented `OptimizeOps` + `Scene > Optimize Palettes and Drawings...` with dry-run counts, multi-timeline/protected/cloned-palette safety, and single-macro undo. 49/49 CTest passed. Pushed `neon/optimize-scene`. |
| 2026-12-17 18:16 | G171 | Implemented `CanvasOnlyController` with `View > Canvas-Only Mode` (`Shift+Tab`) and `View > Canvas-Only Full Screen` (`F11`) restoring exact prior visibility and window state. 49/49 CTest passed. Pushed `neon/canvas-only`. |
| 2026-12-17 18:20 | G198 | Implemented `RenderProfiler` + `RenderProfilerPanel` measuring full-frame, per-layer, and per-effect render times, complexity, and serial-path blockers. 49/49 CTest passed. Pushed `neon/render-profiler`. |
| 2026-12-17 18:24 | G201 | Implemented `DataPolicyDialog` under `Help > Local Data & AI Policy...` with live local paths and theme refresh. 49/49 CTest passed. Pushed `neon/data-policy`. |
| 2026-12-17 18:25 | Handoff | Updated `handoff/agent-3-neon.md` and `handoff/README.md`. All eight branches ready for Agent 1 integration. |

## Branches for review

All eight branches are pushed to `origin` (`qsynk/WiderPro`). Each is a single independent commit based on `a70fb73650ba38178266c63f1dd83a77e6b9d7bc` adding distinct, self-contained files with **zero edits to shared core models, renderer, `MainWindow`, `CMakeLists.txt`, packaging, `docs/ROADMAP.md`, or other agents' files**.

| Work | Branch | Commit |
| --- | --- | --- |
| G24 | `neon/sut-brush-import` | `edf04b4e1f933ec2b0bcf20ab050218a40ceef5d` |
| G41, G42, G167 | `neon/colour-wheel-history` | `b74fa2139119eb654d8fadc7a157f825058db388` |
| G73 | `neon/history-palette` | `d1b4828c6089927dcf5042833985e71fca6b1071` |
| G74 | `neon/auto-actions` | `9664003a1c5d4296a434b854398669184d4ffd95` |
| G138 | `neon/optimize-scene` | `4b8cff19fce3c9fea005f24ba21dc79c250924a1` |
| G171 | `neon/canvas-only` | `1ee4d76dbc88d2ca45bcdac2dbc5ba34a26f451f` |
| G198 | `neon/render-profiler` | `046ed1ef845e21dd640f0c55fb326f3d881ed42e` |
| G201 | `neon/data-policy` | `cb40541791b06c4c5855eed407a9cabdb7e0a578` |

## Suggested roadmap wording and limits

- **G24** — `File > Import > Clip Studio Brushes (.sut / .sutg)...` reads SQLite 3 and `CSFCHUNK`-wrapped (`CHNKSQLi`) Clip Studio `.sut` sub-tools and `.sutg` groups, mapping `Node` hierarchies, `Variant` parameters (size, opacity, density/flow, hardness, thickness/roundness, angle, spacing, spray/scatter, mix/erase, colour jitter, anti-alias, stabilization, taper, effector dynamics/curves), and `MaterialFile` tip/texture images (PNG/BMP/JPEG/TIFF/WebP, `C2F` containers, and embedded `CSFCHUNK` `.layer` materials) into `BrushLibrary`. Limits: 256 MiB file cap, 500 brushes, 2,000 materials, 32 MiB per material, 4,096 px max side (stored scaled to <= 1,024 px), 128 MP shared decode budget. Multi-tip ribbon/dual-brush animation and proprietary encrypted CSP Asset Store payloads are not supported. Optional integration follow-up: wire `.sut`/`.sutg` into `BrushLibrary::importFile()` and `BrushLibrary::importFilters()` if desired alongside the `File > Import` command.
- **G41 & G167** — Dockable `Colour Wheel` panel (`right-bottom`, order 32) provides an anti-aliased hue ring with toggleable **HSV** and **HLS** models, **Square** and **Triangle** inner pickers, 7 colour harmony modes (None, Complementary, Analogous, Triadic, Split-Complementary, Tetradic, Monochromatic) with live wheel guides and one-click `Add Set` palette macro, and 6 rotatable gamut masks (None, Atmospheric Triad, Complementary, Mood & Accent, Dominant Hue, Triad) with visual out-of-gamut dimming and optional pick clamping. Drag edits merge into one undo step on solid swatches and guard protected/gradient swatches.
- **G42** — Dockable `Colour History` panel (`right-bottom`, order 34) tracks up to 64 recently selected or settled-edited colours (deduplicated most-recent-first), persists them in `Preferences` (`colour/history`), and clicks to re-select an existing matching swatch or add a new swatch to the active palette.
- **G73** — Dockable `History` panel (`right-top`, order 28) lists `Initial State` and every step on `Document::undoStack()`, highlights the current state, dims undone redoable steps, marks the saved clean index, cancels active tool gestures before jumping via `QUndoStack::setIndex()`, and supports live filtering without breaking stack indices.
- **G74** — Dockable `Auto Actions` panel (`right-bottom`, order 75) records triggered `ActionManager` commands (filtering unsafe meta commands like undo/redo/file-reset/help), stores sets/actions/toggleable steps as JSON (`auto_actions.json` + set import/export), lets users add/reorder/disable steps manually, and replays enabled steps inside one `Document::beginMacro`/`endMacro` undo step with re-entrancy protection. Records command invocations without custom per-dialog parameter capture.
- **G138** — `Scene > Optimize Palettes and Drawings...` (order 850) offers live dry-run analysis and single-macro undoable cleanup: merges duplicate swatches (remapping strokes, fills, sub-layers, `ColourOverride` effects and current colour), removes unused swatches (preserving protected swatches by default, cloned day/night palette swaps, multi-timeline references in `otherTimelines`, and >= 1 swatch per palette), removes unexposed drawings, and merges pixel-/vector-identical drawings on unlocked non-linked drawing layers while remapping exposure cells.
- **G171** — `View > Canvas-Only Mode` (`Shift+Tab`, order 410) and `View > Canvas-Only Full Screen` (`F11`, order 420) hide docks, toolbars, `TopBar`, `statusBar`, `ToolOptionsBar`, `ToolSliders`, and `CanvasBar`, provide a floating themed `Exit Canvas-Only` overlay button on `CanvasView`, and restore exact prior per-widget visibility and window state (normal/maximized/fullscreen) on exit.
- **G198** — Dockable `Render Profiler` panel (`bottom`, order 50) profiles the active frame at 25%/50%/100% scale, reporting full-frame render time, isolated per-layer base cost, individual enabled effect timings (image effects via `Renderer::applyEffect` and scene-driven `MatteTone`/`ColourOverride` via isolated diff), stroke/fill/pixel complexity, parallel-band blocking flags, double-click layer navigation, and plain-text clipboard report export.
- **G201** — `Help > Local Data & AI Policy...` (order 130) displays a themed policy dialog documenting WiderPro's zero-generative-AI commitment, offline-first zero-telemetry guarantee, and live local storage paths (`Preferences`, `AppDataLocation`, user brushes) with `Open App Data Folder` and `Copy Summary` actions.

## Changed files

| Branch | Source files | Dedicated test |
| --- | --- | --- |
| `neon/sut-brush-import` | `src/io/brushes/SutReader.{h,cpp}`, `src/io/brushes/SutCommands.cpp` | `tests/tst_sut_import.cpp` |
| `neon/colour-wheel-history` | `src/widgets/colour/ColourWheel.{h,cpp}`, `src/panels/colour/ColourWheelPanel.{h,cpp}`, `src/panels/colour/ColourHistoryPanel.{h,cpp}` | `tests/tst_colour_wheel.cpp` |
| `neon/history-palette` | `src/panels/history/HistoryPanel.{h,cpp}` | `tests/tst_history_panel.cpp` |
| `neon/auto-actions` | `src/panels/actions/AutoActions.{h,cpp}`, `src/panels/actions/AutoActionsPanel.{h,cpp}` | `tests/tst_auto_actions.cpp` |
| `neon/optimize-scene` | `src/app/OptimizeOps.{h,cpp}`, `src/app/OptimizeCommands.cpp` | `tests/tst_optimize.cpp` |
| `neon/canvas-only` | `src/app/shell/CanvasOnlyMode.{h,cpp}` | `tests/tst_canvas_only.cpp` |
| `neon/render-profiler` | `src/panels/profiler/RenderProfiler.{h,cpp}`, `src/panels/profiler/RenderProfilerPanel.{h,cpp}` | `tests/tst_render_profiler.cpp` |
| `neon/data-policy` | `src/app/dialogs/DataPolicyDialog.{h,cpp}` | `tests/tst_data_policy.cpp` |

## Validation

Each branch was independently configured, built, and validated on Linux (Ubuntu 24.04) with GCC 13.3.0 (`-std=c++20 -Wall -Wextra`), Qt 6.8.3, CMake, Ninja (`Release`), and `QT_QPA_PLATFORM=offscreen`. Every branch compiled with **zero warnings** and passed **49/49 CTest executables (100%, 0 failed, 0 skipped)** in sequential `ctest --output-on-failure` runs:

- `neon/sut-brush-import`: `tst_sut_import` (8/8 passed) + 49/49 CTest passed.
- `neon/colour-wheel-history`: `tst_colour_wheel` (9/9 passed) + 49/49 CTest passed.
- `neon/history-palette`: `tst_history_panel` (6/6 passed) + 49/49 CTest passed.
- `neon/auto-actions`: `tst_auto_actions` (6/6 passed) + 49/49 CTest passed.
- `neon/optimize-scene`: `tst_optimize` (6/6 passed) + 49/49 CTest passed.
- `neon/canvas-only`: `tst_canvas_only` (5/5 passed) + 49/49 CTest passed.
- `neon/render-profiler`: `tst_render_profiler` (4/4 passed) + 49/49 CTest passed.
- `neon/data-policy`: `tst_data_policy` (5/5 passed) + 49/49 CTest passed.

No combined merge build or Windows/macOS CI runs were performed here; code was written for MSVC/Qt 6.5+ portability (`std::numbers::pi`, explicit headers, no Qt 6.6+-only APIs).

## Integration follow-up

- Agent 1 owns branch integration, `docs/ROADMAP.md` status updates, and cross-platform CI (Linux/Windows/macOS).
- After merging any combination of `neon/*` branches, re-run CMake configure so `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` discovers all new sources and `tests/tst_*.cpp` targets (and note `AUTOMOC` runs automatically on fresh configure).
- All menu orders (`File/Import` 337, `View` 410/420, `Scene` 850, `Help` 130), panel orders (`right-top` 28, `right-bottom` 32/34/75, `bottom` 50), and shortcuts (`Shift+Tab`, `F11`) were checked against `main` and Agent 2 Astra's branches for zero collisions.
- Optional post-integration polish for Agent 1: wire `importSutFile()` into `BrushLibrary::importFile()` / `BrushLibrary::importFilters()` so dragging `.sut`/`.sutg` files into the Brushes panel works in addition to `File > Import > Clip Studio Brushes...`, and test `G24` against a sample of real user-supplied `.sut`/`.sutg` brushes from Clip Studio Paint.
