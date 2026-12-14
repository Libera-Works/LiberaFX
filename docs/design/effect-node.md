# Effect node (#180)

An **Effect node** plays another effect (`.lfxproj`) inside this one. A finished, general-purpose effect (a fishing
splash, an explosion S/M/L) is dropped into an Effect Graph and spawned there, so the game does not have to be told to
play it alongside.

## Model: a Spawnable Group with a file link

An Effect node is not a new kind of node. It is a **Spawnable Group** (`SpawnableGroup`) with two differences:

- The hidden parameter `effectAsset` holds the link (`EffectNodeSchema.Link`), a small JSON object:
  - `path`: the source file, relative to this project's folder (absolute while this project is unsaved).
  - `assetId`: the source's asset identity (#141).
  - `revision`: a content hash of the file the copy was made from.
  - `locked`: whether the link is locked.
- Its child graph is a **copy** of the source effect's root, converted by `EffectNodeAssets.ToTemplate`.

Everything after that is ordinary Spawnable machinery: the Spawn signal, Then (immediate), Destroy (natural),
templates, the package, preview, and all three runtimes. That machinery is in `Models/Graph/SpawnableGroupSchema.cs`
and `Services/Compilation/SpawnableGroupPackage.cs`. Nothing in the engines changed.

### The conversion (root → template)

| In the source effect | In the copy | On the Effect node |
| --- | --- | --- |
| Input Property *T* (Game I/O) | Live Spawn Input *T* named after the Game I/O name | a *T* input pin |
| Input Signal | Spawn Input (Signal) | a Signal input pin |
| Output Property *T* | Spawn Output *T* | a *T* output pin |
| Output Signal | Spawn Output (Signal) | a Signal output pin |
| Owner Matrix | reads the node's **Matrix** input (a Live Spawn Input (Matrix) marked `effectOwner`) | a **Matrix** pin; unconnected = this effect's owner |
| End automatically when idle | `GraphSnapshot.EndWhenIdle` on the copy | the instance ends by itself; Destroy (natural) fires |
| Instance Game I/O | kept as is | — |
| Sort Groups | copied to the node's `sortGroups` | — |
| Resource identities | kept on the copy (ids remapped) | merged into the export (below) |

Some sources are refused with a clear message:

- A Field, Topology or Attribute graph that has nodes.
- On Destroy.
- Current Camera inside the copy (Spawnable templates already refuse it).
- A Game I/O type that has no Spawn I/O kind (only Matrix is input-only).

Node ids in the copy are derived from the Effect node id and the source node id
(`GroupCompilationResolver.Clone`). So the same file always gives the same copy for the same node, and pin ids stay
stable across updates.

### Owner Matrix and the Matrix pin

`OwnerMatrixLowering` treats the copy's Matrix input as the copy's Owner Matrix provider. If the pin is unconnected
there, it wires this effect's owner to the pin, so the child plays where the parent is. `WorldOriginLowering` skips
that pin, so it never gets the world identity.

### Ending when idle (the only runtime change)

A Spawnable instance with no Life Time lives until its owner ends. An effect root instead ends when it is idle. To
keep the source effect's behaviour, an Effect node template carries `endWhenIdle`:

- **Package:** header flag `4` (`kLbPackageHeaderTemplateEndWhenIdle`) adds one boolean per template after the
  fixed-step block. Packages without Effect nodes are byte-identical to before, and the format version stays 1.
- **Core:** `SpawnableHost::Impl::endInstanceIfIdle` runs before each evaluate of such an instance. The instance
  counts as idle when all of these hold:
  - it has no Life Time and no dynamic-emission keep-alive;
  - its CPU particles cannot emit, hold no idle state, have no pending routes and publish no fields;
  - it owns no running child instances;
  - it has no deferred Signal waiting.

  When idle, it calls `GeneratorPool::endNow`, which sets the slot's lifetime to its current age. The next evaluate
  then expires it like a Life Time running out. Its particles finish while it retires, and Destroy (natural) fires
  on the node.

## Link, update, lock

This follows the Graph Group library (linked group assets):

- **Unlocked** (the default): the node follows its file.
  - The editor rebuilds the copy when you return to a document tab, as one undoable edit
    (`GraphWorkspaceViewModel.RefreshEffectNodes`).
  - The converter CLI does the same at compile time (`GroupCompilationResolver.Resolve(graph, projectPath)`).
- **Locked**: the copy stays. The Inspector shows that an update is available, and **Update** takes it.
- **Missing file**: the saved copy plays, with a note in the log and in the Inspector.
- **Wires across updates**: they keep their pins by Game I/O name (`EffectNodeAssets.RemapConnections`). A pin the
  file no longer has drops its wires, with a note.
- **Make Unique**: removes the link. The copy becomes an ordinary, editable Spawnable Group that keeps the same
  behaviour.
- **Read-only copy**: the copy cannot be edited inside the parent. Double-click (or **Open**) opens the source file
  in its own tab.

### Cycles

`EffectNodeAssets.RejectCycle` refuses a source that is this effect, or that plays this effect through its own Effect
nodes. It matches by path and by asset id, so a moved or renamed file is still caught. Effect nodes nest at most 4
deep. Spawnable nesting stays limited to 12 levels.

## Packaging and resources

- **The project file**: the copy is saved in the parent `.lfxproj`. The parent therefore opens, previews and exports
  without the source file.
- **Engine assets**: the source effect's resource identity document is kept on the copy. On export,
  `ResourceIdentityExport.MergeEmbedded` merges the source's resources, engine bindings and uses into the export,
  under the Effect node's instance path. Resources keep their ids.
- **Package size (shared bodies)**: each placed Effect node is one template, like each Spawnable Group, but Effect
  nodes of the same file and revision store one body:
  - **Compile:** `SpawnableGroupPackage.CompileCore` builds every template's body in its own scope. For an Effect
    node, `EffectNodeAssets.BodyFor` returns the first copy seen with the same key (asset id, or else path, plus
    revision) when the two copies are equivalent apart from ids. The later template is built from that copy. Its
    ports keep the parent's own port ids. `ShareTemplateIds` then moves the template node ids in its ports,
    captures and routes to the shared copy's. A copy that holds Spawnable Groups of its own keeps its own body,
    because nested templates name their container by node id. So does a copy with engine resource uses, which are
    bound by node id and instance path.
  - **Package:** header flag `8` (`kLbPackageHeaderTemplateBodies`) adds one u16 per template after the
    end-when-idle block: `0xFFFF` for its own body, otherwise the index of an earlier template that has its own body.
    A sharing template stores its bytecode, render configuration, GPU containers, GPU programs and CPU programs
    empty. The writer finds byte-identical bodies itself, so any templates whose bodies match are stored once. Packages
    without shared bodies are byte-identical to before.
  - **Core:** `loadSpawnablePackage` checks the indices (earlier, own body, blobs empty, at least one shared) and
    copies the body in. Each template is still its own container: own instances, inputs, Matrix and routes.
  - Make Unique clears the link, and a node locked at another revision has another key, so either stores its own
    body.

## Editor and tools

- **Adding a node**:
  - drop a `.lfxproj` from the file explorer onto the canvas;
  - pick one under **Add Node ▸ Effects** (the effects in this project's folder and up to 2 levels of subfolders);
  - or drag that entry from the Node List.
- **Inspector**: the Effect card shows the source path, revision, update state, Lock, Open, Make Unique and Update.
- **MCP**: `libera_effect_node_add`, `libera_effect_node_status` and `libera_effect_node_update`.
- **Preview**: preview plays the copy like any Spawnable Group.

## Limits

- Not supported in the source effect:
  - Field, Topology and Attribute graphs;
  - On Destroy;
  - Current Camera;
  - root Game I/O that has no Spawn I/O kind.
- The parent previews and exports the copy, not the file. An unlocked node picks up file changes when you return to
  its tab, or at CLI compile time.
- Effect nodes whose effect holds Effect nodes (or Spawnable Groups) of its own, or uses engine resources (bound
  per node id and instance path), do not share bodies.
- The child's warm-up, fixed step and Render View come from the parent (the warm-up time is kept on the copy). The
  child's own Sort Groups apply inside the node.
