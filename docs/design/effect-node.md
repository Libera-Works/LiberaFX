# Effect node (#180, #184)

An **Effect node** plays another effect (`.lfxproj`) inside this one. A finished, general-purpose effect (a fishing
splash, an explosion S/M/L) is dropped into an Effect Graph and spawned there, so the game does not have to be told to
play it alongside.

## Model: a Spawnable Group that references a file

An Effect node is not a new kind of node. It is a **Spawnable Group** (`SpawnableGroup`) with two differences:

- The hidden parameter `effectAsset` holds the reference (`EffectNodeSchema.Link`), a small JSON object:
  - `path`: the source file, relative to this project's folder (absolute while this project is unsaved).
  - `assetId`: the source's asset identity (#141), used to find a moved file.
  - `revision`: in memory only, never saved. A content hash of the file and of the effects it plays, set when the
    node is expanded. Empty means the file could not be read.
- In memory, its child graph is the source effect's root, converted by `EffectNodeAssets.ToTemplate`. On disk it is
  only the **interface**: the Spawn Input/Output, Signal I/O and owner Matrix nodes, with no wires
  (`EffectNodeAssets.Interface`). The interface keeps the node's pins, and the wires to them, valid while the file
  is missing; it carries no content.

Everything after that is ordinary Spawnable machinery: the Spawn signal, Then (immediate), Destroy (natural),
templates, the package, preview, and all three runtimes. That machinery is in `Editor/Models/Graph/SpawnableGroupSchema.cs`
and `Converter/Cpu/SpawnableGroupPackage.cs`. Nothing in the engines changed.

### The conversion (root → template)

| In the source effect | In the copy | On the Effect node |
| --- | --- | --- |
| Input Property *T* (Game I/O) | Live Spawn Input *T* named after the Game I/O name | a *T* input pin |
| Input Signal | Spawn Input (Signal) | a Signal input pin |
| Output Property *T* | Spawn Output *T* | a *T* output pin |
| Output Signal | Spawn Output (Signal) | a Signal output pin |
| Owner Matrix | reads the node's **Matrix** input (a Live Spawn Input (Matrix) marked `effectOwner`) | a **Matrix** pin; unconnected = this effect's owner |
| End automatically when idle | `GraphSnapshot.EndWhenIdle` on the copy | the instance ends by itself; Destroy (natural) fires |
| Signal with a value | a second Spawn Input (live) or Spawn Output for the value | a second pin, `name: value` |
| Game I/O inside a Graph Group or Spawnable Group | lifted to the root first (`InnerGameIoLowering`, #369) | as above |
| Current Camera, global Game I/O | kept; the effect that is played lifts them to its own root | — |
| Instance Game I/O | kept as is | — |
| Sort Groups | copied to the node's `sortGroups` | — |
| Resource identities | kept on the copy (ids remapped) | merged into the export (below) |

Node ids in the copy are derived from the Effect node id and the source node id
(`GroupCompilationResolver.Clone`). So the same file always gives the same copy for the same node, and pin ids stay
stable across updates.

A Random node with a Sample Index of 0 takes its number from its id. In the copy it has the number of the effect alone
(`GroupCompilationResolver.KeepChance`, #506), in every graph and group of the effect, also in linked groups. So an effect
with a fixed seed looks the same alone and placed, and two copies differ only by their seeds (`game-seed.md`).

### Fields (#377)

For Fields a placed effect is an effect of its own, "as if played alone":

- **Converter:** each effect gets its own Field table (`WorldFieldTable`, by Effect node). So the parent, two copies of one file
  and an effect inside a placed effect can use one Field name.
- **Package:** two bits in the per-template byte of header flag 2048. 4 (`OwnFields`): the placed effect has Fields, or tags that a
  Field can collect. 8 (`FieldsAtMatrix`, only with 4): its origin is where the node's Matrix was at the start, because it reads
  its owner; without the bit it is the world origin. Alone the same rule holds (`OwnerMatrixLowering.ReadsOwner`). Packages
  without such an effect keep their bytes.
- **Core:** an instance takes the identity (`fieldEffect`), start time and place from its owner when it starts; the placed root
  sets them. Nothing is searched in a step. Time counts from the placed effect's start, and its published Fields keep it alive.
- **GPU sources:** the engine reads GPU particles and fluids back and hands them to Core as Field sources. Once after it registers
  a source it names the scope the source plays in (`setFieldSourceScope`), and Core finds the placed effect from that. The scope is
  kept with the source, so a source id that is used again starts without one. A source that outlives its instance stays that
  effect's: it is never given to the parent or to another copy. Without the call a source is the played effect's, and Core says so
  once on stderr when a placed effect has Fields of its own.
- **Particle Field:** its box counts from where the Fields stand, so the engine takes `fieldOrigin` off the Draw Matrix of the gather
  pass. GPU points and fluids are in effect space already.
- **Exclude this effect** leaves out one effect, so a parent's Field collects what is placed in it.

### The place of a placed effect (#396)

Alone, the positions in an effect count from its origin O, where its owner is at the start. A placed effect counts from its
own place D in the same way: where the node's Matrix is at the start, or the world origin if the effect never reads its owner.
So a birth position by a formula, a shape or a Constraint Shape is where it is when the effect is played alone. The converter
does this (`EffectPlaceLowering`); the package's form and the engines are the same. In Core, the points that a Field remembers
go to the effect's topologies counted from the place of the effect that owns the Field.

- Each Effect node gets one more captured input (Vector3), `Effect Place`. A group inside gets it too if something in it needs D.
  That is a fifth input beside the four rows of the Matrix. Measured in instructions for `CpuFountain` and `CpuRadial` with two particles, 100
  instances: a step costs 0.8 % more, the start of an instance 4 to 6 %. A Matrix of three rows was tried: its start cost more.
- **In:** the Matrix, the world identity, Current Camera, the matrices of Owner Discontinuity and World Positions lose D.
- **Out:** Draw Matrices, the Matrix of an Effect node or an Instance Matrix inside, and World Positions (Output Properties, values
  and positions of Signals) get D back. A system with only an Emitter Matrix gets D as its Draw Matrix. A value that goes straight
  from an input to a placement is not changed.
- So a wire between two graphs, a Draw Matrix and an Instance Matrix always count from O of the effect the game plays, and only
  the inside of a placed effect counts from D.
- A ribbon follows the particles it draws. One in a Direct Draw places the points itself, so it gets D.
- A value that leaves a Spawnable Group can only be stored or handed to the next group. If it has to be moved, the group it comes
  from gets a second output with the moved value, and the first one goes if nothing reads it any more.
- LOD distance, culling budget and Owner Discontinuity stay those of the effect the game plays.
- **Points of the game stay where the game has them.** External Points of a slot and Shared Points are places in the game's
  world: a bullet is drawn where the bullet is, wherever the Effect node stands. They count from O, so an effect that reads
  them has no place of its own and counts from O as a whole, also inside another placed effect. This is decided per effect,
  not per source of points. In such an effect:
  - What reads its Matrix (Owner Matrix, Emitter Matrix) still follows the node.
  - What does not read it (a birth position by a formula or a shape, library points, Engine Meshes, Engine Splines, a
    Constraint Shape) stays at O. Move it with the Matrix, or put it in an effect of its own.
  - Do not wire the Matrix to what draws the game's points: it would move them.
  - Its Fields still stand at the Matrix (or at the world origin if it never reads it), and a topology of what such a Field
    remembers counts from there. Put that in an effect of its own too.

### Topology and Attribute graphs, Owner Discontinuity (#377)

A placed effect keeps its own Topology and Attribute graphs. The compiler takes the copies out of the parent
(`EffectNodeSchema.EachEffect`) and runs the Point Set and Topology steps on each effect as if it were the root. So a
name belongs to its effect: the parent, two copies of one file and an effect inside a placed effect can all have a Point
Set `Glow`. A Constraint Solver works for the same reason; in an ordinary Spawnable Group it is still refused.

- Emit from Shape (#192) finds the shapes of its own effect, also when the parent has another shape of that name.
- Tagged Point Sets, and the ones that a Derived Field follows, stand where the node's Matrix puts them.
- The root of the effect publishes its tagged Point Sets; a Spawnable Group in it never does (#398), so other effects count
  the points once. A group's program may not have the Owner Matrix port (Core refuses such a package).
- A Constrain Points card that reads a Field needs to know where the effect stands in every scope that reads the Point Set.
  `OwnerMatrixLowering` gives such a Spawnable Group the owner's matrix as a Live Spawn Input (Matrix), as it does for an
  Owner Matrix node in the group.
- What the engine or the game hands over by name (Engine Mesh, Engine Spline, External Points, shared points) is one
  thing for the whole effect: every placed effect that asks for the name gets it.
- Make Unique is refused for such an effect: an ordinary Spawnable Group cannot hold these graphs. Shapes that particles
  emit from (#192) are the exception: when the graphs hold only those, they move to the parent's Attribute Graph, under
  free names that the group's particles follow, in the same undo step.
- `Tests/EffectNodePlayTests.cs` plays every bundled effect alone, in an Effect node away from the origin, in a node of
  a placed effect and twice, and compares its CPU particles.
- `Tests/EffectNodeLateTests.cs` (#514) starts every bundled effect six seconds late and compares its CPU particles and the
  numbers of its own graph with the effect alone. Instance Age and Time begin with the placed effect. Effect Age counts from
  the start of the effect that the game plays; the Problems list names a node that this can surprise (`EffectAgeHints`).

Owner Discontinuity in a placed effect tells of the owner of the effect that the game plays, also when the node's Matrix
is wired. The node is lifted to the root like the Game I/O cards.

### Owner Matrix and the Matrix pin

`OwnerMatrixLowering` treats the copy's Matrix input as the copy's Owner Matrix provider. If the pin is unconnected
there, it wires this effect's owner to the pin, so the child plays where the parent is. `WorldOriginLowering` skips
that pin, so it never gets the world identity.

### Ending when idle

A Spawnable instance with no Life Time lives until its owner ends. An effect root instead ends when it is idle, or when its own Life Time is over (#369). To
keep the source effect's behaviour, an Effect node template carries `endWhenIdle`:

- **Package:** header flag `4` (`kLbPackageHeaderTemplateEndWhenIdle`) adds one boolean per template after the
  fixed-step block. Packages without Effect nodes are byte-identical to before, and the format version stays 1.
- **GPU lifetime:** header flag `2048` gives such a template the longest lifetime of its GPU particles
  (`SpawnableTemplate.GpuLifetime`), the same values as the root's.
- **Core:** `SpawnableHost::Impl::endScopeIfDone` is the root's automatic end, used for the node too (#369,
  `root-as-spawnable.md` §4, `game-api.md` §6.6). So an Effect node ends at the step at which the same effect ends alone:
  - It begins to end once nothing in it can emit, no Delay or Signal waits in it, and no group inside it leads on (emits
    without an end, or has its Destroy or output Signal wired). The other groups hear Owner Destroy then. Signals no longer
    reach the node; its graph runs on.
  - It is over when its particles and groups are gone and its GPU particles had their longest lifetime. Destroy (natural)
    fires then.
  - An effect that has nothing that ends by itself (only Direct Draw items, #194), or GPU work without a known end (a
    fluid), plays until its owner ends.

## Data ownership and the compile flow

The source effect's content (its graph, its natural end) belongs to the source file. The parent owns only the
reference and the values it wires into the pins. The playback environment (fixed step, Render View, quality) belongs
to the parent, the effect that is actually played.

```
 parent.lfxproj (saved)                      child.lfxproj
 ┌───────────────────────────────┐          ┌────────────────────┐
 │ Effect node                   │  path /  │ root graph         │
 │   effectAsset {path, assetId} │ ───────► │ Game I/O, systems, │
 │   interface (pins only)       │  assetId │ its own Effect     │
 │ wires to the pins             │          │ nodes (references) │
 └───────────────┬───────────────┘          └─────────┬──────────┘
                 │ open / tab return / other save /   │
                 │ convert / package                  │
                 ▼                                    ▼
      EffectNodeAssets.Expand ◄──── EffectFiles (cache: read, expand nested, hash)
                 │  missing file → find by assetId in the project folder, fix path
                 │  still missing → interface stays, red node, RequireExpanded fails the build
                 │  cycle → error
                 ▼
      expanded graph (in memory) ──► SpawnableGroupPackage.Compile ──► .lfxp (shared bodies, flag 8)
                 │
                 └── save / undo history: EffectNodeAssets.StripCopies ──► interface only
```

- **Editor**: `RefreshEffectNodes` re-reads the files on document activation (also right after open) and after any
  other document is saved. Content-only changes replace the document's state without an undo step or a dirty mark,
  because what is saved does not change. A change that drops wires, or a fixed path, is one undoable edit.
- **Undo history**: snapshots are stored stripped; `ExpandForHistory` expands them from the workspace's file cache
  on undo and redo.
- **Dirty tracking** compares stripped forms.
- **Converter CLI**: `GroupCompilationResolver.Resolve(graph, projectPath)` expands from the files, then
  `RequireExpanded` refuses a node whose file could not be read, naming the node and the path.
- **Wires across changes**: child ids derive from the node id, so pins are stable. When ids differ (after paste),
  `EffectNodeAssets.RemapConnections` maps them by Game I/O name. A pin the file no longer has drops its wires, with
  a note.
- **Moved files**: `EffectFiles.FindByAssetId` scans the parent's folder (up to 3 levels, 500 files) for the asset
  id and rewrites the path. **Save As** to another folder rewrites the paths so they stay relative to the new
  folder (`EffectNodeAssets.RebaseLinks`).
- **Make Unique**: removes the reference. The expanded content becomes an ordinary, editable Spawnable Group that is
  saved with the parent. A missing file cannot be made unique.
- **Read-only content**: the content cannot be edited inside the parent. Double-click (or **Open**) opens the source
  file in its own tab.
- **No Lock**: an Effect node always plays its file. Graph Group libraries keep their copy / modify / lock model;
  they are modules, not finished effects.

### Cycles

`EffectNodeAssets.RejectCycle` refuses a source that is this effect, or that plays this effect through its own Effect
nodes. It matches by path and by asset id, so a moved or renamed file is still caught. Effect nodes nest at most 4
deep. Spawnable nesting stays limited to 12 levels.

## Packaging and resources

- **The project file**: only the reference and the interface are saved in the parent `.lfxproj`. The source file
  is needed to preview and to export; the package expands it at build time, so the `.lfxp` needs no file at run time.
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
  - Make Unique clears the reference, so that node stores its own body.

## Editor and tools

- **Adding a node**:
  - drop a `.lfxproj` from the file explorer onto the canvas;
  - pick one under **Add Node ▸ Effects** (the effects in this project's folder and up to 2 levels of subfolders);
  - or drag that entry from the Node List.
- **Inspector**: the Effect card shows the source path, revision, state (current, changed, missing), Open, Make Unique
  and Update.
- **Missing file**: the node gets a red frame and a problem entry (`Effect.MissingProblem`).
- **MCP**: `libera_effect_node_add`, `libera_effect_node_status` and `libera_effect_node_update`.
- **Preview**: preview plays the expanded content like any Spawnable Group.

## Pause from the graph (#515): designed, not built

**What the author had to do:** a part had finished moving and only stood there, but its particles were computed in every frame. To save that time, the author made a second, light effect, exchanged the two Effect nodes, and matched the time and the order of the particles by hand.

**How a pause works today** (read in Core, 2027-01-02):

| | The game pauses the effect | The effect is frozen by game tag, or its time scale is 0 |
| --- | --- | --- |
| Where | `Player::setPaused` (`LbPlayer.cpp`): the stage does not advance the host | `SpawnableHost::advanceFrameImpl`: an advance with 0 seconds |
| Cost | none for the simulation | what an advance with 0 seconds costs |
| Time | Effect time stands still, and with it Instance Age, Delay and Life Time of every group and placed effect in it | the same |
| A Signal of the game | the graph hears it at once, at the time that stands still (`dispatchSignalImpl`); births wait for the next step | the same |
| A global Signal | passes by unheard (`skipGlobalSignals`) | an advance hears it |

Both are for the whole host. Nothing holds one instance: `InstanceInfo::frozen` only says that its Life Time is over. So a placed effect stands still only when everything does.

**Recommendation, with the questions of the issue:**

1. **One Bool pin, `Paused`, and not two Signals.** A Bool has no order of events to get wrong, can be computed (`Instance Age > 2`) and can come from the game through an Input Property. Two Signals can set such a value already.
2. **On Spawnable Groups too.** An Effect node is a Spawnable Group; without it, two kinds of one thing would differ.
3. **Its whole time stands still:** Instance Age, Delay, Life Time, particles, its Fields and every group in it, as when the game pauses an effect.
4. **It does not follow its Matrix.** Nothing of it is read or computed, which is the purpose. On the first step after the pause it goes to its new place, and its particles are told that the owner rested (`ownerRested`), as after a pause of the whole effect.

Signals to it behave as in the table: heard at the time that stands still, births wait. A parent that ends, stops or is stopped takes a paused instance with it. A paused instance is not idle, so **End automatically when idle** of the parent waits for it.

**How:** everything in an instance is counted from its start (`ScopeRecord::start`, and `start` of its slot in `GeneratorPool`). So its time stands still when its start moves on with the clock of the effect. One rule in Core; an engine gets the same lists as before.

| Where | What |
| --- | --- |
| Converter, `SpawnableGroupSchema` | the pin is a Live input of the group, which Core reads from the owner. Without a wire and with the value off, nothing is written |
| `advanceInstanceLoop` | reads that one value before `advanceScope`. Paused: no step; `start`, `realStart`, `fieldStart`, `idleSince`, `signalDue` and the slot's `start` move on by the time of this boundary, for the instance and for all it owns |
| `advanceFrames`, `nextScheduledTime` | its Life Time and Delays do not cut a frame. They are behind the moved start anyway |
| `scheduledRoutes` | a start that waits for the end of one of its groups moves on as well |
| `CpuParticleWorld` | its clock of effect time (`lastTime` of the systems and Point Sets) moves on, or the next step would be as long as the pause |
| `LbSpawnableHostGraphics` | its GPU systems and fluids do not run, keep their particles, and `until` moves on. This is not `gpuSystemStopped`, which clears them |
| Drawing | unchanged: the last picture |

**The test that proves it:** play an effect with a CPU system, a GPU system, a Delay, a Life Time and a group inside. Pause it at 1 s for 2 s. At every later time it has the same particles, bit for bit, as the same effect that was never paused had 2 s earlier, also with a fixed step and with a pause that begins within a frame. Then measure the paused frames: they cost the read of one value.

## Limits

- The [post process values](post-process.md) of the source effect become pins of the node, like its other Output Properties (#526).
- **A placed effect's Field stays where the effect was placed** (user, 2026-12-23, #377). It stands at the node's Matrix of the moment the instance started and does not follow a later
  change of it. An effect played alone does the same: its Fields stay where the owner was at the start. If one is ever made
  to follow, the other has to change too.
- **An instance reads its Fields from the step after its start.** It starts inside a step, and the Fields of that step were
  gathered before it, so it reads them as empty once. An ordinary Spawnable Group does the same; only the root of the effect
  that is played has them in its first step (`WorldFieldTests.FirstStep`). It shows where the first step decides something: in
  `CpuPointSetTopology` the first particles are born on a topology that is still empty.
- The parent needs the source file to preview and export. Edits to the file reach open parents when the file is
  saved or the parent's tab is shown again, and always at CLI compile time.
- Effect nodes whose effect holds Effect nodes (or Spawnable Groups) of its own, or uses engine resources (bound
  per node id and instance path), do not share bodies.
- The child's warm-up, fixed step and Render View come from the parent (the warm-up time is kept on the expanded content). The
  child's own Sort Groups apply inside the node.
