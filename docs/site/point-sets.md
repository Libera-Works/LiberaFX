---
title: Point Sets
---

[Home](index.md) · [Editor reference](editor-reference.md)

# Point Sets

> **Audience:** Effect Artists & Designers — sample points from meshes, splines, curves, and particles to drive emitters, Fields, and Topologies.

You will make particles that are born on the surface of a sphere and fly out along its normals, look at the sphere's points in the Point Set viewer, then see how the same points feed a World Field and a Topology. Everything uses bundled samples; no imported assets are needed.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## What a Point Set is

A **Point Set** is a named list of points and the values each point carries: **Position**, **Normal**, **Tangent**, **UV0**, **UV1** and **Color**. A mesh's Point Set also has its triangles, so particles can be spread evenly over its surface.

The points come from the node wired into the Point Set Output's **Source**:

| Source | Points |
| --- | --- |
| **Procedural Model** | A shape made in the editor (sphere, torus, knot…). |
| **Procedural Spline** | A curve made in the editor; see [Use a curve](#use-a-curve). |
| **Point File** | The points of an OBJ, PLY, glTF or FBX file: a model or a scanned cloud; see [Use the points of a file](#point-files). |
| **Text** | The letters of a text; see [Particles form words](#text). |
| **Point Grid** | Points in columns, rows and layers, without triangles; see [Points in rows and columns](#point-grid). |
| **Engine Mesh** / **Skeletal Mesh** | A static or skinned mesh of the game engine; see [Use engine meshes](#use-engine-meshes). |
| **Engine Spline** | Splines of the game engine, by slot; see [Curves from the engine](#curves-from-the-engine). |
| **External Points** | Any list of points the game sends, by slot (enemies, hits, waypoints), without triangles; see [Points from the game](#points-from-the-game). |
| **Particle Points** | The live particles of a CPU or GPU particle system in this effect, without triangles. Readers see the previous frame; see [GPU particles as a source](#gpu-particles-as-a-source). |
| **Topology Points** | The lines of a ◆ topology (of CPU or GPU particles, a Field or a Point Set): every strip point is a point and every segment a primitive, so Surface sampling spreads particles evenly along the lines. Readers see the previous frame. |

Point Sets live in the **Attribute Graph**, one of the cards of a new document. Like World Field and World Topology, it is a flow of cards from top to bottom: a source at the top, then optional **Point Attributes** (a colour for every point) and **Point Set Weight**, then a **Point Set Output** at the bottom. The Output gives the Point Set its name, which must be unique in the file. Other graphs refer to it by that name:

| Route | What reads the Point Set |
| --- | --- |
| Attribute → Emission | **Point Set Sample** in a particle's Spawn stage |
| Attribute → Field → Emission | a World Field that collects the points (tag the Point Set Output) |
| Attribute → Topology → Emission | a Topology graph **Source** with the Point Set's name, then **Topology Points** |
| Attribute → Field → Topology → Emission | a Topology Source that names a remembering World Field |
| Attribute → Local Field → Emission | a **Collect Libera Particles** card in the Local Field graph (tag the Point Set Output); it collects only this effect's own Point Sets and particles |
| Attribute → Local Topology → Emission | a Local Topology **Source** with the Point Set's name, then **Topology Points** (root Local Topology only) |
| Attribute → Local Field → Local Topology → Emission | a Local Topology Source that names a remembering Local Field, then **Topology Points** |

The Local rows stay inside the effect: another effect never sees them. See [Local Field](local-field.md#local-topology).

## 1. Open the sample (1 minute)

1. Open `Assets/Samples/CpuMeshSurface.lfxproj`, then **File → Save As** to keep your own copy.
2. Open the **Attribute Graph** card. The **Procedural Model** card (a sphere) shows its point and triangle counts, and flows into the **Point Set Output** card named **Sphere**, which shows a thumbnail of the points and its tags. To connect two cards, drag from the dot at the bottom of one to the other (or from the top dot of the lower card up to the upper one); right-click empty space to add a card.

[![The Attribute Graph: a procedural sphere wired into a Point Set Output named Sphere](images/editor/point-set-attribute-graph-en.png)](images/editor/point-set-attribute-graph-en.png)

Any Procedural Model works: change the sphere to a torus or a knot on its card, and the particles follow.

### Make a shape on one card

Right-click in the Attribute Graph and choose **Add Node ▸ Shape**: Sphere, Box, Circle, Cylinder, Cone, Torus, Plane, or one under **More**. The new card *is* a Point Set. Its name is at the top of the card, so a simple shape needs no Point Set Output.

[![Four shape cards: a sphere, a circle, a moving horn with two modifiers and a leaf](images/editor/point-set-shape-cards-en.png)](images/editor/point-set-shape-cards-en.png)

* **Name:** what particles, fields and topologies read. Two Point Sets cannot have the same name. Clear the name when the shape is only a source for the cards wired to it.
* **Shape, segments and size:** a sphere and a circle have a **Radius**; other shapes have a size on each axis. A sphere starts with 32 × 16 segments. The points of a sphere crowd at its poles; **Even Sphere** and **Even Hemisphere** (under **More**) spread them evenly and use only the U segments: 10 × U² + 2 points for the ball. No two points are at the same place, and a texture lies on them as seen from above. A **Rounded Box** has its U segments on the flat part of each side and its V segments on each half of a rounded edge; **Corner radius** is a share of its shortest side. A circle also has a **facing**: **Up** lies on the ground, **Forward** stands upright (X and Y).
* **+ Modifier:** adds a modifier such as Twist or Bend. Press a modifier to turn it off, delete it or change its values.
* **Open as graph:** all settings of the shape. It is the same Procedural Model graph as before.
* **The mark** says what the shape can do: **Solid** (closed, it has an inside), **Surface** (faces only), **Lines** or **Points**. The wires say the same: thick, thin, dashed or dotted.
* **"Moves: CPU particles see it one frame later."** appears when a modifier moves the shape. GPU particles see it in the same frame.

Use a **Point Set Output** when cards such as Point Attributes, Point Set Weight or Sort Points come after the shape.

## 2. Look at the points (1 minute)

Double-click the **Point Set Output** card. The Point Set viewer shows the points in 3D on the left and every point's values in a table on the right. **Show** switches between **Points** and **Triangles**; **Time (s)** shows an animated Procedural Model at that time; the line at the top counts the points and triangles and gives the surface area. Selecting rows highlights those points in the 3D view.

The viewer opens for a Procedural Model, an Engine Mesh or a Skeletal Mesh (in its reference pose). Particle Points and Topology Points exist only while the effect runs, so they have no viewer.

[![The Point Set viewer: the sphere's points with normals and UV checker, and the attribute table](images/editor/point-set-viewer-en.png)](images/editor/point-set-viewer-en.png)

## 3. Emit from the surface (2 minutes)

1. Return to the **Effect Graph**, open the particle system **Radial burst**, then open its **Spawn** stage.
2. **Place on the surface** is a **Point Set Sample**. Its **Point Set** is **Sphere** and its **Pick** is **Surface (by area)**: each new particle gets one place on the surface, larger triangles getting more particles.
3. **Surface attributes** (**Read Point Attributes**) turns that place into **Position**, **Normal**, **UV0** and **Color**.
4. **Move with the emitter** (**Transform Point**) moves the position with the emitter's matrix, and the normal sets the outward speed.

[![The particle Spawn stage: Point Set Sample into Read Point Attributes, then Transform Point and Spawn Output](images/editor/point-set-emitter-en.png)](images/editor/point-set-emitter-en.png)

Play the preview: the particles leave the sphere's surface. Set **Pick** to **Vertex** to emit from the points themselves. **Index** (0 or more) picks that triangle or vertex instead of a random one; −1 picks at random. **Index mode** says what an index past the end does: **Wrap** starts again from 0, **Clamp** stays on the last one, and **Fit to another set** scales it by the two sets' counts (see [One particle per point](#one-particle-per-point)). The same **Random stream** gives a particle the same place in Spawn and Update.

### Emit from Shape: one node for a simple emitter {#emit-from-shape}

**Emit from Shape** does the three steps above in one node: it picks a place, reads its **Position** and **Normal**, and moves both with the emitter.

[![Emit from Shape with a sphere, used from its inside](images/editor/emit-from-shape-en.png)](images/editor/emit-from-shape-en.png)

* **Shape:** a Point Set of the Attribute Graph. **New: Sphere**, **New: Box** and **New: Circle** at the end of the list make the shape there and use it at once.
* **Size:** changes the shape for everything that reads it. With more than one reader the node says how many there are, and **Make a copy** gives this emitter a shape of its own.
* **Pick:** **Inside**, **Surface** (evenly by area), **Edge** (of a Circle, or along a line) or **Points**.
* **Offset** moves the place in the shape's own space. **Follow emitter** moves and turns the place with the effect.
* **Location** is for **Read Point Attributes** (UV0, Color) and **Read Point Attribute** (your own attributes). A place inside a shape, or on the edge of a circle, has none.
* **Normal** points outwards. For **Inside** it is the direction from the middle, for every solid. For the normal of the skin use **Surface**.
* **Inside** picks a place by chance, and every part of the solid gets its share by volume, also after a Twist, Taper or small Bend. It needs a middle that sees the whole skin: a torus, or a shape that is bent far, cannot be filled. A shape that changes while it plays, and one with a **Point Set Weight**, cannot be filled either. Places by chance leave small holes and clumps; for a body without holes see [Fill a space or a shape](draw.md#metaball-fill).
* A circle with two different sizes is a stretched circle: **Edge** gives more places where it is narrow.

What a shape cannot do stays in the list, grey, with the reason:

[![A leaf: Inside and Edge are grey, and the reason stands below](images/editor/emit-from-shape-reason-en.png)](images/editor/emit-from-shape-reason-en.png)

If you change a shape so that the pick in use no longer fits, the export stops with the same sentence.

A **Particle** card on the GPU has the same choice at its Spawn step: see [Point Sets and Spawn shapes](gpu-particles.md#choose-the-initial-spawn-shape).

### Turn a flat shape to the camera {#face-the-camera}

A heart or a star of sparks is flat: from the side it is only a line. Turn it when the particles are born:

1. In the Effect Graph, wire **Camera Matrix** of a **Current Camera** into the **Emitter Matrix** of the **Particle** card.
2. In **Spawn**, put **Transform Direction** behind the place on the shape, with the **Emitter Matrix** of an **Emitter Input** as its Matrix.
3. Add the centre: the place of the event, or a **Particle Input Vector3**. The camera's own place is not used, because a direction has none.

The shape must stand upright in the Attribute Graph, in X and Y. Without a camera it stays as it is. The particles keep the direction that the camera had at their birth. The sample `CpuPointSetFireworks` does it.

### Emit from part of the shape

Put a **Point Set Weight** between the source and the **Point Set Output** (Source → Point Set Weight → Point Set Output; one per Point Set). It makes some points more likely to be picked:

* **Attribute** and **Channel** choose the value, for example **Color**, **X / R / U** for the red of the vertex colour, or **Position**, **Y / G / V** for the height. A vertex colour is the number that the mesh stores, 0 to 1, in every engine: red painted as 128 of 255 is 0.5.
* **Low (weight 0)** and **High (weight 1)** map that value to a weight between 0 and 1 (High must be at least Low). A triangle weighs its area times the mean weight of its corners.
* Set **Low** and **High** to the same value for a mask: points at or above it emit, the rest never do. Position Y with Low = High = 0.01 emits from the upper half only.

* For a **Skeletal Mesh** (only), choose **Bones (skin weight)** and list bones, for example `Hand_L*, Forearm_L` (`*` stands for any letters). Each point weighs its skin weight on those bones, so particles come from one part of the character and follow it as it moves.
* For an **Engine Mesh**, **Skeletal Mesh** or **Procedural Model**, choose **Sections (material slots)** and list sections, for example `Visor` or `Body*`, or `#1` for the second section. Triangles in those sections weigh 1 and the rest 0, so particles come only from that part (the visor of a helmet, say). Engine meshes name each section by its material slot (Unreal), the renderer's material (Unity) or the surface name (Godot); a Procedural Model is one section, `#0`.

The Point Set viewer then shows a **Weight** column (not for bone groups or sections, which need the engine's mesh). When every weight is 0, the set is picked as if it had no weight, so the effect still emits. A Skeletal Mesh keeps the weights of its rest pose.

A weighted set also narrows **Index** picks and **Point Set Count**: index 0 is the first selected point, index 1 the next, and so on, so you can walk through just the chosen part.

On a Skeletal Mesh, **Read Point Attributes** also offers **Bone Indices** and **Bone Weights** (advanced pins): the point's four strongest bones and their skin weights (on a triangle, those of its nearest corner). Other sets read 0.

### One particle per point {#one-particle-per-point}

**Point Set Count** (in the Emission graph) gives the number of points of a Point Set, or of triangles with **Count** set to **Triangles / segments**. Wire it into the **Initial Burst** value and the system spawns exactly one particle per point. A weighted set counts only its selected part; an engine mesh counts 0 until the engine has sent it.

In Spawn, wire **Particle ID** into **Point Set Sample → Index** with **Pick** set to **Vertex**: particle i is born on point i. To pair two sets of different sizes, sample the second set with the same index, **Index mode** **Fit to another set** and **Fit to** the first set: index i becomes ⌊i × (points of this set) ÷ (points of the other)⌋, so the particles spread evenly over the second shape. [Morph between shapes](particle-goals.md#morph-between-shapes) uses this to turn a sphere into a torus.

### Points at a seam count once: Merge Distance {#merge-distance}

Where two sides of a box meet, each side has its own point: a box has 24 points at 8 corners. One particle per point then puts three particles into each other at every corner. Set **Merge Distance** on the **Point Set Output** to a small distance, such as 0.01, and all points that close to each other count as one.

* It works for everything that counts or joins points: Point Set Count, Point Set Sample, a Topology, a Field that reads the set, and Constrain Points. With Constrain Points, the points that were merged move together, so a cloth does not open at its seam.
* The surface stays as it is. Particles born on triangles, UV and hard edges do not change.
* A larger distance also thins the points out: the points that are left are farther apart than the distance.
* It belongs to the output of this effect. An effect that reads a [Point Set library](#point-set-libraries) sets it on its own output.
* 0 (the default) turns it off. A spline and a source on the GPU cannot merge their points.
* For a shape that changes its form while playing, the points are compared again in every frame. That costs time with thousands of points.

### Colour the points

**Point Attributes** gives every point a colour from a small graph, once when the Point Set is built. Open `Assets/Samples/CpuPointAttributes.lfxproj`:

1. The Attribute Graph flows: a sphere → **Point Attributes** → **Point Set Weight** → **Point Set Output** **Patches**.
2. Click **Edit Graph** on the Point Attributes card. There are two **Point Noise** nodes (a soft noise of the point's position, 0 to 1). **Hue** goes through a Smoothstep and picks orange or blue; **Patches** goes into alpha. The result is wired into **Color**.
3. The Point Set Weight keeps the points whose alpha is at least 0.55 (Color, W / A, Low = High = 0.55), so the sparks are born only on the patches. The Spawn stage wires the point's **Color** into the particle's colour.
4. Change **Seed** or **Frequency** of Patches and play again: the patches move, and the small picture on the Output card shows the points that the weight leaves. The same values of Hue change which patch is orange and which is blue. Double-click the Output card to see the coloured points in the viewer.

[![The Attribute Graph as a card flow: sphere, Point Attributes, Point Set Weight and the Patches output with its thumbnail](images/editor/point-set-attributes-en.png)](images/editor/point-set-attributes-en.png)

Inside a Point Attributes graph, **Point Set Point** gives the point's **Position**, **Normal**, **Color**, **U** and **V** (UV0), **Index**, the point **Count** and **Fraction** (Index ÷ (Count − 1)); the ordinary math nodes work as everywhere. A Point Set has at most one Point Attributes card, before or after its Point Set Weight; the weight always reads the new colours. On a Skeletal Mesh the colours come from the reference pose; on Particle Points and Topology Points of CPU particles they are computed again every frame.

### Send the particles another way {#write-the-normal}

Particles often fly along the **Normal** of the point on which they are born. **Point Attributes** can write another Normal, so that they fly another way while the shape stays the same. Open `Assets/Samples/CpuPointNormals.lfxproj`: two spheres of the same shape, and only the right one has Point Attributes.

1. Click **Edit Graph** on its card. **CrossVector3** takes the up axis (0, 1, 0) and the **Position** of **Point Set Point**, and its result goes into **Normal** of Render Output. The sparks fly round the axis.
2. Wire (0, 1, 0) into **Normal** instead: all sparks fly straight up.

- The length does not matter: the Normal is stored at length 1.
- With nothing connected the points keep their own Normal. So does a point whose result is zero, for example at the two poles of this sphere.
- On a triangle the Normals of its three corners are blended.
- Only those who read the points get it: particles, a Point Set Weight, shapes that are copied to the points. A model that you draw keeps its Normals, and so does its light. **Tangent** and **Binormal** stay those of the shape.
- On a Skeletal Mesh you write the Normal of the reference pose, and the bones turn it. Morphs do not change a written Normal.
- The Normal of a spline comes from its curve and cannot be written. Turn its knots with **Roll**, or carry a direction in an attribute of your own.

### Your own attributes

Colour is one value a point can carry; you can add your own. On the Point Attributes card, click **Edit Graph**, select **Render Output** and type in **Point attributes**, for example `Glow:Float, Drift:Float3`. Each name becomes a new input on Render Output; wire what each point should carry into it (Point Noise into Glow, say).

To read it on a particle, add **Read Point Attribute** after Point Set Sample (or after a stored Location), type the same name in **Attribute** and pick its **Type**. On a triangle the value is blended from the corners, like the built-in attributes. GPU particles read it the same way (Read Point Attributes lists your attributes after the built-in ones).

- Names start with a letter or `_` and may not be a built-in name (Position, Normal, Tangent, UV0, UV1, Color, Binormal, Scale).
- A card has as many as you want. Each one takes 16 bytes a point, whatever its type: 10 attributes on 10,000 points are 1.6 MB, and the same again on the graphics card when a GPU particle reads the Point Set.
- The same name means the same attribute in every Point Set of the effect, so give it the same type everywhere. A Point Set whose card does not declare it reads 0, so one particle graph can read several sets.

### A shape that changes with the time {#shape-in-time}

**Twist**, **Wave** and **Noise** of a Procedural Model have a **Speed** and move by themselves. But the numbers of a model in the Attribute Graph take no wire: a twist cannot grow there, or follow a number of the game. Move the places instead, where the particles read them. This [Code](code-node.md) node in **Update** twists any shape around Y, more and more:

```text
Place : input Vector3 = (0, 0, 0)
`Turns per metre` : input Scalar = 0.25
at    = breakVector3(Place)
own   = particle.read()
angle = at.y * `Turns per metre` * own.age * 6.283185
c     = cos(angle)
s     = sin(angle)
output Twisted = vector3(at.x * c + at.z * s, at.y, at.z * c - at.x * s)
```

Wire the **Position** of the point into **Place**, and **Twisted** into the Position of the particle. In place of `own.age`, use the **Effect Time** of an **Emitter Input** when all particles must twist together, or an input pin for a number of the game.

### Read a texture {#read-a-texture}

A picture can colour the points too. Inside a Point Attributes graph, add **Point Texture** and wire its **Color** into **Color** (or into one of your own attributes). It reads the texture at the point's UV, once when the Point Set is built:

- Wire a **Procedural Texture** into its pin to read one made in LIBERA FX. It works in the editor preview and reads the same in every engine.
- Or pick an engine texture in **Engine texture** (assigned like an Engine Mesh). The engine sends the picture's pixels once when the effect plays (at most 2048 on a side). Until it arrives the colour is (0, 0, 0, 0), and the set is built again when it does. The editor preview shows (0, 0, 0, 0).
- **UV** chooses UV0 or UV1; **Outside 0 to 1** repeats the picture (**Wrap**) or uses its edge (**Clamp**).

The colour is linear and blends between texels. Detail follows the points: on a triangle the colour is blended from the corners, so use a finely divided shape for a detailed picture. A Point Texture is a simulation input; it never draws anything. To draw a texture on particles, use a material ([Procedural models, textures and materials](procedural-resources.md)). `CpuLogoMorph` uses two Point Textures to [morph between two logos](particle-goals.md#morph-between-logos). See [Engine differences](engine-differences.md) for what differs between engines.

## 4. Go further: Field and Topology (1 minute)

Open `Assets/Samples/CpuPointSetTopology.lfxproj`: a wire ball with a ring. The orange ring chains all four graphs:

1. **Attribute Graph:** a flat ring becomes the Point Set **Ring**, tagged `Libera.Seeds` (the **Tags…** button on its Point Set Output card). **Topology Points** turns the topology **Lattice** back into a Point Set, **Lattice Lines**.
2. **World Field:** **Seeds** (**Collect Libera Particles**) collects the `Libera.Seeds` points within 3 units of the effect and, with **Remember what comes in**, keeps them.
3. **World Topology:** a **Source** named **Seeds** feeds **Nearest neighbours** (Spatial), output as **◆ Lattice**. A **Direct Ribbon Renderer** in a Direct Draw at the root draws it.
4. **Effect Graph:** the sparks' Point Set Sample reads **Lattice Lines**, so they are born along the ring.

The blue ball takes a shorter way, without a Field that remembers: the **Source** of its topology **◆ Web** is the Point Set **Shell** itself. The World Field **Pull** (**Derived Field**) reads the lines of Web and draws the pale dust onto them.

[![The Attribute Graph of the route sample: the ring Point Set and Topology Points for Lattice](images/editor/point-set-route-attribute-en.png)](images/editor/point-set-route-attribute-en.png)

[![The World Field of the route sample: Seeds collects and remembers the Libera.Seeds points](images/editor/point-set-route-field-en.png)](images/editor/point-set-route-field-en.png)

[![The World Topology of the route sample: Source Seeds, Nearest neighbours, output Lattice](images/editor/point-set-route-topology-en.png)](images/editor/point-set-route-topology-en.png)

Another short route has its own sample:

* `GpuPointSetBand.lfxproj`: Attribute → GPU particles. The Point Set is a Procedural Model that moves (a Plane with Twist, Wave and Noise). Each particle takes a random place on the surface, keeps its Location and reads where that place is now in Update, so the dots ride the waving band.

  ![Coloured dots scattered over a twisted, waving band](images/point-set-band.png)

* `DirectPointSetRings.lfxproj`: Attribute → Topology → Direct Ribbon, no particles ([Rings without particles](#rings-without-particles)).
* `CpuPointSetFireworks.lfxproj`, `CpuCollideRain.lfxproj`: **Event Points**. Particles that die or emit an event start other particles ([Events as points](#event-points)).

## Rings without particles {#rings-without-particles}

A Point Set can be drawn directly: **Attribute Graph → Topology → Direct Ribbon**, with no particle system. The topology can be a **World Topology** or a [Local Topology](local-field.md#local-topology): the cards, the rings and the cost are the same. This sample uses World Topology. Open `Assets/Samples/DirectPointSetRings.lfxproj`:

1. **Attribute Graph:** a procedural **Disk** → **Sort Points** (by the angle around Y, one strip a ring by UV0.y) → the Point Set **Disk**.
2. **World Topology (or Local Topology):** a **Source** named **Disk** → **Point Order** with **Closed** on → **◆ Rim**.
3. **Effect Graph:** four Direct Draws, each with a **Direct Ribbon Renderer** that draws **◆ Rim**. Each Draw Matrix sizes, tilts and turns its ring (Instance Age × degrees a second).

To use Local Topology, press **Edit** on the Topology tile of the root's **Local Graph** card and place the cards of step 2 there. A ◆ name is unique in the effect, so World and Local cannot both hold the same one.

The ring is built once while the Point Set does not change; only the matrices move it. The disk's centre collapses to one point and draws nothing. An effect whose root holds only Direct Draws has no end of its own, so the rings turn until the game stops it.

### The order of a shape's points

Procedural shapes give their points in a fixed order, row by row. On a **Disk** and a **Ring** each row is one circle at one radius, from the angle 0 (+X) towards +Z, and the row's last point repeats its first (the seam). The rows run from the inside out, and UV0.y is the row's place from the inside (0) to the outside (1). Splines give their points along the curve. Point Order joins the points in exactly this order, so for a shape whose rows you want as separate lines, split them with Sort Points.

### Sort Points {#sort-points}

**Sort Points** (Attribute Graph) changes the order of a Point Set's points and can split them into strips. Put it after the shape (or after the attribute cards), before the Point Set Output. One Sort Points card per Point Set.

| Setting | What it does |
| --- | --- |
| **Sort by** | **Keep the order**; **Along an axis** (the position along X, Y or Z); **Angle around an axis** through **Center** (counter-clockwise seen from the axis tip, starting from the next axis: around Y it starts at +Z); **Distance from the center**; an **Attribute value** (one channel). |
| **Axis**, **Center** | The axis for Along an axis and Angle; the centre for Angle and Distance. |
| **Descending** | Largest first. Points with the same value keep their order. |
| **Split into strips** | **One strip**; **Equal parts** (**Parts**, 2–65,536 runs of the sorted points); **By attribute value** (one strip for each value of **Strip attribute** / **Strip channel** rounded to **Strip step**). The points are sorted within each strip. |

Point Order then draws one line per strip. Sort Points is CPU work done once when the set is built; it is not available on curves (their points are already in order) or for GPU particle sources.

### Constrain Points {#constrain-points}

**Constrain Points** (Attribute Graph, before the Point Set Output) makes the Constraint own the set's points: every frame they fall by Gravity and are held at the lengths of the links of a ◆ topology over the set (for example a closed Point Order), and every reader sees the constrained points. Pin points with a Float **InvMass** column of 0 from Point Attributes. The sample **DirectRubberBand** hangs a Disk's rim like a rubber band. See [Constraints](constraints.md#point-sets-constrain-points).

## Events as points: deaths and Emit Event {#event-points}

**Event Points** (Attribute Graph) is like Particle Points, but it holds only the particles of a CPU or GPU system that **had an event in the last frame**. Use it to start a burst where a rocket dies or a splash where a drop hits the ground.

* **Events**: **Deaths** (Life ran out, or the graph set Life to 0) or **Emit Event** (the **Emit Event** node in the system's Spawn or Update graph records the particle as it is at that moment), or both. **Broken links** holds the links a Constraint broke instead ([below](#broken-links)), and **Spray of water** the drops that the water of a Fluid 3D throws ([below](#spray-of-water)), and **Foam of water** the places where it is churned ([below](#foam-of-water)).
* Each event is one point with the same attributes as Particle Points (Position, Normal = direction of travel, Color, UV0, UV1), taken at the moment of the event.
* To take over the speed, not only the direction, read **Velocity** with **Read Point Attribute** (Attribute `Velocity`, Type **Float3**), for example `Velocity × 0.5 + a random direction`. Particle Points and Event Points of particles have it, on the CPU and the GPU. It costs nothing when nothing reads it.
* **Event name** tells the events of one system apart. Write a name (for example `Glitter`) into **Event name** of an **Emit Event**, and pick it in **Event name** of the Event Points. **(any)** holds the events of all names. A system has at most 8 names (`event-names` in [Limits and costs](limits-and-costs.md)), an Emit Event without a name counts as one. When a particle fires several Emit Events in one step it makes one point, which is in the set of each of its names and once in a set of any name.
* Readers see the events of the **previous frame**, in the order they happened (deterministic). At most 4096 events per system or constrained Point Set per frame (`event-points-per-frame` in [Limits and costs](limits-and-costs.md)); later ones are dropped and counted.
* The source must be a particle system of the same scope, CPU or GPU (see [GPU particles as the source](#gpu-event-points)).

### Particles for each event {#burst-per-event}

Two cards do it. Put both into the **Particle** card that makes the new particles, and choose the same Point Set on them.

1. In **Emission**, **Burst per Event** gives **Particles per event** new particles for each event. Add it into **Spawn requests**.
2. In **Spawn**, **Event of Particle** tells each new particle which event it belongs to:

| Output | Meaning |
| --- | --- |
| **Location** | The place of the event. Wire it into **Read Point Attributes** for its Position, direction and Color. |
| **Event number** | The events of that frame, counted from 0. |
| **Number in its burst** | The particles of one event, counted from 0. |
| **Part of its burst** | The same from 0 to 1, for a colour or a curve. |

* The particles are born one frame after the event.
* **Particles per event** is a whole number from 1 to 1024.
* When **Particle capacity** has no room for all births of a step, the last ones are dropped and counted. They are not made up for later, so the next events get their own particles again.
* Use one Burst per Event in a Particle card. If the card also has a rate or another Burst, those particles come after the events and get the Location of the last one. Give them a Particle card of their own.
* A CPU card cannot use them for the events of GPU particles ([why](#gpu-event-points)).
* The Emission of a Particle card on the CPU counts its births exactly up to 16,777,216. At 140 particles an event that is about 120,000 events. After that a burst can have up to two particles too many or too few, and after 33,554,432 up to four. Over many bursts the sum stays right. A GPU card that reads GPU events counts in whole numbers, so its bursts stay exact.

By hand the same is **Point Set Count** (Count: **Events so far (Event Points)**) × K into Spawn requests, and **Point Set Sample** (Pick **Vertex**) with Index = Floor((**Spawn Index** + 0.5) ÷ K).

Samples:

![Two shells: a star and a willow](images/firework-samples.png)

* `CpuPointSetFireworks.lfxproj`: each rocket that dies becomes 140 sparks where it died (Deaths). The remainder of Spawn Index ÷ 140 is the spark's number in its group and gives it its own direction. The rockets' tail and the sparks' glitter start from Emit Event. The burst opens round from its centre and turns into the shape of a Point Set. Spark n of 140 reads the outline of a star at n ÷ 140 (Point Set **Sample Curve**) and keeps that place as its **Target**. The star faces the camera ([Turn a flat shape to the camera](#face-the-camera)). All sparks leave equally fast, and a **Spring** pulls each one to its Target ([Goals](particle-goals.md)).
* `CpuCollideRain.lfxproj`: in Update, the Hit of the ground's Collide Plane goes through Compare → **Emit Event** → Set Life 0, and each hit becomes 5 splash droplets.
* `GpuFireworks.lfxproj`: a willow, all on the GPU: each GPU rocket that dies becomes 96 GPU stars that fall on long trails, with no CPU in between ([below](#gpu-event-points)).

### Now and then, at random {#now-and-then}

A spark that glints now and then needs an event that comes by chance, a few times a second. A [Code](code-node.md) node in **Update** does it:

```text
`Times per second` : input Scalar = 6
own  = particle.read()
step = floor(own.age / max(own.stepDelta, 0.0001) + 0.5)
output Now = randomScalar(sampleIndex: step) < `Times per second` * own.stepDelta ? 1 : 0
```

1. Wire **Now** into a **Compare** with Operation **>**, B 0.5 and Mode **True Each Update**.
2. Wire its **Event** into **Emit Event**.

The longer a step is, the larger is the chance in it. So the events come equally often at 30 and at 144 steps a second. Each step takes a random number of its own, because **Sample Index** is the number of the step. Without that, a **Random Scalar** gives a particle the same number all its life. **Times per second** stays below the number of steps a second; one step makes one event at most.

### Broken links {#broken-links}

With Events **Broken links**, each link that a [Constraint](constraints.md) broke in the last frame is one point, for example to throw sparks or fibres where a rope tears. As **Particle system**, pick a CPU or GPU particle system with a Constraint, or a Point Set with Constrain Points. With several Constraints, the links of all of them come. Its **Break Stretch** must be above 1.

| Attribute | Value |
| --- | --- |
| **Position** | The middle of the link when it broke. |
| **Normal** | The direction of the link. |
| **Color** | The mean of both ends. |
| **UV0** | How far it was stretched (0.5 = 50 % longer than at rest), and a random number from 0 to 1. |
| **UV1.x** | Its rest length in metres. |
| **PointA**, **PointB** | The link's two ends: the spawn number (ID) of a particle, or the point's Index in the Point Set (as Point Set Sample counts it). Exact up to 16,777,216. |

A link breaks once, so it is one event. The events of a frame are in the order of the links' ends, not of the solver's passes. For a GPU particle system they are in slot order, recorded on the GPU as in the next section: at most 4096 a frame.

**A GPU particle reports at most 8 of its broken links in one step**, for all its Constraints together. Each link is reported by the older of its two particles. When more break at once, for example around one particle of a dense net, all of them break, but only 8 become events. For more sparks, spawn more particles per event.

### Spray of water {#spray-of-water}

With Events **Spray of water**, the points are the places where the surface of a [Fluid 3D](fluid.md) with water meets water of another speed: where a jet hits a pool, or where a wave runs into still water. The jet itself throws nothing on its way down. As **Particle system**, pick the Fluid 3D. Calm water gives no points.

![A jet falls into a pool and throws small drops around it](images/spray-of-water.jpg)

The quick way: right-click the card of the Fluid 3D in its Local Field graph and choose **Add spray**. You get the Event Points here and a GPU Particle, **Spray drops**, in the Effect Graph: small round drops that fly up, fall, and end back in the water. They are ordinary nodes, so change their size, colour and number as you like. The sample [`Fluid3DSpray`](fluid.md#fluid-3d) is made this way. It is not a file: ask AI Chat or an [MCP client](mcp-guide.md) to add it to the open document.

This is **experimental, a first stage**.

| Parameter | Meaning |
| --- | --- |
| **Amount** | How many drops one square metre of wild surface throws in a second (5000). A finer grid does not change it much. |
| **From speed** | How much faster or slower the water beside it has to be, in m/s (1.25). Below this nothing is thrown; at twice this it is the full Amount. |

| Attribute | Value |
| --- | --- |
| **Position** | On the surface of the water. |
| **Normal** | The direction in which a drop leaves: up, and a little away from the water. |
| **Color** | The colour of the water. |
| **UV0** | Two random numbers from 0 to 1. |
| **UV1** | The difference of the speeds in m/s, and how far it is above From speed (0 to 1). |

* **Only GPU particles can read it.** Spawn them as [above](#event-points): **Events so far** × K into the Emission's Requested total, and Point Set Sample with Index = Floor(**Spawn Index** ÷ K). Start them with Velocity = Normal × UV1.x, with some spread, and let them fall. The drops are born in the same frame.
* **End the drops in the water** with the standard module **End in Water** in Update: wire the **Density** of the World Field that reads the water at the drop's Position. Without it the drops fall through the pool.
* Many drops start in the hollow that a jet makes, below the surface of the pool. They [fade](fluid.md) by the depth of the water in front of them.
* The Fluid 3D must stand outside Spawnable Groups.
* Each block of 4 × 4 × 4 cells of the fluid's grid gives at most one point a frame, so a grid of 64 × 64 × 64 gives at most 4096.
* It works in Unreal, Unity and Godot (Forward+ and Mobile), like every GPU particle.
* The same seed gives the same first drops everywhere, and the same drops on each play with the same engine, graphics card and frame rate. Between engines or cards the drops part after a moment: tiny rounding differences grow in wild water. The amount and the look stay alike.

### Foam of water {#foam-of-water}

With Events **Foam of water**, the points are the places where the surface of a [Fluid 3D](fluid.md) with water is churned: the water beside them has another speed on many sides, as around the place where a jet falls into a pool. Spray looks for the hardest hit on one side, and foam for the mean of all sides. Water that flows as one, and calm water, have no foam.

The quick way: right-click the card of the Fluid 3D and choose **Add foam**. You get the Event Points here and a GPU Particle, **Foam patches**, in the Effect Graph: patches that lie flat on the water and go with it. They are white and dense at birth, and round holes open in them with their age. One water can have spray and foam.

**Amount**, **From speed** and the attributes are those of [spray](#spray-of-water), with two differences:

* **Normal × UV1.x** is the velocity of the water at the point, so foam starts with the water and is not thrown up.
* The mean of all sides is lower than the hardest hit, so foam needs a lower **From speed**. Add foam sets 0.3 m/s, and 3000 for Amount.

**Keep the foam on the surface** with the standard module **Stay on Water** in Update: wire the **Velocity** and the **Density** of the World Field that reads the water at the patch's Position, and move the patch by the module's Velocity × the time of the step. Foam that leaves the box of the fluid has no water under it: wire **Inside** of the same node × Life into Life to end it there, as Add foam does.

### GPU particles as the source {#gpu-event-points}

Name a GPU particle system in **System** and its events are recorded on the GPU:

* **Deaths** are recorded by themselves. For **Emit Event**, add the **Emit Event** node to the **Particle** card's Spawn or Update graph: when its input is above 0.5, the particle becomes an event as it is at the start of the step (after aging), as on the CPU.
* Each particle slot keeps at most one Emit Event and one death a frame. A set holds at most the system's capacity (up to 65536) points; Emit Events come before deaths, each in slot order.
* **GPU readers** (**Point Set Sample** / **Read Point Attributes** / **Point Set Info** in a GPU **Particle** card) see the previous frame's events, as with CPU sources.
* **CPU readers** get the events through the GPU readback, 2–3 frames late. A frame whose readback is still busy is skipped, so a CPU reader can miss the events of some frames; use CPU particles as the source when every event must reach the CPU.
* **K particles a GPU event, on the GPU.** When the reader is a **GPU** particle system, **Events so far** × K added into its Emission's Requested total spawns K particles per event without the CPU: the count, the spawn range and the children are all decided on the GPU, one frame after the events, as with a CPU source. Use it exactly as above (Point Set Sample with Index = Floor(**Spawn Index** ÷ K)); K is a whole number from 1 to 1024. The children of a step come first, in event order, then the system's own rate and bursts. A step spawns at most the system's capacity; the rest are dropped and counted in the statistics as `gpuEventSpawns` ([Limits and costs](limits-and-costs.md#what-is-counted)). It cannot be combined with GPU Constraints. It also works inside a Spawnable Group, when the system that makes the events and the one that counts them are in the same group. The system of Broken links and the water of Spray of water must stand outside of the groups. Sample: `GpuFireworks.lfxproj`.
* For a **CPU** reader, **Events so far** is not available for a GPU source: it would count on the CPU, which misses frames. Count **Points** (this frame's events) instead.

An Event Points set works everywhere a Point Set does: GPU particles can sample it, tags on its Point Set Output publish it into the World Field, and a topology can be built from it.

## GPU particles as a source {#gpu-particles-as-a-source}

**Particle Points** can name a GPU particle system, and **Topology Points** can name a topology built by GPU particles. The GPU writes the Point Set itself every frame, so nothing is copied to the CPU unless something on the CPU needs it.

| Who reads the set | What it sees |
| --- | --- |
| GPU particles (Point Set Sample, Read Point Attributes in the GPU graph) | The particles or lines of the **previous frame**, as with CPU sources. |
| CPU particles, Point Set Count in an Emission graph, a Field that collects the set (tags), a topology built from it | A copy read back from the GPU, **2–3 frames late**. The copy is made only while such a reader exists. |

The source card says which case applies: **GPU · readers see the previous frame**, or **GPU · CPU readers read it back 2–3 frames late · ~N KB/frame** with the bytes the readback moves each frame.

* The points are the live particles in slot order (Particle Points) or the built points in buffer order (Topology Points), at most 65536 per set (`gpu-point-set-points` in [Limits and costs](limits-and-costs.md)); the rest is left out. Each point carries Position, Normal (the direction of travel; up for topology points), Color, UV0 (age 0 to 1 and the particle's random value; along the strip and the strip number for lines) and UV1 (size; width and strip number for lines).
* GPU topology points are where the ribbon would be drawn (the effect's world); CPU topology points are in the simulation's space.
* **Point Set Weight** and **Point Attributes** run on the CPU, so a GPU source cannot have them (the compiler says so). Weigh or colour in the reader instead.
* The source and its readers must be in the same execution scope (the same effect or the same Spawnable Group).
* A GPU source has no viewer and cannot be frozen: GPU particles run only in the engine.

## Use a curve

**Procedural Spline** makes a curve without an engine. Its points are the curve's knots, and its primitives are the segments between them.

### Try it: sparks along a loop (3 minutes)

1. Open `Assets/Samples/CpuCurveSweep.lfxproj` and play the preview. Sparks are born from a point that runs round a loop every 2 seconds.
2. Open the **Attribute Graph** card. **Loop curve** (a Procedural Spline, Closed) feeds the **Point Set Output** named `Loop`.
3. Double-click the Point Set Output. Drag a knot in the 3D view and watch the sparks follow the new shape.
4. Back in the particle's Spawn stage, select **Place on the surface** (Point Set Sample). **Pick** is **Curve sweep (over time)** and **Sweep seconds** is 2. Try **Curve uniform (for bursts)** or **Surface (by area)**.

Two more samples use such a loop:

* `CpuRibbonFaceCamera.lfxproj`: 96 particles spread evenly along a smaller loop (**Curve uniform**), joined in birth order by a Chain topology and drawn by **Ribbon Renderers** with **Loop** on: the curve drawn as a closed ribbon ([Close a ring](ribbon-renderer.md#loop)).
* `CpuGlowTrails.lfxproj`: six particles keep their Location, and **Follow Curve** in Update moves them along the loop while they circle it. Each leaves a trail that winds round the loop.

* **Curve:** **Catmull-Rom** passes through every knot. **Bezier** shapes each segment with the knots' handles: `arrive` and `leave`, offsets from the knot.
* **Closed:** adds the segment from the last knot back to the first.

A segment is sampled by its length. **Point Set Sample** with **Surface** therefore spreads particles evenly along the whole curve. Reading the location returns these values:

| Value | What it holds |
| --- | --- |
| **Position** | the point on the curve |
| **Tangent** | the direction along the curve |
| **Normal** | a direction across the curve that does not twist |
| **UV0** | x: how far along the whole curve (0 to 1); y: how far along the segment |
| **UV1** | x: the length from the start; y: the roll |
| **Binormal** (advanced) | the third axis of the frame: tangent × normal |
| **Scale** (advanced) | the knots' scale, blended along the segment |

CPU and GPU particles read a curve the same way. On other Point Sets, **Binormal** is normal × tangent and **Scale** is 1.

### Emit along a curve

**Pick** on **Point Set Sample** has three choices for curves:

| Pick | Where the particle starts |
| --- | --- |
| **Curve (at u)** | at the global u given by **Index**: 0 is the start, 1 the end, by length (closed curves wrap) |
| **Curve sweep (over time)** | at u = effect time ÷ **Sweep seconds**, so the emitter runs along the curve like a fuse |
| **Curve uniform (for bursts)** | the particles spawned in one step spread evenly along the curve: a burst of 64 on a closed curve lands at u = 0, 1/64, 2/64 … It is for bursts. With a rate only a few are born in each step, always at the same places: 120 a second at 60 frames a second come from two points of the curve. Take **Surface** (anywhere on the curve) or **Curve sweep** for a rate. The card and **Window → Graph problems** tell you when the two come together |

**Surface (by area)** still picks a random place, by length. Store the Location with **Particle Stage Output ▸ Location** to keep the particle's u for later stages.

### Move along a curve

* **Sample Curve** reads a curve at any **U**: **Position**, **Tangent**, **Normal**, **Binormal** and the **Curve Matrix**. The matrix's X, Y and Z axes are the normal, binormal and tangent times the knot scale, and its origin is the position, so **Transform Point** with it places a point in the curve's frame. **Length**, **Roll**, **Scale** and the **Location** are under advanced. **Curve number** (advanced) chooses a curve when the Point Set holds several, such as [a text](#text-curves).
* **Follow Curve** moves a particle along a curve every step and sets its position. Put it in the Update stage's signal chain, and do not also write the position in **Particle Stage Output**. u = **Start U** (plus the global u of **Start Location**, when connected) + **Speed** × age. With a **Radius**, the particle circles the curve in the normal–binormal plane, from **Phase** at **Angular speed** (degrees per second). **At the end:** **Loop** wraps u, **Clamp** stops at the end, **Kill** ends the particle when u leaves 0 to 1. **Matrix** places the curve; unconnected, it is the Emitter Input matrix. With a Ribbon renderer, the particles draw a spiral.

GPU particles have the same picks and values in Spawn and Update.

### Choose the shape while playing

The **Point Set** input of **Point Set Sample**, **Point Set Info**, **Sample Curve** and **Follow Curve** takes a shape from a wire. In the stages of a CPU particle:

1. Add one **Point Set** card for each shape and choose its name.
2. Wire the cards to the inputs of one **Select**. Wire a number or a Bool to **Choose**.
3. Wire the Select to the **Point Set** input (CPU only; without a wire there, the name on the card is used).

All shapes on the Select are in the package. A particle that keeps its **Location** stays on the old shape until it samples again.

To blend two shapes instead of switching, sample both, read a **Position** from each and mix them with **Lerp**.

When **Runs on** is **GPU**, sample each shape and wire the Locations to a **Select**, then read the chosen one.

### Edit the knots

Double-click the **Point Set Output** to open the viewer. For a Procedural Spline, **Show** switches between **Knots** and **Segments**, and the knots can be edited:

* **In the table:** double-click a Position, Up, Roll or Scale cell (Arrive and Leave too on a Bezier curve), type a value and press Enter. Escape cancels.
* **In the 3D view:** drag a knot, or a Bezier handle, to move it in the plane facing you. Drag empty space to turn the view, and use the wheel to zoom. Click a knot or a segment to select its row.
* **Add knot** puts a knot in the middle of the selected knot's segment (after the last knot when none is selected). **Delete knots** deletes the selected knots; a curve keeps at least two.

Every edit is written to the node's Knots. A selected knot shows its frame: normal (red), binormal (green) and tangent (blue). The small red ticks along the curve show how the normal turns.

[![The Point Set viewer on a Procedural Spline: the curve with its knots, the frame at the selected knot, and the knot table](images/editor/point-set-curve-viewer-en.png)](images/editor/point-set-curve-viewer-en.png)

### Several lines in one Point Set {#join-lines}

A Procedural Spline is one line. **Join Lines** puts the lines of up to eight cards into one Point Set: Procedural Splines, a [Text](#text) with curves, [Branches](branches.md), or another Join Lines. Wire a line in, and the next input appears.

* The lines are not connected to each other. Each one stays open or closed, and keeps its corners or its smooth bends.
* They come in the order of the inputs. **Curve number** counts them from 0 in Sample Curve and Follow Curve.
* They keep their attributes, such as `Letter` or `Width`. A line without them has 0, and 1 for `Width` and `Span`.

Use it for a ring and its hole in a [Fill](procedural-resources.md#fill), for a sign drawn with a few strokes and one [Sweep](procedural-resources.md#sweep), or to let branches grow on several lines at once. An Engine Spline, which the game can move, cannot be joined.

### A Field along a curve

A **Derived Field** with **From** set to **Curve** reads a curve Point Set as a Field: particles within its **Radius** are pulled toward the line (**Strength**), pushed along it (**Flow**) and turned around it (**Swirl**). Add its **Force** to the particles' Velocity, like any Field, to make a wind tunnel along a path. See [Fields](fields.md).

### Curves from the engine

**Engine Spline** reads splines of the game engine. The effect names only a **Slot** (for example `Rail`); the game decides which splines fill it, so one effect works with any track. It is a curve like a Procedural Spline: everything in [Use a curve](#use-a-curve) works the same.

* **Most splines** reserves that many curves in the slot. The first keeps the Point Set's name, the others are `Name#1`, `Name#2` … (pick them by name in Point Set Sample, or emit from each).
* In Unreal, Unity, and Godot, assign spline components/containers (`Spline Slots` or `Path3D`) on the effect object or via game code (see [SDK and runtime reference](engine-integration.md)).
* The engine sends a spline again whenever it changes, so splines that move or are edited while playing work. Until a spline arrives its Point Set is empty and nothing is emitted from it.
* When the points of a Point Set, or the lines between them, come out at a place that is no number or too far away to calculate with, the effect plays on with the ones of the step before, and the log says so once.

## Points in rows and columns {#point-grid}

**Point Grid** is for a cloth, a floor of lights, a wall of dots or a block of particles. No arithmetic is needed.

1. In the **Attribute Graph**, choose **Add Node → Point Grid** and wire it into a **Point Set Output**.
2. Set **Columns**, **Rows**, **Layers** and the **Spacing** in metres. The grid is centred on the origin.
3. **Stands** chooses a **Floor** or a **Wall**. On a floor the rows go away from you (+Z) and the layers go up. On a wall the first point is at the top left.
4. For one particle for each point, use **Point Set Count**, as in [One particle per point](#one-particle-per-point).

The points go along a row, then to the next row, then to the next layer. Each point knows its place: **Read Point Attribute** gives `Column`, `Row` and `Layer`, counted from 0. So Row = 0 is the edge of a cloth to pin. UV0 goes from 0 to 1 over the grid.

A grid has at most 65,536 points. If you need faces, use the **Plane** of a **Procedural Model**.

The samples **CpuConstraintCloth**, **CpuConstraintClothOnBall** and **GpuDecalLights** start from a Point Grid.

## Use the points of a file {#point-files}

A **Point File** card takes the points of a model or a scan into the effect. It reads **OBJ**, **PLY** (text or binary), **glTF** (`.glb`, `.gltf`) and **FBX** (binary, version 7).

Try the sample `Assets/Samples/CpuPointFile.lfxproj` first: 2,400 particles rise from the ground and build a shell, each with the colour of its point.

1. Drop one or more files on the **Attribute Graph**, or right-click empty space and choose **Point File…** under **Add Node**.
2. A window shows the file as the effect will have it, with arrows for right, up and front and a box of 1 m. If the figure lies down, looks away or has the wrong size, change the answers beside the picture. ◀ and ▶ show the other files. Files of one format share one answer; FBX files share it when they say the same axes and unit.
3. Press **Import**. Each file gets a **Point File** card and a **Point Set Output** with its name. One undo takes them all away.

**Choose File** in Node Properties of a card opens the same window and gives the card another file.

**A file outside the project's folder** is kept by its full path, which can show the name of your account to everyone who gets the project. The window says so and can copy the file into the folder `Point Files` of the project. It never writes over another file.

| Setting | What it does |
| --- | --- |
| **File** | The file. A file in the folder of the saved project is kept by its place from there, so the project can move. |
| **Up in the file**, **Front in the file** | The axes of the file that point up and to the front. A glTF fixes them (up +Y, front +Z, metres). An FBX says its own, and the card starts with them, with its unit and with **Mirror left and right**. OBJ and PLY do not say them, so a new file starts with the usual ones: OBJ up +Y, front +Z; PLY up +Z, front −Y. Up and front cannot lie on one axis: when you choose the axis of the other one, that one turns along. |
| **Metres for one unit** | 1 for a file in metres, 0.01 for centimetres, 0.001 for millimetres. |
| **Mirror left and right** | For a file from a left-handed tool. Turn it on when writing on the model reads backwards. |
| **Origin** | Where the zero lies: as in the file, in the middle, or in the middle of the underside. A scan with map coordinates lies far from its zero: choose one of the last two. |
| **Most points (cloud)** | A cloud with more points is thinned evenly to this number (100,000 at first). A model keeps all its points. |
| **Points** | **Vertices of the file**, or a number of points that you choose: **Spread over the surface** puts them evenly on the faces of a model, **Spread through the inside** fills a closed model evenly (both below). |
| **Count (spread)**, **Seed (spread)** | How many points are spread (10,000 at first, up to 1,000,000, or 100,000 inside), and a number that spreads them another way. |
| **Read when it is saved** | Reads the file again each time a tool saves it, while the Attribute Graph is open. Each time is one step of undo. Off at first. |

What comes along:

* **A model** (a file with faces) keeps its triangles, so **Surface** spreads particles evenly over it. Faces with more corners are cut into triangles, also hollow ones. When a face crosses itself, the status line says so.
* **A cloud** (no faces) has points only: use **Vertex**. Points without a place, as scanners write them for a beam that never came back, are left out.
* **All parts of a glTF scene** are placed as in the scene and become one Point Set. A file with bones, shapes or an animation gives its rest pose; the status line says so. Compressed glTF files (Draco, meshopt) are refused: export without compression.
* **All meshes of an FBX** are placed as in the scene, with their pivots and offsets. Of several levels of detail the first one is taken. Curves, cameras, bones, animations and materials are not read. A text (ASCII) FBX and versions before 7 are refused: export as binary, FBX 2011 or newer.
* **Lines** of an OBJ or a glTF, and edges of a PLY, are kept when the file has no faces.
* **Normals, colours and UV** are read when the file has them. Without normals, a model gets them from its faces, and the points of a cloud look up. Without colours the points are white.
* **Other values** of a PLY, such as `intensity`, and values of a glTF whose names begin with `_`, become attributes when you choose them (below).
* Materials and textures are not read. The status line names what was left out.

### Spread points over a model {#point-files-spread}

The vertices of a model lie where the tool put them: many in the face, few on the back. For one particle on each point, or a figure that particles build, choose **Points: Spread over the surface** and a **Count**.

* A part gets points by its area, however finely it is cut into triangles. The points keep a distance from each other, so there are no clumps.
* Each point has the normal, colour, UV and chosen values of its place on the face, blended between the corners. **Rotation** is taken from the nearest corner.
* The same file, count and seed always give the same points. The size and the origin stay those of the model.
* The Point Set has points only. Use **Vertex** in Point Set Sample, or **Points** in Emit from Shape. To emit anywhere on the faces, stay with **Vertices of the file** and use **Surface**: that needs no count and makes the project no larger.
* A file without faces cannot be spread; the message says so and the card stays as it is.

### Fill a model with points {#point-files-fill}

**Points: Spread through the inside** puts a **Count** of points into the body of a model. Use it for a body of [metaballs](draw.md#metaball-fill), such as a figure of water, or for particles that hold a shape from within.

* The points keep a distance from each other and from the faces. So there are no clumps and no holes, and no point stands on the skin.
* **The first points alone fill the model too**, only farther apart. A system with fewer particles than points still has a whole body.
* Each point has the normal, colour, UV and chosen values of the nearest place on the faces.
* The same file, count and seed always give the same points. They have no faces: use **Vertex** in Point Set Sample, or **Points** in Emit from Shape.
* The model must be closed, like one for 3D printing. A hollow in it stays empty. Where two parts of a model overlap counts as outside, as for an SDF Field: join the parts in the tool that wrote the file.
* A model without an inside is refused with the reason, and the card stays as it is.

### Values of a file as attributes

A PLY or a glTF can give each point more numbers: how bright the scanner saw it, how sure it was, a speed. Node Properties lists them under **Values as attributes**.

1. Tick a value. It becomes an attribute of the points, like those of a [Point Attributes](#your-own-attributes) card.
2. Change its name in the field beside it, if you like. A name starts with a letter or `_`; the built-in names are taken.
3. Read it with **Read Point Attribute**: the same name, and the type that the list shows.

* Numbers that belong together are one value: `flow_x`, `flow_y` and `flow_z` are `flow` with the type Float3; `vx`, `vy` and `vz` are `v`.
* Values are taken as they are. Three names are different, as for [points from the game](#shared-points): **Velocity** (Float3), **Rotation** (Float4, a quaternion in the order x, y, z, w) and **Radius** (Float) turn with the axes and scale with the unit of the file.
* A value that is not a number becomes 0. Whole numbers above 16,777,216 are rounded.
* You can choose as many values as you want. A chosen value makes the project larger. The exported effect holds only those that something reads, and each of them takes 16 bytes a point in the game.
* When you choose another file, the values that it has too stay chosen.

**The points are stored in the project.** The exported effect, another PC and the game do not need the file. When the file changes, the status line says so and the effect stays as it is until you press **Read Again**, unless **Read when it is saved** is on. Changing a setting reads the file again, so the file must be there for that. Undo brings the setting and its points back together.

At most 256 MB of file, 8,000,000 points of a cloud, 1,000,000 points and 2,000,000 triangles of a model are read. A Point File cannot be used with **Inside**, like every other model that was not made in the editor.

## Particles form words {#text}

**Text** turns letters into points. Open `Assets/Samples/CpuTextBurst.lfxproj` and play: the word gathers, stands, and bursts letter by letter.

1. Open the **Attribute Graph** card and choose **Add Node → Text**.
2. Type the text and choose a **Font**: one that is installed, or a file with **Choose a font file...**. The dialog draws the letters. If the font lacks a letter, the dialog names it; open **Second font** and choose a font that has it.
3. Press **OK**, and wire the card into a **Point Set Output**. **Edit text...** on the card opens the dialog again.
4. For one particle for each point, use **Point Set Count**, as in [One particle per point](#one-particle-per-point).

[![The Text dialog: the font list, the text, the letters and what the font says about its licence](images/editor/text-dialog-en.png)](images/editor/text-dialog-en.png)

- **Pairs** lets letters that fit into each other, such as A and V, stand closer, as the font says. It is on for a new text.
- **Vertical** makes lines that go down, and from right to left. Commas, brackets, small kana and the long sign take the form that the font has for vertical lines. Latin words and half-width numbers are turned; type full-width ones (`１２`) to let them stand. **Align** then goes along the line: Left is the top.
- Scripts whose letters join, such as Arabic, and scripts from right to left need no switch.

The card keeps the letters as curves. So the project opens on a PC without the font, and the exported effect holds only points. A new letter needs the font again.

**The licence of the font is yours to check.** The dialog shows the maker and the licence text that the font file carries. Check that your licence allows use in games.

| On the card | What it does |
| --- | --- |
| **Size** | The size of the letters in metres |
| **Letter spacing** / **Line spacing** | The space after each letter, and between two lines, as a part of the size |
| **Align** | Left: the text starts at the origin. Center, Right: its middle or its end is there |
| **Points** | **Outline**, **Fill** (inside the letters), both, or **Curves** ([the outlines as lines](#text-curves)) |
| **Spacing** | The distance between two points in metres. Smaller gives more points; at most 65,536. Every corner of a letter has a point, whatever the distance |

Each point also carries attributes for **Read Point Attribute**:

| Attribute | Type | What it is |
| --- | --- | --- |
| `Letter` | Float | The number of the letter, from 0, in the order in which one reads. Spaces are not counted. Two letters that the script joins into one shape count as one |
| `Line` | Float | The number of the line, from 0 |
| `LetterPlace` | Float2 | The place inside the letter, 0 to 1 from left to right and from bottom to top |
| `LetterCenter` | Float3 | The middle of the letter |
| `Outline` | Float | The number of the closed curve; -1 inside the letter. Parts of a letter that overlap in the font are joined to one outline |
| `Along` | Float | How far along its curve, 0 to 1 |

`Letter` as a delay makes one letter come after the other. Position minus `LetterCenter` is the way out of the letter. **UV0** goes from left to right and from top to bottom over the whole text.

### Put something on a letter {#place-in-the-effect-graph}

The Effect Graph can read a Point Set too. So an effect finds one letter and puts an attack or a model there. When you change the text, everything follows.

1. In the **Effect Graph**, add **Point Set Sample**. Choose the Point Set of the text, set **Pick** to **Vertex** and give an **Index**: the number of a point of that letter.
2. Wire its **Location** into **Read Point Attribute**. Set **Attribute** to `LetterCenter` and **Type** to **Float3**.
3. Wire the value into **Position** of a **Transform**, and the **Matrix** into a **Particle**, an Effect node or a model.

The same nodes work in a Spawnable Group and in an Emission. The effect reads the points of the same step as its particles do.

- With an Index below 0, the effect picks one random place and keeps it for the whole play. **Random stream** gives another place.
- A Point Set with no points yet, such as an engine mesh that has not arrived, gives the position 0, 0, 0.
- **Curve uniform** needs particles. Use **Curve** with an Index from 0 to 1.
- A Render Graph, a Custom Topology and a Point Attributes graph cannot read a Point Set. Read it in Update and hand it on with an attribute.

<a id="text-curves"></a>
### Letters as lines

With **Points** set to **Curves**, the card gives the outlines themselves in place of points. Each outline is one closed curve, in reading order; an O has two. Particles can then move along the letters.

[![The viewer with the word LIBERA as curves: each outline is a closed line, and the table lists its knots](images/editor/text-curves-en.png)](images/editor/text-curves-en.png)

1. In the particle's Spawn stage, add **Sample Curve** and choose the text's Point Set.
2. Open its advanced inputs and connect **Particle ID** to **Curve number**. The particles are dealt out to all curves, because numbers past the last curve begin again.
3. Give **U** a value from 0 to 1, or use **Follow Curve** in Update with the same **Curve number**.

The **Normal** looks at the reader and the **Binormal** lies in the plane of the text. A **Surface** pick reaches all curves, longer ones more often. Spacing and the attributes above belong to points: curves have none. A **Curve** Field follows one line, so it does not take a text.

**Neon letters:** in a Procedural Model, add a **Sweep**, set **Path** to a Point Set, choose the text's Point Set, and give it a small **Radius**. Every outline becomes a tube, or a ribbon that lies along it when **Section** is **Strip (flat)**. **Segments** counts for each outline; start with 48, and use more when round letters look cut. Corners always have their place. Connect a value from 0 to 1 to **End** and all letters are drawn at the same time.

![The word LIBERA as pink neon: one glowing tube along every outline, with sharp corners](images/neon-letters.png)

**Branches on the letters, or on any line:** see [Lines that branch](branches.md).

**A rim and light in a texture:** a picture can have the outlines too, see [A word or a logo with a rim](procedural-resources.md#lines-from-point-set).

The text is fixed in the effect: a game cannot change it while it plays.

## Points from the game

**External Points** takes any list of points the game sends to a **Slot** (such as enemy positions, hit points, or waypoints). Call the point-set update API from game code whenever the points change (see [SDK and runtime reference](engine-integration.md)).

Positions are world positions; colors are optional, one a point. The points have no triangles: pick them with **Vertex** in Point Set Sample. Until the game sends points the Point Set is empty.

<a id="bones-and-sockets"></a>
### Bones and sockets of a character

The points of a slot can be the bones of the character that the effect is placed on. In the Attribute Graph, choose **Add Node → Bones and Sockets**. It is an External Points card with **From = Bones and sockets**, a **Slot** and a list, **Bones**.

The list on the card counts by default. The placed effect can have another one for the slot, in **Bone Slots** (Unreal, Unity) or `bone_slots` (Godot), and that one then replaces it as a whole. So one effect can join the hands of one character and the feet of another. A slot with an empty list takes the list of the card.

```
hand_l, hand_r          point 0 is the left hand, point 1 the right hand
foot_l, foot_r          the same effect, at the feet
finger_*                every name that starts with finger_, sorted by name (finger_2 before finger_10)
hand_l, hand_r; foot_l, foot_r    two groups: a line joins the hands, another line the feet
```

* **The number of a point is its place in the list**, not the number of the bone in the skeleton. It is the same in every engine. A name may be there twice, so a line can return to its start.
* **`;` starts a new group.** A line joins only the points of one group. The numbers of the points go on through all groups.
* `*` stands for any letters and may be anywhere. A pattern leaves out the names that are in the list already. A slot has at most 256 points.
* Upper and lower case do not matter when no name fits exactly.
* **A name that is missing** keeps its number, so the other points do not move. Its point stays where it was last (or at the effect, if it never had a place), and a line leaves it out. A warning names it once, with names that look like it. The effect looks for it again about twice a second at 60 frames a second. **Alive** is 0 for its point, so particles can tell.
* **A slot name that the effect does not have** gives one warning, with the slots it has.
* The points are in the space of the effect, like an Engine Spline. To place particles in the world, use **Transform Point** with **Emitter Input**.
* **To stay on a bone**, keep the **Location** of Point Set Sample and read the point again in Update. Emitting from it only at the start leaves the particle behind.
* A card with **From = This effect's slot** can be filled with bones too, by the placed effect only. Its points have the position only.

Besides the position, each point has these attributes. Read them with **Read Point Attribute**, by name and type:

| Name | Type | Meaning |
| --- | --- | --- |
| **Alive** | Float | 1, or 0 while the bone is missing |
| **Group** | Float | The group in the list, from 0 |
| **Rotation** | Float4 | A quaternion, in the space of the effect. What it means depends on **Absolute rotation** on the card |
| **Velocity** | Float3 | Metres a second, in the space of the effect. The movement of the character is in it |

* **Absolute rotation off** (the default): how far the bone has turned since the rest pose of its skeleton. In the rest pose it is no turn. A socket, or a Transform or node on the bone, gives the turn of its bone. Use it for an offset that works on every skeleton, because the axes are those of the effect: X right, Y up, Z forward.
* **Absolute rotation on**: the own axes of the bone or socket as the engine has them now. Use it for a socket that somebody turned on purpose, for example along a blade. Two engines give the same numbers only when their importers give the bone the same axes.
* **An offset that turns with the bone**: Position + **Quaternion Rotate Vector**(Rotation, offset).
* **Velocity** is 0 in the first step, after a jump of the effect (a teleport that the game reports, or another parent), and when a missing bone comes back.
* The engine works out Rotation and Velocity only when something in the effect reads them.

How each engine finds the skeleton and the names: [SDK and runtime reference](engine-integration.md#bone-slots).

<a id="shared-points"></a>
### Shared names: one effect for every publisher

Set **From** to **Shared name** to read points that many publishers give under one **shared name** instead of a slot of this effect. Use it when the same points come from many objects: the candles of every chandelier in a castle can be lit by one effect.

* **Names belong to an asset.** A shared name starts with the asset that owns the points: `SM_Chandelier_A/Candles`, `SM_Hemisphere/Bottom`. Two assets can both have `Candles` without clashing. To read several, register a **group** (for example `Castle/Candles`) that lists them.
* **Register names in the project.** The project keeps the list of shared names with their attributes (Float to Float4). The card stores the name's id, so renaming a name in the list keeps every reader. Manage the list in **Settings → Project → Shared Names**, or ask the assistant (`libera_shared_point_names`); a name that is still read is only removed after you confirm. On the card, choose the name from the list. A group and its names have the same attributes: change them on the group, and they change on all its names, in Settings and through the assistant. The list is saved in the project's Project settings file, with the [render target slots](render-targets.md#render-target-slots-project-settings): point everyone at the same file (a team share or a file in your repository), and everyone reads the same names. Until you set one, the list is in a local default file that nobody else sees.
* **What the effect gets.** The points of every publisher, relative to the effect, with the name's attributes and **Alive** as Point Attributes (read them with Read Point Attribute). Alive is 1 while a point is published. When a publisher removes a point or goes away, its point stays where it was with Alive 0 for 120 frames, then its slot is reused: candles that go out can fade instead of vanishing.
* **When nothing publishes.** The Point Set is empty and the effect keeps running. A publisher whose attributes differ from the registered ones is not merged and is counted in the runtime statistics.
* **Checks.** A card that reads a name the project does not register shows a problem, and the compile stops because the attributes are unknown. The dependency graph lists which effects read each name.

* **When a read stays empty.** If nothing publishes a name an effect reads for about a second, the engine logs one warning that names it, so a missing component is easy to find.

**Publish from the game.** Put a **Libera Point Source** on the object that owns the points, for example the chandelier, and set its shared name. It is a component in Unreal (`ULiberaPointSourceComponent`) and Unity (`LiberaFxPointSource`), and a node in Godot (`LiberaPointSource`). It takes its points from:

* sockets or bones (Unreal) or chosen transforms and nodes (Unity, Godot),
* points relative to the object, which move with it,
* its child objects, one point each,
* a list your script sets in world space (Set World Points).

**Attributes with a fixed name are converted.** LIBERA FX turns these from the game's axes and units into the effect's, like the position. Every other name arrives as sent.

| Attribute | Type | What LIBERA FX does | Read it with |
| --- | --- | --- | --- |
| **Normal** | Float3 | converts axes: any direction | Read Point Attributes |
| **Velocity** | Float3 | converts axes and units | Read Point Attribute |
| **Rotation** | Float4 | converts a quaternion (x, y, z, w) | Read Point Attribute |
| **Radius** | Float | converts units | Read Point Attribute |
| any other name | any | nothing: color, weight, index | Read Point Attribute |

The game sends its own axes and units, with the same call in Unreal, Unity and Godot. The effect gets metres with X right, Y up and Z forward. The values follow the world's axes, like the points: turning or scaling the effect's object does not change them. If your game already sends an attribute called Velocity that holds something else, or that it converts by itself, give it another name. Export the effects that read a name again after you change its attributes.

Per-point attributes follow the same order. A socket, bone, transform or node in the list that is missing keeps its place with Alive 0, so the points after it keep their numbers; the engine logs one warning that names it. The component publishes every frame, so the points follow the object. It leaves the name when it is disabled or destroyed, or when its level unloads; its points then fade with Alive 0. You decide when the object loads; LIBERA FX never loads anything for a shared name. Every chandelier publishes under the same name, and each one is its own publisher. Try the sample **CpuSharedChandelier**: one effect lights the candles of every chandelier in the level. Function names for each engine are in the [SDK and runtime reference](engine-integration.md#shared-point-sources).

## Use engine meshes

* **Engine Mesh** names a static mesh in the engine, bound like any other engine asset. When the effect plays, the engine sends the mesh. In the editor the Point Set viewer shows it while an engine is connected through the engine connection.
* **When a mesh is missing:** the effect plays all the same. The Point Set is empty, and the log of the engine names the Point Set and the mesh once. As soon as the mesh is there (bound, or for a Skeletal Mesh on the effect's object), the points come, within about half a second. A mesh that cannot be read counts as missing: one without triangles, or one without CPU access and without a bake. A missing **Engine texture** of Point Attributes leaves the points as they are and reads 0.
* **Skeletal Mesh** names a skinned mesh and follows its pose and morph targets / blend shapes on the effect's object. Sampling by area and weights use the reference pose. For built games without CPU mesh access, see [SDK and runtime reference](engine-integration.md).
* **Axes, units and placement:** each engine sends vertices, normals, tangents, bone poses and morph deltas in its own coordinate system (Unreal: Z-up centimetres left-handed; Unity: Y-up metres left-handed; Godot: Y-up metres right-handed), and LIBERA FX converts them into effect space (metres, X right, Y up, Z forward). Points stay in **mesh local space → effect space**: the world position, rotation and scale of an actor in the level are not baked into the Point Set (attach the effect to that actor, or wire an **Owner Matrix** node).
* **Pivot and height weights:** points are measured from the mesh's own origin (its pivot), which varies by asset (base, centre, etc.). To emit from the top or tip of an asset, use **Point Set Weight** with **Position** and **Y / G / V**: the height in metres in effect space after conversion, from the pivot. Low and High are heights, not fractions: for a 2 m tree with its pivot at the base, Low = High = 1.8 keeps the top 20 cm; with its pivot at the centre, use 0.8. Pick the points with **Vertex** in Point Set Sample for a sharp tip: picking by surface also uses every triangle that touches the tip, down to its other corners.
* **Binormals** keep their direction on every engine: Godot's right-handed meshes are mirrored into the effect's left-handed space, and the tangent's sign is flipped with them, so **Binormal** (normal × tangent) points where it did on the mesh.

## Share points between effects {#point-set-libraries}

A shape that many effects emit from (a sword's edge, a logo, a scanned rock) can be saved once as a **Point Set library** and read by every effect. When you change the library, every effect that reads it follows at its next build.

* Select a **Point Set Output** fed by a Procedural or Engine Mesh source, type a name and press **Save as Point Set library** in Node Properties. The nodes before the output are saved as a library file (`.lfxpoints`) in the **Group library directory** (**Settings → Project → Projects and Folders**), and the output now reads it through an **External Points** card with **From = Point Set library**. The card shows **Library: name (revision n, hard / soft)**.
* In another effect, choose a library Point Set in the list and press **Use library**. Its name in the effect is `<library>/<output>`.
* **Load** chooses when the points reach the game:
  * **Hard (with the effect)**: the points are in the effect's package and are ready when it plays.
  * **Soft (the engine loads it)**: the package names the library only, with one *slot* for each library output it reads. Export the effect as an **effect bundle** (`.lfxbundle`, a file type in the export dialog): it holds the effect and its library files (`.lfxpts`, one per output). Drop the bundle into the engine. The effect lands where you dropped it, and each library goes to the project's **library folder**, where every effect shares it: Unreal **Project Settings → Plugins → LIBERA FX Libraries**, Unity **Project Settings → LIBERA FX Libraries**, Godot **Project Settings → Libera Fx → Import → Library Folder**. With no folder set, the libraries land next to the effect. A library file that is already there is reused, and it is updated when the bundle has a newer revision. Importing the bundle again updates the files it wrote, even after you moved them, and never makes a second copy. In Godot, the file `<bundle>.lfxbundle.assets.tres` beside the bundle remembers them: put it into version control with the bundle. If Godot cannot read it, it [asks what to do](engine-integration.md#texture-assets). The libraries are bound to the effect's slots for you. The effect does not start until its libraries are loaded, so no frame is drawn without its points. An unbound slot is reported at import and at play with the library's name, id and output.
  * **Swap a library in the engine**: bind another `.lfxpts` with the same output name and the same kind of points (points or a curve) to the slot. It must also store every built-in column and every attribute the effect reads from it (frozen points, for example, store no Tangent and no UV1, and only a Text as points has *Letter*); extra columns are fine. In Unreal, that is the spawnable asset's **Soft Libraries**. In Unity, it is the `.lfxp` import settings' **Soft Libraries**. In Godot, it is the `.lfxp` import option `soft_libraries/slot_N`. A library that does not fit is refused, and the message says why, naming the missing column when that is the reason.
* **Make local** puts the library's nodes into the effect in place of the card, to change them for this effect only.
* A library holds sources only: Procedural, Procedural Spline, Point File, Text and Engine Mesh points, with **Sort Points** and **Point Set Weight** between the source and the output. The attributes that the points of a Text (*Letter* and the others) or of a Point File bring are in the library too, by their names: read them with **Read Point Attribute** as from a set of the effect. Point Attributes, Use Frozen, Constrain Points, particles, events, Skeletal Mesh, Engine Spline and points from the game cannot be in a library. Sort Points and Point Set Weight compile into each effect that reads the library, and so do the effect's own Point Attributes, so swapping a `.lfxpts` in the engine changes only the points and what the library stores for them.
* A package stores each library's points once, however many cards read them, and the game builds them once while any effect uses them. A locked library cannot be changed. The **Dependencies** view shows which effects read a library.

## Freeze a Point Set

A Point Set whose points are expensive to build (a detailed Procedural Model, Point Attributes over many points) can be frozen. Select its **Point Set Output** and press **Bake** in Node Properties. The editor builds the set as it is at 0 s and stores the result in the node: positions, normals, colours after Point Attributes, uv0 and the triangles or lines. **Use Frozen** turns on, and the package then carries those points instead of the source, so the set costs nothing to build in the game. It also plays the same in every engine.

* The status line says when the frozen points are out of date because the Point Set graph changed since. Press **Bake** again.
* **Clear Bake** turns Use Frozen off and goes back to the live source. The frozen data stays in the node until you bake again.
* Curves stay live, because they are already cheap. Points from the engine (Engine Mesh, Skeletal Mesh, Engine Spline, External Points) cannot be frozen in the editor.
* Your own Point Attributes beyond colour are not frozen. A set that needs them stays live.
* You can also bake Point Sets from the command line ([Batch conversion](batch-conversion.md)).

## Troubleshooting

* **"Connect a Procedural Model or an Engine Mesh…" in the status bar when you double-click:** the Point Set Output has no Procedural Model, Engine Mesh or Skeletal Mesh wired into **Source** (Particle Points and Topology Points have no viewer).
* **"…names both a Field and a Point Set":** a Topology Source looks names up in both; rename one of them.
* **No particles from an Engine Mesh:** the log of the engine names the Point Set and the mesh that is missing. Check that the asset is bound in the engine and, for a Skeletal Mesh, that a skinned mesh with that asset is where the engine looks for it (see above).
* **Topology Points errors:** Topology Points read a topology of CPU or GPU particles, a remembering Field or a mesh Point Set. They cannot read a Ribbon Point List / Point History topology, a topology with a Merge, or a topology built from another Topology Points set.
* **"…comes from GPU particles: Point Set Weight runs on the CPU…" (or Point Attributes):** remove the card from a GPU source; see [GPU particles as a source](#gpu-particles-as-a-source).
* **"…Merge Distance runs on the CPU…" or "…a spline has only its knots":** set [Merge Distance](#merge-distance) of that Point Set Output to 0.
* **CPU particles on a GPU source lag behind:** expected. CPU readers see a readback 2–3 frames old; read the set from GPU particles if they must follow exactly.
