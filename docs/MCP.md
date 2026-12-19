# Local MCP drawing and animation

WiderPro accepts drawing instructions from an external MCP client. The client
provides artwork and motion instructions. WiderPro draws and renders them.
No model is installed or trained. A connected client can read project images
and layer names, edit the scene and send information to an external service.
Use a trusted client and check its data handling before sharing a project.

## Choose a transport

For a URL and bearer token, open **Window → MCP Settings → HTTP** and
follow the [Streamable HTTP instructions](MCP-HTTP.md). Both transports
operate on the same open project and have independent Stop controls.

## Connect with stdio

1. Open the intended project in WiderPro. Choose **Window → MCP Settings**.
2. Click **Start local access**, then **Copy configuration**. Close the
   dialog to continue drawing. Access stays on for this project.
3. In a desktop client that supports stdio, merge the copied `widerpro` entry
   into its MCP server configuration. Preserve its other servers. If the
   client uses a form, enter the copied command and each argument separately.
   Restart the client connection and look for **MCP connected** in WiderPro.
4. Ask the agent to call `wp_get` and describe the current scene before
   making edits. Click **Stop** in the status bar to disconnect. A new start
   generates a new name, so copy the updated configuration before reconnecting.

There is no TCP port or URL in this transport. The client launches
`widerpro-mcp` on the same computer and communicates over stdin and stdout.
The helper connects to a local Unix socket or Windows named pipe. Installed
Windows and Linux builds keep the helper beside WiderPro. macOS keeps it in
`WiderPro.app/Contents/MacOS`. The Linux AppImage configuration launches the
image with `--mcp-stdio` followed by the connection name, so it keeps working
outside the temporary mount. A typical desktop configuration looks like this.

```json
{"mcpServers":{"widerpro":{"command":"/path/to/widerpro-mcp","args":["CONNECTION_NAME"]}}}
```

Alternatively start `WiderPro --mcp CONNECTION_NAME --minimized` with a fresh,
random connection name (8–64 ASCII letters, digits, underscores or hyphens).
Omit `--minimized` to watch the canvas. Use a trusted local machine. Local
sockets are restricted to the current user where the platform supports it.
Other processes under that account may be able to discover a connection name.
One client connects at a time. **Stop** in the status bar disables the listener.
Resetting the document also ends access. Disconnecting the helper alone leaves
the listener available until stopped. Save completed art in the desktop app.

The adapter uses newline-delimited JSON-RPC and MCP 2025-11-25. It forwards
requests serially, up to 512 KiB each. Desktop command requests and persistent settings edits require local confirmation. No shell or direct filesystem API is exposed.

## Short client reference

| Tool | Arguments and result |
| --- | --- |
| `wp_do` | `script`, optional `rev` string from the previous reply (omit the r prefix). Returns stroke count, layer ID, last frame and new revision. |
| `wp_get` | `what` is `scene` (default), `layers` (16 per page) or `frame` (current Line vector stroke count). |
| `wp_see` | `frame`, `count` 1–8, `step` and `size` 64–1024. Returns one PNG strip without moving the playhead. Defaults to one current frame at 512 px on the long edge. |
| `wp_help` | Omit `topic` for WPL. Use `desktop` or `settings` for controls, `tools`, `panels`, `brush`, `cmds layer.`, `fx`, `gen` for IDs. Append ` @N` to continue a page. |
| `wp_log` | Most recent successful script, or first after `since`. Last 16 scripts held in memory for this connection. Pages are 512 characters, with `more N` indicating the next `offset`. |

One call to `wp_do` draws on one layer, starting at the current frame. Each
batch is one undo step. Validate the revision before retrying an interrupted
write. No automatic retry or cancellation within a batch. The UI processes
events between batches. Use small batches for interactive drawing.

## WPL

Send one operation per line. Use `ly+ Name` for a new vector drawing layer
or `ly 123` for an existing layer ID (omit the L prefix). Omitting the layer
uses the current layer. WPL draws on Line art and preserves separate cells
even when Extend on Draw is enabled. Appends to single-exposure drawings.
Held cells, locked or hidden layers, retimed or linked layers, masks,
sub-layers and active selections are protected. Normal scene guides still apply.

- `len 720` extends the timeline. Set 24 FPS in the project for 30 seconds.
- `fr 1` selects the first frame. `+` starts the next independent frame.
- `grid 4000` changes the coordinate grid for this batch before drawing.
  Default 1000. Camera top left is (0,0), bottom right is (grid,grid).
- `sz 4` sets pencil size in stage pixels. `col #20304a` sets RGB.
  Defaults are 3 pixels and the current colour. Style resets per request.
- `P x y ...` draws a full-pressure path. `S x y p ...` uses pressures
  0–9. Lowercase `s` uses an absolute first point then dx, dy and pressure.
- `C x y p cx cy cx cy x y p` draws a cubic segment with two controls.
  Append seven numbers per additional segment. Each segment is sampled
  in 24 steps and fed to the same pencil as straight paths.
- `> dx dy` redraws the preceding frame's paths from this batch on the next
  frame. Give one pair per point for deformation. `* N dx dy` repeats N times.
- `@ dx dy index dx dy ...` moves the drawing and adds sparse point offsets.
  Points are numbered from 1 across all paths, including cubic handles.
- `T dx dy channels : samples` redraws one frame per sample row. Each channel
  is an axis (`x` or `y`), optionally followed by increasing, comma-separated
  point indices. Samples are signed deltas from the **previous frame**.
  Global movement and overlapping channels add. There is no interpolation
  across frames. Each completed path is a new editable stroke.

Example with four distinct drawings. The overall path moves right 4 units
each frame. The second point moves an extra 8, −12 and 4 units vertically.

```text
ly+ Wing
fr 1
sz 6
P 100 500 220 390 340 500
T 4 0 y2 : 8 -12 4
```

Scripts are validated before mutation. A script error includes its line
number. Batches are bounded to 65,536 characters, 4,096 strokes and 32,768
sample points, with smaller limits for raster undo memory and individual
frame groups. Use fresh absolute paths at the start of the next batch.

## Reproduce the line test

Run `ctest --test-dir build -R '^tst_agent_' --output-on-failure`, then
`python tests/check_mcp.py build/src/WiderPro build/src/widerpro-mcp /tmp/wpl-run`.
Adjust binary paths for your platform. The latter starts disposable offscreen
GUI processes with the real stdio helper. It draws a simple 720-frame bird
flight with four paths per frame in six calls, compares every eight-frame
preview strip and writes the scripts and short replies to the optional output
directory. Use an isolated account for automated GUI tests.

This measures transmission and execution of supplied artwork. It does not
measure model planning, final-resolution video rendering, or production quality.

For a tokenizer comparison, run this from the output directory with
`js-tiktoken` available to Node. It sums each payload separately. The
token totals exclude protocol envelopes, tool definitions, reasoning
and visual verification.

```js
const enc = require("js-tiktoken").getEncoding("o200k_base")
for (const mode of ["explicit", "sparse", "tracks"]) {
    const {scripts, replies} = require("./" + mode + ".json")
    const tokens = lines => lines.reduce((n, s) => n + enc.encode(s).length, 0)
    console.log(mode, tokens(scripts), tokens(replies))
}
```

## Desktop controls

Send one desktop operation per call. Use `wp_get` with `what` set to `tool`,
`brush`, `view`, `layer [ID]` or `strokes [LID CEL]` to inspect state. Settings
are discovered from tool serializers, preset JSON and effect parameter specs.
Use `set view.showGrid 1`, `set tool.size 4`, `set brush.tip.hardness 0.6`,
`fx+ TYPE`, `set fx.0.KEY VALUE`. Effect slots start at 0. Use `wp_help fx TYPE`
for choices and ranges. The same syntax applies to generator layers with
`gen TYPE` and `set gen.KEY VALUE`. Only numeric and boolean tool and brush
settings are editable. Brush changes affect the selected library preset.
Private settings, file paths and training consent are excluded.

`run ID` requests local approval for a registered desktop command, which can
open further dialogs. A pending response indicates receipt only. Verify the
result before continuing. Use `tool pencil` then `pen 50 80 2 240 250 9` for a
gesture through the selected desktop tool. It uses desktop preferences and
normal tool behavior, including exposure extension and shared cel editing.
`tablet` takes x, y, pressure, two tilt angles, rotation and elapsed milliseconds
per point. Some tools require additional clicks or interactive dialogs. Use
`cancel` to cancel an unfinished interaction. Native tool undo behavior applies.
Use the batch pencil language above for independent cels. Stroke operations
address the current art layer using decimal IDs and drawing-local units.

## Live drawing

Put `live` on the first line for synchronous repaint after each completed
stroke on a visible canvas. Otherwise every stroke schedules an update and
synchronous repaints are limited to roughly 60 Hz. When minimized the document
continues to change without painting a hidden surface. Use `wp_see` to check it.
Use `t 125` on the line after a path to distribute 125 milliseconds across its
tablet samples. This describes the gesture and does not delay execution.

## Local recording and replay

Choose **Window → Training Data** for each project. Recording requires explicit
adult opt-in and is independent of the MCP connection. Use the status button
or Ctrl+Alt+Pause to pause and resume, Ctrl+Alt+N for an intent note. Change
the phase in Training Data. Resume captures a complete new checkpoint, which
includes any edits made during the pause. Stop recording before opening sensitive
content. The viewer and delete controls are available when stopped. Exports
are independent copies. Nothing here contacts a model or uploads recordings.

Recordings are unencrypted SQLite files under AppData/training-v1. They contain
full projects, including linked source names and artwork. The writer commits
checkpoints immediately and otherwise uses a one-second GUI timer. Long
operations can delay the timer. Qt SQL needs its SQLite plugin. Per-stroke
previews use WebP if available and PNG otherwise. The undo stack, desktop
actions, selected preferences, brush fields and view signals supplement the
raw canvas and synthetic pen events. Hover-only motion and arbitrary widget
input are excluded. Commands are identified by ID, without distinguishing
which menu or shortcut invoked them. The recording format includes audit
events that are not standalone WPL commands.

Replay verifies SHA-256 of the full-precision project after applying each
stored change. It never executes recorded commands. The local viewer seeks
from checkpoints, shows the last pen position and supports three timing modes.
Lossless FFV1 replay export requires FFmpeg, constant canvas dimensions
and a new MKV path. Recording, replay and exports can slow down large scenes
because each changed step serializes the project.

Local dataset export requires a separate confirmation, lesson title and
rating. Each new folder contains a one-project manifest, labels with raw
byte offsets and undo indices, notes, action log, checkpoints, snapshots,
checksums and pen.bin.zst (raw pen.bin when libzstd is unavailable). Samples
use Qt 6.5 QDataStream in the field order in Journal.cpp. Per-step hashes,
file checksums, required files, step counts and both project files are checked
during export. A false kept label marks steps above the final undo index.
Uncertain steps remain unlabeled. Linked file fields are removed and text
is filtered for paths and local account or machine names. Always review
pictures, handwritten content and free text for identifying details before
sharing. The application does not train a model.

## Poses and motion

Use `F x y x y x y ...` for a filled polygon and `O x1 y1 x2 y2` for a
filled ellipse given opposite corners. Both use the current ink and require
vector art. As in the desktop editor, fills are behind strokes. Define one
pose per call using `def NAME` on the first line followed by styles and paths.
Definitions can have up to 512 paths. The connection keeps up to 128 named
poses. Save the source scripts on the client for reuse across connections.

```
def blink
col #132140
sz 5
P 15 10 27 13 40 10
```

Use `use blink 100 300 80` for an instance translated by (100,300) at 80%
scale about the grid origin. Omit scale for 100%. Combine multiple instances
in a drawing. `cycle walk1,walk2,walk3 24 100 200 2 0` draws 24 independent
cels, shifting each two grid units to the right. `tween a b 24 100 200 2 0`
eases positions, widths and pressures between matching poses including both
endpoints. Poses must match grid, ink, path kinds and point counts. Frame
and batch limits still apply. Define new poses to change facial expressions,
secondary motion or costume details. Use `hold 720` on a background to extend
the current drawing through empty cells up to frame 720. Use `key` for layer
motion and `cam` for camera channels. Repeated pose instances receive fresh IDs.

## Small context requests

Use `seq swim a,b,c,b` once and then `cycle swim 96 0 0 1 0`. Aliases
appear with a colon prefix in `wp_get poses`. Fetch `wp_get context` to check
current layer, frame, revision and log range. Use `wp_get layers 16` or
`poses 16` for the next 16 entries. `wp_log find` searches the retained
scripts for text and returns at most eight step headers, optionally after
`since`. Use `wp_see` with `region` set to a string such as `100 200 250 300`
(x y width height on the 1000 grid), and optional `grid` divisions 1–100.
Crops render the requested area directly. Use full frames to check the
slate and effects that sample pixels outside the crop.

## Pose variants and preferences

To reuse a base drawing with a new expression or silhouette, send
`vary smile neutral y2,3=-5 x6=4`. The numbers refer to one-based points
across the base paths, including polygon vertices, both ellipse corners and
cubic handles. Use absolute coordinates in the base. A variant is a snapshot.
Editing the base later leaves it intact. Invalid variants preserve the previous
definition. A fill-only cel can commit its fills together when live display and
recording are both off. Ordinary pen input still goes through the tool.

`wp_get prefs` lists supported desktop preferences. For example, request
`set pref.pen/stabilizerMode 1` or `set pref.pen/pressureCurve [[0,0],[1,1]]`.
The desktop user must approve each persistent change. `view fit`,
`view pan dx dy`, `view zoom 1`, `view mirror 1`, `view rotate 30` and
`onion 2 3 0.4` adjust the canvas or onion skin for inspection.

## Reproduce Lantern Reef

Use fresh output folders. The benchmark writes an MP4, selected PNGs,
scripts, replies and SHA-256 hashes of all 720 decoded RGB frames. The
`--explicit` run spells out every pose, retaining the same cycle schedules.
Both runs use the actual minimized app through the stdio adapter. Python
requires Pillow and FFmpeg with libx264 on PATH.

```sh
python tests/benchmark_mcp.py build/src/WiderPro build/src/widerpro-mcp reef-compact
python tests/benchmark_mcp.py build/src/WiderPro build/src/widerpro-mcp reef-reference --explicit
cmp reef-compact/frames.sha256 reef-reference/frames.sha256
```

Use the tokenizer snippet above with the paths `reef-compact/reef.json`
and `reef-reference/reef.json`. The time for drawing covers script generation
and 183 edits. The total includes 180 four-frame image readbacks, decoding,
hashing and H.264 encoding. It excludes process startup, model inference and
human review. The render loop is a test harness. An agent can inspect a few
frames and use desktop export instead of sending 720 images to a model.

### Measured results

On Linux x86-64 with Qt 6.8.3 offscreen, GCC 14.2, the minimized application
and local helper at `bc07f94` drew 47,153 vector shapes in 183 edit requests.
The two fish each have 720 independent cels. The scene also has layered kelp,
coral, a distant shoal, rising bubbles, animated light shafts and camera keys.
The test repeats 16 poses per character. Both runs rendered 720 distinct
960 × 540 frames. Every corresponding RGB frame hash matched before encoding.
FFmpeg decoded 720 H.264 frames at 24 fps over 30 seconds.

| Measurement | Explicit poses | Compact variants |
| --- | ---: | ---: |
| WPL characters | 76,210 | 36,216 |
| WPL tokens | 42,212 | 20,624 |
| JSON script argument tokens | 42,944 | 21,356 |
| Success text tokens | 1,030 | 1,030 |
| Draw time (seconds) | 2.87 | 2.77 |
| Start through encoding (seconds) | 42.09 | 41.03 |

Counts use js-tiktoken 1.0.21 with o200k_base, measured per message. For
the compact run, reconstructed minified JSON-RPC edit requests and results
with consecutive IDs starting at zero cost 26,297 and 6,520 tokens respectively.
Actual clients can expose different subsets of the protocol to their models.
These figures exclude discovery, inspection, reasoning, planning and retries.
The compact scripts save 51.1% of WPL tokens. At 100 output tokens per second,
generating 20,624 WPL tokens alone would take about 206 seconds. This is a
budget estimate. A Python fixture generated the art. No inference service was
used. The run cannot establish the time or quality of autonomous production
from a natural-language brief. Recording was off. Timings vary with load.
The local build used precompiled headers, -O0 -DNDEBUG and selected effects
and export files at -O3.

The separate bird line test used 58,416 explicit, 13,386 sparse and 3,510
sampled-channel tokens. The six success replies cost 95 tokens in each run.
All 90 preview strips matched across the three encodings and the visible
versus minimized comparison.
