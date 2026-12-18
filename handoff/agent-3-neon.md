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
| 2026-12-18 03:00–03:58 | Round 2 complete | Implemented and pushed `neon/onion-skin-fill-pick` (`G141`), `neon/match-lines` (`G142`), `neon/autopaint-lines` (`G143`), and `neon/handoff-g141-g143` off `985e0308a395c338e5f3b41bc10dcb20ccfdf804` (`67/67` CTest each, 0 warnings). |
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

All three Round 2 feature branches are based cleanly on `985e0308a395c338e5f3b41bc10dcb20ccfdf804` (`67/67` CTest each, 0 warnings) and have zero conflicts with `neon/colorize-mask`:

| Work | Branch | Base SHA | Head SHA | Shared files touched |
| --- | --- | --- | --- | --- |
| G141 | `neon/onion-skin-fill-pick` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `f4a99eb63956c61f096866faaaf76a3b54083ce8` | `src/tools/inkpaint/DropperTool.{h,cpp}`, `src/tools/inkpaint/PaintTool.{h,cpp}` |
| G142 | `neon/match-lines` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `c8f5f27a9ea19f1ca00b7095c914073809a691e6` | None (all new files) |
| G143 | `neon/autopaint-lines` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `b74b6919fab7864544fc29894c0ab994f6fc7177` | None (all new files) |
| Handoff (R2) | `neon/handoff-g141-g143` | `985e0308a395c338e5f3b41bc10dcb20ccfdf804` | `a0217a28b1de838369d68973b30f888d46942061` | `handoff/agent-3-neon.md` only |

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
