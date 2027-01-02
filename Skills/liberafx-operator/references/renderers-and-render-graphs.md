# Renderers and Render Graphs

## The Render Graph

- **Every renderer has a Render Graph** that decides position, facing, size and color per particle (context nodes
  Render View, Render Particle, Render Particle Custom, Render Context, and one Render Output). A new sprite starts
  with `Facing (Camera) → Roll Axes (particle Rotation)`; a new model with `Orient Axes (Draw Matrix × particle
  Orientation)`. There is no fallback without one. The inputs of a new Render Output are wired already: use
  `libera_graph_disconnect_nodes` before you connect something of your own. Render Graphs accept value nodes only: no
  Signals, Game I/O, lifecycle or simulation nodes, because drawing never changes simulation state.

## Orientation

- **Rotation / Orientation** (#127): particles set Rotation (roll, radians) and Orientation (quaternion x, y, z, w;
  identity default) in their stages (GPU: Rotation is built in, Orientation is a declared Float4 attribute named
  `Orientation`). Render Particle outputs both. **Facing** (mode Camera / Velocity / Axis) gives sprite Right/Up,
  **Roll Axes** rolls them, **Orient Axes** gives model X/Y/Z axes from a matrix and a quaternion.
- **Which way a particle faces** (#128, #347) is decided in the renderer's Render Graph alone; nothing rewires it for you.
  `libera_render_graph_orientation {nodeId}` lists what drives the orientation pins (wired nodes, the Render Particle / View /
  Context values they read, the ribbon fallback). To change it, enter the Render Graph and wire nodes as an author does:
  a sprite's Right / Up from **Facing** (mode Camera, Velocity, Axis, Target) through **Roll Axes**; a ribbon's Normal from
  **Ribbon Facing**. Bundled groups (`libera_graph_insert_module`, then wire each output to the pin of its name):
  **Flat on Ground** (rings, magic circles; lift the particle 0.02 m), **Stretch by Speed** (Right, Up, Size; Length per m/s
  0.05 is for fast sparks, raise it for slow ones; Front End 1 needs Position wired too), **Model Look At** (X / Y / Z Axis).
  Their Size, Position and Rotation are the particle's own until wired. Keep the author's own nodes between them and Render Output.
  **Ribbon Facing** (ribbon graphs only) keeps the strip Tangent (Render Particle `tangent`, ribbon graphs only) and
  turns the Normal toward the camera, a target or a fixed axis, plus Twist; **Facing** has a Target mode. A connected
  Normal always wins over the Ribbon renderer's Camera facing / Fixed up. Sample: `CpuRibbonFaceCamera` (three ribbons
  on one topology, one preset each).

## Renderer cards

- CPU and GPU particles draw through **renderer cards** in their Flow (sprite, model, metaball, ribbon, decal, light,
  radial blur; the available cards come from the node definitions). Use **Direct Draw** to draw without particles (sprite, model,
  metaball, ribbon, decal, light or radial blur card).
- A **Decal** card (CPU / GPU Decal Renderer, Direct Decal Renderer) projects a box per particle along its −Y Axis
  onto the scene (Render Graph: position, xAxis, yAxis, zAxis, size in metres width/depth/length, color whose alpha
  fades it); setting `maxAngle` (0, 180]; its Material pin takes an Engine Material only, and it draws into the
  Framebuffer only. A GPU Decal Renderer's boxes are read back to the CPU, so its decals follow the particles a few
  frames late (sample GpuDecalLights). Godot's Mobile and Compatibility renderers draw at most 8 decals on one mesh:
  split a large floor. A decal whose Render Graph reads the camera follows one camera, also when several draw it:
  `libera_graph_status` lists that under `notes` (not a problem).
- A **Light** card (CPU / GPU Light Renderer, Direct Light Renderer) lets each particle light the scene (Render Graph:
  position, color with alpha, brightness 1 = white at one metre, radius in metres; settings `lightType` fake|engine
  and `maxLights`, which counts engine lights only): no material, no shadows, the light goes through walls, and it
  draws into the Framebuffer only. A GPU card draws its fake lights only while the camera sees its bounds. What each
  engine cannot do stands in the docs page `light-renderer` (sample CpuTrailLights).
- A **Radial Blur** card (CPU Radial Blur Renderer, Direct Radial Blur Renderer; there is none for GPU particles) makes
  each particle a place that the radial blur of the post process goes out from (Render Graph: position, strength 0 to
  1, reach in metres with 0 = the whole screen, length, falloff, spin in degrees, innerRadius, softness, opacity,
  depthMargin in metres; setting `depthTest`): no material, any number of places, all engines, the Framebuffer only.
  The game needs the Post Process Controller (sample BlastField). Let strength fall with Normalized Age.
- A Direct Draw has no lifetime: it lasts as long as its scope and never keeps the effect from ending (use a Spawnable
  Group with Lifetime to time it).
- **Every renderer card takes its Material (and a Model card its Model) through pins** (#181): CPU, GPU and Direct
  cards alike, Ribbon cards included. Each card's Particle Input Material / Input Model node shows on its container
  (CPU Particle, GPU Particle, Direct Draw) as a pin named `<card>: Material` / `<card>: Model`; wire an Engine
  Material or a Procedural Material, an Engine Model or a Procedural Model to it (a Decal card: an Engine decal
  material only). Cards hold no material, model or texture settings of their own; assign engine assets on the Engine
  Material / Engine Model node wired to the pin.
- A ribbon with nothing on its Material pin draws the built-in vertex-coloured ribbon.
- GPU cards: a GPU Model Renderer pairs an Engine Model with an Engine Material (or none: the model's own) and a
  Procedural Model with a Procedural Material (or none: white); mixed pairs fail the build. A GPU ribbon (GPU Ribbon
  Renderer, or a Direct Ribbon Renderer on a GPU particle topology) with a Procedural Material or an Engine Material
  (exactly one) draws the strips as a camera-facing surface like a GPU Metaball (Godot: the material must include
  `libera_metaball.gdshaderinc` and call `LIBERA_METABALL_VERTEX`, else only the ribbon's color draws, with a warning).
- Only the material decides blending: a Procedural Material's `blend` is `alpha`, `additive`, `opaque` or `masked`
  (`cutoff`, default 0.5).
- **Particle values → Material** links live on the renderer card (parameter `particleMaterialBindings`) and need a
  Procedural Material on its pin; Metaball cards have none.
- A metaball is a ball (`radius`), or a box, capsule or ring: parameter `shape` (`sphere`, `box`, `capsule`, `ring`) of the card for all particles, or the
  Render Graph output `shape` (0, 1, 2, 3) for each, which also lets them melt into each other. Then `size` (the whole box, metres), `melt` and `xAxis`/`yAxis`/`zAxis`
  count; capsules stand along Y, rings lie in XZ. Two shapes join when their gap is about half of `melt`.

## Render Targets

- **Render targets** (#112): every renderer card sits under a **Target**: the **Framebuffer** (a new node's default;
  removable, at most one) or a **Render Texture** that names one of the project's slots (Settings > Project > Render
  Targets; at most 8; default `Distortion` = RG signed UV offset, Add, clear 0, depth test on, read by the module
  Distortion of the Post Process Controller). The card is unchanged; under a Render Texture it writes its material's
  RGBA into the slot. Set the renderer node's hidden `renderTarget` parameter (`''` = Framebuffer, or a slot name)
  with `libera_graph_set_parameter`; in the UI use a Target card's **+ Add Renderer** or **+ Add Target**. Sprite,
  Model, Metaball and Ribbon cards take both targets; Decal, Light and Radial Blur cards take the Framebuffer only.
- An unknown slot fails to compile.
- Slots blend Add, Max, Alpha or Multiply and clear `EveryFrame` (default) or `InUse` (kept while drawn into, cleared
  once when nothing draws).
- Engines: Unreal and Unity (built-in; URP with the Libera Fx Post Process Feature) draw CPU/GPU/Direct sprites with a
  Procedural or default material into slots. Unreal also draws models, metaballs, CPU/Direct ribbons and Engine
  Material sprites there with their material (unlit or translucent only: emissive to RGB, opacity to A; a GPU particle
  ribbon without a material draws the color of its points). Unity draws them into slots with their own material (slot
  blend set through the material's blend properties). Godot also draws Model/Metaball/Ribbon renderers and Engine
  Material sprites into slots through a per-camera layer view (their own materials; use unshaded ones, a lit one
  gets no ambient light there; depth test and signed values need Forward+; Compatibility
  draws no slots; slots use visibility layers 21-28). The engines bind the slots by themselves
  (`AutoCreateDefaultSlots`, on by default).
- A renderer may override its slot's blend with the parameter `targetBlend` (`''` = the slot's, or
  Add/Max/Alpha/Multiply; Inspector "Slot blend"; ignored under the Framebuffer).
- A fade: InUse slot + a view-covering quad drawn first with Multiply and factor exp(−rate×Δt). Clear is per slot:
  while InUse, every effect drawing into it accumulates unless a fade quad draws too.
- Samples (`libera_create_particle_sample`): `DistortionShockwave` (ring every 2 s) and `DistortionTrailFade` (moving
  ring + fade quad; tell the user to set the Distortion slot to InUse).
- A node with no renderers (no targets) draws nothing; that is valid, for example a particle that only writes Fields.

## Sort and bounds

- **Sort particles** (#168, docs `cpu-particles.md#sort-particles`): the CPU Sprite / Model renderer cards (and their
  Direct cards) and the GPU Sprite / Model renderer cards have `sortMode` (`None` default, `ViewDepth`, `Distance`,
  `OldestFirst`, `YoungestFirst`): the order of that renderer's particles, back to front for the two camera modes,
  keyed by the Render Graph's drawn position and the scope's Render View; ties keep a fixed order. Set `ViewDepth` for
  alpha-blended smoke; leave Additive sprites at `None` (cost ~0.7 ms per 10,000 particles per frame on the CPU; on
  GPU cards the sort runs on the GPU). Ribbons and metaballs have no Sort Mode. Package: `sortMode` (`viewDepth`, …)
  next to `target` (GPU: in the renderer binding), absent for None.
- #226 `sortMethod` (docs `cpu-particles.md#sort-method`; only for `ViewDepth` / `Distance`): `Exact` (default),
  `Cells` (`sortCells` 2–8 per axis, default 4: the box cut into cells drawn by cell centre) or `Buckets`
  (`sortBuckets` 16–512, default 128: the key range cut into buckets); inside a cell or bucket particles keep spawn
  order, so the order is wrong only for particles closer than one cell / bucket. Box: CPU = the particles' measured
  box, GPU = the Fixed bounds (none → exact). ~6–15× cheaper than Exact; use for large soft smoke. Package:
  `sortMethod` (`cells` / `buckets`) and `sortResolution`, absent for Exact.
- **Bounds** (#133, docs `draw-order.md#bounds`): every renderer card has Advanced parameters `boundsMode` (`Auto` =
  the engine measures the drawn instances, or `Fixed`), `boundsPadding` (float m >= 0 on every side; default 0.5
  CPU/Direct, 0 GPU) and, used only when Fixed, `boundsCenter` / `boundsExtent` (vector3 m, centre and half size > 0;
  default [0,0,0] / [5,5,5]), in the scope owner's space (not the Draw Matrix's). GPU renderers offer Fixed only; a
  GPU Ribbon Renderer (or a Direct Ribbon Renderer drawing GPU particles) must be Fixed. Invalid bounds fail to
  compile naming the renderer. Package: `bounds` `{mode:"auto",padding}` or `{mode:"fixed",padding,center,extent}`
  next to `target`. Unreal, Unity and Godot apply it.
