# Colour tools

## Choosing and mixing

Open the sliders in **Colour** and choose a model. Lab and LCh use the D65 white point. The older cylindrical model is labelled OKLCh. In CMYK the common amount of cyan, magenta and yellow is taken out as black. This has no ink or paper profile. Black alone is used for pure black. Several ink recipes can give the same RGB.

**View → Print Preview (Estimate)** shows a conservative estimate over the canvas. The warning button above the sliders picks the nearest colour in the same range. This assumes a black point of 16, paper white of 245 and a maximum channel difference of 184 on the 8-bit RGB scale. It minimises squared RGB error within those bounds. It cannot predict a specific press or embed a printer profile.

**Colour Neighbours** has three pages.

- **Corners** interpolates the four chosen colours. Click a cell to pick it.
- **Near** changes the current colour along two HSV axes of your choice.
- **Mix** lays down the drawing colour with the brush. Pull the knife through two colours to blend them, then pick with the right button or **Pick**. Undo covers the last 16 pad edits, including clearing. The pad is saved in the program settings. Mixing interpolates optical densities with an extra green overlap for blue and yellow. It is an approximation.

The **Dropper** samples a square of 1, 3, 5, 11, 31 or 101 stage pixels. It averages linear light weighted by alpha. A single vector pick can keep the swatch link. Choose the current layer, all layers, artwork excluding drafts and locked layers, or reference layers. Onion skins are a separate fallback. **Pick from screen** needs mouse capture and desktop pixel access. Press Escape to cancel.

## Filling

Use **Paint** and choose **Connected area**, **All similar colours** or **Outside**. Set **Drag** to **Tolerance** and pull sideways to adjust the threshold while previewing. Release to commit once. Bitmap tolerance limits the average absolute difference across the four premultiplied channels. Gap size is set in view pixels. Hover to see helper marks where short horizontal or vertical breaks are bridged. Darkest-pixel mode follows increasing ink density under an edge. It works best with dark lines on light or transparent ground. Diagonal breaks, tight spaces and very noisy lines can fool the test.

Bitmap outside fill starts on matching border pixels. Vector outside fill uses the camera as its limit. A vector click on an existing fill can recolour all similar fills, respecting protected swatches. On unpainted vector art the all-similar and outside masks are traced into editable paths at up to 4096 pixels on the longer side. Connected vector fills keep the original boundary solver and show nearby open tips. Darkest-pixel detection is for raster lines.

## Changing a picture

These commands in **Drawing** use the active bitmap art slot of the current drawing, including its held exposures. They preview over the canvas. Click outside the card to cancel.

- **Take over Colours** accepts a reference picture from disk or a file drop. Statistics match channel means and spreads. Palette also pulls colours towards frequent reference colours. Strength controls the blend. Skin and dark-line protection use RGB thresholds and can miss unusual lighting. The new layer option creates a raster copy above the original. Turn it off to replace the active bitmap.
- **Propose Shade** blows each flat area up like a balloon: a circle becomes a ball, a sleeve a rounded form. The light falls on these forms from the chosen angle, which runs clockwise from the right. Choose one or more steps, or a soft border. The paper, lines and specks get no shade. It makes separate Multiply and Screen layers. Textured areas may need cleaning first.
- **Colour to Transparent** removes a chosen backdrop, retaining soft edges. The existing **Colour to Alpha** layer effect uses the same calculation with adjustable clear and solid thresholds.

The commands process the whole art slot. They do not clip to a selection. Input is limited to 40 million pixels for the cards, 64 million for a reference picture. Working images, previews, the original and the undo history all use memory.

## Measuring

Run `RAYON_NUM_THREADS=4 cargo run --release --locked -p wp-colour --example fill` from `rust/`. The generated 3840 × 2160 opaque picture has a single vertical barrier. Four runs on Linux x86-64 with a two-CPU quota took 52.8, 48.0, 25.6 and 18.1 ms. Peak child RSS was 41,568 KiB. These figures cover the contiguous mask, without gap closing, canvas compositing or undo. The first run exceeded the 50 ms goal. Four dedicated cores and the full editor's peak memory remain unmeasured.

## Interface gallery

The Qt test draws the sample artwork and captures the widgets. To regenerate these pictures, set `WP_COLOUR_SHOTS` to an output directory when running `tst_colour_tools`.

| Lab | LCh | CMYK |
| --- | --- | --- |
| ![Lab sliders and nearest printable colour](colour/Lab.png) | ![LCh sliders](colour/LCh.png) | ![CMYK sliders](colour/CMYK.png) |

| Corners | Near | Mix |
| --- | --- | --- |
| ![Four chosen colours and their blends](colour/corners.png) | ![Variations in hue and value](colour/near.png) | ![Blue and yellow mixed with the knife](colour/mix.png) |

| Paint | Dropper |
| --- | --- |
| ![Fill, gap and drag choices](colour/fill.png) | ![Source, sample size and screen pick](colour/dropper.png) |

**Dragging the tolerance** shows a preview of the fill. The short blue mark at the top of the rectangle indicates the break in the line.

![Paint preview and gap guide](colour/gap.png)

**Dropper** shows the magnified pixels beside the averaged colour.

![Dropper at the edge of an outlined circle](colour/loupe.png)

**Print Preview (Estimate)** brings the picture into the estimated printable range.

![Print preview on the canvas](colour/print.png)

**Take over Colours** with a purple reference picture and protected dark lines

![Colour matching card over the artwork](colour/drawing.takeColours.png)

**Propose Shade** with two steps and light from the upper right

![Shade and light preview](colour/drawing.shade.png)

**Colour to Transparent** with white chosen as the backdrop

![Transparent areas shown on a checkerboard](colour/drawing.colourTransparent.png)
