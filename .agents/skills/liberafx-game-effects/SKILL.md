---
name: liberafx-game-effects
description: Create, tune or optimize editable LIBERA FX game effects through MCP, preserving the intended appearance and timing while improving measured cost or graph clarity.
---

# LIBERA FX game effects

Turn the brief into an editable source graph and verify its appearance in a connected preview. Prefer existing CPU/GPU particle stages and reusable groups; a requested spell is usually a composition of ordinary nodes, not a reason to add a new runtime node.

Discover available MCP tool schemas before editing. Read `libera_graph_read` and `libera_preview_clients` so the edit targets the intended document, graph scope and backend. Use one undoable template insertion, preserving existing nodes. If the selected scope cannot accept the template, navigate to the appropriate effect scope using the available navigation tools.

Start from a finished sample when there is one: `EffectTemplates` (the menu New from template) lists those that hold up in every engine. A template that does not look good stays out of that list. `libera_create_game_effect` gives simple building blocks: `HitImpact`, `HitSlash`, `FireMagic`, `MagicCircle`, `DarkMagic`, `LightMagic`, `HealingMagic`, `DustPuff`, `Explosion`, `Rain`, `Snow` and `Lightning`. Themes are `auto`, `fire`, `dark`, `light`, `heal`, `ice`, `earth`; duration is seconds, with a per-template default when omitted. `Lightning` is the painted strike of the sample `LightningStrikeToon` (1 s, violet) and takes neither: change its colours in Bolt material, block Colours. Use `libera_create_particle_sample` for `CpuRadial`, `CpuFountain`, `CpuMeshSurface`, `Fireworks`, `GpuCurl100k` and the Fluid2D starters. These are starting graphs to tune, not finished production assets. CPU starters include a generated radial glow; they do not need a texture import.

Interpret references to FF, Dragon Quest or similar games as a brief about rhythm, silhouette, colour and gameplay readability. Extract the useful decisions: contact point versus area effect, anticipation/impact/decay, one-shot versus looping, ground alignment, scale and element. For an unspecified hit mark, clarify slash versus blunt impact when that distinction is needed; otherwise use a compact blunt-impact prototype and state that assumption. Do not make the user choose every numerical parameter before showing a useful first result.

For every kind: the main shape is a flat form with an outline, drawn with alpha blend, and added light is the helper. Put in one dark layer and check the pictures on grey, white and black (`background` of `libera_preview_pictures`): an effect made of added light alone is gone in front of a bright sky.

Useful compositions:

- Blunt hit: see the skill `liberafx-hit-marks` (layers, times, colours, kinds, what to check).
- Slash: a directional arc/ribbon, a narrow bright edge and a shorter spark tail. Orient the arc to the attack plane.
- Fire spell: upward motion, warm core and orange decay; add smoke separately if the brief needs it.
- Dark spell: violet/blue rim, inward or orbiting motion, short high-contrast release.
- Light spell: pale gold/white core, rays or outward sparkles, restrained lingering particles.
- Heal: upward green/gold motes, a soft pulse and a ground ring; keep the character readable.
- Magic circle: a ground-aligned ring structure with layered rotation, then a separate activation pulse.
- Dust: a low, wide puff with alpha blending, slow expansion and a soft brown/grey fade. Avoid the luminous additive look used for sparks.
- Explosion: see the skill `liberafx-explosions` (order, fire that becomes smoke, ground and air, what to check).
- Rain: a wide emission region above the current camera, narrow downward streaks and continuous emission. The emitter origin follows camera position; existing particles remain in world space. Use a translation matrix for emission and an identity world draw matrix, rather than parenting all live rain to the moving camera.
- Snow: the same camera-centred, world-space policy as rain, with slower fall, longer life, smaller rounded flakes and lateral wind. Keep density and coverage adjustable.
- Lightning: a world-space strike between explicit endpoints or at a chosen impact location, with a narrow irregular bolt and a very short flash/afterglow. Lightning does not follow the camera by default; only rain and snow use that weather convention.

Author in metres with X right, Y up, Z forward. Ground is XZ; upward acceleration is Y. Engine adapters absorb axis, handedness and unit differences (Unreal 100 units per metre), exactly once: never scale an owner by 100 to "convert", and write Render Graph distances, fades (soft particles included), decal and metaball sizes and Debug Text sizes in metres (Render Graphs are evaluated in effect world). Debug draw Matrices are effect space and appear at the matching engine-world place. Output Property values are effect space (metres, relative to the effect's origin): Unreal `ConvertEffectToWorld` / `EffectLocationToWorld`, Unity `ConvertEffectToWorld` / `EffectPositionToWorld`, Godot `convert_coordinates` + `get_effect_origin()` turn them into engine world values. Colours and arbitrary numeric vectors are not spatial values. Use Bool pins and checkboxes for switches. Use emitter matrices to place new particles and draw matrices to transform the rendered set; inspect whether the intended space is local or world before connecting both.

Sprite orientation, per-view size and draw colour belong in the renderer's **Render Graph** (open the renderer card). The default faces each view's camera; edit it for velocity-aligned streaks, fixed-axis or non-camera facing instead of adding orientation math to the simulation. `Current Camera` outputs a Camera Matrix plus Valid; use `Matrix Axes` for its Translation and axes. Render Graphs render per view in Unreal only; Unity and Godot reject them for now.

Always lay out node graphs **left-to-right** (`smaller X` for upstream producers/inputs -> `larger X` for downstream consumers/outputs): outputs exit on the right and enter on the left, so never place a source node to the right of its target (e.g., `ProceduralTexture` -> `ProceduralMaterial` -> `CpuParticle` / `GpuParticle` / Draw). Prefer `layout='flow'` (omitting `x`/`y`) in `libera_graph_apply_plan` / `libera_graph_create_node`, or run `libera_graph_preview_layout` + `libera_graph_apply_layout` (`flow`) so each node's actual `RenderedWidth` (220–520 px depending on port labels) is measured and at least a 180 px clickable wire gap is preserved between connected nodes.

Inspect `libera_graph_list_node_types`, `libera_graph_describe_node_ports`, `libera_graph_describe_group` or `gpu_describe` before constructing unfamiliar connections. Reuse discoverable groups rather than rebuilding common motion/fade/orientation logic. Do not hand-edit version fields to enable capabilities: export through the current compiler. CPU lifecycle graphs compile with `libera_graph_compile_spawnable`; GPU source compilation alone is not proof of rendering.

Look at a short effect with `libera_preview_pictures`: one sheet of pictures at the times you give, with a fixed seed; `compare: true` puts the last ones above. Preview at normal speed, then use `libera_preview_playback` with `timeScale` for timing inspection. Check `libera_render_status` / `gpu_runtime_status` and actual frames. Distinguish capacity from live count and exported shader source from GPU execution. Match the preview to the brief, adjust the graph, and report what was created plus any unverified appearance. Save to the user-authorized destination with the available project tools.

## Optimize an existing effect

Read the source and the connected backend before editing. Use
`libera_graph_analyze_optimization` when discovered to compare ordinary and
CPU-preoptimized distribution output without changing the graph. Its byte savings
are real export data, not measured frame time. Use effect scope; isolated CPU
stage attributes are not standalone effects. `libera_graph_compile_spawnable`
exposes root/template `cpuProgramsBase64` alongside other executable payloads.

Preserve silhouette, anticipation/impact/decay, density, seed/ID behavior,
lifetime, colour/alpha, blend and local/world spaces. Reducing particle count or
noise/detail is a separate quality choice. Keep rain/snow emitter-follow behavior
and existing particles' world space; do not substitute a draw transform that
moves all live weather particles. Real/scaled time and per-instance/effect time
are different dependencies even when their current values match.

Prioritize repeated expensive pure math and invariant resource work, checking
whether they really are invariant per particle, stage and frame. Do not merge
Signal/state/IO nodes or remove a node just because its output is unwired.
Preserve exposed controls and module boundaries. Distribution compilation already
fuses eligible `Age / Life -> Clamp(0,1) -> 1-x -> Compose RGBA` with constant RGB;
sharing cheap Age/Life outputs can block that single-consumer optimization.
Do not replace the editable chain with an internal kernel node.

Use discovered exact-pin edits and actual undo history; additive
`libera_graph_apply_plan` is not a general graph rewrite tool. The Spawn and
Update of a Particle are ordinary graphs, on the CPU and the GPU; `gpu_apply_plan` is for fluids. Compare export information, actual
frames, start/peak/tail/Stop and comparable runtime telemetry after each bounded
change. Keep a change only when its behavior and claimed benefit are supported.
If timing or visual checks are unavailable, state that limit. Loading/pool
preparation, particle birth, Update and rendering require separate budgets;
MCP latency and smaller source graphs do not establish runtime speed.

## Hands-on authoring review

When asked to improve usability, exercise complete artist tasks instead of waiting for the user to identify every problem. Work in an isolated document and preview connection. Include an empty-graph path as well as template insertion; bulk MCP edits can bypass the very controls whose usability needs review.

- Build a simple fountain, change emission/lifetime/colour, select a glow texture, and inspect the result.
- Move the emitter while existing particles remain in world space; check the coordinate preset and unit scale.
- Enter and leave CPU/GPU/procedural workspaces, rename nodes, and inspect labels and pin connections at reduced zoom.
- Preview, slow, stop, switch documents, reconnect, Undo/Redo, save and reopen. Check that stale particles and resources disappear.
- Find an asset in a large catalog, change folders during loading, and verify that old results do not replace the current selection.

For each finding, record the task, reproducible steps, expected/actual result, engine/backend and evidence. Inspect actual UI controls and captures where tools permit; successful MCP calls do not establish that controls are discoverable or readable. Report unavailable UI/graphics checks as unverified. Treat crashes, lost edits, coordinate errors and missing/stale output as blockers; then address confusing defaults, excessive steps and unclear labels. Fix small reproducible problems within the authorized scope, add a meaningful regression check, and repeat the same task before claiming it improved. Keep commits focused and distinguish starting-point visuals from polished game effects.
