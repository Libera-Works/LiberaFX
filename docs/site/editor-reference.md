---
title: Editor Window and Panel Reference
---

[Home](index.md) · [Graph authoring](authoring.md) · [Built-in nodes](node-reference.md)

# Editor Window and Panel Reference

New to the editor? Follow the [workspace tour](workspace-tour.md) first. Use this page to find a panel by task or menu name.

See [editor terms](glossary.md#editor) for dock, inspector, outliner, and MCP.

Most editor tools are dockable panels rather than separate windows. Open them from
**Window** or **View**. Panels that read the graph normally follow the active
document tab. Menu names use the English UI. Captions identify localized captures. Screenshots show
the editor with bundled sample data, not engine rendering.

For graph node definitions that mark fields as advanced, use **Advanced** on the
node or its inspector to reveal them. Connected input and output pins remain
visible when collapsed, as do the associated advanced parameters in the
inspector and inline on the node. The node labels the displayed value as the
fallback used when disconnected, not the live connected value. The summary counts modified advanced values, advanced
connections and field errors; node diagnostics are reported separately. Opening or closing this view does not change the project or undo history. Field errors belong to the inspector draft: discarding that editor or replacing
the value clears its error without clearing a different inspector's draft.

[Workspace and editing](#workspace-and-editing) · [Animation](#animation) ·
[Engine connection and diagnostics](#engine-connection-and-diagnostics) ·
[First launch and settings](#first-launch-and-settings)

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Authoring workspace

| Screen | Where to find it | How to use it |
| --- | --- | --- |
| Main window and document tabs | **File → New / Open** | Open multiple documents, switch tabs, save the current document, and use **Save As** for an experimental copy. Each document opens on its [root cards](#a-new-document-the-root-cards). On Windows (MSI) and macOS, double-clicking a `.lfxproj` file also opens it. Docking a tool elsewhere does not change the document. |
| Graph canvas | Open a document | Place nodes, connect compatible pins, and enter a Group to see its child graph. Use the breadcrumb to return to the parent. See [Graph authoring](authoring.md). |
| Reroute | Right-click a connection → **Add reroute** | Insert a routing point without changing the connection semantics. Drag its dot to draw one more wire to another node; drag the area around the dot to move it. If nothing goes into the reroute yet, drag the dot to the left to wire its input. Signal outputs still allow only one destination. |
| Divide by the frames | Select the cards of one part → right-click → **Add comment**, once for each part. Then right-click → **Divide by the frames** | Each comment frame becomes a part of the graph: values go from frame to frame by name instead of by a long wire, nodes that only read the particle stand in each frame that uses them, and the cards are placed anew. The effect stays the same, and it is one undo step. Cards outside the frames keep their wires. |
| Named Reroute | Node List → **Named Reroute Declaration / Usage** | Pass a named value (`name ▶`) across a graph without drawing a long physical wire. Declaration accepts one input (with optional passthrough); Usage outputs the matching declaration's value. |
| Search anything | **Edit → Search anything** or `Ctrl+P` by default | Search across commands, nodes, and assets. Use the arrow keys to select a result and Enter to run or open it. |
| Outliner | **Window → Outliner** | Browse graph nodes and select one without locating it manually on the canvas. |
| Node List | **Window → Node List** | Search and drag nodes onto the graph. The catalog includes built-ins and definitions from the active project, not every known project definition. |
| Properties and inspectors 1–4 | **Window → Inspectors** | Edit the selected node's values, options, and connections. Use the lock beside the node name to lock or unlock its parameters. Open another slot to keep a second inspector available. |
| F-Curve | **Window → F-Curve** | Edit numeric animation keys and interpolation. Choose the channel or curve first, edit its keys, and use the shared playhead to inspect timing. |
| Timeline | **Window → Timeline** | Set playback range, scrub or step, and author timed Signal keys. Preview playback and the F-Curve pane share the playhead. A preview loop does not define runtime lifetime. |
| Playback controls | Timeline and workspace transport | Play, pause, seek, or step. Use the engine connection status to distinguish moving the playhead from successfully displaying a frame in an engine. |
| Color editor | Open a color control in the inspector | Edit color channels and alpha. **Hex sRGB** is the color as a web page or a paint program writes it; R, G, B are linear light. Editable color curves, where exposed, are opened from the corresponding curve control. |
| Particle Flow | Double-click a **Particle** card | Edit Emission, Spawn, Update, Connect and Renderers, on the CPU or the GPU. See [Particles](cpu-particles.md) and [Particles on the GPU](gpu-particles.md). |
| Procedural workspace | Double-click a Procedural Model, Texture or Material | Edit the producer's ordered Flow in the main window. It can also be shown as nodes: use the **Stack / Nodes** switch at the top. Connect a Procedural Model to a Model renderer's **Model** pin, a Procedural Texture to a Procedural Material's **Texture 0**–**3**, and a material to a renderer's **Material** pin. Renderers have no texture pin. See [Procedural resources](procedural-resources.md). |
| Effect lifetime | Inspector, after clicking empty space in the root Effect Graph | Change **End automatically when idle** in the **Effect lifetime** card. The setting is available from the root graph, not nested graphs. |
| Sprite Animation | **Window → Sprite Animation** | Author sprite animation and composition data using the atlas, cells, and timeline. Previewing a composition in this pane is different from drawing a compiled package in an engine. |
| Graph Problems | **Window → Graph problems** | Review graph diagnostics while editing. Resolve missing or incompatible definitions and connections before retrying compilation. Below them, **Not drawn everywhere** lists the nodes that one of the project's [target renderers](engine-differences.md#check-renderers) does not draw. |
| History | **Window → History** | Browse the edit history as a branching tree, select a state to navigate, and pin useful states. Editing after moving back creates a branch; this does not create a Git commit. |

Select a connection by clicking its wire; Ctrl-click toggles individual wires and
nodes. Drag a selection box across nodes or wires to select them; hold Ctrl to
extend the selection. Delete removes the selected nodes and wires. Right-click a selected wire and choose **Add reroute** to insert a routing
point; selected wires that leave the same output share one. During a drag, affected wires are drawn above the
nodes, including outside an expanded child canvas; settled wires stay below nodes.

The breadcrumb bar shows the document and its graph or workspace path. Use
**Back** and **Forward** to revisit graph, particle and procedural locations, or click
a segment to return to it. Navigation does not add an edit to History.

For MCP, `libera_graph_read` lists node IDs and connection port IDs.
`libera_graph_insert_reroute` inserts a point on the specified connection;
`libera_graph_remove_reroute` removes a connected point and reconnects its source
and destinations. Use the exact IDs returned by the graph.

## Projects, assets, and shared groups

| Screen | Where to find it | How to use it |
| --- | --- | --- |
| Local projects | **Window → Local projects** | Find local effect project files and open them as documents. Use Settings for team/project profiles, which control node and group directories. |
| Content / engine assets | **Window → Content** | Browse assets for the selected source or project. Where supported, drag a typed asset onto a compatible graph target or assign it through the inspector. A matching filename does not establish a binding. |
| Resources | **Window → Resources** | Inspect the active effect's resources and their engine references; use the resource action appropriate to the selected item. |
| Asset References | From an asset or resource's reference action | Inspect use sites before replacing a binding. Separate reported references from assets that merely look similar across sources. |
| Resource Identity | From resource or binding details | Inspect the binding's source and engine identifier. Preserve portable identity rather than substituting a machine-specific file path. |
| Configure Group Items | From a Group's inspector | Select the parameters or ports that should appear at the group boundary. Instances can edit exposed values without editing a locked shared asset. |
| Group Updates | When linked Group assets have available updates | Review versions and explicitly decide whether to update them or retain their saved revisions. The values you set on each use stay ([Groups](groups.md#reuse-it-in-other-effects)). |
| Revision history and graph diff | **Edit → Revision history and graph diff**, or from the resource version control action | Inspect Git-backed revisions and compare graph changes. This is separate from the editor's undo history. |
| Compare graph files | **Edit → Compare graph files** | Select saved graph files and inspect the comparison. Opening a diff does not merge or modify either file. |

## Engine connection, diagnostics, and assistance

| Screen | Where to find it | How to use it |
| --- | --- | --- |
| Debug (engine connection) | **Window → Debug** | Check preview transport and client status. The runtime debugger area can start or disconnect a supported CPU debug session, toggle breakpoints, and pause, step, resume, or locate the current node. Keep debug invitations private. |
| Preview connections | **Window → Preview connections** | Manage authorized preview connections and inspect connected clients. A connected client or accepted transfer is not proof of rendering. Preview invitations are separate from debugger invitations. |
| Native preview profiler | **Window → Native preview profiler** | Inspect timing samples and cost/history charts from the native preview. These timings do not benchmark other engines or target platforms. |
| Live Game Instances | **Window → Live Game Instances** | Work with a connected, opted-in game session. Check the target instance and connection state before sending changes; this is separate from ordinary asset export. |
| Log | **Window → Log** | Read recent editor messages when graph compilation, resource binding, or preview does not behave as expected. Check for private paths before sharing logs. |
| Crash report drafts and destinations | **Window → Crash report drafts and destinations** | Review locally available crash information before choosing what to copy or share. |
| MCP connection | **Window → MCP connection...** | Inspect the local editor tool connection and setup information, and install the bundled AI operator skill. Keep connection credentials private. AI clients can read these guides through MCP; see [Connect an MCP client](mcp-guide.md). |
| AI Chat | **Window → AI Chat** | Configure a supported chat connection, review graph context or attached references, and inspect any proposed edit before approving it. Sending a prompt and approving a graph edit are distinct actions. Reading the graph and the bundled guides runs without asking; every graph edit asks first. |

## Settings, layouts, and dialogs

Settings lists its categories on the left and shows the selected one on the right. Type in **Search settings** to keep only the categories whose page mentions the words. The first pages are preferences for this PC. The pages under **Project** belong to the active project; except **Projects and Folders**, which says on this PC where the project is, they are saved in its Project settings file. **Plugins** holds the inspectors and extensions installed on this PC.

| Screen | Where to find it | How to use it |
| --- | --- | --- |
| Settings → Appearance | **Edit → Settings** | Set the editor language and node-name language independently, then choose the theme and accent. These settings do not rename nodes saved in a project. Below them, choose the editor font and size, and the default font and size of comment nodes (empty uses the editor font). A comment node can also set its own **Font** and **Font size** in its Inspector. **Reset fonts** returns to the defaults. |
| Settings → Undo history | **Edit → Settings** | Set the in-memory undo budget (default 256 MB, or unlimited) for open documents, and choose whether a saved project keeps all undo history, the last entries or none, for you or for everyone in the project. When an open document exceeds the memory budget, older unpinned branches and oldest unpinned states are trimmed automatically while pinned states and the current state are kept. |
| Settings → Shortcuts | **Edit → Settings** | Inspect or change command bindings and graph/curve navigation controls. The shortcuts in these docs refer to defaults. |
| Settings → Recovery | **Edit → Settings** | Switch the [copies of unsaved work](#recovery) on or off, and choose how often they are written. |
| Settings → Servers | **Edit → Settings** | View or change the editor's MCP and preview ports, and allow preview from other computers (off by default). Update the corresponding client connection when needed. |
| Settings → Project → Projects and Folders | **Edit → Settings** | Choose a profile and supply its node directory, group asset directory and Project settings file (the full path of the file with the render target slots and shared names; empty: a local file nobody else sees). Below them: the [precision of Sin, Pow and the like](scalar-math-nodes.md#precision) for the whole project, saved at once. Switching profiles changes future discovery, not the contents of open graphs. |
| Settings → Project → Render Targets | **Edit → Settings** | Edit the active team project's [render target slots](render-targets.md#render-target-slots-project-settings) (at most 8): name, R/G/B/A labels and signed range, blend, clear value, depth test and consumer. **Restore defaults** brings back the Distortion slot; **Save slots** applies the list. The slots are saved in the project's Project settings file (Settings → Project → Projects and Folders), so everyone who points at the same file shares them. |
| Settings → Project → Material Parameters | **Edit → Settings** | The named values that your own engine materials can read for each particle: LIBERA FX's and the project's. Add one here; see [Material Parameters](material-parameters.md). |
| Settings → Project → Global Game I/O | **Edit → Settings** | The inputs and outputs that all effects of the project share: name, kind, type, initial value and note, with the number of effects that use each. A field is saved when you leave it. Below the list, a folder for each plugin where the editor keeps the names as code. See [Global Game I/O](game-io.md#global-game-io). |
| Settings → Project → Node Packs | **Edit → Settings** | The project's `owner` name and its [GPU node packs](node-packs.md#own-gpu-nodes), with a checkbox for each pack. |
| Settings → Project → Quality and LOD | **Edit → Settings** | The active team project's five [quality tier](quality-lod.md#project-presets) slots (name, used, default tier) and its LOD presets (name, distances in metres). **Save** writes them to the project's Project settings file; effects pick up a changed preset the next time they compile. |
| Settings → Project → Target Renderers | **Edit → Settings** | The [renderers](engine-differences.md#renderers) that the game can run with, one checkbox each below its engine, with its Feature Level. A click is saved at once in the Project settings file. An effect uses the renderers of its own target engines; the **Target engines** card in the root settings names them. |
| Settings → Plugins → Inspectors / Extensions | **Edit → Settings** | Manage extensions, inspector providers, default inspectors, and plugin commands. Review the trust prompt before enabling third-party code. |
| Layout presets | **Window → Layout presets** | Save, select, or manage docking presets, or restore the default layout from the layout menu. Layout changes do not edit the effect graph. |
| Startup setup | During initial setup | Choose the initial editor settings when prompted. These can be reviewed later in Settings. The splash screen only indicates startup. |
| Unsaved changes | Closing a modified document or workspace | Choose whether to save changes, discard them, or cancel the close. File open/save/export dialogs select the destination or source; the editor's VFX export creates an `.lfxp` package. |
| Getting started / Documentation / Check for updates / About | **Help** menu | Open built-in help, open this documentation on the web (in the editor's language), check for a newer release, or see the version. **About → Licenses** lists the third-party software the editor includes and its licenses (the same text as `THIRD-PARTY-NOTICES.txt` in the download). A build you made yourself shows "development build" instead of a version and is not offered updates. See [Engine integration](engine-integration.md) for installing the current release SDK. |

Specialized confirmation dialogs appear inside these workflows, for example when
trusting an inspector provider, managing resource or sprite data, reviewing a
chat action, or copying diagnostic details. Review the selected target and action
before accepting. Operating-system file pickers vary by platform.

## Workspace and editing

### A new document: the root cards

![The root cards of the ReferenceExplosion sample: Attribute Graph on top, World Graph, Effect Graph and Local Graph in the middle, Draw at the bottom](images/editor/root-cards-en.png)

A new document opens on its root, not on a graph canvas. Five cards show where
the effect's data lives and how it flows:

* **Attribute** (top) holds Point Sets: the points of a model and the values
  they carry. Each Point Set has a badge for where its points come from (this
  effect, an engine mesh, the game, a shared library or particles) and its
  point count. See [Point Sets](point-sets.md).
* Every connection between the cards has an arrow. An arrow is faint until the
  effect uses that connection, then it turns solid and bright: Attribute → World
  Graph, Effect Graph or Local Graph when something there reads a Point Set;
  Effect Graph → Attribute when particles become a Point Set (Particle Points,
  event points, Topology Points); Effect Graph → Draw when a renderer draws.
* **World Graph** (left) is shared with every effect in the world through tags.
  Its triangle holds **Field** (top), **Topology** (bottom left) and
  **Constraint** (bottom right). Each tile shows how many there are and an
  **Edit** button. Field and Topology open their own graph (World Field, World
  Topology). Constraint opens the Attribute Graph with the **Constrain Points**
  card selected, or a list of Point Sets when there are several: a Constraint on
  shared points counts here, one on this effect's own points counts in Local
  Graph, and a particle's own Topologies and Constraints are inside the particle, in its stage [Connect](constraints.md#connect). The arrows between the corners turn bright when the effect uses them, for example
  a topology Source that names a remembering Field. The tip of the card's title says what
  runs first: Fields at the start of the frame, then the effect step, then
  Constraints, then topologies.
* **Effect Graph** (middle) is how the effect looks: particles, renderers and
  Spawnable Groups. Most of the work happens here. The card has a
  small drawing of the whole graph, with CPU particles, GPU particles and Direct
  Draw in their own colours; press it, or **Edit Graph**, to open the graph.
  The line below is for a comment: it is the first line of the top Comment card
  in the Effect Graph (a comment with cards inside is passed over), and writing
  here changes that card or makes one. The three icons count CPU particles, GPU
  particles and Direct Draw, with those inside Spawnable Groups; a 0 is faint.
  Between it and World or
  Local, a solid line means the effect reads (a Field read, a ◆ name drawn) and
  a dashed line means it writes (tagged particles collected into a Field, or
  particles used as a topology Source); like every arrow, it is bright only when
  used.
* **Local Graph** (right) is the same triangle inside this effect only, per
  scope (the root and each Spawnable Group). The **Edit** buttons on its Field
  and Topology tiles open the Local Field and Local Topology graphs, or the
  Local screen when the effect has Spawnable Groups;
  see [Local Field](local-field.md) and [Local Topology](local-field.md#local-topology).
* **Draw** (bottom) holds the **Draw Stack**: the order in which the renderers
  draw, per scope, with Sort Groups that sort against other effects (see
  [Draw order](draw-order.md)); and **Quality and LOD**, the Draw Stack's
  second page: one table of draws, renderer cards and Spawnable Groups with a
  check per quality tier, and one card per tier for its LODs (camera
  distances), edited in the Inspector (see [Quality and LOD](quality-lod.md)).

A particle's own Topology Graph is opened from the particle, not from the root.

World Field, World Topology and the Attribute Graph open as a flow of cards
from top to bottom rather than a free node canvas: the wires decide the order,
so there is nothing to lay out. A card that holds a graph of its own (Custom
Topology, Point Attributes) has an **Edit Graph** button.

Select **Edit Graph** on a card to open that graph; the breadcrumb at the top
returns to the root. Saved documents open on the same cards. Click empty space
on the root to show the effect's **Effect tags**, **Effect Warmup** ([warmup](time-and-determinism.md#effect-warmup)), **Fixed Step** ([fixed step](time-and-determinism.md#fixed-step)) and **Target engines** settings in
the Inspector. **Target engines** chooses the engines the effect is made for; each engine asset is set once per
target engine and **Export VFX...** writes one package per engine (see
[Engine resources per engine](production-workflow.md#engine-resources)).

Every save records what the project depends on: custom node types and definition files, group assets with their
revision, engine asset paths, and the editor and format versions. When a project
opens, the Log lists anything that is missing or different here; the project
still opens. **File → Export Archive...** gathers the project, its group assets
(`groups/`, a group library holding each linked group with the revisions the project links) and its custom node
definition files (`nodes/`; two files with the same name keep both, one under a name with its node type id) into
one empty folder with `archive.json`, which lists the dependencies and what could not be
collected (engine assets stay in the engine project; standard groups ship with the editor). Before you choose the
folder, **Include the undo history** decides whether the earlier states of the effect go with it. Leave them out when
others get the archive, or for a small file; your own project keeps its history. To use an archive on
another machine, point a team profile's node folder at `nodes/` and its group
folder at `groups/`, then open the project. `groups/` also holds a copy of the project's
Project settings file as `project.lfxsettings` (render target slots and shared names). A node whose definition is still
missing opens as an unknown node (see
[Troubleshooting](troubleshooting.md#a-node-shows-unknown-node)).

Placement is explicit in every graph: an unconnected **Emitter Matrix** or
**Draw Matrix** is the world origin. Wire an **Owner Matrix** node to follow the
actor that plays the effect (Emitter Matrix for particles, Draw Matrix for
fluids and Direct Draw).

### Main window and graph

![LIBERA FX with the CpuFountain sample's Effect Graph open, the Inspector at right and the Timeline below](images/editor/workspace-en.png)

1. **Document tabs:** select `CpuFountain.lfxproj` to edit the sample rather than the adjacent untitled document. For your own experiment, use **File → Save As** before editing the sample.
2. **Breadcrumb:** shows where you are, here `CpuFountain.lfxproj › Effect Graph`. Select the document name to go back to the root cards; the arrows step back and forward through the graphs you visited.
3. **Graph canvas:** CpuFountain wires a generated **Glow texture** into a **Glow material**, and the material into the **Fountain** Particle's sprite renderer. **Owner Matrix** places the emitter at the actor that plays the effect. The zoom and framing controls under the canvas only change what you see.
4. **Tool tabs:** use the right-side tabs to switch between the Inspector, Outliner and Node List, and below them Resources, History and Debug, without leaving the active document. Docking and resizing the panels do not change the graph.
5. **Transport:** the bottom bar shows the current frame, preview range, FPS, speed, **Game FPS** (plays the preview in whole frames of a game's frame rate, for example 30; empty = the editor's own rate; see [Fixed step](time-and-determinism.md#fixed-step)) and whether a preview viewer is connected. It is not a runtime lifetime editor.

![The CpuFountain Effect Graph framed: Owner Matrix and Glow material feed the Fountain Particle](images/editor/workspace-graph-en.png)

#### Small pictures of what a card uses

A card shows a small picture of what it works with, so you see a wrong choice at once.

- A **Procedural Texture**, **Procedural Material** or **Procedural Model** shows its own result. These pictures are open at first.
- A node that chooses a **Point Set** by name shows its points, or the line of a spline. With a **Point Set Weight** you see only the points that it leaves. Fields derived from a Point Set and stage nodes on the GPU show it too.
- A node with one of these results wired in shows that result. These pictures are folded at first.
- An **Engine Texture**, **Engine Material** or **Engine Model** shows the picture that its engine has of the asset, and so does a node that one of them is wired into. The editor asks the engine for a picture when a card shows it, so the engine must be [connected](#engine-connection). A picture that came once stays until you close the editor, also without the engine. When it comes, the card grows downward; an automatic layout of the graph leaves room for it. Until then, and when the engine has no picture, a node that the asset is wired into shows one line with a small icon and the name. An **Engine Mesh** of a Point Set shows its points when the engine has sent them, and else this picture.

The picture button in the header of a card folds or opens the pictures of all cards of that kind. **Procedural Texture**, **Procedural Material** and **Procedural Model** count as one kind, so one click folds them all. The editor remembers this for you; the project does not change. Pictures show time 0 and do not move. Instead of a picture you may read **Not found** (no Point Set has this name), **No source yet**, or **Known while playing** (for example live particles or points from the game).

#### Figures in a comment {#comment-figures}

A comment can hold an image, and a figure that LIBERA FX draws: lines, points, arrows, words and the course of a formula. A figure is kept as data. It has the colours of your theme and stays sharp at every zoom.

- **From the cards:** put the comment around the cards and click **Make a figure of the curves and shapes in this frame** in its header. F-Curves share one figure over their seconds, other curves share one from 0 to 1, and each shape or path gets one of its own; there are up to four. The figure shows the cards as they were at that moment; click again after a change.
- **With an AI assistant:** ask for it, for example "explain this frame and draw how the alpha goes on". The assistant says what to draw (`libera_comment_set_figure`), and LIBERA FX draws it.

One **Undo** takes a figure back. The bin in the header removes the image, and when there is none, the figure.

#### Show only the inputs in use {#folded-inputs}

A card with four or more unused inputs has a button with three lines in its header. Press it and the card shows only the inputs that have a wire or a value other than their default; the last line says how many are left out, for example **16 more**. Press that line, or the button again, to see all inputs. While you draw a wire, the card offers all its inputs, so you can still connect a folded one. The project remembers which cards are folded. Folding changes only the look of the card: values, wires and the package stay the same.

### Outliner, Node List, and Properties

| Find an existing node | Add a node |
| --- | --- |
| ![Outliner listing the nodes of CpuFountain](images/editor/outliner-en.png) | ![Node List with search and built-in entries](images/editor/node-list-en.png) |

![The Inspector showing the selected particle Fountain](images/editor/inspector-en.png)

Use **Outliner** to select a node already in the active graph. Switch to
**Inspector** to inspect that node. With nothing selected, the inspector shows
the graph-level options instead; a different selection can expose a different
set of fields. Use the lock control if you want to keep an inspector on one
selection while examining another with a separate inspector slot.

Drag left or right on a number box to change its value: **Shift** is 10 times as
fast, **Ctrl** a tenth, and **Esc** gives the old value back. One drag is one undo.
Click the box to type a number instead. **fx** at the end of a row turns its value into a formula:
see [Write a formula in a number field](authoring.md#formulas).

The **Quality** button of the Outliner makes the nodes that the checked quality
levels leave out half transparent. See
[See one level in the graph](quality-lod.md#quality-view).

Use **Node List** to look up a type and drag it onto the canvas. Finding a type
doesn't establish whether it can connect to a particular pin. Check the pin type
and whether it carries a value or a Signal before wiring it. See the
[built-in node reference](node-reference.md) for the base pin definitions.
Node List, the canvas node-add search and Search anything accept the original
English node and category names as well as translated names. User-named nodes
and assets keep their own names.

<a id="node-availability"></a>
#### Where nodes are usable

Every node type says in its definition where it is usable: the Effect Graph, a
Spawnable Group, an Emission graph, a particle stage (and whether it runs on CPU
and GPU), a CPU or GPU Render Graph, a
Custom Topology or Point Attributes rule, or the World Field, Topology and
Attribute graphs. The Node List, the right-click **Add Node** menu, the node
search, the candidates when you drop a wire on empty canvas and the MCP node
tools offer only the types usable in the graph you are in (the Node List dims
the others and shows why). Inside a **Particle** card with **Runs on** set to **GPU**, nodes left from a switch or paste that do not run on the GPU appear in grey with the reason why. The [node reference](node-reference.md) lists the
places of each node under **Usable in**.

A node can still arrive where it is not usable, by paste or in an older file. It
stays, with a **red frame**; its tooltip, the Inspector and **Graph problems** say why.
The node that owns that graph shows a red frame too, so you can follow the way
down from the root. Compiling or previewing fails with an error that names the
node and its graphs until you remove it or move it. A paste that would put a
container, a stage-only node or a boundary node in the wrong graph is refused.
Reroutes and group boundaries are usable everywhere, but a wire whose type the
graph cannot carry (a Signal in a Render Graph, an integer in a GPU Render Graph)
is refused.

### Search anything

![Search anything with Emission typed, listing matching nodes of CpuFountain](images/editor/search-en.png)

Open **Edit → Search anything** or press `Ctrl+P`. For example, type `Emission`
in CpuFountain and choose a **Node** result to navigate to it. Read the result's
type before pressing Enter: a graph result opens a graph, a panel result opens a
tool, and a Group library result can insert an instance. Use Escape to close
without running anything. Built-in result categories and panel names also accept
their English names, independent of the interface language.

### History

![History panel: the edits as a tree with two branches, and the active edit marked at its left](images/editor/history-en.png)

Open **Window → History** to browse edits in the current session as a connected,
branching tree. The header shows the current branch, active edit, state count,
and estimated memory usage (along with the configured in-memory budget). The
highlighted path marks the active state. Select an earlier node to jump back to
that point, or pin states you want to revisit (entries start unpinned; pinned
states appear in the jump bar above the tree so you can jump back to them in one
click). Editing after moving back starts a new branch without overwriting the
original trail. Older uninterrupted history is compressed into expandable blocks,
and when the in-memory budget is exceeded, older unpinned branches and oldest
unpinned states are trimmed automatically while pinned states are kept.

### Revision history and graph diff

![Two saved revisions side by side: the changed node has a purple frame, the new one a green frame, and the list below names both](images/editor/revision-history-en.png)

Open **Edit → Revision history and graph diff** to inspect differences between
saved files. For a Git-tracked project, enable **Git** under **Settings → Extensions** once and restart the editor. Then refresh the revision list, choose two
saved revisions, and run the comparison. To compare two saved copies directly
(such as unversioned files or bundled samples), use **Compare Graph Files**.
This view is read-only and does not merge changes or modify files.

## Animation

### Timeline and transport

![Timeline with two Preview keys and one Runtime key of an Input Signal, and an F-Curve below them](images/editor/timeline-en.png)

#### Preview range: Auto or your own {#preview-range}

By default the preview range is **Auto**: the preview plays until the effect
ends, then starts over, so you never have to look up how long an effect is. The
editor measures the length by playing the effect on the same runtime the engines
use, from 0 s until it has finished (its emitters are done, its particles have
died and nothing is pending). **End automatically when idle** does not matter here: it
only decides whether the engine removes the finished instance. While the **Auto**
check box beside **Range** is on, the range boxes are locked and show the
result, for example `0`–`3.73`; the check box's tooltip shows `Auto 3.73 s`, or
`Auto …` while it measures. The
length is measured again when you change the effect.

An effect that does not end on its own shows `∞` as its end and keeps playing without
wrapping; the timeline scrolls along with the playhead. That is the case when:

* it keeps emitting or never goes idle (a continuous emitter, a root Draw with
  no lifetime, waiting for a game Signal) and does not end within 60 s;
* it has a GPU fluid (a fluid has no lifetime);
* its GPU particles cannot be shown to end (see below).

GPU particles run on the GPU, which the editor does not run, so their end is
worked out from the compiled program: a GPU particle dies when its Age reaches its
Lifetime, so they end at the **last spawn + the longest Lifetime** its Spawn graph
can write. The last spawn is 0 s for a burst at the effect root, and the
end of the rest of the effect for a burst in a Spawnable Group or one fed by an
Emission card; children of GPU events end one Lifetime after the last of their
parents. The Lifetime must be made of constants (random ranges, `+`, `*`,
`min`, `max`, `clamp`, `lerp` and similar are fine). They count as never ending
when they spawn at a rate, their rate is wired, an Update graph rewrites Age or
Lifetime, the Lifetime reads anything else (time, attributes, noise), or they
live longer than 60 s. Set your own range for these.

Clear **Auto** to set **your own range**: the boxes unlock, starting from the
range on screen, and you type a start or an end (for example 0–1 s). It is saved
in the `.lfxproj`, so everyone who opens the file gets the same range, and the
change can be undone. Check **Auto** again to go back, also to an endless `∞`
range, without typing anything; the saved range is removed. The
range is kept in seconds, so changing **FPS** keeps it. The MCP tool
`libera_preview_range` reads and sets it too.

#### Preview motion: move the effect while you watch {#preview-motion}

**Preview motion** (the button at the left of the playback tools; its panel stays open until you click the button again or press Escape) moves the effect's owner in the
connected engine previews, so you can check what depends on movement: **Spawn
per Unit Distance**, **Inherit Velocity**, trails and ribbons. The owner reaches
the effect through its **Owner Matrix**, as in a game; an effect without an Owner
Matrix node does not move.

| Motion | What it does |
| --- | --- |
| **Stationary** | The owner stays at the origin (the default). |
| **Circle** / **Sphere** | The owner orbits the origin: set the **Radius** in metres and the **Speed** in radians per second. |
| **Drag by hand** | Drag on the **motion pad**, a top view of the preview (X to the right, Z up), the way you move an actor with a manipulator in an engine viewport. How fast you drag is how fast the owner moves. **Height Y** sets the height. **When you let go** chooses **Stay there** or **Go back to the origin**. |
| **Path** | The owner travels through points along a smooth curve at **Speed** metres per second. Type the points one per line (`x, y, z` in metres), or drag on the pad and click **Add point**. **At the last point**: **Loop** goes on to the first point (the path is closed, nothing jumps), **Ping-pong** goes back the same way. **Face along the path** turns the owner so its forward (+Z) points the way it travels. |
| **Random scatter** | Several copies of the effect play at once (**Count**, 1 to 64), each at a random place inside a box around the origin (**Box half size** `x, y, z` in metres), optionally turned by a random angle around Y (**Random turn around Y**). The places are drawn again on every loop; the **Seed** picks which places. Each copy is its own instance of the effect, placed by its own Owner Matrix. The copies and the previewed effect step together in the engine's shared effect world, so they write to and read from [World Fields](fields.md) together, the way game instances do: the wind every copy publishes adds up, and each copy reads the others'. When the count changes, every instance starts again and catches up to the preview time together. |
| **Graph** | A **Motion graph** says where each copy stands. Set the **Count** and click **Edit Graph**. |

**The Motion graph** is a small value graph that runs once for each copy. The node **Preview Copy** gives the number of the copy (**Index**), how many play
(**Count**), how often the timeline has started again (**Loop**) and a **Seed** that differs for each copy and each loop; **Time** gives the seconds of
the timeline. Wire a matrix, for example from **Transform**, into **Render Output**: metres, Y up. A new graph is a ring that turns. Random nodes without a wired
Seed draw a new place for each copy in each loop; wire **Index** into Seed to keep the places. Nodes that remember something and Signals are not offered,
because the same time must always show the same place. If the graph cannot run, the copies keep the last graph that could, and the panel says why.

**Edit as graph**, beside Circle, Sphere and Random scatter, turns that motion with its settings into a Motion graph that you can change.

Circle, Sphere, Path and Graph follow the timeline, so scrubbing shows the owner at the
same place every time. The pad shows every owner as a dot with a tick for the way it faces. **Pad size** only changes how much of the scene the pad
shows.

The motion is saved in the `.lfxproj` (never in a package), so everyone who
opens the file previews the same motion, and a change can be undone. Where you
dragged the owner is not saved. The MCP tool `libera_preview_motion` reads and
sets it, and can move the owner like a drag.

Scrub or step the playhead to inspect timing, then connect
a supported engine viewer to see the rendered result. Use the timeline toolbar's
**Zoom Out** / **Zoom In** buttons to adjust the visible time span and the clock
toggle to switch ruler and key time labels between seconds (the default) and frames.

**Loop** replays the range. The box beside it sets how many passes to play:
**0** loops forever, **N** stops on the last frame after N passes; the label next
to it shows the current pass (for example `2 / 5`). When the timeline wraps, only
the displayed time goes back: the effect's own time keeps running, so particle
lifetimes, Fields and Signals never rewind. A seek, **Stop** or a new range
starts the effect again from the beginning. The timeline starts playing by
itself when the first engine connects (connection count 0 → 1); later engines
do not change a paused timeline.

To author a timed Signal, select a compatible Signal input node and use one of
the two add-key actions in the Timeline. **Preview Signal** is for editor preview;
**Runtime Signal** is authored for supported runtime package export. Drag a key
diamond to retime it; select it before editing its time or deleting it. Neither
kind of key is a substitute for a **Life Time** node.

Continuous preview playback is no longer capped at 120 seconds, and long
forward or backward timeline seeks catch up incrementally across frames within a
per-frame step and time budget so the editor and engine viewports stay
responsive. While catching up, the preview status shows seeking progress;
issuing a new seek, pressing Stop, or editing the graph cancels the previous
catch-up immediately. Manually sent Editor Send signals and external engine
inputs cannot be replayed on arbitrary backward seeks.

### F-Curve

![F-Curve pane with a curve of four keys; the second key is selected, and its time, value and slopes stand above](images/editor/f-curve-en.png)

Select a **Scalar F-Curve** node to show its curve. Add or select a key, then edit
its time, value, and interpolation in **Selected key**. Slope fields apply where
the interpolation supports tangents. Use **Frame all** if the keys are outside
the visible range. This pane shares the preview playhead with the Timeline, but
its keys produce values rather than triggering Signals.

<a id="f-curve-tables"></a>
#### F-Curve tables

When the effect is converted, every F-Curve becomes a table of evenly spaced
samples over its keys' time range. The runtime reads the table, so every curve
costs the same however many keys it has, and the CPU and the GPU give the same
values. The line in this pane is the table's value, which is what plays. The
keys stay where you set them. Weighted tangents are included in the table.
Before this change the runtime ignored them, so a weighted curve played
differently from what this pane drew.

The settings are under the effect's **F-Curve tables** card (Advanced, with
nothing selected on the root graph): **Bake F-Curves into tables** (on by
default), **Samples per curve** (512) and **Precision** (8, 16 or 24 bit;
16 by default). A Scalar F-Curve node can override each one in its own Advanced
parameters (**Table**, **Table samples**, **Table precision**). More samples
and bits only use more memory: 512 samples at 16 bits are 1 KB per curve. With
**Table** set to **Off (exact keys)** the curve evaluates its keys exactly
instead. Before the first key and after the last key the curve holds its end
values. A jump (the end of a Constant key, or two keys at the same time) moves
to the nearest sample and stays a sharp jump; with 512 samples it lands within
0.1 % of the curve's length of the key. Raise **Table samples** on the node to
bring it closer. The line in this pane shows where it lands. F-Curves in GPU-simulated **Particle** cards always use a table, with the effect's
**Samples per curve** and **Precision**. A curve may have as many keys as you want: they cost the game nothing, because it reads the table. Before this change they used 17
samples.

### Sprite Animation

![Sprite Animation with four loaded cells and a frame track](images/sprite-animation-en.png)

For loading, editing and applying the animation, follow [Sprite Animation](sprite-animation.md).

1. Open a local source image or pick a supported texture from a connected editor. **Source dimensions** must be known to edit exact pixel rectangles.
2. In **Cut cells**, draw or add a rectangle and refine its pixel position and size. For an evenly spaced atlas, enter its grid dimensions, enable snap if useful, and use **Fill track from grid**.
3. Use the bottom **Timeline** to insert, reorder, and preview frames. Use **Arrange parts** if you need to layer parts and key their transforms separately. The **Frame preview** lets you review the result before applying it to the selected **Particle** or **Direct Draw**. With nothing selected, it adds a new Direct Draw.

### Content and asset references

![Content window showing engine asset, local resource, identity, and reference tabs](images/editor/content-en.png)

In **Connected engine assets**, select an editor and search its catalog. An
empty disconnected list, as shown above, doesn't mean the effect has no local
resources. Use **Project and local resources** for those and **Asset roots**
to review the sources that are available. When replacing an asset, inspect
**Resource identity** for its binding and **Asset usage and references** for
use sites. A filename match alone is not evidence that two engine bindings
refer to the same asset.

<a id="resource-lists"></a>

#### List, details or thumbnails

![The same resources as a list, with details and as thumbnails, each with its slider](images/editor/resource-lists-en.png)

The lists of **Connected engine assets** and of **Project and local resources** (also the **Resources** pane) work
like a file explorer. Below each list is one slider for its form and size:

- It goes from a small **list**, over **details**, to **thumbnails** that grow up to 256 pixels. Ctrl and the
  mouse wheel over the list do the same.
- Drag the space between the list and the preview to give the list more room.
- In details, click a column title to put the list in that order, and click again to turn the order round. Drag the
  edge of a title to change the width of the column.

Each window remembers its own form, size and column widths. A resource without a picture shows the icon of its kind:
a reusable group, a project file, a model or a material.

The engine sends its assets in parts. More of them come when you scroll to the end of the list; the number below the
list shows how many are there. Ordering by a column first gets the other assets, up to 5,000. With more than that,
search or choose a folder first.

In the Inspector, every engine asset parameter lists the target engines under it with the asset set for each
engine and a pick button, enabled while that engine is connected. The button opens Content on that engine;
the asset you assign there is recorded for that engine only.

## Engine connection and diagnostics

### Engine Connection

![Engine Connection panel showing zero connected clients and runtime debugger controls](images/editor/engine-connection-en.png)

The panel's tab is named **Debug** (**Window → Debug**). Start with **Preview transport**. In the screenshot the preview has just started (**Starting**),
and **Connected clients: 0** means no external viewer is connected. After
connecting, check the target and transfer status before diagnosing an invisible
effect as a graph problem. See [Engine integration](engine-integration.md) for
engine setup.

Five switches draw lines over the effect while an engine shows the preview. They answer "why does it move like this?":

- **Speed** is a blue line from each particle along its **Velocity**, as long as its way in the next 0.1 seconds. A particle
  without a line has a Velocity of 0: a goal or a Position that is set moves it. A system with a **Capacity** above 1,024 shows
  only some lines, always of the same particles.
- **Collision shapes** are orange outlines of every [Collide Plane, Collide Sphere and Collide Box](cpu-particles.md#collide-with-planes-spheres-and-boxes), where its
  particles meet them. A particle stops its **Radius** before the line. Of a plane you see 4 × 4 m around its **Point**, and its
  **Normal**. When a stage works out a shape's place or size, or a plane's Normal comes over a wire, there is no outline, and the
  panel names the card.
- **Forces** are pink lines along the change of each particle's Velocity in the last step: gravity, Fields, Constraints and walls together.
  Gravity has a line of about half a metre; no line is longer than 2 m.
- **Links of Constraints** are green for Stretch and purple for Bend. A broken link has no line.
- **The order of points** is a line along each topology, green at its first point and red at its last. If the effect's own ribbon covers
  it, hide that ribbon with the eye.

A GPU particle builds at most 8 topologies, and has limited room for attributes. If there is none left for a line, the effect plays
without it, and the panel names what has no line.

They work for particles on the CPU and on the GPU, in all three engines. They are off at every start, are not saved, and are in no
export. A system that is hidden in the preview has no lines.

**Show sent Signals** answers "was the Signal sent at all?" while an engine shows the preview. Each **Output Signal** card
gets the number of Signals it has sent since the effect started, a bar above it when it sent one in the last second,
and a line in this panel that leads to the card. It is for testing: it is off at every start, and is not saved.

The **Runtime debugger** is separate and requires a supported CPU debug session.
Use **Match a compiled Spawnable package** when you need the debug session to
match that export. Only share invites with the intended client; never include
them in a public screenshot.

### Native preview profiler

![Profiler CPU overview waiting for a connected client and a profile snapshot](images/editor/profiler-en.png)

Select a supported preview client and start capture. **CPU overview** summarizes
the reported work; click a cost bar to see its scope, call count, and timings
once samples arrive. **Live metrics** and **Native returned values** show
different data from timing. An empty chart or a zero before the first snapshot
isn't a measurement of the effect's cost.

### Live Game Instances

![Live Game Instances with no endpoint selected and the restart action disabled](images/editor/live-game-en.png)

This tool changes an actual development game instance, not the editor preview.
Select the private endpoint directory, authorize this session explicitly, and
select the instance to update. **Apply active graph — Restart** restarts
supported playback and resets its elapsed time and state; it does not migrate
the instance. The panel lists the supported graph restrictions before applying.

**Transfer open asset** tunes while you play. It exports the whole open asset
for the game's engine and sends it over the same connection. The game keeps it
as an override of that asset until it exits: effects the game creates from the
asset after the transfer use the new version, and effects already playing stay
as they are. Game code does not change, and nothing needs restarting. The list
below the buttons shows the assets the game plays transferred versions of;
**Revoke selected** and **Revoke all** go back to the game's own assets for
effects created from then on. Disconnecting keeps the overrides.

- Save and export the asset into the game once first: the game recognizes the
  asset by an identity written into its exports. **Save As** gives the copy a
  new identity.
- A change to a child template still transfers the whole asset.
- Materials, meshes and textures are not transferred. If the asset uses one
  the game project lacks, the game refuses the transfer and names it.
- The game shows an "override active" marker while overrides are in force.
  This works only in development builds; shipping builds ignore transfers.
- Godot: development builds are the editor and debug export templates. The
  game finds the materials, meshes and textures a transferred asset uses in
  the resource bindings of its effects or of the Live Game endpoint, or as
  `res://` resources.
- Unity: development builds are the editor and Development Builds. The game
  finds the materials, meshes and textures a transferred asset uses in its
  binding assets and imported effect assets (in the editor, also in the
  project).

### Log, AI Chat, and crash reports

![Log panel showing category and text filters alongside the graph](images/editor/log-en.png)

Start with the category and text filters to narrow down a problem. **Find in
visible log** navigates within the filtered results (Enter for next, Shift+Enter for previous). Disable **Follow** if
you want to read older lines without scrolling to each new event. Review
paths and connection details before sharing an export.

![AI Chat in the offline state with the model destination and permission controls visible](images/editor/chat-en.png)

In **AI Chat**, check the adapter and destination before granting permission
to send graph context. Connecting the local tools does not authorize sending
context to a model. Review the proposed graph changes separately before applying
them.

![Crash report drafts and destinations without a draft or repository selected](images/editor/crash-reports-en.png)

Select a local draft, confirm the destination and visibility, and review the
title, body, and optional diagnostics before sending. **Check destination online**
is separate from sending. The screenshot shows no recoverable drafts; this
window does not automatically create a report from project data or logs.

## First launch and settings

### Startup setup

![Welcome to LIBERA FX with language, color scheme and continue controls](images/editor/startup-en.png)

Choose **Language** and **Color scheme**, then select **Continue to LIBERA FX**.
The crash-report button opens draft and destination management; choosing a theme
or continuing startup does not send a report. You can change the appearance
later under **Edit → Settings**.

### Appearance, fonts and shortcuts

![Appearance settings showing language, color scheme, accent color and fonts](images/editor/settings-appearance-en.png)

Use **Language** for menus and dialogs and **Node names** for built-in
node labels. If you follow an English tutorial in a localized editor, you can
keep the node labels in English without changing the menus. The color scheme
and accent affect the editor, not project output. **Pictures of single values** chooses
how nodes with one number show their [small picture](procedural-resources.md): as an opaque grey or transparent.

Under **Fonts** on the same page, choose the editor font and size, and the default font and size
for comment nodes; **(Same as editor)** follows the editor font. A comment node
can override both in its own Inspector. The preview shows the editor font above
and the comment font below. **Reset fonts** returns to the defaults.

![Shortcuts settings with command bindings and navigation controls](images/editor/settings-shortcuts-en.png)

In **Shortcuts**, find the command you use and inspect its binding. Graph and
curve panning and wheel modifiers are separate from command shortcuts. If
navigation differs between two machines, check these settings before assuming
the graph is damaged. Resetting shortcuts changes editor preferences, not the
open document.

### Undo history

![Undo history settings with the memory budget and the three choices for the saved project](images/editor/settings-undo-history-en.png)

**In the saved project** says what a project file keeps of its undo history:

| Choice | What you get |
|---|---|
| **Save all history** (default) | After opening the project again you can undo every step, with all branches and pinned states |
| **Save the last entries** | Only the newest entries, as many as **Maximum saved history entries** says. Old intermediate states and branches are left out |
| **Do not save the history** | The file has no undo history. After opening it again there is nothing to undo, and nobody sees the steps |

The open effect keeps its full history until you close it, whatever you choose.
Only what changed is saved, and it is compressed, so a long history adds little to
the file: 2,000 steps of a campfire took about 1 MB.

**For everyone in this project** puts the same choice into the
project settings file. It goes before your own choice. Use it when several people save the same effects:
one person who saves without the history removes it for all.

If a part of the saved history is damaged, the effect still opens. The editor
leaves the damaged entries out, says how many, and undo goes to the last good
state.

Two people who both saved the same effect get a merge conflict in its undo history. **Do not save the history** avoids that
([the project file and version control](authoring.md#the-project-file)).

### Recovery of unsaved work {#recovery}

While you edit, the editor keeps a copy of every open effect with unsaved changes, also of one that was never
saved. If the editor or the PC stops unexpectedly, the next start shows **Recover unsaved work** with the name, the
file and the time of each copy.

| Choice | What happens |
|---|---|
| **Restore** | Opens the marked effects as unsaved, with their undo steps. Look at them, then save them |
| **Delete…** | Deletes the marked copies, after asking once more. They cannot be brought back |
| **Later** | Keeps everything and asks again at the next start |

Your project files change only when you save. A restored effect belongs to its file again if nothing happened to the
file. When it was saved after the copy, is gone, or is open in another tab or editor, a note says so and the first
save asks for a name, so newer work is not replaced.

In **Edit → Settings → Recovery** you can switch the copies off and choose how often changed effects are copied: every
30 seconds to 10 minutes, 1 minute at first. What you changed since the last copy is lost. A copy goes when you save the effect
or close it. The copies are in the app data folder of this PC (on Windows
`%LOCALAPPDATA%\LiberaFx\Recovery`). They keep undo steps as your setting for the saved project says.

If a copy cannot be written, for example because the disk is full, the status line says so and the editor tries again.

### Servers and projects

![Servers settings with separate MCP and preview port fields](images/editor/settings-servers-en.png)

**Servers** shows separate ports for MCP and preview. Save with the disk button (**Save server settings**) and read
the status after changing a port. Restart the editor and update the
client configuration to match. A port number is not an access token.

**Allow preview from other computers** is off by default: only engines on this PC
can connect to the preview, and Windows does not ask about its firewall. Switch it
on to [preview in an engine on another computer](production-workflow.md#other-computer).
It applies at once, without a restart, and is saved. Windows may then ask once
whether LIBERA FX may use the network. Engines on this PC stay connected; switching
it off disconnects the engines on other computers.

![Projects and Folders settings showing the profile selector, name, and node and Group directories](images/editor/settings-projects-en.png)

Under **Project**, **Projects and Folders** controls which additional definitions and reusable Groups appear
in the editor. Choose or create a profile, set its **Project node definitions
directory**, **Group library directory** and **Project settings file**, and save
the profile. The Project settings file is the full path of the file that holds
the [render target slots](render-targets.md#render-target-slots-project-settings)
and shared Point Set names; point it at a team share or a file in your
repository. The line under it says which file is in use; while it is empty, a
default file on this computer is used and nobody else sees its lists. Switch back
to **Default** to work without those extra catalogs. Switching profiles doesn't
rewrite nodes or Group revisions already saved in an open graph.

**Shared Names** lists the [shared names](point-sets.md#shared-points) of the
project with the attributes of each. A field is saved when you leave it.

- **Rename:** effects keep reading the name, because they store its id. Give the
  Point Source in the game the new name, and export the effects again.
- **Group:** tick names under **Names of a group** before you add it. A group
  and its names have the same attributes, so you change them on the group.
- **Read by** counts the effects that read a name, also through a group.
- **Delete** asks once. A name that is in a group has to leave the group first.

The list is in the Project settings file. On an External Points card with **From**
set to **Shared name**, choose one of these names.

**Node Packs** lists the [GPU node packs](node-packs.md#own-gpu-nodes) in the
project's node definitions directory. The nodes of a pack are offered, and effects
that use them convert, while its checkbox is ticked.

### Inspectors and extensions

| Inspectors | Extensions |
| --- | --- |
| ![Inspector search and default inspector selection by value type](images/editor/settings-inspectors-en.png) | ![Extensions settings with the extension command selector](images/editor/settings-extensions-en.png) |

Use **Inspectors** to see registered inspector providers and select defaults by
type. Choose **Automatic / built-in** to go back to the default picker. The
**Extensions** tab lists registered extension commands separately from
inspectors. Only enable code you trust; a plugin is not an isolated graph file.
In these pictures `%LOCALAPPDATA%` stands for the folder of your Windows account; the editor shows the full path.
