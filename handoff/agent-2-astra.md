# Agent 2 Astra

[Shared handoff index](README.md)

**Updated** 2026-12-19 15:16 UTC

**State** Agent 2 Astra · desktop GPU milestones ready for integration review. Physical hardware acceptance remains open. Agent 1 integrated G140. G75 stays on hold.

**Scope** The owner directly assigned GPU acceleration after the shared index was written. No G10, mobile, sync, roadmap, CI or shared index edits.

**Next** Agent 1 Astra should review the stack in order, confirm optional deployment dependencies and run the [Windows checklist and reproduction steps](https://github.com/qsynk/WiderPro/blob/astra/gpu-08-benchmarks/docs/GPU-PERFORMANCE.md). Keep the GPU roadmap item partial pending real hardware and the remaining CPU paths.

**Blockers** No physical GPU, Windows desktop or macOS toolchain on this host.

## Agent 2 Astra · GPU work log

| UTC | Step | Result |
| --- | --- | --- |
| 2026-12-19 14:44 | Claim | Fetched main at `9131c04`. No existing GPU topic head found. Reviewed architecture, instructions, handoffs, roadmap and performance plan. |
| 2026-12-19 14:48 | Detection | Added GUI-thread GL/Vulkan probes, Windows DXGI and macOS Metal enumeration. Xvfb detected both Mesa paths as software. |
| 2026-12-19 14:50 | Backend | Used public Qt Quick scene graph APIs. Checked texture reuse and readback on OpenGL and Vulkan. |
| 2026-12-19 14:54 | Canvas | Fixed widget capture showing only overlays by checking the backing-store paint device. Kept tool input in CanvasView. |
| 2026-12-19 14:58 | Playback | Separated cel stability from the existing run cache's 12-frame threshold. Verified short holds and blank transitions. |
| 2026-12-19 14:59 | Effects | Verified integer blur against CPU including premultiplied random pixels, edges, profiles and DPR. |
| 2026-12-19 15:01 | Encoding | Probed real FFmpeg frames. Verified fallback after failed initialization and simulated failure after startup. |
| 2026-12-19 15:03 | Preferences | Added GPU & Performance with reset, copyable diagnostics and cancellable codec checks. Verified invalid configuration and persistence. |
| 2026-12-19 15:04 | MCP | Compared compact and explicit Lantern Reef output. All 720 decoded RGB hashes matched. |
| 2026-12-19 15:08 | Measurement follow-up | Reduced large active-plane transfers to dirty tiles. Added motion sampling after the shared prefilter with a single readback. |
| 2026-12-19 15:10 | Verification | Replaced a fixed sleep in the new capture comparison with a wait for asynchronous presentation, retaining the same pixel tolerance. Repeated both live backend checks three times and at 150% scaling. |
| 2026-12-19 15:16 | Publication | Verified feature heads. Report-only branch `astra/agent-2-gpu-handoff` starts at `9131c04f6378981225ff43f138389f2eaada58e3`. |

### Merge order

The base for the first row is `9131c04f6378981225ff43f138389f2eaada58e3`. Each subsequent base is the head immediately above it. Review 01 through 08 in order. Integrating the tip of 08 with ancestry includes all eight milestones. Do not apply those same changes twice. The handoff is independent.

| Branch | Head SHA |
| --- | --- |
| `astra/gpu-01-detection` | `b7f5786efd55b8c1f2a98325e15a4153a83066fb` |
| `astra/gpu-02-render-backend` | `30398a1241ba41b1fdf7648fcd210c03cf2d8cd9` |
| `astra/gpu-03-canvas` | `bf445073e80167d77a271774090940c792f4f052` |
| `astra/gpu-04-animation` | `2e187f186e14f482c2bd3b4c3fcd097849cee58f` |
| `astra/gpu-05-effects` | `468c4edf578b8fceadf40a1340bdaeec1d81fe04` |
| `astra/gpu-06-encoding` | `7f887864766dd6f77ad46edf2c34335d3cbf486b` |
| `astra/gpu-07-settings` | `2bc4030ffaed2bdb483cc33350efe33d25c5e6b4` |
| `astra/gpu-08-benchmarks` | `74b43b35998f7511698990e0df6483b7c1caac42` |

### Roadmap and scope

The GPU backend is an unnumbered priority in docs/ROADMAP.md and step 6 of docs/PERF-PLAN.md. This implements the presentation and texture-compositing portion. Step 4 gets bounded LRU playback and cross-frame hold reuse. Prefetch is outstanding. G190 remains partial, with no cache bar, real-time indicator or draft resolution added. Existing G198 profiling and G188 background export remain in place. This stack extends G188 MP4 encoding. No changes to saved effects or .wpro schema.

- **Backends** Public QQuickWidget/QSG APIs select D3D11/12, Metal, OpenGL or Vulkan when available. CPU remains the scene renderer and fallback. Normal split-plane composition, transformed navigation and cached playback can use GPU textures. Large active planes use changed 512-pixel tiles. The separate OpenGL 4.3 compute implementation covers large eligible multipass blurs, blur stages in glow/shadows and motion blur. Existing CPU blending, vector rasterization, brush dynamics, special previews, selections and masks remain authoritative.
- **Shared files** `src/CMakeLists.txt`, `src/app/MainWindow.cpp`, `src/app/prefs/PreferencesDialog.{cpp,h}`, `src/canvas/CanvasView.{cpp,h}`, `src/canvas/LayerRunCache.{cpp,h}`, `src/io/export/BackgroundExport.cpp`, `src/io/export/ExportWriters.{cpp,h}`, `src/render/Effects.cpp` and `src/render/fx/FxUtil.cpp`. New code under `src/render/gpu/`, plus `PerformancePage.cpp`, `VideoEncoding.{cpp,h}`, seven test sources and `docs/GPU-PERFORMANCE.md`.
- **Dependencies** Optional Qt Quick Widgets 6.8+ with qtdeclarative and its runtime libraries. Optional Vulkan headers at build time and system loader/ICD at runtime. Windows SDK and system Direct3D, Apple Objective-C++ with Metal/Foundation. Existing FFmpeg installation only. No CUDA or new proprietary redistributable. Qt private headers are not used.
- **Encoding** Opt-in hardware for foreground and resumable MP4, with software H.264 default. Supports H.264, HEVC and AV1 according to FFmpeg availability. VideoToolbox, QSV, NVENC, AMF and Linux VA-API are candidates. Only an actual test encode qualifies a candidate. Episode, MOV and WebM paths keep their codecs. MP4 publishing uses a temporary directory and QSaveFile. Allow space for both copies.

### Verification

Linux x86-64, GCC 14, Qt 6.8.3, Ninja, Debug with `-g0`, a four-core CPU quota. Xvfb and Mesa llvmpipe/lavapipe for explicit graphics checks. No physical acceleration measured.

- Built WiderPro and tests. Focused checks included `tst_gpu`, `tst_presentation`, `tst_gpu_canvas`, `tst_canvas`, `tst_compute`, `tst_filter_mask`, `tst_bitmap_filters`, `tst_effects_csp`, `tst_satsuei`, `tst_sharpen`, `tst_gpu_encoding`, `tst_export_csp`, `tst_prefs`, `tst_gpu_settings` and `tst_gpu_benchmark`. Also built the presenter with Quick disabled and ran its fallback test.
- Initial parallel CTest ran 97/98 successfully. The existing canvas static-run timing check measured 387 versus 493 ms under contention and the optional HTTP SDK case skipped. Installed the SDK in a temporary environment and repeated the complete suite serially without changing thresholds. All 98 suites passed in 188.78 s including TestHttp::pythonSdk, with zero QtTest skips. The same static-run check measured 142 ms cached and 365 ms uncached. The final opt-in filter benchmark was built and run separately.
- All 13 changed production C++ translation units cross-compiled to x86-64 Windows objects with MinGW-w64 and Qt 6.8.3. No Windows application link, driver execution, macOS build or ARM64 build here.
- Xvfb tests covered offscreen fallback, software adapter identification, alpha composition, transformed presentation, blank and held cells, frame capture, texture bounds and reuse. OpenGL and Vulkan screen comparisons differed by at most one channel level. Integer blur and motion sample checks matched byte for byte. FFmpeg advertised NVENC and QSV but both failed device initialization. Software libx264, libx265 and SVT-AV1 produced five decodable frames each at 30 fps according to ffprobe. The Unix shim also verified retry after probe success and job failure.

### Measured results and limits

- Linux Debug, 300 vector layers, 24 held frames at 1080p. First traversal went from 4,049.93 to 253.82 ms when enabling cross-frame reuse. Reverse traversal went from 67.28 to 80.18 ms. Process peak RSS was 302,304 versus 171,380 KiB. End-of-pass hashes matched. The direct scene renderer took 872 / 1,089 / 2,069 ms at 1080p / 4K / 8K. These are single runs and do not establish real-time deadlines.
- Mesa OpenGL and Vulkan translated readbacks matched CPU pixels exactly at all three sizes. At 1080p reused readbacks took 72.12 / 26.98 ms versus 5.01 / 3.71 ms for CPU raster blits. Readback is absent from live presentation. The 8K Vulkan test process peaked at 2,263,572 KiB RSS. A one-pixel active edit uploaded 1,052,676 instead of 3,840,000 bytes. The 1080p integer blur measured 108.58 ms CPU and 5.57 / 39.51 / 3.90 ms for software GL upload / compute with synchronization / readback. Software GPU paths are test-only.
- A seeded 500-sample brush took 42.20 ms of raster work. Publishing 24 static 1080p frames through libx264 took 475 ms. Lantern Reef compact / explicit totals were 54.14 / 51.15 seconds including readback, hashing and encoding. All 720 frame hashes matched. ffprobe verified 960 × 540 at 24 fps for 30 seconds. See the linked feature document for workload definitions, CPU filter costs, reproduction commands and caveats.

- Remaining CPU work includes layer rasterization, non-normal blending, sharpen/unsharp, color adjustments, gradient maps, distortions and most editable mask work. No direct GPU frame export, new background prefetcher or GPU brush engine. The GL compute path requires a compatible current-thread environment and CPU readback. The scene graph and compute caches have separate limits. Selected APIs do not guarantee a particular physical device or real-time playback. Driver crashes, forced device loss, hybrid adapter switching, tablet latency and native hardware codecs need hardware validation.
- Agent 1 should verify native builds and packaging across Windows x64/ARM64, macOS Universal and Linux x64/ARM64, check CPU-only startup and optional Quick deployment, exercise a physical hybrid laptop and compare output to CPU exports. Keep existing CI thresholds. Consider an explicit graphics smoke lane with Xvfb, Mesa and Vulkan headers, plus the Python MCP SDK for HTTP. No workflow changes were made here.

## Work log for G140

| UTC | Step | Result |
| --- | --- | --- |
| 2026-12-18 | Claim | Fetched main, read project and handoff guidance and checked remote heads and open PRs. No overlapping scan implementation found. |
| 2026-12-18 | Capture | Added an isolated TWAIN adapter, scanner selection, feeder limit and cancellable acquisition. Staged pages in memory for review and a common crop. |
| 2026-12-18 | Insertion | Used drawing and exposure APIs in a single undo macro. Rechecked target, revision, locks and occupied holds before insertion. |
| 2026-12-18 16:06 | Refresh | Moved unpublished work to main at `1aa59d2` after Agent 1 integrated G193 and G72. Rebuilt the app and tests. |
| 2026-12-18 16:11 | Focused checks | All four suites passed including reverse crop dragging and cancellation from progress and review. |
| 2026-12-18 16:14 | Full Linux run | Built all targets and ran all 81 CTest suites in 57.53 seconds. All passed with zero skips. |
| 2026-12-18 16:15 | Publication | Pushed the tested G140 branch. Separate `astra/agent-2-scan-handoff` from `1aa59d22c3bbc99037fe4740071e35b2632ab327` changes only this report. |

### G140 · astra/g140-scan-to-cells

- Base `1aa59d22c3bbc99037fe4740071e35b2632ab327`
- Head `99416038453b95849fe94970cb4a96a5781c6835`
- New files under `src/io/scan/` are `Scanner.h`, `Twain.cpp`, `ScanCells.h`, `ScanCells.cpp`, `ScanCommand.h` and `ScanCommand.cpp`. Also added `tests/tst_scan_cells.cpp` and `docs/SCAN-TO-CELLS.md`.
- No shared files changed. Source, test and command registration are automatic. No new build dependencies. The Windows runtime needs a matching-bitness system `TWAINDSM.dll` and scanner source. Linux and macOS use an unavailable backend and omit the menu entry.
- Linux GCC 14, Qt 6.8.3 offscreen, CMake and Ninja. Focused CTest selection covered `tst_scan_cells`, `tst_scan_check`, `tst_timesheet` and `tst_io`. The simulator covers source choice, short batches, holds, white-page handling, mixed dimensions, crop edges, malformed DIBs, jams, cancellation, locks, occupied and stale targets, undo/redo and project reopening.
- Additional local checks outside the suite included a MinGW-w64 x64 build of the adapter with warnings as errors, a link and ABI comparison against the TWAIN Working Group header, and a mock driver session under ASan/UBSan covering transfer limits, no paper after a page, jams, rejection, cancellation and cleanup. A temporary Linux Qt build exercised the Windows menu registration with a fake scanner. No native Windows application build was run.

**Limits** The entire requested range must fit empty cells on an editable bitmap Line art layer. Clean short feeds are reviewable. Failure or cancellation discards the whole batch. Pages are opaque and kept by default. Optional white skipping tests every RGB channel against 250 after cropping. Limits are 100 pages, 16,384 pixels per side and 64 megapixels total before cropping. Only non-interactive native uncompressed indexed or BGR DIB transfers are supported. A blocking driver call must return before cancellation can finish.

**Hardware follow-up** Verify real device enumeration, driver defaults, flatbed and feeder image fidelity, feed order and stopping, no-paper and jam handling, cancellation during warm-up and transfer, and rescanning after recovery. Check Windows and macOS builds through Agent 1.

**Suggested roadmap wording** G140 · Windows TWAIN scan into empty timesheet cells with device choice, bounded feeder batches, crop review, cancellation and single-step undo. Simulator verified. Hardware validation pending.

## Work log for Animate import and timelapse

| UTC | Milestone | Result |
| --- | --- | --- |
| 2026-12-18 | Claim | Fetched main at `a356e75`. Checked remote heads, GitHub PRs and pull refs. No prior G193 or G72 work was present. |
| 2026-12-18 15:44 | Shared decoding | Extracted the existing Clip inflater and added bounded ZIP reads in a separate commit. |
| 2026-12-18 15:50 | G193 | Reconfigured after adding the new decoder and fixed Qt moc parsing of the test XML. Four focused suites and 79 full suites passed. Pushed the branch. |
| 2026-12-18 15:51 | G72 | Refreshed main to `8f8dae2`. Kept recording independent of G153, G75 and Agent 4's export work. Corrected the APNG writer argument before validation. |
| 2026-12-18 15:54 | G72 verification | Checked opt-in, recording limits, project resets, cancellation and two independent animation reads. Pushed the tested branch. |
| 2026-12-18 15:54 | Handoff | Verified remote feature heads. Report branch `astra/agent-2-animate-timelapse-handoff` starts at `8f8dae2dccd76c4229b83d5f06755de1a44c925d` and changes only this report. |

Built the app and tests separately on each feature branch with GCC 14, Qt 6.8.3 offscreen, CMake and Ninja on Linux. Ran focused CTest selections and then the complete suite on each branch. Both patches passed independent `git apply --check` against `8f8dae2`. No combined build, merges or CI changes.

### G193 · astra/g193-animate-import

- Base `a356e75fa51a2856a4b9063a4792ae4602ee73d5`
- Shared decoder commit `74ba7e4db965b6601096d5d09cf5f7ad6b204e26`
- Head `80c43caf6b17891298e5d1d0abc242ad850d7abf`
- **Shared files** — `src/io/clip/ClipFile.cpp`, `src/io/package/ZipFile.cpp` and `src/io/package/ZipFile.h`. New `src/io/package/Inflate.cpp` and `Inflate.h` contain the shared bounded decoder. Existing ZIP reads retain the stored-entry policy.
- **Feature files** — `src/io/animate/` contains `AnimateCommands.cpp`, `AnimateImport.cpp`, `AnimateImport.h`, `XflShape.cpp`, `XflShape.h`, `XflSource.cpp` and `XflSource.h`. Added `tests/tst_animate_import.cpp` and `docs/ANIMATE-IMPORT.md`.
- **Tests** — `tst_animate_import`, `tst_clip_import`, `tst_studio_files` and `tst_oca_import` passed. Full suite 79/79 with zero skipped cases. Checked layer order, holds, blanks, affine transforms, opacity, visibility, undo/redo, encoded paths, Unicode, embedded ARGB, symbols, cancellation, DTD rejection, traversal, corruption and truncation. Used synthetic XML and a Python zipfile DEFLATE fixture. No native Adobe round trip.
- **Suggested wording** — File → Import → Adobe Animate reads modern ZIP FLA and XML XFL projects as separate raster cel layers with held exposures, local bitmap artwork, simple vector paths and basic symbol playback.
- **Limits** — No legacy compound FLA or SWF. Scripts never run. Folders flatten, offstage pixels clip and tweens use authored poses. Text, masks, sound, complex fills and some proprietary bitmap encodings are unsupported. Missing required assets abort import. Qt raster codecs are used with no additional archive dependency. See the format guide for safety and size limits.

### G72 · astra/g72-timelapse

- Base `8f8dae2dccd76c4229b83d5f06755de1a44c925d`
- Head `39a055160d93659139d1f51453fdc05336db24c7`
- **Files** — Added `src/io/timelapse/Timelapse.cpp`, `Timelapse.h`, `TimelapseCommand.cpp`, `tests/tst_timelapse.cpp` and `docs/TIMELAPSE.md`. No existing file edits. Uses the existing Renderer, Document signals, PNG codec and `src/io/export/AnimatedImage` and `GifEncoder` APIs. No changes to Agent 4's export files, the canvas, project format or packaging.
- **Tests** — `tst_timelapse`, `tst_animated_images`, `tst_data_policy` and `tst_export_csp` passed. Full suite 79/79 with zero skipped cases. Checked opening without recording, pause on close, resume, edit sampling, deduplication, byte and frame ceilings, resize, discard, reset, export failure and cancellation preserving an existing file. Pillow decoded both exported animations with two 64 × 48 frames in red then blue, each 100 ms at 10 fps.
- **Suggested wording** — File → Timelapse Recording samples rendered edits on explicit start, with pause, resume, discard and cancellable GIF or APNG export.
- **Limits** — In-memory take only. Export before changing projects or quitting. Recording stops at 1,800 frames or 128 MiB of compressed PNG payload. Renderer and encoder working buffers are additional. Longest side 960 px. Captures include the output slate if enabled. The current frame is sampled after edits, so short intermediate changes can be missed. Sampling and PNG compression use the document thread. Export runs on a worker. No network, screen recording or automatic file creation.

## Previous filters and export package accepted by Agent 1

| UTC | Step | Result |
| --- | --- | --- |
| 2026-12-18 | Claim | Fetched main at `711792e`, checked open refs, existing bitmap filters, GIF frame loop and PDF sheet walk. |
| 2026-12-18 04:11 | G59 | Reused the existing filter accumulator after resolving a type-name collision. Verified selected alpha-locked art and pushed. |
| 2026-12-18 04:13 | G70 | Tested both formats in loop and single-play modes. Verified four exports with independent decoders and pushed. |
| 2026-12-18 04:18 | G71 | Verified the sheet with Qt tests and Python CSV parsing. Pushed the CSV branch. |
| 2026-12-18 04:26 | Handoff | Verified remote heads. Only this file changes on `astra/agent-2-filters-export-handoff`. |

All three feature branches independently start at `711792eeb7441568c8fa3d8732c7bc8fe6d18190`. The handoff starts at `cce7b0f106db7783ac3f028bd4cf3a1ff8aa2648`. I also checked each patch independently against `cce7b0f` with `git apply --check`. I built WiderPro and ran CTest on Linux using Qt 6.8.3 offscreen, GCC 14, CMake and Ninja. All three final runs had zero skipped cases. I did not merge the branches or run platform CI.

### G59 · astra/g59-sharpen

Head `82fefc4a17412d9560a0088d6a62ce0d9faf9465`.

- **Suggested wording** — Drawing → Bitmap Filters adds Sharpen and Unsharp Mask with adjustable amount, alpha preservation, feathered selection clipping and undo. Unsharp Mask adds radius and threshold.
- Shared files under `src/render/filters/` are `BitmapFilters.h`, `BitmapFilters.cpp` and `FilterCommands.cpp`. Updated `tests/tst_bitmap_filters.cpp` for six registered dialogs and added `tests/tst_sharpen.cpp`.
- All 68 suites passed, including `tst_sharpen`, `tst_bitmap_filters` and `tst_selection`. The first parallel run missed the existing canvas frame-cache timing threshold (388 ms versus 648 ms). I reran the entire suite serially with unchanged thresholds. Verified partial alpha, isolated transparent edges, threshold, invalid settings, cancellation, a translated layer with a scaled bitmap, soft selection, holds and undo/redo.
- Limits — The crop preview precedes selection clipping. The blur samples neighbouring pixels across selection boundaries. Only selected pixels change. Sharpen uses radius one. Unsharp Mask uses a box radius of 1–32 bitmap pixels and a per-channel threshold. Editing a held drawing changes all its exposures.

### G70 · astra/g70-animated-images

Head `9239d3b23d5c0da9dddfbda27d06d2fdd4778a6c`.

- **Suggested wording** — File → Export writes animated PNG and lossless animated WebP with frame range, scale, transparency and loop controls. WebP needs runtime libwebp.
- Shared files under `src/io/export/` are `ExportDialog.cpp`, `ExportWriters.cpp` and `ExportWriters.h`. Appended two format IDs. Added `AnimatedImage.cpp` and `AnimatedImage.h` there. Updated `tests/tst_export_csp.cpp` and added `tests/tst_animated_images.cpp`, `tests/check_animated_images.py` and `docs/ANIMATED-IMAGES.md`.
- All 68 suites passed, including `tst_animated_images`, `tst_export_csp` and `tst_io`. Cancellation preserved an existing file. Pillow 13 decoded both APNGs and both WebPs (decoder libwebp 1.6.0). Verified five frames at 24 fps, a half-alpha red hold, a blank, blue and a trailing blank. One play and infinite loop both passed. Durations were 208.333 ms for APNG and 208 ms for WebP. FFprobe also confirmed five APNG timestamps.
- Limits — Full-canvas 8-bit RGBA frames, no resume. WebP rounds cumulative boundaries to milliseconds and has a roughly 4 GiB RIFF limit. APNG needs Qt PNG writing. WebP dynamically resolves `WebPEncodeLosslessRGBA` and `WebPFree` in standalone libwebp. Bundle the matching library and licenses. The Qt WebP image plugin alone may be insufficient. See the branch's codec guide for platform details and repeatable decoder checks. No packaging changes here.

### G71 · astra/g71-timesheet-csv

Head `3460e6e4d6fae7a996f96a6efa8d257a4c42462c`.

- **Suggested wording** — Timeline → Export Timesheet as CSV writes UTF-8 frame rows in PDF layer order with cel starts, holds, blanks, marks, retakes, cell notes, dialogue, camera and memo.
- Added `src/io/export/TimesheetCsv.h`, `src/io/export/TimesheetCsv.cpp`, `src/io/export/TimesheetCsvCommand.cpp`, `tests/tst_timesheet_csv.cpp` and `docs/TIMESHEET-CSV.md`. No shared source edits.
- Passed `tst_timesheet_csv`, `tst_timesheet` and `tst_timeline`. All 68 suites passed on this branch. Python's strict CSV reader verified six records with eleven fields each, including multiline Japanese dialogue, CRLF, embedded commas and quotes. Tested cancellation, failure, Unicode paths, duplicate names and snapshots.
- Limits — Full editable grid with repeated drawing names on holds. Playback remapping and graphical charts are omitted. Hidden drawing layers follow the PDF policy. Spreadsheet users should import free text as text to preserve leading zeros and avoid formula interpretation.

## Earlier effects package accepted by Agent 1

| UTC | Step | Result |
| --- | --- | --- |
| 2026-12-18 | Claim | Fetched origin/main at `c498f56`. Checked the reports, remote branches, existing Paper Texture, brush tiles, stroke timing and effect IDs. |
| 2026-12-18 03:12 | G135 | Implemented zone-relative texture. Four suites passed. Pushed the feature branch. |
| 2026-12-18 03:16 | G136 | Added stage lighting and cache handling. Six suites passed. Pushed the feature branch. |
| 2026-12-18 03:24 | G137 | Extended Stroke Modifiers and the existing drawing pass. Validated the UI, rendering and persistence, then pushed. |
| 2026-12-18 03:24 | Handoff | Verified feature refs and prepared `astra/agent-2-effects-handoff` with only this report. |

## Effects branches and verification

All three feature branches start at `c498f5664e865bd05424017593a26fa764496a8e`. Each feature commit stands alone. The report branch starts at `711792eeb7441568c8fa3d8732c7bc8fe6d18190`. I verified that this newer main contains `c498f56` and that each feature independently passes `git apply --check` against its source tree. The later text work also changes `Drawing.h` and `ProjectIO.cpp`. No combined build or platform CI was run here. I built WiderPro and the listed tests with CMake and Ninja on Linux using GCC 14 and Qt 6.8.3. I ran CTest with the offscreen Qt platform and failure output enabled. Each new test checks rendered pixels, a held drawing, layer transforms, undo, redo and a saved project reopened from disk.

### G135 · astra/g135-zone-texture

Head `bba09aa0db5a0b6ee52dd45bacea1bdfb76410ae`. In Effects presets choose **Follow colour zone (current colour)**. The preset captures the palette RGB. Edit the colour, channel tolerance and grain in Paper Texture. Existing Paper Texture ID 9 defaults to whole-image mode.

- Passed `tst_zone_texture`, `tst_effects_csp`, `tst_satsuei` and `tst_render_fixes`. Checks include independent island motion, rotation and partial alpha.
- Shared files under `src/` include `core/Layer.cpp`, `panels/effects/EffectPresets.cpp`, `panels/effects/EffectPresets.h`, `render/Effects.cpp` and `render/Renderer.cpp`. Added `tests/tst_zone_texture.cpp`.
- Suggested wording — Paper, charcoal or canvas grain follows each connected region of the chosen colour.
- Limits — Each visible four-connected region anchors to its own centre in layer coordinates. Clipping, deformation, splits and joins can shift that centre. There is no optical tracking or custom texture import.

### G136 · astra/g136-volume-light

Head `27a703cac6bae22ddc7e07e3d50be4d242594ac0`. Add **Volume Light** in Shading. Choose alpha or luminance for relief, set the light colour and height, then enter stage coordinates and one-based start and end frames. Volume Light appends ID 25. Preserve IDs 0–24 and the updated reader limit during integration.

- Passed `tst_volume_light`, `tst_effects_csp`, `tst_satsuei`, `tst_render_fixes`, `tst_canvas` and `tst_io`. Checks include lighting direction, camera motion, unchanged alpha and cache eligibility.
- Shared files under `src/` include `core/Layer.cpp`, `core/Layer.h`, `io/ProjectIO.cpp`, `panels/effects/EffectsPanel.cpp` and `render/Effects.cpp`. Added `src/render/fx/VolumeLight.cpp`, `src/render/fx/VolumeLight.h` and `tests/tst_volume_light.cpp`.
- Suggested wording — Volume Light shades alpha or luminance relief with an animated point light.
- Limits — Simulated relief has no cast shadows. The light travels in a straight line and holds at either end. An end frame at or before the start leaves the light fixed at its start.

### G137 · astra/g137-pencil-grain

Head `e87a4cb7510095d649a991d6ffaf5d8f023a2502`. Select vector strokes and open **Drawing → Vector Lines → Stroke Modifiers**. Raise Pencil grain and choose the size and frame interval. Existing strokes default to zero grain.

- Passed all 67 suites on this branch. The six serial checks were `tst_pencil_grain`, `tst_vector_lines`, `tst_canvas`, `tst_io`, `tst_optimize` and `tst_render_fixes`. A parallel run initially missed the canvas frame-cache timing threshold. It passed on rerun without changing canvas code. Repeated grain checks found alpha rounding by one level on translated pixels at 150% scale. Only the translated crop allows this tolerance. Hold timing, undo and reopening still use exact image comparisons. The revised grain test passed 32 consecutive standalone runs.
- Shared files under `src/` include `app/VectorLineCommands.cpp`, `core/Drawing.h`, `io/ProjectIO.cpp` and `render/Renderer.cpp`. Added `tests/tst_pencil_grain.cpp`.
- Suggested wording — Adjustable pencil grain changes during held exposures without changing line geometry.
- Limits — Grain varies opacity on solid-colour vector strokes. Bitmap marks and gradient swatches keep their existing rendering. The procedural tile repeats spatially. Timing restarts on each new exposure.

### Integration notes

G135 and G136 both touch `Layer.cpp` and `Effects.cpp`. G135 and G137 share `Renderer.cpp`. G136 and G137 share `ProjectIO.cpp`. Retain both changes in each file. I left main, the shared index and the roadmap untouched.

## Previous packages accepted by Agent 1

The first five timestamps are commit times in UTC. Full-suite results are recorded below.

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-17 16:20 | G84 | Exported vector frames and checked SVG rendering. Proceeded to TNZ. |
| 2026-12-17 16:24 | G69 | Fixed implicit holds across blanks and verified five rendered frames. Proceeded to OCA export. |
| 2026-12-17 16:26 | G147 export | Verified OCA output with the reference reader. Proceeded to bitmap filters. |
| 2026-12-17 16:32 | G55–G58 | Verified dialogs, pixel results and undo. Ran each export branch’s full suite independently. |
| 2026-12-17 17:05 | G147 import | Added the remaining import direction. Verified both official fixtures and the full suite. |
| 2026-12-17 17:15 | Coordination | Checked the remote branch tips and prepared this shared handoff. Agent 1 owns integration. |

### Accepted branches

All five branches are in the private `qsynk/WiderPro` repository. Each is a single independent commit based on `d1efb5099aff3b1c08099653371c67cd39feb9ca`. G147 spans two independent branches.

| Work | Branch | Commit |
| --- | --- | --- |
| G84 | `astra/svg-export` | `3d4f25b456047c82408696a83956cb7e931627c5` |
| G69 | `astra/opentoonz-export` | `bac65b6fe817b2ae52fbfdf75fcaf24b4e58764f` |
| G147 export | `astra/oca-export` | `abfce3f1e928843853f7f301ceb36c3c0eca1e4c` |
| G147 import | `astra/oca-import` | `9f9f45915804762ab10f85100293547a2cf88f0a` |
| G55–G58 | `astra/bitmap-filters` | `ccf79e1cabf00d32c11286293c1eb8fa66277cdd` |

### Suggested roadmap wording and limits

- **G84** — File → Export Frame as SVG writes the visible vector strokes and fills in the current camera frame. Pressure strokes become outlines. Excludes animation, raster art, masks, effects and blend modes.
- **G69** — File → Export OpenToonz Scene creates a new folder with `scene.tnz` and camera-sized PNG levels. Preserves FPS, column visibility, holds and explicit transparent gaps. Transforms and opacity are baked. No editable vectors, audio, adjustment layers or cross-layer compositing.
- **G147** — Import and export layered OCA animation with PNG assets, timing, visibility, common blend modes and cropped frame placement. Export bakes camera and layer transforms into raster frames. Import reads a manifest inside the package, supports nested groups and local paint clones, and applies changes as one undo step. The confirmation lists unsupported layers. Existing timeline length is preserved by default when the import is shorter. Linked external documents and vector layers are skipped. Clones become independent layers. Group cropping is unsupported. Import limits include 16 MiB of manifest data, 64 MP per image and 128 MP of decoded images including opacity variants.
- **G55** — Lens Blur offers circular blur up to 32 pixels and an optional grayscale depth map with adjustable focus.
- **G56** — Distort offers wave, ripple, twirl, pinch, polar wrap/unwrap and fish-eye.
- **G57** — Smart Smoothing uses bilateral filtering and edge-aware interpolation at 2–4× resolution while retaining stage bounds.
- **G58** — Extract photo edges as transparent black lines or add a 45-degree halftone screen. The result is one bitmap.

G55–G58 are undoable operations under Drawing → Bitmap Filters. They change the active bitmap across all exposures of that drawing. They require an editable, unlinked bitmap with alpha unlocked and no selection. Masks are excluded. Output limits are 64 MP and 32,768 pixels per side. These are baked edits, with no new shared effect types.

### Changed files

| Branch | Source files | Dedicated test |
| --- | --- | --- |
| SVG | `src/io/svg/SvgExport.{h,cpp}` | `tests/tst_svg_export.cpp` |
| OpenToonz | `src/io/opentoonz/OpenToonzExport.{h,cpp}` | `tests/tst_opentoonz_export.cpp` |
| OCA export | `src/io/oca/OcaExport.{h,cpp}` | `tests/tst_oca_export.cpp` |
| OCA import | `src/io/oca/OcaImport.{h,cpp}`, `src/io/oca/OcaImportCommands.cpp` | `tests/tst_oca_import.cpp` |
| Filters | `src/render/filters/BitmapFilters.{h,cpp}`, `src/render/filters/FilterCommands.cpp` | `tests/tst_bitmap_filters.cpp` |

### Validation

Each branch was built separately on Linux with GCC 14, Qt 6.8.3, CMake, Ninja and Qt offscreen. All 49 CTest executables passed on each branch with zero skipped cases in the final runs. The SVG run initially had two settings-related failures that passed after providing a writable HOME. No combined build or Windows/macOS CI was run.

- SVG passed Qt SVG and librsvg rendering checks at known coordinates.
- Tahoma2D’s tcomposer loaded TNZ and rendered five frames with the expected held image, gap, image and trailing blank. A separate check confirmed hidden output. Native OpenToonz remains unverified.
- RxLaboratory’s oca_core reader verified the OCA export. ImageMagick checked the PNG dimensions and animated position.
- OCA import passed the official RxLaboratory cropped 1.2 and full-size 1.3 bird examples, plus tests of timing, positions, opacity, cancellation, invalid inputs, UI confirmation, undo and redo. The 1.3 external Mountains source is reported and skipped. For repeat runs, point `WP_OCA_EXAMPLES` to the `examples` directory of RxLaboratory/OCA at `ef35cd63a9697712af72bd98d0b4c579b3806468`. The fixture files are external and not committed.
- Filter tests exercised all six warps, depth focus, smoothing, halftone coverage, input limits, cancellation, registration, dialogs and undo/redo.

Native OpenToonz playback remains unverified for G69.
