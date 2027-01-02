# Camera views (#94, RC domain)

Status: design, 2026-12-10; updated 2026-12-11. Stage 1 (named views in the package and the engines' feed) is being implemented. The projection through the runtime's camera entry points (#124) is implemented. #127 implemented the render view per scope (stage 2, package and fallback only), common Facing / Orientation, and the Particle Ribbon Render Graph.

## Why before RC

Today an effect reads one camera: the reserved Game I/O properties `__LFX_CAMERA` (Matrix) and `__LFX_CAMERA_VALID`. If "one camera" stays in the runtime contract, split screen, VR, a second camera and per-view facing cannot be added later without breaking packages and engine glue. The contract becomes **named views**.

## Views

- A **view** is a named camera the engine supplies every frame: `Game` (the player's camera, what exists today), or a name the project chooses (letters, digits, `_`, up to 32). `Menu` was a second special name until 2026-12-23; see [Effects in UI and in 2D games](ui-effects.md).
- Per view the engine supplies, at the same update point as the Owner Matrix (after the game has settled its cameras, before the effect steps):
  - `matrix`: the view's world transform (row-major 4x4, effect space after coordinate conversion),
  - `valid`: 1 when the view exists this frame,
  - `projection`: Float4 = (mode 0 perspective / 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near),
  - `cut`: 1 on the frame the view jumped (camera cut or teleport), else 0. Blends are not cuts.
- Reserved property names: the `Game` view keeps `__LFX_CAMERA`, `__LFX_CAMERA_VALID`; it adds `__LFX_CAMERA_PROJECTION`, `__LFX_CAMERA_CUT`. Another view `V` uses the same names with `.V` appended (`__LFX_CAMERA.Minimap`, …). The engines feed only the names a package declares.

## Authoring

- **Current Camera** gets a `view` parameter (default `Game`) and two more outputs, Projection and Cut. Several Current Camera nodes may exist when they read different views; two nodes on the same view are one error, as today.
- **Render view** (per package scope, #127): which view draws the scope's renderers (default `Game`). Facing, sorting, size scale and the screen-size LOD measure use the drawing view.

## Engines (stage 1: feed)

| Engine | Game view | Any other view |
|---|---|---|
| Unreal | player camera manager (as today) | the camera component given to `SetCameraView` |
| Unity | Camera.main (as today) | the camera given to `SetCameraView` |
| Godot | the viewport's active camera (as today) | the camera path given to `set_camera_view` |

Cut: the engine sets `cut` when its camera reports a cut (Unreal `bGameCameraCutThisFrame`) or when the view moved farther than a threshold in one frame (Unity, Godot: configurable, default 10 m).

## Projection through the runtime (#124, implemented 2026-12-10)

The drawing camera's projection reaches every camera entry point of the runtime, in the same Float4 layout as `projection` above:

- **Render Graph**: `RenderGraphEvaluator::setView(cameraToWorld, projection)` and `libera_render_graph_set_view(graph, cameraToWorld[16], projection[4])` take it in effect space (orthographic height and near in metres). `renderProjectionFromHost` converts a host projection (lengths in host units). Invalid values (perspective FOV outside (0, π), height, aspect ≤ 0, near < 0) return InvalidArgument; non-finite ones NonFinite. Without a call the default is perspective, 90° vertical, aspect 1, near 0.1 m.
- **Render View** has a **Projection** output (LFRG input source `ViewProjection` = 4; GPU render uniform 23 / gpu-render-graph constant `ViewProjection`). Billboards that take their axes from the Render View matrix are already right for orthographic cameras.
- **Post process**: `libera_spawnable_host_post_process_modules(host, cameraToWorld[16], projection[4], …)` takes the host projection. Orthographic cameras get the values too: the screen falloff and the blur centre use the orthographic height instead of the frustum.
- **Ribbons**: camera-facing strips face the camera position under a perspective camera and the direction toward the viewer (-Forward) under an orthographic one (ribbon facing 2; GPU topology `Camera.w = 0`).
- **No camera** (#422): a missing camera never stops an effect. A CPU ribbon that faces the camera builds no strip while there is none (`setBuildMesh(false)`); its Trail history and topology, the other renderers, the time and the Signals go on, and the ribbon is drawn as soon as a camera is there.
- **Engines**: Unreal reads the view's projection matrix (GPU renderers, post process) or the camera override / player camera manager / editor viewport (CPU renderers, ribbons; its horizontal field of view becomes vertical). Unity reads `Camera.orthographic`, `fieldOfView`, `orthographicSize`, `aspect`, `nearClipPlane`. Godot reads `Camera3D` projection, fov / size (with keep_aspect), near; a frustum camera counts as the perspective with the same near-plane height.

## Render attributes, facing and render view (#127, implemented 2026-12-11)

- **Attributes.** Particles carry **Rotation** (Float, roll in radians, default 0) and **Orientation** (Float4 quaternion x, y, z, w, default identity). CPU particles store them in compiler-assigned custom channels only when a stage writes them; each system records the two channel indices after its Draw Matrix rows (`0xffffffff` = not stored). On GPU, Rotation is the built-in roll and Orientation is the reserved Float4 custom attribute `Orientation` (identity when not declared). `gpu-render-graph` reads named attributes from the rows of the particle (#225).
- **Render Particle** outputs Rotation and Orientation (`RenderParticle` / `LiberaRenderParticle` are 160 bytes). The evaluator normalizes Orientation (zero = identity).
- **Render Output stays the same.** Facing is authoring, not contract: **Facing** (Camera / Velocity / Axis), **Roll Axes** and **Orient Axes** lower to vector math before compilation, so the CPU VM and the GPU register compiler draw them alike. Default sprite graph: `Facing (Camera) → Roll Axes (Rotation)`; default model graph: `Orient Axes (Draw Matrix × Orientation)` on CPU and GPU.
- **Render view per scope.** Every package scope (effect root, each Spawnable Group) carries `renderView` in its render configuration (absent = `Game`; letters, digits, `_`, up to 32). Inspector cards on the root and on Spawnable Groups; MCP `libera_render_view` / `libera_render_view_set`. Engines draw each scope only into the cameras that draw its view ("Drawing per view" below); an invalid name draws into `Game` and is logged once.
- **Particle Ribbon Render Graph.** Ribbon renderers (Direct Draw cards, CPU particle ribbons, Field / Point Set topology ribbons) evaluate the Ribbon contract per point: Position, Width (the X lane of slot `size`; the slot id stays `size` so frozen past assets compile), Color and **Normal** (Direction; nonzero = the ribbon's surface normal there, a twist; zero keeps the ribbon's Facing). Topology strip points are evaluated in effect world (identity context) after Width multiplier and Tint. GPU particle ribbons (#128, done) compile a non-default graph with `GpuRenderGraph.CompileRibbon` (nodes usable in GPU Render Graphs; Position / Local Position, Color, Size, Tangent; Velocity, Age, Life, Rotation 0 and Orientation identity as on CPU ribbons; ID, Seed and Render Particle Custom rejected) into `topologyDraws[].renderGraph` (stride 12, the Ribbon output row). The shader module `GpuTopologyRender` runs after the topology build (and after `GpuTopologyInterpolate`, #409, so it sees the added points): **Measure** walks each strip once and writes down Age and Life, **Evaluate** runs the packet per built point (the point is a particle with position, size (w, w), colour, `seedAlive = (index, 1)`; render uniform 24 = Tangent from a bounded (16-step) distinct-point walk over the built points; identity draw rows 17-20; view rows 13-16 in effect world) and writes Outputs only; **Frame** walks each strip on its first point's thread, recomputes the tangent on the evaluated positions, applies the `LbRibbonFrame` rules to nonzero Normals, packs `side × tangent` octahedrally (12+11 bits in the mantissa of a float in [1, 2), always finite; 0 = none) into the point's third vector .y (the `along` lane, only used during the build) and writes position / width / colour back. Points with a non-finite output or a negative width keep their built values. The default graph is not evaluated. Engines: Unreal runs Evaluate / Frame per view inside the topology draw pass on a transient copy of Points (the built points stay untouched; Time = effect time of the last build); Unity and Godot run them in place once per step after the build (Unity: the step camera, else the main camera; Godot: the sprite render-graph rows) before Args / Publish.
- **External Properties to GPU Spawn / Update** (step 8): not shaped before RC. Packages only reserve a top-level `properties` member (see [Format versions](format-versions.md)).

## Ribbon facing and orientation (#128 = #94 §2–§3, implemented 2026-12-11; presets replaced by groups 2027-01-01, #347)

- **Tangent attribute.** `RenderParticleAttribute::Tangent = 12`; `RenderParticle` / `LiberaRenderParticle` / Unity `NativeRenderParticle` grow to 184 bytes with `double tangent[3]`. Only ribbon hosts fill it: `libera_ribbon_tangents(points, count, out)` gives the unit strip direction per point (central difference, one-sided at the ends, a duplicate point takes its predecessor's tangent, a single point zero). The shared `LbRibbonAdapter` (UE, Godot) and Unity's `LiberaFxRibbon` compute it per strip before the Render Graph runs. The evaluator transforms it like Velocity (draw matrix) and normalizes it. A non-ribbon Render Graph reading Tangent is a compile error (CPU); the GPU Render Graph compiler rejects it.
- **Ribbon Facing node** (`RenderRibbonFacing`, cpuRender): mode Camera / Target position / Fixed axis; inputs Position, Tangent, Target, Axis, Twist; outputs Normal and Width Direction. It lowers to vector math (`RenderGraphOrientationLowering`): `d` = camera position − position (orthographic: −view forward) / target − position / axis; `n = normalize(d − (d·t)t)`, or `normalize(d)` when the projection is degenerate; Twist rotates `n` around `t` (Rodrigues). The native frame then uses `side = normalize(t × n)`.
- **Degenerate cases live in the native frame.** `LbRibbonFrame::frame` takes the previous point's side: a side that degenerates (reference parallel to the tangent) keeps the previous side projected off the tangent, and a side whose dot with the previous one is negative is flipped. `generatePass` (all CPU ribbon passes) and `ribbonCrossPass` (topology paths) pass it along each strip, so continuity holds whether the normal comes from a graph or from Camera facing / Fixed up. A zero Normal keeps the Ribbon renderer's facing. GPU particle ribbons apply the same continuity to graph Normals in `GpuTopologyRender` Frame (one thread per strip, sequential: cost grows with the longest strip); points with a zero Normal use the per-point GPU facing (GpuTopologyDraw / GpuTopologySurface / LgpkTopology), and the chain of continuity restarts after such a point.
- **Width Direction (#494).** An optional output of the Ribbon contract (`widthDirection`, Direction): nonzero, the two edges are the point -/+ half the width along it. It wins over Normal and Facing, keeps the author's sign (no flip along the strip), and #412 does not shorten it; plane 1 of a cross ribbon is `tangent × direction`. Unconnected, it is not compiled, so the packet and the row stay as they were (CPU: no such output; GPU: stride 12, else 15 with the direction at 12, `renderStride` in the C ABI). On the GPU, Frame packs the direction as it does a Normal's, but as a float in [0.5, 1).
- **A strip parallel to its facing reference (#301).** The same rule on the CPU and GPU strips. Such a point has no side of its own, so it lies as the strip did before its straight run; a run that starts the strip lies as the strip does after its first turn (`LbRibbonFrame.h` `leadingSide`). The GPU stores this once when the points are built (`GpuRibbonSpare.lsl`, from GpuTopology's Build; made again after a Render Graph moved the points): a *spare direction* per point, the direction the strip turns in, in the lanes of the packed Normal (a float in [2, 4) instead of [1, 2)), so a point does not grow and nothing is stored per view. The draw uses it only where the reference is parallel (within 1e-5), as `spare x reference`, whose sign matches the neighbour's own side for any camera. At a point that Interpolate (#409) added along a Catmull-Rom curve the side also keeps the sign of the direction without the curve's swing (`LiberaTopologyStripGuide`, from the points `CurvePieces` places away: those of the rule). A two-point strip has no turn and stores none. What remains: a GPU strip that really bends *through* its reference (its side turns over between two points) still twists in that one segment, because the CPU's point-to-point sign depends on the view. Tests: `Core/tests/Renderer/Ribbon/RibbonDegenerateTests.cpp`.
- **Neighbouring GPU quads share their edge bit by bit (#408).** Every quad of a GPU strip computes its own corners. A corner therefore depends on its one point and that point's neighbours only, never on the quad: position, width, Normal and spare direction are the stored bits (points between the points are stored too, #409). Otherwise single pixels between two quads are left out or drawn twice, and more of them the farther the simulation is from the origin. At a fold straight back the two chords are opposite: the quads place the same edge with left and right exchanged.
- **Tight bends (#412).** Where a strip bends more tightly than half its width, the lines across it at neighbouring points cross, and the quads between them turn over and lie on each other (a comb of bright pixels in a ribbon of light). A corner therefore stops where its line meets the line of a direct neighbour, and v is cut with it (`LiberaTopologyStripHeld` / `Across`; CPU twin `heldReach`).
  - Lines are compared along the facing reference (`LiberaTopologyStripFacing`): all sides of a strip are square to it, so along it they cross exactly.
  - A neighbour's direction is read as that neighbour reads its own (`LiberaTopologyStripReach`), otherwise points of Interpolate beside a point of the rule still fold.
  - The corner still depends on its point and points near it only, never on the quad (#408). A corner that is not held keeps its bits.
  - An open strip's end holds nobody; it gives way alone. Otherwise the points before a flying trail's head would move in with every new, still short link. That one quad may keep a small fold.
  - Not chosen: squeezing v (dark holes), a radius smoothed over several points (folds come back), comparing more than direct neighbours (cost). So a sharp corner between a few far points can still fold; Interpolate is the answer.
  - Known: a ribbon nearly as wide as the way between two sharp bends shows small nicks in its outline. Beside the held corners the first full-width corner sticks out past the other leg, and the folded quads used to fill the wedge between. Zigzag of 0.67 m legs, Interpolate with 8 pieces: 0.25 % of the area at 0.6 m width, 0.01 to 0.04 % at 0.5 m and below. Comparing with 2 or 4 neighbours on each side makes it worse (0.49 %, 1.3 %).
  - Test: `Core/tests/Renderer/Ribbon/RibbonBendTests.cpp`.
- **Render View for ribbons** is a roll-free basis from the camera position and its forward (`-camera.back`), up reference Y (Z near the poles), the same in `LbRibbonAdapter` and Unity, so Ribbon Facing (Camera) sees the view position and forward of the frame being drawn.
- **Facing Target** (sprite / model): `Facing` gains mode Target (=3, Target input/parameter): forward = normalize(position − target), Right = Y × forward, Up = forward × Right, falling back to Camera axes when degenerate.
- **Orientations are groups, not presets** (#346, #347; user, 2027-01-01; it replaces the presets that rewired a graph). Flat on Ground, Stretch by Speed and Model Look At are bundled groups of the Render Graph (files in `Editor/Assets/Modules`), beside the author's own; the rest are modes of Facing and Ribbon Facing. Their Size, Position and Rotation have Render Particle as the Default of the pin, so only the outputs need a wire. Nothing rewires a Render Graph. Samples build new graphs with plain nodes (`Tests/TestGraphs.Orientation.cs`), which the tests also take as the picture that the group must give. A group with Ribbon Facing or Tangent inside is offered only in a ribbon (`RenderGraphSchema.RibbonOnly`); that a group has outputs for another renderer is not guessed from names.
- **Connected wins.** Engines never replace a connected Normal / Right / Up / axis with their own facing. `RenderGraphOrientationSummary` lists per orientation slot the upstream nodes, the Render Particle / View / Context values read (including Facing's implicit reads) and the ribbon fallback, MCP `libera_render_graph_orientation` (read only).
- **Matrix lowering skips Render Graphs.** `GraphMatrixLowering` leaves a renderer's child Render Graph alone; `RenderGraphCompilation` lowers it and binds Render View / Render Context rows to host inputs (before, package compilation turned them into constant identity rows inside nested renderers).
- **Samples** `CpuRibbonFaceCamera`, `CpuRibbonFaceTarget`, `CpuRibbonAlongGround` (frozen past assets; #368 made one sample with three ribbons of them).

## Rain and snow (#128 / #94 §4, implemented 2026-12-11)

Weather near the player has many valid set-ups, and the user has not chosen one. So nothing here is a single
"weather mode": each piece is an **independent option** (a node or a plain parameter), and they combine freely. The
values the samples use are **provisional, pending the user's choice**.

| Option | Choices | Where | Default (provisional) |
|---|---|---|---|
| Space | world-space emission around the camera (Camera Anchor → Emitter Matrix) **or** a camera-relative wrap volume (Camera Wrap in the Render Graph) | effect graph / Render Graph | none: pick per effect |
| Follow (Camera Anchor) | Position · Position and yaw · Full rotation; Offset in the anchor's axes | Camera Anchor node | Position |
| Reaction to a jump | anything the graph does with Owner Discontinuity: keep, kill, relocate, burst / prefill, branch on Kind or Distance | ordinary nodes | none (keep) |
| Bounds | Auto (CPU, measured) · Fixed (owner box) · Camera (box at the camera) | renderer Bounds settings | wrap volume: Camera |
| Camera-velocity streaks | next (below) | — | — |

**Camera Wrap** (Render Graph, CPU and GPU renderers): `anchor = view position + Box centre`,
`drawn = anchor + (frac((p − anchor) / size + ½) − ½) × size` per axis; Edge Fade = `saturate(min over axes(size/2 −
|offset|) / fade)`. Why world-axis-aligned and never rotated: turning the camera must not swirl the rain; why draw-time
only: simulation, collision and World Fields keep the simulated position, so the volume stays cheap and deterministic.
It lowers to Render View + MatrixAxes + Fraction math before compiling (`RenderGraphCameraWrapLowering`), so the CPU
evaluator and the GPU register compiler need nothing new.

**Camera Anchor** (effect graph): a matrix from a camera matrix. Position = world axes at the camera; Position and yaw =
forward flattened onto the ground (looking straight down: the camera's Up flattened; both degenerate: +Z), world up,
no pitch or roll (pitch/roll would tilt a volume of falling rain); Full rotation = the camera's axes. Lowered to
ordinary math (`CameraFollowLowering`).

**Bounds with the wrap** (decision): a wrap volume's drawn positions are always within the box around the camera, so
its bounds are that box. New mode **Camera**: centre and half size relative to the drawing view's position, world axes,
package `{"mode":"camera","center","extent","padding"}`; engines place it at their render camera every frame. Auto
stays valid on CPU (measured after the Render Graph, so it already sees wrapped positions); Fixed with a Camera Wrap is a
compile error (the owner box never contains a camera-following volume).

### Owner discontinuity (general, not only weather)

A cut may stay in place or jump anywhere ("meanwhile, elsewhere"); only the game knows. The same happens when an owner
switches (camera 1 → camera 2, hand bone → head bone) or teleports. So there is one **generic signal** with no built-in
policy:

- **Game I/O** (additive, no new C ABI): four reserved input properties declared when the effect has an **Owner
  Discontinuity** node: `__LFX_DISCONTINUITY` (1 on the frame, else 0), `__LFX_DISCONTINUITY_KIND`,
  `__LFX_DISCONTINUITY_PREVIOUS` and `__LFX_DISCONTINUITY_NEXT` (Matrix, effect space; they keep the last report).
  Engines set them with the existing `libera_spawnable_host_set_game_property`.
- **Game API**: Report Owner Discontinuity (previous, new, kind) and Report Owner Jump (kind) on the effect component
  (Blueprint, C#, GDScript). Kind ≥ 0 is the game's own (for example 0 same place, 1 far away).
- **Auto-detect in the glue**, per effect, each switchable: re-attached to another parent (Kind −1), moved further than
  Teleport distance in one frame (Kind −2, off by default), the Game camera cut (Kind −3, previous / new = camera).
- **Graph**: the node outputs Then (signal), Happened, Kind, Offset (new − previous position), Distance, Delta Matrix
  (new × previous⁻¹), Previous and New Matrix. Reactions are ordinary nodes: Then → an Emission's external Burst
  (prefill); Happened → a particle Float input that zeroes Life (kill) or adds Offset / Transform Point by the Emitter
  Delta Matrix (relocate), gated by Step Delta > 0 so particles born this step are spared; Step / Compare on Distance
  or Kind to branch.
- **GPU particles** (done): besides the Emission burst, the GPU Particle has Discontinuity inputs (Happened, Kind,
  Distance, Offset, Delta Matrix; `GpuDiscontinuityLowering`). Spawn / Update read them as uniforms
  `discontinuity`, `discontinuityKind`, `discontinuityDistance` (slots 24-26), `discontinuityOffset` (27) and
  `discontinuityDeltaMatrix` (a Matrix, #182; the compiler lowers it to `discontinuityDeltaRow0..3`, slots 28-31). An unconnected input whose uniform the program reads is wired to an Owner
  Discontinuity node; a connected one wins (the snow's far-jump gate). After matrix lowering the values are composed into
  six FloatX4 rows (row 0 = Happened, Kind, Distance; row 1 = Offset; rows 2-5 = Delta Matrix, identity when unwired)
  listed in the render configuration, `gpuDiscontinuity` {nodeId, rowNodeIds[6]} (effect-package playback only). Engines read the six
  effect values each frame and write them to rows 4-9 of the GpuParticle module's `FieldMappings` buffer, after the
  four rows of Scene Depth (`LiberaGpuDiscontinuityRow()`; the buffer holds 28 rows: then come five #182 Emitter Delta rows, eight #437 birth rows, and five #632 rows for the Emitter Delta of Spawn; always six rows, zeros + identity
  when the effect has none). They share FieldMappings rather than adding a buffer, which keeps the kernel at 5 SRVs and
  4 UAVs (docs/design/limits-and-costs.md). Born-this-step: Update ages a particle by dt before its
  packet, so a newborn has `Age == dt`; programs gate with `greaterthan(@Age, dt)`. The test graph `TwinFixtures.GpuCameraDustAhead` wires the anchor's change (Camera Anchor(New) × Camera Anchor(Previous)⁻¹) into
  Delta Matrix; on a jump frame that equals the CPU twin's emitter delta. It and the sample
  `GpuCameraSnowFollow` are the GPU twins of the CPU samples (`--camera-weather` checks the rows from the native host against the CPU
  reaction).

Pattern matrix (which combination suits what):

| Use | Space | Follow | On a discontinuity | Bounds |
|---|---|---|---|---|
| Near rain / dust that must never run out | wrap volume | — | nothing (always around the camera) | Camera |
| Snow you can watch settle, world-locked flakes | world emission around the camera | Position | same place: keep; far: kill + burst (sample) | Auto |
| Motes ahead of the view, a vehicle's spray | world emission ahead | Position and yaw | relocate by the emitter's change (sample) | Auto |
| Screen-locked overlay weather (cockpit glass) | world emission | Full rotation | relocate | Auto |
| Rain splashes on the ground | world-space particles + Scene Depth collision (W7c) | Position | keep | Auto |
| Distant rain sheets | large Direct Draw quads or a second wrap volume with a big box | Position and yaw | nothing | Camera |
| Effect on a character that teleports | owner-attached | — | Kind / Distance → kill + burst | Auto |

Samples (`Editor/Assets/Samples`, frozen in past assets): `CameraRainVolume`, `CameraSnowFollow`, `CameraDustAhead`.

**Next: camera-velocity compensation.** Streaks drawn with Facing (Velocity) use the particle's world velocity; seen
from a fast camera, rain should stretch by `velocity − camera velocity`. The Render View has no velocity today. Plan:
the engines feed the previous frame's view matrix next to the current one (a reserved projection-like property per
view); Render View gains a Camera Velocity output (Δposition / Δt); a sample subtracts it before Facing. Independent of
the options above.

## Drawing per view (#128, implemented 2026-12-11)

Simulate once, draw per view: split screen, several cameras and VR share one simulation step; only what depends on
the view is evaluated again.

**Rules** (`Core/include/liberafx/engine/Renderer/LbRenderViews.h`, the same in every engine):

- A camera with no view list draws `Game` only. A camera with a list draws exactly the views it names (`Game` may be
  one of them). Names are case-sensitive; separators in a list are `,` `;` and white space.
- A camera's views are its tags plus every view an effect maps it to (`SetCameraView`).
- In a frame a view is a number, not a text (`LbSharedName.h`, #593). Unity makes its lists of cameras again only after a list or a
  mapping changed (#388); an effect that maps no camera is not asked when it starts or ends. `LiberaFxRenderViews.Views` gives a copy:
  set it to change the list.
- A scope (effect root or Spawnable Group) draws only into cameras that draw its `renderView`. A view no camera draws
  is drawn nowhere and logged once (after 5 s without a camera).
- The scope's view-dependent parts (Render Graph `Render View` rows and projection, ribbon Camera facing, Camera
  Wrap, Camera bounds) evaluate for the camera that draws its view: for `Game` the effect's Game camera, for another
  view the camera mapped to it, else the first tagged camera.

**The view of a play (#580).** Split screen asks for "this one to that player only", which the author of an effect cannot know. The game sets a view
name on the component or node before Play (`RenderView`, Godot `render_view`), and it takes the place of `Game` in that play:
`render_views::ofPlay(scopeView, playView)`, in C `libera_render_view_of_play`. A scope whose author named another view keeps it.

- It is one name and no list of cameras: a list would be a second way to say which camera draws what, with its own answer for cameras that come and go.
  "All but these" is a name on the others.
- Each engine reads it where it reads `renderView`, once for a play, so every filter, bounds box and camera below works without knowing of it, and an
  effect that does not use it costs nothing. A change while it plays would have to move each renderer, and no one has asked for it.
- The Game camera of such a play (`__LFX_CAMERA`, Camera Anchor) is the first camera of the chosen view, unless the game gave the effect a camera.
- Godot did this already for an effect in a View Place (#125), whose name wins over the one of the game.
- A slot is drawn by a pass for each camera. Unreal tests the token there; Godot's pass has no cull mask, so `render_views::layersOf` keeps which layers
  a camera was given.

**Tagging a camera.** Unreal: the **Libera Render Views** component (`Views`) on the camera's actor; a player view
finds it through the view's `ViewActor`, a Scene Capture view through its render target (below). Unity: `LiberaFxRenderViews` (`Views`) on the `Camera`. Godot: the camera joins the group
`libera_view_<Name>`. In all three, `SetCameraView` also tags the camera.

**Per engine.**

| | Filter | Evaluated per view | Evaluated once per step (for the scope's camera) |
|---|---|---|---|
| Unreal | One `FPrimitiveComponentId` token per view name; the world view extension's `SetupView` adds the tokens of every view a `FSceneView` does not draw to `HiddenPrimitives`; CPU proxies test it in `GetViewRelevance`, the GPU pass and Post Process skip the view | GPU particles (sprites, models, metaballs, topology ribbons: the render-graph pass runs per `FSceneView`), Post Process | CPU sprites, models, metaballs, ribbons; GPU model writes |
| Unity | `LiberaFxRenderViewFilter.Draws(camera, view)` in the per-camera submission (`IsVisibleTo`), the GPU per-camera hook, Render Texture slot passes and Post Process | GPU sprites, models, metaballs (`DrawBillboards` per camera), Post Process | CPU sprites, models, metaballs, ribbons, GPU ribbons |
| Godot | Visibility layers: a Framebuffer draw of a non-`Game` view carries only that view's layer (bits 29–32, after the slot layers); tagged and mapped cameras get the bit in their cull mask | Post Process (root view's camera) | everything else (one bake per advance) |

**Unreal: which Scene Capture a view is.** A Scene Capture's `FSceneView` has no `ViewActor` in 5.7
(`USceneCaptureComponent::GetViewOwner` returns null) and its `State` is null unless the capture keeps rendering
state (`bCaptureEveryFrame` / `bAlwaysPersistRenderingState`), so neither identifies it. Its view family's
`RenderTarget` does: every capture path passes the capture's `TextureTarget` resource (2D, main-view resolution,
orthographic tiling, per-face cube), and two captures that write one target would overwrite each other anyway. So
`SetupView` takes the tagged actor whose capture renders into `View.Family->RenderTarget`. Location is no identity:
two captures at one place (split screen, a mirror or minimap at the camera) would both match the first tagged one, so
an untagged capture would draw the tagged one's views. It only breaks ties between tagged captures that share a
target, and picks the cube capture for the cube path that renders faces into a temporary target (when no capture in
the world owns the family's target). `Tests/Engines/render_views.py` places both captures at the same point on purpose.

Sort / draw order needs nothing per view: every engine sorts translucent draws per camera already (#130).

**VR / stereo: the shared centre.** Both eyes are views of one camera. Camera-facing sprites and ribbons face the
**centre** of the eye pair by default (`render_views::stereoCentre`: mean position, normalized summed forward, up
re-orthogonalized, handedness kept). Reasons: one evaluation serves both eyes, so the stereo pair shows the same card
and its depth stays consistent (per-eye facing gives each eye a slightly different card, which reads as a shimmer at
close range); CPU geometry is baked once per step anyway; Unity and Godot XR cameras already present the centre.
Unreal can face each eye where the pass already runs per view (GPU particles): `Libera.RenderViews.StereoFacing 1`.

**Limitations.** Godot keeps `Game` draws on their nodes' layers, so a view camera also sees `Game` effects unless its
cull mask leaves those layers out; at most four non-`Game` views per process (a fifth draws into `Game`, logged).
Decals filter per view in Godot only, the lights of the engine nowhere. In Godot a layer of a slot (models, ribbons, metaballs) is one picture of
all its draws for a camera, so it does not filter per view. The columns
"Evaluated ..." of the table above are the state before #285: now sprites, models, ribbons and metaballs that depend on
the camera are evaluated for each camera that draws them, in every engine, and only decals and Render Texture slots for
one camera per scope (below).

## Per-view evaluation (#285, design 2026-12-17)

**Problem.** "Simulate once, draw per view" holds for the view *filter* (which scope draws into which camera), but the
view-dependent *values* are evaluated per view only on some paths (table in "Drawing per view"). When two cameras draw
the same view (split screen with two `Game` cameras, a mirror, a second player), CPU geometry and everything in Godot
use the first camera's evaluation for both: camera-facing sprites and ribbons face player 1 in player 2's half,
Camera Wrap wraps around player 1, sorting is player 1's order, the LOD fade is player 1's. The split-screen and LOD
tests checked the filter (which draws appear where), not two cameras on one view.

**Goal.** Every value that depends on the camera is evaluated for the camera that draws it, in every engine, on CPU
and GPU, for sprites, models, decals, ribbons, metaballs and topology. Simulation, and everything that does not read
the camera, still runs once per step. One view must not get slower (ms per frame); the cost of a second view is
measured and reported.

### What is view-dependent

The per-view inputs (the "view block"; one per camera that draws the scope):

| Input | Read by |
|---|---|
| Render View matrix rows (LFRG source `ViewRow`, GPU render uniforms 13-16) | Render View node, Facing (Camera), Camera Wrap, camera-relative math |
| Projection (`ViewProjection`, uniform 23) | Render View Projection, orthographic facing, screen-size math |
| Ribbon camera facing | strip side vector (`LbRibbonFrame`, ribbon facing 1 / 2) |
| Particle sort View Depth / Distance (`LbParticleSort`) | draw order inside a draw |
| Camera bounds | bounds of view-relative effects (Camera Wrap, camera anchor) |

A draw is **view-dependent** when its compiled graph reads any of these (`RenderGraphProgram::readsView()`,
`readsLodFade()`; ribbon facing Camera; sort mode View Depth / Distance). The compiler
writes one flag per draw into the package (`viewDependent`, with the reasons as bits, also in statistics and MCP).
A draw that is not view-dependent is correct when evaluated once, so nothing changes for it — this is most models,
decals and metaballs today.

### Where the view-dependent part runs

Rule: **a view-dependent draw is evaluated on a GPU chain that runs once per camera that draws it.** CPU geometry is
never rebuilt per camera. The GPU chains already exist and already take the view as uniforms:

| Renderer | Chain (exists) | Per-camera change |
|---|---|---|
| Sprites, GPU | gpu-render-graph → sort → sprite instances | Unreal: already per `FSceneView`. Unity: already per camera. Godot: run per viewport (below). |
| Sprites, CPU | the same chain (#151 fix 2b: CPU sprites go through the GPU sprite path in all three engines; `CpuSpriteGpuProgram`) | Unreal: today it runs in the GPU Scene update with the CPU evaluator's one view, into a compute-written instanced primitive; it moves to the per-`FSceneView` pass the GPU sprites use. Unity: `LiberaFxCpuSpriteGpu` runs per camera like `DrawBillboards`. Godot: per viewport. |
| Sprites, CPU, no GPU lowering (`gpuRenderFallback`) | — | today 0 of 91 shipped sprites; see open question 2 |
| Ribbons, GPU topology | GpuTopologyRender Measure / Evaluate / Frame | Unreal: already per view on a transient copy. Unity, Godot: today once per step in place; move to per camera on a transient copy (the Unreal rule). |
| Ribbons, CPU (particle ribbons, Direct Draw ribbon cards, Field / Point Set topology on CPU) | — | the CPU builds the strip once (positions, widths, colours, tangents, view-independent graph outputs); the camera-facing side vector and any view-reading graph part move to the GPU: either the engine ribbon vertex shader computes `side = normalize(tangent × toCamera)` from the per-view camera constant, or the strip is uploaded and drawn through the GPU topology ribbon chain. See open question 3. |
| Models, decals, metaballs, CPU | GPU model chain (GPU models, `GpuSpriteInstances`'s model sibling) | only when view-dependent (rare): lowered like CPU sprites (`gpuRenderGraph` on the draw) and drawn through the GPU model chain per camera. |
| Post Process | already per view | unchanged |

**Godot.** Godot has no per-camera hook in the main pass today; everything is baked once per advance. Plan: a
`CompositorEffect` on each viewport that draws LIBERA FX (callback before the transparent pass) runs the per-camera
part of the chains with that viewport's camera (`RenderSceneData` gives the camera transform and projection) and
writes the instance buffer the MultiMesh / mesh draw reads. Viewports render one after another on the render thread,
so one shared output buffer per draw is overwritten per viewport before that viewport draws it. To be proved in a
prototype first (open question 4).

Existing alternative found while preparing the prototype: Godot already draws per camera group for #249 (LOD Fade
per view, `Gpu/LiberaFxGodotGpuViews.cpp`, quality-lod.md §8.2.8). Every 3D camera that renders owns one bit of the
reserved LOD view layers (`Render/LiberaFxGodotLodViews.h`: default layers 13..20, up to 20 cameras' worth with the
project settings); while cameras disagree, each further group gets a variant node with its own MultiMesh and instance
resources, shown to that group's layer bits only, and `present` runs the Render Graph and the instance pass once more
per group. A view-dependent draw can use the same variants keyed per camera (its view rows, projection, LOD fade and
exposure), at advance time on the main RenderingDevice: no compositor ordering question, no write into a buffer from a
render callback, tested by `lod_view_smoke`. Cost per extra camera: one Render Graph + sort + instance pass and one
more instance buffer; limit: the reserved layer count (8 by default).

**Custom engines (C ABI).** The ABI already gives the draw's `gpuRenderGraph` and `libera_render_graph_set_view`. Add
`libera_render_description_draw_view_dependent(draw)` (the flag and reasons) and document: a view-dependent draw is
evaluated once per camera (`set_view` then evaluate, or the GPU chain per camera); a draw that is not can be evaluated
once and shared. The minimal adapter gets a two-camera test.

### Compiler split (stage 2, only if measured)

Stage 1 runs the whole per-particle graph per camera on the GPU. That is correct and costs nothing for one camera.
If the two-camera increment is large, stage 2 hoists the view-independent part of the graph: every node whose inputs
do not reach a per-view input is evaluated once per step, its results stored per particle, and only the remaining
nodes run per camera. The split is a general compiler transformation over the graph (dependence on the view inputs),
the same for every node: no node patterns get special treatment.

### Interactions

- **VR / stereo.** The eye-pair centre stays the default (one evaluation for both eyes, see "VR / stereo"); the
  per-camera chain makes per-eye facing available in every engine, still opt-in (`StereoFacing`).
- **#265 (cross-effect draw batching).** A batched draw is evaluated per camera as one draw (the batch's row table per
  camera); members culled for a camera are left out of that camera's pass. Both issues touch the Unreal per-view pass;
  the order of landing is open question 5.
- **#265 constraints (from its implementer).**
  1. The batch key holds View / ViewToken, LodFade, tier and projection. Per-view outputs either stay in the key (one
     batch per view) or move into per-member segment data; `GpuRenderGraphBatch` already evaluates each member with
     its own view rows (segments 0-3).
  2. Members carry one frame each. A draw that yields one frame per view becomes members keyed (draw, view), or
     batches are built per view, as LOD-fade variants are today (LodToken / FadeToken / Slot draws are not batched).
  3. The batch sort uses the first member's camera and the centroid of member anchors; keep that per view.
  4. Per-member culling (#135) uses the frustums noted in `SetupView` (`LiberaCpuSpriteBatches::NoteView`); the
     per-view pass reuses that hook and adds no other.
- **#254 (visibility skip).** Unchanged: a scope is built while some camera draws it; the per-camera part runs only for
  cameras whose filter and LOD band draw it.
- **#284 (exposure).** Not an input here: the material takes the exposure out, for each view by itself (fluid-3d.md §5.3).
- **Bounds.** Bounds of a view-dependent draw cover every camera that draws it (union of the per-camera boxes).

### Cost rule and measurement

- One camera: the same number of passes as today (ms per frame not slower), measured on the samples and the fountain
  benchmark in all three engines.
- Two cameras on one view: report the increment per engine (ms per frame), and per renderer kind, on a quiet machine.
- Statistics: per frame, how many draws ran per camera and how many were shared (`viewDependent` false).

### Tests

- All three engines, CPU and GPU systems: two cameras on the `Game` view (split screen, opposite sides of the
  effect). Per camera: camera-facing sprites' normals point at that camera; ribbon sides are perpendicular to that
  camera's direction; Camera Wrap wraps around that camera; View Depth sort is back to front for that camera; LOD fade
  is that camera's. Read back per camera (captures as in #279).
- A draw that is not view-dependent is evaluated once (statistics counter).
- One-camera pixels unchanged against batch/8 (captures diff).
- Minimal adapter (C ABI): two cameras, per-camera evaluation of a view-dependent draw.

### Decisions (coordinator, 2026-12-17)

1. The flag is explicit data: `viewDependent` with reason bits per draw in the package (contract first).
2. A view-dependent draw whose graph cannot be lowered to the GPU is a compile error naming the node, and the editor
   marks that node unusable in that renderer context (node-availability rule: red frame). No per-camera CPU fallback.
3. CPU ribbons: the camera-facing side vector is computed in each engine's ribbon vertex shader, from one shared
   helper (.lsl, mirrored by Core for tests) so the facing math is the same everywhere. Drawing every ribbon through
   the GPU topology chain stays with #155.
4. Godot: prototype the per-viewport `CompositorEffect` first; report if it cannot work.
5. Order: compiler flag, C ABI, Godot and Unity first; the Unreal move of CPU sprites into the per-`FSceneView` pass
   after #265's Unreal part lands.

### Status (2026-12-18)

- **Unreal.** A view-dependent draw has one instanced primitive per view while several views draw it
  (render-graph-compute.md, "Unreal per view"; `LiberaDrawViews.h`), CPU and GPU, sprites and models. One view: the
  primitive of before. Test: `Libera.Runtime.PerView`; ms per frame: `Libera.Runtime.Benchmark.PerView`.
  The copies share one bounds download ring and update it in one graph, so a ring slot counts as finished only once its
  copy was recorded and done on the GPU (`LiberaGpuAsyncReadback.h`, #306: the engine's `IsReady()` still answers for the
  copy before, and queuing a slot twice crashed the editor; stress run: `Tools/Stress-UnrealReadbacks.py`).
- **CPU ribbons, every engine.** Trail history, topology and the strip's points are built once. A ribbon that faces the
  camera or whose Render Graph reads it gets one strip per camera from those points: `Geometry::buildView(camera, mesh)`,
  C ABI `libera_ribbon_adapter_build_view` (up to `LIBERA_RIBBON_MAX_FURTHER_VIEWS` = 15 cameras besides the first).
  Unreal: one ribbon primitive per view (`FLiberaRibbonRenderer::UpdateGroups`); Unity: one mesh and submission per
  camera (`LiberaFxRibbon.Views.cs`); Godot: one instance per camera on its layer (`LiberaFxGodotRibbonViews.cpp`). This
  replaces decision 3 below (the side vector in each engine's ribbon vertex shader): user materials need no shader change.
- **CPU metaballs, every engine.** A metaball whose Render Graph reads the camera is evaluated and meshed on the CPU once
  per camera, and compiles (it was a compile error before). Meshing is the expensive part, so a second camera costs about a
  second metaball; one that does not read the camera is built once.
- **LOD Fade** is read by the material as a per-view constant (quality-lod.md §8.2.9), never by the Render Graph.
- **C ABI.** Besides the ribbon call above nothing more was needed: `viewDependent` says which draws to evaluate per camera,
  `libera_render_graph_set_view` takes each camera, and the sort takes the same view. Example and test:
  `liberafx_minimal_adapter --two-cameras` (`liberafx_minimal_adapter_two_cameras`); for custom engines: docs/site/custom-engine.md.
- **Limits.** At most 16 views get their own evaluation in Unreal, and as many as there are reserved LOD layers in Godot. A
  Render Texture slot is one texture for every view. A decal follows one camera (below).

### Decals follow one camera (user, 2026-12-19; built 2026-12-22)

A decal is one engine object (Unreal decal component, URP Decal Projector, Godot decal) that every camera draws, so it
cannot have a place per camera. A decal whose Render Graph reads the camera is allowed, on the CPU and the GPU: it is
evaluated once, for the scope's camera (the CPU one was a compile error before). In Unity that is `LiberaFxEffect.ResolveEffectCamera`
(#566: the override, the screen's game camera, a camera into a texture), asked through `LiberaFxRenderViewFilter.EffectCamera`, which
also serves CPU cards under a Render Texture slot. Scene Depth captures the same camera; all effects share its one picture. To make that visible:

- **Editor.** The Decal Renderer card and the Inspector show a note (`GraphNodeViewModel.CardNote`, text
  `Camera.PerView.DecalOneCamera`): no red frame, not in Problems. `libera_graph_status` returns it under `notes`.
  `CpuParticleCompilation.DecalCamera` decides it.
- **Runtime.** A warning, once per run, when more than one camera draws such a decal: Unreal `LiberaDrawViews::WarnDecal`,
  Unity `LiberaFxLodViews.WarnDecalCameras` (the editor's Scene view does not count), Godot `lod_views::warnDecalCameras`.
  Only cameras that drew in the same, most recent frame count (Unreal: round of views). The render data per camera remembers
  a camera for longer, so a camera that takes over from another would give a wrong warning, and the only one of the run.
  Unity's decals note the cameras themselves: they are the pipeline's objects, without a LIBERA FX submission.
- **Tests.** `per-view-decal.lfxp` and `per-view-gpu-decal.lfxp` in `Libera.Runtime.PerView` and `LiberaPerViewVerification`,
  what every camera sees in `Tests/Engines/per_view.py`; the warning and a switch of cameras in the first and the last, and in Unity in
  `LiberaDecalCameraVerification` (play mode: it needs real frames); `DecalRendererTests` for the compiler and the note.

### Status (2026-12-17)

- **Package and ABI.** `viewDependent` bits on every CPU draw (sprite, model, decal, metaball, ribbon), every GPU
  renderer binding and every GPU topology (ribbon) draw; Core reads and checks them (0..31, since 2026-12-18 0..15
  without LOD Fade: Sort 4, RibbonFacing 8; a bit that does not fit the draw is refused with "compile it again", so a
  package with the old values is never misread); C ABI
  `LiberaDrawInfo.viewDependent` (344 bytes), `LiberaGpuRendererInfo.viewDependent` (296),
  `LiberaGpuTopologyInfo.viewDependent` (384), `LIBERA_VIEW_DEPENDENT_*`. Render Graph inputs that reach no Render
  Output slot do not count (the default metaball graph's unconnected Render View).
- **Compile error.** A CPU sprite or model whose bits include view rows, projection or a View Depth /
  Distance sort and that cannot run on the GPU fails to compile with its name and
  the reason; the editor frames it red with the same text (`CpuParticleCompilation.CameraProblem`).
- **Godot.** CPU sprites on the GPU chain, GPU sprites / models and GPU ribbons whose Render Graph reads the camera get
  one copy per rendering camera on that camera's LOD view layer bit (the #249 / #258 copies, keyed per camera), each
  evaluated and sorted with its camera's view rows and projection. One camera: no copy. Copies are culled by their
  box, never ignore-culling (which also skips the cameras' layer test). A camera past the reserved layers is logged
  once and counted (`get_statistics()["cameras_without_view_layer"]`, overlay, limit `godot-camera-view-layers`).
  Test: `Tests/Engines/per_view.py` (two cameras, zero pixels of the other camera's colour).
- **Unity.** CPU sprites on the GPU chain and GPU ribbons build one copy per camera group (`LiberaFxLodViews.CameraGroups`);
  submissions are filtered per camera. The sprite copies of one camera batch across effects (#307, draw-batching.md), and a
  card's copies draw the particles its first camera's build read, so a second camera reads nothing again (#303).
  Tests: `LiberaPerViewVerification`, `LiberaSplitScreenVerification` (the work per camera, counted).
- CPU ribbons and metaballs: done 2026-12-18 (above).

### The second view (#303, 2027-01-02)

The question was whether the second view's Render Graph and sort dispatches can go in one pass for all effects, not one set for each effect.
**They do, since the shared stages of #336** ([gpu-small-systems.md](gpu-small-systems.md)). The figures that opened the question (Unreal, 16 effects of GPU
particles, two views: 5.86 to 8.48 ms) were taken two days before those.

| GPU sprites and models | The dispatches of a second view | Read in |
|---|---|---|
| Unreal | A view's copy is a pending write like any other. The first scene write of an update builds all pending ones of its scene in shared passes, up to 65,536 instances a group and 16 dispatches a pass, whatever view they are for | `TakeLiberaGpuInstances`, `FLiberaGpuStages` |
| Unity | The first system that a camera calls does the stages of every system that draws for it, so a second camera costs one wait a stage, not one an effect. The cameras cannot share: the instance buffers are written again for each | `LiberaGpuDrawStages` |
| Godot | Compute lists for each effect and camera; the engine orders them by what they depend on | `recordViewVariants` |

**Found in Godot, and changed:** a draw that reads the camera ran its Render Graph once too often when two cameras drew it: for its own camera, for the
second, and for its own again, so that later passes read the right rows. Now the further cameras run first and the draw's own camera last, so two
cameras are two Render Graphs, not three. One camera does exactly the work of before.

**What a second view still pays,** and why it stays:

- The Render Graph, the sort and the instances of each effect run again: they depend on the camera.
- CPU ribbons and metaballs that read the camera are built again on the CPU, and a GPU ribbon's points in compute. These are not in the stages. With 16 CPU
  ribbons Unreal paid 1.3 ms more for two views after #285.
- The engine's own work for the further view: 0.95 ms in Unreal with no effect at all.
- Working out once what does not depend on the view ("Compiler split" above) is the only step left that would take work away. The shared passes came
  first; it is worth a look only if the timing below still shows a large second view.

**Not proved yet:** the time. `Libera.Runtime.Benchmark.PerView` times one and two views; `-LiberaStagesApart` takes the stages away, so the same build
gives both sides. Its output also counts the passes, and it fails when a second view brings passes for each system. For Godot,
`second_view_smoke` counts the Render Graphs with one and two cameras.

### Open questions (answered above)

1. Name and storage of the flag: `viewDependent` with reason bits per draw in the package (recommended), or computed by
   Core at load from the programs.
2. A view-dependent CPU sprite whose graph cannot be lowered to the GPU (`gpuRenderFallback`): compile error naming the
   node (recommended: no silent single-view fallback), or per-camera CPU evaluation of only the Render Graph outputs.
3. CPU ribbons: compute the camera-facing side in each engine's ribbon vertex shader (small change, three shaders),
   or draw CPU strips through the GPU topology ribbon chain (one path for all ribbons, larger change).
4. Godot per-viewport hook: `CompositorEffect` per viewport (recommended, to prototype), or one MultiMesh instance per
   camera with its own visibility layer (limited by the free layer bits).
5. Order with #265: land the per-camera pass first and let #265 batch inside it, or the reverse.

## Later stages

2. UI layer drawing (#125: Unreal UMG / Composure, Unity overlay camera, Godot CanvasLayer); per-view drawing itself is done ("Drawing per view").
3. Spawn Distance history reset on cut (camera-relative volumes: done, "Rain and snow" above).
