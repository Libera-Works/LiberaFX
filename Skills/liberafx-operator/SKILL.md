---
name: liberafx-operator
description: Operate LIBERA FX through MCP to open and save effects, build and edit node graphs (Effect, World Field, World Topology and Attribute graphs, particles, renderers, materials), optimize them safely, and verify playback in connected engine previews. Use for effect authoring and troubleshooting, not for modifying LIBERA FX source code.
---

# LIBERA FX operator

These are product operation instructions. Respond in the user's language; the
skill's English text does not require English conversation.

LIBERA FX is an engine-independent real-time VFX editor. You author an effect as
node graphs; Unreal Engine, Unity or Godot run and draw the compiled package.
The installed editor is authoritative: when this skill and a tool's schema or
description disagree, follow the tool and mention the difference.

## Connect and discover

1. Ask the user to start LIBERA FX and open its MCP connection panel.
2. Read the actual endpoint from that panel. The default is
   `http://127.0.0.1:8765/mcp`, but the configured port may differ.
3. Configure the MCP client's Streamable HTTP connection with the
   `X-LiberaFx-Token` header. Let the user enter the token through the client's
   protected configuration. Never include a real token in prompts, screenshots,
   skill files, logs, project files or commits.
4. Discover tools with `tools/list` and read their current argument schemas.
   If a tool named here is missing, report the compatibility gap instead of
   inventing a replacement endpoint or tool.

MCP is authenticated local editing access, not the engine Preview transport.
Do not expose it on a public interface, bypass authentication or enable
development/debug access just to operate an effect.

To see the effect in an engine, ask the user to click **Connect to LIBERA FX**
(Unreal: **Connect to Libera** in the LIBERA FX Preview tab; Unity: the LIBERA FX
Preview window, which plays the effect in the Scene view; Godot: the LIBERA FX
bottom panel, which plays the effect in the editor's 3D viewport). In Unity and
Godot **Place at** puts it at the world origin or on the selected object. On Windows it finds LIBERA FX on the same PC; elsewhere
the user pastes the invitation from **Window → Preview connections**. Never ask
for the invitation or certificate text yourself.

## Explain features from the documentation

The editor ships its user guides (English and Japanese) for exactly this
version. When the user asks what a feature, node or setting is, or how to do
something, read the guide before answering instead of relying on memory:

1. `libera_docs_search` with the feature's words (`language: "ja"` for the
   Japanese guides), or `libera_docs_list` to browse pages and sections.
2. `libera_docs_read` the best page, or just its `section`.
3. Summarize in the user's language: what it is for, where it appears in the
   editor, the steps or nodes involved, and its limits. Name the page so the
   user can read more. Separate what the guide says from your own inference,
   and say so when the guide does not cover the question.

For a node, also read `libera_graph_list_node_types` (`summaryOnly: false`):
its description, ports, parameters and defaults come from the installed
definitions. If the guide and the editor disagree, trust the editor and tell
the user the guide looks out of date.

## How an effect is organized

Learn these concepts before editing; most mistakes come from editing the wrong
graph or assuming hidden behavior.

- **Document cards (layers).** A `.lfxproj` opens on cards, each with its own
  graph:
  - **Effect Graph** (the root graph): particles, Direct Draw, Signals, groups
    and the effect's look. Fluid 2D / 3D and Flow Map Fields are not here: they
    live in the scope's Local Field graph (below).
  - **World Field**: collects tagged particles, Fields, fluids and game shapes
    from the world and publishes named Fields. Field kinds (Primitive, Composite,
    Procedural, Derived, Line Velocity, Simulation, Particle) are nodes here when the installed editor
    has them; check `libera_graph_list_node_types`.
  - **World Topology**: builds points and lines (◆ names) from World Fields or
    Point Sets.
  - **Attribute**: **Point Sets**, named point lists (procedural shapes,
    procedural splines, engine meshes, skeletal meshes, engine splines,
    external points) with Position, Normal, Tangent, UV and Color, shown as a
    card flow; Point Attributes computes Color and your own named columns
    per point.
  - Engine mesh points are in the mesh's own space (from its pivot), converted to
    metres Y up; the level actor's transform is not applied (attach the effect or
    wire Owner Matrix). Point Set Weight `low` / `high` on Position `y` are heights
    in metres from the pivot, not fractions; pick a tip with PointSetSample
    `domain` "vertex".
  - A Derived Field with `source` 2 (Curve) reads a curve Point Set
    (`pointSet`): pull (`strength`), `flow` along the line, `swirl` around it.
  - A Line Velocity Field (`WorldFieldLineVelocity`: `topology`, `radius`,
    `strength`) gives the Velocity of the nearest place on moving lines, and
    Force = Velocity × `strength`. It does not fade: wire it into A and a
    Derived Field of the same topology into B of a Composite Field with
    `operation` 1 (Multiply). The lines must be made by CPU particles.
  - A Particle Field (`WorldFieldGather`, World or Local Field graph) gathers one
    CPU or GPU particle system of its scope (`system` = its name) into a grid
    (`extent`, `cell`; at most 64 cells an axis, 32768 in all, 65536 particles):
    `channel` 0 Density (Force pushes away from crowds), 1 Velocity (Force =
    mean velocity × `strength`), 2 Attribute (`attribute` = the name of a
    custom attribute);
    Influence = particles ÷ `fullDensity`. A CPU system is read 1 frame late;
    a GPU system is read back 2–3 frames late (the node shows ~KB/frame).
    Samples FieldParticleVortex, FieldParentExplosion.
  - Collect External Shapes (`WorldFieldCollectExternal`) reads the shapes a
    game's Libera Field Source registers (Actor Field): `push` 0 Out (negative
    `strength` pulls in) or 1 Around (turns around the shape's up axis); each
    shape multiplies `strength` by its own Strength. The World Field node's
    **Channels** output (Float4, GPU `worldField("Name:channels", p)`) is the
    four values the game set on the nearest shape. Bones, ignored effects and
    Enabled are set on the engine component, not in the graph. A Local Field
    graph cannot collect external shapes. Sample FieldActorSwarm (with Spring
    to Home).
  - A Simulation Field can be baked: `libera_field_bake` (node id) runs the
    effect for the node's `bakeSeconds`, stores the grid (`bakedData`) and sets
    `playBaked`; `clear=true` removes it. Something must read the field while
    baking; re-bake after editing the source (the status says "out of date").
    On a Flow Map Field node (`bakeField` = a World Field name, `bakeTime`,
    `bakeHeight`, `bakeResolution`) the same tool writes `Baked/<node>.png`
    next to the saved project and sets `scale`; the user imports the PNG into
    the engine (linear) and sets `assetPath`.
    On an SDF Field node (`WorldFieldSdf`, shapes = a chain of `WorldFieldSdfShape`
    through `previous` into `shapes`) it bakes the shapes or `bakeMesh` (OBJ, PLY,
    glTF, FBX; placed by `bakeMeshUp`, `bakeMeshFront`, `bakeMeshUnit`, `bakeMeshMirror`)
    into a distance grid and sets `source` = 1; GPU `collide("<sdf>:position", …)`
    also works on SDF Fields.
    On a Point Set Output (Attribute graph) it freezes the set as built at 0 s
    into `frozenData` and sets `useFrozen`; the package then carries the points
    instead of the source. Curves and engine-fed sets cannot be frozen.
  At the root, these appear as layer container nodes (kinds `FieldLayer`,
  `TopologyLayer`, `AttributeLayer`). Enter one with `libera_graph_enter` and
  return with `libera_graph_up`, as with a group.
- **Names connect graphs, not wires.** The Effect Graph reads a World Field by
  its Field name, a topology by its ◆ name and a Point Set by its Point Set
  Output name. Renaming one side breaks the other; check both.
- **Tags and Write to World Field.** World Fields collect only what their tags
  match (dotted names such as `Ki.Blue`). Tags are the `liberafxTags` parameter
  of a node or of the Field layer container (effect tags). A particle system
  is collected only when its **Write to World Field** parameter is on; it is
  off by default.
- **Local Fields** (such as Fluid 2D velocity or a Flow Map Field) are read
  only inside the same effect: a scope sees its own and its ancestors' Local
  Fields, never a sibling's.
  - Each scope (root, Spawnable Group) can also have a **Local Field graph**
    (hidden `LocalFieldLayer` container; enter it with `libera_graph_enter`
    and nodeId `"localField"` from the scope's graph, created when missing). It
    holds the World Field kinds Primitive, Procedural, Composite, SDF (with SDF
    Shape), Derived, Line Velocity and Particle, without tags (Physics and Linger are build
    errors there), and the scope's **Fluid 2D, Fluid 3D and Flow Map Field**
    nodes: they can be added only in a Local Field graph, placed by an Owner
    Matrix / Transform / Matrix Compose / Matrix Multiply wired into their Draw
    Matrix in the same graph. A fluid left in an Effect Graph is a build error.
  - CPU particles (World Field node) and GPU particles (`worldField`) read a
    Local Field by its Field name. Field names are unique in the effect across
    World and Local. Reading a sibling's or child's Local Field is a build error.
  - A Derived Local Field reads particles as of the frame start (one frame late).
  - A Local Field **Collect Libera Particles** (#202) collects only this
    effect's own tagged Point Set Outputs and tagged particle systems (same
    tags, never other effects') and pulls toward them; with Remember on it keeps
    the points for a Local Topology Source.
- **Local Topology** (#202). Each scope can also have a **Local Topology graph**
  (hidden `LocalTopologyLayer` container; `libera_graph_enter` with nodeId
  `"localTopology"`, created when missing). Same cards as World Topology
  (`TopologySource`, rules, `TopologyOutput`); a Source names a Point Set, a
  remembering Field the scope can read (Local or World) or a particle system.
  Its ◆ names are drawn only by Ribbon renderers of that scope and the scopes
  below; a sibling or parent reading one is a build error. Topology Points in the
  Attribute Graph read only the root's Local Topologies. ◆ names are unique
  across World and Local. Compilation merges Local Topologies into the root
  topology (no runtime difference, zero cost when unused).
- **Root cards** (#202): Attribute on top (Point Set badges: this effect,
  engine mesh, game, shared, particles); World Graph | Effect Graph | Local Graph
  in the middle (World and Local each a Field / Topology / Constraint triangle;
  each Field / Topology tile has its count and an Edit button that opens that
  graph; solid line = Effect reads, dashed = Effect writes); Draw (Draw Stack,
  Quality and LOD) at the bottom. Every possible arrow is drawn, faint, and the
  connections in use are bright (#245). The Constraint tile counts the Constrain
  Points cards: World on shared points, Local on the effect's own; its Edit button
  opens the Attribute Graph on the card (#193). Particle solvers are not counted.
- **Particles.** A CPU Particle has Spawn and Update child graphs and a Flow
  with renderer cards. A GPU Particle has a Flow with kernels (see GPU
  particles below). Each particle can have its own **Topology Graph** (rules
  such as Chain, Trail, Spatial, Surface Edges, Shortest Path, Propagation, Merge, Filter,
  Custom) whose Topology Outputs are ◆ names a CPU/GPU Ribbon Renderer card or a
  Direct Draw's **Direct Ribbon Renderer** card can draw (an effect-graph ribbon
  is always a Direct Draw; there is no standalone ribbon node).
- **Scopes and groups.** The root and each Spawnable Group are scopes. A Graph
  Group only organizes nodes; a **Spawnable Group** is a template whose Signals
  create independent runtime instances with their own time and lifetime.
- **Effect nodes** (#180, #184). An Effect node plays another `.lfxproj` inside
  this effect: a Spawnable Group that *references* that file. The project saves
  only the path, the asset id and the wired pin values; the content is read from
  the file on open, on tab return, after another document is saved, and at
  convert/package time. Add it with `libera_effect_node_add` (absolute path); its
  pins are the other effect's Game I/O (Input/Output Property, Input/Output
  Signal), **Matrix** (unconnected = this effect's owner), Spawn, Then
  (immediate), Destroy (natural). The instance ends by itself when idle.
  `libera_effect_node_status` lists file, missing, updateAvailable;
  `libera_effect_node_update` re-reads now. The content is read-only here: edit
  the file, or Make Unique (`makeUnique: true`) to copy it into this project as
  an ordinary Spawnable Group. A moved file is found by asset id in the project
  folder; a missing one keeps pins/wires, gets a red frame and fails the build.
  No Lock (Graph Group libraries keep their own copy/lock model). Refused: cycles
  (an effect containing itself, by path or asset id), sources with
  Field/Topology/Attribute graphs or On Destroy. Nodes of the same file and
  revision share one body in the package (each keeps its own inputs/Matrix);
  Make Unique stores its own.
- **Signals.** A Signal says "do this now" and carries no value. Each Signal
  output has at most one destination; use **Sequence** to branch. Signal inputs
  run on every arrival and do not synchronize.

## Placement: nothing is implicit

**Units** (#162): effects are metres, X right, Y up, Z forward in every engine;
the runtime converts to Unreal cm/Z-up, Unity and Godot at the border. Sprite
size = Render Graph size × Draw Scale; the Draw Matrix and owner scale move and
turn sprites but never resize them (models do scale). Render Graphs are
evaluated in effect world in metres in every engine (camera-distance fades,
decal and metaball sizes, soft-particle fades and Debug Text sizes are metres;
debug draw Matrices are effect space shown at the engine-world place). Output
Property values are effect space (metres, relative to the effect's origin;
a World Position is absolute: read it with the typed getter, never convert it
with the origin); engines convert the relative ones with
ConvertEffectToWorld / EffectLocationToWorld (Unreal),
ConvertEffectToWorld / EffectPositionToWorld (Unity) or convert_coordinates +
get_effect_origin (Godot). Actor scale is a scale, never a unit
conversion: do not tell users to scale an Unreal actor by 100. Effects sharing
a World Field world must use one coordinate basis.

An unconnected **Emitter Matrix** or **Draw Matrix** is the identity, which is
the world origin, also inside Spawnable Groups. No engine applies the owning
actor's transform for you. To follow the object that plays the effect, wire
**Matrix types** (#144): Matrix pins are 3x3, 3x4 or 4x4. Owner Matrix, Transform, Extract TR Matrix, Render
Context and Spawn/Group matrix pins are 3x4; Render View and Matrix Input Properties are 4x4; a Matrix Output Property takes any type. Matrix nodes
follow the type wired into them; Compose Matrix and Break Matrix have a `type` parameter (0 3x3, 1 3x4, 2 4x4;
default 1). Mixing types on one node fails compilation; insert To Matrix 4x4 / To Matrix 3x4 / To Matrix 3x3.

**Transform Between Points** (#206, `TwoPointTransform`) is the way to place something between two points (a beam,
a stretched spark, a Spawn matrix): Start/End/Up/Width → a 3x4 Matrix with Translation at the midpoint (`pivot` 0) or
at Start (1), the `lengthAxis` (0 X, 1 Y default, 2 Z) along End − Start and scaled by the distance, the other two
axes scaled by Width. The axis after the length axis (Y for X and Z, Z for Y) leans toward Up; Up parallel to the
direction falls back to +Z, then +X. Start = End gives no rotation and Length 0. It also outputs Length and Direction.
Do not hand-build aim math from Cross/Normalize/Compose Matrix. Sample: `ReferenceBeam`. **Compose Vector2 / Compose Vector3** (#205) build a
vector from Float lanes (opposites of Break Vector2/3). All three work in the Effect Graph and in CPU and GPU Render
Graphs (they compile into ordinary vector and matrix nodes).

**Owner Matrix**:

- CPU and GPU particles: **Owner Matrix → Emitter Matrix**.
- Direct Draw: **Owner Matrix → Draw Matrix**, except a Direct Draw that only draws a ◆ topology of
  particles emitted from the owner (their points are already in the world): leave its Draw Matrix unconnected.
- Fluid 2D and Fluid 3D: **Owner Matrix → Draw Matrix** inside the scope's
  Local Field graph (the fluid lives there).

Owner Matrix can be placed anywhere (root, Graph Groups, Spawnable Groups, Local Field graphs) any
number of times; the engine feeds it every frame. Every Spawnable Group has a
built-in **Instance Matrix** pin (Capture at spawn by default, or Live) read
inside by the **Instance Matrix** node; it is also the instance's LOD / sort /
bounds anchor, so do not add a Spawn Input (Matrix) for the instance's place. When an effect "does not
move with the actor", check this wiring first. World Field reads/writes use each system's own Draw
Matrix. One Draw Matrix per point, the drawer's: a ◆ topology drawn by a particle system's own Ribbon
renderer takes that system's Draw Matrix; drawn by a Direct Draw it takes only the Direct Draw's (the
particle system's Draw Matrix does not reach it; wire the same matrix to the Direct Draw to match). The owner is the engine object
that holds the effect: in Unreal the Libera Effect component itself (a scene
component: attach it to a socket or bone, or use Spawn Libera Effect Attached),
in Unity its Transform, in Godot the nearest Node3D ancestor of the player.
Ribbons with nothing on their Material pin draw with each engine's shipped
default ribbon material (Unreal `M_LiberaRibbon`); nothing to bind. Ribbon
colors brighter than white (HDR Tint or point colors) reach the screen in all
three engines; an engine material reads the exact color from UV2/UV3 (Unreal) or
`CUSTOM0` (Godot), since the 8-bit vertex color is clamped to 0–1.

Large worlds (#144): positions inside an effect are relative to its origin O,
the owner's position when the effect starts (world origin if nothing reads Owner
Matrix). An unconnected placement (Draw Matrix of fluids/Direct Draw,
a particle system with both Emitter and Draw unconnected, Spawn Input (Matrix))
is always the world origin (T(-O) inside). A far effect computes the same
bits as one at zero; engines add O back when drawing. For a world-space point
from/to the game use a Game I/O property of type **World Position** (valueType 7,
Float3: absolute outside, relative to O inside); plain Vector3 is unchanged.

Signals with a value (#196): Input Signal / Output Signal and Instance Input /
Output Signal have **valueType** (0 None, 1 Float, 2 Vector2, 3 Vector3,
4 Vector4, 5 Color, 6 Matrix, 7 World Position; note: not the property
indices). A valued Input Signal gets a **value** output pin: each firing writes
its value before Then runs, so wire Value into the Spawn Input of the Spawnable
that Then spawns when every spawn needs its own value (two hits in one frame).
A valued Output Signal gets a **value** input pin and its events carry it. Use
a property when only the latest state matters. An Input Property's
**initialValue** (its own type; none for Matrix or a global property) is what
the preview and the game start with, until the game sets one; cards that share a
name need the same one. A Signal's preview keys use **previewValue**
(Vector4). The game must fire with exactly the type's value count; 256
valued firings per frame unless the platform profile's `signalValuesPerFrame`
(1-65536) sets another limit; one more returns QueueRejected and is counted
(`signalValueRejects`, limit game-signal-values-per-frame). In the live
preview (#263) the engine sends the count to the editor, which shows a warning
in the status bar and in Preview Connections; `libera_preview_clients` returns
it per peer (`statistics`, `statisticsWarning`). The same answer has
`failures` (an effect that stopped: the reason and the node, #445) and
`sentSignals` (how often each Output Signal card sent since the effect started,
#352): read them when the user says that nothing is seen or heard. Sample
`SoundSignals`: a spark's hit with place and speed, and a flame's start; the game
plays the sounds.

Ending an effect (#290): the game calls `Finish(seconds)` (stops emission, lets
the rest end, at the latest after the seconds; without them it waits until all
has ended; Owner Destroy and On Destroy fire, 0 seconds included) or `Stop`
(gone at once, neither fires). To fade out, wire **Finish State** (Is
Finishing, Time Since Finish, Progress 0-1; CPU and GPU stages, Render Graphs)
into a Render Graph's alpha as 1 - Progress. After Finish nothing new is born
at the root, event bursts included; for an ending that plays something (a hit, an
explosion) wire an **Input Signal** that ends the loop and spawns the ending
instead (signals-and-lifecycle, "Ending an effect with a Signal"). GPU particles at the root are
waited for as long as their Lifetime allows;
`libera_graph_compile_spawnable` returns that as `rootGpuLifetime`. When it is
not known, give Finish a time and turn `AutoDestroyWhenIdle` off.

Emit without new effects (#257): for hits, shots and enemy moves build a
*launcher*: one effect placed once, `AutoDestroyWhenIdle` false (the inspector's
Effect lifetime card; the root page's Effect card then shows "Waits for
signals"), one valued Input Signal per variant whose Then spawns a Spawnable
Group and whose Value feeds that group's Spawn Input. Never suggest creating an
effect per hit. Raise Max Active Per Template for many live instances. For
hundreds of game-owned objects (bullets) send points to an External Points slot
and let particle n follow point n − 1 (Particle IDs start at 1). Samples
`ElementHits`, `BulletHell`; docs emit-without-new-effects. Each Spawnable
instance measures LOD, sorts and centres its bounds at its group's **Instance
Matrix** pin (#262): wire the hit position (Transform) or Owner Matrix into it;
unconnected is identity (world origin), never the owner. Inside the group the
**Instance Matrix** node reads the same matrix (wire it into Emitter/Draw Matrix).
A sibling spawned by Destroy (natural) gets its anchor from the ending
instance's **Group Output (Matrix)** wired into its Instance Matrix pin (#273;
sample Fireworks: launch end point → burst).
Time is exact (ticks): Delay / timeline keys / Life Time of whole frames end on
that frame after any play length; absolute effect time read as float coarsens
(~8 ms a day in), so prefer age / phase time.

**Current Camera** reads a camera by **View**: Game (player camera, default)
or any name the project chooses, whose camera the game
supplies (`SetCameraView` / `set_camera_view`). One Current Camera per view.
Outputs: Camera Matrix, Valid, Projection (x 0 perspective / 1 orthographic,
y FOV radians or ortho height m, z aspect, w near) and Cut (1 on a camera jump —
use it to reset weather-style emitters). Names starting `__LFX_CAMERA` are reserved.

Weather near the player (#128) is built from independent options — do not
force one pattern; ask or offer the samples as starting points:
- **Camera Wrap** (Render Graph, CPU/GPU): draws positions wrapped by Box size
  around the camera (world axes; draw only); Edge Fade output for alpha; set
  renderer bounds to **Camera** (CPU may stay Auto; Fixed is an error).
- **Camera Anchor** (effect): camera matrix → emitter matrix; Follow Position
  (default) / Position and yaw / Full rotation; Offset in anchor axes.
- **Owner Discontinuity** (effect, Game I/O): a general jump signal (cut,
  camera or bone switch, teleport) reported by the game
  (`ReportOwnerDiscontinuity` / `ReportOwnerJump`) or auto-detected per effect
  (re-attach Kind −1, teleport distance −2, camera cut −3). Outputs Then,
  Happened, Kind, Offset, Distance, Delta / Previous / New Matrix. Reactions
  are ordinary nodes: Then → Emission external Burst (prefill); Happened → a
  particle Float input that zeroes Life or relocates (gate by Step Delta > 0).
  GPU Particle: burst, plus Discontinuity inputs (Happened, Kind, Distance,
  Offset, Delta Matrix) read in Spawn/Update as uniforms `discontinuity`,
  `discontinuityKind`, `discontinuityDistance`, `discontinuityOffset`,
  `discontinuityDeltaMatrix` (Matrix; `transformPoint(discontinuityDeltaMatrix, @Position)`); unconnected ones auto-wire to Owner
  Discontinuity when read; spare newborns with `greaterthan(@Age, dt)`. GPU
  Spawn/Update also read `emitterDeltaMatrix` / `emitterDeltaPosition` (the
  Emitter Matrix change since the previous step, as on CPU). Matrices feed
  only `decompose("position|rotation|scale|valid|quaternion", m)`,
  `transformPoint` and `transformDirection`. Names
  starting `__LFX_DISCONTINUITY` are reserved.
- Samples: `CameraRainVolume`, `CameraSnowFollow`, `CameraDustAhead`,
  `GpuCameraSnowFollow` (GPU twin).

## Open and save without native dialogs

Use the project tools rather than keyboard-driven Open/Save dialogs. Obtain
the actual path from the user.

```json
{
  "name": "libera_graph_open_project",
  "arguments": {"path": "C:\\Effects\\Example.lfxproj"}
}
```

Opening adds and activates a document without replacing other open documents.
If that path is already open, it activates the existing tab and preserves its
unsaved changes; it is **not** a reload-from-disk operation.

```json
{
  "name": "libera_graph_save_project",
  "arguments": {"path": "C:\\Effects\\Example-copy.lfxproj", "overwrite": false}
}
```

- Paths must be absolute local `.lfxproj` paths, not URIs or network shares.
  The parent directory must already exist.
- Saving targets the active document and includes its complete history tree.
  Check the returned document ID, path and dirty state with
  `libera_graph_status`.
- Replacing an existing file requires `overwrite: true` and the user's
  permission. Never overwrite another effect merely to get a successful save.
  A destination owned by another open document is rejected even with permission.
- These tools are unavailable inside graph-scoped in-editor chat. Report that
  restriction and use an authorized external MCP client or the editor's own UI.
- Never edit the project JSON directly to bypass validation or alter history.
  Older files are upgraded by the editor when opened; do not hand-edit format
  versions.

## Start from what already works

Before building from scratch, prefer the generators. Each appends to the
active document as undoable edits and leaves existing nodes alone.

- `libera_create_particle_sample`: complete CPU/GPU particle, Point Set,
  topology/ribbon, Fluid 2D and Fluid 3D samples, including their World Field,
  World Topology and Attribute graphs. Read the tool description for the
  current style list; `CpuFountain` is the simple starter.
  The `Reference*` styles (fire, smoke, sparks, explosion, hit impact, muzzle
  flash, magic circle, rain and snow, portal, trail, landing dust, water splash,
  aura, beam, toon flame, magic fire) use the Effect Graph only and
  show how modules from other tools are built from nodes. For a user coming
  from Niagara, VFX Graph, Unity's Particle System or Godot, read
  `moving-from-niagara.md`, `moving-from-vfx-graph.md`,
  `moving-from-shuriken.md` or `moving-from-godot.md` with `libera_docs_read`.
- `libera_create_game_effect`: simple building blocks, not a finished look; for that use a sample such as `HitMarkBasic` or `ReferenceExplosion` (hit impact,
  slash, fire, magic circle, explosion, rain, snow, lightning and others).
- `libera_create_effect_sample`: small render samples (color box, sprite,
  sprite animation, hitmark) driven by actual engine assets.
- `libera_graph_list_modules` and `libera_graph_insert_module`: standard group
  modules, such as **World CPU Particle** / **World GPU Particle** (a particle
  whose Emitter Matrix is an input of the module: wire **Owner Matrix** to it).
  Modules are linked instances; inserting one never changes the standard
  asset. For swirling CPU particle motion insert **Noise Force** in Update
  (Velocity in and out, before Integrate Motion): flowing curl noise with
  Strength, Frequency, Flow Speed, Octaves and Seed. The **Noise** node group
  (Gradient Noise, Fbm, Turbulence, Curl Noise) gives the same values as the
  GPU program's noise; Curl Noise has a typical length of about 0.5.
  To bounce particles without a Field (#167) add **Collide Plane**, **Collide
  Sphere** or **Collide Box** in CPU Update after Integrate Motion (Position and
  Velocity in and out; Radius, Bounce, Friction; Inside 1 keeps particles in a
  sphere or box); **Hit** (0/1) can kill (Life × (1 − Hit)), be counted, or fire
  Compare → Emit Event for Event Points. GPU programs use
  `collideShape("plane|sphere|box[ inside]:position|velocity|hit", p, v,
  float3(radius, bounce, friction), center, size)`, the same results.
  **Collide Scene Depth** (#175, CPU Update, wired like Collide Plane plus
  Thickness) bounces CPU particles off what the camera sees; the engine hands a
  small depth copy one or two frames late (sample `CpuCollideSparks`). GPU
  programs read the Scene Depth field with `collide(...)` instead.
  The everyday modules of other engines are standard modules too (#170):
  Spawn **Initialize Particle** (Life, Size, Color, Rotation, Inverse Mass),
  **Add Velocity** (cone), **Add Velocity from Point**, **Inherit Velocity**;
  Update **Size / Color / Alpha / Velocity / Rotation over Life**, **Rotation
  Rate**, **Size / Color by Speed**, **Limit Velocity**, **Point Attraction
  Force**, **Kill in Sphere / Box**; Emission **Spawn per Unit Distance** (add its
  Emitted Total into Spawn requests); Render Graph **Camera Offset**. Their
  settings are Group instance values: `libera_graph_describe_group` lists them
  in `settings` with ID and present value, `libera_graph_set_group_instance_value`
  sets one. Do not wire constants to them. A setting that is a pin too takes a
  wire when it must change; particle values (Position, Velocity, Life, Delta) are pins. The
  Reference* samples are built from them.

Read the result afterwards and explain what was added in terms of the concepts
above.

## Inspect before editing

Call `libera_graph_status` (document, breadcrumbs, problems, undo/redo state)
and `libera_graph_read` before changing anything. The answers are short: a
value that is null is left out, and a graph inside a node lists only its nodes
(`childGraphs: true` reads all of it, or enter the node). A tool whose
description ends in "Help: libera_tool_help." has more to say: call
`libera_tool_help` with its name before you use it for the first time. Use
`libera_graph_list_node_types` with `query` or `group` to find node types
(`summaryOnly: false` for ports and parameters), `libera_graph_describe_node_ports`
for the effective pins of an existing node, and `libera_graph_list_enums` for
enum values. `libera_graph_list_node_types` lists only the types usable in the
active graph (each node definition says where it is usable: Effect Graph,
Spawnable, CPU stage, CPU/GPU Render Graph, Custom Topology, ...); each row has
`usableHere` and `places`, and `usableHereOnly: false` lists every type.
`libera_graph_create_node` and plans refuse a type that is not usable here; open
the right graph instead. A node framed red in `libera_graph_status` problems is
not usable where it is: remove it or move it. Preserve unrelated nodes, connections, names, values and document
tabs. Use readable node names in explanations; UUIDs are tool identifiers.

For groups and runtime mapping use `libera_graph_describe_group`,
`libera_graph_describe_spawnable`, `libera_spawnable_runtime_capabilities` and
`libera_graph_describe_runtime_outputs` (a Matrix maps to four FloatX4 rows).

## Edit the graph

- Single edits: `libera_graph_create_node`, `libera_graph_set_parameter`,
  `libera_graph_connect_nodes`, `libera_graph_disconnect_nodes`,
  `libera_graph_move_node`, `libera_graph_rename_node`,
  `libera_graph_delete_node`.
- Group Input, Group Output, Spawn Input, Particle Input and Particle Output are
  one row each in `libera_graph_list_node_types`; `types` has the kind of each
  type. Create the kind you need, or let the first wire of
  `libera_graph_connect_nodes` give the type. `libera_graph_set_node_type`
  changes it later and returns the wires that did not fit (`lostWires`).
  `libera_graph_apply_plan` never changes a type.
- Unknown nodes (definition missing, e.g. a custom node not installed) open
  with an "Unknown node: <type>" band; parameters, wires and child graph are
  kept and saved unchanged, but export fails until none are left. Replace one
  with `libera_graph_replace_unknown_node` (ports matched by id or name; the
  wires that find no port are returned), or install the definition.
- Dependencies between effects: tags connect effects without wires, so ask
  `libera_dependencies` before renaming a tag, deleting or moving an effect.
  `query`: `depends_on` (default; a read lists the effects it gets data from),
  `depended_by`, `impact` (everything a delete/rename breaks), `checks`
  (DanglingRead, CategoryMismatch, SimilarName = warnings; Loop = info, since
  cross-effect reads see the previous frame), `vertices`. Keys are IDs:
  `effect:<assetId>`, `group:<id>`, `resource:<id>`,
  `channel:<particles|fields|fluids|game|points>:<tag>`. It covers the open effects'
  folders and the group library, unopened files included; `incomplete: true`
  means some file was unreadable, so an empty answer is not proof.
- Library animations (#227): a Sprite renderer (CPU Particle, GPU Particle,
  Direct Draw) holds a local animation or a link to a Sprite Animation library
  asset (`<id>.lfxsprite` in the Group library directory) plus a copy. Builds
  use the newest revision (the copy when the library is missing), so editing
  the asset changes every effect that links it; packages store each timeline
  once. `libera_library_assets` (`kind=sprite`): `list` (with referencers),
  `save` (nodeId, name: save and link), `link` (nodeId, id), `unlink` (keep the
  copy), `lock` / `unlock`. Use a library animation when several effects share
  one (flame flap, hit ring); a one-off stays local.
- Point Set libraries (#215): `libera_library_assets` `kind=points`. A library
  (`<id>.lfxpoints`) holds the source nodes before one or more Point Set
  Outputs (Procedural Model, Procedural Spline, Point File, Engine Mesh, Text with
  `points=curves`; + Weight / Sort). `save` refuses a Text as points and a Point
  File with values of its own: their points carry their own attributes. The sets
  are named `<Library>/<Output>`. `save` (nodeId =
  a Point Set Output: its upstream becomes the library, the output reads it via
  an External Points card with `source=library`), `link` (nodeId = External
  Points card, id, output, load `hard` = in the package, stored once / `soft` =
  one slot per library output; export writes `<Library>.<Output>.<engine>.lfxpts`
  or one `<Effect>.<engine>.lfxbundle` with the effect and its `.lfxpts` files,
  which the engine imports into its library folder and binds; the effect starts
  once its slots' libraries are loaded; any library with the same output name
  and point kind that stores every built-in column the effect reads can be
  bound instead; libraries hold no Point Attributes, so a swap changes only the
  points and their built-in columns), `unlink` (make local: the library's nodes
  replace the card), `list`, `lock` / `unlock`. Builds use the newest revision.
- Shared Point Sets (#201): External Points with `source` = `shared` reads the
  points every publisher gives under a registered shared name (asset-rooted,
  `SM_Chandelier_A/Candles`; a group lists several), relative to the effect,
  with the name's attributes and `Alive` as user columns. The attributes named
  `Normal`, `Velocity` (Float3), `Rotation` (Float4 quaternion) and `Radius`
  (Float) are converted from the game's axes and units, like the position; any
  other name arrives as sent. Read Normal with Read Point Attributes, the rest
  with Read Point Attribute. Export the effects that read the name again after a
  change. The card stores the
  registry id (`shared`) and the name it last saw (`sharedName`, which follows
  when `shared` is set by itself). The user manages the registry in Settings →
  Project → Shared Names and picks the name on the card; you manage the same
  registry with `libera_shared_point_names` (`list` / `set` / `remove`; `set`
  with new attributes on a group changes its names too and answers with every
  entry that changed; remove needs `confirm=true` while effects read the name). For the same effect at many
  places with few particles each (torches, candles, pickups), prefer ONE effect
  reading the places from a shared name over one effect per place: measured in
  Unreal (#256), 500 places cost about an empty scene as
  one effect, against several times more as 500 effects (each effect simulates
  on its own). Since #265, Unreal draws CPU sprite cards on the GPU sprite path
  of many effects of one template in one draw (any time dilation), so 500
  effects no longer cost 500 draws there; the simulation cost per effect stays. The registry and the
  render target slots are saved in the project's Project settings file (#216):
  a full path anywhere (team share, repository); everyone who points at the same
  file reads the same lists. Read or change it with
  `libera_project_settings_file` (`path` omitted reads; `""` = the local
  default, which nobody else sees). It also lists the project's packs of own GPU
  nodes (`nodePacks`: used or not, or the error); `nodePack` with `useNodePack`
  switches one on or off for the whole team. To write a pack, read the docs page
  `node-packs`: a formula first (every engine; `"cpu": "graph"` with a node
  definition also puts it on CPU particles), a shader function only for Godot and
  Unity. `Samples/NodePack.Studio` beside the editor is a project to copy.
  `gpu_describe` lists the operators in use under their full names
  (`studio.nodes.fx/Pulse`). The same file holds the project's material
  parameters (#300): `libera_material_parameters` (`list` / `append` / `retire`,
  at most 32, never renamed, moved or deleted); afterwards the shader files are
  written with `LiberaFxConverter parameters`. It also lists LIBERA FX's own
  (`libera.params/...`). To pass values, set `materialParameters` on the Render
  Output of a Sprite or Model Renderer to full names, comma-separated (at most
  10), and connect the Float4 pins `param_<Name>` / `libera_<Name>`; Metaball,
  Ribbon and Decal Renderers cannot pass any. An unregistered shared name is an
  `UnregisteredName` dependency warning and stops the compile. The game
  publishes with a Libera Point Source (Unreal `ULiberaPointSourceComponent`,
  Unity `LiberaFxPointSource`, Godot `LiberaPointSource`) on the owning object;
  a name read with no publisher for a second is logged once by the engine
  (dangling read). The sample `CpuSharedChandelier` (one effect, every
  chandelier's candles) registers `SM_Chandelier/Candles` when
  `libera_create_particle_sample` adds it.
- Missing assets (a local file that is gone, an engine path a connected engine
  does not have) keep their reference unchanged through open and save, show
  "Missing asset: <path>" in the Inspector and Problems, and export still
  writes them (the engine uses its fallback). `libera_missing_assets` lists
  them with every use (`show: "all"` for unverified/present too, `check: true`
  asks the connected engines now); `libera_missing_assets_reassign` replaces
  the path everywhere (child graphs, Spawnable Groups, group overrides) or on
  one node (`nodeId`, `scope`, `parameterId`), one undoable edit. Engine
  records that stored the old path (Unreal, Godot) follow; Unity's own
  reference changes only when the slot is picked in Unity.
  In the engines, an exported package's dependency table names each resource
  by that engine's asset; each engine warns about a hard dependency it cannot
  satisfy (asset missing and not overridden, or a resource with no asset for
  that engine: bind it and export for that engine again) without loading
  anything (#217).
- Every save records dependencies (custom nodes, groups, engine assets, tool and
  format versions); opening logs what is missing. File → Export Archive
  gathers project + groups + custom node definitions into one empty folder, with
  or without the undo history.
- For an additive batch, prefer `libera_graph_apply_plan`: it produces one
  undoable edit, and connection keys refer only to nodes declared in that plan.
  Give each new node its values in `parameters`, and set values of nodes that
  are there already with `changes` (`[{nodeId, parameters}]`), instead of many
  calls of `libera_graph_set_parameter`. One wrong value and nothing changes;
  the answer names every wrong one.
  Use `layout: "flow"` and omit x/y for nodes that may be placed
  automatically. Existing nodes never move.
- **Always divide a graph into blocks.** A person must be able to read what you
  build. From about 15 nodes on, give `libera_graph_apply_plan` its `blocks`:
  a `key`, a `title` and a `text` for each task of the graph ("Time", "Which
  drone", "Heart", "Colour now", "Fly to the goal"), and the `block` key of
  every node; omit x/y. LIBERA FX draws the comment frames, arranges them and
  carries values from block to block by Named Reroutes, so wire the nodes
  directly and do not make reroutes yourself. A plan of 40 nodes or more
  without blocks is refused.
  - One block, one task, about 3 to 15 nodes. Give the blocks in the order in
    which the effect shows them; they stand from top to bottom.
  - The text says in one or two short lines what the block does and why, in
    the user's language. Not a list of its nodes.
  - Name every node for its value ("Row size", "Time in the show"), not for its
    operation ("Multiply 3"). A value that another block uses goes there
    under this name.
  - Repeat a node that only reads (Particle Attributes, Emitter) in each block.
  - Build a large graph in one plan: connections reach only nodes of the
    same plan. The GPU particle graph has no Named Reroutes; use
    comments and short wires there.
- **Lay graphs out left to right.** Outputs are on the right, inputs on the
  left: put producers (Owner Matrix, Procedural Texture → Procedural Material,
  math, OnStart) to the left of the nodes they feed. To tidy existing nodes,
  call `libera_graph_preview_layout` with explicit `nodeIds`, inspect it, then
  `libera_graph_apply_layout` with its `previewId`. Topology Graphs flow top to
  bottom instead. Frame all, pan and zoom change the view, not positions; do
  not rearrange a wide graph just to fit one screen.
- Wires: `libera_graph_insert_reroute` / `libera_graph_remove_reroute` keep a
  long wire readable without changing behavior.
- Groups: `libera_graph_move_into_group` moves nodes into a child graph;
  inside a group, `libera_graph_expose_parameter` and
  `libera_graph_expose_curves` expose controls, and
  `libera_graph_configure_group_item` edits an exposed item. On an instance,
  `libera_graph_set_group_instance_value` /
  `libera_graph_reset_group_instance_value` override or restore a value without
  changing the shared group.
- Time: `libera_graph_set_curve` replaces F-Curve keys (seconds, slopes per
  second); `libera_graph_set_signal_keys` replaces timeline keys on a Signal
  entry. Runtime keys are relative to the owning scope's start.
  The node Time, and an F-Curve without a wire, give the seconds of the effect
  or Spawnable instance everywhere, also in a particle's Spawn and Update. For
  a curve over a particle's life wire Particle Age (seconds) or Normalize Age
  (0-1) into its Time.
- Parameter values are actual JSON values, not JSON serialized into a string.
  Take parameter IDs, types, enum options and defaults from node definitions.
- Preserve `sourcePortId` and `targetPortId`. A multi-output node's outputs are
  distinct pins; never approximate them by selecting a component.
- Random nodes need no seed wiring. In CPU Spawn/Update and CPU Render Graphs
  an unconnected Seed is the particle's own; a Sample Index left at 0 (Seed
  unconnected) becomes a stable number from the node id. Do not wire Particle
  Seed / Particle ID into Random nodes by habit. Type the same non-zero Sample
  Index on two nodes to share a value per particle (Spawn and Update); connect a
  constant Seed for one value for all particles.
- Insert visible conversion nodes when port types differ. Do not assume
  implicit conversions; existing polymorphic scalar broadcast is a specific
  exception.
- `libera_graph_enter` / `libera_graph_up` change the active editing level
  (groups, Spawnable Groups and layer containers). Re-read after navigation.
  Editing a Spawnable Group edits a template; it does not create an instance.
- Do not delete and reconstruct an existing graph to implement a small change.
  Inspect the result after each meaningful edit and stop on validation errors.

### Fields, topologies and Point Sets

- To make particles react to other effects: tag the source system, turn on
  its Write to World Field, add a collecting node in the World Field graph
  with a Field name, then read that name with a **World Field** node in the
  receiving particle's Spawn or Update. An effect played alone sees only itself
  unless **Exclude this effect** is turned off.
- To let a fluid carry particles: tag a Fluid 2D / 3D, turn on its Write to
  World Field, collect it with **Collect Libera Fluids** (`WorldFieldCollectFluids`)
  and add that Field's Force to the particles' Velocity. The engine reads the
  fluid back from the GPU 2 to 3 frames late; the editor preview shows no
  fluid flow in the Field, so verify it in a connected engine (sample
  `FieldFluidCarry`).
- Fluid grids belong to each playing fluid and are sized by its grid
  resolution (about 144 bytes per cell). Games prewarm packages that contain
  fluids during loading and reuse grids from a size-keyed pool; a fluid that
  would exceed the profile's `fluidMemoryMiB` does not start (dropped and
  counted, the rest of the effect runs). When asked about first-play hitches or
  fluid memory, point to "Preallocate fluid grids" in
  docs/site/engine-integration.md instead of lowering the resolution.
- To draw lines: each CPU/GPU Particle has a stage **Connect** after Update
  (Emission → Spawn → Update → Connect → Renderers) with any number of
  Topology and Constraint cards, run top to bottom.
  `libera_graph_particle_connect` lists, adds, moves and removes them;
  `libera_graph_enter` with a `cardId` opens one. In a Topology card create ordinary nodes (`TopologySource`, rules
  such as `TopologyTrail` / `TopologyChain` / `TopologySpatial` /
  `TopologySurfaceEdges` / `TopologyCustom`, and `TopologyOutput`) and wire them through their
  `points` ports, top to bottom. The Topology Output's `name` is the ◆ name;
  pick it on a CPU/GPU Ribbon Renderer card or a Direct Ribbon Renderer card.
- For a net on a shape take `TopologySurfaceEdges`, not `TopologySpatial`: it joins the
  points along the edges of the Point Set named in `pointSet` (empty when the Source is
  that Point Set). The shapes `EvenSphere` / `EvenHemisphere` (only U segments) have
  evenly spread points. With particles, spawn one per point (Point Set Count) and put
  Particle ID into the Index of Point Set Sample.
- Trails (#149): `TopologyTrail.maxLength` and `RibbonPointHistory.maxLength`
  (scene units, 0 off) cap a trail's length alongside its age and point count
  (first limit wins, tail cut smoothly); `RibbonPointHistory.minDistance`
  stores a point only every that distance. Ribbon card `uvMode` 4 = Tile
  (World): `repeatLength` tiles counted from where the trail started, so the
  texture stays in the world. In a ribbon Render Graph, Render Particle
  `normalizedAge` runs 0 at the newest point to 1 at the tail: multiply
  Size/Color by 1 - it to taper. Samples `CpuGlowTrails`, `ReferenceTrail`.
- Rings (#186): Ribbon card `loop` (bool, default false; CPU, GPU and Direct
  Ribbon Renderers) joins each strip's last point to its first: one more
  segment, width/colour/facing continuous across the join, U over the whole
  loop (Stretch 0..1 once round, Tile per loop length). Strips of 2 points or
  fewer stay open; Filter / Break longer than cuts stay open. Use it for a
  Chain round a circle or a Point List ring; not for trails. Sample
  `CpuRibbonFaceCamera`.
  `libera_graph_particle_capabilities` lists the current node kinds.
- Point Set outlines without particles (#183): in the Attribute graph put
  **Sort Points** (`PointSetSort`: `sortBy` keep|axis|angle|distance|attribute,
  `axis`, `center`, `attribute`/`lane`, `descending`, `strips`
  one|parts|attribute with `parts` or `stripAttribute`/`stripLane`/`stripStep`)
  before the Point Set Output; in World Topology wire `TopologySource` (the set
  name) → `TopologyPointOrder` (`closed` makes every strip a ring) →
  `TopologyOutput`; draw the ◆ name with Direct Ribbon Renderers, placed and
  turned by each Direct Draw's `drawMatrix`. No particle system is needed; the
  topology is built once. Procedural Disk/Ring points run row by row from +X
  towards +Z (UV0.y = the row), splines along the curve. Point Order is for
  Point Set sources only; Sort Points not on curves or GPU sources. An effect
  whose root holds only Direct Draws has no end of its own: it plays until
  stopped, with `AutoDestroyWhenIdle` on or off. Sample
  `DirectPointSetRings`.
- Trail / Chain *drafts* and the topology "DAG" from early previews cannot
  compile, and the tools that write them are legacy. Use
  `libera_graph_inspect_particle_topology` only to find drafts; remove a draft
  with `libera_graph_delete_topology_draft` and rebuild the line in the
  Topology Graph. Do not create new drafts.
- To emit from a shape: add a Point Set in the Attribute graph with a **Point
  Set Output** name, then read it with **Point Set Sample** in a particle's
  Spawn stage. A Point Set can also feed a World Field (tag its output) or a
  Topology Source. Engine and skeletal mesh Point Sets need a connected engine
  that supplies the mesh; procedural ones work anywhere.
- Part of a shape: **Point Set Weight** (`PointSetWeight`) `attribute` =
  a channel (with `lane`, `low`, `high`), `Bones` (Skeletal Mesh, `bones` =
  `"Hand_L*, Spine"`) or `Sections` (material slots of an Engine/Skeletal
  Mesh or Procedural Model, `sections` = `"Visor, Body*, #1"`). A weighted set
  counts and indexes only its selected part.
- One particle per point / morph (#101): **Point Set Count**
  (`PointSetCount`, Emission graph, `pointSet`, `domain` vertex|surface) into
  the Initial Burst value; in Spawn, Particle ID → Point Set Sample `index`
  (`domain` vertex). For a second set of another size use `indexMode` = fit
  and `fitTo` = the first set (also wrap | clamp), Read Position → Particle
  Stage Output `target`, and Arrive in Update. GPU: `pointSetCount("Set:points")`
  and `floor(particleId * countB / countA)` by hand. Read Point Attributes has
  BoneIndices / BoneWeights (Skeletal Mesh; GPU `pointSetRead("BoneIndices", l)`).
- Particles as points: **Particle Points** (`PointSetParticles`, `system` = a CPU
  or GPU particle system's name) and **Topology Points** (`PointSetTopology`,
  `topology` = a ◆ name, CPU or GPU particles) in the Attribute graph. Readers
  see the previous frame. A GPU source is written on the GPU: GPU readers read it
  directly, CPU readers (CPU particles, Point Set Count, tags, topologies from it)
  get a readback 2-3 frames late; at most 65536 points; no Point Set Weight or
  Point Attributes on a GPU source; source and readers in the same scope.
- Spray of water (#399): `libera_add_spray` with the node id of a Fluid 3D with
  water (outside Spawnable Groups) adds Event Points (`events` = spray) and a GPU
  Particle whose drops end in the water by the module **End in Water**. Change
  Amount and From speed on the Event Points; sample `Fluid3DSpray`.
- Events as points (#152): **Event Points** (`PointSetEvents`, `system` = a CPU
  particle system's name, `events` death|emitted|all) holds the particles that
  died (Life ran out or set to 0) or passed an **Emit Event** node
  (`CpuParticleEmitEvent`, Signal in Spawn/Update) in the previous frame, as
  Particle Points vertices; at most 4096 a system a frame (the rest dropped and
  counted). K particles per event: in the reader's Emission graph, Point Set
  Count `domain` = `events` (cumulative) × K added into the Requested total; in
  Spawn, Point Set Sample `domain` vertex with Index = Floor(**Spawn Index**
  (`CpuParticleSpawnIndex`) ÷ K). Samples:
  `CpuPointSetFireworks` (a round burst whose sparks have Goals on a Point Set outline, so it turns into a star),
  `CpuCollideRain`. GPU sources (#175): `system` may name a GPU program;
  deaths record by themselves, Emit Event is the GPU op `emitEvent(condition)`
  (> 0.5 records the particle as at the step's start); GPU readers see the
  previous frame, CPU readers get a 2-3 frame late readback that can skip a
  frame; for a CPU reader Point Set Count `events` is rejected on a GPU source
  (use `points`); in a GPU reader's Emission, `events` × K (whole, 1-1024)
  into the Requested total spawns K children per event on the GPU with no
  readback (#212, sample `GpuFireworks`; GPU Spawn input `spawnIndex`; not
  with Constraints; children first, capped at the capacity);
  at most the capacity (≤ 65536) points, Emit Events before deaths. Spawn from
  GPU hits: `let fired = emitEvent(collideShape("plane:hit", ...));
  @Lifetime = @Lifetime * (1 - hit);` (sample
  `GpuCollideDebris` fires events for its hard hits and keeps the particles).
- Texture colour per point (#102): inside a Point Attributes graph,
  **Point Texture** (`PointSetTexture`; a Procedural Texture wired into its
  `proceduralTexture` pin, or an engine texture identity in `texture`, not
  both; `uvSet` uv0|uv1, `address` wrap|clamp) outputs the linear colour at
  the point's UV, read once when the set is built; wire it into Color. An
  engine texture reads (0,0,0,0) until the engine sends it. It is a
  simulation input, never a renderer texture (renderers take textures only
  through materials). Logo-to-logo colour morph: `CpuLogoMorph`
  (Point Texture → Point Set Weight on Color alpha; Spawn reads
  Color from logo A and Target / Target Color from logo B; Arrive's Color).
  Endless shape after shape: `CpuDroneShowBreak` (Life 1e9; in Update one Lerp per
  shape moves the goal, Spring → Target flies there; the last shape is the first).
  One after the other: the module **One by One** (Time and Number in, Delay and
  Duration as settings, Amount 0-1 out, then Ease and Lerp), sample `CpuOneByOne`;
  letters that stand up in turn, drift away as dust and come back, from one number: `CpuTextReveal`.
  Avoid, break, fall: the same sample (World Field push added to the Spring;
  attribute `Broken for` = seconds since the hit; broken = gravity + Collide Plane, no Spring).
- Hit marks (#354): start from `HitMarkBasic`, `HitMarkFire` (torn flames, black
  smoke) or `HitMarkCritical` (broken ring, long cross). Keep their clock: core
  and light at 0 s, largest at 0.05 s, empty middle at 0.1 s, body gone at 0.2 s,
  one afterglow until 0.5 s. Change the colours in Color over Life; the fire's are
  in the Color Ramp of its material. Look at them with `libera_preview_pictures`.
- A flame of darkness that burns in one place (#357; not a natural fire): start from `DarkFlame` (soft) or
  `ToonFlame` (flat colours). One Procedural Texture draws the flame, a second,
  simpler one the small flames. Change the Color Ramp first: the shape stays.
  `DarkFlame` has its small flames in two layers with the same settings (behind and
  in front of the large flame): change both in the same way.
- A stream of fire (#357): start from `FireBreath`. It points along +Z and burns
  until the game calls Finish. The flames share one baked noise; each particle
  reads its own part and its age eats it (`Eaten by age`), so nothing fades.
- A lightning strike (#357): start from `LightningStrike` (realistic),
  `LightningStrikeToon` (painted, violet with a soft light) or `LightningStrikeInk`
  (the same painted strike, light blue with a dark line). A painted one keeps one of
  four drawn shapes (`Bolt lines`, a Distance to Lines) and blinks in it: `Time sheet`
  says which drawing is on in each 24th of a second (0 dark, 5 and later vanishing).
  Its input `Flicker` is on at first: let players who cannot take flashes turn it off.
- To emit from a model or a scan in a file (#115): add a **Point File** node
  (`PointSetFile`) to the Attribute Graph, wire it to a Point Set Output and
  call `libera_point_file` (nodeId, file, up, front, metresPerUnit). OBJ and PLY
  do not say their axes or unit: ask the user. glTF (.glb, .gltf) and binary FBX do: leave them out. Check `sizeInMetres` in the
  answer (a person of 180 m means centimetres). The points stay in the project;
  after the file changed call the tool with the nodeId only. Change its settings
  with the tool too. Sample CpuPointFile: one particle for each point.
  For one particle on each point of a model pass `pointsFrom` "surface" and `count`: evenly spread
  points in place of the vertices (points only; to emit anywhere on the faces keep the vertices and pick Surface).
  `values` in the answer lists the other numbers of the file (intensity, flow): pass
  those you want as `values` ("intensity", or "Glow=intensity" for another name)
  and read them with Read Point Attribute (`PointSetReadAttribute`).
- Words of particles (#116): a **Text** node (`PointSetText`) as the Point Set's
  source in the Attribute Graph; start from `CpuTextBurst`. Set `text`, `font`
  (a family name, a font file, "" = the editor's Inter), `secondFont` (for the
  letters that the first one lacks) and `weight` like any parameter: the card
  takes the letters from the font at once, and never needs it again. `points`
  outline|fill|both, `spacing` in metres (at most 65,536 points), `size`,
  `letterSpacing`, `lineSpacing`, `align`. `points` = curves gives the outlines as
  closed curves, several in one set and without attributes: connect Particle ID to
  `curve` of Sample Curve or Follow Curve. Read Point Attribute gives `Letter`,
  `Line`, `Outline`, `Along` (Float), `LetterPlace` (Float2), `LetterCenter`
  (Float3): Letter × 0.2 s as a delay = letter by letter; Position −
  LetterCenter = out of the letter. Do not claim that a font may be used: say
  that the user checks its licence.
- A model that moves by itself (#351: a flag, a breaking box): add a
  **Vertex Animation** node, wire it to the Model input of a CPU Model Renderer or a
  Direct Draw and call `libera_vertex_animation` (nodeId, file). It reads an animated
  .glb (parts, bones, morph targets) and plays by itself; `start: random` gives each particle its own
  beat. To drive it, wire 0..1 to `animation` on the Render Output of that renderer.
  Colour it with a Procedural Material. Sample CpuButterflies.
- To emit along a curve: use a **Procedural Spline** as the Point Set's source
  (`knots` is a JSON list of `{"position":[x,y,z]}`, Catmull-Rom by default;
  `closed` loops it). Surface sampling spreads particles evenly by length;
  reading the location gives the point (Position), its direction (Tangent),
  a non-twisting Normal, UV0.x = how far along the whole curve, and (advanced)
  Binormal and Scale. Point Set Sample's `domain` also takes `curve` (Index =
  global u 0..1), `sweep` (u = effect time / `duration` seconds) and `uniform`
  (one step's spawns spread evenly). **Sample Curve** (`PointSetCurveSample`)
  reads any `u` and outputs the frame and a Curve Matrix; **Follow Curve**
  (`PointSetCurveFollow`, a signal node for the Update chain) sets the position
  from u = start + speed × age, circling at `radius` / `angularSpeed` (deg/s),
  `end` = loop | clamp | kill; do not also wire Position into Attributes
  Output. GPU DSL: `pointSetSample("Set:curve", u)`,
  `pointSetSample("Set:sweep:2", 0)`, `pointSetSample("Set:uniform", 0)` (a second
  input is the number of the curve in a set of several),
  `pointSetRead("Binormal" | "Scale", location)`.
- **Engine Spline** (`PointSetEngineSpline`, params `slot`, `count` = most
  splines 1..16) reads game splines by slot; extra splines are named
  `Name#1`, `Name#2` …; empty until the game sends them (UE Spline Component,
  Unity Spline Container, Godot Path3D). **External Points**
  (`PointSetExternalPoints`, param `slot`) is a point list the game sends
  (no triangles: pick `vertex`). Neither has a preview in the editor.
- To send particles to a goal or back home (CPU particles): in Spawn, wire any
  Float3 (Owner Matrix position, Transform, Game I/O, a Point Set read) into
  the advanced **Target** / **Target Color** pins of Particle Stage Output.
  **Home** is recorded from the Spawn Position automatically when something
  reads it. In Update, **Spring** (`CpuParticleSpring`; `goal` Target|Home,
  `stiffness`, `dampingRatio` 1 = no overshoot) outputs an Acceleration to add
  to the other forces (World Field, Local Field) or a ready Velocity;
  **Arrive** (`CpuParticleArrive`; `arrivalTime`, `ease` = EasingType,
  `timeMode` Age|NormalizedAge) outputs the Position that lands exactly at
  the arrival time, a Progress (0..1), and a Color = lerp(Source Color,
  Target Color, saturate(Progress)) per channel (advanced `startColor` /
  `targetColor` inputs override the stored ones). **Source Color** is recorded
  from the Spawn Color automatically when something reads it (white when Spawn
  writes no Color). Writing Arrive's Position overrides forces. Read the stored
  values with Particle Stage Input's Target / Target Color / Home / Source
  Color pins. GPU: declare `SourceColor` (Float4) next to `TargetColor`; the
  `arriveColor(@SourceColor, @TargetColor, @Age, time, ease)` op gives the
  colour. Attraction alone needs no goal: use a World Field Attractor.
  Moving Home (#197): Update may write Particle Stage Output's Home (GPU:
  `@Home += ...` in the Update kernel); Spring reads the new value next frame.
  Move Home only by the flow (e.g. the same Curl Noise drift the particle
  follows), not by Fields, and Spring toward it: scattered particles rejoin
  the path they would have followed (sample `CpuDriftHome`).
- Ropes, chains and cloth (CPU particles): put a **Constraint Solver**
  (`CpuParticleConstraintSolver`, one per card) into a Constraint card of the
  particle's Connect: `libera_graph_particle_connect` action `add`, kind
  `constraint` (it brings its solver and takes the nearest ◆ above), or
  `libera_graph_enter` with nodeId `"constraint"` for the first one. Any number
  of Constraints; each runs once a step in its place for all particles, and a
  lower one wins. To keep every particle out of a floor, give all of them the
  same shapes: a lower Constraint without the floor can push a particle through
  it. Nothing is wired to a Constraint from Update, and its graph
  holds no math. It builds no links: `stretchTopology` names a ◆
  of a Topology card ABOVE it in the same Connect (Source → Chain /
  Custom Topology (Link To) / Spatial … → Topology Output; Merge combines
  rules; Trail and Radial are refused) and every pair it joins is a link;
  optional `bendTopology` names a second, softer one (`bendCompliance`). The
  Topologies above a Constraint join the particles at the places where the step
  began (or where the Constraint above left them); ribbons draw every ◆ at the
  final places, so drawing needs no second Topology below. Problems `NoTopology`
  and `Below` have a way out: action `repair`. Also `iterations` 1–32,
  `substeps` 1–8, `compliance` (0 = rigid), `damping` 0–1, `breakStretch`
  (0 = never, else > 1). **Constraint Shape** nodes
  (`CpuParticleConstraintShape`, `shape` plane/sphere/box, at most 8) go above
  it, connected from card to card down to the solver (`shapes` pin). They hold linked particles inside the iterations; the solver's
  `collideRadius` and `collideFriction` count for all of them (Point Sets:
  `PointSetConstraintShape` in the Constrain Points chain). Rest lengths are captured the first step a link is
  used, so lay the particles out in Spawn (Burst = count, Rate 0). Pin with the
  advanced **InvMass** pin of Particle Stage Output (default 1, 0 = pinned;
  e.g. `min(k, 1)` with k = Particle ID − 1); a pinned particle still runs
  Update, so multiply forces by Particle Stage Input's InvMass. The advanced
  **RestScale** pin beside it (default 1, negative = 0) scales the rest length of
  the particle's links (the mean of both ends). Particle Stage
  Input's **Tension** reads the stretch of a particle's links. Samples:
  `CpuConstraintRope`, `CpuConstraintCloth`, `CpuConstraintClothOnBall` (shapes). GPU particles use a Constraints
  section on the program instead, with links from a ◆ topology the same way.
- Constraints without particles: put **Constrain Points** (`PointSetConstrain`)
  between a Point Set's source and its Point Set Output in the Attribute graph
  (`stretchTopology`/`bendTopology` name ◆ topologies whose Source is that Point
  Set, e.g. closed Point Order; `gravity` vector3 plus the solver settings;
  `field` names a ◇ Field whose Force times `fieldStrength` is added to gravity). The
  Constraint then owns the points and publishes the constrained set under the
  set's name. Point Attributes Float columns `InvMass` (0 pins), `RestScale`
  and `Tension` (written) are used when declared. Not for splines, Skeletal
  Meshes or Topology Points. Sample: `DirectRubberBand`. On shared points every
  publisher is one chain in the order of its points and takes it away when it
  goes; register `InvMass` as an attribute of the shared name to pin the hook.
  Sample: `DirectSharedChains` (one effect, every chandelier's chain, World Field
  wind).
- Where links broke: **Event Points** (`PointSetEvents`) with `events` =
  `broken`, `system` = a CPU particle system with a Constraint Solver or a
  constrained Point Set, `breakStretch` above 1. One point a link, one frame
  later: Position the middle, Normal the direction, UV0 (stretch, random),
  UV1.x rest length, Float attributes `PointA` / `PointB` its two ends.
- A CPU ribbon over the Stretch or Bend topology of such a Constraint tears at
  the broken links by itself; there is no setting. GPU ribbons do not yet.
- The Attribute graph is shown as a top-to-bottom card flow (like World Field
  and World Topology); node positions do not matter, wires do. Its chain is
  Source → optional **Point Attributes** and **Point Set Weight** (one each,
  any order) → **Point Set Output**.
- **Point Attributes** (`PointSetAttributes`) owns a value graph run once per
  point when the set is built; enter it with `libera_graph_enter`. Inside,
  **Point Set Point** (`PointSetPoint`: position, normal, color, u, v, index,
  count, fraction) and **Point Noise** (`PointSetNoise`: `frequency`,
  `octaves` 1..8, `seed`; value 0..1) feed the Render Output's `color`. It
  replaces each point's Color; a Point Set Weight reads the new colours. The
  viewer shows them. Sample: `CpuPointAttributes`.
- **User attribute columns** (#107): set the Render Output's `pointAttributes`
  text (`"Glow:Float, Drift:Float3"`, types Float..Float4, max 16, not a
  built-in name); each adds a pin `attr_<Name>` to wire per point. Read on CPU
  particles with **Read Point Attribute** (`PointSetReadAttribute`: input
  `location`, params `attribute` = the name, `type` = Float..Float4, output
  `value`); on GPU with `pointSetRead("Glow:Float", location)`. Names are
  shared across the scope's sets (same type everywhere); a set that does not
  declare one reads 0.

### Undo, Redo and history

Edits use the editor's history. `libera_graph_undo` and `libera_graph_redo`
step through it, including edits made at another graph level. History can
branch after an edit at an older state; keep branches and bookmarks. Before
undoing, check `libera_graph_status` and the latest edit: never undo an
intervening user edit blindly. Do not rewrite history JSON.

### Explain and navigate

In editor chat, "Explain selected nodes" prepares a draft for up to 32 selected
nodes; it does not send anything until the user presses Send and permits project
sharing. Separate graph facts from inferred author intent.

Reference known nodes as `[readable name](liberafx-node:UUID)` in assistant text.
A single UUID refers to the current editing level. For an absolute path, use
`[name](liberafx-node:/GROUP-UUID/NODE-UUID)`; `/NODE-UUID` refers to a root node.
The editor turns resolved references into navigation buttons. They keep the
originating document and group-instance path, never resolve by name, and
select/frame the target without editing history. Following a reference keeps
the conversation but discards old tool results, revokes old tool permissions
and refreshes the graph context before the next shared message.

## Drawing: renderers, Render Graphs and materials

- **Every renderer has a Render Graph** that decides position, facing, size
  and color per particle (context nodes Render View, Render Particle, Render
  Particle Custom, Render Context, and one Render Output). A new sprite starts
  with `Facing (Camera) → Roll Axes (particle Rotation)`; a new model with
  `Orient Axes (Draw Matrix × particle Orientation)`. There is no fallback without one.
  Render Graphs accept value nodes only: no Signals, Game I/O, lifecycle or
  simulation nodes, because drawing never changes simulation state.
- **Rotation / Orientation** (#127): particles set Rotation (roll, radians) and
  Orientation (quaternion x, y, z, w; identity default) in their stages (GPU:
  Rotation is built in, Orientation is a declared Float4 attribute named
  `Orientation`). Render Particle outputs both. **Facing** (mode Camera /
  Velocity / Axis) gives sprite Right/Up, **Roll Axes** rolls them, **Orient
  Axes** gives model X/Y/Z axes from a matrix and a quaternion.
- **Ribbon Render Graph**: Direct Draw Ribbon cards and CPU particle Ribbon
  renderers evaluate it per point (outputs Position, Width = `size`.x, Color,
  Normal; a nonzero Normal twists the ribbon). GPU particle ribbons evaluate a
  non-default graph on the GPU per strip point (GPU-usable nodes; Tangent ok; no
  ID, Seed or Render Particle Custom).
- **Custom attributes** are named and typed. A CPU Particle holds its list in the
  parameter `attributes`, a JSON text: `[{"name":"Heat","type":"Float"}]` (types Float,
  FloatX2, FloatX3, FloatX4, Color, Bool). Set it on the particle: every card in it follows.
  The pins of Particle Stage Input / Output and Read Particle By ID are `attribute:<name>`. The cards
  `CpuParticleReadAttribute` and `CpuParticleSetAttribute` and **Render Particle Custom** (CPU
  and GPU) take `attribute` = the name and `type`; the Value pin has that type (in a Render
  Graph Bool = 1 or 0, no Int or UInt). Numbers are refused.
- **Orientation presets / Ribbon Facing** (#128): `libera_render_graph_orientation
  {nodeId}` lists what drives a renderer's orientation pins (wired nodes, the
  Render Particle / View / Context values they read, the ribbon fallback) and its
  presets; `libera_render_graph_preset {nodeId, preset, target?}` rewires only those
  pins with ordinary nodes (one undo step). Presets: sprite `cameraBillboard`,
  `particleFacing`, `stretchBySpeed` (also rewires Size: longer when fast,
  1 + speed x 0.05; raise that factor for slow sparks),
  `targetLookAt`; model `drawMatrixOrientation`, `targetLookAt`;
  CPU ribbon `faceCamera`, `faceTarget`, `alongGround`, `drawFacing`. **Ribbon
  Facing** (ribbon graphs only) keeps the strip Tangent (Render Particle
  `tangent`, ribbon graphs only) and turns the Normal toward the camera, a target
  or a fixed axis, plus Twist; **Facing** has a Target mode. A connected Normal
  always wins over the Ribbon renderer's Camera facing / Fixed up. Sample:
  `CpuRibbonFaceCamera` (three ribbons on one topology, one preset each).
- **Render View**: each package scope (effect root, each Spawnable Group) names
  the view it draws into (default Game). Read/set it with `libera_render_view` /
  `libera_render_view_set`. A scope draws only into cameras that draw its view:
  an untagged camera draws Game; a camera tagged with view names (Unreal
  Libera Render Views component, Unity LiberaFxRenderViews, Godot group
  `libera_view_<Name>`) or mapped with SetCameraView draws those.
  Any name works; the Inspector offers the names the project already uses.
  The simulation runs once; view-dependent Render Graph inputs, facing and
  Camera bounds evaluate for the view's camera. A view no camera draws is logged.
- **Preview range** (#178, effect root only): `libera_preview_range` reads it;
  `mode: "auto"` (default) plays until the effect ends, then starts over. The
  editor measures the length on the native runtime (root finished, with
  AutoDestroyWhenIdle forced on: that flag only decides engine destruction). GPU
  particles end at last spawn + the longest constant-bounded Lifetime. Endless
  (`endless: true`, no wrap, `length.reason` says why): no end within 60 s
  (continuous emitter, root Draw, Signal wait), GPU fluids, GPU particles at a
  rate or with an unbounded Lifetime. `mode: "custom"` with `start`/`end` seconds saves the range in
  the .lfxproj (undoable) so everyone who opens the file gets it. Prefer Auto;
  set a custom range only when the user asks for one or for GPU/endless effects.
  The range is preview only: it never changes the runtime lifetime.
- **Preview motion** (#179, effect root only): `libera_preview_motion` reads and
  sets how the engine previews move the effect's owner (it reaches the effect
  only through its Owner Matrix). `kind`: `stationary` (default), `circle` /
  `sphere` (`radius` m, `speed` rad/s), `drag` (the user drags on the motion
  pad; `release` `stay`/`return`; `dragX`/`dragY`/`dragZ` move the owner now,
  live, not saved), `path` (`points` [[x,y,z],...] m, Catmull-Rom,
  `pathSpeed` m/s, `pathEnd` `loop` closes the path / `pingPong`, `pathOrient`
  faces along the path), `scatter` (`scatterCount` 1-64 copies of the same
  effect at random places inside ±`scatterSize` [x,y,z] m, `scatterYaw` random
  turn around Y, `scatterSeed`; re-drawn every loop; each copy is its own
  instance, and all instances step together in the engine's shared effect world,
  so they write to and read from World Fields together like game instances),
  `graph` (#187, the Motion graph; `scatterCount` copies). `graph` makes the
  graph when there is none and returns `graphNodeId`: enter that node and edit
  it with the ordinary node tools. **Preview Copy** gives `index`, `count`,
  `loop`, `seed`; Time is the timeline; wire a matrix into Render Output's
  `matrix`. Random nodes without a wired Seed draw per copy and loop. Only pure
  value nodes (no Signals, Previous Value, Loop Clock, Game I/O). `asGraph` true
  turns circle / sphere / scatter into the graph. `problem` says why a graph
  cannot run. Use
  it to check Spawn per Unit Distance, Inherit Velocity, trails, many copies at
  once and field interaction between copies (overlapping wind adds up). Saved in the
  .lfxproj (undoable), never in a package; the result has `offset` and the
  `instances` owner matrices (row-major, column vectors, effect space).
- **Preview pictures** (#354): `libera_preview_pictures` lets you see a short
  effect. A connected engine plays the previewed effect in a world of its own
  (grey background, `seed`, `camera` and `target` in metres, FOV 45°) and returns
  one sheet of pictures at `times` (seconds, whole steps of 1/60 s, up to 16, up
  to 30 s; `size` 64-512). Look at it after every change of a hit, a flash or an
  explosion; `compare: true` puts the pictures of the call before above the new
  ones. `ended` tells which pictures are after the end. Grey shows black smoke,
  which a dark background hides. Not every engine can do it: the call says so.
- **Pictures of a fluid or a texture** (#400, #425): `libera_write_pictures` (`nodeId`
  of a Fluid 2D, a Fluid 3D or a Procedural Texture) writes one PNG sheet or one PNG
  per frame, with transparency, so that a light sprite can take its place. A
  connected engine draws a fluid alone: `start` skips the time in which the box
  fills, `loop` is only for a fluid that keeps going, and the sprite is
  `widthMetres` x `heightMetres` large. The editor draws a texture itself; frame k of
  n shows `start` + k x `seconds` / n. Multiply the sprite's color by the returned
  `brightness`. Hand-drawn timing: take the returned `spriteData`, set the order and
  `durationFrames` of its frames, use the cell `Dark` for a frame that shows nothing,
  and put it into the Sprite renderer. `folder` (a full path) is required each time: ask
  the user where the pictures belong. Nothing is imported: the user imports the PNG and
  names the texture. The other settings stay with the card: `nodeId`, `folder` and
  `replace` write a changed card again.
- **Fixed Step** (#147, effect root only, off by default): `libera_fixed_step`
  reads it, or sets `rate` 0 / 30 / 60 / 120 Hz and `maxSteps` 1-16 (default 4),
  undoable. On: the whole simulation (CPU particles, topologies, constraints, World
  Field, effect graph, Signals, timeline, spawns; in the engines also GPU particles
  and fluids, once per step) runs whole steps of 1/rate s of effect time, so it
  looks the same at any frame rate; a frame needing more than maxSteps drops the
  rest of its time. Drawing is interpolated between the last two steps (#250:
  smooth at any display rate, one step of delay; the game can turn it off per
  effect to draw the last step). #283: an effect attached to a moving owner (Draw
  Matrix = Owner Matrix, or Owner Matrix in a Matrix Multiply / Transform Parent)
  is drawn at the owner's present pose every frame; particles emitted at the owner
  in world space are placed once per step, so for a fast owner draw them in the
  owner's space or raise the rate. The timeline's **Game FPS** previews the effect
  at a game frame rate (e.g. 30). Suggest it for effects that must match across
  frame rates (gameplay-visible, cutscenes). See time-and-determinism.md#fixed-step.
- **Game Tags** (#289, effect root only): `libera_game_tags` reads them; `tags`
  (comma or new-line separated free text, up to 64, each 1-255 bytes) sets them as
  one undo step; an empty string clears them. Game tags are the team's game rules
  (the game hides, freezes, stops or finds effects by them at run time); they are
  never effect tags and never take part in Fields. Do not invent a tag list: ask the
  user for the team's names. See game-tags.md.
- **Use Seed** (#416, effect root only): `libera_seed` reads or sets where the
  random numbers of a play come from (undoable). `from=fixed` with `seed`
  (0-4294967295; the default, 0): every play looks the same; use it for cutscenes
  and hand-tuned looks, and try other numbers for other looks. `from=shared`: the
  next seed of the running game; use it for gameplay effects that should vary (hits,
  explosions): a replay repeats them. `from=trulyRandom`: menus and decoration only,
  a replay does not repeat it. Spawned instances get seeds of their own made from the
  play's. A placed effect's Override Seed wins. See time-and-determinism.md#seeds.
  A CPU or GPU Particle has its own choice: node parameter `seedFrom`, 0 follows the
  effect (default), 1 always the same (only its `seed` counts), 2 truly random at every
  play. Its Emission follows it. Systems with the same `seed` and `seedFrom` draw the
  same numbers; the editor gives a new system a free `seed`. With 2, whatever reads
  the system's particles or Signals varies too. A Random node's
  **Node Seed** (0-65535, `nodeSeed`) gives that node its own sequence; there is
  no per-node "ignore instance seed". See gpu-particles.md#random.
- **Spread births when moving** (#437, node parameter `spreadBirths` of a CPU or GPU
  Particle, on by default): the births of an Emitter Rate are spread along the way that
  the Emitter Matrix took in the step, so a fast blade or projectile leaves an even
  trail. Bursts stay together. Turn it off when a graph makes the Emitter Matrix jump by
  itself (a curve that starts over); a jump that the game reports is never spread.
- **When life ends** (#465, node parameter `whenLifeEnds` of a CPU or GPU Particle): 0 disappear
  (default), 1 stay until the effect ends. For something that opens and then stands, use 1 with
  the Lifetime of the opening, never a Lifetime of 1e6 s. The Age stops at `ageStopsAt` (0 to 1,
  default 1) x Lifetime, so drive a movement that never ends by Time, not by Age. Finish, a Life
  Time or the end of the Spawnable instance plays the rest of the life; Stop removes at once. See
  cpu-particles.md#stay.
- Play runs a **start step** (time 0, delta 0) in every engine: a burst at time
  0 is born at Play on CPU and GPU and has not moved yet; frame N after Play
  shows N frame deltas of motion (Unreal, Unity and Godot alike, #224). When a
  user sees a burst "one frame late" or "already moved" in one engine, that is
  a bug. See time-and-determinism.md#start-step.
- CPU and GPU particles draw through **renderer cards** in their Flow (sprite,
  model, metaball, ribbon, decal on CPU and GPU, light on CPU; the available cards come from the node definitions). Use
  **Direct Draw** to draw without particles (sprite, model, metaball, ribbon, decal or light card). A
  **Decal** card (CPU / GPU Decal Renderer, Direct Decal Renderer) projects a box per particle
  along its −Y Axis onto the scene (Render Graph: position, xAxis, yAxis, zAxis, size in
  metres width/depth/length, color whose alpha fades it); setting `maxAngle` (0, 180]; its
  Material pin takes an Engine Material only, and it draws into the Framebuffer only. A GPU Decal
  Renderer's boxes are read back to the CPU, so its decals follow the particles a few frames late
  (sample GpuDecalLights). Godot's Mobile and Compatibility renderers draw at most 8 decals on one
  mesh: split a large floor. A decal whose Render Graph reads the camera follows one camera, also when
  several draw it: `libera_graph_status` lists that under `notes` (not a problem). A
  **Light** card (CPU Light Renderer, Direct Light Renderer) lets each particle light the scene
  (Render Graph: position, color with alpha, brightness 1 = white at one metre, radius in metres;
  settings `lightType` fake|engine and `maxLights`): no material, no shadows, the light goes
  through walls; it works only in Godot so far (sample CpuTrailLights). A
  Direct Draw has no lifetime: it lasts as long as its scope and never keeps
  the effect from ending (use a Spawnable Group with Lifetime to time it).
- **Every renderer card takes its Material (and a Model card its Model) through pins** (#181): CPU,
  GPU and Direct cards alike, Ribbon cards included. Each card's Particle Input Material / Input Model
  node shows on its container (CPU Particle, GPU Particle, Direct Draw) as a pin named
  `<card>: Material` / `<card>: Model`; wire an Engine Material or a Procedural Material, an Engine
  Model or a Procedural Model to it (a Decal card: an Engine decal material only). Cards hold no
  material, model or texture settings of their own; assign engine assets on the Engine Material /
  Engine Model node wired to the pin. A ribbon with nothing on its Material pin draws the built-in
  vertex-coloured ribbon. GPU cards: a GPU Model Renderer pairs an Engine Model with an Engine
  Material (or none: the model's own) and a Procedural Model with a Procedural Material (or none:
  white); mixed pairs fail the build. A GPU ribbon (GPU Ribbon Renderer, or a Direct Ribbon
  Renderer on a GPU particle topology) with a Procedural Material or
  an Engine Material (exactly one) draws the strips as a camera-facing surface like a GPU Metaball
  (Godot: the material must include `libera_metaball.gdshaderinc` and call
  `LIBERA_METABALL_VERTEX`, else the built-in strip draws with a warning). Only the material decides blending: a
  Procedural Material's `blend` is `alpha`, `additive`, `opaque` or `masked` (`cutoff`, default 0.5). **Particle values → Material** links live on the renderer card
  (parameter `particleMaterialBindings`) and need a Procedural Material on its pin; Metaball cards
  have none.
- **Textures go through materials only.** Renderers have no texture pins.
  Connect Procedural Texture outputs to Procedural Material `texture0`, `texture1` and so on (one pin for each Texture Slot, 0 to 31, that its nodes read; an export takes at most 12 different textures, limit `material-textures`)
  (sampled inside the material), or use an engine material, and connect the
  material to the renderer's Material pin. Flipbook/sprite animation is read
  by the material from system channels; do not try to wire textures straight
  into a renderer.
- **Noise in a texture or material** (#357): one node, `ImageNoise`; `noise` is its kind (`perlin`, `simplex`,
  `worleyF1`, `voronoiCells`, `voronoiBorders`, `fbm`, `ridged`, `gabor`, `blue`, ...). It always tiles: `scaleU` is
  a whole number of cells, `scaleV` counts only with `stretch` true, and `turnsU` / `turnsV` are whole turns in
  `seconds`. `octaves` and `gain` count for fbm, turbulence and ridged, `noiseDistance` for the Worley kinds and
  voronoiCells, `angle` / `frequency` / `spread` for gabor. Results are 0..1, in the colours and in alpha. `voronoiBorders` and `worleyF1` are dark at the border or point: `ImageInvert` gives bright lines. Input `extraSeed` with Particle Seed gives each
  particle its own noise. `ImageCurlNoise` gives a direction in red and green with 0.5 as "no movement": the map for `ImageDisplace`.
- **Tiles and shapes in a texture or material** (#348): `ImageTiles` (`tiles`: `hexagons`, `bricks`, `triangles`, `rhombuses`, `sphere`; `scaleU` whole
  tiles in a row; `scaleV` rows, only with `stretch` true; `rowShift` for bricks; `tileRows` 0 across, 1 up; `lineWidth`, `softness`, `seed`)
  always tiles. Its output ports are `value` (Line), `distance` (0 at the edge, 1 in the middle), `cellValue` (random number per
  tile), `center` (UV of the tile's middle) and `cellUv`. `ImageShape` (`shape`: `polygon` or `star`; `corners`, `size`, `angle`, `dent`, `roundness`,
  `softness`, `lineWidth`) has `value` (filled), `outline` and `distance` (negative outside); a polygon stands on a flat side. `ImagePolarUV`
  has `value` (turn 0..1 clockwise from above, distance x `scale`), `angle` and `distance`. Name the port as the connection's source port.
  To light whole tiles, connect `center` as the UV of a Ring or Radial. `sphere` = hexagons of one size on a Sphere model's UV (10 n² + 2 tiles, n = `scaleU` / 5;
  before it, `ImageTransformUV` with V scale and V offset 0.5 for a Hemisphere). `ImagePolarUV` with `surface` `sphere` measures along the ball (1 = opposite
  side); its input `center` takes the place of `centerU` / `centerV`. Sample `HitShield`: Signal `ShieldHit` with a world position starts a wave over the tiles. The Worley and Voronoi kinds of `ImageNoise` have `cellValue`, `center` and `cellUv` too.
- **Lines with a core, rim and light** (#405), in a Procedural Texture only: `ImageDistanceToLines`. `strips` is
  `[{"points":[[u,v,width,lightFall],...],"closed":false,"set":0}]` (light fall 1, closed and set may be left out; width 0 is a hairline end; a branch
  is a strip that starts at a point of another one). `corners` is `sharp` or `round`, `reach` the largest distance. Outputs `value`, `distance1` to
  `distance3` (sets 0 to 3) and `all`: 0 on the edge, positive inside, negative outside, in picture widths. Feed one to `ImageColorRamp`: light below 0,
  rim around 0, core above. At most 4,096 pieces a node. In a material, sample the texture.
  A word or a logo (#467): `linesFrom` = `pointSet` and `pointSet` = a Point Set with curves (a Text with `points` = `curves`, a Procedural Spline, or a
  library of one) in place of `strips`. `seenFrom` is `front`, `side` or `top`, `margin` the free edge, `width` the width of all lines; corners are always round. The distance is to
  the outline, so the inside of a letter is negative too.
  Keep that texture still (no time, no wired pin): then it is computed once, at the engine's import or by the first effect, and shared. With time or a wired
  value every playing effect computes its own. Motion, colour and fading belong in the material.
- **Colour, curve and displacement in a picture** (#356), inside the graph of a
  Procedural Texture or Material. `ImageColorRamp`: the first key is `lower` with
  `startRed`..`startAlpha`, the last is `upper` with `endRed`..`endAlpha` (these can
  be pins), and `keys` holds any number of keys between them:
  `[{"position":0.5,"color":[1,0.5,0,1]}]`. `between` is `smooth`, `linear` or `step`
  (flat colours, for a toon look). `ImageCurve`: `curve` is a list of keys
  `{"time":0..1,"value":n,"interpolation":"cubic|linear|constant","in":slope,"out":slope}`
  that every channel goes through; `outside` is `hold` or `repeat`. `ImageDisplace`
  moves the picture on `picture` by the map on `map`: a map of 0.5 moves nothing. `mask` weakens
  it by place, `strength` is in UV, `readMapAs` is `amount` (red, along `direction` in
  degrees) or `vector` (red and green). Without a picture it gives the moved UV.
- **Size of a Procedural Texture**: its parameter `resolution` is a power of two from 16 to 8192 (default 256) and costs
  8 bytes a pixel: 1024 is 8 MiB, 4096 is 128 MiB, 8192 is 512 MiB, once per playing effect when it moves or has a wired pin. Choose
  the smallest that looks right. The number of image nodes is not limited; the compile error `pixel-program-rows` means make a
  part of the picture a texture.
- **Glow at the rim** (#410), in a Procedural Material only: `ImageFresnel` gives 0 where the surface faces the camera and 1 at its rim. `exponent` 0.01 to 100
  (3; higher is thinner), `glow` `rim` or `middle` (inverted). Put it on a round model or metaballs: on a camera-facing sprite or a flat ribbon it is nearly 0.
  Feed it to `ImageColorRamp`, or multiply alpha by it.
- **Light that a material paints itself** (#490), in a Procedural Material only: `ImageSurfaceNormal` gives the direction in which the surface faces, -1 to 1:
  `space` `world` (X right, Y up, Z forward) or `camera` (right and up in the picture, Z towards the viewer; for a rim on one side or for bending). A `Dot` with the direction to the light into a Color Ramp gives a light and a dark side, and hard steps give toon tones.
- **Soft particles** (#169): in a Procedural Material, **Depth Fade** (pixel
  kind 48, Fade distance m) and **Camera Fade** (kind 49, Fade start / Fade
  length m) give 0..1; multiply alpha by them (TextureSample → AlphaMask with
  Depth Fade × Camera Fade). The editor preview shows 1 (no scene); engines read
  their depth texture (Unity URP needs Depth Texture on). A sprite with no
  Material (the built-in sprite material) has the same fades as renderer
  parameters `softDistance`, `cameraFadeStart`, `cameraFadeLength` (metres,
  0 = off) on the CPU / Direct / GPU Sprite Renderer (#219); with a Material
  connected the compiler refuses them.
- **Light that ignores the exposure** (#284): `ImageExposureCompensation` in a Procedural Material, last before the output, with
  `exposureCompensation` 0 (follows the camera's exposure, default) to 1 (looks the same at every exposure). It changes the
  picture in Unreal and Unity URP (Post Exposure), not in Godot. Sample: `ReferenceMagicFire`.
- **Post process** (#526): an effect never changes the screen itself; it gives values. Add an `OutputProperty` node at the top of the
  Effect Graph with one of these names (the name sets the type): `PostProcess.RadialBlur.Strength`, `.RadialBlur.Center`
  (World Position; without it the effect's place), `.ChromaticAberration.Strength` (0 to 0.05), `.Negative.Strength`, `.Vignette.Strength`,
  `.Flash.Color`, and once for the effect `PostProcess.Weight`, `.FalloffStart`, `.FalloffEnd` (metres from the camera), `.FadeOffScreen`,
  `.Priority`, `.Override`. 0 = no change; wire curves or time into them. Another name that begins with `PostProcess.` does not compile. Exposure, colour
  grading and bloom belong to the game: give an Output Property with a name of your own. The game places one **LIBERA Post Process
  Controller** in its scene, else nothing is seen; place and order are set on the engine's own asset
  (docs/site/engine-integration.md#post-process). Sample: `libera_create_particle_sample` style `HitFlash`.
- **Render targets** (#112): every renderer card sits under a **Target**:
  the **Framebuffer** (a new node's default; removable, at most one) or a **Render Texture** that
  names one of the project's slots (Settings > Project > Render Targets; at most 8;
  default `Distortion` = RG signed UV offset, Add, clear 0, depth test on,
  read by the module Distortion of the Post Process Controller). The card is unchanged; under a
  Render Texture it writes its material's RGBA into the slot. Set the
  renderer node's hidden `renderTarget` parameter (`''` = Framebuffer, or a
  slot name) with `libera_graph_set_parameter`; in the UI use a Target card's
  **+ Add Renderer** or **+ Add Target**. Sprite, Model, Metaball and Ribbon
  cards take both targets; Decal cards take the Framebuffer only. An unknown slot fails to
  compile. Slots blend Add, Max, Alpha or Multiply and clear `EveryFrame`
  (default) or `InUse` (kept while drawn into, cleared once when nothing
  draws). Engines: Unreal and Unity (built-in; URP with the Libera
  Fx Post Process Feature) draw CPU/GPU/Direct sprites with a Procedural or
  default material into slots. Unreal also draws models, metaballs,
  CPU/Direct ribbons and Engine Material sprites there with their material (unlit or
  translucent only: emissive to RGB, opacity to A; GPU particle ribbons are
  skipped). Unity draws them
  into slots with their own material (slot blend set through the material's
  blend properties). Godot also
  draws Model/Metaball/Ribbon renderers and Engine Material sprites into slots
  through a per-camera layer view (their own materials; use unshaded ones, the
  built-in metaball surface is lit and gets no ambient light there; depth test
  and signed values need Forward+; slots use visibility layers 21-28). A renderer may override its slot's blend with the parameter
  `targetBlend` (`''` = the slot's, or Add/Max/Alpha/Multiply; Inspector
  "Slot blend"; ignored under the Framebuffer). A fade: InUse slot + a
  view-covering quad drawn first with Multiply and factor exp(−rate×Δt).
  Clear is per slot: while InUse, every effect drawing into it accumulates
  unless a fade quad draws too. Samples (`libera_create_particle_sample`):
  `DistortionShockwave` (ring every 2 s) and `DistortionTrailFade` (moving
  ring + fade quad; tell the user to set the Distortion slot to InUse).
  A node with no renderers (no targets) draws nothing; that is
  valid, for example a particle that only writes Fields.
- **Draw order** (#130, docs `draw-order.md`): inside a scope (the effect
  root, or each Spawnable Group) renderer cards draw in **Draw Stack** order:
  first = behind. Sections: one per **Sort Group** under the Framebuffer, one
  per Render Texture slot. Read it with `libera_draw_order`; reorder with
  `libera_draw_order_move` (rendererId, index, optional groupIndex; never
  across scopes or Targets); edit groups with `libera_draw_order_groups`
  (add / rename / globalOrder / remove; scopeId omitted = effect root).
  A Sort Group's **Global Order** (−128..127) sorts the whole group against
  other effects, higher in front. Storage: each renderer's hidden `sortGroup`
  (group name, `''` = first group; unknown = first) and `sortOrder` (int,
  lower first); the root's groups are saved with the document, a Spawnable
  Group's in its hidden `sortGroups`. New renderers are appended (max + 1 of
  their section). In the engine every scope sorts from the effect
  owner's position, 1 mm per stack place, Global Order = engine priority;
  engines that do not apply it yet are listed in docs `engine-differences.md`.
- **Quality and LOD** (#146/#185/#247, docs `quality-lod.md`): which renderer
  cards draw at each quality tier (0..4, passed by the game; the engine's own
  setting is never read) and camera distance. One table for the whole effect:
  rows are draws (CPU Particle / GPU Particle / Direct Draw) with their cards,
  and Spawnable Groups with their rows. Per row and tier: `all`, LOD indices,
  or `never` (new rows: all everywhere). A row draws only where every row
  above it draws (parent rule; edits under an off parent are refused). One set
  of LOD bands per tier for the effect (increasing metres; LOD i = nearer than
  bands[i]; beyond the last only `all` rows draw) from a project preset
  (`presetId`, baked at compile, missing preset → saved copy + note) or
  custom, and one `hysteresis` (0..0.5); no bands (default) = every distance;
  each Spawnable instance measures from its own position. An Effect node row
  plays its own effect's bands (all / never only; inner rows read-only). Each
  camera draws its own LOD; the simulation is untouched, except rows with
  When off = Stop (#231: Spawnable Group and CPU / GPU Particle rows, hidden
  `whenOff` "stop"): at the quality tiers where they are off their simulation
  stops (particles/instances end, spawns dropped) and resumes empty, no
  catch-up; LOD distances never stop. No per-tier spawn amount (#232 closed):
  make one system per tier set to Stop instead. Cards off at the tier or in
  every camera's band are not built (#236, state `off (quality/LOD)`).
  #249 LOD Fade: a Render Graph LOD Fade node (Fade, Progress, Direction)
  makes a draw that turns off/on at a border keep drawing through the
  effect's transition window (`transition` seconds, default 0.5, 0 = instant)
  and fade; graphs without it switch at once. Each view (split screen) reads
  its own value (the card is built once more per group of views only while
  they disagree). Decals in Unreal and Unity do not fade (they read 1 and
  switch at once); ribbons read the strongest view's value. Project default:
  `libera_quality_settings` action `transition`.
  Read/edit with `libera_quality_lod` (action read / hysteresis / transition / preset /
  bands / membership with `nodeId` / whenOff with `nodeId` + membership
  "stop"|"hide"; band edits keep each row on its distances); project
  tier names, default tier, LOD presets and LOD transition (the window effects use unless they set their own; `transition` with seconds) with `libera_quality_settings`.
  Budget (#233) is opt-in, unlimited by default: the effect's group / priority
  / whenOver (hide|stop|never) with `libera_quality_lod` action budget, the
  project's group names with `libera_quality_settings` action budgetGroups;
  the numbers (number or `unlimited`) live in the game's `.lfxprofile`
  (`budgetEffects`, `maxCpuParticles`, `maxGpuParticles`, `[budget.<Group>]`).
  Storage: hidden `drawLevels` (`""` or a 5-entry JSON array) on cards, draws
  and Spawnable Groups; root `LodLevels`; an Effect node copy's derived
  `lodLevels`.
  Cards under a Render Texture target draw into the slot while any camera's
  band draws them (slots are not per camera). The timeline's LOD distance
  field previews a fixed distance in every connected engine (Auto =
  each camera's own); Godot reserves visual layers per camera
  (`libera_fx/lod/first_view_layer`, `libera_fx/lod/view_layer_count`).
- **Sort particles** (#168, docs `cpu-particles.md#sort-particles`): the CPU
  Sprite / Model renderer cards (and their Direct cards) and the GPU Sprite /
  Model renderer cards have `sortMode`
  (`None` default, `ViewDepth`, `Distance`, `OldestFirst`, `YoungestFirst`):
  the order of that renderer's particles, back to front for the two camera
  modes, keyed by the Render Graph's drawn position and the scope's Render
  View; ties keep a fixed order. Set `ViewDepth` for alpha-blended smoke;
  leave Additive sprites at `None` (cost ~0.7 ms per 10,000 particles per
  frame on the CPU; on GPU cards the sort runs on the GPU). Ribbons and
  metaballs have no Sort Mode. Package: `sortMode` (`viewDepth`, …) next to
  `target` (GPU: in the renderer binding), absent for None.
  #226 `sortMethod` (docs `cpu-particles.md#sort-method`; only for
  `ViewDepth` / `Distance`): `Exact` (default), `Cells` (`sortCells` 2–8 per
  axis, default 4: the box cut into cells drawn by cell centre) or `Buckets`
  (`sortBuckets` 16–512, default 128: the key range cut into buckets); inside
  a cell or bucket particles keep spawn order, so the order is wrong only for
  particles closer than one cell / bucket. Box: CPU = the particles' measured
  box, GPU = the Fixed bounds (none → exact). ~6–15× cheaper than Exact; use
  for large soft smoke. Package: `sortMethod` (`cells` / `buckets`) and
  `sortResolution`, absent for Exact.
- **Bounds** (#133, docs `draw-order.md#bounds`): every renderer card has
  Advanced parameters `boundsMode` (`Auto` = the engine measures the drawn
  instances, or `Fixed`), `boundsPadding` (float m >= 0 on every side;
  default 0.5 CPU/Direct, 0 GPU) and, used only when Fixed, `boundsCenter` /
  `boundsExtent` (vector3 m, centre and half size > 0; default [0,0,0] /
  [5,5,5]), in the scope owner's space (not the Draw Matrix's). GPU renderers
  offer Fixed only; a GPU Ribbon Renderer (or a Direct Ribbon Renderer drawing GPU particles) must be Fixed. Invalid
  bounds fail to compile naming the renderer. Package: `bounds`
  `{mode:"auto",padding}` or `{mode:"fixed",padding,center,extent}` next to
  `target`. Unreal, Unity and Godot apply it. A Procedural Material's **RGBA output** (Result card) maps R, G,
  B, A each to an operation's channel or a constant (signed allowed). Add
  Node offers the preset **Distortion Ring (built-in)**
  (`builtin:distortion-ring`: ring offset × Strength × particle alpha in RG;
  Radius 0.65, Width 0.25, Strength 0.03 are material inputs), and **Glowing Line** for ribbons
  (`builtin:glowing-line`) and for sprites (`builtin:glowing-line-sprite`): white core, light color, full color, soft edge.
  Set its Line color, keep the ribbon's RGB at 1 and fade with the alpha. Unreal draws
  CPU, GPU and Direct sprites with a Procedural or default material into the
  slot, which the module Distortion reads (slots bound by Libera Render Target
  Subsystem; Auto Create Default Slots is on by default), plus Model, CPU and
  Direct Ribbon renderers and Engine Material sprites (unlit or translucent
  materials; GPU particle ribbons are skipped). Godot draws the same sprites (slots bound by the LiberaRenderTargets
  static methods, default slots automatic; the composite needs Forward+).
  Unity skips every renderer under a Render Texture (nothing drawn, one log
  line per slot per package) until R3.
- Procedural Model, Texture and Material need no imported assets. An
  **Engine Model** or engine material needs a connected engine (see Assets).
- A Procedural Model is a graph (`childGraph`): Shape and modifier nodes
  (`Geometry*`), **Merge** (`GeometryMerge`, inputs `geometry1` to `geometry8`)
  and **Copy to Points** (`GeometryCopyToPoints`, inputs `geometry` and
  `points`), wired into `GeometryResult`. Limits: 64 nodes that reach the
  result; 65,536 vertices, or 16,384 when a value is driven while playing
  or a Twist, Wave or Noise has a `speed` (Twist: degrees per second)
  (copies multiply them). Sample `DirectPetals`; docs procedural-resources.
  Copy to Points can also take its points from a Point Set of the Attribute
  Graph: `pointsFrom` = `pointSet` and `pointSet` = its name, without a
  `points` wire. Only a Procedural Model, an engine mesh without a skeleton or
  a spline; the points are read once, and the model draws nothing until they
  are there.
  **Sweep** (`GeometrySweep`) starts a branch like a Shape: `path` `line`,
  `circle`, `helix`, or `pointSet` with `pointSet` = the name of a spline
  Point Set (a Procedural Spline is read once, sample `DirectVine`; an Engine
  Spline is followed while the game moves it, at most 16,384 vertices; a beam
  of light is a ribbon instead, sample `CpuSplineBeam`); `section` `round` or `strip`; `radiusCurve` and
  `twistCurve` are lists of keys (`{"time":0,"value":1,"interpolation":"linear"}`,
  time 0 to 1) that multiply `radius` and `twist`. `radius`, `twist`, `start`
  and `end` can be pins. Sample `DirectTornado`.
  **Revolve** (`GeometryRevolve`) starts a branch too and turns a profile round
  the up axis: `path` `upright` (`height`; `radiusOrHeight` × `radiusCurve` is
  the distance from the axis), `flat` (`innerRadius` to `outerRadius`; they are
  the height, which can be negative) or `pointSet` (a spline; a factor, use 1).
  `segments` go along the profile and `sides` (3 to 128) round the axis;
  `sweepDegrees` below 360 is a slice, `flipped` turns the faces. `radiusOrHeight`,
  `twist`, `start` and `end` can be pins. Sample `DirectDomeBurst`.

## GPU particles

GPU Particles are authored as typed kernels (Spawn, Update, renderers) in their
own Flow and workspace, not as CPU Spawn/Update graphs.

- How many particles are born comes only from the particle's **Emission**
  child graph (CPU and GPU alike). A GPU program has no initial burst of its
  own: when building a graph by hand, give the GPU Particle an Emission child
  (Initial Burst / Emitter Rate). One without it gets the default Emission,
  filled from the state's rate and initial burst, when opened or compiled.
- Emission convention (as in the samples): continuous = Emitter Rate > 0,
  Initial Burst Count 0 (CpuFountain); one shot at the particle's start =
  Emission Start → Then → Initial Burst Count N, rate 0 (CpuRadial); on an
  event = a Group Input (Signal) + Burst in the Emission graph, the parent's
  Signal wired to the new particle pin (CameraSnowFollow). Do not wire the
  Effect Graph's On Start to a Burst pin for a start burst; root On Start →
  Then starts and orders Spawnable Groups. A custom Emission graph (e.g. a
  Burst pin) counts as able to emit again, so its root does not end by itself.
- A GPU Particle reads at most 4 textures (compile error `TextureSlots`,
  limit `gpu-texture-slots`): authored textures, Flow Map and Fluid 2D fields,
  Fluid 3D volume fields and Scene Depth each take one. Read fewer fields or
  split the GPU Particle.
- `gpu_describe` first: operation arities, attributes, limits and the edit
  schema. Then `gpu_read_program`, and `gpu_apply_plan` with
  `requireValid: true` for one undoable edit. A node's `op` is the full name
  `gpu_describe` lists (`libera.nodes.gpu/Add`), never `Add`; kernel text keeps
  its function names.
- The standard modules (and any Graph Group of the library) go into a kernel as
  one card: `group-add` in `gpu_apply_plan` with `groupAsset` (ids from
  `libera_graph_list_modules`), then wire its pins like any node. The kernel's
  text is read-only while it has a group. Random modules give the values they
  give in a CPU particle: both share one random rule and the particle Seed
  (system Seed + birth order; GPU system Seed via the `seed` edit of
  `gpu_apply_plan`, default 1).
  GPU `random(seed, sampleIndex, stream)` equals a CPU Random Float with that
  Seed and Sample Index (and Node Seed = stream / 65536). Every instance mixes its
  instance seed into the system Seed on CPU and GPU (instances vary; same seed =
  same result; Effect Graph and Emission Random nodes mix it too). Spawn per Unit Distance and Camera Offset: use the CPU modules
  in Emission and in the Render Graph (sample GpuStandardModules).
- `gpu_create_particle` creates a valid starter; `gpu_open_workspace` opens the
  workspace for the user.
- `gpu_compile`, `gpu_export_source` and `gpu_export_bundle` validate or return
  source for the caller; they do not execute anything on the GPU. A particle's
  `gpu_export_bundle` result is one program delivery: saved as `.lfxgpu`, it
  imports as an Unreal GPU effect asset.
- `gpu_runtime_status` reads the engine's last actual GPU feedback. Capacity is
  not a live particle count.
- Goals on GPU (see `gpu_describe` → `goal`): declare custom attributes with
  `attribute-add` (`Target` Float3, `TargetColor` Float4, `Home` Float3) and
  write Target/TargetColor in the Spawn kernel; a declared `Home` records the
  Spawn position by itself (the Update kernel may move it: `@Home += ...`).
  Ops `Spring` (acceleration: multiply by deltaTime
  and add to Velocity with other forces), `Arrive` (position) and
  `ArriveProgress` (eased 0..1). Their unconnected inputs are constants, so
  wire Position, Velocity, Age and the attribute reads explicitly in a plan.
- Ropes and cloth on GPU (see `gpu_describe` → `constraints`): the same cards as
  on a CPU Particle. Build the links in a Topology card of the particle's Connect
  (rope: Source → Chain with `maxSegment` → Topology Output; cloth: Custom
  Topology rules to the row neighbour and the row below), then add a Constraint
  card below it (`libera_graph_particle_connect`, `add`, `constraint`) and set its
  Constraint Solver. The first Constraint declares the attribute `InvMass`: write
  `@InvMass = 0` in Spawn to pin a particle, and scale forces by `@InvMass`.
  Optional Float `RestScale` and `Tension` work as on CPU. At most 8 links a
  particle and Constraint (lowest partner ids kept) and 8 Ribbon / Topology
  Points / link topologies (one a merged branch) a system. Attributes starting
  with `__Constraint` are reserved.

## Optimize an effect without changing its design

Use this workflow when asked to make an existing effect lighter or simplify its
nodes. Separate runtime optimization from graph readability. Node count, file
size, MCP response time, loading/preparation, initial emission, regular Update
and drawing are different costs. A Graph Group can improve readability without
reducing runtime work; a Spawnable Group changes runtime identity/lifetime.

- Read the graph and effective ports, then call
  `libera_graph_analyze_optimization`. It compiles the current graph and its
  descendants twice and reports actual distribution-export byte savings without
  changing nodes or history. Call it from effect scope, not an isolated CPU
  Spawn/Update workspace.
- Preserve the user's visual contract: silhouette, timing, density, lifetime,
  seed/particle identity, motion, colour/alpha, material/blend, coordinate space,
  placement (Owner Matrix wiring) and real/scaled clocks. Reducing burst/rate,
  lifetime, texture quality, noise detail or fluid resolution is a quality
  tradeoff, not an equivalent rewrite. Do not make that tradeoff without
  authorization.
- Combine conditions with **And**, **Or**, **Xor** (inputs `in0`, `in1`, …;
  parameter `inputCount`, 2 to 16) and **Not** (`in0`), output `value`; all
  Bool. Compare's `condition` is a Bool: a number input takes it through Bool
  to Float (`BoolToFloat`, input `a`). GPU kernels have the same four as
  operators (`and(a, b, …)`, `or`, `xor`, `not` in kernel text). Signals are not
  Bools: join those with Signal AND / Signal OR.
- Choose a value with **Select** (`Select`; the "if" and the "switch"): `index`
  takes a number (rounded down) or a Bool (False = `in0`, True = `in1`),
  inputs `in0`, `in1`, … (`inputCount`, 2 to 16), `outOfRange` 0 stops at the
  end and 1 wraps, output `value`. The first wire on an input sets the type:
  Float, Vector 2 to 4, Color, Bool, Matrix. Unwired inputs are the numbers of
  the parameters `in0`, …. In kernel text: `choose(["wrap",] index, a, b, …)`,
  no Matrix.
- In the Update stage of a CPU particle, keep a value for that graph only with
  a **Variable** (`Variable`: `name`, `type` Float, FloatX2 to FloatX4, Color or
  Bool, `initial`), **Set Variable** (`SetVariable`: `signal`, `value`, `then`) and
  **Read Variable** (`ReadVariable`: output `value`). Read and Set need the
  variable's `name` and the same `type`. A group or another stage cannot read it:
  use an attribute for that.
- To choose a shape while playing in a CPU particle stage, wire **Point Set** cards
  (`PointSet`: parameter `pointSet`, output `value`) into one **Select** and that into
  the `pointSet` input of Point Set Sample, Point Set Info, Sample Curve or Follow
  Curve. Wire every input of that Select. In a GPU kernel, `choose` between the
  Locations of one `pointSetSample` per shape.
- When a value may drop on weaker hardware, prefer **Scalability**
  (`Scalability`, group Logic; parameters `low` `medium` `high` `ultra`
  `cinematic`) over lowering it for everyone: the value follows the quality
  tier the game passes to LIBERA FX, live (High until the game provides one;
  engine quality settings are never read; the project may rename the five
  slots, the runtime only uses 0-4). **Quality Tier**
  (`QualityTier`) outputs 0 Low … 4 Cinematic. In GPU Particle Spawn/Update
  kernels use the GPU op `Scalability` (no inputs, `value` = the five tier
  values; DSL `scalability(0.25, 0.5, 1, 1, 1)`) and the `qualityTier`
  uniform. Both also work in CPU and GPU Render Graphs (same live tier);
  Custom Topology rule graphs do not take them. Platform limits (effects,
  memory, particle counts) belong to the game's `.lfxprofile`, not the effect.
  CPU spawns beyond capacity are dropped and counted, not errors
  (docs/site/scalability.md).
- Do not add visibility or distance switches to save drawing work: the engines
  already skip the render data of renderer cards no camera drew for 2 frames
  (the simulation keeps running; one frame in 8 still builds; slot draws,
  ribbons, fluids and debug draws always build; GPU cards only with Fixed
  bounds). The first frame back may show the last built data. Give GPU cards a
  Fixed bounds box when they should be skippable
  (docs/site/scalability.md#unseen-draws).
- Distribution export already fuses an eligible CPU lifetime-colour chain:
  `Age / Life -> Clamp(0,1) -> 1-x -> Compose RGBA` with constant RGB. Live debug
  retains source instructions. Keep the editable nodes; do not create internal
  runtime-kernel nodes. Check the analyzer before manually rewriting a chain the
  compiler already optimizes.
- Fewer source nodes can make execution slower. Merging cheap Age/Life reads
  into a shared output can prevent single-consumer fusion. Share an expensive
  pure expression only when its inputs, evaluation scope, clocks and seed/ID
  dependencies are truly identical. Do not hoist per-particle random/noise, age,
  velocity or texture samples to one effect-wide value.
- Preserve semantic boundaries: named Game/Instance IO, exposed group pins,
  Signal entries and timeline keys, stateful/custom nodes, Spawn/Update order,
  emitter/draw matrices, tags and Write to World Field, Field / ◆ / Point Set
  names read elsewhere, and procedural resource producers/consumers. An unused
  output is not proof that a node is removable.
- Inspect literal-only arithmetic, identity copies and duplicate expensive pure
  work as candidates, not automatic deletions. Do not assume algebraic
  reassociation is bit-exact. Reconnecting constants can also remove an exposed
  artist control.
- Make one bounded, undoable change at a time. `libera_graph_apply_plan` only
  adds nodes/wires; use exact pin IDs for `libera_graph_disconnect_nodes` /
  `libera_graph_connect_nodes`, and re-read and compile before deleting a
  verified redundant node with `libera_graph_delete_node`. For GPU kernels use
  `gpu_read_program` and `gpu_apply_plan` with `requireValid: true`.
- Compare the analyzer and compile results before/after, then repeat the
  Preview checks below with the same backend, inputs, camera, time scale and
  playback phase. Check initial emission and the tail/Stop, not one still
  image. If behavior regresses, undo only this operation's edits after checking
  for intervening user changes.

A successful export proves compilation, not a timing improvement or visible
equivalence. If timings or frames are unavailable, report the verified
graph/binary change and leave speed/appearance unverified. Engine-side pool
preparation and shared simulation are loading/integration settings of the
engine components (Godot: `prewarm`); reorganizing nodes does not
prepare a pool.

## Assets and engine materials

Select an explicit connected engine peer using `libera_preview_clients`.
Asset tools depend on the engine's advertised capabilities; not every engine
offers asset search.

- Browse with `libera_asset_folders` and `libera_assets_search`, then read
  `libera_asset_details` before choosing a mesh, texture or material.
  `libera_asset_thumbnail` returns a small preview only when needed.
- `libera_asset_metadata_search` / `libera_asset_metadata_set` keep LIBERA-only
  descriptions, tags and sprite atlas layouts (columns, rows, FPS). They never
  edit engine assets. Use them to choose textures by meaning (for example a
  flame or hitmark) instead of guessing from filenames.
- Do not guess asset paths or treat an absolute filesystem path as a portable
  asset identity. A binding that works in a saved scene may not exist in live
  Preview.
- Prefer `libera_render_create_model` (Engine Model wired to a new Direct
  Draw) and `libera_render_create_sprite` (Direct Draw sprite with atlas
  playback); `libera_render_assign_asset` changes the asset on an existing draw
  node and keeps compatible material links.
- Dynamic material pins come from the material's actual parameters. After an
  assignment, re-read the graph for current pin IDs. Scalar and vector values
  can be driven by wires; texture properties are resources, not numeric pins.
  Do not write internal material-schema JSON by hand. To give a texture
  property a texture, wire an **Engine Texture** node into its pin.
- **Engine assets are per engine.** An effect has target engines
  (`libera_target_engines`; all engines by default). Each asset slot holds one
  asset per target engine, set from that engine while it is connected:
  `libera_render_assign_asset` records the asset for the engine it came from.
  With Unreal and Godot both connected, assign once from each. An asset can't
  be set for an engine that isn't connected. Export VFX writes
  `Name.<engine>.lfxp` per target engine and stops, naming the engine and node,
  when a used asset is missing for one; set it or remove that engine from the
  targets. Engines are JSON definition files (built-in Unreal, Unity, Godot).
- **Each engine's space is in its definition** (#204): `libera_target_engines`
  lists every engine's `coordinates` (axes, unitsPerMetre, up, rightHanded).
  Author in metres, X right, Y up, Z forward whatever the engine; never rotate
  a graph or scale an actor to suit an engine. A game with its own space
  (Z up, other units) changes the basis on the component or player in the
  engine, not in the effect. A mesh basis warning in the editor log means an
  adapter or a game disagrees with its definition.

## Preview and evidence

LIBERA FX authors effects; a connected engine executes and renders them.
A successful compile, send acknowledgement or graph screenshot does not prove
that anything is visible in the engine viewport.

1. Inspect `libera_preview_clients` and choose the intended peer by engine,
   project and capabilities. If several peers are connected, pass `clientId`
   explicitly. If a peer is stuck, `libera_preview_reconnect` asks only that
   editor to reconnect; confirm the new peer afterwards.
2. Compile when needed: `libera_graph_compile` for the effect package;
   `libera_graph_compile_spawnable` to inspect Signal/Spawnable templates,
   capture mappings, render configurations and GPU payloads. Unsupported
   nodes are errors, not working runtime features.
3. Control the shared Timeline with `libera_preview_playback`. Its `frame`
   argument is in frames, not seconds, and is clamped to the existing range.
   Read the returned FPS and range. Do not silently change the user's playback
   settings or leave playback paused without saying so.
   `loop` / `loopCount` set Loop and the pass count (0 = forever, N = stop on
   the last frame after N passes). A wrap only rewinds the displayed time;
   effect time (ForwardSeconds) keeps running. The first engine to connect
   starts playback by itself.
4. Read `libera_render_status` (and `gpu_runtime_status` for GPU work): the
   expected node and asset, program sequence, evaluation time, `rendered`
   state, material values and errors. Allow shaders to compile, but do not
   wait indefinitely.
5. If required, use `libera_preview_watch_values` and
   `libera_preview_telemetry` for native values, and
   `libera_preview_profile_control` to capture profiles on peers that
   advertise profiling. Correlate program sequence and evaluation time; stale
   telemetry is not fresh evidence, and an unscoped watch is not proof of a
   particular Spawnable instance.
6. Inspect the actual engine viewport or an authorized engine-side capture.
   Render feedback confirms application, not pixel visibility. If viewport
   inspection is unavailable, say so and ask the user to confirm.

Limits and costs (docs/site/limits-and-costs.md): `libera_limits` lists every
limit with its class (temporary limit, feature not available yet, real
constraint). `libera_statistics` (seconds, default 2) plays the open effect on
the editor's native runtime and returns CPU time per frame, CPU particles,
capacity and bytes per system (bytes grow with the live particles in steps of
64 up to the capacity and are kept while playing), and every counter (drops,
truncations, skips) with the limit that caused it. Per system it also gives the
path of each stage (`spawn`, `update`): `batch` (fast) or `interpreter` with a
`reason`, `reasonText` and the node that caused it; when the user asks why an
effect is slow, name that node and suggest replacing or moving it. Budgets
(#233) are opt-in: when the user asks why an effect disappears in the game, call
`libera_statistics` with `profilePath` (their `.lfxprofile`, optionally `tier`)
and read `budget`: `hiddenFrames` / `stoppedFrames`, `firstReducedSeconds` and
`reasonText` name the limit it is over (world or its budget group); suggest a
higher priority, `whenOver: never`, another group or a higher limit. A compile error or warning that ends with
`[limit <id>: <class>]` names the same limit; explain the class to the user
(temporary: split the work; not available yet: use another node or engine;
real constraint: lower the work or raise the capacity or profile limit).
GPU, fluid and drawing costs are measured in the engines, not by this tool.
GPU children (#274, #278): `gpuBatch` lists each GPU Particle inside a
Spawnable Group with `batch` (its particles live in the shared GPU pool of its
program, shared by every effect and package that runs it, and the engines step
each pool once per kernel a frame, whatever the instances' time speed) or
`perInstance` with a `reason` (topology, constraints, events, pointSetPublish,
particleFields, instanceFluid, worldFields). `storage` (`sharedGpuPool` or
`own`) and `slotBytes` (the bytes one running system takes) give its memory;
`engines` gives the same per engine (all three batch). An emptied pool is kept
2 s, so effects spawned and destroyed every few frames reuse it.
These are current limits of the batch that are being extended:
mention them when the user asks why many hits cost GPU time, but never tell the
user to avoid those nodes.
Materials (#300): `unmerged` lists each Sprite, Model or Decal Renderer whose
Engine Material has a parameter wired to the graph (`nodeId`, `name`, `reason`).
Every effect then keeps its own material, so its draws do not merge with other
effects. When the user spawns many of them, suggest a constant parameter or the
per-particle colour instead.
CPU cost (#271, `cpuCost`, on by default): `libera_statistics` also times the
effect's CPU side on this machine after a 1 s warm-up, on 1 thread (`single`)
and on up to 8 threads (`parallel`): `meanMs` / `p95Ms` / `maxMs` a frame and
`particlesMs`, `childrenMs`, `fieldTopologyMs`, `restMs` (Spawn, Signals and the
rest). Inside `fieldTopologyMs`, `worldFieldsMs` is the World Fields' part, and
inside that `lingeringWindMs` (Linger) and `simulationFieldsMs` (Simulation
Fields: cells times the cost of the source Field). They come next to `compiledWeight`. When the user asks how heavy an effect is or
whether a change made it faster, measure before and after on the same machine
and compare these; name the largest section. Say that the numbers are for this
machine only (consoles differ) and leave out rendering, GPU and the engine
hand-off. It pauses the timeline (and connected engine previews) while it runs;
pass `cpuCost: false` for a quick check of counters only.

When Preview is blank, check: connection and capabilities, compile errors,
Owner Matrix wiring (unconnected = world origin), camera framing, asset and
material resolution, shader readiness, the renderer's Render Graph output
(size, color, alpha), effect lifetime and the Timeline range. For Field or
topology effects also check tags, Write to World Field, Exclude this effect and
that the names read in the Effect Graph match the published names.

Report what changed, where it was saved and what evidence was obtained.
Distinguish compilation, transport, engine feedback and visual verification.
Never upload user projects, assets or logs to an external service for
diagnosis.
