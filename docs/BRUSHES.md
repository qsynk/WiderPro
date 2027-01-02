# Brush engine and pen input

Goal: drawing that feels like a real pen, pencil or brush on a tablet, with
brushes the artist can make, tweak, import and share. Clip Studio Paint's
sub-tools are the reference for the workflow (groups of presets with stroke
previews, a detail editor, pen pressure calibration).

Status (January 2027): the engine, 65 built-in brushes, the brush studio with
its own sheet for shapes and grains, groups and favourites, and import of
several kinds of brush files are in. Remaining ideas: end taper on raster
strokes (needs the stroke end) and textured vector strokes.

## The brush studio

Double click a brush, press "+", or right click > Edit. Sections: Shape, Grain,
Stroke, Pressure and tilt, Colour, Mixing, More, with a sheet on the right that
paints with the brush at once. Cancel puts the brush back as it was. Shapes
and grains are drawn on a square of 512 to 2048 pixels (pen, brush, eraser,
fill, line, ellipse, symmetry), taken from a picture, the clipboard or the
page, or picked from those that come along (`core/BrushShapes`).

## Importing brushes

Drop a brush file on the window or use Import in the Brushes panel.

| File | Read | Not taken over |
|---|---|---|
| `.wpbrush`, `.wpbrushset` | everything | |
| `.brush`, `.brushset` | shape, grain, size, spacing, scatter, rotation, count, taper, opacity, flow, pressure/speed/tilt, chance | second brush, edge effects, wet paint only approximately |
| `.abr` | sampled and computed tips, names, spacing | pen settings |
| `.sut`, `.sutg` | as `SutReader` (tips, grain, sizes, effectors, spray, mixing, jitter) | dual brush, watercolour edge |
| `.gbr`, `.gih` | tip(s), spacing, how tips take turns | |
| `.kpp`, `.bundle` | tip, size, spacing, opacity, flow | sensor curves, textures |
| `.zip`, pictures | any of the above inside; a picture as a tip | |

The formats of other programs were read from public knowledge and tested with
files this program's tests make themselves; test with real files too. Locked
(encrypted) files are refused.

## Mixing bitmap paint

On a Normal brush, raise **Colour mixing** above zero in Brush Settings.
**Blend** samples the canvas at each dab. **Running colour** carries a mix
along the stroke, and **Smear** deposits the previous pickup. Increase paint
amount to replenish the brush with the selected colour. Reduce paint density
for a lighter deposit. Enable **Perceptual mixing** to interpolate in Oklab.
These settings travel with the brush preset.

## Rim, ribbons and building up

A brush with **Runs along the stroke** lays its picture along the line without a
break (width along, height across), in pieces with shared corners; the built-in
Chain, Lace, Rope and Stitches are made this way. **Wet edge** darkens the rim
of a stroke at pen up, from the stroke's own coverage. **Paint builds up**
chooses between Glaze (up to the opacity, slowly), Strong glaze (there at once)
and On itself (crossing its own line gets darker).

## Pieces

| Piece | Where | What |
|---|---|---|
| `ResponseCurve` | `core/BrushPreset.h` | Monotone cubic 0..1 → 0..1 curve (no overshoot). The user's pressure curve and every brush dynamic. |
| `PenSample`, `PenState` | `core/BrushPreset.h` | A pen sample (pressure after the global curve, tilt, rotation, time) and the normalised inputs of one dab. |
| `BrushPreset` | `core/BrushPreset.h` | Tip (round or image), size, spacing, scatter, opacity (stroke ceiling), flow (per dab), blend (normal, behind, erase, smudge, blur), colour jitter, paper texture, tapers, stabiliser defaults. Each of size, opacity, flow, tip roundness and texture strength can follow a pen input through a `BrushDynamic` (input, curve, minimum). JSON `.wpbrush` with tips/textures as PNG. |
| `evaluateDab` | `core/BrushPreset.h` | The size, opacity, flow, angle, roundness and texture strength of one dab. |
| `BrushLibrary` | `core/BrushLibrary.h` | Built-in presets (`core/BuiltinBrushes.cpp`, tips and grain generated in code) + the user's presets in `<AppData>/brushes/*.wpbrush`. Changed built-ins are overrides that can be reset. Import (`.wpbrush`, images as tips, other apps' formats), export, the preset each tool uses. |
| Inner loops | `rust/crates/wp-brush` | Stamp masks, grain, colour pickup and composing; AVX2 chosen at run time, large stamps shared between threads. Same pixels on every processor. |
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
