# Importing Adobe Animate artwork

Use **File → Import → Adobe Animate**. Select a modern ZIP-based FLA, a plain XML XFL, an uncompressed project’s .xfl marker or its DOMDocument.xml. Keep LIBRARY and bin alongside the manifest. For older binary FLA files, save an uncompressed XFL project from Animate first.

Review the dimensions, timing and warnings before accepting. Import adds layers above existing art and adopts the stage size, background and frame rate. A shorter cut keeps the existing length unless you explicitly choose to trim. Undo restores the previous document in one step.

## Fidelity

- Scenes are placed consecutively. Each drawing layer keeps its name, order, lock state and effective visibility. Exposures start at the authored keyframe. Holds share the drawing and gaps are blank.
- Artwork becomes cropped RGBA bitmap cels. Affine instance and group matrices, alpha multipliers and basic graphic symbol playback are baked into pixels. Pixels outside the stage are clipped. Nested symbols are flattened. Simple solid fills and strokes support straight and quadratic XFL edges. Complex contours, disconnected or reordered edges, gradients, bitmap fills, variable strokes and other shapes can differ or be omitted.
- Use package-local PNG or JPEG assets for reliable exchange. BMP and first-frame GIF depend on Qt image codecs. The importer also accepts standard images in bin and the common 03 05 four-byte ARGB lossless bitmap layout. Other proprietary bitmap variants can fail. Missing referenced bitmaps or symbols abort the import. Symbol XML is keyed by its library path without the .xml extension.
- Folders are flattened. Masks, guides, text, sound, video, blend modes, filters, colour effects, scripted playback, motion paths and tween interpolation are unsupported. Tweens use key poses. Movie clips do not run an independent clock. Convert text to simple shapes and bake complex animation to keyframes or image sequences before import.

## Input handling

No scripts are evaluated. The reader uses XML attributes and local raster assets only. It never launches Animate, resolves network sources or extracts archive entries to disk. DTDs, external paths, traversal, symlink escapes, cyclic symbols and inconsistent frame ranges are rejected. ZIP entries used for import must be stored or DEFLATE compressed and pass length and CRC checks. Encrypted archives, ZIP64, SWF and legacy compound binary FLA are unsupported.

Limits include 512 MiB archives, 16 MiB document XML, 256 MiB of referenced package data, 100,000 frames, 4,096 layers, 10 million layer-frame cells, 64 million decoded asset pixels, 64 million stored cel pixels and 512 million pixels of raster work including stage renders and bitmap opacity adjustments. The stage must be 16–16,384 pixels per side within 64 megapixels and 1–120 fps. Split larger cuts before importing.
