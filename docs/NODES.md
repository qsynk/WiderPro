# Compositing with nodes

Layers stay the normal way to work. A shot (a timeline of the scene) can also
have a node graph, for finishing it: a glow from the eyes only, light that
follows a mask, one look over the whole shot, several outputs. Without a graph
nothing is different, neither pictures nor speed.

## The graph (`core/nodes`)

`Scene::nodes` is a `NodeGraph`: nodes, links, coloured frames and notes, and
the layers it has heard of. It is changed only through `Document::modifyNodes`
(a snapshot per step; a drag passes a merge key and is one step) and saved as
the optional `nodes` object of a timeline, so older files open as they were.

A node has one output and the inputs its kind names. Its settings are a
`LayerEffect`: for an Effect node the effect itself, for the others a bag of
parameters. Settings, keys, forms and the project file are therefore the same
code as for effects on layers.

| Kind | Inputs | Gives |
|---|---|---|
| Layer | - | a layer, folder, symbol or clip group with its effects and mask |
| Rest | - | every layer no Layer node shows |
| Effect | picture, mask | any effect of the catalogue |
| Blend | below, above, mask | `above` laid on `below` |
| Matte | picture | white where the picture is (alpha, brightness or a colour) |
| Move | picture | placed, turned, sized |
| Colour | - | a fill or gradient over the camera frame |
| Time | picture | held on a frame or shifted |
| Switch | 1..4 | one of them |
| Group | - | nothing: it only gathers nodes under one name |
| Output | picture | the picture (the one without a name) or a named pass |

Links that would make a loop are refused. A node whose layer was deleted stays,
says so and gives nothing.

## Same picture as the layers

The chain that ends in the main output (through `below`) is the **trunk**. It is
not calculated as images that are then mixed: each step is drawn straight onto
the picture, by the same `Renderer` function that draws that layer in the layer
stack (`Renderer::drawChild`). A Blend left at "As the layer" is exactly one
turn of the loop that draws a folder's children, so blend modes, masks,
clipping, adjustment layers (an adjustment layer laid on a picture changes what
is below it), folders, symbols and the camera come out pixel for pixel.

As in the layer stack, a picture that is adjusted is put together on a sheet of
its own and laid on the paper at the end.

"Make nodes from the layers" builds one Layer node per top-level layer and a
chain of Blend nodes. Layers made afterwards are not in the graph's list of
known layers: they are drawn on top. A known layer whose node was deleted stays
away.

## Calculation (`render/nodes`)

`Renderer::drawLayer` on the scene's root hands over to the graph when there is
one, so canvas, playback, thumbnails, export, pages and the camera agree. Views
that pick layers (solo, check views, merging) keep showing the layers.

- Only what the output needs is calculated, only at the size and part the
  painter shows. Nodes that are not connected cost nothing.
- Anything that is not on the trunk is an image of the destination's size.
  Move changes the stage transform its input is drawn with, so nothing is
  resampled or cut off; Time changes the frame.
- Layers are rasterised in bands on the render threads where the layer stack
  could do that; effects use their own threads.
- **Cache.** The canvas passes a `nodes::Cache` and the change stamps of the
  layers. The key of a picture is a hash of everything it is made of: the
  node's settings at this frame, the keys of its inputs, and for a layer the
  stamps, drawings, places and effect values of what it shows. Nothing is ever
  thrown away by hand: what changed has a new key, everything else is found
  again. A held frame shares its pictures. The cache takes at most half of the
  memory set aside for frames and drops what was used longest ago.
- Export and thumbnails pass no cache and calculate exactly.
- On the trunk only what the layer stack itself draws on a sheet of its own
  (effects, masks, blend modes) is kept, and laid down with the same call, so
  the canvas is the same to the last bit. Plain layers are drawn straight on.
- A pen stroke redraws a window around the pen when no effect reaches further
  than a known distance, as with effects on layers; otherwise the whole
  picture, where only the drawn layer is calculated again.

The interface thread does the calculation, as it does for effects on layers:
while a setting is dragged the canvas shows half the size and sharpens when the
button is let go.

## The panel (`panels/nodes`)

Left to right. `NodeEditor` paints the graph itself and only the nodes in view;
small pictures are made one at a time when the program is idle.
"Node settings" is a panel of its own. Looking at one node's picture is a view
option (`ViewOptions::viewNode`), not part of the document.

## Hybrid scenes

Insert > 3D > Hybrid Scene (`hybrid day|evening|night|comic` for connected
apps) makes one shot out of a 3D set and drawings. Without a 3D layer it adds a
street. Above it come an empty vector layer "Character", which is the current
one, and "Effects"; and this graph: sky gradient, the set's colours under a
Tones node fed by its shade pass, ink lines, a haze in the sky colour by
distance, the character (through "In front", tinted a little, with an edge of
the scene's light and a flat shadow), a colour mood, the drawn effects, and a
light finish (bloom, vignette). Everything stays a layer or a node: draw on
"Character" and the composed picture is there at once. Running it again with
another mood replaces the graph and sets the sun; drawings stay.

Three kinds of node serve this:

| Kind | Inputs | Gives |
|---|---|---|
| 3D pass | - | one pass of a 3D layer: finished picture, colours, shade, lines, depth (white far off, between `near` and `far`), chosen objects |
| Tones | shade, colour | the shade in 2 to 4 steps with a colour each, soft or hard, plain, dotted or hatched, over the colours |
| In front | picture | the picture with what the set hides cut away: nearer than `distance`, or behind a named `object`; without a picture the matte itself |

To let the character walk behind a tree, set "In front" to the tree's name or to
a distance in metres. `nature NAME` adds its layer over the drawn effects,
`nature NAME ... behind` under the character.
