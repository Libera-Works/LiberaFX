# Authoring and format decisions

## Versions and formats

- **Before the first official release the tool and the runtimes ship together at the same version** (2026-12-07): no version suffixes in names (`_V2`, `dispatchSignalV9`), no readers or tests for old package or JSON formats. Change the tool and every runtime together and regenerate samples and fixtures. Projects saved with a preview version are not carried over either, and there are no conversion scripts for users (user, 2026-12-22): the message says what to make again, and the release notes name it.
- **Every format version number stays 1 until RC**, even for breaking changes (2026-12-10).
- After the first release: authoring files plus the runtime ABI are the compatibility contract; binaries are re-cooked on upgrade, ideally by a bulk converter. Old effects must keep working.
- **RC gate**: no RC until every change that could touch the package format or ABI is done or has an extension point (chunked format, unknown chunks skipped, capability declarations, extensible ABI structs). After RC only extensions — never a change that forces a new binary or package format. Long-term preservation (#117: unknown nodes kept, dependency manifest, version drift tests) is part of this. Issues labelled after-RC may still be done earlier if they do not break formats (2026-12-13).
- **One binary format** (`.lfxp`): see `.agents/rules/liberafx-architecture.md`.

## Nodes and graphs

- **Menus show only nodes that work in the current place** (#121, 2026-12-10): right-click, Add Node, search, wire-drop and MCP create all filter by it. A node that arrives anyway (paste, load) stays with a red frame and the reason. Where a node may be used lives in the node JSON, shared by editor, compiler, MCP and docs — never only in a compiler switch, and never left to a compile error.
- **`places` is a promise** (#534, 2026-12-25, by the coordinating agent, not the user's words): a node usable in a place exports there; `--node-places-export` checks every node.
- **A node that nothing can use is not offered** (#534, 2026-12-25, likewise): String and Interpolation Mode are no longer in the menus, because no input takes them. They stay known, so that old files open.
- **An icon stands where a picture cannot be known** (#363, 2026-12-24): a card whose points come only while the game runs shows the icon of their kind.
- A new node is a domain's entrance or exit, not a single-purpose effect node (`liberafx-new-feature` §1.7).
- **Root of an effect is a card view** (2026-12-07): no Field / Topology / Effect tabs; navigation by breadcrumb; World Field → Effect Graph, World Field → World Topology → Effect Graph; every card that enters a graph has an "Edit Graph" button.
- Connections can start from an input port as well as an output port; settings use a category tree on the left (2026-12-08).
- **The asset lists (Content and Resources) have one size slider and no view buttons** (user, 2026-12-23, #221): at the bottom right, from the list over the details to large thumbnails. The user saw this form and approved it.
- **Procedural Texture, Material and Model: one graph, two displays** (#114, and #192 for models; user, 2026-12-20; `docs/design/procedural-nodes.md` §8):
  - Only values chosen with **Expose as pin** are pins in the parent graph (*why:* with nodes there can be a hundred values, and only exposed ones tell what can change while playing).
  - Maths shows as a small chip in the Stack; its detailed editing is mostly done in Nodes.
  - A new one opens as Stack; after that the node remembers the last display.
  - The old past assets were converted once for this change. It is not a precedent for editing frozen projects.
- **Sweep of a Procedural Model** (#192; user, 2026-12-20; `docs/design/procedural-nodes.md` §8, P9 to P12):
  - The path is chosen on the Sweep itself: line, circle, helix or spline. No separate Path node (*why:* simple cases stay one card and need no new wire type).
  - Sections: round with N sides, and a flat strip. A drawn outline can follow.
  - One curve for the radius and one for the twist along the path (*why:* two numbers give only a cone).
  - The curves belong to the whole path, not to the part that is drawn. The pivot is the origin of the path's coordinates (*why:* a modifier after a helix works around its axis).
  - It follows an Engine Spline that the game moves, with at most 16,384 vertices. Copy to Points does not follow: there the number of points can change. When the game takes the spline away the last shape stays. Whether the two ends join is fixed by the first spline (*why:* the index list never changes).
  - Corners of the path (#429, decided by recommendation, 2026-12-24): a ring stands in every corner (more than 15 degrees), on half the angle and at most twice as wide. V follows the length. Start and End cut the rings; a moving path keeps the rings of the corners it began with (*why:* no ring jumps while it bends). Segments + corners is the number of rings.
- **Twist has a Speed** (#192; user, 2026-12-20): degrees per second, 0 by default, a pin like the Speed of Wave. It adds the same turn at every place, so the twist travels along the axis and never gets tighter (*why:* a band whose edge-on places run along it, without turning the whole effect).
- **Geometry graphs of a Procedural Model: the order** (#192; user, 2026-12-20; `docs/design/procedural-nodes.md` §8, P6): Merge and Copy to Points first, then Sweep, then Point Compute (*why:* the first two work with every shape of today, so they give the most new looks for the least work).
- **A new Procedural Model starts as a box** of one metre, not as a flat square (user, 2026-12-23; *why:* a one-sided material shows nothing of a square from behind). The box has one segment and is
  written into the node (`ShapeCards.First`). A saved model without a graph, or a Shape without a value, still means the square, so no old file changes. While nobody has set the segments, they follow the shape.
- **A Procedural Model on the points of a Point Set** (#192; 2026-12-20; `docs/design/procedural-nodes.md` "The first geometry graph"): built at the first update that has the points, empty until then, one message with both names, never an error. The points are read once. Such a model is not shared between effects, and it cannot be the source of a Point Set (*why:* no circle can be made, and nothing has to follow).
- **A reroute draws from its dot and moves from the area around it** (#358, 2026-12-21), the same in the CPU and the GPU
  graph. The dot has the wires because splitting one value to several nodes is what a reroute is for; the area around it is
  larger than it looks and shows on hover, so moving stays easy. Ctrl and a click on the dot selects. Wires of one output
  that are selected together share one reroute. A Signal still has one destination (*use Sequence*).
- **A large sample graph is divided into blocks** (user, 2026-12-21, #358): a comment frame with a title and one line of what it
  does, in English and Japanese; a value that another block uses goes there by a Named Reroute, never by a long wire; nodes
  that only read the particle are repeated in each block. In code: `g.Block(title, text)`. The blocks stand in the order in which the effect shows them, from top to bottom (user). The arrangement does the rest, and
  Arrange in the editor moves a frame with its cards. A frame has a picture where a shape says more than words
  (`g.Picture`), drawn from the data that the sample uses (*why: the drone Update, 98 nodes in one strip, made its reader despair;
  in ten blocks the same nodes read as simple*). An AI that builds a graph
  must do the same (user): `blocks` of `libera_graph_apply_plan`, and a plan of 40 nodes or more without them is refused. An AI never makes pixels for a comment: it says what to draw, Libera draws (#362).
  Bundled samples and standard modules keep the same rule: `GraphFlowLayoutTests` refuses a graph of 40 nodes or more without blocks. A locked module may be arranged again or divided without a new revision, because copies are compared without places,
  comments and reroutes (`GraphSnapshot.SameModule`); the order of its other nodes must stay, since saved copies are matched by it.

## Project and team data

- **Team-shared project settings** (`project.lfxsettings`: render target slots, shared Point Set names, …) are found by a **user setting holding its file path** (#216, 2026-12-15). Not tied to the repository or the library folder; new team-shared settings go into that file.
- **Engine resources** (#97, 2026-12-09): each resource (mesh, material, texture) is set from the engines connected to the editor (none connected = cannot be set). Export writes every enabled target engine, always with the engine in the file name (`Name.unreal.lfxp`, `.unity`, `.godot`), needs no engine connection; the package records its engine and an engine refuses another engine's package. Engines are JSON definitions (`Editor/Assets/Engines/*.json`): adding an engine needs only a definition file; browsing and asset data are the engine plugin's job.

## Live editing

- **Live Preview** = the editor preview, edited in place. **Live Game** = sending to a running game. Same experience, different destination; keep the wording consistent.
- **Live Preview listens on this PC only until the user allows other computers** (user, 2026-12-20, #339): no firewall question at the first start, nothing open that nobody needs. The setting applies without a restart and leaves the engines on this PC connected. Order: `LIBERAFX_PREVIEW_LOOPBACK_ONLY`, an isolated debug instance, the setting.
- **Live asset override** (#141, 2026-12-11): the editor transfers the open asset; Core keeps it as an override; the next instance the game creates from that asset uses it. **Running instances are never modified** (*why:* changing live hosts cannot be made safe). Development builds only; the override lives until the game exits; the editor can revoke it; a marker shows it is active.

## Names and terms

- The product is **LIBERA FX** (2026-12-07); never "Libra FX" in UI or docs. Terms and UI wording: `docs/design/terminology.md`.
- Say **domain** for Attribute, Field, Topology, Constraint, geometry, drawing, Game I/O, Matrix…; never "pillar" (2026-12-16).

## Direction (not yet issues)

- The product's value is carrying an effect to another engine without rework. Engine independence is promised in three tiers: same nodes and operations (holds), same motion and timing (numeric three-engine tests per reference effect), same look (engine-dependent — show where tuning is needed). Trust tests (reopen = same, replay = same, export = preview) come after the base features (2026-12-12).
- "Where am I stuck" help (why not connected, why a value does not change, current scope, CPU vs GPU availability) is usability, not polish.
- **Firm up what exists before adding nodes** (user, 2026-12-21): make samples a game would really use, and fix the bugs and gaps that turn up while making them. More tests alone do not do this.
- **MCP answers the difficulty of a node tool** (user, 2026-12-21, #354): asking for "a hit mark" should give one that looks like a game's. This needs one skill per kind of effect, the hit mark first.
- **AI clients: short lists, long help on demand** (#466, 2026-12-24): a tool's description says what it is for in at most 700 characters; its long text goes to `[McpToolHelp]` and is read with `libera_tool_help`. Every tool stays in `tools/list` (the server has no state, so a client would not see a tool that appears later). Answers leave out null values, and graphs inside nodes list only their nodes. Many values go in one `libera_graph_apply_plan`: all or none, one undo step, and the refusal names every wrong value.
- **The copy button for MCP settings changes no rule** (#466, 2026-12-24): it copies the address and the token of this run to the clipboard, writes no file, and the token still changes with each start.
- **An archive asks about the undo history** (#466, 2026-12-24): on by default, no limit on its size; the open project keeps its history either way.
- **Show what is special to Libera in samples** (user, 2026-12-21, #355): particles that never die and move between Goals, make way for a World Field, and remember a hit (`CpuDroneShowBreak`).
- **The light of an effect is a glow ball, not a real light** (user, 2026-12-21, #354): effects rarely emit real lights; a soft additive sprite in the element's colour, there from the first frame, is the normal way. Do not list a missing Light Renderer as a gap of hit marks.
- **No limits on how much a user makes** (user, 2026-12-21): made light it is light, made heavy it is heavy, and that is the user's choice. A number that fits today's hardware is in the way on the next one. Show the cost instead of refusing. A light graph must not pay for it. Limits stay only as a guard against broken files, far above real use.
- **A real hardware limit stops the export, never the editing** (user, 2026-12-21, #356): for example the textures one shader can read. Placing, trying and saving stay free. The card counts what is really used ("Textures 5 / 16"; one image read twice is one), is yellow when it gets heavy and red over the limit, naming the nodes. Only the export to a target that cannot do it is refused, with the reason. The number is 12 different textures per material, the same in all engines (coordinator, 2026-12-25, #356; not the user's words): calculated for a device with 16 texture units, and the way to 16 stays open (`docs/design/limits-and-costs.md`, GPU).
- **The noises are made again, not kept beside new ones** (user, 2026-12-21, #357): Fractal and Ridged on value noise are hard to use. New sums of turned octaves replace them before RC, and clouds, warped clouds and billow join them. Old looks may change.
- **Every noise tiles, left to right and top to bottom** (user, 2026-12-21, #357): one that does not cannot scroll. Octaves may be turned only by whole-number matrices such as (2,−1; 1,2), which keep the period; a free angle breaks it. A test compares both edges of every noise.
- **All the well-known noises are built in, by their usual names and definitions** (user, 2026-12-21, #357), so nobody fetches a noise texture from a reference page: White, Value, Perlin, Simplex, Worley (F1, F2, F2 − F1, other distances), Voronoi cells and borders, Gabor, fBm, Turbulence, Ridged multifractal, Blue. Clouds and the like are presets on top.
- **Procedural textures 2** (user, 2026-12-22, #114, #357, #356; `docs/design/procedural-textures-2.md`):
  - **Displace computes the picture at the moved place**; it is never baked to a texture automatically. *Why:* exact, works in materials, nesting costs nothing extra. Baking stays possible by hand.
  - **A noise's Scale is a whole number**, a wired value is rounded, so every noise always tiles. Transform UV zooms smoothly.
  - **Above 32 registers in a material a value is computed again**, no second shader (it would double Unreal's 24 materials).
  - **All noise formulas work in materials too**, with their cost shown. Only if shaders compile too slowly does Gabor stay in textures alone.
  - **The noises in the frozen past assets are converted once** and their results recorded anew. This permission is for this one change.
  - **A Procedural Texture is at most 8,192**, with its memory shown.
- **Small pictures of what a card uses** (user, passed on by the coordinator, 2026-12-24, #363): on the card that makes a result and on the cards that use it. Procedural Texture, Material and Model are open at first, and one click folds all three kinds; a card that names a Point Set is open at first, a card with only wires is folded. Folding is a setting of the editor, not of the project. Pictures show time 0.
- **Attributes pass values, variables remember them** (user, 2026-12-21, #359): an attribute (Read / Write) is in the particle buffer and other stages, renderers and materials read it. A variable is read only in the stage and the graph it is placed in; it keeps its value between steps in storage the converter makes. Both have a name and a type on CPU and GPU; the numbered Custom 0-3 of the CPU go. A right click converts one into the other.
- **A sample must read well when it is opened** (user, 2026-12-21, #358): look at the graph, not only at the film. Constants stand beside what uses them; named modules; a missing node is a finding to report, not something to imitate with arithmetic.
- **Read Variable gives the value from the start of the step** (user, 2026-12-23, #359; `docs/design/variables.md`), on CPU and GPU. No Variable in Spawn. Two Set Variable of one variable in a GPU kernel are refused. Point Set wires stay out of GPU kernels.
- **Custom attributes are chosen by name everywhere** (user, 2026-12-23, #359; `docs/design/particle-attributes.md`): the CPU particle has the Custom Attributes list the GPU particle has; Stage Input, Stage Output and Read Particle By ID have a typed pin for each, and the Read and Write cards choose by name; an attribute is 0 until it is written; the wired Slot pin goes; materials and the Render Graph read by the same name. A project with numbers gets an error that says to choose by name, without a conversion.
- **Japanese names of the logic nodes** (user, 2026-12-23, #359): かつ, または, どちらか一方, ではない, 選ぶ, each with the English name behind it.
- **Logic, Select, Switch and variables look the same everywhere** (user, 2026-12-21, #359): one name, search words and pins; the converter picks the CPU or GPU code. The CPU and GPU workspaces need not become one: typing "and" after Space or a right click must find the node in both. Select and Switch take the type that is wired in, Point Sets too.
- **The default of a group's pin** (coordinator, 2026-12-23, #360; `docs/design/graph-group-inputs.md`): a Group Input takes a number or a wire inside. The wire outside counts first, then the number set on this use, then the wire inside, then the number on Group Input. Spawn and Update are separate places for nodes and groups. The nodes inside decide where a group works; its author can only narrow that (recommended, not confirmed). A choice that numbers decide keeps only the chosen side in the program. The kernel text modules that double a group are replaced by it last, one by one, because the user never wants to maintain both; kernel text itself stays. What is recommended but not confirmed is marked in the design page.
- **Wave is a bundled group, not a node** (user, 2026-12-23, #207; `docs/design/wave.md`): locked, an author can open and copy it. Its Time is the time of the effect; a wave over a particle's life takes Particle Age by a wire. A Graph Group also stands in a Spawn or Update kernel, with the CPU's values; the text of such a kernel is read-only at first (recommended, not confirmed).
- **Phases** (user, 2026-12-21, #360): a card of named scenes, each a subgraph with its own time and the same outputs. A scene ends after a time, on a signal, or at the earlier of the two; both from the first version.
- **A new node is as simple and as general as it can be** (user, 2026-12-21). Before adding one: can an existing node do it with one more type or setting? Is it useful outside the effect that asked for it? Does it work with only its main input wired? Several inputs that do the same thing with another target become one input and a setting (Phases: one signal and "To", not Next / Go to / Reset).
- **Fast maths is the default** (user, 2026-12-21, #361): Sin/FSin, Pow/FPow and the like become one node; the project setting gives the default (Fast at first) and a node can override it (Project default / Fast / Exact); the converter bakes the result. Done 2026-12-25: `mathPrecision` in `project.lfxsettings`, `precision` on the node (advanced), settled by `MathPrecision.Lower`; the card says which applies. Both ATan2 formulas take Y first (the description of FAtan2 only named the direction as (X, Y)); a test holds them together. On the GPU ATan2 is always fast. The functions `sin` and `fsin` of a GPU kernel and of a node pack's formula stay two: there the author writes the operator itself.
- **Shader precision (half / full) is one project setting** (user, 2026-12-21, #361): never per node or per material. LIBERA decides what is safe in half; time, positions, UVs and noise stay full. Measure on a device first.
- **A number box is dragged left and right to change its value** (user, 2026-12-24, #436: most tools do it, and the drag on the name alone was not found). One mechanism, `NumberDrag`, for every number input of the editor: a new number box gets it too (`--number-drag` names the boxes that lack it). A press without a move edits the text; Shift 10 times, Ctrl a tenth, Esc back; one drag is one undo. A connected preview follows a node parameter during the drag when it goes over as a parameter, never by a compile per move; everything else follows at the release.
- **The nodes marked old are removed before the RC, without a stand-in** (#361, 2026-12-24): Emitter Burst (→ Emission Burst) and Emitter Delta Row 0-3 (→ Emitter Input, Delta Matrix). The rows stay as what Delta Matrix lowers to (`CpuParticleEmitterRuntimeDeltaRow0`-`3`), with the same type ids, so packages do not change.
- **One card with a Type, not one card per type** (user, 2026-12-25, #361): Set Material Param has a **Type** (Float to Vector4); another type removes the value and the wire of the old one, in one undo step. Read Particle By ID and World Field have a pin for each value, so their typed forms are only what the converter makes. The 15 cards for one attribute of a particle (Particle Age, Set Particle Life, …) are in no list and no search: the search for their names finds Particle Stage Input and Particle Stage Output (`GraphConversionRegistry.IsNeverListed`). **Group Input, Group Output, Spawn Input, the output of a Spawnable Group, Particle Input and Particle Output are one card each** (`BoundaryTypes`): the files keep one kind for each type, so nothing is converted and packages stay the same bytes; the lists offer the first type and find it by every old name. A card without a wire takes the type of its first one, or the author chooses it in the Inspector (`BoundaryRetype`: ID, name, pin and what fits stay; the status line names the wires that go). `libera_graph_connect_nodes` gives the type too; `libera_graph_apply_plan` does not, a plan names its kinds.
- **What a package says about a project's shader functions** (user, 2026-12-22, #326; `docs/design/shared-contracts.md` §8.8): for each node pack whose shader functions it uses, the id, the version, a hash of how the used operators are called, and a hash of the shader files (`source`). Other inputs, a missing operator or a missing pack: refused, with the name. Changed maths: the effect plays with the new functions, and one normal log line for each pack and the effect's statistics say so. Never a warning or an error (*why:* a change must reach every effect that uses the operator, U4), and versions are told, never compared.

## Ease with chosen speeds (#448, 2026-12-24)

- One more shape of the Ease node, **Speeds**, with two inputs that only this shape has: the speed at the start and at the end, 1 = as fast as Linear, 0 and 0 = Smoothstep. *Why:* two movements join without a jerk, also when their lengths change while the effect plays; before, an author built it from three F-Curves.
- The formula stands once, in `Core/Shared/Vm/Formulas.lsl` (EaseSpeeds), for both VMs. In programs it is an operation of its own, so the other shapes cost what they did.
- Every Ease card shows its curve, drawn from Core's own nodes.

## Input Property: one start value (#424, 2026-12-24)

- An Input Property has an **Initial value** and no Preview Value: preview and game start with the same value. It counts for a placed effect too when nothing is wired.

## Particles that stay (#465, 2026-12-25)

- **"When life ends" on the CPU and GPU Particle: "Disappear" or "Stay until the effect ends"** (user, 2026-12-25; `docs/design/particle-stay.md`). The value where the normalized Age stops can be set, 1 at first. Finish plays the rest of the life, then the particle disappears; Stop removes at once.
- **The Age itself stops, at stop value x Lifetime** (by recommendation, 2026-12-25): one meaning of Age / Lifetime everywhere is worth more than a clock that goes on, and nothing in the engines gets heavier. A movement that never ends uses Time. At 1 the Age stands a hair below the Lifetime, so no death test and no flipbook needs to know the setting.
- **In a Spawnable Group the end of the instance lets its CPU particles go**, so an instance is never held by its own particles.
- A new sample whose particles stay uses this setting and not a huge Lifetime (CpuDroneShowBreak does; CpuScanDome has no huge Lifetime).

## Large graphs in the editor (#364, 2026-12-25)

- **A level that one leaves is hidden, not taken apart** (`GraphCardLayer`). *Why:* 99% of the time of "back" was taking the cards out of the window, and putting them in again costs nearly as much as making them. A view keeps at most 1000 hidden cards; the oldest levels go first. Undo and every new snapshot make new nodes, and with them new cards.
- **What walks through the cards of a view asks for `IsEffectivelyVisible`**: selection, wires, drops, pictures and agents see the open level only.
- **What changes for the whole project and not by an edit goes through `RefreshOnEveryLevel`, not through `Nodes`** (language, precision, shared names, global Game I/O): a level that opens again is not made anew, so nothing else brings it up to date. It runs when the level opens, because the nodes of a level that is away have no connections. For the same reason a card is made with the layout and not when its node comes. `--graph-cards` compares such a level with a new window, text and picture. A new project-wide setting that a card shows gets a line there.
- **Cards outside the window get no outline** while a level fills: nobody sees it, and it costs a layout and a picture.
- **A changed width of a card only queues the size of the canvas** (`QueueCanvasExtent`): all cards of a level say it when its connections come, and each time every card would be asked for its width.
- **Every card has its place (an empty `Decorator`) from the start.** A child that is added to a panel makes Avalonia go through all visuals of that panel again, so cards added one after another cost more and more. Fill places; do not add children bit by bit. The same holds for taking away.
- **While a level fills, the wires are drawn at most every 0.2 s**: each card that comes moves ends of wires, and that draws every wire again.
- `--graph-cards` limits the number of controls of a card. A part that most cards do not show belongs into a `LazyPart`.
- `Tools/Measure-GraphOpening.py` compares builds; let them take turns. What measures must not walk through the controls of all cards after each step: that was part of an apparent loss of 1.3 to 1.4 times.
- Making cards beforehand in idle time gained nothing in a release build.
- Open: the longest pause of a first visit is about 0.1 s, and about half of it is the garbage collector. Only fewer controls in a card make that smaller; another size of its first generation did not in a short trial.
