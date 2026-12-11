# Camera views (#94, RC pillar)

Status: design, 2026-12-10; updated 2026-12-11. Stage 1 (named views in the package and the engines' feed) is being implemented. The projection through the runtime's camera entry points (#124) is implemented. #127 implemented the render view per scope (stage 2, package and fallback only), common Facing / Orientation, and the Particle Ribbon Render Graph.

## Why before RC

Today an effect reads one camera: the reserved Game I/O properties `__LFX_CAMERA` (Matrix) and `__LFX_CAMERA_VALID`. If "one camera" stays in the runtime contract, split screen, VR, a menu camera and per-view facing cannot be added later without breaking packages and engine glue. The contract becomes **named views**.

## Views

- A **view** is a named camera the engine supplies every frame: `Game` (the player's camera, what exists today), `Menu` (a virtual screen-locked camera), or a user name (letters, digits, `_`, up to 32).
- Per view the engine supplies, at the same update point as the Owner Matrix (after the game has settled its cameras, before the effect steps):
  - `matrix`: the view's world transform (row-major 4x4, effect space after coordinate conversion),
  - `valid`: 1 when the view exists this frame,
  - `projection`: Float4 = (mode 0 perspective / 1 orthographic, vertical FOV in radians or orthographic height in metres, aspect, near),
  - `cut`: 1 on the frame the view jumped (camera cut or teleport), else 0. Blends are not cuts.
- Reserved property names: the `Game` view keeps `__LFX_CAMERA`, `__LFX_CAMERA_VALID`; it adds `__LFX_CAMERA_PROJECTION`, `__LFX_CAMERA_CUT`. Another view `V` uses the same names with `.V` appended (`__LFX_CAMERA.Menu`, …). The engines feed only the names a package declares.

## Authoring

- **Current Camera** gets a `view` parameter (default `Game`) and two more outputs, Projection and Cut. Several Current Camera nodes may exist when they read different views; two nodes on the same view are one error, as today.
- **Render view** (per package scope, #127): which view draws the scope's renderers (default `Game`). Facing, sorting, size scale and the screen-size LOD measure use the drawing view.

## Engines (stage 1: feed)

| Engine | Game view | Menu view |
|---|---|---|
| Unreal | player camera manager (as today) | a menu camera on the spawnable component: orthographic or perspective, screen-locked, identity transform at the screen centre |
| Unity | Camera.main (as today) | as Unreal, configured on the component |
| Godot | the viewport's active camera (as today) | as Unreal, configured on the player |

Cut: the engine sets `cut` when its camera reports a cut (Unreal `bGameCameraCutThisFrame`) or when the view moved farther than a threshold in one frame (Unity, Godot: configurable, default 10 m).

## Projection through the runtime (#124, implemented 2026-12-10)

The drawing camera's projection reaches every camera entry point of the runtime, in the same Float4 layout as `projection` above:

- **Render Graph**: `RenderGraphEvaluator::setView(cameraToWorld, projection)` and `libera_render_graph_set_view(graph, cameraToWorld[16], projection[4])` take it in effect space (orthographic height and near in metres). `renderProjectionFromHost` converts a host projection (lengths in host units). Invalid values (perspective FOV outside (0, π), height, aspect ≤ 0, near < 0) return InvalidArgument; non-finite ones NonFinite. Without a call the default is perspective, 90° vertical, aspect 1, near 0.1 m.
- **Render View** has a **Projection** output (LFRG input source `ViewProjection` = 4; GPU render uniform 23 / gpu-render-graph constant `ViewProjection`). Billboards that take their axes from the Render View matrix are already right for orthographic cameras.
- **Post process**: `libera_spawnable_host_post_process_entries(host, cameraToWorld[16], projection[4], …)` takes the host projection. Orthographic cameras now get Screens: the screen falloff and the blur centre use the orthographic height instead of the frustum.
- **Ribbons**: camera-facing strips face the camera position under a perspective camera and the direction toward the viewer (-Forward) under an orthographic one (ribbon facing 2; GPU topology `Camera.w = 0`).
- **Engines**: Unreal reads the view's projection matrix (GPU renderers, post process) or the camera override / player camera manager / editor viewport (CPU renderers, ribbons; its horizontal field of view becomes vertical). Unity reads `Camera.orthographic`, `fieldOfView`, `orthographicSize`, `aspect`, `nearClipPlane`. Godot reads `Camera3D` projection, fov / size (with keep_aspect), near; a frustum camera counts as the perspective with the same near-plane height.

## Render attributes, facing and render view (#127, implemented 2026-12-11)

- **Attributes.** Particles carry **Rotation** (Float, roll in radians, default 0) and **Orientation** (Float4 quaternion x, y, z, w, default identity). CPU particles store them in compiler-assigned custom channels only when a stage writes them; each system records the two channel indices after its Draw Matrix rows (`0xffffffff` = not stored). On GPU, Rotation is the built-in roll and Orientation is the reserved Float4 custom attribute `Orientation` (identity when not declared). `gpu-render-graph@3` reads custom attributes from the particles' CustomData; UE, Godot and Unity bind it.
- **Render Particle** outputs Rotation and Orientation (`RenderParticle` / `LiberaRenderParticle` are 160 bytes). The evaluator normalizes Orientation (zero = identity).
- **Render Output stays the same.** Facing is authoring, not contract: **Facing** (Camera / Velocity / Axis), **Roll Axes** and **Orient Axes** lower to vector math before compilation, so the CPU VM and the GPU register compiler draw them alike. Default sprite graph: `Facing (Camera) → Roll Axes (Rotation)`; default model graph: `Orient Axes (Draw Matrix × Orientation)` on CPU and GPU.
- **Render view per scope.** Every package scope (effect root, each Spawnable Group) carries `renderView` in its render configuration (absent = `Game`; letters, digits, `_`, up to 32). Inspector cards on the root and on Spawnable Groups; MCP `libera_render_view` / `libera_render_view_set`. Engines draw only `Game`: another name draws as `Game` and is logged once (UE `LogLiberaRenderView`, Godot `push_warning`, Unity `Debug.LogWarning`).
- **Particle Ribbon Render Graph.** Ribbon renderers (Direct Draw cards, CPU particle ribbons, Field / Point Set topology ribbons) evaluate the Ribbon contract per point: Position, Width (the X lane of slot `size`; the slot id stays `size` so frozen past assets compile), Color and **Normal** (Direction; nonzero = the ribbon's surface normal there, a twist; zero keeps the ribbon's Facing). Topology strip points are evaluated in effect world (identity context) after Width multiplier and Tint. GPU particle ribbons accept only the default graph until the GPU ribbon builder evaluates graphs.
- **External Properties to GPU Spawn / Update** (step 8): not shaped before RC. Packages only reserve a top-level `properties` member (see [Format versions](format-versions.md)).

## Ribbon facing and orientation presets (#128 = #94 §2–§3, implemented 2026-12-11)

- **Tangent attribute.** `RenderParticleAttribute::Tangent = 12`; `RenderParticle` / `LiberaRenderParticle` / Unity `NativeRenderParticle` grow to 184 bytes with `double tangent[3]`. Only ribbon hosts fill it: `libera_ribbon_tangents(points, count, out)` gives the unit strip direction per point (central difference, one-sided at the ends, a duplicate point takes its predecessor's tangent, a single point zero). The shared `LbRibbonAdapter` (UE, Godot) and Unity's `LiberaFxRibbon` compute it per strip before the Render Graph runs. The evaluator transforms it like Velocity (draw matrix) and normalizes it. A non-ribbon Render Graph reading Tangent is a compile error (CPU); the GPU Render Graph compiler rejects it.
- **Ribbon Facing node** (`RenderRibbonFacing`, cpuRender): mode Camera / Target position / Fixed axis; inputs Position, Tangent, Target, Axis, Twist; outputs Normal and Width Direction. It lowers to vector math (`RenderGraphOrientationLowering`): `d` = camera position − position (orthographic: −view forward) / target − position / axis; `n = normalize(d − (d·t)t)`, or `normalize(d)` when the projection is degenerate; Twist rotates `n` around `t` (Rodrigues). The native frame then uses `side = normalize(t × n)`.
- **Degenerate cases live in the native frame.** `LbRibbonFrame::frame` takes the previous point's side: a side that degenerates (reference parallel to the tangent) keeps the previous side projected off the tangent, and a side whose dot with the previous one is negative is flipped. `generatePass` (all CPU ribbon passes) and `ribbonCrossPass` (topology paths) pass it along each strip, so continuity holds whether the normal comes from a graph or from Camera facing / Fixed up. A zero Normal keeps the Ribbon Draw's facing. GPU ribbon frames are per point (no continuity) and GPU particle ribbons still accept only the default graph.
- **Render View for ribbons** is a roll-free basis from the camera position and its forward (`-camera.back`), up reference Y (Z near the poles), the same in `LbRibbonAdapter` and Unity, so Ribbon Facing (Camera) sees the view position and forward of the frame being drawn.
- **Facing Target** (sprite / model): `Facing` gains mode Target (=3, Target input/parameter): forward = normalize(position − target), Right = Y × forward, Up = forward × Right, falling back to Camera axes when degenerate.
- **Presets are templates** (`RenderGraphPresets`): they only rewire Render Output's orientation slots (sprite Right/Up, model X/Y/Z axis, ribbon Normal) with ordinary nodes and remove orphaned upstream nodes; one undo step (`SetRenderGraphCommand`). Sprite: Camera Billboard, Particle Facing (velocity), Target LookAt. Model: Draw Matrix × Orientation, Target LookAt. Ribbon: Face Camera, Face Target, Along Ground, Ribbon Draw facing (Normal cleared). Target defaults to (0, 1, 0) in effect world.
- **Connected wins.** Engines never replace a connected Normal / Right / Up / axis with their own facing. `RenderGraphOrientationSummary` lists per orientation slot the upstream nodes, the Render Particle / View / Context values read (including Facing's implicit reads) and the ribbon fallback; the Inspector's Orientation card shows it with the preset buttons, MCP `libera_render_graph_orientation` / `libera_render_graph_preset`.
- **Matrix lowering skips Render Graphs.** `GraphMatrixLowering` leaves a renderer's child Render Graph alone; `RenderGraphCompilation` lowers it and binds Render View / Render Context rows to host inputs (before, package compilation turned them into constant identity rows inside nested renderers).
- **Samples** `CpuRibbonFaceCamera`, `CpuRibbonFaceTarget`, `CpuRibbonAlongGround` (frozen past assets).

## Later stages

2. Draw passes per view (Unreal UMG / Composure, Unity overlay camera, Godot CanvasLayer / SubViewport); Facing per view without re-simulation.
3. Spawn Distance history reset on cut, Camera Relative volumes.
