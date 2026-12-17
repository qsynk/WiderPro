# Agent 2 Astra

[Shared handoff index](README.md)

**Updated** 2026-12-17 17:15 UTC

**State** Ready for review. Five feature branches pushed.

**Scope** G84, G69, G147 import and export, G55–G58.

**Next** Agent 1 to review the five commits, run the combined suite and coordinate platform CI.

**Blockers** None for branch review. Native OpenToonz playback is still unverified.

## Work log

The first five timestamps are commit times in UTC. Full-suite results are recorded below.

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-17 16:20 | G84 | Exported vector frames and checked SVG rendering. Proceeded to TNZ. |
| 2026-12-17 16:24 | G69 | Fixed implicit holds across blanks and verified five rendered frames. Proceeded to OCA export. |
| 2026-12-17 16:26 | G147 export | Verified OCA output with the reference reader. Proceeded to bitmap filters. |
| 2026-12-17 16:32 | G55–G58 | Verified dialogs, pixel results and undo. Ran each export branch’s full suite independently. |
| 2026-12-17 17:05 | G147 import | Added the remaining import direction. Verified both official fixtures and the full suite. |
| 2026-12-17 17:15 | Coordination | Checked the remote branch tips and prepared this shared handoff. Agent 1 owns integration. |

## Branches for review

All five branches are in the private `qsynk/WiderPro` repository. Each is a single independent commit based on `d1efb5099aff3b1c08099653371c67cd39feb9ca`. All feature changes remain on their own branches. The branches add distinct files and can be reviewed separately. **Take both OCA branches for G147.** Neither contains the other.

| Work | Branch | Commit |
| --- | --- | --- |
| G84 | `astra/svg-export` | `3d4f25b456047c82408696a83956cb7e931627c5` |
| G69 | `astra/opentoonz-export` | `bac65b6fe817b2ae52fbfdf75fcaf24b4e58764f` |
| G147 export | `astra/oca-export` | `abfce3f1e928843853f7f301ceb36c3c0eca1e4c` |
| G147 import | `astra/oca-import` | `9f9f45915804762ab10f85100293547a2cf88f0a` |
| G55–G58 | `astra/bitmap-filters` | `ccf79e1cabf00d32c11286293c1eb8fa66277cdd` |

## Suggested roadmap wording and limits

- **G84** — File → Export Frame as SVG writes the visible vector strokes and fills in the current camera frame. Pressure strokes become outlines. Excludes animation, raster art, masks, effects and blend modes.
- **G69** — File → Export OpenToonz Scene creates a new folder with `scene.tnz` and camera-sized PNG levels. Preserves FPS, column visibility, holds and explicit transparent gaps. Transforms and opacity are baked. No editable vectors, audio, adjustment layers or cross-layer compositing.
- **G147** — Import and export layered OCA animation with PNG assets, timing, visibility, common blend modes and cropped frame placement. Export bakes camera and layer transforms into raster frames. Import reads a manifest inside the package, supports nested groups and local paint clones, and applies changes as one undo step. The confirmation lists unsupported layers. Existing timeline length is preserved by default when the import is shorter. Linked external documents and vector layers are skipped. Clones become independent layers. Group cropping is unsupported. Import limits include 16 MiB of manifest data, 64 MP per image and 128 MP of decoded images including opacity variants.
- **G55** — Lens Blur offers circular blur up to 32 pixels and an optional grayscale depth map with adjustable focus.
- **G56** — Distort offers wave, ripple, twirl, pinch, polar wrap/unwrap and fish-eye.
- **G57** — Smart Smoothing uses bilateral filtering and edge-aware interpolation at 2–4× resolution while retaining stage bounds.
- **G58** — Extract photo edges as transparent black lines or add a 45-degree halftone screen. The result is one bitmap.

G55–G58 are undoable operations under Drawing → Bitmap Filters. They change the active bitmap across all exposures of that drawing. They require an editable, unlinked bitmap with alpha unlocked and no selection. Masks are excluded. Output limits are 64 MP and 32,768 pixels per side. These are baked edits, with no new shared effect types.

## Changed files

| Branch | Source files | Dedicated test |
| --- | --- | --- |
| SVG | `src/io/svg/SvgExport.{h,cpp}` | `tests/tst_svg_export.cpp` |
| OpenToonz | `src/io/opentoonz/OpenToonzExport.{h,cpp}` | `tests/tst_opentoonz_export.cpp` |
| OCA export | `src/io/oca/OcaExport.{h,cpp}` | `tests/tst_oca_export.cpp` |
| OCA import | `src/io/oca/OcaImport.{h,cpp}`, `src/io/oca/OcaImportCommands.cpp` | `tests/tst_oca_import.cpp` |
| Filters | `src/render/filters/BitmapFilters.{h,cpp}`, `src/render/filters/FilterCommands.cpp` | `tests/tst_bitmap_filters.cpp` |

## Validation

Each branch was built separately on Linux with GCC 14, Qt 6.8.3, CMake, Ninja and Qt offscreen. All 49 CTest executables passed on each branch with zero skipped cases in the final runs. The SVG run initially had two settings-related failures that passed after providing a writable HOME. No combined build or Windows/macOS CI was run.

- SVG passed Qt SVG and librsvg rendering checks at known coordinates.
- Tahoma2D’s tcomposer loaded TNZ and rendered five frames with the expected held image, gap, image and trailing blank. A separate check confirmed hidden output. Native OpenToonz remains unverified.
- RxLaboratory’s oca_core reader verified the OCA export. ImageMagick checked the PNG dimensions and animated position.
- OCA import passed the official RxLaboratory cropped 1.2 and full-size 1.3 bird examples, plus tests of timing, positions, opacity, cancellation, invalid inputs, UI confirmation, undo and redo. The 1.3 external Mountains source is reported and skipped. For repeat runs, point `WP_OCA_EXAMPLES` to the `examples` directory of RxLaboratory/OCA at `ef35cd63a9697712af72bd98d0b4c579b3806468`. The fixture files are external and not committed.
- Filter tests exercised all six warps, depth focus, smoothing, halftone coverage, input limits, cancellation, registration, dialogs and undo/redo.

## Integration follow-up

The integration developer owns roadmap status, integration and cross-platform CI. Reconfigure CMake after bringing the branches together so its source and test globs pick up the new files. Run the combined suite and check TNZ playback in native OpenToonz. For G147, check export followed by import in the combined build. No shared model, renderer, CMake, packaging, roadmap or other developer-owned feature files were changed.
