# Edit graphs

## Read

The answers of `libera_graph_read` are short: a value that is null is left out, and a graph inside a node lists only
its nodes (`childGraphs: true` reads all of it, or enter the node). Use `libera_graph_describe_node_ports` for the
effective pins of an existing node, and `libera_graph_list_enums` for enum values. `libera_graph_list_node_types`
lists only the types usable in the active graph (each node definition says where it is usable: Effect Graph,
Spawnable, CPU stage, CPU/GPU Render Graph, Custom Topology, ...); each row has `usableHere` and `places`, and
`usableHereOnly: false` lists every type. `libera_graph_create_node` and plans refuse a type that is not usable here.
A node framed red in `libera_graph_status` problems is not usable where it is: remove it or move it.

For groups and runtime mapping use `libera_graph_describe_group`, `libera_graph_describe_spawnable`,
`libera_spawnable_runtime_capabilities` and `libera_graph_describe_runtime_outputs` (a Matrix maps to four FloatX4
rows).

## Change

- Single edits: `libera_graph_create_node`, `libera_graph_set_parameter`, `libera_graph_connect_nodes`,
  `libera_graph_disconnect_nodes`, `libera_graph_move_node`, `libera_graph_rename_node`, `libera_graph_delete_node`.
- A number or vector takes a formula in place of its number: `libera_graph_set_parameter` with a string that starts with
  `=`, such as `"=sin(time * 2) * 3 + 5"` or `"=vector3(0, limits.max, 0)"`. Each calculation is one ordinary node, hidden
  behind the field (`expressionOwner` in `libera_graph_read`), so it costs what the same nodes cost. A number ends it.
  Use it for a short calculation of one value; use cards for what several pins read.
- A calculation of several steps reads better as a **Code node** than as many cards: `libera_graph_set_code` with the
  whole text (or `code` on a node of `libera_graph_apply_plan`, whose wires name the pins as the text does). Lines:
  `Age : input Scalar = 0`, `fade = 1 - Age / 2`, `output Size = Age > 1 ? fade : 1`, `// why`. Signals, curves and
  groups stay outside and come in by an input. Name each line for its value and say the why in a comment, in the user's
  language. The nodes behind the text change only by it; `libera_graph_read` gives the text. A choice calculates both
  sides. In the graph of a Procedural Texture or Material the same calls mean the image nodes, what only a picture has
  begins with `image.` (`image.uv`, `image.textureSample(uv: ...)`), `s.alpha` is one channel, and there are no
  conditions: `no + (yes - no) * step(x, edge)`. The same calculation several times, such as a
  blur over the neighbours of a pixel: `average 4 { … }`, `sum`, `min` or `max`, with `index` from 0 and the value of a
  turn in the last line. Every turn costs the same again. Rules: docs page `code-node`.
- `libera_graph_apply_plan`: one wrong value and nothing changes; the answer names every wrong one. Use `layout:
  "flow"` and omit x/y for nodes that may be placed automatically. Existing nodes never move.
- Group Input, Group Output, Spawn Input, Particle Input and Particle Output are one row each in
  `libera_graph_list_node_types`; `types` has the kind of each type. Create the kind you need, or let the first wire
  of `libera_graph_connect_nodes` give the type. `libera_graph_set_node_type` changes it later and returns the wires
  that did not fit (`lostWires`). `libera_graph_apply_plan` never changes a type.
- Unknown nodes (definition missing, e.g. a custom node not installed) open with an "Unknown node: <type>" band;
  parameters, wires and child graph are kept and saved unchanged, but export fails until none are left. Replace one
  with `libera_graph_replace_unknown_node` (ports matched by id or name; the wires that find no port are returned), or
  install the definition.
- Wires: `libera_graph_insert_reroute` / `libera_graph_remove_reroute` keep a long wire readable without changing
  behavior.
- Random nodes need no seed wiring. In CPU Spawn/Update and CPU Render Graphs an unconnected Seed is the particle's
  own; a Sample Index left at 0 (Seed unconnected) becomes a stable number from the node id. Do not wire Particle Seed
  / Particle ID into Random nodes by habit. Type the same non-zero Sample Index on two nodes to share a value per
  particle (Spawn and Update); connect a constant Seed for one value for all particles.

## Blocks

- A person must be able to read what you build. From about 15 nodes on, give `libera_graph_apply_plan` its `blocks`: a
  `key`, a `title` and a `text` for each task of the graph ("Time", "Which drone", "Heart", "Colour now", "Fly to the
  goal"), and the `block` key of every node; omit x/y. LIBERA FX draws the comment frames, arranges them and carries
  values from block to block by Named Reroutes, so wire the nodes directly and do not make reroutes yourself. A plan
  of 40 nodes or more without blocks is refused.
- One block, one task, about 3 to 15 nodes. Give the blocks in the order in which the effect shows them; they stand
  from top to bottom.
- The text says in one or two short lines what the block does and why, in the user's language. Not a list of its
  nodes.
- Name every node for its value ("Row size", "Time in the show"), not for its operation ("Multiply 3"). A value that
  another block uses goes there under this name.
- Repeat a node that only reads (Particle Attributes, Emitter) in each block.
- Build a large graph in one plan: connections reach only nodes of the same plan. GPU particle graphs take blocks too.
- A graph that is there already and has grown large: `libera_graph_divide` with `blocks` (`title`, `text`, `nodeIds`).
  It draws the frames, carries values by Named Reroutes, repeats the nodes that only read and arranges all; the effect
  stays the same, in one undo step. Without `blocks` it divides by the comment frames that the graph has. Topology and
  Attribute graphs cannot be divided.

## Layout

- **Lay graphs out left to right.** Outputs are on the right, inputs on the left: put producers (Owner Matrix,
  Procedural Texture → Procedural Material, math, OnStart) to the left of the nodes they feed. To tidy existing nodes,
  call `libera_graph_preview_layout` with explicit `nodeIds`, inspect it, then `libera_graph_apply_layout` with its
  `previewId`. Topology Graphs flow top to bottom instead. Frame all, pan and zoom change the view, not positions; do
  not rearrange a wide graph just to fit one screen.
- The Attribute graph is shown as a top-to-bottom card flow (like World Field and World Topology); node positions do
  not matter, wires do. Its chain is Source → optional **Point Attributes** and **Point Set Weight** (one each, any
  order) → **Point Set Output**.

## Groups

- Groups: `libera_graph_move_into_group` moves nodes into a child graph; inside a group,
  `libera_graph_expose_parameter` and `libera_graph_expose_curves` expose controls, and
  `libera_graph_configure_group_item` edits an exposed item. On an instance, `libera_graph_set_group_instance_value` /
  `libera_graph_reset_group_instance_value` override or restore a value without changing the shared group.

## The root cards

- **Root cards** (#202): Attribute on top (Point Set badges: this effect, engine mesh, game, shared, particles); World
  Graph | Effect Graph | Local Graph in the middle (World and Local each a Field / Topology / Constraint triangle;
  each Field / Topology tile has its count and an Edit button that opens that graph; solid line = Effect reads, dashed
  = Effect writes); Draw (Draw Stack, Quality and LOD) at the bottom. Every possible arrow is drawn, faint, and the
  connections in use are bright (#245).
- The Constraint tile counts the Constrain Points cards: World on shared points, Local on the effect's own; its Edit
  button opens the Attribute Graph on the card (#193). Particle solvers are not counted.

## Effect nodes

- **Effect nodes** (#180, #184). An Effect node plays another `.lfxproj` inside this effect: a Spawnable Group that
  *references* that file. The project saves only the path, the asset id and the wired pin values; the content is read
  from the file on open, on tab return, after another document is saved, and at convert/package time. Add it with
  `libera_effect_node_add` (absolute path); its pins are the other effect's Game I/O (Input/Output Property,
  Input/Output Signal), **Matrix** (unconnected = this effect's owner), Spawn, Then (immediate), Destroy (natural).
  The instance ends by itself when idle.
- `libera_effect_node_status` lists file, missing, updateAvailable; `libera_effect_node_update` re-reads now. The
  content is read-only here: edit the file, or Make Unique (`makeUnique: true`) to copy it into this project as an
  ordinary Spawnable Group. A moved file is found by asset id in the project folder; a missing one keeps pins/wires,
  gets a red frame and fails the build.
- No Lock (Graph Group libraries keep their own copy/lock model). Refused: cycles (an effect containing itself, by
  path or asset id) and Effect nodes more than 4 deep. An effect with a Field, Topology or Attribute graph can be
  placed, but Make Unique refuses it when an ordinary group cannot hold its graphs. Nodes of the same file and
  revision share one body in the package (each keeps its own inputs/Matrix); Make Unique stores its own.

## Conditions, choices and variables

- Combine conditions with **And**, **Or**, **Xor** (inputs `in0`, `in1`, …; parameter `inputCount`, 2 to 16) and
  **Not** (`in0`), output `value`; all Bool. Compare (`a`, `b`, `operation`) compares with the number of its parameter `b` while
  nothing is wired there. Its `condition` is a Bool: a number input takes it through Bool to
  Float (`BoolToFloat`, input `a`). GPU kernels have the same four as operators (`and(a, b, …)`, `or`, `xor`, `not` in
  kernel text). Signals are not Bools: join those with Signal AND / Signal OR.
- Choose a value with **Select** (`Select`; the "if" and the "switch"): `index` takes a number (rounded down) or a
  Bool (False = `in0`, True = `in1`), inputs `in0`, `in1`, … (`inputCount`, 2 to 16), `outOfRange` 0 stops at the end
  and 1 wraps, output `value`. The first wire on an input sets the type: Float, Vector 2 to 4, Color, Bool, Matrix.
  Unwired inputs are the numbers of the parameters `in0`, …. In kernel text: `choose(["wrap",] index, a, b, …)`, no
  Matrix.
- Go through several colours with **Color Ramp** (`ColorRamp`, in every graph, CPU and GPU): `position`, `start` (at 0), `end` (at 1),
  `keys` = the keys between, [{position, color: [r, g, b, a]}], at most 14, and `between` linear|smooth|step. Start and End can be
  wires. For the life of a particle do not build it: the module Color over Life has the settings Color Keys and Between Keys.
- Spread a burst evenly with **Even Directions** (`EvenDirections`, in every graph, CPU and GPU): `number` from 0 (`place` of Event
  of Particle, or Spawn Index), `count` (the particles of the burst), `shape` sphere|half|circle; length 1, up is +Y. Do not build
  the golden angle by hand. Turn it with Transform Direction and the Owner Matrix.
- Take a value from one range to another with **Remap** (`Remap`, in every graph, CPU and GPU; `ImageRemap` in a
  picture): `a` is the value, `inLower` and `inUpper` the range it comes from, `outLower` and `outUpper` the range it goes
  to; each of the four is a number on the card and an input for one number. Output `value` has the type of `a` (Float,
  Vector 2 to 4). It does not stop at the ends: put a Clamp after it. When `inLower` = `inUpper` it gives `outLower`.
  Use it in place of Subtract, Divide, Multiply and Add.
- In the Update stage of a CPU particle, keep a value for that graph only with a **Variable** (`Variable`: `name`,
  `type` Float, FloatX2 to FloatX4, Color or Bool, `initial`), **Set Variable** (`SetVariable`: `signal`, `value`,
  `then`) and **Read Variable** (`ReadVariable`: output `value`). Read and Set need the variable's `name` and the same
  `type`. A group or another stage cannot read it: use an attribute for that.
- To choose a shape while playing in a CPU particle stage, wire **Point Set** cards (`PointSet`: parameter `pointSet`,
  output `value`) into one **Select** and that into the `pointSet` input of Point Set Sample, Point Set Info, Sample
  Curve or Follow Curve. Wire every input of that Select. In a GPU kernel, `choose` between the Locations of one
  `pointSetSample` per shape.

## In the editor's own chat

In editor chat, "Explain selected nodes" prepares a draft for up to 32 selected nodes; it does not send anything until
the user presses Send and permits project sharing. Separate graph facts from inferred author intent.

Reference known nodes as `[readable name](liberafx-node:UUID)` in assistant text. A single UUID refers to the current
editing level. For an absolute path, use `[name](liberafx-node:/GROUP-UUID/NODE-UUID)`; `/NODE-UUID` refers to a root
node. The editor turns resolved references into navigation buttons. They keep the originating document and
group-instance path, never resolve by name, and select/frame the target without editing history. Following a reference
keeps the conversation but discards old tool results, revokes old tool permissions and refreshes the graph context
before the next shared message.
