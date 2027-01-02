---
title: Draw order
---

[Home](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Direct Draw](direct-draw.md) · [Render Target](render-targets.md)

# Draw order

> **Audience:** Effect Artists & Designers — decide which renderer of an effect draws first (smoke behind sparks behind a flash), and how the effect sorts against other effects.

An effect needs two kinds of ordering:

- **Local order:** inside one effect, which renderer draws first. Translucent
  draws cover what was drawn before them, so the first one ends up behind.
  You decide this as part of the look.
- **Global order:** between effects, and against the game's own translucent
  objects. This is a **Sort Group**'s **Global Order**.

Both are edited in one place: the **Draw Order** card of the document.

## The Draw Order card

The root overview (the document's cards) has a wide **Draw** card along the
bottom, below the Effect Graph card. Drawing is the last step of the flow, so an
arrow leads from the Effect Graph down to it. Its left half is the **Draw Order**
card (the right one is [Quality and LOD](quality-lod.md)). It shows a summary per
scope: each Sort Group with its number of renderers, then each Render
Texture slot.

For example, `Effect: Default (6)` is one Sort Group with six renderers in the
effect's own scope; slots and Spawnable Groups follow, separated by `|`.

[![The root cards of the ReferenceExplosion sample: the Draw card with Draw Order and Quality and LOD along the bottom, below the Effect Graph card](images/editor/root-cards-en.png)](images/editor/root-cards-en.png)

**Edit Graph** on the card (or a double click) opens the **Draw Stack**. The
breadcrumb then reads `… › Draw Order`; the document crumb returns to the
cards.

## The Draw Stack

The Draw Stack is one list for the whole document:

[![The Draw Stack of the ReferenceExplosion sample: the Effect scope, its Framebuffer with the Default Sort Group and six renderers](images/editor/draw-stack-en.png)](images/editor/draw-stack-en.png)

- **Scopes.** The effect itself and each Spawnable Group are separate scopes,
  because every Spawnable instance is sorted on its own. A renderer moves
  only inside its scope. At one place, the effect's own draws come before
  (behind) those of its Spawnable Groups; to turn that round, change the
  **Global Order** of a [Sort Group](#sort-groups-and-global-order).
- **Entries are renderer cards**, not nodes: a particle with a Sprite and a
  Ribbon renderer has two entries, and they can sit apart. Each entry shows
  the name of the node that holds it (the **Particle** card or **Direct Draw**) and its card.
- **Higher in the list draws first** (behind).
- **Drag** an entry to change its order. Under the Framebuffer, drop it into
  another Sort Group to move it there, or drag it into another compatible
  Target section (when the renderer accepts that Target) to reassign its Target.
  You can also change **Target**, **Sort Group**, and **Sort Order** directly in
  the renderer's **Inspector** (see [Render Targets](render-targets.md)).
  Each drag or Inspector change is one undo step.
- **Click** an entry to open its node: a **Particle** card on the GPU opens its Flow, other
  renderers select their node in its graph.
- **New renderers go to the end** of their section (their Sort Group, or the
  first group, under their Target). Nothing is ever "not in the order".
- **Sections per Target.** The Framebuffer section is split into Sort Groups;
  each Render Texture slot has one plain list. Libera draws the slots itself,
  in this order (order matters for the Alpha and Multiply blends).
- Sorting of the particles *inside* one renderer (by distance, age or none)
  stays a renderer setting.

## Sort Groups and Global Order

A scope starts with one Sort Group, **Default**, with Global Order 0.

- **+ Add Sort Group** adds Group1, Group2, … at the end of the scope's list.
- Edit a group's **name** in place: a letter, then letters, digits and `_`
  (at most 64), unique in the scope. Renderers in the group follow the new
  name.
- **Global Order** (−128 to 127) places the whole group against other effects
  and the game's translucent objects, whatever their distance: a higher value
  draws in front. Inside a group, and between groups of one effect at one place
  with the same Global Order, the Draw Stack order applies.
- **✕** removes a group; its renderers move to the end of the first group. A
  scope always keeps one group.

## What is stored

The order is ordinary data of the document, so copy, paste and undo treat it
like any parameter:

- Every renderer card has two hidden parameters: `sortGroup` (the name of its
  Sort Group; empty means the scope's first group) and `sortOrder` (a number;
  lower draws first inside its scope, Target and group). A renderer that
  names a group that no longer exists draws in the first group.
- The effect's Sort Groups are saved with the document; a Spawnable Group keeps
  its own in a hidden parameter.
- The exported package gives each renderer its place in its scope's part of the
  Draw Stack (0, 1, 2, …, counted for each Target), and under the Framebuffer
  also its Sort Group's index. The runtime puts the scopes in a row. Each scope lists its Sort Groups
  (name and Global Order).

AI clients read and edit the Draw Stack with `libera_draw_order`,
`libera_draw_order_move` and `libera_draw_order_groups` (see the
[MCP guide](mcp-guide.md)).

## How engines apply it

The editor stores the order and writes it into the package. In the engine,
every renderer of a scope that draws into the Framebuffer sorts from one
point, with a tiny step (1 mm) per place in the Draw Stack. For the effect's
root that point is the effect's owner; for a Spawnable instance it is the
position of the group's **Instance Matrix** ([Graph and Spawnable Groups](groups.md)),
the effect's world origin when that pin is not connected:

- Two effects sort by their owners' distance from the camera; inside one
  effect the Draw Stack decides.
- A Sort Group's Global Order becomes the engine's priority for translucent
  draws, so it wins over distance.
- Culling still uses each renderer's real bounds, or a box around the owner
  that contains them.

Limits in this version:

- Two effects at exactly the same distance from the camera can interleave
  where they overlap.
- Global Order 0 leaves a material's own priority as it is. In Unity any other
  value draws with a copy of the material that differs only in its render queue
  (blending, depth and sides stay the material's) and takes over the shader,
  properties and keywords of the original every frame.
- Opaque draws ignore the order.
- Decals follow the order too, but without the distance from the camera: [Decals on top of each other](decal-renderer.md#order).

The particles inside one CPU Sprite or Model renderer are ordered by that
renderer's **Sort particles** setting ([Draw smoke back to front](cpu-particles.md#sort-particles)).

See [Engine differences](engine-differences.md) for what differs between engines.

## Bounds

Engines cull and sort a draw with its bounds: the box it stays inside. Every
renderer card says how that box is found, in the Inspector under
**Advanced** (Bounds, Bounds padding, Bounds center, Bounds half size):

- **Auto** (CPU and Direct Draw renderers, the default): the engine measures
  the drawn instances each frame and grows the box by **Bounds padding**
  (metres on every side, default 0.5) for sprite size, Render Graph offsets
  and wobble.
- **Fixed**: the box you set, **Bounds center** and **Bounds half size**
  (metres, every half size above 0), grown by the padding. Renderers on GPU particles are
  never Auto (their positions never reach the CPU): they start Fixed with a
  5 m half size at the owner and no padding, and the Inspector offers Fixed
  and Camera. A **Ribbon Renderer** on the GPU, and a Direct Ribbon Renderer that draws GPU particles, must
  not be Auto either; a Ribbon card on the GPU starts that way.
- **Camera** (any renderer, GPU included): the same box, but centred at the
  drawing camera's position plus Bounds center, on world axes, re-placed every
  frame. Use it for renderers that draw around the camera with
  [Camera Wrap](render-graph.md#camera-wrap-rain-snow-dust); Fixed with a
  Camera Wrap fails to compile. With several views (split screen), every view
  has the box at its own camera.

The box is in the scope's space, not the Draw Matrix's: the effect's owner for
the root, the Instance Matrix's position (with the owner's rotation and scale)
for each Spawnable instance, the same point the draw order sorts at. A renderer
whose Draw Matrix moves it far from that point needs a larger box, or Auto. A negative padding, a half size of 0 or less, or Auto on a GPU renderer
fails to compile and names the renderer. The package gives each renderer its
`bounds` next to its `target`.

### When a GPU effect vanishes {#outside-the-box}

An engine does not draw a renderer while its box is out of view. When GPU
particles fly out of their box, they vanish as soon as only that part is on the
screen. So the preview in the engine measures where GPU sprites, models and ribbons
are drawn, from the moment the preview of your last edit began:

- When something was drawn outside, the renderer's card in the **Particle** card, its
  Inspector and **Problems** say how far, and on which side: "2.5 m past the side
  +X, 1 m below (−Y)". A distance under 1 cm is left out.
- **Fit the box to the preview**, on the card and in the Inspector, sets Bounds
  center and Bounds half size so that everything seen is inside, with 10 % room.
  Bounds padding stays. It is one undo step, and nothing changes a box unless you
  press it. Let the effect play to its end first: only what was drawn counts.
- When the particles stay around a camera that moves, the text advises the mode
  **Box at the camera**. No fixed box holds those for long.

What only happens in the game was not seen: other values from the game, an owner
that moves fast, a longer life. Give such an effect more room by hand. The
preview does not measure metaballs, decals, a material that moves the vertices
(World Offset), or renderers inside a linked effect. A box that is much too large
costs time, because the effect is then drawn when nobody sees it.

A game does not measure anything.

## Next steps

- [Render Target](render-targets.md): Targets, slots and their blends.
- [Graph and Spawnable Groups](groups.md): scopes and instances.
