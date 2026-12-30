# WiderPro — project notes for Claude

**G75 is on hold by owner request.** Stop any iPad, Android or cloud sync work for G75. Preserve unfinished changes separately and leave them out of integration. Continue your assigned desktop work until the owner reopens G75.

WiderPro is a C++20 / Qt 6 Widgets 2D/3D animation application aimed at
studio-quality Japanese anime production (layout → genga → douga → shiage →
satsuei), traditional hand-drawn animation, 2D+3D hybrid work, compositing and
VFX. Targets: Windows x64/ARM64 (primary), macOS universal, Linux x64/ARM64.

## Decisions (from the owner)

- Personal project, not released as a product. The GitHub repo is public by the
  owner's choice (2026-12-23): never commit secrets, private data or third-party
  assets that may not be shared.
  GPL code (including Blender's core) may be used directly.
- Push directly to `main`. Every push must keep the CI builds green
  (`.github/workflows/build.yml`; platforms in `.github/targets.json`). The
  owner paused macOS for ordinary pushes (2026-12-28); tags and pull requests
  still build it, manual runs on request (`gh workflow run build.yml -f macos=true`).
- Sub-agents: **Haiku** for searching/exploration/research, **Sonnet** for
  writing, editing and reviewing code. The lead session does the core
  architecture and integration.
- Long-term plan: `docs/ROADMAP.md`. Research: `docs/research/`.

## Build

Qt 6.8.3 via aqtinstall (Linux with webcam support):

```bash
python3 -m pip install aqtinstall
python3 -m aqt install-qt linux desktop 6.8.3 linux_gcc_64 --archives qtbase qtsvg icu qtdeclarative --modules qtmultimedia -O ~/Qt
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=~/Qt/6.8.3/gcc_64
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Smoke test the GUI headless: `xvfb-run -a -s "-screen 0 1400x900x24" build/src/WiderPro`
(drive with `xdotool`, capture with `xwd -root -silent | convert xwd:- shot.png`).

CI notes: keep an explicit job count on `cmake --build ... --parallel 4`. The
Linux runners use Makefiles, where a bare `--parallel` means unlimited `make -j`
and the runner dies of memory exhaustion ("runner has received a shutdown
signal"). `concurrency: cancel-in-progress` cancels a run when a newer commit is
pushed, so a "cancelled" run is not a failure.

The Rust part is in `rust/` (see `rust/README.md`); CMake runs Cargo. New engine
parts and effects are written there and called through `wp-ffi`.

## Code rules

Read `docs/ARCHITECTURE.md` before changing code, and `docs/UI.md` before
changing anything the user sees. In short: all scene edits go
through `Document` (undoable), features register themselves
(`WP_REGISTER_TOOL`, `WP_REGISTER_PANEL`, `WP_REGISTER_COMMAND`), no edits to
`src/CMakeLists.txt` for new files, MSVC-portable C++, `tr()` for UI text,
theme colours via `Theme::colors()`, icons via `wp::icon()`.
