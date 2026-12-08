# Reference video analysis (December 2026)

Source: the owner's Google Drive reference set: 19 videos (≈ 1 h), watched as
frame contact sheets and read through their transcripts. This document records
what professional anime / motion-graphics work looks like in practice and the
requirements it implies for WiderPro.

## 1. What the videos show

| Video | What it shows | Key techniques |
|---|---|---|
| "How I Animate a Scene from Beginning to End" (Japanese-industry animator, Clip Studio Paint) | Full rough-animation process for a TV anime cut | Storyboard (e-konte) first; 3D-rendered room as layout; layout paper template (TITLE / NO. / S. / C. / TIME, 標準フレーム standard frame); drawings named **A1, A2…**; key → breakdown → overshoot; **timesheet** with dialogue column filled by the episode director, action column, camera column, memo; on 3s timing; 18-frame walk step; in-between counts written as charts; hair on its own layer as secondary action; **red/blue colour-separation lines** (highlight/shadow) + shading layer; light-yellow under-paint to make characters readable; camera move "cel skip pan + BG pan + TB (truck back)" drawn as frames A→B→C on the layout and keyed; **mouth shapes per in-between** written on the timesheet (closed / half / open) |
| "What's the best software for Anime" (same animator) | Same scene in Clip Studio Paint, OpenToonz, Krita, TVPaint, Harmony, Animate | **CSP animation folders** (a cel = layer *or* folder of sub-layers: rough, clean, colour) — "my favourite"; CSP 3D mannequins for reference; renaming cells in order, retiming by dragging, **in-between track labels**; **OpenToonz vertical Xsheet** ("feels at home for anyone who fills in an exposure sheet") and its **selective eraser that erases only the chosen palette colour** — "my favourite feature in any animation software"; brushes that layer strokes by palette order (lines always on top); Krita **pin layer to timeline**, onion-skin opacity bars you drag; TVPaint light-table panel with opacity curve; Harmony **Japanese workspace** with vertical Xsheet, 4 internal art layers, in-between markers, sound and camera columns; Animate symbols that nest drawings with their own layers |
| "How Japanese Studios Use CG to Cheat 2D Animation" | 2D/3D pipeline in top studios | Blender layouts (Jujutsu Kaisen); phone mocap → 3D character for planning; 2D sketches placed in 3D space (multiplane); **toon-shaded CG** for hard objects then paint-overs; real mocap for fight choreography; compositing as "the bridge" — **paper textures over flat colour**, lighting, effects; scanned textures (sticker rainbow shimmer); BG paintings from photo reference; **rotoscoping** from video reference; genga appreciation; production slate overlay (part, **cut 068**, frame, duration 03+12, fps, colour depth 16 bit, render date, memo, artist) |
| User link: T1 intro breakdown (After Effects) | Motion-graphics character rigs | Arm rigs with **null objects + rotation**, **nulls from path** for a rope, **IK (Duik Angela)**, **puppet pins + bones**, path animation, rubber-hose "noodle" logo, timelines with dozens of colour-coded layers |
| Clip 01 | Anime MV composite | 2.5D camera through layered illustrations, wireframe camera view, light shafts, sepia grade |
| Clip 02 | Anime-style racing MV | Satsuei FX: lens flares, light leaks, chromatic aberration, speed lines/motion blur, smear explosions, toon-shaded 3D cars |
| Clip 03 | Spine-style rig of a painting | Bones, **mesh weights**, path constraint, Pose/Weights/Create modes, Local/Parent/World transform modes, auto-key, dopesheet + graph |
| Clip 04 | Hair motion analysis | **Colour-coded rough drawings** (key 1 red, 2 blue, 3 green…), arcs and path-of-action notes over the drawing |
| Clip 05, 10, 12, 14 | Soft slice-of-life / chibi shorts | Pastel palettes, bloom, haze, sparkles, bokeh, subtitles, textured fills |
| Clip 06 | "Turn video into 3D" | Depth / normal / albedo passes → displacement + **real lights on 2D footage** (relighting) |
| Clip 07 | Painterly animation in CSP | Textured raster brushes, sketch + base layers per frame, star glints |
| Clip 08 | AE lyric video | 3D camera + null rigs, custom wireframe views, bokeh DOF, kinetic typography |
| Clip 09 | Anime composite | Foreground crowd silhouettes with heavy DOF, backlight, multiplane wireframe, bloom |
| Clip 11 | **Satsuei breakdown** | Green screen → 3D layout → particle glow (fireworks) → BG depth of field → **interactive lighting** (character lit by the fireworks) → optical glow + chromatic aberration → camera shake + final composite |
| Clip 13 | Shinkai-style BG (*Suzume*) | 3D grey blockout → sky/clouds → water reflection → structure → paint-over |
| Clip 15 | **Genga vs final** (*Summer Ghost*) | Genga with cel labels (A①, B①), timing charts, red/green written instructions, shadow lines; final with backlight, sunlight gradient (para), diffusion |

## 2. Requirements for WiderPro

### Timing (the heart of the Japanese pipeline)
- **Timesheet view** that looks and behaves like the paper sheet: action columns
  (A–F cels), **dialogue column** (text per frame, written vertically), **camera
  column** (move notes, keys), **memo/notes**, seconds+frames counting (e.g.
  `03+12`), 6-frame and 1-second rules, on 1s/2s/3s entry, in-between marks.
- Drawing names **A1, A2…** automatically from the column letter; circled
  key numbers; **in-between charts** (中割りチャート) attached to key drawings.
- **Mouth-shape notation** per frame (closed / half / open + A–G/X chart), lip-sync
  from audio.
- Retime by dragging; rename cells in order; "in-between track labels".
- XDTS / TDTS timesheet import & export.

### Drawing & cels
- A cel can contain **any number of named sub-layers** (rough, clean, shadow
  lines, colour, effects) in addition to the 4 art layers — CSP animation
  folders.
- Layout paper template layer (TITLE/NO./S./C./TIME, standard frame,
  field guide), pin-to-timeline, reference layers that stay visible.
- **Colour-separation lines** (red = highlight, blue = shadow, green =
  secondary) as first-class "trace line" colours that convert to invisible
  paint boundaries or line-colour trace.
- **Selective eraser by palette colour**; brush stroke ordering by palette
  (lines always on top).
- Colour-coded onion skin per key; arcs / path-of-action annotation tool;
  instruction annotations (red/green text) that never render.
- Textured raster brushes (pencil, crayon, watercolour, palette knife), paper
  grain, stabiliser; fast large canvases (A4 @ 200 dpi ≈ 2338 × 1653 and 4K+).

### Camera & layout
- Camera moves written as frames (A → B → C) on the layout, keyed: PAN, T.U.
  (truck up), T.B. (truck back), follow, shake; independent BG pan vs cel
  ("cel skip pan").
- Multiplane / 2.5D: 2D layers in 3D space, camera with DOF, wireframe/top
  views.
- 3D layout import (room models) rendered as layout reference; 3D mannequins.

### Rigging & motion graphics
- Null/peg controllers, **IK**, puppet pins + bones with **mesh weights**
  (Spine/AE puppet style), path constraints / nulls from path, rubber-hose limbs,
  motion paths, Local/Parent/World transform modes.

### Compositing (satsuei) — node or layer based
- Diffusion / soft glow, bloom, light leaks, lens flares, **para gradients**,
  transmitted light, chromatic aberration, DOF / bokeh, camera shake,
  speed lines, particles (fireworks, sparkles, dust, rain, snow), interactive
  lighting from emitters, colour grading, paper/film grain textures, normal-map
  relighting of 2D art.
- Production slate / burn-in (title, part, cut, frame, duration, artist, memo).

### 3D
- Toon shading + outlines matching 2D lines, depth/normal passes, background
  blockouts with paint-over, rotoscope from video reference.

### Scale & files
- 1000+ layers per scene: search/filter, colour labels, folders, solo,
  "shy"/collapse, lazy rendering and caching.
- Import studio files: PSD/PSB layers, OpenToonz scenes, image sequences, XDTS;
  export raw high-quality (16-bit PNG/TIFF/EXR sequences, layered PSD) and a
  **self-contained project package** that preserves everything losslessly.
