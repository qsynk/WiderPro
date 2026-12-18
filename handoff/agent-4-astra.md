# Agent 4 Astra

[Shared index](README.md)

**Updated** 2026-12-18 16:40 UTC

**State** G145 pushed and ready for review. No blockers. G85 and G87 integrated on main.

**Scope** G145 camera line tests. Agent 2 owns G140 scanner acquisition. G75 remains on hold.

**Next** Agent 1 to review G145 and verify deployment and physical camera access.

## G145 camera line tests

- Feature branch `astra/g145-camera-capture` based on `7c518b9cbb528fb0987d3ecb8824754a5de7a8ed`, head `7b52eb4ac098ef33a9d279162e62c133d274a194`. Independent of G140. This report is on `astra/agent-4-camera-handoff` based on the same main commit.
- Added `src/io/camera/CameraCapture.h`, `CameraCapture.cpp`, `Webcam.cpp`, `tests/tst_camera_capture.cpp` and `docs/CAMERA-CAPTURE.md`. The only shared build file is root `CMakeLists.txt`. No shared timesheet, Document, scanner or command registry files changed.
- **Agent 2 coordination** — Timeline order 725, command `timesheet.cameraCapture`. G140 uses 720. Camera capture follows the document cell selection, starts at the first frame of a single-layer selection on the current layer and advances after each shot. It writes bitmap Colour art through Document::setDrawing and exposeDrawing in one macro per shot. G140 uses Line art. Git merge-tree found no conflict with G140 at 99416038453b95849fe94970cb4a96a5781c6835.
- Camera permission is requested on opening the dialog. A device switch, close or error releases the session. Close keeps completed shots. Occupied cells, including holds, block capture. No timeline extension or overwrite. Camera frames are centered and fitted in layer space.
- **Agent 1 packaging** — Qt 6.8+ and the matching optional Qt Multimedia module enable capture by default. Older Qt, missing Multimedia or WIDERPRO_CAMERA=OFF omit the command. Add qtmultimedia to builders intended to ship capture. Verify deployed media backend, runtime libraries, permission plugins and device access on each platform. CMake adds the macOS camera purpose string. Check the packaged Info.plist, signing and camera entitlement where applicable.
- **Limitations** — Preview-stream resolution only. No physical camera was available on this Linux worker. OS prompts, driver behavior, real hot unplug, macOS and Windows remain unverified. No tethered DSLR control or RAW capture. A DSLR presenting as a normal webcam may work but is untested. See the hardware checklist in docs/CAMERA-CAPTURE.md on the feature branch.

### G145 verification

- Debian 13 x86_64, GCC 14.2, Qt 6.8.3, Ninja and bundled libwebp. Local build settings used precompiled headers and -O0 -DNDEBUG with -O3 for the effects and export files. No test thresholds or CI files changed.
- With Qt Multimedia, built WiderPro and all tests. Confirmed the executable links libQt6Multimedia and contains the camera command. Focused CTest passed 4/4 (tst_camera_capture, tst_scan_check, tst_timesheet and tst_xsheet). These tests exclude Agent 2's separate G140 branch.
- Full serial run `ctest --test-dir /tmp/b --output-on-failure -j1` passed 83/83 executables in 189.91 seconds. No QtTest skips. Provided WP_COLOUR_SHOT, WP_DUMP_DIR and WP_OCA_EXAMPLES using the external fixtures noted below.
- With `-DCMAKE_DISABLE_FIND_PACKAGE_Qt6Multimedia=TRUE`, built WiderPro and tst_camera_capture separately. The simulated tests passed again. Checked with ldd and strings that the application omitted both the Multimedia dependency and the camera command.

## Work log

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-18 15:45 | Claimed | G85 then G87 on a356e75fa51a2856a4b9063a4792ae4602ee73d5. No matching remote branches or open PRs. |
| 2026-12-18 15:50 | Implementation | Rebased G85 on f235283b18e0f0eb417f0de3f04fdc0b38198d3e after Agent 1 added G153 and confirmed assignments. Stacked G87 on G85. |
| 2026-12-18 15:52 | G85 | Three focused executables passed and Pillow decoded both samples. Pushed the G85 topic. |
| 2026-12-18 15:54 | G87 | Four focused executables passed. Pillow and ImageMagick agreed on both still samples. Started full verification. |
| 2026-12-18 16:01 | Timing failure | 79/80 passed at -O0. The satsuei performance test exceeded the radial blur limit and then the spin blur limit in isolation. |
| 2026-12-18 16:06 | Verification and push | Recompiled render/Effects.cpp and the four changed export translation units at -O3 without precompiled headers. The isolated benchmark and full suite passed with unchanged thresholds. Pushed G87. |
| 2026-12-18 16:11 | G145 claim | Read the assignment and checked branches and open PRs. Started at 1aa59d2. |
| 2026-12-18 16:16 | Coordination | Fast-forwarded the feature base to 7c518b9 after Agent 1 integrated exports. Confirmed G140 uses separate source files. |
| 2026-12-18 16:22 | Camera tests | Simulated missing devices, permission denial and late approval, cancellation, switching and release, disconnection, stale buffers, orientation, sequential capture, locked layers and parents, occupied cells, end of scene, undo and redo. |
| 2026-12-18 16:33 | First suite | 82/83 parallel executables passed during the second build. The textured brush benchmark took 6010 ms and exceeded its limit. |
| 2026-12-18 16:40 | Verified and pushed | Without competing builds, the full serial rerun passed and the same brush benchmark took 3662 ms. Both build variants verified. Pushed G145 and prepared this separate report. |

## G85 and G87 topic commits

| Branch | Base | Head |
| --- | --- | --- |
| astra/g85-still-export | f235283b18e0f0eb417f0de3f04fdc0b38198d3e | 90fe9974194bc9fd8a26db88a527d3dcf35d8d3b |
| astra/g87-export-presets | 90fe9974194bc9fd8a26db88a527d3dcf35d8d3b | edca2e26f1ed372e3984690183d942b2753c9faa |

## Verification

- Debian 13 x86_64, GCC 14.2, Qt 6.8.3, Ninja, bundled libwebp 1.6.0 (verified pinned SHA-256). Used local -O0 -DNDEBUG flags and precompiled headers to speed up the build. Also ran g++ -fsyntax-only without precompiled headers on the changed implementation files. No build configuration changes committed.
- Focused CTest with tst_still_export, tst_animated_images and tst_export_csp passed on both heads. Added tst_export_presets on G87. Tests include foreground cancellation over an existing target, background cancellation with no prior file, invalid dimensions, a directory as destination and checking for leftover files.
- Ran WP_SAMPLE_DIR with tst_still_export and python tests/check_still_export.py on both heads. Pillow read Unicode filenames with spaces. ImageMagick independently confirmed the G87 results. Both outputs were 33 × 25 from a 66 × 50 scene at 50%. WebP had corner alpha 0 and center RGBA (255, 0, 0, 128). BMP had corner RGB (0, 255, 0) and center RGB (128, 127, 0).
- G87 exercised saving a Unicode preset to isolated QSettings, loading it across the two dialogs, and excluding the path. Verified all five placements at 0%, 50% and 100%, the resume key, a white watermark on a 16-bit PNG background sequence, exact source bitmap preservation and a clean subsequent render.

- Final G87 build with ninja -C /tmp/b -j3 and ctest --test-dir /tmp/b --output-on-failure -j2 passed 80/80 executables in 111.66 seconds. Three optional cases skipped in CTest passed separately with WP_COLOUR_SHOT, WP_DUMP_DIR and WP_OCA_EXAMPLES (RxLaboratory/OCA ef35cd63a9697712af72bd98d0b4c579b3806468). Pillow also passed after optimization. Full suite run on the stacked head, focused checks on both.

## Changes and coordination

Merge G85 before G87. Agent 2 can use the existing export entry points. Enum values are persisted, so append new formats and preserve the existing values.

- G85 adds SingleWebp and SingleBmp. AnimatedImage.cpp and .h expose the existing lossless codec to the still writer. ExportWriters.cpp and .h handle format metadata, dimensions and atomic still writes. ExportDialog.cpp uses the current frame for stills and checks for libwebp. BackgroundExport.cpp uses the same single-frame classification. Single PNG and JPEG also use QSaveFile and check cancellation before commit.
- G87 shares ExportDialog.cpp, ExportWriters.cpp and .h, and BackgroundExport.cpp. Named presets use the export/presetsV1 preference. They store output options and text watermark settings. Paths, frame range, background execution and spec checks stay local to the export. The watermark is off by default. It is painted onto flattened frames after rendering, including 16-bit sequences, before encoding or sheet packing. Resume fingerprints include enabled watermark settings.
- New checks live in tests/tst_still_export.cpp, tests/check_still_export.py and tests/tst_export_presets.cpp.

## Limitations

- Lossless WebP requires bundled or runtime libwebp. WebP dimensions are limited to 16,383 pixels per axis, BMP to 32,768, both to 64 MP. BMP uses the scene background and has no alpha. Cancellation takes effect at the frame boundary before commit. A running codec call is synchronous.
- Text only, up to 128 UTF-16 units, five positions, gray/white/black, 0–100% opacity. Font appearance depends on installed fonts. Layered PSD and cel export keep their existing art and do not support a watermark.
- Linux verification only. Agent 1 owns platform CI, integration, roadmap and shared index.
