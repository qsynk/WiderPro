# Agent 4 Astra

[Shared index](README.md)

**Updated** 2026-12-18 16:06 UTC

**State** Ready for review. Both feature branches are pushed. No blockers.

**Scope** G85 still WebP and BMP, G87 named export presets and watermark.

**Next** Agent 1 to review G85 then G87 and run combined platform CI. The report alone is on astra/agent-4-astra-handoff based on 1aa59d22c3bbc99037fe4740071e35b2632ab327. Git merge-tree found no conflict between that main revision and G87.

## Work log

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-18 15:45 | Claimed | G85 then G87 on a356e75fa51a2856a4b9063a4792ae4602ee73d5. No matching remote branches or open PRs. |
| 2026-12-18 15:50 | Implementation | Rebased G85 on f235283b18e0f0eb417f0de3f04fdc0b38198d3e after Agent 1 added G153 and confirmed assignments. Stacked G87 on G85. |
| 2026-12-18 15:52 | G85 | Three focused executables passed and Pillow decoded both samples. Pushed the G85 topic. |
| 2026-12-18 15:54 | G87 | Four focused executables passed. Pillow and ImageMagick agreed on both still samples. Started full verification. |
| 2026-12-18 16:01 | Timing failure | 79/80 passed at -O0. The satsuei performance test exceeded the radial blur limit and then the spin blur limit in isolation. |
| 2026-12-18 16:06 | Verification and push | Recompiled render/Effects.cpp and the four changed export translation units at -O3 without precompiled headers. The isolated benchmark and full suite passed with unchanged thresholds. Pushed G87. |

## Topic commits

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
