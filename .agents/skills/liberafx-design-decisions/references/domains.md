# Domain decisions

The general rules for domains (one job each, connected only through explicit data, contract first) are in `liberafx-new-feature`. Call them **domains**, never "pillars" (2026-12-16).

## Extensibility

- **Extensibility is a domain of its own, although users do not see it** (user, 2026-12-19, #293): how a project adds its own nodes, operators and editor parts is weighed like Field or Topology, not as finishing work at the end. Every batch moves it on by at least one step. Why: the tool is meant to be extended by the projects that use it.

## Field

- **Small Field nodes, combined** (user, 2026-12-20, #350): a new ability comes as a small Field node that answers one thing, and Composite Field combines it with the others. Do not add one more output or mode to Derived Field until it does everything. First case: the velocity of a moving line is a Field node of its own (**Line Velocity Field**, `docs/design/line-velocity-field.md`), masked by the Derived Field's Influence (Composite, Multiply). Before adding a node, check whether the present ones can already do it when combined. *Why:* "a node that can do everything" is hard to understand, and a small node works for ribbons, ropes and cloth alike.
- **No Field library files** (2026-12-06). System-provided category nodes (All Libera Particles / Draws / Ribbons / Fields / Fluids) merge every source loaded in the runtime, filtered by hierarchical tags on effects and nodes; no tag registry file. *Why:* effects placed anywhere should cooperate like actors (many actors feeding one central effect), without file and version management.
- An effect may only use Fields added in its Field Graph. Fields are both published and collected. Start-of-frame snapshot.
- **GPU → CPU read-back is opt-in only**: asynchronous, reduced on the GPU first, shown with a badge in the editor.
- **Field kinds** (#104, 2026-12-09): Primitive (extends Publish Field), Composite (wires between Field nodes in the Field Graph, not names), Procedural, Derived, Simulation.
- **Local Field scope**: a scope sees its own fields and its ancestors' fields (child reads parent: yes; parent reads child or siblings: no). Spawn events carry the parent instance id so a child resolves any ancestor (2026-12-07).
- Scene depth is a Field (GPU only); Collide reads it (2026-12-08).
- Full design: `docs/design/world-layers.md`, `docs/design/field-kinds.md`.

## Topology

- **Producers stay in the Effect graph** (2026-12-06). The Topology graph picks producers by name (Source), applies rules and outputs a named ◆ topology; ribbons read ◆ names. No value or math nodes in the Topology graph.
- **All ribbons go through Topology + the ribbon renderer** (CPU: `libera_ribbon_topology`; GPU: SDK GpuTopology). Do not revive per-system CPU ribbon pipelines or private GPU ribbon shaders.
- Rules restored and kept: Trail, Chain, Radial, Spatial, Shortest Path, Propagation, Merge, Filter, Sequential (2026-12-07).
- **Custom Topology** runs once per point and outputs Link To (another point or none) plus segment width and colour; one bytecode on the CPU Topology VM and a GPU compute shader (2026-12-08). *Why:* a per-point link needs no GPU sort and covers chain, radial and custom patterns.
- **A node interpolates between the points of a ribbon** (user, 2026-12-23, #409; `docs/design/line-interpolation.md`). The user also allowed converting the frozen past asset `GpuRibbonDust` to it, because its old setting Smoothing goes; this is for that one file only.
  - The form (decided by the coordinator by recommendation while the user was away, shown to the user on 2026-12-23 without objection; not the user's words): the node is **Interpolate** in the Topology Graph, and the new points are moved in the ribbon's Render Graph. Each link becomes 2 to 64 pieces, 4 at first.

## Point Sets and Attribute

- **An Engine Model enters LIBERA's own graphs only through Attribute** (user, 2026-12-22, #380): its points and their values (Position, Normal, UV0, colour, columns) are read as a Point Set, and from there every route is free. Procedural Model included: an Engine Model is never plugged into it directly, always through Attribute. As a drawn model it stays the engine's own: patterns come from a written engine material on it, changes of shape from vertex movement in that material (#379). Ask of each new wish which domain it belongs to before adding a special way.
- Point Sets live in their own Attribute layer with a root card; attribute names are plain (`Position`, `Normal`, `UV0`). The four routes Attribute → Emission, → Field, → Topology, → Field → Topology must all compose (#103, 2026-12-09).
- Moving (deforming) meshes are GPU-only.
- **Splines** (#105): Bezier and Catmull-Rom from the start (a type enum the engine passes with the knots; graph-made curves default to Catmull-Rom); one slot may hold several splines told apart by set; fixed arc-length subdivisions per segment.
- **A game does not change a text while it runs** (user, 2026-12-23, #116; `docs/design/text-points.md`): the text is fixed when the effect is exported. The user does not want this at all, so do not plan it as a later stage.
- **Shapes come from Attribute; an emitter has no shape list** (#192, user, 2026-12-23; `docs/design/shape-attribute.md`): the emitter takes a shape by name and picks Points, Surface, Edge or Inside, because particles come from geometry and one shape then also serves Topology, Field and drawing. Emitting at one point stays as it is.
  - Emitter Sphere, Box and Circle went in the step that brought the shape card, the emitter card and the formula inside; the frozen projects were converted once for it (user, 2026-12-23). The GPU kernel operators of these names went too (user, 2026-12-23): inside a kernel use the Location texts of the GPU standard modules. A bare Sphere, Box or Circle keeps the formula in the converter: same places, no table, no effect gets heavier. The Sphere card starts with 32 x 16 segments.
  - The author sees what a shape can do (Solid, Surface, Lines, Points), never "table or formula". A choice that does not fit is grey and says why, and what to do instead.
  - A shape that moves is one frame late for CPU particles, and its card says so; the order inside a frame does not change for it. An imported model has one material at first.
  - A random direction is Random In Sphere, not a shape.
- **Attribute Graph** uses the same top-down card flow as World Field / World Topology; per-point attribute computation is a card holding a value graph (#106).
- **Bones and sockets** (user, 2026-12-23, #165, `docs/design/bones.md`): no new node, a choice "Bones and sockets" inside External Points with its own add menu entry. The card has a check for the rotation: **relative** (default) = the turn since the rest pose, a socket turns with its bone; **absolute** = the bone's or socket's own axes as the engine has them, converted to LIBERA's axes and units. Stored per card, in the package, no cost when nobody reads the rotation. `;` in the list of names starts a new group. **Skeletal Pose Source goes once stage 3 (rotation, velocity) is complete**: no shim, with a release note.
- **Shared Point Sets in engines**: `.lfxpts` assets linked by shape fit, never by search; auto-linking only when importing a `.lfxbundle` (#244, 2026-12-16).
- **A text becomes points through a dialog** (#116, user, 2026-12-23; `docs/design/text-points.md`): type the text, choose the font, OK; the card holds the letters as closed Bezier curves in the form of the Procedural Spline, so neither the project nor the game needs the font. Installed fonts and font files; no Japanese font is shipped and none is offered for download, because people use the fonts their project has a contract for. The dialog shows what the font file says about its licence and one sentence; no mark, no filter, no gate.
- **Points from files** (#115, `docs/design/point-files.md`; decided by the coordinator on 2026-12-23 while the user was away): FBX is the last stage, no Alembic and no USD, and a cloud is thinned to 100,000 points at first, 1,000,000 at most (these shown to the user on 2026-12-23, no objection). Still to be listed for the user: the points stay in the project; the SDF Field has the same axis settings as the card. Menu, card and drop open one import dialog; files of one format share one answer; a file outside the project is named and can be copied in; reading on save is off at first. FBX (stage 5, 2026-12-24, asked for by the user): a reader of our own for binary version 7, meshes only, no library; the axes and the unit of the file are the first settings of the card, the dialog and the SDF Field, and FBX files share an answer only when they say the same. Spread over the surface (stage 4, 2026-12-24, by recommendation, also to be listed for the user): points only, exact by area and kept apart, a fixed seed (0), 10,000 at first, values blended between the corners, size and origin of the model.

## Constraint and later domains

- Constraint only corrects positions; links come from Topology (no Chain/Grid inside the solver) (#193, 2026-12-14).
- **Constraint, the open parts** (#193, 2026-12-20, `docs/design/constraint-domain.md` §11, §12):
  - Broken links: a fourth Events value **Broken links** on the Event Points card, not a card of its own; the topology starts a new strip there, so a ribbon tears (CPU first).
  - Shared chains: Constrain Points gets **Field** and **Field Strength**; each Point Source in the level is one chain; a destroyed source's chain disappears from lines and links in that frame. Only for a set a Constraint owns: without one, a topology over shared points still joins every source in one line and keeps removed points for the grace.
  - World or Local follows the points: shared points = World, this effect's own = Local. The triangle's Constraint tile shows the number and an Edit button into the Attribute Graph; no Constraint graph of its own. Other effects cannot read a World Constraint's result: left out on purpose, an issue of its own if wanted.
  - Collide shapes: a small **Constraint Shape** card (Plane, Sphere or Box), at most 8 a Constraint (one shared constant); the Constraint card stays one per Point Set / system and has one **Collide radius** and one **Collide friction** for all shapes, both 0 at first. The old Collide Plane fields move into the card by the conversion script.
  - A Constraint Shape has a **Matrix** pin (#461, 2026-12-24, the user): the matrix nodes sit beside it in the same graph, and a shape that moves pushes with its own speed and carries along what lies on it. CPU particles and Point Sets; not on GPU particles.
  - A CPU particle's Constraint is a top-to-bottom card graph of its own between Update and Topology (`ParticleConstraintLayer`, place `constraint`), because no math goes between its cards: shapes above, one Constraint Solver below, no Signal pins. (Its place between Update and Topology is replaced by Connect, below.) Math (InvMass, RestScale) stays in Spawn / Update. It always runs; no solver = no Constraint. Point Sets stay in the Attribute Graph, GPU particles in their section.
  - **RestScale** is a pin beside InvMass on CPU particles too; a negative value counts as 0 everywhere.
- **Connect is the stage between Update and Renderer** (#469, user, 2026-12-24, `docs/design/constraint-domain.md` §13): "+" adds Topology and Constraint cards, any number in any order, and they run from top to bottom; no pre / post setting, no automatic order, no limit of one Constraint a particle. A Constraint uses the Topologies above it, ribbons draw at the final places. Choices C1-C8 of §13 are all (a) (2026-12-24): one Topology Graph a card with one or more ◆; the GPU particle uses the same Constraint card; a Topology joins particles where the last Constraint left them (the first group: the start of the step); the rest length of a new link is the distance where its Constraint starts from, after Update for the first one (C6 was measured: the distance at which the Topology joined two old particles made a net lose an eighth of its links), and a new particle's link has the distance at birth; a break belongs to the Constraint and its ◆; ◆ of World and Local Topology are refused; Constrain Points stay in the Attribute Graph. *Why:* the order is then what the author sees.
- **Motion graphics** (#138): no rewrite — cloners = Point Sets + renderer cards, falloffs = Fields. **Decided by the coordinating agent by the recommendation while the user was away (2026-12-23), not the user's words; the user may change it:** "one after the other" is the standard module **One by One** (a group with a sample, not a node; shown to the user on 2026-12-23, no objection); an Input Property has a **Preview Value** that is never exported; one number from the game (`Progress`) replaces the earlier plan of play heads, clips, markers and a time-only evaluation mode, built last and in commits of its own. Only the user closes #138. Design: docs/design/motion-graphics.md.
- **Motion graph of the preview** (#187; decided the same way on 2026-12-23): where each copy stands in the editor's preview is a pure value graph that Core's Render Graph evaluator runs; it lives in a hidden root container (`PreviewMotionLayer`, place `previewMotion`) and is never in a package. Circle, Sphere and Random scatter are ready-made graphs (shown to the user on 2026-12-23, no objection); C# has no formula of its own for them. Design: docs/design/motion-graph.md.

## Pins of Field, Topology and Constraint cards (#455, 2026-12-24)

- **One wire carries everything**: the card that receives it chooses what it uses (velocity, density, temperature of a fluid). So a card normally keeps one output pin.
- **More outputs only where things really part** (points that meet a condition, points that do not), each with a name; no fixed number, and none added by the user.
- **Inputs grow only on cards that gather** (Merge, Composite): a new input with each wire.
- **Fluids and Flow Maps as Fields** (docs/design/fluid-fields.md, all as recommended): **Carry Field** is a card of its own, no pin on every card. GPU readers get a
  finer grid (64 x 64 x 64, 2D 256 x 256) than the CPU. What pushes a fluid is one input pin **Pushed by**, no list. Fluid 2D has **Depth**, 0 = any distance.
  `sampleFlowMap` and `sampleField` are gone: `worldField("Name:velocity", p)` reads every Field. A Flow Map Field is a fluid that stands still, for CPU and GPU.

## Moving shapes and cut loops (2026-12-24)

- **Constraint Shape has a Matrix pin** (#461), and a moving shape pushes with its own speed: what it hits is carried along.
- **A Loop strip that Filter cuts is open** (#451): a cut must be seen where it is made.
