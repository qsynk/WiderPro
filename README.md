# WiderPro

A drawing and animation program for hand-drawn anime, comics, webtoons and illustration,
with 3D and compositing in the same window. Built with **C++20**, **Qt 6** and **Rust**.
It runs on Windows and Linux, on x64 and ARM64, and is made to stay quick on computers
without a graphics card.

![A street and a posed figure in the 3D workspace](docs/pictures/3d.png)

> **Status:** in active development. What is done and what is open:
> [docs/ROADMAP.md](docs/ROADMAP.md). To try it, take the newest green run of the
> [Actions tab](../../actions) and download the package for your computer under
> **Artifacts** (GitHub asks you to sign in for that).

**What is in it**

- **Draw** with vector and bitmap brushes, pen pressure and tilt, a brush studio, brushes
  that run along the line, screentones, rulers, and symmetry.
- **Animate** on a timeline, an X-sheet or a Japanese timesheet: onion skin, in-betweens,
  bones for drawn characters, symbols, a camera that can follow things, sound and lip sync.
- **Comics and webtoons:** panels, balloons with text that stays text, effect lines,
  strips of any length, and export as pictures, PDF, CBZ or EPUB. **Slides** can be presented.
- **3D** in every kind of project: pose figures, build and import models, turn a view into
  a drawing with lines and shade layers. [Guide](docs/3D.md)
- **Compositing** with effect layers or with nodes. [Guide](docs/NODES.md)
- **Connected apps:** an assistant that speaks MCP can do what a person can do in the
  program. [Guide](docs/MCP.md)
- Opens and writes PSD/PSB, OpenEXR, XDTS, CSV timesheets, GIF, APNG, WebP, MP4, and more.

Each kind of project has an interface of its own; **Studio** shows everything at once.

## Working with layers

- Open the blend mode list in **Layers** or **Layer Properties** and move
  through the modes to preview them on the canvas. Press Escape to cancel
  or choose one to apply it as a single undo step.

- Press **Ctrl+Up** or **Ctrl+Down** to select an adjacent timeline row.
  **Alt+Up** and **Alt+Down** move the layer itself.
- Choose a blend mode in **Layers** or **Layer Properties**. New folders use
  **Pass Through** so their children can blend with artwork below the folder.
  Choose **Normal** to keep those blends inside the folder.
- Right-click a drawing layer for **Monochrome**, **Rasterize Layer**,
  **Convert to Drawing Colour**, or **Transfer to Lower Layer**. Monochrome
  is a reversible display and output setting. Rasterizing and recolouring
  change all drawings in the layer, including unused cels.
- **Transfer to Lower Layer** bakes the visible result into the lower layer
  across the timeline. The upper layer keeps its exposure timing so you can
  immediately draw again. Undo restores both layers in one step.
- To erase through a stack, choose **Eraser → Apply to → All visible layers
  at this frame**. The path preview commits on release. Hidden and locked
  layers are skipped. Edits to a held drawing affect all its exposures.

### Liquid Shapes

Choose **Layer → Add Effect → Liquid Shapes** on a drawing layer or folder.
Try two filled ellipses about 40 pixels across with a 4-pixel gap between them.
Enable **Auto fill** in the Ellipse tool. As you drag the second ellipse,
a bridge blends the two colours. Press Escape to cancel the drag.

- **Blend radius** controls how far nearby shapes influence each other.
- Lower **Threshold** to join shapes across a wider gap. Raise it to separate
  them. Very thin or translucent marks can disappear at high thresholds.
- **Edge softness** controls the transition to transparency.

For animation, put each shape on its own layer, apply the effect to their
parent folder and animate the children. Keep opaque backgrounds outside the
folder. The effect uses the rendered alpha of the entire layer or folder.
Disable it to see the original editable shapes.

## Timing and reviewing animation

### Record a performance

1. Park the playhead at the first frame of the take. Select a visible, unlocked
   layer or use **Peg** to target its parent peg. Set the transform step to 1.
2. Press **Shift+T** for Transform and turn on **Record**. Drag inside the box
   to move or use its handles to rotate, scale or skew. The canvas previews
   the take at the scene frame rate, including pauses.
3. Release to write keys and advance to the final sample. **Esc** or leaving
   the canvas focus discards the preview. Undo removes the entire take.

Recording writes keys even when Animate mode is off. Move records position
only. The other handles record position, rotation, scale and skew. A take
replaces keys on those channels in its range and keeps the starting pose.
Each take is limited to 600 frames or the scene end. Camera and pivot edits
are unavailable while recording. Turn off **Record** for ordinary transforms.

### Playback and review

- Select cells in the Timeline or Xsheet and press **F8** to loop that range.
  Press **Return** to pause or resume. **Animation → Clear Playback Range**
  restores the whole scene and leaves Loop Playback enabled.

- Drag horizontally with **Scrub Frames** to browse the cut. Start with
  Shift held for finer steps. Esc returns to the starting frame. **Pin Current
  Cel** holds one layer's drawing in view while the others advance. Changing
  tools releases the pin. Hover over a cell in the Timeline or Xsheet for
  its thumbnail and frame range.
- **Layer Picker** selects the frontmost drawing at the pointer. Alt-click
  to cycle through overlapping drawings. For camera blocking, turn on
  **View → Camera Path and Fields** to see the path and framing across the cut.
- **Timeline → Split Hold at Playhead** makes an independent copy for the
  rest of a hold. **Split Holds at Midpoints** marks the new copies as
  in-betweens. It processes complete holds in your selection, or the full
  selected columns when no frame range is selected.
- **Extend Previous Cel When Drawing** is off by default. Enable it to fill
  gaps when using Brush, Pencil, Stroke or Shape. The stroke changes the
  previous drawing and **all its exposures**. Undo restores the gap and art.
- **Stretch Cells** changes the length of a selected range and shifts later
  cells on unlocked drawing layers. **Retime Timeline** scales the whole
  active timeline, including locked layers, dialogue, notes and camera keys.
  To change fps without changing the duration, tick **Keep duration**.
  Shortening can drop exposures and combine keys. Undo restores the original.

- **View → Cel References** pins up to eight snapshots from a frame, layer
  or image to the selected drawing. Adjust visibility and opacity independently.
  Shift+L toggles the light table. Snapshots are saved with the project and
  stay out of renders. The longest side is limited to 2,048 pixels.
- In **Onion Skin**, turn on **Ignore peg and camera motion** to compare poses.
  **View → Load Neighbouring Onion Skins** reads an episode containing your
  saved cut. Reload to refresh either adjacent cut after it changes.
- **Layer → Cel Playback** loops a range with an offset, freezes one frame,
  reverses or plays ping-pong. Return to Normal to draw on the original cels.

## Checking values while painting

In **Navigator**, turn on **Greyscale value check** to compare light and dark areas while the canvas stays in colour. The preview follows the current camera and frame. Drag in the preview to pan the canvas. This setting only affects Navigator.

## Editing text

Choose **Text** (Alt+9), click the canvas and type. Press **Ctrl+Enter** to apply or **Esc** to cancel. To revise text, select its layer and art channel, clear any selection and click the lettering with **Text**. Alt-click to start a new object over existing lettering.

With **Keep editable** enabled, text belongs to the current vector drawing. On ordinary bitmap art, WiderPro adds a vector layer above it at the current frame. Masks, selections and bitmap sublayers bake the lettering into the artwork. Turn **Keep editable** off to bake text yourself. Saved outlines preserve the appearance on other machines. Install the original font before revising the text to keep its metrics.

For Japanese text, enable **Vertical (right to left)** and use Enter to start a column to the left. **Tate-chu-yoko** fits an isolated pair of ASCII digits such as `12` into one cell. With **Ruby readings** enabled, type `｜東京《とうきょう》` to place the reading above horizontal text or beside vertical text.

## Working with vector lines

- With **Pencil**, enable **Smart Shape** under Tool Properties. Hold still
  for about half a second to fit a line, quadratic curve or ellipse. Continue
  drawing to return to the freehand path. The option also works on bitmap art.
- In **Smooth Editor**, choose **Pinch line** and drag the nearest line.
  **Size** sets how far the bend extends along the line. The tool adds
  pressure and tilt samples where a straight segment needs to bend.
- Use **Redraw Vector Line** on an open line. Trace the part you want to
  replace. Switch to **Redraw width** to adjust pressure along that section.
- Use **Select** to pick vector strokes, then open **Drawing → Vector Lines**
  to simplify, change brush, width or colour, or connect two open strokes.
  Connecting uses the nearest ends and keeps the first stroke's style.
- **Stroke Modifiers** applies editable thickness, dashes, draw-on timing and
  line boil. Draw-on and boil restart at each exposure. The first frame
  keeps the original line position. Set the interval to 2 to change on twos.
  Raise **Pencil grain** to animate texture on solid-colour strokes during
  holds. Choose a grain size and frame interval. **Reset Modifiers** restores
  the underlying stroke.

## Looping and colouring cels

- In **Onion Skin**, enable **Cycle across first and last frames** to check
  a loop. This temporarily replaces adjacent cut previews. Use **Drawings**
  to skip holds or **Frames** to count each exposure.
- Shift-click with **Dropper** to sample the original colour through the
  onion tint. Enable **Pick colour from onion skin** in **Paint** to sample
  and fill with one click.
- **Layer → Corrections → Match Lines** merges a correction pass onto
  exposed cels. Leave hold splitting enabled to keep untouched frames intact.
  When merging fills, clipped lettering becomes a plain outline.
- **Drawing → Clean Up → Autopaint Lines** colours lines from nearby paint.
  Choose the dominant, lighter or darker colour. Split a vector line first
  if different sections need different colours.

## Texture and lighting

- Choose **Follow colour zone (current colour)** in Effects presets. Adjust
  the RGB tolerance in Paper Texture. Grain follows the centre of each
  visible region, which may shift as regions split or leave the frame.
- Under **Shading**, add **Volume Light**. Choose alpha or luminance for
  relief and set the start and end positions and frames. The light travels
  in a straight line and stays at its endpoints outside that range.

## Painting and tracing

- Choose **HSV wheel** or **HSL wheel** in the Colour Editor. Click a harmony
  marker to switch hues. Click a recent colour to reuse it, or right-click
  the history to clear it.
- On bitmap art, drag **Gradient** across a selection or the camera area.
  Use a gradient swatch for multiple stops. With **Freeform**, switch colours
  between clicks to place up to 64 points. Press Enter to apply or Esc to cancel.
- Choose **Drawing → Colour Adjustments** to map brightness to a gradient,
  threshold to black and white, or invert colours. For an editable version,
  add the corresponding layer effect. The editable map uses two colours.
- In **Guides**, add a figure or curve, or use **Ruler Pen** to draw your own.
  Drag handles with **Guide** to reshape it. Shift-drag to rotate. Turn on
  **Align with Guides** for Brush and Pencil. The last enabled shape or
  special ruler takes priority. Disable it to trace a different ruler.
- For speed lines, use **Radial Lines** and start away from the centre.
  **Concentric Circles** uses the start point to set the radius. **Parallel
  Curves** follows a translated copy through the start point. **Multiple
  Curves** and **Radial Curves** keep the stroke on the nearest displayed copy.

## Colouring rough drawings

Choose **Drawing → Colorize Mask → Add / Edit Colorize Mask**. Draw colour
keys inside the regions you want to fill. Hold Shift for transparent areas
or Alt to erase a key. **Update Colorize Mask** generates bitmap flats on
Colour art. It replaces existing colour paint in the affected area, so
use a selection to limit changes. The key strokes stay editable and are
excluded from exports. Update again after changing a palette swatch.

To finish the entire layer, clear the selection and choose **Convert
Colorize Mask to Colour Art**. This updates all drawings and removes the
keys in one undo step. An oversized drawing stops conversion and preserves
the mask. The solver runs on the UI thread and supports up to 4096 pixels
per side. Gradient swatches use a single representative colour.

## Drawing with rotational symmetry

In **Guides**, add **Symmetry (Rotational)**. Set **Sectors** from 2 to 360,
including the original stroke. Move the centre with the Guide tool and adjust
the angle to turn the rays. The copies rotate around the centre without
flipping the stroke. A rectangle limit checks where the stroke starts.

Pencil and vector Brush show the copies as you draw. Bitmap Brush paints
the copies when you lift the pen, one sector at a time to limit memory use.
Undo removes all sectors together.

## Limiting a guide

Select a guide in **Guides** and enable **Limit to rectangle**. The initial
area uses the selection bounds or the camera rectangle. Adjust X, Y, width
and height in stage coordinates. Start and drag inside to snap. Symmetry
mirrors the whole stroke if it starts inside the area. The rectangle is
saved with the project and exported guide presets.

## Selecting and reshaping artwork

- Press **Q** for Quick Mask. Paint the red selection with the Selection Pen,
  hold **Alt** to erase, and press **Q** again to return to your previous tool.
- **Selection → Select Colour Gamut** matches disconnected areas of the
  colour you click. Adjust tolerance and choose the editing layer, visible
  layers or reference layers. Shift adds, Alt subtracts, and Shift+Alt intersects.
- **Selection → Outline Selection** places an inside, centred or outside border
  on its own layer at the current frame using the current colour.
- **Liquify** reshapes bitmap art. Choose Push, Pinch, Expand or Twirl.
  Hold Alt to reverse the effect. Esc cancels the stroke.
- **Puppet Warp** poses the current art layer. Place pins on the joints you
  want to hold still and drag another pin to move the drawing. Alt-click
  removes a pin. The preview overlays the original until you press Enter.
  Press Esc to discard the pose.

## Managing a project

- **Timeline → Manage Timelines** creates, duplicates, renames and switches
  timelines. Each has its own artwork, camera and timing. Save keeps every
  timeline in the project. Export renders the active one.
- **File → Import → Link Image or Photoshop File** places an image or flattened
  PSD/PSB on a new layer. Use **Layer → File Object** to reload the source,
  choose another file or keep the artwork without the link. Reload replaces
  the linked colour bitmap, including local edits to that bitmap. A saved
  project retains the last imported pixels even if the source disappears.
- **Scene → Change Canvas Size** preserves artwork outside the frame. Choose
  one of nine anchors or use **Crop to Selection**. **Change Image Resolution**
  scales the active timeline proportionally, including hidden and locked art.
  Each operation takes one undo step.
- **Ctrl+Alt+S** saves the next available numbered project, such as
  `cut_001.wpro`, and continues editing that file. Untitled projects first
  ask for a filename. If a project fails its integrity check, open a backup
  or an earlier numbered save.

## Replacing part of a bitmap

Select the area to remove, leaving some nearby texture unselected on the
same bitmap. Choose **Drawing → Bitmap Filters → Content-Aware Fill**.
The fill works inward from the edges, matching nearby colours and transparency.
Feather the selection for a soft boundary. Cancel leaves the drawing unchanged.
Undo restores the original pixels on every frame holding that drawing.

The fill works best on small gaps and repeating textures. It cannot reconstruct
missing objects. Use an unlocked bitmap with alpha unlocked, up to 16 megapixels
and 32,768 pixels per side. Select at most one megapixel at a time.

## Animate import and timelapse

- **File → Import → Adobe Animate** opens [modern ZIP FLA and XFL projects](docs/ANIMATE-IMPORT.md)
  as layered raster cels. Review warnings before importing. Scripts never run.
- **File → Timelapse Recording** starts a [local recording](docs/TIMELAPSE.md)
  only when you choose **Start recording**. Export to APNG or GIF before
  changing projects or quitting. The take is temporary.

## Sharpening and export

- In **File → Export Current Frame as Image**, choose **Single frame (lossless WebP)** to
  keep transparency or **Single frame (BMP)** to flatten onto the scene background.
  Both formats support up to 64 megapixels. WebP requires libwebp and
  allows up to 16,383 pixels per side. BMP allows up to 32,768.
- Enter a **Preset** name and click **Save** to reuse output settings.
  Paths, frame ranges, background execution and studio checks stay specific
  to the current export.
- Under **Watermark**, enter text, choose a corner or the centre, then set
  colour and opacity. Leave the text empty to disable it. Marks appear on
  flattened output only. The source artwork, layered PSD and cel exports
  stay unchanged.

- To restrict a layer effect to part of the image, choose **Layer → Filter Mask →
  Add Filter Mask (Paint Area)** and paint where the effect should appear.
  Use **Paint Filter Mask** to switch back to editing artwork. Each effect
  can have its own mask, shared across frames.
- To fill empty timesheet cells, use [Scan into Cells](docs/SCAN-TO-CELLS.md)
  with a Windows TWAIN scanner or [Camera Line Test](docs/CAMERA-CAPTURE.md)
  with a webcam. Both commands are in **Timeline**.
- On bitmap art, choose **Drawing → Bitmap Filters → Sharpen** for a small
  edge boost. **Unsharp Mask** also lets you set radius and threshold.
  Both preserve alpha and follow feathered selections.
- **File → Export** supports [animated WebP and APNG](docs/ANIMATED-IMAGES.md).
  Select the frame range, transparency and loop setting before exporting.
- **Timeline → Export Timesheet as CSV** writes the [editable exposure grid](docs/TIMESHEET-CSV.md)
  including held drawings, empty cells, dialogue, marks and notes.

## Graphics and playback

Open **Preferences → GPU & Performance** to check the detected adapters,
canvas backend and cache budgets. Restart after changing rendering settings.
Automatic mode keeps the CPU path when no suitable device is detected.
Set `WIDERPRO_CPU_ONLY=1` before launch to recover from driver problems.
Hardware MP4 encoding has its own setting and needs a compatible FFmpeg
installation. See the [GPU guide and Windows checklist](docs/GPU-PERFORMANCE.md).

## Connect an assistant or another program

Open **Window → Connected Apps (MCP)** and turn on **Apps on this computer may use
WiderPro**. No key is needed on the same computer. For a chat application on the internet,
turn on the second switch: WiderPro makes an address and shows a code to sign in with.
[Setup and examples](docs/MCP.md)

A connected app can see and change the open projects, so use one you trust. Two things
stay with you: agreeing to recordings, and deciding who has access.

**Window → Training Data** controls separate, optional recording on this computer.
Recordings are unencrypted. Review artwork and notes before you share exports.

## Supported platforms

| Platform | CPU | Package | Built on |
|---|---|---|---|
| Windows 10/11 | x64 | `.zip` (portable) | `windows-2025` |
| Windows 11 | ARM64 | `.zip` (portable) | `windows-11-arm` |
| macOS 12+ | Apple Silicon + Intel (universal) | `.dmg` | `macos-15` |
| Linux (glibc 2.35+, e.g. Ubuntu 22.04+) | x86_64 | `.AppImage` | `ubuntu-22.04` |
| Linux (glibc 2.38+, e.g. Ubuntu 24.04+) | ARM64 | `.AppImage` | `ubuntu-24.04-arm` |

Every push to `main` builds the Windows and Linux packages on GitHub Actions. Download them
from the run's **Artifacts** section on the [Actions tab](../../actions). The macOS package
is paused at the moment and built only on request. Pushing a tag such as `v0.1.0`
also publishes them as a GitHub Release.

Builds are not code-signed yet:
- **macOS:** right-click the app and choose **Open** the first time.
- **Windows:** in the SmartScreen warning, choose **More info → Run anyway**.

## Building locally

### Requirements

- CMake 3.22 or newer
- A C++20 compiler: MSVC 2022, Xcode 15+ (Apple Clang), or GCC 11+ / Clang 14+
- Qt 6.5 or newer (CI uses **6.8.3**). Install it with the
  [Qt Online Installer](https://www.qt.io/download-qt-installer-oss) or
  [aqtinstall](https://github.com/miurahr/aqtinstall), e.g.
  `aqt install-qt linux desktop 6.8.3 linux_gcc_64 --archives qtbase qtsvg icu qtdeclarative --modules qtmultimedia`
  (omit `icu` on Windows and macOS). Webcam capture requires Qt Multimedia
  6.8 or newer. Pass `-DWIDERPRO_CAMERA=OFF` to build without it.
  The optional canvas presenter uses Qt Quick Widgets 6.8 or newer.
  Pass `-DWIDERPRO_GPU=OFF` to omit the presenter. Vulkan detection
  requires Vulkan headers at build time.

### Build, test and run

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<compiler>
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

(Give `--parallel` a job count: with Makefiles a bare `--parallel` starts unlimited jobs.)

The app is then at `build/src/WiderPro` (Linux), `build/src/WiderPro.app` (macOS) or
`build/src/Release/WiderPro.exe` (Windows).

You can also open `CMakeLists.txt` directly in **Qt Creator**, **CLion** or **Visual Studio**.

### Packaging

Configure distribution builds with `-DWIDERPRO_BUNDLE_WEBP=ON` before building.
This requires a C compiler and downloads a checksum-pinned libwebp source archive.
For offline builds, see [codec deployment](docs/ANIMATED-IMAGES.md#runtime-and-deployment).

| Platform | Command |
|---|---|
| Linux | `scripts/package-linux.sh build /path/to/Qt/6.8.3/gcc_64 packages` |
| Windows / macOS | Configure with `-DWIDERPRO_DEPLOY=ON`, then `cmake --install build --config Release --prefix install` |

On Windows and macOS the install step copies Qt's libraries next to the app
(`windeployqt` / `macdeployqt`). See `.github/workflows/build.yml` for the exact steps CI uses.

## Project layout

```
CMakeLists.txt            Top-level build (version number lives here)
src/                      Application code (layout and rules: docs/ARCHITECTURE.md)
  core/ geom/ guides/     Data model, geometry, drawing guides (no widgets)
  render/                 Renderer, effects, generators
  canvas/                 Camera view, render caches
  tools/ panels/          Tools and dockable panels (self-registering)
  io/                     Project files, import/export, studio formats
  app/                    Main window, shell (pages, palette, radial menu), preferences
  widgets/                Reusable widgets
rust/                     Rust crates: effects, undo, project files, brushes, 3D, sound...
tests/                    Qt Test unit tests (run headless)
docs/                     Architecture, design, roadmap, performance plan, research
resources/
  icons/                  App icon (SVG source + PNG)
  windows/                .ico and version-info resource
  macos/                  .icns
  linux/                  .desktop entry
scripts/package-linux.sh  Builds the AppImage
.github/workflows/        CI: build, test and package for every platform
```

## Licensing note

The source can be read by everybody, but a licence has not been chosen yet. Qt is linked
dynamically and its libraries ship as separate files.
