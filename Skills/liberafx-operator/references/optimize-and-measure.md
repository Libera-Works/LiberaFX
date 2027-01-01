# Optimize and measure

## Optimize without changing the design

Use this workflow when asked to make an existing effect lighter or simplify its nodes. Separate runtime optimization
from graph readability. Node count, file size, MCP response time, loading/preparation, initial emission, regular
Update and drawing are different costs. A Graph Group can improve readability without reducing runtime work; a
Spawnable Group changes runtime identity/lifetime.

- Read the graph and effective ports, then call `libera_graph_analyze_optimization`. It compiles the current graph and
  its descendants twice and reports actual distribution-export byte savings without changing nodes or history. Call it
  from effect scope, not an isolated CPU Spawn/Update workspace.
- Preserve the user's visual contract: silhouette, timing, density, lifetime, seed/particle identity, motion,
  colour/alpha, material/blend, coordinate space, placement (Owner Matrix wiring) and real/scaled clocks. Reducing
  burst/rate, lifetime, texture quality, noise detail or fluid resolution is a quality tradeoff, not an equivalent
  rewrite. Do not make that tradeoff without authorization.
- Distribution export already fuses an eligible CPU lifetime-colour chain: `Age / Life -> Clamp(0,1) -> 1-x -> Compose
  RGBA` with constant RGB. Live debug retains source instructions. Keep the editable nodes; do not create internal
  runtime-kernel nodes. Check the analyzer before manually rewriting a chain the compiler already optimizes.
- Fewer source nodes can make execution slower. Merging cheap Age/Life reads into a shared output can prevent
  single-consumer fusion. Share an expensive pure expression only when its inputs, evaluation scope, clocks and
  seed/ID dependencies are truly identical. Do not hoist per-particle random/noise, age, velocity or texture samples
  to one effect-wide value.
- Preserve semantic boundaries: named Game/Instance IO, exposed group pins, Signal entries and timeline keys,
  stateful/custom nodes, Spawn/Update order, emitter/draw matrices, tags and Write to World Field, Field / ◆ / Point
  Set names read elsewhere, and procedural resource producers/consumers. An unused output is not proof that a node is
  removable.
- Inspect literal-only arithmetic, identity copies and duplicate expensive pure work as candidates, not automatic
  deletions. Do not assume algebraic reassociation is bit-exact. Reconnecting constants can also remove an exposed
  artist control.
- Make one bounded, undoable change at a time. `libera_graph_apply_plan` adds nodes and wires and changes values, but
  removes nothing; use exact pin IDs for `libera_graph_disconnect_nodes` / `libera_graph_connect_nodes`, and re-read
  and compile before deleting a verified redundant node with `libera_graph_delete_node`. For GPU kernels use
  `gpu_read_program` and `gpu_apply_plan` with `requireValid: true`.
- Compare the analyzer and compile results before/after, then repeat the checks of
  [preview-and-evidence](preview-and-evidence.md#play-and-look) with the same backend, inputs, camera, time scale and
  playback phase. Check initial emission and the tail/Stop, not one still image. If behavior regresses, undo only this
  operation's edits after checking for intervening user changes.

A successful export proves compilation, not a timing improvement or visible equivalence. If timings or frames are
unavailable, report the verified graph/binary change and leave speed/appearance unverified. Engine-side pool
preparation and shared simulation are loading/integration settings of the engine components (Godot: `prewarm`);
reorganizing nodes does not prepare a pool.

## Limits and costs

The user guide is the page `limits-and-costs`. `libera_limits` lists every limit with its class (temporary limit,
feature not available yet, real constraint).

`libera_picture_cost` (`nodeId` of a Procedural Texture or Material) counts what the picture calculates for each pixel, as
a ratio to a material that only shows a texture, and names the nodes with the largest parts. Use it to compare two
versions. It is no time: never call a picture heavy or slow from it.

`libera_statistics` (seconds, default 2) plays the open effect on the editor's native runtime and returns CPU time per
frame, CPU particles, capacity and bytes per system (bytes grow with the live particles in steps of 64 up to the
capacity and are kept while playing), and every counter (drops, truncations, skips) with the limit that caused it. Per
system it also gives the path of each stage (`spawn`, `update`): `batch` (fast) or `interpreter` with a `reason`,
`reasonText` and the node that caused it; when the user asks why an effect is slow, name that node and suggest
replacing or moving it.

Budgets (#233) are opt-in: when the user asks why an effect disappears in the game, call `libera_statistics` with
`profilePath` (their `.lfxprofile`, optionally `tier`) and read `budget`: `hiddenFrames` / `stoppedFrames`,
`firstReducedSeconds` and `reasonText` name the limit it is over (world or its budget group); suggest a higher
priority, `whenOver: never`, another group or a higher limit.

A compile error or warning that ends with `[limit <id>: <class>]` names the same limit; explain the class to the user
(temporary: split the work; not available yet: use another node or engine; real constraint: lower the work or raise
the capacity or profile limit). GPU, fluid and drawing costs are measured in the engines, not by this tool.

GPU children (#274, #278): `gpuBatch` lists each GPU Particle inside a Spawnable Group with `batch` (its particles
live in the shared GPU pool of its program, shared by every effect and package that runs it, and the engines step each
pool once per kernel a frame, whatever the instances' time speed) or `perInstance` with a `reason` (topology,
constraints, events, pointSetPublish, particleFields, instanceFluid, worldFields). `storage` (`sharedGpuPool` or
`own`) and `slotBytes` (the bytes one running system takes) give its memory; `engines` gives the same per engine (all
three batch). An emptied pool is kept 2 s, so effects spawned and destroyed every few frames reuse it. These are
current limits of the batch that are being extended: mention them when the user asks why many hits cost GPU time, but
never tell the user to avoid those nodes.

Materials (#300): `unmerged` lists each Sprite, Model or Decal Renderer whose Engine Material has a parameter wired to
the graph (`nodeId`, `name`, `reason`). Every effect then keeps its own material, so its draws do not merge with other
effects. When the user spawns many of them, suggest a constant parameter or the per-particle colour instead.

CPU cost (#271, `cpuCost`, on by default): `libera_statistics` also times the effect's CPU side on this machine after
a 1 s warm-up, on 1 thread (`single`) and on up to 8 threads (`parallel`): `meanMs` / `p95Ms` / `maxMs` a frame and
`particlesMs`, `childrenMs`, `fieldTopologyMs`, `restMs` (Spawn, Signals and the rest). Inside `fieldTopologyMs`,
`worldFieldsMs` is the World Fields' part, and inside that `lingeringWindMs` (Linger) and `simulationFieldsMs`
(Simulation Fields: cells times the cost of the source Field). They come next to `compiledWeight`. When the user asks
how heavy an effect is or whether a change made it faster, measure before and after on the same machine and compare
these; name the largest section. Say that the numbers are for this machine only (consoles differ) and leave out
rendering, GPU and the engine hand-off. It pauses the timeline (and connected engine previews) while it runs; pass
`cpuCost: false` for a quick check of counters only.
