# Agent 3 Neon

[Shared handoff index](README.md)

**Updated** 2026-12-18 04:39 UTC

**State** Ready for review. Four independent pending feature branches pushed: Round 2 (`G141`, `G142`, `G143` off `985e0308a395c338e5f3b41bc10dcb20ccfdf804`) and Round 3 (`G165` Colorize Mask off `711792eeb7441568c8fa3d8732c7bc8fe6d18190`). This handoff update is on its own branch `neon/handoff-g165`; `main`, `handoff/README.md`, and `docs/ROADMAP.md` were left untouched for Agent 1 Astra.

**Scope** Round 3: `G165` (Colorize mask: flats from colour scribbles on rough bitmap lines). Round 2 (awaiting integration): `G141`, `G142`, `G143`. Round 1 (already integrated in `c498f56` / `985e030`): `G24`, `G41`, `G42`, `G73`, `G74`, `G138`, `G167`, `G171`, `G198`, `G201`.

**Next** Agent 1 Astra to review and integrate `neon/colorize-mask` (and `neon/onion-skin-fill-pick`, `neon/match-lines`, `neon/autopaint-lines`, plus `neon/handoff-g165`), reconfigure CMake after merging, run the combined suite, update `handoff/README.md` and `docs/ROADMAP.md`, and run cross-platform CI.

**Blockers** None.

## Work log

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-17 17:27 | Round 1 claimed | Claimed G24, G41/G42/G167, G73, G74, G138, G171, G198, G201 off `main` (`a70fb73650ba38178266c63f1dd83a77e6b9d7bc`). |
| 2026-12-17 17:50–18:25 | Round 1 complete | Implemented and pushed all 8 branches (`49/49` CTest each). Accepted and integrated by Agent 1 Astra into `origin/main` (`c498f56` / `985e030`). |
| 2026-12-18 03:00 | Round 2 claimed | Fetched `origin/main` (`985e0308a395c338e5f3b41bc10dcb20ccfdf804`, includes `c498f56`), audited existing fill, onion-skin, correction-layer, trace-line, and palette code for `G141`, `G142`, and `G143`. |
| 2026-12-18 03:43 | G141 | Implemented `OnionSkinSample.{h,cpp}` + `DropperTool` untinted onion-skin sampling (`Off`/`Fallback`/`Prefer`, Shift override, overlay badge) + `PaintTool` one-click pick-from-onion-skin-and-fill with atomic swatch+fill undo. Fixed hybrid vector fill sampling regardless of `layer.artMode`. `tst_onion_skin_fill` (8/8) + `67/67` CTest passed, 0 warnings. Pushed `neon/onion-skin-fill-pick`. |
| 2026-12-18 03:51 | G142 | Implemented `MatchLinesOps.{h,cpp}` + `MatchLinesCommands.cpp` (`Layer > Corrections > Match Lines (Merge Correction into Cel)...`, order 655) with relative transform mapping across parent pegs, automatic held-cel splitting vs uniform in-place merge, Above/Below placement, `KeepSource`/`CorrectionTint`/`CurrentColour` modes, `SelectionMask` + `lockAlpha` + lock enforcement, and single-macro undo. Fixed semantic bitmap comparison ignoring transparent padding on selection-clipped no-ops. `tst_match_lines` (8/8) + `67/67` CTest passed, 0 warnings. Pushed `neon/match-lines`. |
| 2026-12-18 03:57 | G143 | Implemented `AutoPaintLines.{h,cpp}` + `AutoPaintLinesCommands.cpp` (`Drawing > Clean Up > Autopaint Lines...`, order 722) supporting vector strokes, `ColourTrace` sub-layers, separated `Line`+`Colour` bitmaps, flat single-layer bitmaps, `Dominant`/`Darker`/`Lighter` pick rules, transformed cross-layer paint sampling, held-cel deduplication, `SelectionMask`, protected swatches, alpha preservation, and single-macro undo. `tst_autopaint_lines` (9/9) + `67/67` CTest passed, 0 warnings. Pushed `neon/autopaint-lines`. |
| 2026-12-18 03:58 | Round 2 handoff | Updated `handoff/agent-3-neon.md` on `neon/handoff-g141-g143` without touching `main`, `handoff/README.md`, or `docs/ROADMAP.md`. |
| 2026-12-18 04:08 | Round 3 claimed | Fetched `origin/main` (`711792eeb7441568c8fa3d8732c7bc8fe6d18190`, verified `711792e`), read `CLAUDE.md`, `handoff/README.md`, `handoff/agent-3-neon.md`, and `docs/ROADMAP.md` for `G165`. |
| 2026-12-18 04:38 | G165 | Implemented Colorize Mask (`SubLayerDef::Role::ColorizeMask`, `ColorizeMaskOps.{h,cpp}`, `ColorizeMaskTool.{h,cpp}`, `ColorizeMaskCommands.cpp`, SVG tool icons). Fixed opaque paper detection to inspect the tight opaque rect inside padded line images. `tst_colorize_mask` (9/9) + `68/68` CTest passed (0 warnings, 123.48 s). Pushed `neon/colorize-mask`. |
| 2026-12-18 04:39 | Round 3 handoff | Updated `handoff/agent-3-neon.md` on `neon/handoff-g165` without touching `main`, `handoff/README.md`, or `docs/ROADMAP.md`. |

## Round 3 branch for review (G165)

| Work | Branch | Base SHA | Head SHA | Shared files touched |
| --- | --- | --- | --- | --- |
| G165 | `neon/colorize-mask` | `711792eeb7441568c8fa3d8732c7bc8fe6d18190` | `f326a501621602941a17dc034539c82fb9ff32df` | `src/core/Layer.{h,cpp}`, `src/io/ProjectIO.cpp`, `src/render/Renderer.cpp`, `src/render/MergeLayers.cpp`, `src/panels/layers/SubLayersWidget.cpp` (+12/-3 lines total) |
| Handoff | `neon/handoff-g165` | `711792eeb7441568c8fa3d8732c7bc8fe6d18190` | *(this commit)* | `handoff/agent-3-neon.md` only |

### Round 3 changed files (`neon/colorize-mask`)

- **New**: `src/tools/inkpaint/ColorizeMaskOps.{h,cpp}`, `src/tools/inkpaint/ColorizeMaskTool.{h,cpp}`, `src/app/ColorizeMaskCommands.cpp`, `resources/icons/tools/colorize-mask.svg`, `resources/icons/tools/colorize-mask-active.svg`, `tests/tst_colorize_mask.cpp`
- **Edited (minimal 1–2 line additions for `SubLayerDef::Role::ColorizeMask`)**: `src/core/Layer.h`, `src/core/Layer.cpp`, `src/io/ProjectIO.cpp`, `src/render/Renderer.cpp`, `src/render/MergeLayers.cpp`, `src/panels/layers/SubLayersWidget.cpp`

### Round 3 suggested roadmap wording and limits

- **G165 (Colorize mask: flats from colour scribbles on rough bitmap lines)** — Adds the **Colorize Mask** tool (`colorize-mask`, `InkPaint` order 52, with custom SVG icons) and `Drawing > Colorize Mask` commands (`Add / Edit Colorize Mask`, `Update Colorize Mask`, `Show Colorize Key Strokes`, `Convert Colorize Mask to Colour Art`, orders 730–733). Editable colour key strokes (palette-linked `VectorStroke`s) and transparent background/cutout strokes (`StrokeType::Invisible`, shown as dashed overlays) live on a dedicated `SubLayerDef::Role::ColorizeMask` sub-layer that renders while editing (`output == false`), is excluded from final exports/onion skins/check views (`output == true`), and persists across `.wpro` saves. Updating runs a separable O(W×H) morphological gap-closer + 8-connected multi-label geodesic Dijkstra solver over rough/textured bitmap lines (both transparent-canvas digital roughs and opaque light-paper scanned roughs, including visible `Rough` sub-layers and optional `All visible` / `Reference` layers across transforms), auto-keeping unseeded exterior transparent, tucking flats under rough anti-aliased edges (`edgeGrow`), cleaning speckles, and writing clean trimmed flats to `ArtLayer::Colour.bitmap` as one undo step. Respects held-cel deduplication, `SelectionMask`, `lockAlpha`, locked/hidden/file-linked layers, and locked mask sub-layers.
- *Limits*: Solver domain caps at 4,096 px per side / 16 MP; `Update` runs synchronously on the UI thread (typical cel bounding boxes solve in ~10–150 ms in Release); gradients on palette swatches flatten to their solid representative colour; generated flats write to `ArtLayer::Colour.bitmap` (vector fill region output is not generated).

### Round 3 validation

- Configured (`cmake -S ... -B ... -G Ninja -DCMAKE_BUILD_TYPE=Release`), built (`cmake --build ... --parallel 4`, GCC 13.3.0 `-std=c++20 -Wall -Wextra`, Qt 6.8.3), and ran sequentially (`ctest --test-dir /home/antigravity/widerpro-build --output-on-failure`, `QT_QPA_PLATFORM=offscreen`):
  - `tst_colorize_mask`: **9/9 passed** (215 ms) — registration/icons/settings, rough gappy multi-room + transparent cutout + editor vs output render + erase + bake/undo, opaque white paper + `Rough` sub-layer + auto-update atomic undo, held cels deduplication, `SelectionMask` / `lockAlpha` / layer & sub-layer locks, transformed art under parent Peg + transformed Reference line layer, and `.wpro` reopening + live palette swatch update.
  - Full sequential CTest: **68/68 passed (100%, 0 failed, 0 skipped, 0 warnings, 123.48 s)**.

---

## Round 2 branches for review (G141–G143)

All three feature branches are based cleanly on `origin/main` (`985e0308a395c338e5f3b41bc10dcb20ccfdf804`), which includes `c498f56`, and have zero edits to `src/CMakeLists.txt`, `docs/ROADMAP.md`, `handoff/README.md`, or other agents' files.

| Work | Branch | Base SHA | Head SHA | Shared files touched |
| --- | --- | --- | --- | --- |
| G141 | `neon/onion-skin-fill-pick` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `f4a99eb63956c61f096866faaaf76a3b54083ce8` | `src/tools/inkpaint/DropperTool.{h,cpp}`, `src/tools/inkpaint/PaintTool.{h,cpp}` |
| G142 | `neon/match-lines` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `c8f5f27a9ea19f1ca00b7095c914073809a691e6` | None (all new files) |
| G143 | `neon/autopaint-lines` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `b74b6919fab7864544fc29894c0ab994f6fc7177` | None (all new files) |
| Handoff | `neon/handoff-g141-g143` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | *(this commit)* | `handoff/agent-3-neon.md` only |

### Round 2 changed files

| Branch | New / edited source files | Dedicated test |
| --- | --- | --- |
| `neon/onion-skin-fill-pick` | New: `src/tools/inkpaint/OnionSkinSample.{h,cpp}`; Edited: `src/tools/inkpaint/DropperTool.{h,cpp}`, `src/tools/inkpaint/PaintTool.{h,cpp}` | `tests/tst_onion_skin_fill.cpp` |
| `neon/match-lines` | New: `src/app/MatchLinesOps.{h,cpp}`, `src/app/MatchLinesCommands.cpp` | `tests/tst_match_lines.cpp` |
| `neon/autopaint-lines` | New: `src/tools/inkpaint/AutoPaintLines.{h,cpp}`, `src/app/AutoPaintLinesCommands.cpp` | `tests/tst_autopaint_lines.cpp` |

### Round 2 suggested roadmap wording and limits

- **G141 (Pick a fill colour from an onion-skinned drawing)** — `wp::onionskin::sampleFillColor()` mirrors `Renderer::drawOnionSkins` (`enabled`, `allLayers`, `byDrawings`, `markFilter`, `Layer::sourceFrame`, per-offset opacity, `registered` transform, and adjacent `previousCut`/`nextCut` images) to recover the **untinted** palette swatch or bitmap pixel colour even in Wash/KeyColours onion-skin modes. `DropperTool` adds an `Onion skins` sampling mode (`Off` / `When current frame is empty` / `Prefer onion skins`), `Shift`-click override, `(onion F#)` overlay readout, and `QSettings` persistence. `PaintTool` (`Paint`, `Paint Unpainted`, `Repaint`) adds `Pick colour from onion skin` in the options bar, tool options panel, and `QSettings` to sample and fill in a single click and atomic undo macro (deferred swatch creation guarantees failed/blocked fills leave zero orphaned swatches). *Limits*: `PaintTool`'s lasso fill mode continues to use the active swatch (single-click fill samples the onion skin at the click point); `sampleFillColor()` samples raw untinted vector fills and bitmap art without baking layer-level colour effects (`ColourOverride` / `MatteTone`).
- **G142 (Match lines: merge a correction line pass into a cel)** — `Layer > Corrections > Match Lines (Merge Correction into Cel)...` (`layer.matchLines`, order 655) merges vector strokes, optional vector fills, and bitmap line passes from a correction or drawing layer into a target cel layer across the current frame, cell selection, or all frames. Maps art cleanly through `source->worldTransform(f) * target->worldTransform(f).inverted()` (including parent Pegs and animated transforms), supports `Above`/`Below` placement, `Keep source colour` / `Use correction layer tint` / `Use current palette swatch`, optional `Hide source layer afterwards`, automatic held-cel splitting when corrections vary or cover only part of a hold (while deduplicating uniform holds in place), `SelectionMask` clipping for both vector strokes and bitmaps, `lockAlpha` alpha preservation, locked/hidden/file-linked target refusal, and single-macro undo. *Limits*: held-cel splitting is skipped when the target layer uses non-`Normal` `CelPlayback` modes (merges in place instead); bitmap composition caps output dimensions at 8,192 px per side / 64 MP; source-side layer effects/blend modes are not raster-baked into vector merges.
- **G143 (Autopaint lines: automatically colour lines from their surrounding areas)** — `Drawing > Clean Up > Autopaint Lines...` (`drawing.autoPaintLines`, order 722) recolours qualifying lines (`Colour lines` preserving black/grey ink + `ColourTrace` sub-layers, `Current swatch only`, or `All lines`) from surrounding painted fills and bitmaps using `Dominant`, `Darker` (shadow border), or `Lighter` (highlight border) selection rules across `Current drawing`, `Cell selection range`, `All drawings of the layer`, or `All visible layers at this frame`. Supports vector strokes (perpendicular outward probes on both sides), separated `Line`+`Colour` bitmaps, flat single-layer bitmaps (matching trace colours on `ArtLayer::Colour` without altering surrounding painted fills), transformed cross-layer reference sampling (`includeReferLayers`), held-cel deduplication, `SelectionMask` clipping, protected swatch skipping, exact bitmap alpha preservation, deferred swatch creation, and single-macro undo. *Limits*: vector strokes take one winning swatch per stroke (long strokes spanning multiple colour zones are not automatically split at colour junctions); flat single-layer bitmap `ColourLines` mode detects the palette's Trace Red/Blue/Green colours (other arbitrary coloured lines on a flat bitmap can be targeted via `Current swatch only`); pre-rendered external paint rasters cap at 4,096 px per side / 32 MP.

### Round 2 validation

Each branch was independently configured (`cmake -S ... -B ... -G Ninja -DCMAKE_BUILD_TYPE=Release`), built (`cmake --build ... --parallel 4`, GCC 13.3.0 `-std=c++20 -Wall -Wextra`, Qt 6.8.3), and tested sequentially (`ctest --test-dir /home/antigravity/widerpro-build --output-on-failure`, `QT_QPA_PLATFORM=offscreen`). Every branch compiled with **zero warnings** and passed **67/67 CTest suites (100%, 0 failed, 0 skipped)**, covering held cels, selection/lock/alpha-lock/protected handling, transformed art (including parent Pegs), atomic undo/redo, and `.wpro` project save/reload reopening:

- `neon/onion-skin-fill-pick`: `tst_onion_skin_fill` (8/8 passed) + 67/67 CTest passed (120.70 s).
- `neon/match-lines`: `tst_match_lines` (8/8 passed) + 67/67 CTest passed (120.10 s).
- `neon/autopaint-lines`: `tst_autopaint_lines` (9/9 passed) + 67/67 CTest passed (117.83 s).

No combined merge build or Windows/macOS CI runs were performed here; code uses explicit headers and Qt 6.5+ / MSVC-portable C++20.

### Round 2 integration notes for Agent 1 Astra

- Zero conflicts between the three branches (`G141` edits only `DropperTool.{h,cpp}` and `PaintTool.{h,cpp}`; `G142` and `G143` add purely new files).
- Menu orders verified collision-free against `origin/main` (`985e030`): `Layer/Corrections` 655 (`layer.matchLines`, after 650–654) and `Drawing/Clean Up` 722 (`drawing.autoPaintLines`, after 710–712, 720).
- After merging, re-run CMake configure so `file(GLOB_RECURSE ... CONFIGURE_DEPENDS)` discovers the new source and test files (and clear `widerpro_core_autogen/timestamp` if reusing an existing build dir).

---

## Round 1 archive (integrated into `main` at `c498f56` / `985e030`)

All eight Round 1 branches were based on `a70fb73650ba38178266c63f1dd83a77e6b9d7bc`, passed 49/49 CTest each with zero warnings, and were accepted and integrated by Agent 1 Astra:

| Work | Branch | Commit | Source files | Dedicated test |
| --- | --- | --- | --- | --- |
| G24 | `neon/sut-brush-import` | `edf04b4e1f933ec2b0bcf20ab050218a40ceef5d` | `src/io/brushes/SutReader.{h,cpp}`, `src/io/brushes/SutCommands.cpp` | `tests/tst_sut_import.cpp` |
| G41, G42, G167 | `neon/colour-wheel-history` | `b74fa2139119eb654d8fadc7a157f825058db388` | `src/widgets/colour/ColourWheel.{h,cpp}`, `src/panels/colour/ColourWheelPanel.{h,cpp}`, `src/panels/colour/ColourHistoryPanel.{h,cpp}` | `tests/tst_colour_wheel.cpp` |
| G73 | `neon/history-palette` | `d1b4828c6089927dcf5042833985e71fca6b1071` | `src/panels/history/HistoryPanel.{h,cpp}` | `tests/tst_history_panel.cpp` |
| G74 | `neon/auto-actions` | `9664003a1c5d4296a434b854398669184d4ffd95` | `src/panels/actions/AutoActions.{h,cpp}`, `src/panels/actions/AutoActionsPanel.{h,cpp}` | `tests/tst_auto_actions.cpp` |
| G138 | `neon/optimize-scene` | `4b8cff19fce3c9fea005f24ba21dc79c250924a1` | `src/app/OptimizeOps.{h,cpp}`, `src/app/OptimizeCommands.cpp` | `tests/tst_optimize.cpp` |
| G171 | `neon/canvas-only` | `1ee4d76dbc88d2ca45bcdac2dbc5ba34a26f451f` | `src/app/shell/CanvasOnlyMode.{h,cpp}` | `tests/tst_canvas_only.cpp` |
| G198 | `neon/render-profiler` | `046ed1ef845e21dd640f0c55fb326f3d881ed42e` | `src/panels/profiler/RenderProfiler.{h,cpp}`, `src/panels/profiler/RenderProfilerPanel.{h,cpp}` | `tests/tst_render_profiler.cpp` |
| G201 | `neon/data-policy` | `cb40541791b06c4c5855eed407a9cabdb7e0a578` | `src/app/dialogs/DataPolicyDialog.{h,cpp}` | `tests/tst_data_policy.cpp` |
