# Character Rig

## Bend an arm

1. Choose an unlocked drawing layer or folder. Select **Character Rig** in the animation tools. Its controls are also available as a dockable panel.
2. In **Rest**, click the shoulder, elbow and hand in order. Each pair of clicks defines a bone. Click an existing tip to branch from it or Shift-click to start another chain. Drag a root or tip to adjust the rest drawing's joints. The tool shows the source drawing while you do this.
3. Move the playhead and choose **Pull**. Drag the hand. Try **Reverse bend** if the elbow points the wrong way. **Links** controls how far back up the chain the pull goes. **Stretch** lets a short arm reach further. **Turn** moves one joint.
4. **Key Pose** records all current joint turns. Drag a key on the layer row to move it. Function Curves lists joint turns by name in degrees. A first turn after frame one also records the starting value on frame one.
5. Untick **Rig on** to compare with the original. The drawing and its exposures stay editable. Undo reverses a drag or brush stroke in one step.

Use **Reach** under **Joint settings** to adjust how much of the shape follows a joint. A gap between arm and body needs to be visible at mesh resolution. If they touch, choose **Weights**, choose a joint, then paint on the source drawing. Alt or a pen eraser holds the painted area still. The size starts from the brush size. **Reset Weights** clears the overrides for this rig.

## Feet, hair and cut-outs

- To plant a foot, place it on the first frame, choose **Through frame** and press **Pin Here**. Both end frames count. **Remove Pins** clears the chosen tip's pins.
- To swing a ponytail, extend a chain from a moving joint. Enable **Swing** on the trailing joints. Move a tip in Rest to change its length. Stiffness pulls towards the keyed pose, damping removes speed, gravity acts down the drawing and wind acts across it.
- For separate pieces, put the rig on their folder. Select a child and use **Attach** to choose its joint. It follows rigidly. **Bend with folder** restores soft binding. On the folder, key **Draw order** to bring a piece forward at higher values. On a drawing with several substitutions, **Drawing** sets the current exposure.
- **Copy turn** takes a previous joint's local turn. **Look at** points at a previous joint's tip. Only earlier joints can be targets, to avoid cycles.
- Under **Poses**, give the pose a name and save it. Move to another frame and use the first pose, or choose two names and drag **Blend**. **Mirror turns** reverses the sign of the angles. Poses store turns only. Mirroring does not exchange named left and right limbs.
- Make a symbol from the rigged layer or folder. Its symbol package carries the joints, keys, painted overrides, pins and named poses to another project. See [connected app commands](MCP.md#character-rigs) for the script forms.

## Evaluation and limits

The Qt-free `wp-rig` crate uses the workspace's locked libm and Rayon dependencies. Coordinates are local to the drawing or rig folder. The ABI takes radians, zero-based frames, consecutive parent-first bones and non-overlapping buffers. Each call returns one for success or zero for invalid input. The optional project fields are `rig` and `rigidJoint`. Rig changes through Document produce fresh evaluation caches. A project without a character rig emits neither field.

- A rig accepts up to 512 joints, 1,024 pins, 1,024 poses and 100,000 brush dabs. Key and pin indices are bounded by 100,000. Rest endpoints define length. Limits clamp local turns between −180° and 180°.
- The solver uses the cosine rule for two connected links. Longer or offset chains use up to 40 passes of cyclic coordinate descent. Bend direction seeds a straight long chain. Unreachable goals, clamped turns and competing pins may leave a gap. Pins run in list order and hold positions in rig space. A transform of the whole rig moves the pin too.
- Swing advances from frame zero using a fixed 1/24 s step per animation frame and caches up to 96 evaluated frames. It responds to keyed joint motion in rig space. Changing the scene frame rate changes its apparent speed. A distant uncached seek can require replaying all preceding steps.
- A four-neighbour flood through occupied mask cells chooses up to two influences. A normalised half-angle blend preserves the radius around a shared elbow. The longest side has up to 160 cells, typically at least four drawing units across. Fine gaps can disappear and a bone missing the paint may have no influence. Painted dabs replace the local binding with one joint or a stationary patch.
- The shared mesh maps subdivided stroke centre lines without scaling their widths. Filled paths are flattened and subdivided. Tight curves and extreme folds can show facets. The source paths remain intact. The whole-cel bitmap path uses matching triangles and disjoint output bands. Straight RGBA uses 8 or 16 bits per channel. The Qt path accepts native premultiplied surfaces directly. The visible destination is clipped with a small margin. A single output above 64 million pixels or about 32,768 pixels on a side falls back to the source.
- Folder binding acts on immediate drawing children. Prefer uniform scaling for a deforming child. Function Curves edits one joint's rotation at a time. The timeline moves all coincident transform and rig keys on that layer. Stretch and stacking are stored as scale and depth channels internally.
- Thumbnail jobs use worker copies. The canvas still waits for the visible mesh and swing evaluation. Long seeks, large paint histories, complex art or many simultaneous rigs can exceed one frame. Cross-processor bit equality of complete Qt-rendered frames has not been established.

## Checks and measurements

Run the following with a Release build. Create the picture directory first. The optional benchmark uses one warm-up and 21 measured calls to the complete drawing bend, including mask generation, binding and mesh rasterisation. It excludes compositing the scene and displaying the result.

```sh
mkdir -p build/rig-pictures
QT_QPA_PLATFORM=offscreen WIDERPRO_TEST_SETTINGS=1 RAYON_NUM_THREADS=4 \
  WP_RIG_PICTURES=build/rig-pictures WP_RIG_BENCH=1 build/tests/tst_rig
(cd rust && cargo test --locked -p wp-rig -p wp-ffi)
```

The Qt test paints an original 560 × 480 character, raises a hand and swings the ponytail. Compare `rest.png`, `half.png` and `pull.png`. The raised hand reached the requested pixel. A 30-pixel-radius disc following the elbow contained 2,116 painted pixels at rest and 2,156 bent, a 1.9% increase. A pixel counts if any colour channel differs from the paper by more than 20. The test allows 4% for this example. The Rust test also checks the area of a small equal-weight patch at a shared pivot. Neither result guarantees area preservation for arbitrary folds.

On Linux x64, GCC 14, Qt 6.8.3, Release with C++ optimisation level 1 and optimised Rust, five fresh test processes gave the following results. The workspace had a two-CPU quota and four Rayon workers. The test used an opaque 1920 × 1080 premultiplied bitmap, 20 connected joints of length 86, reach 110 and a 12° turn at joint 11.

| Run | Fastest ms | Median ms | Slowest ms |
| --- | ---: | ---: | ---: |
| 1 | 7.15 | 8.44 | 32.53 |
| 2 | 6.87 | 7.88 | 30.02 |
| 3 | 6.89 | 8.40 | 30.85 |
| 4 | 7.77 | 9.71 | 35.84 |
| 5 | 7.30 | 8.88 | 32.15 |

The largest process peak was 57,520 KiB (56.2 MiB), measured with Linux child-process maximum RSS for the isolated fullHD test, including Qt and the images. The median of the five medians was 8.44 ms. The 10 ms target on a dedicated four-core machine still needs verification. The runs include occasional slower frames.

## What comes next

1. Profile long jumps in `Rig::at` with multiple swinging chains. The last 96 frames are cached, but a backward seek outside that window replays from the start. Add cancellable worker preparation and checkpoints while keeping out-of-order queries identical. Test scene-rate changes and whole-folder motion. The current fixed step is 1/24 second per frame in rig space.
2. Test native Windows and ARM64 builds and repeat the 20-joint benchmark on a dedicated four-core system. Verify the slowest frames and memory use on several concurrent characters. Compare page, onion, export and nested symbol pictures against direct renders across backends, especially with scaled parents and overlapping clip groups.
3. Stress thin outlines and narrow gaps in the binding mask. Improve curve refitting and feathered weight painting. Add controls for jointly editing several rotation curves, reach keys and draw-order channels. Consider paired left and right joint names for mirroring.
4. Test competing pins across branches and a moving parent. Pins currently use rig-local positions and solve consecutively. Preserve the existing file fields if introducing stage-space pins.
