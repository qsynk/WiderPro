# Animated PNG and WebP

Choose **File → Export** and select **Animated PNG (APNG)** or **Animated WebP (lossless)**. Choose a frame range, scale, transparent background and whether to loop forever. Turning off looping plays the range once. The loop preference is shared with GIF. Each exposure becomes one full replacement frame, including holds and blanks. Export uses the usual scene renderer and supports background jobs. Cancellation between frames discards the temporary file. These single-file exports cannot resume.

## Runtime and deployment

- APNG uses the Qt PNG writer for individual RGBA frames. Keep PNG support in QtGui or deploy its PNG writer if built as a plugin. No patched libpng or FFmpeg is needed.
- Animated WebP loads the standalone **libwebp** shared library through QLibrary at runtime. It needs the C exports `WebPEncodeLosslessRGBA` and `WebPFree`. The Qt WebP plugin alone may statically embed these without exposing them. Missing support produces an actionable error and leaves APNG available.
- Package the correct CPU architecture, transitive dependencies and license notices. On Linux provide `libwebp.so.7` or `libwebp.so` on the loader path. On Windows deploy `libwebp.dll`, `libwebp-7.dll` or `webp.dll` beside WiderPro. On macOS provide a matching signed dylib in Frameworks and ensure the loader can resolve it. Dynamic lookup can escape automatic dependency scanning. Test the installed app on each target. This branch makes no packaging changes.

Both outputs are 8-bit lossless RGBA. Invisible RGB under zero alpha can be discarded. Limits are 64 megapixels per frame, 32,768 pixels per side for APNG, 16,383 for WebP, and 1–1,000 fps. WebP also has a roughly 4 GiB RIFF limit. The exporter rounds cumulative frame boundaries to 1/60,000 second for APNG and milliseconds for WebP. Some players clamp very short delays. Full frames favour reliable transparency over small files.

## Independent decoder check

With a built test executable, libwebp available and Python Pillow with WebP animation support installed, run the following from the repository root. A fresh output directory prevents stale files from passing verification.

```sh
out=$(mktemp -d)
WP_ANIMATION_DIR="$out" ctest --test-dir build -R '^tst_animated_images$' --output-on-failure
python3 tests/check_animated_images.py "$out"
```

The C++ test also checks the missing-codec error path on installations without libwebp. The independent check requires both formats.
