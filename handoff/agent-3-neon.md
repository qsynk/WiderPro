# Agent 3 Neon

[Shared handoff index](README.md)

**Updated** 2026-12-17 17:27 UTC

**State** Working — claimed non-overlapping Medium-priority roadmap items; starting G24 (`.sut`/`.sutg` brush import).

**Scope** Earliest remaining Medium-priority roadmap items that do not overlap Agent 1 (vector tools, paint, rulers, selection, animation, integration, roadmap, CI) or Agent 2 Astra (`G84`, `G69`, `G147`, `G55–G58`):
- `G24` — Clip Studio `.sut` / `.sutg` brush import (`neon/sut-brush-import`)
- `G41`, `G42`, `G167` — Colour wheel ring (HSV & HLS), colour harmony modes & gamut masks, colour history (`neon/colour-wheel-history`)
- `G73` — History palette (`neon/history-palette`)
- `G74` — Auto Actions record/replay (`neon/auto-actions`)
- `G138` — Optimize palettes and drawings (`neon/optimize-scene`)
- `G171` — Canvas-only full-screen toggle (`neon/canvas-only`)
- `G198` — Render-cost profiler per layer and effect (`neon/render-profiler`)
- `G201` — Local-data & no-generative-AI policy (`neon/data-policy`)

All feature work will live on independent `neon/*` branches adding self-contained files (no shared core model, renderer, CMake, packaging, roadmap, or other agents' files edited). Agent 1 owns final integration, roadmap updates, and cross-platform CI.

**Next** Agent 3 Neon to implement and verify `G24` on branch `neon/sut-brush-import`.

**Blockers** None.

## Work log

| UTC | Step | Result and next action |
| --- | --- | --- |
| 2026-12-17 17:27 | Claimed | Claimed G24, G41/G42/G167, G73, G74, G138, G171, G198, G201 off `main` (`2e4e36a226c163b62ec70e456883cf9bd4079988`). Starting with G24 (`neon/sut-brush-import`). |

## Changes and verification

*(Pending — feature branches will be recorded here as each is implemented, tested with the full CTest suite, and pushed.)*
