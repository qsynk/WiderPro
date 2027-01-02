# What a connected app can do

`tests/tst_agent_coverage.cpp` goes through the registries of the program and
fails when something new is reachable by nobody: a command that opens a dialog
needs a verb there (or a reason in its list of exceptions), every panel, tool,
workspace, effect, generator, setting and export format is tried. The table
below is the same for people. "run ID" is any menu command that works without a
dialog (`wp_help cmds`). Where the test's table says "help:", it only checks that
the help page is there, not that the verb works: match lines, trace lines, peg holes, colour lines, and most imports of other programs' files.

| Feature | How a client does it | Tested in (tests/) |
| --- | --- | --- |
| Menu commands | `run ID` | agent_coverage |
| Projects and tabs | `new`, `open`, `bring`, `tab`, `close`, `save NAME`, `wp_get projects` | agent_controls, tabs, agent_coverage |
| Drawing lines and shapes | `D F O R P S C`, styles, brushes (`br`), the level of the drawing (`art`) | agent_wpl, agent_art |
| Every tool | `tool ID`, then `pen` or `tablet` gestures | agent_coverage, agent_controls |
| Objects | `move turn size paint width rep z cp rm tag`, `simplify restyle modify` | agent_art, agent_coverage |
| Layers, masks, folders | `ly ly+ lay lay- mask`, `add`, `set layer.*`, `layerset`, `flatten`, `correction`, `corrections`, `matchlines`, `playback` | agent_art, agent_clients, agent_coverage |
| Timing and timelines | `fr + len held hold repeat cel`, `stretch retime`, `celfx celmove`, `timeline`, `flag`, `note` | agent_wpl, agent_coverage |
| Movement, camera | `key`, `ease`, `cam`, `> * @ T use cycle tween` | agent_wpl, agent_controls |
| Rigs, symbols | `rig+ bone pose pin`, `sym sym+` | rig, symbols_agent |
| In-betweens | `inbetween`, `run` of the in-between commands | agent_coverage |
| Sound and shots | `snd snd+ trk mouths shot` | agent_sound |
| Effects, generators | `fx+ fx fx- gen` | agent_coverage |
| Compositing nodes | `nodes node+ node link unlink` | nodes_agent |
| Colorize mask | `run drawing.colorizeMask.create`, key strokes with `pen`, then `run drawing.colorizeMask.update` or `bake` | not tried |
| Comics | `panel tone lines bal txt say` | comic_*, agent_lettering |
| 3D | `3d ...` | space_agent |
| Selection | `sel` rect, poly, lasso, fill, grow, shrink, feather, outline | agent_selection, agent_coverage |
| Painted art | `filter`, `colours clear|shade|like`, `trace`, `tracelines`, `clean`, `autocolour`, `autolines` | agent_clients, agent_coverage, auto_colour |
| Page | `canvas`, `resolution`, `align`, `distribute`, `background`, `pg` | agent_clients, agent_coverage |
| Rulers | `ruler` | rulers |
| Cut information, tidying | `cut`, `optimize` | agent_coverage |
| Export | `render NAME.ext` (pictures, films, sound, sequences, cels, psd, svg, xdts, csv, pdf, strip, slides, storyboard, comic book, oca, tnz, wpkg) | agent_clients, agent_coverage |
| Import | `import NAME.ext` (pictures, sequences, films, psd, clip, xdts, tnz, oca, fla, comic book, wpkg, colour sets, brushes), `ref`, `snd+` | agent_clients |
| Panels, workspaces, view | `panel ID`, `workspace NAME`, `view`, `onion`, `set view.*` | agent_clients, agent_coverage |
| Preferences, brush and tool settings | `set pref.ID|brush.KEY|tool.KEY VALUE`, `wp_get prefs WORD|brush|tool` | agent_coverage, agent_controls |
| Looking and asking | `wp_see`, `wp_get` (several with `;`), `get` lines, `check`, `check spec` | agent_clients |
| Windows and dialogs that are open | `win` | agent_mcp |

## Left to the person, and why

- Consent to recordings, recording, its notes and the recordings; who has access.
- Ending the program; the start screen.
- Review: marking retakes and making review packages is a reviewer's judgement.
- Comparing two projects side by side: a client opens both in tabs and looks.
- The episode manager: a list of cut files; a client opens each file.
- Help pages, the command palette, shortcuts: a client has `wp_help`.
- Camera line test and scanning into cells: a camera or scanner and paper in the room.
- Camera frames drawn as rectangles with the layout tool: a client keys `cam look`.
- The slide show before an audience: a client renders the slides.
- Pictures and onion skins pinned for the person drawing (cel references,
  neighbouring cuts): a client has `wp_see`, `ref` and `bring`.
- Timelapse recording of how the person draws: not offered yet.
