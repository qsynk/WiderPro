# Local MCP drawing and animation

WiderPro accepts drawing instructions from an external MCP client. The client
provides artwork and motion instructions. WiderPro draws and renders them.
No model is installed or trained. A connected client can read project images
and layer names, edit the scene and send information to an external service.
Use a trusted client and check its data handling before sharing a project.

## Connect

Open **Window → Connected Apps (MCP)**.

**On this computer.** Turn on "Apps on this computer may use WiderPro". It stays on,
also after a restart, until you turn it off. No key is needed.

- Clients that take an address: `http://127.0.0.1:45117/mcp` (Streamable HTTP). When the
  port is in use, the next free one is taken and shown.
- Clients that start a program (stdio): **Copy Configuration** gives
  `{"mcpServers":{"widerpro":{"command":".../widerpro-mcp","args":[]}}}`. The helper also
  starts WiderPro when it is not running, and finds it again after it was closed.

Every program of this computer can use the connection. Web pages cannot: requests
that name a page as their origin, or reach us under another name, are refused.
Who wants a key all the same turns it on under **More**.

**From the internet.** Turn on "Chat apps on the internet may connect" for assistants
that run elsewhere. WiderPro opens a second door for them and gives it an address with
Cloudflare's free program `cloudflared`, which it can load from Cloudflare's releases
on GitHub (the checksum is compared). Add the address in the chat application as a
custom connector. The application opens a page that asks for the six-digit code that
WiderPro shows; each code is good for one sign-in, and five wrong ones lock the page
for a minute. This is OAuth 2.1 with PKCE and client registration, as the MCP
specification describes. Programs that cannot sign in send **Copy Key for Scripts** as
`Authorization: Bearer KEY`. **Sign Everybody Out** ends all of it.

The free address is another one after each start. With a Cloudflare account it can
stay: make a tunnel there that leads to `http://localhost:45167` and enter its name and
token under "An address of your own".

Only hashes of sign-ins are stored, in the settings. Nothing about connections is
written into projects or logs.

**What clients may do.** Everything that the program can do, without questions, except
what only the person may decide: agreeing to recordings, and who has access. Turn on
"Ask me before menu commands and settings are used" to be asked. Files are limited to
one folder.

Several clients can be connected. Their scripts run one after the other.

`WiderPro --mcp NAME --minimized` listens for the helper under a name of its own (8 to
64 letters, digits, `_` or `-`) without changing the settings, for automated runs.

## Short client reference

| Tool | Arguments and result |
| --- | --- |
| `wp_do` | `script`: one operation a line. `rev` (optional): only if the project is still at this revision. `id` (optional): a call that is repeated with the same id and script is not done twice, also after a new connection. Answers such as `ok 3 L2 vec F1 ids 4-6 box 100 90 400 300 rk3x.12`: marks, layer and its kind, frame, the numbers of the new objects, what they cover, revision. |
| `wp_get` | Several questions at once with `;` between them (`scene; layers; cam`). `scene` (default), `pages` (number, name, size, start of the notes; `*` marks the current one), `rig` (joints, turns, keys and pins), `symbols` (name, length, uses, folder, and the built-in ones), `layers`, `layer ID`, `frame`, `objs [LAYER] [@offset]`, `obj ID`, `poses`, `brush ID`, `tool`, `cam` (cameras, their keys, follow and switches), `caps` (limits as key=value), `mem` (undo memory). |
| `wp_see` | A picture. `frame`, `size` 64–2048, `count` 1–16 and `step` for several frames, `region` as `x y w h` of 1000 or in page pixels as `x y w h px`, `layer` alone on a clear ground, `grid`, and `ref` to compare with a picture: `NAME.png side`, `NAME.png over 40`, `NAME.png diff`; `ref` `last` frames what changed since the last look at the same part and size. `strip` true: the webtoon parts around the current one. |
| `wp_help` | The language. Topics: `layers brushes shading animation rig 3d nodes selection files desktop settings tools cmds panels brush fx gen`. |
| `wp_log` | Scripts that were sent, for this connection (the last 32). |

A script is read completely before anything happens. It is then drawn in slices
of a few milliseconds, so the window can be used meanwhile; Escape stops it. All
of it is one undo step. After an error nothing is changed, and the answer names
the line, the reason and what would be right. `check` on a line of its own only
reads the script.

An answer that starts with `busy` says why and how far the work is: a dialog is
open, the user is drawing, the animation plays, or another client is at work.
Nothing was changed then; send the same again.

The revision names the project as well (`rk3x.12`: project `k3x`, edit 12). When
the user opens another project, the connection stays, but the first script is
refused until the client has looked at it.

## The language

The page is 1000 units wide and 1000 high, (0,0) at the top left, whatever its
size in pixels; `grid N` on the first line chooses another number. Decimals are
fine, and so are points up to one page outside. Sizes of lines are in page pixels.

Layers and frames
- `ly+ NAME vec|ras [options]` makes a layer on top. `vec` keeps lines and fills as
  objects, `ras` is for paint. `ly ID` chooses one. `lay ID|. options` changes it:
  `op=60 blend=multiply clip lock alpha draft ref hide show in=GROUP above=ID
  below=ID`; a minus turns something off (`-clip`). `lay- ID` removes it.
- `fr N`, `+` the next frame, `len N`, `held` to draw into a drawing that stands for
  several frames, `new` to start one of its own there.

Shapes, filled
- `D svg-path` with any SVG path commands, `F x y ...` a polygon, `O x1 y1 x2 y2`
  an ellipse in a box, `R x y w h [corner]`.
- `fill odd` makes holes where parts overlap. `out #c px` adds an outline.

Lines
- `P x y ...`, `S x y pressure ...` (pressure 0–9), `s` with steps instead of
  points, `C x y p (cx cy cx cy x y p)+` with handles. Lines curve through their points.
- `sz px [thinnest]`: the second number is the width at no pressure; 0 tapers to a
  point, as an eyelash needs.

Style, kept until changed
- `col #RRGGBB[AA]`, `op 0-100`, `cap`, `join`, `fill lin x1 y1 x2 y2 0 #a 1 #b` or
  `fill rad cx cy r 0 #a 1 #b` for ramps with any number of stops.
- On `ras` layers also `soft px`, `in PATH` to paint only inside a shape, `mode
  over|behind|erase`, and `br ID [flow=.4 hard=0 ...]` for a brush; its settings count
  for this script only. `br -` is the plain pencil.
- `mask hide` or `mask show`, marks, `mask end` paint the layer's mask.

Objects have short numbers, which stay the same while the project is open. Use
them, ranges (`4-9,12`), a name given with `tag NAME`, or `last`:
- `move IDS dx dy`, `turn IDS degrees`, `size IDS %`, `paint IDS #c`, `width IDS px`,
  `rep ID MARK` (another shape in its place), `z IDS top|bottom|up|down`,
  `cp IDS dx dy`, `rm IDS`.
- Effects: `fx+ ID key=value`, `fx 0 radius=8 @12` (a key on frame 12), `fx- 0`.

Repeating and motion
- `> dx dy` draws the marks of the frame again on the next one, moved (one pair, or
  one for each point). `* N dx dy` does so N times. `@ dx dy index dx dy ...` moves
  single points more. `T dx dy channels : samples` takes one sample row a frame.

Example: a face with a soft shadow that stays inside it.

```text
ly+ Face vec
col #ffd0b0
O 300 300 700 700
ly+ Shade ras clip blend=multiply op=80
col #d06070
soft 40
O 550 350 950 750
```

## Cards, dialogs and files in one line

What a person does in a card or a dialog is one line, alone or inside a script
(`wp_help art`, `cut`, `files` list the options):

```text
ly+ Paint ras
col #884422
R 300 300 300 300
filter sharpen radius=2
colours shade steps=2
trace
canvas 1600 900
cut cut 068
flag 3 Start
```

`render NAME.ext` writes any export format, `import NAME.ext` reads a file of the
MCP folder, `workspace NAME` changes the workspace, `set pref.ID VALUE` any
setting of the settings window. `get WHAT` lines in a script answer between the
edits, and `check` alone reports usual faults of the picture: objects off the
page, art that is not seen, outlines with a gap, words that do not fit.
[MCP-COVERAGE.md](MCP-COVERAGE.md) is the table of all features.

## Speed and size

`tests/tst_agent_speed.cpp` measures inside the program, `bench/mcp_speed.py`
over the helper, HTTP and with four clients. The large project is 800 x 3200,
4800 frames, 10 layers, 214,000 paths. Linux x86-64, 4 shared cores, offscreen.

| In the program, large project | Before | After |
| --- | ---: | ---: |
| One mark, edit by id, undo, most questions | under 1 ms | under 1 ms |
| `wp_see` 512, nothing changed | 31 ms | under 0.1 ms |
| `wp_see` 512, changed | 81 ms | 17 ms |
| `wp_see` 2048, nothing changed | 137 ms | under 0.1 ms |
| `wp_see` 2048, changed | 137 ms | 91 ms |
| `wp_get texts` (looks through every drawing) | 17 ms | 18 ms |

Over the wire, after (milliseconds):

| | Helper, small | HTTP, small | Helper, large |
| --- | ---: | ---: | ---: |
| `wp_get` | 0.1 | 0.2 | 0.1 |
| One mark, edit by id, undo | 2-6 | 2-5 | 2-3 |
| `wp_see` 512, changed / not | 17 / 0.2 | 13 / 0.3 | 23 / 0.3 |
| `wp_see` 2048, changed / not | 58 / 0.6 | 69 / 1 | 67 / 1 |
| Four clients at once, each per call | 7 | | |

| Words (characters / 3.5 = tokens) | Before | After |
| --- | ---: | ---: |
| Tool list, paid in every conversation | 525 | 525 |
| `wp_help`, first page | 367 | 431 |
| `wp_help`, all language topics | 1,900 | 2,210, and `art` 310 |

## Selection area

`sel rect X Y W H` and `sel poly X Y X Y X Y ...` select an area of the page;
`sel lasso X Y ...` is the magnetic lasso, which keeps to the edges of what is
drawn, so a few rough points just outside a shape are enough. `add`, `sub` or
`and` at the end combine with what is selected. Then `sel fill` (current
colour), `sel clear`, `sel copy` (the pixels on a new layer), `sel invert`,
`sel grow PX`, `sel shrink PX`, `sel none`. The answer gives the box that is
selected. While something is selected, scripts with marks are refused.

```text
sel lasso 280 180 720 180 720 820 280 820
sel copy
sel none
```

## Brush media, curves and locks

- Brushes: `br chain|lace|rope|stitches` runs along the line; `wet=0..1` and
  `wetpx=` give any brush a darker rim, `build=0|1|2` (glaze, strong glaze, on
  itself) and `ribbon=0|1`, in a script as `br ID wet=.6`, or kept with
  `set brush.wetEdge .6`, `set brush.build 2`, `set brush.tip.ribbon 1`.
- `key ID FRAME y 900 bounce` (or `elastic`) writes the keys with which the
  value arrives from the key before.
- `scene lock` fixes the length of the cut, `scene unlock` frees it.
- `set view.snapToObjects 1` makes moved selections and shape corners snap;
  `run view.selectionBar` shows or hides the bar under a selection.

`set pref.interface/favourites view.grid,tool.brush` fills the artist's Quick
Access panel (command ids and `tool.ID`; `-` empties it); `panel quick` opens it.

`ruler X Y DEG [step=15] [marks=PX|golden=PX] [layer=ID]` adds a ruler through a
point, also every `step` degrees from its angle, with marks, or for one layer
only; `ruler list` and `ruler rm N|all`. Rulers steer `pen` gestures while
`set view.alignWithGuides 1`.

`note FROM TO TEXT` writes a camera instruction (PAN, T.U., F.I. ...) over those
frames, shown on the timeline and the timesheet; `note FROM TO -` removes it.

`wp_get scene` adds `worked=NNmin`, the time somebody has worked on the project;
`panel info` shows the Information panel.

## Pages

The parts of a webtoon and the slides of a tutorial are pages. `pg N` goes to
page N, `pg+ [NAME]` adds one after the current one, `pg-` removes the current
one, `pg height PX` makes it higher or lower, `pg name TEXT` and `pg notes TEXT`
(`\n` for a new line) name and annotate it. These work alone or inside a
script, which stays one undo step and is taken back whole when a line fails.
After `pg`, marks go to that page's current layer, or to one made with `ly+`.

```text
pg+ Eyes
pg height 1600
ly+ Sketch vec
D M200 300C400 200 600 200 800 300
```

Speech balloons and text stay editable: `bal X1 Y1 X2 Y2 "TEXT"` and
`txt X Y SIZE "TEXT"` on vec layers, `say ID "NEW TEXT"`, `wp_get texts all`.
Their options are in `wp_help` topic `lettering`.

## 3D

`3d ...` lines in `wp_do` work on the scene of the 3D layer; the current
drawing layer stays, so 2D lines may follow. `wp_help 3d` lists the verbs:
ready things, model files from the MCP folder (`3d load NAME`, a script of its
own, read on a thread), poses, dragging a joint to a point, camera, sun, looks,
and every operation of `docs/3D.md`. `wp_get 3d` lists the camera and objects,
`wp_get 3d NAME` one object with its joints. A script is one undo step.

## Nature

Rain, snow, fire, smoke and water as drawn animation: flat shapes in 2 to 4
tones with clean outlines, the same on every computer (Insert > Nature,
`wp_help nature`).

`nature NAME [amount= size= speed= wind= height= tones= col= col2= col3=
outline= step= seed=]` adds a layer: drizzle, rain, storm, rainground, snow,
blizzard, torch, campfire, blaze, chimney, steam, dust, ripples, sea, waterfall,
puddle. It is moved, sized and keyed by its layer transform; `set gen.KEY v`
changes it; `nature draw A-B` turns those frames into ordinary drawings.

`hybrid day|evening|night|comic` sets a whole shot up: a 3D set, the layers
"Character" (current) and "Effects", and the node graph that joins them
(docs/NODES.md).

## Symbols

A symbol is a building block that is kept once: a butterfly's wing beat, a tree
used twenty times, a set of mouths. `sym+ NAME` turns the current layer into one
(`sym+ NAME of=L3,L4` several layers of one folder) and leaves an instance in
their place. `sym NAME at X Y` places another instance with its middle at that
point of the page; options are `scale=0.5`, `turn=15`, `flip`, `speed=2`,
`from=3` (first frame), and `loop` (default), `once`, `swing` or `hold=F` (stand
on one frame). The built-in ones (`blink mouths dust speed rain sparkle leaves`)
can be placed by these names. Instances move with `key` like any layer, and
`wp_get symbols` lists what there is. Both work inside scripts and are taken
back with them.

```text
ly+ Wing vec
D M480 450C430 360 380 370 400 440Z
sym+ Butterfly
sym Butterfly at 200 300 scale=.5 from=3
key 48 x 900
sym mouths at 500 500 hold=4
```

## Sound and shots

`snd+ NAME.wav [at=F] [gain=100] [track=NAME]` brings a sound file of the MCP folder into
an animation (wav, flac, mp3, ogg, aac, m4a), on a track of its own or behind what a
track has. `wp_get sound` lists tracks and clips with their numbers; a change answers
with its own line:

```text
snd 2 at=25 len=48 gain=80 fade=4,12
snd 2 split=40
trk voice mute
mouths voice on=L5 to=closed,small,open,wide,round,teeth
```

`from=F` is the first frame of the file that is heard. `mouths` listens to a track and
exposes one of six drawings of a layer on each frame.

Shots are the pages of an animation. `shot split F` makes two of the open one, `shot
join N` puts N and the next together, `shot len N F` changes the length, `shot
does|says|note N TEXT` writes on the card (without N: on the open one). Sound goes
along. `wp_get shots` lists them. All of these work inside scripts, but `snd+` and
`mouths` stand alone.

## Nodes

A shot can be finished with a node graph (`docs/NODES.md`). `nodes make` builds
the graph that gives exactly the layers' picture, `nodes look softGlow` adds a
ready treatment, `wp_get nodes` lists every node with its id and what feeds it,
and `wp_help` topic `nodes` has the settings. `node+`, `node`, `link` and
`unlink` change it; all of them work inside scripts and are taken back with
them. Further outputs (`node+ output Eyes`) are written as passes beside
exported picture sequences.

```text
nodes make
node+ layer layer=L3
node+ glow picture=n10 radius=30
node+ blend mode=screen below=n7 above=n11 into=n8
```

`node+` answers with the new id. A node can be wired in the same line
(`below=`, `above=`, `mask=`, `picture=`, and `into=nID` to put it into the
line before a node), a setting keyed with `node n11 radius=0 @24`, and one
node looked at with `wp_see node=n11`.

## Files

`render NAME.png [FRAME|A-B] [x2|3840x2160] [alpha] [layer=ID]` writes pictures at full
size, `render NAME.mp4 [A-B] [x0.5]` a film with the sound (also mov, webm, gif, apng and
webp; wav writes the sound alone), `save NAME` a copy of the project, `ref NAME.png [op=40]` puts a picture on a
locked draft layer that is never exported, `files` lists what is there. Everything
is in one folder that the user chooses in **MCP Settings → Files**, where files can
also be switched off. Nothing outside is read or written, and no file is replaced.
Writing goes on in the background.

`new illustration|animation|webtoon|slides [WxH] [fps=24] [frames=48]` starts a project
and `open NAME.wpro` opens one, also from the start screen. Each gets a tab of its own
beside what is open; with `discard` at the end it takes the place of the project in
front, whose unsaved changes are lost. `wp_get projects` lists the tabs (one that came back from last time says "not read yet" until something goes there), `tab 2` or
`tab NAME` shows one, `close [2|NAME]` closes one and refuses while it has unsaved
changes, unless `discard` stands at the end.
`bring NAME.wpro [turn|strip|scenes] [hold=48] [fit=width|whole|none] [still] [pages=1-5]`
puts the pages of a drawing, a webtoon or slides into the open animation from the
current frame on: one after the other, as one strip that moves past like a scrolled page, or
each as a timeline of its own. Layers and lines stay what they are.

`checkpoint [NAME]`, `restore NAME` and `checkpoints` go back in the undo history.

### Saving the project

`save PATH` gives the project that file, as Save As in the window does: PATH is
absolute (`/...`, `C:/...`, `~/...`, spaces allowed, quotes optional) or a name
for the MCP folder; `.wpro` is added and missing folders are made. The answer
comes once it is written. `save` alone writes the project's file again. A file
that is there and is not this project's needs `replace` at the end. `save copy
NAME` writes a new copy into the MCP folder and leaves the project as it is.
After `save PATH` the project is saved by itself 20 seconds after the last
change (never during a stroke, drag or script): `autosave on [SECONDS]|off`.
`open PATH` takes the same paths; `render PATH.png` too (numbered, nothing is
replaced).

Free paths are for connections of this computer only. A client of the public
internet address stays inside the MCP folder. The person can keep all clients
inside it: Connected Apps, Files, "Apps on this computer may save and open
anywhere".

## Large and simultaneous work

A call that cannot run at once waits in line, first come first served: while
another client's script runs, while the person draws, while an animation plays
(after 5 seconds it is stopped) or a dialog only the person may answer is open
(30 seconds). Only the 33rd waiting call is refused. A script may hold 250,000
marks; it runs in slices of 12 ms as one undo step and stops if the computer is
short of memory.

Measured without a screen on a shared machine (`tst_agent_stress`): 100 scripts
of 200 marks from 4 clients at once, 0.9 s, none refused; 60,000 marks in one
script 0.7 s, of which reading it holds the window 0.25 s and one later pause
0.1 s.

## A whole shot by script

`wp_help production` is one six second shot: hybrid night scene, drawn
character, moon in the sky (`3d sky day|morning|evening|night [az= el=] [moon]`,
the light comes from it; `3d key light` keys it), a box built by code, a lamp,
rain, a camera move, save and render. `tst_agent_production` runs exactly that
text. Measured on a shared machine without a screen: each editing call answers
in 0 to 5 ms, save in 5 ms, rendering 72 frames of 640 x 360 takes 6 to 7 s
(beside the window for a connected app); 618 characters sent and 343 received in
six calls; the program grew by 40 MB.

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

`run ID` runs a menu command (`wp_help cmds` lists them). It may open a dialog or a
menu: `win` shows what is open with its fields and buttons numbered, `win 2 VALUE` sets
a field, `win TEXT` presses a button, `win file PATH` answers a file dialog, `win close`
leaves it. Use `tool pencil` then `pen 50 80 2 240 250 9` for a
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

The **Record** button in the top bar (Ctrl+F9) starts and stops recording. The
first time it asks for an adult's agreement; the answer and its date are kept in
the settings and can be withdrawn in **Window → Recording Settings**. The
button shows the running time; its arrow has pause, note, phase, the list of
recordings and **Record Every Project** (off unless turned on). Ctrl+Alt+Pause
pauses, Ctrl+Alt+N adds a note. Recording is independent of the MCP connection.
Resume captures a complete new checkpoint, which includes edits made during the
pause. Another project ends the recording of the one before, complete, and is
recorded as well until Record is pressed again: stop recording before opening
sensitive content. At the end the number of steps in the file is compared with
the number drawn and shown; a part that could not be written gives a warning.
Nothing here contacts a model or uploads recordings.

Recordings are unencrypted SQLite files under AppData/training-v1, with the
name of each beside it. They contain full projects, including linked source
names and artwork. The writer commits checkpoints immediately and otherwise
saves every second, also while many steps are waiting. A step stores only what changed. The strokes a client
draws are stored as pen movements when they are drawn; the artwork follows once
for the whole request. Per-stroke previews (WebP or PNG) are left out while the
writer is behind. Commands are identified by ID. Hover-only motion and
arbitrary widget input are excluded.

**Window → Recordings** lists them with picture, date, length, steps and size.
The replay window verifies SHA-256 while it applies stored changes, never
executes recorded commands, and reads only: it remembers states in memory for
seeking. By default it leaves out the times in which nothing was drawn and
picks a speed of about a minute. A video of a recording is written with FFmpeg
when present (MP4, or lossless FFV1), otherwise with Qt Multimedia (H.264, or
MPEG-4 where the system has no H.264 encoder); where neither works, as a
folder of PNG pictures.

Local dataset export requires a separate confirmation, lesson title and
rating. Each new folder contains a one-project manifest, labels with raw
byte offsets and undo indices, notes, action log, checkpoints, snapshots,
checksums and pen.bin.zst (raw pen.bin when libzstd is unavailable). Samples
use Qt 6.5 QDataStream in the field order in Journal.cpp. Steps that cannot be
read are left out, with everything up to the next checkpoint, and listed in
skipped.txt. A false kept label marks steps above the final undo index.
Uncertain steps remain unlabeled. Linked file fields are removed and text
is filtered for paths and local account or machine names. Always review
pictures, handwritten content and free text for identifying details before
sharing. The application does not train a model.

## Poses and motion

Define one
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

### The camera

These lines work alone or inside a script, and a script that fails takes them
back with everything else. Places are 0..1000 both ways over the picture as the
camera first sees it, frames count from 1.

| Line | What it does |
| --- | --- |
| `cam look X Y ZOOM` | Keys the camera at the current frame: its middle and the zoom in percent. |
| `cam follow ID` or `off` | The camera goes after that layer, group or peg. Optional: `close=0..100`, `dead=0..80`, `ahead=N`, `border=bg`, `border=off` or `border=X,Y,W,H`, `from=N`, `to=N`. |
| `cam preset NAME from=N to=N` | A ready-made move: `push-in`, `pull-out`, `pan-left`, `pan-right`, `truck-in`, `whip-pan`, `zoom-burst`, `arc-roll`, `focus` (with `on=ID`), `shake-small`, `shake-strong`, `handheld`. Optional `ease=soft`, `even`, `in` or `out`. |
| `cam FRAME x\|y\|sx\|sy\|rot VALUE` | One channel of camera A, as before. |

A layer's `z` channel (`key ID FRAME z VALUE`) puts it at a distance: at 1000
the camera passes it half as fast.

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
`view fit`,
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

### Character rigs

Use `wp_help rig` for a summary and `wp_get rig` to inspect the current
layer or folder. A parent of zero marks a root. Use one-word names or
the one-based joint numbers from the listing. Positions use the page grid.
A positive angle turns clockwise relative to the rest drawing.

```
rig+ shoulder 450 400 550 400
bone elbow shoulder 650 400
fr 12
pose shoulder 15
pose elbow at 615 350
pin elbow 615 350 12 40
```

The first line adds a root segment. Each `bone` starts at its parent's tip.
A pull or a pin uses up to two links. The pin includes the first and last
frames. Send the lines in one script for a single undo step. Start with an
unlocked layer and at least 40 frames for this example.
