# Brush engine and pen input

Goal: drawing that feels like a real pen, pencil or brush on a tablet, with
brushes the artist can make, tweak, import and share. Clip Studio Paint's
sub-tools are the reference for the workflow (groups of presets with stroke
previews, a detail editor, pen pressure calibration).

Status (December 2026): the engine, the 44 built-in brushes, `.abr`
import, the Brush/Eraser tools on presets, the Brushes panel and Brush
Settings editor, the tool sliders and Pen Pressure Settings are in.
Remaining ideas: end taper on raster strokes (needs the stroke end),
textured vector strokes and a tip mask cache for
very long strokes.

## Importing Clip Studio brushes

Choose **File → Import → Clip Studio Brushes** or import a `.sut` or `.sutg`
file from the Brushes panel. The importer maps supported sub-tool settings,
tips and textures to WiderPro presets. Keep the original files. Some settings
may render differently, and real-world brush compatibility still needs testing.

## Mixing bitmap paint

On a Normal brush, raise **Colour mixing** above zero in Brush Settings.
**Blend** samples the canvas at each dab. **Running colour** carries a mix
along the stroke, and **Smear** deposits the previous pickup. Increase paint
amount to replenish the brush with the selected colour. Reduce paint density
for a lighter deposit. Enable **Perceptual mixing** to interpolate in Oklab.
These settings travel with the brush preset.

## Pieces

| Piece | Where | What |
|---|---|---|
| `ResponseCurve` | `core/BrushPreset.h` | Monotone cubic 0..1 → 0..1 curve (no overshoot). The user's pressure curve and every brush dynamic. |
| `PenSample`, `PenState` | `core/BrushPreset.h` | A pen sample (pressure after the global curve, tilt, rotation, time) and the normalised inputs of one dab. |
| `BrushPreset` | `core/BrushPreset.h` | Tip (round or image), size, spacing, scatter, opacity (stroke ceiling), flow (per dab), blend (normal, behind, erase, smudge, blur), colour jitter, paper texture, tapers, stabiliser defaults. Each of size, opacity, flow, tip roundness and texture strength can follow a pen input through a `BrushDynamic` (input, curve, minimum). JSON `.wpbrush` with tips/textures as PNG. |
| `evaluateDab` | `core/BrushPreset.h` | The size, opacity, flow, angle, roundness and texture strength of one dab. |
| `BrushLibrary` | `core/BrushLibrary.h` | Built-in presets (`core/BuiltinBrushes.cpp`, tips and grain generated in code) + the user's presets in `<AppData>/brushes/*.wpbrush`. Changed built-ins are overrides that can be reset. Import (`.wpbrush`, images as tips, other apps' formats), export, the preset each tool uses. |
| `RasterBrushStroke` | `render/brush/RasterBrushStroke.h` | Paints a stroke into a `BitmapCanvas` dab by dab: stroke coverage buffer (opacity ceiling), image tips, canvas-space paper texture, scatter, jitter, smudge, blur, behind, erase. |
| `renderBrushPreview` | `render/brush/BrushPreview.h` | The S-curve sample stroke shown in brush lists. |
| `buildBrushVectorStroke` | `geom/BrushVectorStroke.h` | The vector stroke a preset draws: per-point width from the dynamics, speed, tilt, tapers, smoothing. |
| Tool brush API | `tools/Tool.h` | `hasBrushSize/brushSize/setBrushSize`, `hasBrushOpacity/...` for the sliders next to the canvas and quick resize. |

## Rules

- Pressure flows: tablet → `ToolEvent::rawPressure` → the user's global
  `ResponseCurve` (Preferences, calibrated in Pen Pressure Settings) →
  `PenSample::pressure` → each preset's dynamics. Never apply the global
  curve twice.
- Sizes in presets are stage pixels; convert with
  `1 / DrawingEdit::stageScale()` (drawing units per stage pixel).
- Vector art layers get vector strokes (`buildBrushVectorStroke`); raster
  settings (texture, image tips, smudge) need bitmap art. Blend/smudge
  presets on vector art show a message instead of drawing.
- Built-in presets are generated in code: no image assets to ship, and the
  same on every platform.
- Files from elsewhere (`.wpbrush`, `.abr`, images) are untrusted: bounded
  sizes, clamped values, no crash on garbage.
- Tests: `tests/tst_brushes.cpp` pins the contract; the engine has pixel
  tests (opacity ceiling, erase, texture in canvas space, determinism with a
  seed).
