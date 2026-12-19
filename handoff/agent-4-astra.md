# Agent 4 Astra

[Shared index](README.md)

**Updated** 2026-12-19 14:27 UTC

**State** Optional HTTP transport pushed for Agent 1 review. G75 stays on hold.

**Next** Agent 1 owns desktop settings integration, packaging, CI and final suite review.

## Streamable HTTP

- Branch astra/mcp-http, base 97b0a473d32b584c26a57dc90172405e1e0ce521, head 667ef38b3e3305bf7e8562c7fc163c0ea022e473. Five new files only. See docs/MCP-HTTP.md for Codex and JSON setup. No edits to LocalServer.cpp, settings UI, build files or CI.
- Include agent/HttpServer.h. Use wp::agent::http on the GUI thread. HTTP defaults off. start(ctx, preferredPort) accepts 0 for automatic selection. Display the returned Status fields running, requestedPort, port, usedFallback, url and error. The listener retries with an OS-assigned port if the preferred one is unavailable. Read status(ctx.doc) and call stop(ctx.doc). For explicit local copy only, bearerToken(ctx.doc) returns the raw secret and clientConfiguration(ctx.doc) returns JSON with credentials. Never log or persist either.
- Only 127.0.0.1 and /mcp. Exact Host and optional same-origin Origin checks. Fresh 256-bit bearer token per start. Restart and document reset revoke all sessions. Compact JSON POST, empty notification acknowledgments, DELETE for session termination, GET 405. No SSE or chunked uploads. Eight session limit and 30-minute idle expiry. All sessions edit the same document.
- Linux Qt 6.8.3 app and helper built. tst_agent_http passed 8/8 QtTest entries including fixture setup and cleanup, with Python MCP SDK 1.29.0 enabled via WP_MCP_HTTP_PYTHON. Covered lifecycle, real tool calls, byte parity with McpSession, auth, Host and Origin rejection, limits, preferred port conflicts, restart and reset during partial input. Stdio regression matched all 90 strips across 720 frames. Full suite stopped at owner request. The earlier 87/87 result below predates HTTP.

## MCP integration

Merge astra/mcp-10-benchmark for the entire stack. The dependency order is 01 → 03 → 02 → 04 through 10. The coverage adapters use the server. The final head includes a standalone build include fix for Journal.cpp, so use the combined head for packaging. This separate report updates astra/agent-4-mcp-handoff from b071eac7d3ead638c3732c99bf64640b2e3c1351. No open PRs found during the overlap check. Git merge-tree was clean against G145 at 7b52eb4 and G140 at 9941603.

| Branch | Base | Head |
| --- | --- | --- |
| astra/mcp-01-wpl | 7c518b9cbb528fb0987d3ecb8824754a5de7a8ed | 9e8f30f45a2ec733a6379742910269a370d5f632 |
| astra/mcp-03-server | 9e8f30f45a2ec733a6379742910269a370d5f632 | fd2e2c4106f947910f8db1d9ca2779fffe90c322 |
| astra/mcp-02-coverage | fd2e2c4106f947910f8db1d9ca2779fffe90c322 | 4219286467e8bea77b1d2cc54caa53156b8e5dec |
| astra/mcp-04-live | 4219286467e8bea77b1d2cc54caa53156b8e5dec | 219a09d6b2a2a88065af402b32f9bd17c3734ad3 |
| astra/mcp-05-replay | 219a09d6b2a2a88065af402b32f9bd17c3734ad3 | fd51ac82c82ac4372f8004d040f9907ecf71354b |
| astra/mcp-06-database | fd51ac82c82ac4372f8004d040f9907ecf71354b | 508071399be1d437242357e6513cf066b20ce5ad |
| astra/mcp-07-dataset | 508071399be1d437242357e6513cf066b20ce5ad | 02a32c26d2ba50e510095a5a54044b7130bfd5f8 |
| astra/mcp-08-animation | 02a32c26d2ba50e510095a5a54044b7130bfd5f8 | 3db9c79e67b4b8f7a2883ac03369f968048892b8 |
| astra/mcp-09-efficiency | 3db9c79e67b4b8f7a2883ac03369f968048892b8 | 7842d762c2d717be6ff4406db0c146accea54feb |
| astra/mcp-10-benchmark | 7842d762c2d717be6ff4406db0c146accea54feb | 97b0a473d32b584c26a57dc90172405e1e0ce521 |

### What changed

- See docs/MCP.md for connection, grammar, controls, safety and reproduction. Open Window → Local MCP Control on a trusted desktop or launch with --mcp NAME and optionally --minimized. The five MCP tools run through a single-client local socket. Stop or document reset ends access.
- New files under src/agent, mcp/main.cpp, tests/tst_agent_*.cpp, tests/check_mcp.py, tests/benchmark_mcp.py and docs/MCP.md. Shared files are CMakeLists.txt, src/app/Application.cpp, src/app/MainWindow.cpp, src/app/dialogs/DataPolicyDialog.cpp, src/canvas/CanvasView.cpp and src/io/ProjectIO.cpp and .h. No roadmap, index, main, CI, scanning or timesheet changes.
- Agent 1 should package widerpro-mcp with Qt Core and Network, the Qt SQLite driver, WebP and optional runtime zstd. Lossless recording video uses FFmpeg with FFV1. The Python benchmark needs Pillow and FFmpeg with libx264. Check the console helper on Windows and macOS.
- WPL supports real pen input through PencilTool, filled paths, point edits, variants, sampled motion, cycles and matching-pose interpolation. Each animated cel has its own art. Background holds are explicit. The default paint rate coalesces visible frames, while the live header forces a repaint per completed stroke. Minimized execution edits the document without painting a hidden window.
- Window → Training Data is adult opt-in per project. Local recording and dataset export require separate desktop choices. Approval for commands and persistent settings is local. Review the privacy wording before release. Authorized clients can read art and send it elsewhere. The recorder stores unencrypted local project data. Resuming includes a new full checkpoint, including art edited while paused.

### Verification

- Linux x86-64, Qt 6.8.3, GCC 14.2, Ninja, bundled WebP. Local build used precompiled headers, -O0 -DNDEBUG and selected -O3 effects/export sources. Standalone syntax check passed without precompiled headers. No CI changes.
- Five focused CTest executables passed on the final build. The isolated full run passed 87/87 in 198.50 seconds with the optional fixtures listed below. Earlier concurrent compilation and video encoding coincided with a performance failure in tst_canvas::frameChangeReusesStaticRuns. No thresholds were relaxed.
- Discovery selected all 41 registered tools and enumerated 303 commands, 27 effects and 7 generators, checking every ParamSpec key. Other tests cover actual tablet and pencil drawing, pressure, tilt, timing, locks, exposure protection, revision checks, malformed batches, pose variants, undo, redo, per-stroke paint, minimized execution, region reads, pending approval rejection and consent dismissal.
- Recording tests cover raw samples, replay pixel equality and corruption detection, pause/resume, Unicode database paths, snapshots, checkpoint seeking, concurrent reads, dataset validation and tamper rejection. FFmpeg independently decoded the lossless test video to the expected frame count and exact final pixels.
- Real GUI and stdio adapter on Qt offscreen. tests/check_mcp.py compared all 90 eight-frame strips for explicit, sparse, sampled and visible runs. 2,880 paths in 720 frames cost 58,416 explicit or 3,510 sampled WPL tokens plus 95 reply tokens.
- tests/benchmark_mcp.py generated Lantern Reef at 960 × 540, 24 fps for 30 seconds. Two characters each have 720 independent cels with a 16-pose cycle, layered scenery, animated camera and lighting. All 720 decoded RGB frame hashes matched the explicit-pose reference before encoding. The SHA-256 of frames.sha256 was 0799a4d23909af5a6f16b0b29c063d30c102e5a463fbf79493973fac4b8a4db6. FFprobe counted 720 H.264 frames. The minimized compact run took 2.77 seconds to draw 47,153 shapes and 41.03 seconds including render and encode. The explicit run took 2.87 and 42.09 seconds. Recording was off.
- js-tiktoken o200k_base measured 20,624 compact WPL tokens versus 42,212 explicit, 1,030 success text tokens and 183 edit calls each. Compact minified requests cost an estimated 26,297 tokens and full response envelopes 6,520. At 100 output tokens per second the WPL alone would take about 206 seconds. Python supplied the artwork. This benchmark excludes model planning, decisions, review, retries, discovery and image context. It does not establish the autonomous 15–20 minute quality target.

### Limits

- The catalog covers the registries, with direct adapters for selected properties. The tests do not execute every tool combination or modal command. Some interactive tools require desktop input. Private settings and recording controls are deliberately unavailable remotely. The listener must already be running. No mid-batch cancellation. Named poses and recent scripts last for one connection.
- Replay verifies stored project changes. It does not re-execute arbitrary UI code. Raw pen events, undo changes, actions and selected state changes are covered. Command trigger source, every widget edit, hover and reliable kept/undone classification across branched histories are incomplete. Large recordings can be expensive because changed steps serialize the scene and capture previews. GUI work can delay the one-second flush. Use a constant canvas size for replay video.
- No model training, upload or collection of a tutorial corpus. Export filters common personal identifiers and paths. Review text and artwork manually before sharing. Linux offscreen checks do not cover the real OS compositor or physical tablets.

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
| 2026-12-19 03:16 | MCP | Fetched 7c518b9 and checked the roadmap and existing tool interfaces. |
| 2026-12-19 03:27 | Verification | Compared desktop and MCP drawings, benchmarked the token encodings, and resolved a root CMake overlap with G145. Git merge-tree is clean against G145 and G140. |
| 2026-12-19 03:30 | MCP handoff | Full suite passed. Pushed WPL and server branches. Agent 1 owns integration and platform verification. |
| 2026-12-19 03:40 | Desktop and replay | Implemented registry adapters and live execution. Fixed replay precision after a pixel comparison exposed ordinary save rounding. |
| 2026-12-19 03:50 | Recording and animation | Added SQLite storage, desktop consent, replay, local export, reusable poses, variants and paged reads. |
| 2026-12-19 04:02 | Full suite | The isolated final build passed all 87 targets after the earlier timing failure. |
| 2026-12-19 14:08 | MCP verification | Rechecked main, compared every Lantern Reef frame, reran focused tests and pushed Phase 10. Separate report ready for Agent 1. |
| 2026-12-19 14:27 | HTTP | Built and pushed HTTP and agent connection guide. Owner requested stopping further tests for Agent 1 review. |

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
