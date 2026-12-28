---
name: liberafx-operator
description: Operate LIBERA FX through MCP to open and save effects, build and edit node graphs (Effect, World Field, World Topology and Attribute graphs, particles, renderers, materials), optimize them safely, and verify playback in connected engine previews. Use for effect authoring and troubleshooting, not for modifying LIBERA FX source code.
---

# LIBERA FX operator

These are product operation instructions. Respond in the user's language.

LIBERA FX is an engine-independent real-time VFX editor. You author an effect as
node graphs; Unreal Engine, Unity or Godot run and draw the compiled package.
The installed editor is authoritative: when this skill and a tool's schema or
description disagree, follow the tool and mention the difference.

**This file has what every task needs. The rest is in `references/`, one file
for each kind of work. Before you start a task, find it in the
[table at the end](#which-file-to-read-first) and read the file named there.**
When your client has only this file, `libera_docs_read` gives the others: `page` is
`operator-skill/references/<name>`, without `.md`.

## Connect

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

## Explain from the guides

The editor ships its user guides for exactly this version. When the user asks
what a feature, node or setting is, or how to do something, read the guide
before answering instead of relying on memory: `libera_docs_search` with the
feature's words (`language: "ja"` for the Japanese guides) or `libera_docs_list`,
then `libera_docs_read` the best page or just its `section`. Say what the
feature is for, where it appears in the editor, the steps or nodes, and its
limits. Name the page so the user can read more, separate what it says from
your own inference, and say so when it does not cover the question. For a node
also read
`libera_graph_list_node_types` (`summaryOnly: false`). If the guide and the
editor disagree, trust the editor and tell the user the guide looks out of date.

## How an effect is organized

- A `.lfxproj` opens on cards, each with its own graph:
  - **Effect Graph** (the root graph): particles, Direct Draw, Signals, groups and the effect's look.
  - **World Field**: collects tagged particles, Fields, fluids and game shapes from the world and
    publishes named Fields.
  - **World Topology**: builds points and lines (◆ names) from World Fields or Point Sets.
  - **Attribute**: **Point Sets**, named point lists.
- The root and each **Spawnable Group** are scopes, and each scope can have a **Local Field graph** and a
  **Local Topology graph** of its own. A **Fluid 2D, Fluid 3D or Flow Map Field** goes into a Local Field
  graph; a fluid left in an Effect Graph is a build error.
- **Names connect graphs, not wires.** The Effect Graph reads a World Field by its Field name, a topology by
  its ◆ name and a Point Set by its Point Set Output name. Renaming one side breaks the other; check both.
- World Fields collect only what their **tags** match, and a particle system or fluid only when its **Write to
  World Field** parameter is on; it is off by default.
- **Particles.** A CPU Particle has Spawn and Update child graphs and a Flow with renderer cards. A GPU Particle
  has a Flow with kernels. How many particles are born comes only from the particle's **Emission** child graph
  (CPU and GPU alike).
- A Graph Group only organizes nodes; a **Spawnable Group** is a template whose Signals create independent
  runtime instances with their own time and lifetime. Editing it edits the template; it does not create an instance.
- A **Signal** says "do this now". Each Signal output has at most one destination; use **Sequence** to branch.
  Signal inputs run on every arrival and do not synchronize.
- **Textures go through materials only.** Renderers have no texture pins. A renderer card takes its Material, and a
  Model card its Model, through pins on its container.

## Placement: nothing is implicit

Effects are metres, X right, Y up, Z forward in every engine; the runtime converts at the border. Never rotate a
graph or scale an actor to suit an engine.

An unconnected **Emitter Matrix** or **Draw Matrix** is the identity, which is the world origin, also inside
Spawnable Groups. No engine applies the owning actor's transform for you. To follow the object that plays the
effect, wire **Owner Matrix**:

- CPU and GPU particles: **Owner Matrix → Emitter Matrix**.
- Direct Draw: **Owner Matrix → Draw Matrix**, except a Direct Draw that only draws a ◆ topology of
  particles emitted from the owner (their points are already in the world): leave its Draw Matrix unconnected.
- Fluid 2D and Fluid 3D: **Owner Matrix → Draw Matrix** inside the scope's Local Field graph.

When an effect "does not move with the actor", check this wiring first.

## Look before you edit

- Call `libera_graph_status` and `libera_graph_read` before changing anything.
- A tool whose description ends in "Help: libera_tool_help." has more to say: call `libera_tool_help` with
  `{"tool": "libera_quality_lod"}` before you use such a tool for the first time.
- Find node types with `libera_graph_list_node_types` (`query` or `group`; `summaryOnly: false` for ports and
  parameters). Take parameter IDs, types, enum options and defaults from there; never guess them.
- Before building from scratch, prefer the generators and samples
  ([start-from-samples](references/start-from-samples.md)).

## Edit

- For several nodes or values, prefer `libera_graph_apply_plan`: one undoable edit. New nodes take their values in
  `parameters`; `changes` (`[{nodeId, parameters}]`) sets values of nodes that are there already. Its connections
  join only its own nodes, by key: `{"sourceKey": "a", "targetKey": "b", "targetPortId": "x"}`.
- One node, `libera_graph_create_node`: `{"kind": "Float", "name": "Row size", "parameters": {"value": 2}}`
- One wire between any nodes, `libera_graph_connect_nodes`: `{"sourceId": "<id>", "sourcePortId": "value",
  "targetId": "<id>", "targetPortId": "emitterMatrix"}`
- **Always divide a graph into blocks** from about 15 nodes on: read
  [graph-editing](references/graph-editing.md#blocks) before you build one.
- `libera_graph_enter` / `libera_graph_up` change the active editing level (groups, Spawnable Groups and layer
  containers). Re-read after navigation. A type that is not usable in the open graph is refused: open the right one.
- Parameter values are JSON values, never JSON in a string.
- A node's outputs are distinct pins; never replace one by selecting a component.
- Insert visible conversion nodes when port types differ; only a scalar into a polymorphic node needs none.
- Preserve unrelated nodes, connections, names, values and document tabs. In explanations use node names, not UUIDs.
  Do not delete and rebuild an existing graph for a small change.
- Inspect the result after each meaningful edit; stop on validation errors.
- `libera_graph_undo` and `libera_graph_redo` step through the editor's history, including edits made at another
  graph level. Before undoing, check `libera_graph_status` and the latest edit: never undo an intervening user
  edit blindly.

## Save

- Save with `libera_graph_save_project` to an absolute path that you got from the user, not with keyboard-driven
  dialogs. Check the returned document ID, path and dirty state with `libera_graph_status`.
- Replacing an existing file requires `overwrite: true` and the user's permission. Never overwrite another
  effect merely to get a successful save.
- Never edit the project JSON directly to bypass validation or alter history.

## Verify and report

LIBERA FX authors effects; a connected engine executes and renders them. A successful compile, send
acknowledgement or graph screenshot does not prove that anything is visible in the engine viewport.

1. Compile: `libera_graph_compile`.
2. With an engine connected (`libera_preview_clients`), read `libera_render_status`, and look at the picture
   ([preview-and-evidence](references/preview-and-evidence.md)).
3. If you cannot see the viewport, say so and ask the user to confirm.

Report what changed, where it was saved and what evidence was obtained. Distinguish compilation, transport,
engine feedback and visual verification. Never upload user projects, assets or logs to an external service for
diagnosis.

## Which file to read first

| Task | File |
|---|---|
| Change a value, rename, move or delete a node, connect two pins | this file is enough |
| Build a new effect: find a generator, a sample or a module; hits, flames, lightning | [start-from-samples](references/start-from-samples.md) |
| Build or change a graph: plans, blocks, layout, groups, Effect nodes, If / Select / Variable | [graph-editing](references/graph-editing.md) |
| Open and save, Undo, what a rename breaks, libraries, shared names, project settings, missing assets | [files-and-libraries](references/files-and-libraries.md) |
| F-Curves and Timeline keys, Signals and Game I/O, how an effect ends, one effect for many hits, Fixed Step, seeds, Game Tags | [time-and-signals](references/time-and-signals.md) |
| Units, matrix types, Owner Matrix, aim between two points, large worlds, camera views, weather, teleports | [placement-and-cameras](references/placement-and-cameras.md) |
| CPU particles: births, standard modules, attributes, goals (Spring, Arrive), collisions, life | [particles](references/particles.md) |
| GPU particles: kernels, `gpu_*` tools, textures, goals on the GPU | [gpu-particles](references/gpu-particles.md) |
| Ropes, chains, cloth; links that break | [constraints](references/constraints.md) |
| Emit from a shape, a model, a text or a curve; events as points; colours and values per point; one shape into another | [point-sets](references/point-sets.md) |
| World Fields, Local Fields, tags, wind, fluids, spray, baking a Field | [fields-and-fluids](references/fields-and-fluids.md) |
| Lines, trails, ribbons, rings, nets | [topology-and-ribbons](references/topology-and-ribbons.md) |
| Renderer cards (sprite, model, metaball, decal, light), size, facing, Render Targets, sorting, bounds | [renderers-and-render-graphs](references/renderers-and-render-graphs.md) |
| What draws in front, Quality and LOD, budget, Scalability | [draw-order-and-quality](references/draw-order-and-quality.md) |
| Procedural Materials and Textures: noise, tiles, lines, ramps, soft particles, glow, post process | [materials-and-textures](references/materials-and-textures.md) |
| Procedural Models, Sweep and Revolve, a model that moves by itself | [procedural-models](references/procedural-models.md) |
| Meshes, textures and materials of the engine; target engines | [assets-and-engines](references/assets-and-engines.md) |
| See the effect: connect an engine, playback, pictures, preview range and motion, pictures of a fluid | [preview-and-evidence](references/preview-and-evidence.md) |
| Make an effect lighter, measure it, limits, budgets | [optimize-and-measure](references/optimize-and-measure.md) |
| Nothing is seen or heard, an effect stops, vanishes or is slow | [troubleshooting](references/troubleshooting.md) |
