# Turn into Vector Lines

Choose an unlocked drawing layer and **Drawing > Turn into Vector Lines…**. The preview shows the current drawing over a dimmed canvas. The last button creates editable vector layers above the source and hides the entire source layer, including untraced drawings. Undo once to restore it. Cancel discards the batch even if some drawings are ready.

- **Apply to** traces the current drawing, the raster selection on it (at least half selected), or every named drawing including holds and unexposed drawings. The four main art slots keep their positions, pixel scales and layer transform. Extra sub-layers, existing vectors, effects and masks stay on the source.
- **What** chooses centre lines, flat areas or both. On transparent art, coverage below 96/255 is ignored. On opaque scans, light neutral paper is estimated in 32-pixel tiles. Lines use an approximate edge distance for pressure. Areas group equal RGB values into odd-even paths, including holes.
- **Detail** reduces the fitting tolerance from 2.25 to 0.25 source pixels. **Smoothness** softens small bends. Set it to zero for straight segments. **Close gaps up to** joins facing tips of the same colour. **Ignore specks below** removes small connected components by pixel count.
- **Line width** keeps pressure or uses each stroke’s maximum throughout. **Colours** samples the drawing, uses the current colour or splits the result into layers. Separate lines use coarse colour bins during thinning. The output uses opaque sampled colours. Clean flat inks work best. Shading and antialiasing on paper may produce many small regions.

The worker checks cancellation between bitmaps and during path delivery. A running engine pass can finish in the background. A failed or stale job leaves the document unchanged. The engine accepts up to 40 million pixels per image, at most 65,535 on either axis. It limits complexity including 100,000 strokes, two million centre samples, 1.5 million boundary corners and 4,096 fill colours. The command allows 128 output layers. At a crossing each line goes on in its own direction, so that a cross gives two lines and not four pieces; short hairs beside thick lines are left out. Lines with sharp bends are drawn straight from point to point, all others as a curve. Inspect crowded crossings and pale scans before discarding the bitmap.

## Measurements

Run `RAYON_NUM_THREADS=4 cargo run --locked --release -p wp-trace --example measure` in `rust/`. Append `-- a3` for the large case. The example generates opaque white paper with five-pixel black zigzags, one every 64 rows. It times the engine alone with default line settings.

| Pixels | Two runs | Peak process RSS |
| --- | --- | --- |
| 1920 × 1080 | 59 ms, 127 ms | 16 MB |
| 4961 × 7016 | 821 ms, 686 ms | 213 MB |

Linux x86-64, release Rust, on a four-core machine that was compiling at the same time. Peak RSS includes the input and was measured with the child process resource counters. A quiet machine, other architectures, dense drawings and end-to-end editor memory remain unmeasured. The editor also holds the original bitmap, RGBA conversion, vector output and preview.
