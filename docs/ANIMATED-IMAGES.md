# Animated PNG and WebP

Choose **File → Export** and select **Animated PNG (APNG)** or **Animated WebP (lossless)**. Choose a frame range, scale, transparent background and whether to loop forever. Turning off looping plays the range once. The loop preference is shared with GIF. Each exposure becomes one full replacement frame, including holds and blanks. Export uses the usual scene renderer and supports background jobs. Cancellation between frames discards the temporary file. These single-file exports cannot resume.

## Runtime and deployment

- APNG uses the Qt PNG writer for individual RGBA frames. Keep PNG support in QtGui or deploy its PNG writer if built as a plugin. No patched libpng or FFmpeg is needed.
- All five CI packages use `-DWIDERPRO_BUNDLE_WEBP=ON`. CMake downloads libwebp 1.6.0, verifies SHA-256 and builds a static encoder for the target architecture. No WebP DLL, plugin or system library is needed in those packages. CMake installs the COPYING and PATENTS notices with the app. This option defaults to the initial value of `WIDERPRO_DEPLOY`.
- For offline packaging, also set `-DFETCHCONTENT_SOURCE_DIR_WP_WEBP=/absolute/path/to/libwebp-1.6.0` to a verified extracted source directory. The local override bypasses CMake's download and hash check.
- With bundling disabled, the app looks for a standalone library exposing `WebPEncodeLosslessRGBA` and `WebPFree`. Provide libwebp on the loader path or a matching DLL beside WiderPro on Windows. A Qt image format plugin alone may lack these exports. APNG remains available when WebP is missing.

Both outputs are 8-bit lossless RGBA. Invisible RGB under zero alpha can be discarded. Limits are 64 megapixels per frame, 32,768 pixels per side for APNG, 16,383 for WebP, and 1–1,000 fps. WebP also has a roughly 4 GiB RIFF limit. The exporter rounds cumulative frame boundaries to 1/60,000 second for APNG and milliseconds for WebP. Some players clamp very short delays. Full frames favour reliable transparency over small files.

## Independent decoder check

With a built test executable, libwebp available and Python Pillow with WebP animation support installed, run the following from the repository root. A fresh output directory prevents stale files from passing verification.

```sh
out=$(mktemp -d)
WP_ANIMATION_DIR="$out" ctest --test-dir build -R '^tst_animated_images$' --output-on-failure
python3 tests/check_animated_images.py "$out"
```

The C++ test also checks the missing-codec error path on installations without libwebp. The independent check requires both formats.
