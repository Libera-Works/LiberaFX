---
title: Procedural models, textures and materials
---

# Procedural models, textures and materials

> **Audience:** Effect Artists & Designers — generate meshes, textures, and materials directly inside LIBERA FX without importing external assets.

Build reusable model geometry, textures and materials inside the effect graph. Choose the resource you want to make, open its Flow workspace, then connect its output to a compatible consumer.

For a glowing particle, begin with a texture and material. For a ring, plane or other generated shape, begin with a model.

![Procedural Model Flow with ordered stage cards and the main Inspector](images/editor/procedural-model-flow-en.png)

This editor capture shows how to select a step and edit its settings. It shows the authoring interface, not an engine-rendered result.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Create and connect resources

1. In **Node List → Procedural**, add **Procedural Model**, **Procedural
   Texture** or **Procedural Material**. Double-click a producer to open its
   Flow workspace in the main window. A new Procedural Model is a box of one metre;
   its first card changes the **Shape**.
2. In **Procedural Model** (as well as **Procedural Texture** and **Procedural Material**),
   right-click a card or the flow canvas to add stages (inserting directly below the
   selected card when one is selected). Stages run from top to bottom. Select a card
   to edit its settings and optional custom **Name** in the editor's **Inspector**
   (custom names also label the pin groups on the graph node), switch the Inspector
   preview between **Result** and **Selected**, or click a card's expand arrow to
   preview that stage inline. Steps can be reordered by dragging or via the context menu,
   and removed with **Remove** or Delete.
3. Add a **Direct Draw**, double-click it, add a **Direct Model Renderer** with
   **+ Add Renderer**, and connect the model output to the **Model** pin that
   appears on the Direct Draw node (the same pin also takes an **Engine Model**).
   CPU and GPU particles have Model renderers with the same pin (on the particle
   node, named *card name: Model*).
4. Connect texture outputs to a material's **Texture 0**–**Texture 3** inputs and use
   **TextureSample** operations in the material. Connect the material output
   to a renderer's **Material** pin: every Sprite, Model, Metaball and Ribbon
   renderer has one, CPU, GPU and Direct alike (a Decal renderer takes only an
   Engine Material). On a ribbon the material reads
   the joined particles' values: see [A Procedural Material on a ribbon](ribbon-renderer.md#procedural-material). Renderers take
   textures only through a material: a Procedural Texture never connects to a
   renderer directly.

A texture pin also takes an **Engine Texture**, a picture that you made in another program and
imported into your engine. Choose it once for each target engine
([Engine resources per engine](production-workflow.md#engine-resources)). The engine loads it with its
own import settings: colours marked as sRGB arrive as linear light, and mipmaps are used.
Two choices on the **Engine Texture** say how a Procedural Material reads it, the same in each engine:

* **Edge**: **Repeat** starts the picture again at its edge. **Stop** keeps the colour of the edge. Choose **Stop** for a picture
  that you put up once: then no colour of the opposite side shows at its edge.
* **Read as**: **Colour**, or **Normal map**. A normal map gives the same direction as the operation **Normal Map**, so you
  connect it to **Normal**. Choose **green down** or **green up**, as the program that made the picture wrote it. If bumps look
  like dents in light from above, choose the other one. In Unity and in Unreal, import the picture as a normal map.

An Engine Material reads its textures with the engine's own settings, so it refuses an Engine Texture with another choice than
**Repeat** and **Colour**.
The preview of LIBERA FX has no picture of your engine, and shows white in its place.

No imported engine mesh or image is required for these generated resources.
Continuous numeric values can also be driven by graph connections. A node has a pin
only for the values you expose: select the step (for a model, a modifier), and in the Inspector click the pin
icon right of the value (**Expose as pin**). Click it again to remove the pin and
its wire.

## Show a model, texture or material as Stack or Nodes {#stack-and-nodes}

A Procedural Model, Texture or Material is one graph with two displays. The switch
**Stack / Nodes** is at the top of the editor while it is open.
These pictures show one material: a soft glow with noise in it.

![The material as Stack: a card for each step, and a Calculation button for Invert, Multiply and Saturate](images/editor/procedural-material-stack-en.png)

![The same material as Nodes: each step is a node with a small picture of its result](images/editor/procedural-material-nodes-en.png)

* **Stack** shows the steps as cards from top to bottom. It is the quick way for
  a few steps after each other.
* **Nodes** shows the same steps as nodes and wires, each with a small picture of
  its result. Use it to branch, to mix two results, or to read one result twice.

An edit in one display is in the other at once. The choice is saved on the node, so
it opens the same way next time. A new one opens as Stack. The
display never changes the result.

In the stack:

* A small round **Calculation** button stands for maths steps (Multiply, Power,
  Saturate, Invert...) that are wired together. Click it to see and edit them in
  Nodes.
* A step marked **unused** does not reach the result. It stands below **Result**.
* Below a name, `#3` means that the step reads step 3.

A model starts with a **Shape**, a [Sweep](#sweep) or a [Point Set](#start-from-an-imported-model), followed by its modifiers and the **Result**. It can
also [have branches](#merge-and-copy-to-points). A node without a wire to the result
stays in the graph, and you see it in Nodes only.

**Twist**, **Wave** and **Noise** have a **Speed**: the model moves while the effect plays, without a wire.
For Twist it is in degrees per second, 0 by default. The twist travels along the axis and never gets
tighter, so on a twisted band the thin places, where you see its edge, run along it. Without an
Angle the whole model turns around the axis. A model that moves has the
[lower limits](#merge-and-copy-to-points). It can be the source of a [Point Set](point-sets.md), whose points then
move with it for particles, but **Copy to Points** cannot read that Point Set.

In both displays, **Expose as pin** right of a value in the Inspector gives the
model, texture or material a pin for that value in the parent graph.

In Nodes, the Inspector shows the resolution, the blend settings and the preview of
the result while no node is selected.

The preview and the small pictures on the nodes draw a material with example values:
a white particle at half of a life of one second (its seed is 0.5, its custom values are 0),
white in an empty texture slot, and no fade by depth or distance. A result with no
alpha at all is data and not a colour, such as the offset of a distortion ring. Its
picture shows the values: grey is 0, lighter is more, darker is less. The line under
the picture says how much white and black stand for.

The numbers of a colour are linear light, as in the engines. The editor converts
them for your screen in every place that shows a colour: the picture, the swatch,
the ramp, the curve and the color window. So 0.5 looks lighter than the middle of
black and white. A saved PNG and a picture of one number keep the plain numbers.

A node whose result is one number, such as an age, a noise or a radial gradient, shows
it as an opaque grey: 0 is black and 1 is white. Click the picture to see it with its
transparency instead, and click again to go back. This lasts while the graph is open.
Choose the look that all these pictures start with in **Settings → Appearance →
Pictures of single values**. Colours always show their transparency on a checkerboard.

## Build a model from several shapes {#merge-and-copy-to-points}

Two nodes of a Procedural Model read more than one geometry. Add them like a
modifier, in the stack or in Nodes.

![The model of the sample DirectPetals as Nodes: a petal, its modifiers, Merge and Copy to Points, each with a small picture](images/editor/procedural-model-nodes-en.png)

* **Merge** joins up to eight geometries into one model. They keep their places, and
  nothing is welded. A new input appears when the last one is wired. The pivot is the
  one of the first input.
* **Copy to Points** puts one copy of **Geometry** on each point of **Points**. A
  corner where several faces meet is one point, so a Box with one segment gives
  8 copies.

Settings of **Copy to Points**:

* **Points from**: **Geometry** takes the points of the second input. **Point Set** takes
  them [from a Point Set of the effect](#copy-to-a-point-set); the input then goes away.
* **Stand along normals**: the +Y direction of each copy points away from the surface.
  Off: every copy stands upright.
* **Scale from / to** and **Rotation from / to (degrees)**: each copy gets a
  random value between the two ends. The same **Seed** always gives the same copies.

When you add one of them in the stack, it reads the card above it and a new small
**Shape** for its second input. The card says which steps it reads, such as `#4, #5`.
Modifiers below a card belong to that card's branch. When you remove a Merge or a
Copy to Points, the first input stays and the branch that was only there for it goes.

Copies multiply the size of a model. The limit is 65,536 vertices and 131,072
triangles, or 16,384 and 32,768 when a pin of the model is wired or a **Speed** moves it. It holds for each
step, and the error names the step that is too large.

### Copy to the points of a Point Set {#copy-to-a-point-set}

Set **Points from** to **Point Set** and choose a [Point Set](point-sets.md) of the
Attribute Graph. So one model can stand on an engine mesh or along a spline of the game.

* It can read a Procedural Model, an engine mesh without a skeleton, and a spline
  (one copy on each knot, standing on the upper side of the spline). Particles and other points that move or
  change their number cannot be read; the error says why.
* The points are read once, when they are there. The model does not follow a mesh or
  spline that changes later. Play the effect again to read it again.
* The model draws nothing until the game has given the mesh or the spline. The engine's
  log then has one message with the names of the model and the Point Set. The model
  appears as soon as the points are there.
* The limits are checked with the real number of points. If the model is too large, it is
  not drawn, and one message says so.
* The local preview cannot show such a model: play the effect in an engine.

The sample `DirectPetals.lfxproj` is one model: a bent Leaf repeated around a middle,
merged with a Sphere, and copied to the points of a larger Sphere. The angle of its
Bend is a pin, so **Instance Age** opens and closes all flowers.

## Change only a part of a model {#part}

A modifier changes the whole model. To change only a part, add a **Part** before it. Every step after the Part changes only
what the Part selects, until the next Part. A Merge, a Copy to Points and a Keep Part also end it.

| Select by | What is in the part |
| --- | --- |
| **Box** | The points in a box with a **Center** and a **Size** in metres |
| **Face direction** | The triangles that face along **Direction**, up to **Angle** degrees away from it. The top of a model: 0, 1, 0 |
| **UV** | The points between **UV from** and **UV to** |
| **Every few triangles** | **How many** triangles out of each **Out of**, from number **First** on |
| **Everything** | The whole model again: ends the part before it |

* **The rest instead** selects what the rule leaves out.
* **Keep Part** removes the triangles that are not in the part. For example, a Box, a Part by **Face direction** and a Keep Part
  leave only the lid. Use Part by **Every few triangles** and Keep Part to make a model that falls to pieces.
* A modifier that adds points (Array, Subdivide, Solidify, and a Mirror that keeps the original) cannot change only a part.
  The error says so. Put a Keep Part before it: then the part is a model of its own, which a **Merge** joins to the rest.
* When the points move before the Part, a part by Box or Face direction follows them from frame to frame. A Keep Part cannot
  follow it, because the number of triangles would change; the error says what to do instead.

In Nodes, the two are called **Geometry Part** and **Geometry Keep Part**.

## Sweep a section along a path {#sweep}

**Sweep** moves a section along a path and makes one skin from it: a tornado, a
tentacle, a tube or a flat trail. A model starts with it instead of a Shape: on the
first card, set **Starts from** to **Sweep**. In Nodes, add a Sweep and wire it to a
modifier, to Merge or to Copy to Points.

![The sample DirectTornado as Stack: the Sweep card, with its path in the Inspector](images/editor/procedural-model-sweep-en.png)

* **Path**: a **Line** goes up from the origin, a **Circle** lies on the ground, and a
  **Helix** turns around the up axis from one radius to another. **Spline (Point Set)**
  follows [a spline of the Attribute Graph](#sweep-along-a-spline). **Segments** is the
  number of parts along the path.
* **Section**: **Round** has **Sides** corners, so 3 is a triangle and 4 is a square.
  **Opening** below 360 degrees leaves a gap. **Cap ends** closes the two ends. **Strip** is
  flat, and its width is twice the radius.
* **Radius** and **Twist** each have a curve. The left end of a curve is the start of the
  path and the right end is its end. The curve is multiplied by the number above it.
* **Start** and **End** (0 to 1) choose the part of the path that is drawn.
* **Texture along the path**: **Stretch** puts the texture once on the part that is
  drawn. **Tile** repeats it, and one repeat has the length that you give. The first coordinate of
  the texture goes around the section.

**Radius**, **Twist**, **Start** and **End** can be pins, so a beam can grow and a tornado can
tighten while the effect plays. The curves stay as they are.

* On a whole **Circle** or closed spline the last ring joins the first one, if the radius curve has the same value
  at both ends and the twist fits the section (a square: 90 degrees). If it
  does not fit, the Inspector shows the nearest twists that do (not for a spline).
* Along a Point Set with several curves, **Radius**, **Twist**, **Start** and **End** can take a value from an
  attribute of each curve: letters that are drawn one after the other (`Letter`), or [branches that get thinner](branches.md).
  The skin keeps the attributes of its curve. This is not possible with an Engine Spline.
* When the radius is larger than the bend of the path, the skin goes through itself. Use a
  smaller radius or a wider path.
* The limits are 256 segments and 128 sides, and those of [every model](#merge-and-copy-to-points).

The sample `DirectTornado.lfxproj` is a Sweep along a line of 4 m: narrow at the ground,
wide at the top, with a twist. A **Noise** that moves lets it sway, and **Instance Age** drives the
pin of **End**, so it grows from the ground. A second, wider Sweep is around it. The materials of
both are [Masked](#blending): the rim of the funnel is torn, and only streaks are left
of the wider layer. A CPU Particle makes the dust at the foot.

A twist turns the corners of the section. If you see small teeth in the outline, use more
**Sides** as well as more **Segments** (the sample has 48 and 96).

### Sweep along a spline {#sweep-along-a-spline}

Set **Path** to **Spline (Point Set)** and choose a [Point Set](point-sets.md) of the
Attribute Graph. It must be a spline: a **Procedural Spline**, or an **Engine Spline**
that the game gives.

* The skin stays where the spline is. The up direction and the roll of the knots turn the
  section, and the scale of a knot multiplies the radius.
* Where the spline turns at once, for example in the corner of a letter, the skin gets one more ring, so it
  is as thick there as beside it. A very sharp corner is cut at twice the width.
  Corners are pointed; for round ones, give the spline a small bend there. A tiled texture fans out next to a
  corner: more **Segments** keep that nearer to it.
* The model draws nothing until the game has given the spline. The engine's log then has
  one message with the names of the model and the Point Set.
* The skin follows an **Engine Spline**: move the spline or its knots while the effect plays,
  and the skin moves too, also with a new number of knots. It costs nothing while the
  spline rests. A model that follows can have 16,384 vertices, or 32,768 triangles.
* When the game takes the spline away, the skin stays as it was last.
* Whether the two ends join is decided by the first spline. If the game opens or closes the
  spline later, play the effect again.
* With **Texture along the path** set to **Tile**, one repeat keeps its length when the spline
  gets longer.
* The local preview cannot show such a model: play the effect in an engine.

The sample `DirectVine.lfxproj` has a **Procedural Spline** with the name Path. A Sweep makes
the stem along it, and **Copy to Points** puts a leaf on each knot of the same Point Set.
**Instance Age** drives the pin of **End**, so the vine grows. The scale of the leaf is a pin too (a
**Transform** before the copy), so the leaves open when the stem has arrived. The same works with a spline that
the game sends: use an **Engine Spline** in place of the Procedural Spline.

For a beam of light along a spline of the game, use a ribbon that faces the camera instead of a
tube: see the sample `CpuSplineBeam.lfxproj` and [Glowing line](#glowing-line).

## Fill lines with a surface {#fill}

**Fill** makes a flat surface inside closed lines: a sign, a plate, a star or a flat ring. A model starts with it: on the
first card, set **Starts from** to **Fill**. In Nodes, add a Fill and wire it as you wire a Shape.

The lines come from Point Sets of the Attribute Graph: a **Procedural Spline**, or a **Text** with *Points: Curves*.

**A plate with a hole:**

1. Draw two closed Procedural Splines, one inside the other. Wire both into a [Join Lines](point-sets.md#join-lines) card, and this into a Point Set Output.
2. Choose that Point Set in **Lines**.
3. Set **Holes** to **Every inner line**.
4. Add **Solidify** after the Fill for thickness. **Smooth below** decides which corners of the side stay sharp: those that turn by more degrees.

| Setting | What it does |
| --- | --- |
| **Lines** | The Point Set with the lines. All its lines are filled together |
| **Holes** | **By direction**: an inner line makes a hole when it runs the other way round, as the letters of a font do. **Every inner line**: each inner line makes a hole, and a line inside the hole is a surface again |
| **Precision** | How far the edge may lie beside a curved line, in metres. Smaller values make more points |
| **Inner points**, **Distance** | Points inside the surface too, about this far from each other. Use them when a Bend, Twist or Wave follows, or when particles start on the points |
| **Flip faces** | The surface faces the other way |

* The card says it when a line is not closed (a straight edge joins its ends), when an inner line makes no hole, and when the lines enclose nothing.
* The surface is flat. Points beside the plane of the lines are put onto it.
* The texture lies over the box around all lines: its top left corner is (0, 0).
* The lines stand still. An Engine Spline, which the game can move, cannot be filled.
* A Fill takes one Point Set. [Join Lines](point-sets.md#join-lines) puts the lines of several cards into one.

### Letters with a face and thickness {#solid-letters}

1. In the Attribute Graph add a [Text](point-sets.md#text), set **Points** to **Curves**, and wire it into a Point Set Output with the name `Word`.
2. Add a Procedural Model that starts with a **Fill**, and choose `Word` in **Lines**. Leave **Holes** at **By direction**: the holes of A, B and 8 are right.
3. Add **Solidify** for thickness, and any modifier after it.

* **Each letter is filled alone.** Letters that overlap stay two surfaces.
* **UV0** is the place in the whole word, **UV1** the place in the letter: use UV1 for a picture on each letter.
* **Particles from the faces:** put the model into the Attribute Graph with a Point Set Output of its own, and choose it in **Emit from Shape** with **Surface**. **Read Point Attribute** gives each
  particle its `Letter`, `Line`, `LetterPlace` and `LetterCenter`, so [One by One](one-by-one.md) can let the letters start one after the other.

#### Each letter turns in after the one before {#letters-in-turn}

1. Add **Geometry Transform** after Solidify. Turn on **Use custom modifier center**, and show **Rotate Y** and **Center X** as pins of the model.
2. Beside the model add two **Read Point Attribute** cards and leave their **Location** empty: the name `Letter`, and `LetterCenter` with the type Float3. Name the second card `Middle`.
3. Write two formulas on the pins of the model:

   | Pin | Formula |
   | --- | --- |
   | Rotate Y | `(1 - clamp((time() - Letter * 0.1) / 0.4, 0, 1)) * 90` |
   | Center X | `breakVector3(Middle).x` |

Without a Location, Read Point Attribute reads **the vertex itself**. Each letter then has values of its own.

* It works with every attribute that reaches the card: those of a [Point Attributes](point-sets.md) card too, such as the brightness of a picture. **Read Point Attributes** gives UV0, UV1 and Color in the same way.
* Transform, Twist, Bend, Taper, Wave, Swirl, Noise, Round and Inflate take such values. Cards that make new points, as Solidify, do not, and the message names the card. A **Sweep** along the curves of a Point Set takes them too, one value for each curve.
* **Copies** work in the same way. After **Copy to Points** read `Copy`, the number of the copy from 0 on, and `CopyCenter` (Float3), the place it stands on: `Copy * 0.1` in place of `Letter * 0.1`. Particles that are born on the model can read both too.
* The cost goes with the number of **different** values: 26 letters are 26 calculations, however many vertices they have. An attribute that differs at every vertex costs one for each vertex.

## Turn a profile around an axis {#revolve}

**Revolve** turns a line, the profile, around the up axis and makes one skin from it: a
shock wave ring, a dome, a shield or a vase. A model starts with it: on the first card, set
**Starts from** to **Revolve**. In Nodes, add a Revolve and wire it as you wire a Shape.

![The sample DirectDomeBurst as Stack: the Revolve card of the wave, with its profile in the Inspector](images/editor/procedural-model-revolve-en.png)

| Profile | What it is | The value with the curve |
| --- | --- | --- |
| **Upright** | A line that goes up from the origin, as long as **Height** | **Radius**: the distance from the axis |
| **Flat (a ring)** | A line on the ground, from **Inner radius** to **Outer radius** | **Height**. It can be below 0 |
| **Spline (Point Set)** | [A spline of the Attribute Graph](#sweep-along-a-spline) | **Radius scale**: the distance from the axis is multiplied by it. Use 1 for the spline as it is |

**A vase:** choose **Upright** and draw its outline in the curve. The left end is the foot and the
right end is the rim.

**A shock wave:** choose **Flat**, and let the curve start at 0, rise and end at 0. The ring gets a crest.

* **Profile segments** and **Segments around** make the skin smooth.
* **Angle** below 360 degrees leaves the skin open, like a slice of cake. Its two sides are not closed.
* Where the profile touches the axis, the skin is closed in one point. **Cap ends** closes the other ends, but not those of a flat profile.
* **Twist** turns the ring at each place of the profile, so a texture lies in a spiral.
* **Flip faces** makes the skin face the other way. An upright profile that goes up faces outwards, and a flat one faces up.
  A spline that goes down faces inwards.
* **Start**, **End** and **Texture along the profile** are those of a [Sweep](#sweep). The first
  coordinate of the texture goes around the axis.

The value with the curve, **Twist**, **Start** and **End** can be pins, so a dome can rise from the ground. Edges are shaded smoothly,
also at a corner of the spline.

The limits are 256 segments along the profile and 128 around the axis, and those of [every model](#merge-and-copy-to-points).
The card cannot draw a model that reads a Point Set: play the effect to see it.

The sample `DirectDomeBurst.lfxproj` has two of them: a flat wave that runs over the ground, and an upright dome
whose pin of **End** lets it rise.

## Bend, twist or repeat an imported model {#start-from-an-imported-model}

A model of your game engine can be the start of a Procedural Model:

1. In the **Attribute Graph**, add an **Engine Mesh**, wire it to a **Point Set Output** and give the
   Point Set a name, for example `Rock`. [Use engine meshes](point-sets.md#use-engine-meshes) shows how to
   bind the asset.
2. In the Effect Graph, open a Procedural Model, select its first card and set **Starts from** to
   **Point Set**. Choose `Rock`.
3. Add the steps below it, as after a Shape: **Bend**, **Twist**, **Array**, **Merge**...

* **The model needs enough vertices.** Bend, Twist, Wave and Noise move only the vertices it has, and nothing adds more.
  A cube with vertices at its corners alone stays straight between them. When a bend has edges, cut the model into more
  segments along its length in your modelling tool. The built-in cubes of the engines differ here: Unreal's has a row of
  vertices at half its height, so the same twist gives it another outline than Unity's and Godot's.
* The model keeps its UVs and its vertex colours, 0 to 1. The colours are multiplied with what the
  material shows. Its normals stay as they were imported until a
  step moves its points. Then they are calculated again, and hard edges stay hard.
* All of it is drawn with the one material of the renderer, also when the asset has several material slots.
* The limits are those of every Procedural Model: 65,536 vertices and 131,072 triangles, or
  16,384 and 32,768 when it changes while playing. When the asset has more, nothing is drawn, and the
  engine's log says so.
* A **Skeletal Mesh** cannot be the start, because a skeleton moves it. An emitter can still follow it.
* The local preview cannot show the model: play the effect in an engine.

**Emit from the changed model, too:** put the Procedural Model into the Attribute Graph and wire it to a second
Point Set Output, for example `BentRock`. Now particles start on the bent model, and a
Procedural Model that starts from `BentRock` draws the same shape. Point Sets can read each other in a row, but not in
a circle: the error names both. When the model of a Point Set gets too large, the set is empty, and one warning in the
engine's log says which set and why.

## Colours, curves and displacement in a picture {#shape-a-picture}

Three steps of a Procedural Texture or Material turn a plain noise into fire, smoke or energy.

* **ColorRamp** gives each brightness a colour. Double-click the strip or press **+** to add a
  key, drag a key to move it, and press Delete to remove it. There can be any number of keys.
  **Smooth** and **Linear** blend between keys. **Step** keeps each colour up to the next
  key, for a toon look. **First and last key** shows these two keys as numbers, which can
  be pins. If the position of one is wired, the keys between them move with it.
* **Curve** sends every channel through a curve that you draw, with the input from 0 to 1. Below 0 and above 1 it keeps the value of that end, or starts again: **Outside 0 to 1** says which, and the curve editor draws it at both sides. When the editor knows what the wire gives, such as -1 to 1 from a **Sine**, it says so, and **Bring to 0 to 1** puts a **Remap** in the wire.
  **Outside 0 to 1** chooses what other inputs give: the value at that end, or the curve again.
* **Displace** moves a **Picture** by a **Map**, such as a noise. Where the map is 0.5, nothing
  moves. **Strength** is the distance in UV, and **Direction** is in degrees. With **Read map as**
  the map gives an amount along that direction, a vector in red and green, or the
  [velocity of a fluid](fluid.md#bend-a-picture). A **Mask** weakens
  the move where it is dark. Without a picture, the step gives the moved UV for another step.

For everything else there are the maths nodes that the other graphs have: Divide, Clamp, Remap, Abs, Step, Fraction, Sin, Cos,
Dot product, CrossVector3, Length, Normalize, Mask Vector4 and Break Vector4. They calculate all four channels of a picture at once.

Point at a pin to see its type: **Scalar** is one number, **Vector2** a UV or an offset, **Vector3** a direction, **Color** a colour
and **Vector4** any four numbers. A maths node gives the widest type that goes into it: a UV times a number is a UV.
Pins and wires have a colour for each type, and a wire is wider the more numbers it carries.
You can join different types. One number goes into every channel, and a pin that needs one number takes the first channel.
Only **Normal** refuses one number and a Vector2, because a direction has three numbers: make it with **Normal Map** or **Compose Vector3**.

* **Remap** moves a range of numbers to another one, for example 0 to 1 to -1 to 1. It is the [Remap of the other graphs](scalar-math-nodes.md#remap).
* **Length** and **Normalize** use as many channels as **Channels used** says: 2 for a UV, 3 for a direction.
  A vector of length 0 stays 0.
* **Mask Vector4** puts the channels in another order. **Break Vector4** gives each channel as a pin of its own.
* An input of Divide, Clamp or Step without a wire is a number on the card. Any other first input without a wire is the UV.

[Draw a flame with nodes](flame-picture.md) shows the first three in the samples `DarkFlame.lfxproj` and `ToonFlame.lfxproj`.

## Play a sprite's flipbook in a Procedural Material

A Procedural Material on a Sprite renderer shows its whole texture until it reads
the renderer's flipbook. Three operations read it:

* **Sprite Flipbook** samples a texture slot at the current cell of the Sprite
  editor animation and crossfades it with the next cell when the renderer's
  **Frame blending** is on. Use it in place of **TextureSample**.
* **Sprite Flipbook UV** gives the UV of the current or next cell, for your own
  sampling or distortion.
* **Sprite Time** gives the phase (0 to 1), the frame position, the frame count
  or the blend to the next cell.

On a renderer without sprite data (a model, or a Sprite without an animation) a
cell is the whole texture and the time values are 0. The editor's local preview
shows the whole texture; play the effect in an engine to see the animation.
The grid **Flipbook UV** operation is separate: it steps a uniform grid from a
phase you connect and does not read the renderer.

## Exposure compensation {#exposure-compensation}

A camera's exposure makes everything in the scene darker or brighter. That is right for a campfire. Magic fire should
often look the same in a cave and in the sun. Put **Exposure Compensation** last in the Procedural Material, before the output:

* **0** (default): the colour follows the exposure.
* **1**: the colour looks the same at every exposure. Values in between mix the two. The opacity never changes.

The sample **ReferenceMagicFire** shows a campfire (0) beside a magic fire (1). What is taken out depends on the engine:

| Engine | Procedural Material | Your own material |
| --- | --- | --- |
| Unreal | the exposure of the view, manual or automatic. With automatic exposure it is the value of the frame before, so a sudden change shows for a moment | the material function **MF_LiberaExposure**, into Emissive Color. In a Custom node: include `/LiberaGpu/Public/LiberaParams/Exposure.ush` |
| Unity, URP | **Post Exposure** of Color Adjustments, if the camera has post-processing on. Use HDR: without it a colour above 1 is cut off | the Shader Graph sub graph **Exposure**, or `LiberaParams/Exposure.hlsl` |
| Unity, built-in | nothing: there is no exposure | the same files, without an effect |
| Godot | nothing: the camera's exposure multiplier does not reach these unlit materials, so they already look the same | `res://addons/liberafx/shaders/params/exposure.gdshaderinc`, for the `EMISSION` of a lit material. In the Compatibility renderer it changes nothing: the camera's exposure does not reach `EMISSION` there |

The code function is `LiberaExposure(light, compensation)` in every engine. Each view uses its own exposure, also in split screen.
Tone mapping and bloom come afterwards and are not taken out. In Godot this is also true of auto exposure (Forward+) and of
the exposure of the tone mapper: no material can read them.

## Blending: Alpha, Additive, Opaque, Masked {#blending}

The material alone decides how it is drawn, on every renderer and in every engine:

| **Blend** | What it draws | Depth and order |
| --- | --- | --- |
| **Alpha** | the colour over the picture, by the opacity | tests depth, does not write it; drawn after everything solid, in Draw Stack and Global Order, particles sorted if the renderer sorts |
| **Additive** | the colour times the opacity, added to the picture | the same |
| **Opaque** | the colour in place of the picture; the opacity does nothing | writes depth and is drawn with the solid objects of the scene; Draw Stack, Global Order and particle sorting have no visible effect |
| **Masked** | as Opaque where the opacity is the **Cutoff** (0.5 by default) or more; nothing where it is less | the same as Opaque |

Opaque and Masked suit toon looks, debris and everything with a hard edge: the edge is at the same place in every engine, nothing
has to be sorted, and a pixel behind another is not shaded. All four are unlit. The **ReferenceToonFlame** sample is a masked flame.

Every engine multiplies the material's result (colour and opacity) by the particle's colour. So a material does not have to
multiply by **Particle Color** itself; if it does, the colour is applied twice. Read it only to do something else with it.

What a fade does with them:

| | Alpha, Additive | Masked | Opaque |
| --- | --- | --- | --- |
| Particle alpha, **Camera Fade**, **LOD Fade** multiplied into the opacity | fades | the shape is eaten away: pixels go as they fall below the Cutoff | nothing |
| **Depth Fade** | fades | always 1 (no fade): the scene's depth cannot be read while solid objects are drawn | nothing |
| To let a distant draw go | LOD Fade | LOD Fade | use Masked instead, or the cull of [Scalability](scalability.md) |

Under a [render target](render-targets.md) slot, an Opaque material writes alpha 1 and a Masked one leaves the pixels below the
Cutoff as they are; the slot's own blend applies to the rest.

**Receive Fog** is on by default: the fog of the scene lies over the effect as over everything else. Alpha, Opaque and Masked go
towards the colour of the fog; light that is added only gets weaker, because the fog behind it is there already. Turn it off for
something that has to stay clear at any distance, such as a marker or a beam. The fog itself belongs to the scene: an effect cannot make or change it.

**Opaque** and **Masked** cast shadows when **Cast Shadows** is on at the card of the Model Renderer or Metaball Renderer that draws them (it is off
at first). Alpha and Additive never do, and sprites and ribbons cast none. What differs between the engines is in [Engine differences](engine-differences.md#opaque-masked).

### Opacity above 1 and below 0 {#opacity-range}

LIBERA FX keeps the opacity as you make it, also above 1 and below 0. The number that counts is the material's opacity times the
particle's alpha, after the fades. With **Alpha** and **Additive** it does this:

| Opacity | The colour | What is behind, with **Alpha** |
| --- | --- | --- |
| above 1 | gets stronger: at 1.5 it is one and a half times as bright | is taken away: at 1.5, half of it is subtracted |
| below 0 | is subtracted | gets brighter: at -0.5 it is one and a half times as bright |

**To keep the opacity from 0 to 1**, make **Clamp** the last step of the material, with the minimum 0, 0, 0, 0 and the maximum
1000, 1000, 1000, 1. The fourth number is the opacity; the colour can still go above 1 and glow. **Saturate** is shorter, but it cuts the colour too.
The particle's alpha comes after the material: if it can leave 0 to 1, put a **Saturate** on it in the Render Graph.

- It needs a picture with HDR. With 8 bits for each colour the graphics card takes 0 to 1, whatever the material says. This is so in
  Unity without HDR, in Godot Mobile and Compatibility, and in a Render Texture with 8 bits.
- **Unreal** keeps the opacity of a translucent material from 0 to 1 itself. LIBERA FX puts the part above 1 into the colour, so the colour is as bright
  as in the other engines. But nothing is subtracted from what is behind, and an opacity below 0 draws nothing.
- An **Engine Material** follows its own shader.
- **Masked** compares the opacity from 0 to 1 with the Cutoff, and **Opaque** does not use it.

## Light the rim of a surface {#fresnel}

Shields, bubbles, ghosts and glass glow where their surface turns away from the camera. The **Fresnel** node of a Procedural Material gives this rim as one number
from 0 to 1: 0 where the surface faces the camera, 1 where it is seen from the side.

1. Put the material on a round model, for example a **Sphere**, or on metaballs.
2. Add **Fresnel** and connect it to a **Color Ramp**, or multiply the opacity by it.
3. **Exponent** sets how thin the rim is: 1 is wide, 3 is the start, 8 is a thin line. It can be a pin.
4. **Glow** set to **Middle** turns it round: 1 in the middle and 0 at the rim.

The sample `ProceduralEnergyBall` is a ball that is only its glowing rim: one sphere, **Fresnel** and a **Curve**. The curve puts the bright line a little inside
the edge and is 0 at the edge itself. So the light fades softly on both sides, and the edge of the model does not show.

- Both sides of a surface give the same, and it works with a perspective and an orthographic camera.
- It follows the normals of the mesh, so a hard edge of a model stays hard.
- A sprite that faces the camera and a flat ribbon have no rim: the value is 0 nearly everywhere. In a render target there is no camera, and it is 0 there too.
- A Procedural Texture has no surface. The node is not offered there.
- The picture on the node shows a ball.

## Soften where particles meet the scene {#soft-particles}

Smoke, fog and fire drawn as flat sprites show a hard line where they cut into
the ground or a wall, and pop when the camera flies through them. Two Procedural
Material operations fade them, as soft particles and camera fade do in other
engines:

* **Depth Fade (soft particle)** is 0 where the scene is right behind the pixel
  and rises to 1 when the scene is **Fade distance** metres behind it.
* **Camera Fade** is 0 closer to the camera than **Fade start** metres and rises
  to 1 over **Fade length** metres.

Multiply the alpha by them: **TextureSample** → **AlphaMask** with
Depth Fade × Camera Fade (**Multiply**) as its second input. The smoke and
fireball layers of the reference effects (**ReferenceSmoke**, **ReferenceFire**,
**ReferenceExplosion**) do this with a 0.6 m depth fade and a camera fade from
0.3 m over 0.7 m.

* Both values are scalars; distances are metres in every engine.
* The editor's local preview has no scene, so both are 1 there (nothing fades);
  so are texture bakes and passes that draw into a [render target](render-targets.md).
* Each engine reads its camera depth texture. Where it cannot, Depth Fade is 1
  (no fade), never a guess: see [Engine differences](engine-differences.md#soft-particles).
* Only the material has these fades. A sprite without a Material has none: connect a Procedural Material with a
  white **Constant**, and multiply its alpha by the fade. (The Sprite Renderer's own settings *Soft distance*
  and *Camera fade* are gone.)

## Fade at a LOD border {#lod-fade}

**LOD Fade** tells the material how far this draw's [LOD transition](quality-lod.md#lod-fade) has gone in the view it is
drawn in. It returns three channels: **fade** (1 = fully shown), **progress** (0 to 1 through the window) and
**direction** (+1 coming in, −1 going out, 0 not switching). Take the fade with **Channel** and multiply your alpha by it.

* A draw whose material has LOD Fade keeps drawing through the transition window; other draws switch at once.
* Each view has its own value: with split screen, one player can see the draw fade while another sees it fully. The
  particles are simulated once for all of them.
* It is 1, 1, 0 (fully shown) in the editor's preview, in texture bakes, on decals and under a
  [render target](render-targets.md).

## Map the RGBA output

A Procedural Material normally writes its colour: the **Output** operation's
value. When the material is drawn under a [render target](render-targets.md)
slot, you often need four separate numbers instead, such as a signed screen
offset in R and G. Select the **Result** card, turn on **Map R, G, B, A
separately (render targets)** and choose a source for each channel: an
operation's **X / R**, **Y / G**, **Z / B** or **W / A** value, or a
**Constant**. Values may be negative or above 1; a signed slot keeps them, and
the Framebuffer clamps as usual. Turn the option off to go back to the colour.

**Distortion Ring (built-in)** in **Add Node** (`builtin:distortion-ring`) is a
ready-made material that uses this mapping. Its **Distortion Ring** operation
gives the shock-wave offset for the quad's UV (**Radius** 0.65, **Width** 0.25,
**Strength** 0.03 screen UV units); the material multiplies it by the particle
colour's alpha and maps it to R and G, with B and A set to 0. Radius, Width and
Strength are material inputs you can wire. The editor preview shows only the
positive part of R and G.

## A line that glows {#glowing-line}

A beam or a trail looks like light when its brightness falls smoothly from the middle to the edge: a nearly white core, a light color, the full color, then nothing. A single bright color looks like a painted stripe. Two materials in **Add Node** have this course ready:

- **Glowing Line for ribbons (built-in)**: for a ribbon, a trail or a beam of two points.
- **Glowing Line for sprites (built-in)**: for a stretched sprite, such as a spark (the group **Stretch by Speed** in the Render Graph).

1. Add one of them and connect it to the renderer's **Material** pin.
2. Pick the color at the node **Line color**. Give its largest channel the value 1; the core gets white by itself.
3. Set the width at the ribbon or the sprite. Take it about three times as wide as the bright line you want: the outer part is the soft glow.
4. To make the line fade, lower the **alpha** of the particle or the ribbon. The line gets narrower as it gets weaker. Leave red, green and blue at 1.
5. Keep the **width** of a ribbon the same along its whole length. Where the width changes from point to point, the bright middle runs in small zigzags. In tight bends, keep half of the width smaller than the radius of the bend; a wider ribbon folds over itself.

The core is above 1, so a game with bloom makes it shine; without bloom it is white. **Emission** on the Result makes all of it stronger.

The ribbon version also fades both ends of the line (**Soft ends**). This needs the UV mode **Stretch**. With a **Tile** mode, U starts again in every repeat: connect **Soft course** straight to **Weaker with the alpha**. An end that lies under the glow of a star or a ball must not fade, or a gap shows between the two: set the keys at that end of the **Soft ends** curve to 1.

The samples `ReferenceBeam`, `ReferenceTrail`, `CpuGlowTrails`, `CpuSplineBeam`, `GpuRibbonDust`, `GpuRibbonSleeve` and `FieldPlasmaBall` use this material.

## Make a noise {#noise}

Add **Noise** to a Procedural Texture or Material. Every kind tiles: the left edge meets the right edge, and the top meets the bottom.

1. Choose the kind from the list of pictures: White, Value, Perlin, Simplex, Worley, Voronoi, fBm, Turbulence, Ridged, Gabor
   or Blue. Changing the kind keeps the values that both kinds have. [All kinds of noise](noises.md) shows each one large and says what it is for.
2. Set **Scale**, the number of cells across the picture. Turn on **Stretch** for another number upwards.
3. Change **Seed** for another picture of the same kind. In a material, connect **Particle Seed** to its input to give each particle its own noise.
4. To let the noise move, set **Turns across** or **Turns up** and the **Scroll seconds**. Turns are whole, so the end meets the start.

- **Presets…** gives you a start: Clouds, Warped clouds, Billow, Wisps, Ridges, Stone or Cells. Some of them add nodes around the noise; one undo takes them away.
- **2 × 2** shows the picture as four tiles, and **Save as PNG…** saves one tile.
- The card shows only the values that its kind uses, such as **Octaves** for fBm or **Distance** for Worley.
- The card tells you when it draws with another number than yours. Simplex needs an even Scale upwards, and Blue has 64 grains.
- The noise is in the colours and in **alpha**, as with Radial or Stripes. Noise times Radial is a soft, cloudy puff.
- **Blue** is a picture that travels inside the texture or material. It adds 16 KB to each one that uses it.

**Curl Noise** gives a direction in red and green that flows without gathering anywhere. It stands still at 0.5. Use it as the map of
**Displace**. **Scroll UV** moves any other pattern by whole turns.

## Make tiles and shapes {#tiles}

**Tiles** draws hexagons, bricks, triangles or rhombuses that always tile. **Shape** draws one polygon or star.

1. Add **Tiles** and choose the kind from the list of pictures.
2. Set **Tiles in a row**. The number of rows follows, so the tiles stay regular; the card says what it draws. Turn on
   **Choose the rows** to set that number yourself.
3. For bricks, **Row shift** moves every second row: 0.5 is a wall, 0 a grid. **Rows run** Up turns the pattern by a quarter.
4. Connect the output that you need:

| Output | What it gives |
| --- | --- |
| **Line** | The edges, with **Line width** and **Softness**. A line thinner than a pixel gets weaker instead of flickering. |
| **Distance** | 0 at the edge, 1 in the middle of the tile. |
| **Cell value** | A random number for each tile, 0 to 1. **Seed** changes it. |
| **Center** | The UV of the middle of the tile. Connect it as the UV of a Ring, and the ring lights whole tiles. |
| **Cell UV** | 0 to 1 inside each tile, for a small picture in every tile. |

**Shape** has the outputs **Shape** (filled), **Outline** and **Distance**. Distance is 0 at the edge and 1 in the middle, as with Tiles,
and below 0 outside, which makes a glow with Smoothstep and Color Ramp. With Rotation 0 a polygon stands on a flat side,
whatever its number of corners, and a star has a tip above.

**Polar UV** gives the angle around a center and the distance from it as a UV. Put it before a Noise for rays, or before Stripes for rings.
Whole numbers across meet at the seam.

### Let shapes melt into each other {#melt}

**Max** of two shapes leaves a sharp fold where they meet. Liquid, clouds and toon smoke need a round one. Three lines in a [Code node](code-node.md#picture) do it.

1. Add a **Code** node in the graph of the texture or material and write:

```text
A    : input Scalar = 0
B    : input Scalar = 0
Melt : input Scalar = 0.4

near = max(Melt - abs(A - B), 0) / max(Melt, 0.0001)

output Distance = max(A, B) + near * near * Melt / 4
```

2. Connect the **Distance** of two **Shape** nodes to **A** and **B**.
3. Connect the output to **Smoothstep** or **Color Ramp**. The edge of the melted shape is at 0.

**Melt** says how near the two distances must be to flow together. 0 is the same as Max. For a third shape, use the node again behind the first one.
When your distance is *lower* inside, write `min(A, B) -` in place of `max(A, B) +`.

**Many round drops or puffs** need no Shape nodes. Each one adds a hill, and the edge is where the sum is 1:

```text
// Six puffs in a row
Cloud = sum 6 {
    x = 0.2 + index * 0.12
    y = 0.55 + 0.08 * sin(index * 2.4)
    away = image.length(image.uv - vector2(x, y))
    0.004 / (away * away + 0.001)
}

output Shape = smoothstep(Cloud, 0.9, 1.1)
```

Write `sin(index * 2.4 + time)` and the puffs bob up and down. Each puff is calculated for every pixel, so use this in a Procedural Texture when it stands still.

### Hexagons on a sphere {#tiles-on-a-sphere}

The other tiles shrink to nothing at the poles of a ball. **Hexagons on a sphere** does not: all tiles have nearly one size.

1. Use it in the material of a **Sphere** of a Procedural Model, with the model's own UV. A ball always has twelve tiles with five sides,
   however many tiles you choose. To move them out of sight, turn the pattern with the U offset of **Transform UV**.
2. For a **Hemisphere**, put **Transform UV** before it, with V scale 0.5 and V offset 0.5.
3. To measure from a place, use **Polar UV** with **Surface** set to **Sphere**. A distance of 1 is the opposite side of the ball.
   Connect **Center** of Tiles to its UV, and whole tiles have one distance.

The input **Center** of Polar UV can move that place. Without a wire it is Center U and Center V.

Open the **HitShield** sample: send the Signal `ShieldHit` with the position of a hit, and a wave lights the tiles of a shield from there.

### Good to know

- For another angle put **Transform UV** before Tiles. Then the picture no longer tiles.
- The cellular kinds of **Noise** (Worley and Voronoi) also have **Cell value**, **Center** and **Cell UV**.

### Lines with a core, a rim and light {#lines}

**Distance to Lines** tells how far each pixel is from the edge of a drawn line: 0 on the edge, positive inside, negative outside, in widths of the
picture. Lightning, cracks and magic circles are bands of this one number.

1. Add **Distance to Lines** in a Procedural Texture.
2. Draw the lines in the Inspector, under **Strips**. A strip is one line through its points.
   - Drag a point to move it. Near a point of another strip it holds to that one.
   - Double-click a line to add a point there. Double-click beside the lines to continue the selected strip.
   - Press Delete or right-click to remove a point.
   - **Add strip** begins a new strip at the selected point. That is how you make a branch.

   ![The Inspector of Distance to Lines: a line with four points and a branch, and the numbers of the selected point](images/editor/draw-lines-en.png){: width="440"}

3. Connect **Distance** to a **Color Ramp**: light below 0, the rim around 0, the core above it.

| Value | What it does |
| --- | --- |
| **Corners** | Sharp or round corners and ends. |
| **Reach** | The largest distance that is measured. Light can go no farther. |
| **Across**, **Down** | The place of the selected point, from 0 to 1 in the picture. |
| **Width** | The full width of the line at this point, in widths of the picture. 0 is a hairline end. |
| **Light fall** | How much faster the distance grows outside. 2 makes the light half as wide there. |
| **Closed** | The last point of the strip joins the first one. |
| **Set** | The strip belongs to another output: up to four pictures, such as four poses, in one texture (**All four**). |

The lines are measured only when the texture is computed; drawing it costs one texture read. So keep this texture still, and move, colour or
fade it in the material that reads it: see [when a texture is computed](#when-a-texture-is-computed). A material cannot have this node. One node
takes up to 4,096 lines from point to point.

#### A word or a logo with a rim {#lines-from-point-set}

The lines can also be the curves of a [Point Set](point-sets.md): a text, or a spline that you drew.

1. **Attribute Graph:** add a **Text**, type the word and set **Points** to **Curves**. Connect it to a Point Set Output named `Word`.
2. In a Procedural Texture, add **Distance to Lines**. Set **Lines from** to **Point Set** and choose `Word`.
3. Connect **Distance** to a **Color Ramp**: light below 0, the rim around 0, the core above it.

![The word LIBERA in a texture: each outline is a white line with an orange rim and light around it](images/word-rim.png)

| Value | What it does |
| --- | --- |
| **Seen from** | Front, side or top: which side of the curves is the picture. |
| **Margin** | The free edge on each side. The curves fill the rest and keep their proportions. |
| **Width** | The full width of the lines, in widths of the picture. Lines with an attribute `Width`, as those of [Branches](branches.md), multiply it by theirs. |

- Corners and ends are always round.
- The distance is to the outline. So the inside of a letter is outside of the line, like the space around it.
- The picture is made when the effect is built, and drawn as fast as one with drawn lines. When you change the text, the picture changes too.
- The curves must be known at that time: a Text as Curves, a Procedural Spline, or a Point Set library with one of them. An Engine Spline comes from the game.

## Bake what does not change {#bake-what-does-not-change}

A Procedural Material computes its picture for every pixel it draws, again for every particle that overlaps. A Procedural
Texture that does not move is computed once, and the material only reads it. So put a heavy part, such as an fBm noise, in a texture.

- **A noise that only scrolls:** make the noise in a Procedural Texture with **Turns across** and **Turns up** at 0 and connect it to **Texture 0** of the material. In the
  material, connect **Scroll UV** to **TextureSample**. The noise tiles, so no edge shows. `DirectTornado` and `FieldSmokeSwirl` do this.
- **A Normal Map:** it evaluates its height at four places, so a heavy height costs four times. With the height in a texture, it only reads four times.
- **Make this a texture** in the cost of a picture moves the whole picture for you. If the picture moves with time, it is computed again in
  each frame, but only once for all particles. A quarter of the **Resolution** is a sixteenth of the pixels.
- **What cannot move to a texture:** anything that reads a particle value, such as its age. You can still add **Particle Seed** to the UV
  before **TextureSample**, so that each particle shows another part.
- **An example:** the cloud of `WeatherClouds` has its form, its lumps and the light on them in one picture that is drawn once. Its material only bends that picture a
  little: 6 steps for each pixel. An earlier version computed the light in the material, in 43 steps. On one graphics card at 1280 × 720 the frame went from 2.2 to 0.8 ms.
  For `WeatherCloudsOpen`, where the hole in the cloud moves, it went from 299 steps to 26, and from 12.9 to 1.1 ms.

### What a picture costs {#what-a-picture-costs}

Above the preview stands how much a Procedural Material calculates for each pixel, such as *About 18 times the calculations of a material that only shows a texture*. It is a count and no time: how long it takes depends on the
machine, on the size on the screen and on how many particles overlap. Compare two versions of a picture with it.

- A texture that stands still says *Calculated once*. One that moves is calculated in every frame: at half the **Resolution** it is a quarter of the calculations.
- **Largest parts of the calculations** names up to three nodes. Click one to select it.
- **Details** has the numbers: calculations, noises, reads of a texture, different textures.

Nothing stops because of it.

### When a texture is computed {#when-a-texture-is-computed}

| The texture | When it is computed |
| --- | --- |
| never changes, and the import made [a texture asset](engine-integration.md#texture-assets) of it | At the import. The game only reads the asset, and all effects share it |
| never changes, without an asset | On the graphics card when the first effect that uses it starts. All effects that play share it. When the last one is gone it is released, and the next effect computes it again |
| moves with time | On the graphics card in every frame, for each playing effect |
| has a wired value | On the graphics card when the effect starts and each time the value changes, for each playing effect |

So keep a heavy texture still: no time and no wired pin inside it. Put what moves, fades or changes colour into the material that reads it.

Choose the **Resolution** by the finest detail. Soft clouds look good at 256 (512 KB); thin streaks need 512 (2 MB). Seen from very close, a
texture gets softer, and a live noise does not.

## Write a texture as pictures and set its timing by hand {#write-pictures}

A texture that changes with its time can become a sheet of pictures for an ordinary sprite. Then you decide how long each picture stays: picture 2 for two frames, dark for one, picture 3 for two. That is how hand-drawn effects are timed.

1. Right-click the **Procedural Texture** card and choose **Write pictures…** No engine is needed: the editor draws the texture itself.
2. Set the size, the number of **Frames** and the **Length**, then press **Write…** and choose the folder: you are asked each time. By itself you get 15 pictures of 1 second and one empty tile, on a sheet of 4 × 4.
3. Press **Open in the sprite editor**. The pictures lie on the track in order.
4. Change the order and the durations there. **Dark frame** adds a frame that shows nothing; it uses the empty tile.
5. Import the PNG into your engine, choose it as the texture, and create the sprite, or apply the animation to a selected particle.

[![The sprite editor with a written sheet: the second picture stays for two frames, and a dark frame follows it](images/written-pictures-en.png)](images/written-pictures-en.png)

You changed the texture? Right-click the card and choose **Write pictures again**. It writes with the same settings, asks for the folder again (the dialog opens where you wrote last), and the timing in the sprite editor stays as long as the number of pictures is the same. You can also paint over the PNG in between, but writing again replaces it.

* Picture k of n shows the time **Start** + k × **Length** / n. The last picture is one step before the end, so an animation that repeats has no doubled picture.
* A texture that does not change with time gives one picture.
* **Loop** is for a picture that does not repeat by itself: it blends the end into the start.
* If inputs of the texture are wired, the pictures use the values on the card instead.
* A PNG holds no values below 0. Colours brighter than 1 are written darker, and the window gives the number to multiply the sprite's color by.
* With **Frame blending** on, a dark frame fades out and in. Turn it off for a hard cut.

## Preview a resource without transferring it

1. Double-click **Procedural Texture** or **Procedural Model** to open its Flow.
2. Edit a step and inspect the local preview below the settings. Texture previews show the generated image; model previews show the generated geometry.
3. Set the preview time or press Play to inspect time-dependent changes. This time control previews the resource; it does not start the whole effect.

The local preview evaluates the resource recipe without an engine connection. Linked external stage inputs use preview defaults; inspect the status below the image. Use the target engine to confirm material shading, transparency, lighting and the complete effect.

## Where a texture cannot be calculated {#no-picture}

Godot's Compatibility renderer and Unreal's Mobile renderer below Shader Model 5 cannot calculate a picture while the game runs. There a
Procedural Texture plays from [the file that the import makes](engine-integration.md#texture-assets). A texture that moves or has a wired pin has no file.

**The effect plays without that picture.** A material that reads the texture gets black, fully transparent, in its place. What you see depends on what the material does with it:

| The texture gives | You see |
| --- | --- |
| The opacity, or all the light of an Additive material | Nothing of this draw |
| A part that is added, such as streaks on a glow | The rest, without the streaks |
| The colour of an opaque surface | A black surface |

Everything else in the effect plays as always. The log says it once for each card, with the card's name:

```text
LIBERA FX: Campfire: the Procedural Texture 'Flame noise' is left out: this renderer cannot make a picture while the game runs. …
```

To see the picture there too, give the texture no time and no connected inputs, and import the effect again. Move it in the material instead: a
[noise that only scrolls](#bake-what-does-not-change) looks the same that way. If the draw is not worth showing without its picture,
switch it off for that renderer in [Quality and LOD](quality-lod.md).

## Limits and resource behavior

The number of nodes in a model has no limit of its own. What its nodes keep in memory has one: 32 MiB. The
heavy ones are the nodes that change while playing: each keeps 24 bytes for a vertex, so 384 KiB with 16,384
vertices. Static model output is bounded at
65,536 vertices / 131,072 triangles; animated output is bounded at 16,384
vertices / 32,768 triangles. The model pivot resolves against the undeformed
source shape and remains stable while modifiers animate.

### How often a model is made again {#rebuild}

A model that does not change is made once, and all effects that play share it. A model that can change is made again
only in a frame where one of its values is another than before, and only from the first node that changed.

There is no limit on how many models change in one frame, and nothing waits for the next frame: the model that you see is
always the one of this frame, the same in every engine. Each model is limited instead, to 16,384 vertices. So the cost of
a frame is the sum of the models that change in it. On a desktop processor a Plane with a Wave took about 0.01 ms, and a
Cylinder with 200 × 70 segments and five modifiers about 3 ms. Ten effects with that cylinder are 30 ms, too much for a
frame: take fewer segments, or move the model in its material.

Procedural Texture defaults to 256×256; its size is a power of two from 16 to
8,192. The Inspector shows the graphics memory next to each size:

| Size | Graphics memory |
| --- | --- |
| 256 | 512 KiB |
| 1,024 | 8 MiB |
| 2,048 | 32 MiB |
| 4,096 | 128 MiB |
| 8,192 | 512 MiB |

These textures are not compressed, because the graphics card draws them while the effect plays: 8 bytes a pixel, which
also keeps colors brighter than 1 and values below 0. To save memory, use your engine to compress a texture that never changes:
the import makes [a texture asset](engine-integration.md#texture-assets) of it, and the next import keeps the asset's
settings. BC7, for example, needs an eighth of the memory, but keeps only values from 0 to 1.

A texture that moves or has a wired pin needs this memory once for each playing effect. A texture that never
changes is shared. A device can have a lower limit. The engine then does not draw what uses the texture, and its log
names both sizes; the texture never gets smaller by itself. The same happens in Unreal and Unity when the graphics
memory cannot hold the texture: the log names the memory it needs and the memory there is.

A texture or material can have any number of steps. [What a picture costs](#what-a-picture-costs) stands above the
preview. Only a picture of more than about 32,000 steps is refused. Each [noise](#noise) has up to 16 octaves.
A material reads at most 12 different textures, in every engine. The same texture in two places counts once, and what does
not reach the result does not count. You can build, try and save a material with more; the export then stops and names the
material and the first texture that is too many. Materials are unlit, with Alpha, Additive, Opaque or Masked [blending](#blending) and single- or double-sided
geometry. Only the material decides this, on every renderer and in every engine. Over-budget recipes report errors instead of silently
truncating geometry or freezing animation.

The bundled `ProceduralSlash.lfxproj` and `ProceduralShockwave.lfxproj`
samples require no external mesh or image assets. Each is one flat model whose material draws the
picture, and it plays once: curves over **Instance Age** drive pins of the material, and for the shock
wave also the size in the Draw Matrix. Use
the target engine preview to inspect their final appearance.

## Next steps

- [Draw a resource without particles (Direct Draw)](direct-draw.md).
- [Connect to an engine and play the effect](production-workflow.md).
- [Check a missing preview or unexpected result](troubleshooting.md).
- [Look up a node](node-reference.md).
