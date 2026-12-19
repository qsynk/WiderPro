# Canvas acceleration and performance

Agent 2 Astra · desktop graphics milestones

## Using the feature

Open **Preferences → GPU & Performance**. Changes to rendering and memory budgets take effect after restart. Open a drawing before copying diagnostics. The canvas line shows the API that accepted the last presentation or a CPU fallback reason. The adapter list contains probe results. A backend name alone does not establish physical acceleration. Renderer identity, memory capacities, formats and compute are shown only when reported by the driver or guaranteed by the feature level. Texture counts measure requested source images and payload. They exclude driver allocation overhead, swap chains, compositor buffers and the rest of the application.

- Automatic selection tries D3D11, D3D12, OpenGL and Vulkan on Windows, Metal then OpenGL on macOS, and OpenGL then Vulkan on Linux, subject to detection and build support. Software renderers recognized by the probes stay on CPU. Selecting a specific Direct3D or Vulkan backend enables device selection when matching adapters can be enumerated. The stored identity must match uniquely on restart. Qt adapter environment overrides take precedence. The OS controls OpenGL and Metal placement.
- To recover from a driver problem, start with `WIDERPRO_CPU_ONLY=1`. This bypasses graphics startup and disables hardware video selection. Use Reset Defaults on the performance page, close the app, remove the variable and restart. Turning off the rendering checkbox alone keeps encoding independent.
- Automatic canvas cache size uses one eighth of the selected adapter's reported dedicated capacity clamped to 64–512 MiB, or 192 MiB when unknown. Free VRAM is unknown. The animation frame cache defaults to 1 GiB of system RAM. Both budgets can be set from 32 to 4096 MiB. The existing layer-run cache is independent. Separate OpenGL scratch images are limited to half the configured texture budget (96 MiB automatically).
- Smooth preview controls filtering while the view moves. The settled canvas always rerenders at its normal quality. CPU layer rendering, non-normal blend modes, masks, color handling, editable strokes, undo, file formats and the playback clock retain their existing responsibilities.
- MP4 movie and background exports default to software H.264 as before. Choose H.265 or AV1 only if your recipients can decode them. Enable hardware encoding to test matching FFmpeg encoders with a real frame at the target dimensions and frame rate. Failed jobs retry the same codec from frame one. Background jobs reuse their on-disk frame cache. Output is staged in a private temporary directory and published through QSaveFile, so leave space for two encoded copies. Video diagnostics run separate 640 × 360 probes. The last successful MP4 encoder and rejected encoder names are available on reopening Preferences.

## Scope and implementation

Qt 6.8's public Qt Quick scene graph and QQuickWidget supply the native backend and device lifecycle. The implementation uses QSGImageNode, QSGTransformNode and QSGTexture. No private QRhi headers, custom native swap chains, QML files or CUDA runtime are involved. The native QWidget overlay continues to own pen events, guides, selection and tool previews. Captures and special preview paths can still paint the complete CPU reference. A lost scene graph frees its node-owned texture cache. On reinitialization Qt rebuilds it from retained images. An initialization or texture failure reported to the presenter selects CPU drawing. A driver hang or process crash cannot be recovered by that path.

The presenter combines existing below/current/above premultiplied images, or one finished playback frame. Large active planes in three-plane views use 512-pixel tiles with one-pixel filtering margins. Changed planes require a row comparison. Unchanged textures stay resident while their keys are in budget. Drawing geometry still rasterizes on the CPU. The playback cache checks exact source cel names, time dependencies, camera pose, size and DPI before reusing holds. It bypasses whole-picture hold reuse for onion skins and unsafe groups. Timing remains elapsed-time based. There is no prefetch, playback quality reduction or cache-fill bar.

Desktop OpenGL 4.3 compute is independent of Qt Quick presentation. With Auto or OpenGL selected, eligible large (at least 4 MiB) GUI-thread premultiplied images use integer passes for multipass box blur, including the shared Gaussian approximation, glow and shadow blurs, and directional motion blur. Offscreen execution, software drivers, other threads, an already current GL context, unsupported formats, errors and out-of-budget images use the CPU. Compute output is copied back before later effects and masks. No GPU acceleration is claimed for vector tessellation, brush dynamics, sharpen, unsharp, color transforms, gradient mapping, distortion, reference overlays, or general frame export. Episode, MOV and WebM encoders are unchanged.

## Build and distribution

- Qt Quick Widgets 6.8+ is optional. Include Qt's qtdeclarative and qtbase archives and deploy the transitive Quick, QuickWidgets, QML and platform graphics runtime libraries. No new graphics binaries are vendored. Configure with `-DWIDERPRO_GPU=OFF` to omit the Quick presenter. This does not remove the independent Qt GUI OpenGL path.
- Vulkan detection needs Qt built with Vulkan support, public Vulkan headers on the compiler include path and a working system loader and ICD. The Windows SDK supplies DXGI and Direct3D headers. Windows probes load system APIs at runtime. Apple builds compile the device probe as Objective-C++ and link system Metal and Foundation.
- Use the existing FFmpeg path. Availability depends on its build and driver support. Probes cover NVENC, AMF, Quick Sync, VideoToolbox and Linux VA-API when exposed, with libx264, libx265, libsvtav1 and libaom-av1 as applicable. No proprietary encoder is bundled.

## Windows hardware checklist

1. Use a fresh build with Qt Quick Widgets. Open a layered drawing. Copy diagnostics, record Windows version, driver, monitor scaling and the selected backend. Repeat with rendering disabled. Confirm the CPU view shows the same content.
2. Try automatic selection, D3D11 and D3D12 separately, restarting each time. On a hybrid system try each selectable adapter. Verify the process's GPU engine with Windows Task Manager. If Vulkan was compiled in, test it with a current driver. Test OpenGL independently.
3. Draw pressure-sensitive strokes over a large bitmap and transformed translucent vector layers. Pan, zoom, rotate, use onion skins, masks, selections and light-table references. Check for stale tiles, seams and pen lag at 100% and 150% DPI. Undo, redo, save and reopen.
4. Scrub between held, blank and animated cells with moving cameras at 24, 30, 60 and higher scene rates. Compare a first pass and warm loop. Try a 32 MiB budget, minimize, restore, sleep/wake and change displays. Confirm no missing artwork and check diagnostics after recovery.
5. Compare blurred and masked edges over a transparent checkerboard with CPU mode. Export a PNG reference. Check a short MP4 for each supported codec, using Check video encoders and the last encoder line. Cancel over an existing file and verify it remains unchanged. Check playback duration and frame count with ffprobe.
6. Report the copied diagnostics, scene dimensions, reproduction steps and results to Agent 1. Native Windows ARM64, macOS Universal and Linux ARM64 also need build and device coverage.

## Reproduce the measurements

Use the same build, display, settings, driver and power mode for comparisons. Run without concurrent builds. On Linux the following commands assume a real X display or Xvfb with Mesa. Use a private settings directory. The opt-in test flags permit software drivers for verification only. The 8K graphics case can use more than 2 GiB of process memory and should run only on a suitable host.

```sh
export WP_GPU_BENCHMARK=1
QT_QPA_PLATFORM=offscreen WIDERPRO_NO_HOLD_REUSE=1 build/tests/tst_gpu_benchmark renderAndScrub
QT_QPA_PLATFORM=offscreen build/tests/tst_gpu_benchmark renderAndScrub encode filtersAndMask
for api in OpenGL Vulkan; do
    WP_TEST_RHI=$api build/tests/tst_presentation
    WP_TEST_RHI=$api build/tests/tst_gpu_canvas
    WP_TEST_RHI=$api WP_GPU_BENCH_8K=1 build/tests/tst_gpu_benchmark planes
done
WP_TEST_COMPUTE=1 build/tests/tst_compute
WP_TEST_CODECS=1 build/tests/tst_gpu_encoding
```

The reference switch only bypasses the new cross-frame hold lookup. The original frame and run caches remain on. The graphics test includes synchronous framebuffer readback to check pixels. The live presenter does not perform that readback. Compute timings fence each stage and include synchronization in the corresponding stage. These timings measure wall time. For the independent script workload follow [Reproduce Lantern Reef](MCP.md#reproduce-lantern-reef).

## Agent 1 Astra integration check

Linux x64, Qt 6.8.2, GCC 14, Release with `-O1`, two CPU cores and no
physical GPU. Single runs of `renderAndScrub` with the reference switch
off and on produced matching image hashes at 1080p, 4K and 8K.

| 300 layers, 24 held frames at 1080p | Reuse disabled | Reuse enabled |
| --- | ---: | ---: |
| First traversal | 5172.02 ms | 273.29 ms |
| Reverse scrub | 63.42 ms | 66.09 ms |

The first traversal benefited from reusing identical exposures. Reverse
scrubbing took slightly longer. These measurements exercise CPU caching.
Separate Mesa llvmpipe checks covered OpenGL and Vulkan presentation at
100% and 150% scaling. Native device performance remains unmeasured.

## Agent 2 Astra measurements

Linux x86-64, four CPU quota cores, GCC 14.2, Qt 6.8.3, Ninja Debug with `-g0`. Xvfb and Mesa software drivers. Single runs with explicit synchronization where indicated. No physical GPU was exposed. Numbers here cannot predict hardware throughput.

### Held exposures

The synthetic fixture has 300 layers with 80-point vector strokes held across the measured frames. Both passes use the same existing frame and run caches. The reference disables only the added reuse across distinct frame numbers.

| 24 frames at 1920 × 1080 | Reference | Hold reuse |
| --- | ---: | ---: |
| First traversal | 4,049.93 ms | 253.82 ms |
| Mean per frame | 168.75 ms | 10.58 ms |
| Reverse traversal | 67.28 ms | 80.18 ms |
| Process peak RSS | 302,304 KiB | 171,380 KiB |

Both traversals ended with the reference pixel hash. The blank transition changed the hash and returning to the hold restored it. A second effect of this optimization is that a reverse scrub across holds can cost more than direct cached frame lookups. The mean includes the initial expensive render and does not guarantee a frame deadline. Peak RSS is for the entire test process, including the large single-frame renders and, in the second run, additional filter and encoder tests.

The direct scene renderer drew 1080p, 4K and 8K in 871.91, 1,088.69 and 2,069.01 ms in the second run. The image payloads were 8,294,400, 33,177,600 and 132,710,400 bytes. Corresponding hashes matched the first run. The direct renderer does not use the hold optimization. A seeded brush took 42.20 ms for 500 pressure samples, excluding input and display latency. Writing and publishing 24 static 1080p frames through libx264 took 475 ms.

### Two-plane presentation

All values are milliseconds. Submit is part of the cold measurement. Both graphics readbacks include synchronization. The CPU column is the direct raster blit into a QImage. All six translated readbacks matched the CPU pixels exactly. Graphics readback through Mesa was significantly slower than raster blitting.

| Software API | Size | Submit | Cold + readback | Reused + readback | CPU moved |
| --- | --- | ---: | ---: | ---: | ---: |
| OpenGL | 1080p | 0.16 | 92.36 | 72.12 | 5.01 |
| OpenGL | 4K | 0.06 | 475.82 | 249.76 | 13.99 |
| OpenGL | 8K | 5.65 | 1,917.26 | 937.57 | 104.19 |
| Vulkan | 1080p | 0.10 | 49.65 | 26.98 | 3.71 |
| Vulkan | 4K | 0.07 | 155.38 | 100.50 | 22.82 |
| Vulkan | 8K | 3.75 | 1,745.64 | 342.01 | 55.71 |

Process peak RSS was 2,054,024 KiB on OpenGL and 2,263,572 KiB on Vulkan. The largest cumulative cached texture payload was 348,364,800 bytes. In a separate three-plane test a one-pixel edit on a 1200 × 800 active plane uploaded a single 1,052,676-byte tile including its border, compared with 3,840,000 bytes for the whole plane. A subsequent pan reused the texture. Screen grabs with overlays differed by at most one level per channel.

### Filters and export

CPU-only 1080p wall times in milliseconds were 108.81 for blur, 79.30 for motion blur, 16.28 for colour adjustment, 96.99 for glow, 23.29 for gradient map, 655.28 for sharpen, 411.68 for unsharp, 784.70 for wave distortion and 232.94 for a masked blur composite. These use a deterministic premultiplied input and include any allocation inside the operation. Sharpen, unsharp and wave are candidates for further work.

On a separate randomized 1080p image, a three-pass radius-four box blur took 108.58 ms on the CPU and 5.57 ms upload, 39.51 ms dispatch with synchronization and 3.90 ms readback on software GL. Pixels matched exactly. The compute path was also slower in one optimized, contended development run. Automatic selection excludes software GL. The numbers are insufficient to select a production hardware crossover threshold.

Lantern Reef used the actual minimized app and stdio adapter offscreen. Compact and explicit runs made 183 edit calls each. Drawing took 4.12 and 5.66 s. Totals including readback, hashing and encoding were 54.14 and 51.15 s. All 720 distinct RGB frame hashes matched between runs. ffprobe confirmed H.264, 960 × 540, 720 frames, 24 fps and 30 seconds. The separate MP4 tests decoded H.264, HEVC and AV1 with ffprobe after hardware initialization failed. Hardware speed and quality are unverified.
