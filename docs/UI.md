# The interface

How WiderPro's interface is built, and the rules for everything new in it. The
aim: the drawing gets the room, every tool is one click away, and a panel works
the way the last one did.

## Layout

- **Canvas** in the middle, as large as possible. The camera frame fits the view
  and keeps fitting while panels open and close, until the user zooms or pans.
- **Tool strip** at the left (`ToolStrip`): one round button per tool family. A
  click chooses the tool, a second click opens its options in a card beside it.
- **Quick bar** above the canvas (`QuickBar`): undo, brush size and opacity,
  view, panels, search, settings.
- **Panels** (`PanelHost`) in a column at the right or left, in a row at the
  bottom, or floating. Panels in one place are tabs; a group folds down to its
  tabs; a side column shrinks to a strip of icons whose panels open as cards.
  Layouts are JSON (`PageManager`), one per workspace.
- **Timeline** at the bottom over the whole width.
- **Status pill** in the corner of the canvas (`CanvasFrame`): art layer, onion
  skin, angle, zoom, view options. Messages show as a toast at the top right.

A menu shows what the kind of project has: `app/MenuFit.cpp` lists what is
only for moving pictures, slides or strips. Shortcuts and the command search
keep working, and the Studio workspace hides nothing. A panel that must not be
pressed flat sets the `wpMinHeight` property (the Layers panel: three rows).

## Controls

Everything is made of `src/widgets/kit`. Do not style standard Qt widgets by
hand, and do not build a second version of a control that exists.

| For | Use |
| --- | --- |
| The settings of anything | `OptionsForm`: one row per setting |
| A number | `kit::SliderBar` (`addSlider`): drag, click to type, Alt-click for the default |
| 2 to 5 short choices | `kit::PillRow` (`addButtonRow`) |
| More or longer choices | `kit::Choice` (`addCombo`) |
| On or off | `kit::Toggle` (`addCheck`) |
| Rare settings | a folded section (`addSection(title, true)`) at the end |
| A command | `kit::IconButton` with a tooltip: name and shortcut, then one short sentence |
| The top of a panel | `kit::PanelBar`: commands left, view and search right |
| Choosing a group or category | `kit::Chips` |
| A list | an item view with `kit::RowDelegate`, or its own delegate on `kit::drawRow` |
| Something that belongs to a button | `kit::Card` next to it, not a dialog |
| Typing into a control | `kit::InlineEdit` |

A dialog is only for work that ends with a decision (export, preferences, scene
settings). A message that needs no answer is a toast (`MainWindow::showMessage`).

## Rules

1. **Room.** A panel must work at 240 px width without a horizontal scroll bar.
   One column, no label column. Margins come from the kit, not from the panel.
2. **Sizes** go through `kit::px()`, `kit::rowHeight()` and `kit::iconSize()`, so
   the interface scale and the larger controls for pen and finger work. No fixed
   pixel numbers for heights, icons or fonts.
3. **Colours** come from `Theme::colors()` and `kit::selected()`, `hover()`,
   `track()`, `card()`. One accent colour, only for what is chosen or active.
   Text on a selected row is `kit::rowText(true)`. Check light and dark.
4. **Icons** are our own SVG files in `resources/icons`, 24 x 24, one line weight
   (1.6), `currentColor`. Never copy an icon from another program.
5. **State is visible.** What is off looks off but readable; only what cannot be
   used is dimmed. Empty lists say in one sentence what to do.
6. **Direct.** Changes show at once, no Apply buttons. A drag is one undo step.
   Names are edited in place with a double click. Right click opens a menu with
   everything that can be done with the thing under the pointer.
7. **Fast.** Nothing in `paintEvent` allocates images or walks the whole scene.
   Listen to the narrowest document signal, and update only what changed. Work
   that may take longer than a frame goes to a thread or is spread out. A hidden
   panel does nothing.
8. **Words** are short and plain: what a user calls it, no internal names. All
   text through `tr()`.
9. **Undo.** Scene changes only through `Document`.
10. **Every command** is registered with `Commands`, so that search, shortcuts
    and MCP find it.
