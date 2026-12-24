# Dependency graph (#203)

Status: contract written 2026-12-15. Stage A (this note) and Stage B (editor, compiler, package, Core reader)
are implemented. Stage C (runtime diagnostics in the three engines: dependency table at load, dangling reads,
cross-effect order checks) is implemented, and so are the hard-dependency checks from the table (#217, §7); auto-load
follows with the #201 library kind.

One project-wide graph answers "who depends on whom". Effect nodes (#184), engine resources (#97, #61), Graph
Group libraries, World Field tags and, later, shared Point Sets and library assets (#201) are all edges of
this one graph. The graph does not load, compile, cook or run anything itself: other domains ask it, and it
answers from explicit data only.

## 1. The domain and its contract

Following `.agents/skills/liberafx-new-feature`:

- **One job:** know the dependencies and answer questions about them. It does not decide what to load or
  when (the engine's asset system does, #201), it does not reorder execution (the order is fixed in one place,
  §6), and it does not change documents.
- **Takes** (from the authoring files, read-only): each effect's asset id (#141), its Effect nodes' links
  (`EffectNodeSchema.Link`), its resource identities (`ResourceIdentityDocument`: `ResourceDefinition.Id` and
  the uses), its Graph Group instances (`GroupAsset.Id`), and its World Field table (publish and query tags,
  `WorldFieldTable`, plus the tags of particle systems and fluids with Write to World Field on).
- **Gives:** to the editor, the project graph, its checks (Problems, export status) and the "depends on /
  depended by" answers; to MCP, the same answers; to the compiler, the effect's own dependency list, which is
  written into the package (§7); to the runtime, the list of what a loaded effect reads, publishes and
  references.
- **Missing or empty input:** a document that cannot be read is listed as unread (its edges are unknown, not
  absent); an effect with no references has no edges; an unsaved effect has no asset id and is keyed by its
  path until it is saved.

## 2. Vertices: what can be depended on

| Vertex | Identity (the key) | Display name |
| --- | --- | --- |
| Effect (`.lfxproj`) | `effect:<asset id>`; `effect-path:<full path>` while it has no asset id | file name |
| Graph Group library asset | `group:<group id>` | the Group's name |
| Engine resource | `resource:<ResourceDefinition.Id>`; a slot that holds only a legacy path is `resource-path:<path>` | the resource name |
| Shared channel | `channel:<category>:<tag>` | the tag |
| Library asset (#215/#227) | `library:sprite:<id>`, `library:points:<id>` | the referencing node's name |

- **Keys are IDs, never paths**, except for the two explicit fallbacks above. Renaming or moving a file, a
  Group or a resource keeps every edge. A name is only for display.
- A **channel** is what effects exchange at runtime. Categories follow what is published and read today:
  `particles` (Collect Libera Particles ← particle systems with Write to World Field), `fields` (Collect Libera
  Fields ← Publish Attractor), `fluids` (Collect Libera Fluids ← Fluid 2D / 3D with Write to World Field) and
  `game` (Collect External Shapes ← shapes the game registers; no asset publishes them). #201 adds
  `points` (shared Point Sets, package category 5) with the asset-rooted names it defines
  (`shared-point-sets.md` §3).
- Tags are already registry entries (`Core.tags.json`, `Project.tags.json`) with redirects, so a renamed tag
  keeps its edges through the redirect.

## 3. Edges: kinds and strength

| Kind | From → to | Strength | Example |
| --- | --- | --- | --- |
| `reference` | effect → effect | hard | an Effect node; the child is compiled into the parent's package |
| `reference` | effect → resource | hard | a render slot, material, texture, Point Set mesh |
| `reference` | effect → library | hard (Point Set: soft by choice) | a Sprite renderer linked to a Sprite Animation library asset (`shared-libraries.md` §4) |
| `reference` | effect → group | copy | a Graph Group instance (the library is copy + lock; the instance keeps working without the library) |
| `read` | effect → channel | soft | Collect Libera Particles with tag `Ki` |
| `publish` | effect → channel | soft | a particle system with Write to World Field and tag `Ki` |

- **Hard:** needed to build or to draw. It goes into the cook with the effect: Effect nodes are expanded into
  the package; engine resources become the engine's own hard asset references when the package is imported.
- **Soft:** looked up at runtime. A missing publisher means an empty read (Fields add, so a missing
  contribution is 0; Point Sets read empty), never an error.
- **Copy:** the Group instance holds its own copy (`effect-node.md`, Graph Group libraries stay copy + lock). The
  edge records where it came from; it never needs the library to build.
- #201 adds `reference` edges to library assets with a per-edge choice of hard (default: loaded with the effect,
  cooked automatically) or soft (loaded asynchronously when needed, no half-drawn frames).

Each edge also records **where** it comes from: the node id and the chain of containing Group / Spawnable node ids,
so the editor can jump to it.

## 4. Where each layer holds it

- **Editor:** `ProjectDependencyIndex` (Editor/Services/Dependencies) builds the graph from the **project folders**: the
  folder of every open effect and the active project's group library folder, recursively, plus the open
  documents' current (unsaved) state, which wins over the file on disk. It is rebuilt when a document is saved,
  opened or closed, and on demand. Files that cannot be read are listed, not dropped silently. Limits: 256
  documents, 16 MiB each, 64 MiB in all (the same as the reference index); past a limit the graph says it is
  incomplete, so "nothing depends on X" is never claimed from an incomplete graph.
- **Compiler:** each package carries its effect's own edges (§7). It needs no project scan: the compiler sees
  one effect.
- **Runtime (Core):** each loaded effect brings its list; the shared effect world knows what is loaded and so
  which reads have no loaded publisher (Stage C diagnostics). Engines only show what Core reports.

## 5. Checks

| Check | Rule | Editor | Export |
| --- | --- | --- | --- |
| Dangling read | a `read` edge to a channel that no effect in the project publishes (a query tag matches a published tag when equal or an ancestor, `LiberaTag.Matches`) | warning on the reading node | named in the export status; export goes on |
| Category mismatch | the tag is published, but only in another category (Collect Libera Fields reads `Ki`, but `Ki` is only on particles) | warning naming the category that publishes it | named in the status |
| Similar name | a read tag with no publisher, and a published tag that differs only in case or by one edit | warning "did you mean" | — |
| Loop | Effect node cycles are already errors (#184). A channel loop (A reads what B publishes and B reads what A publishes) is fine: it is listed as information, because every cross-effect read sees the previous frame (§6) | info | — |
| Unknown | a document that could not be read: its edges are unknown | listed in the view | — |
| Unregistered shared name (#201) | External Points reads a shared name the project registry does not hold (by id, then by the name it last saw) | warning on the reading node | the compile stops: the schema is unknown |

`game` channels never dangle: the game publishes them. Nor do registered `points` channels (#201): the game publishes
shared names, and the registry vouches for their schema. A query with match **None** reads everything and never
dangles either.

## 6. Execution order

The order is decided in one place and the dependency graph only records it:

- **Across effects:** every read of the shared world sees the state at the start of the frame (world-layers.md
  §2). So publishers and readers need no ordering between effects, and a channel loop is one frame late by
  design. The graph does not reorder effects.
- **Inside an effect step** (this is the one description of the order; a stage that runs later is read as the previous
  step's value):

  ```
  Field capture (World and Local Fields as they stood at the start of the frame)
  → each particle system: Spawn / Update → Connect: its Topology and Constraint cards, from top to bottom
  → Constrain Points of each Point Set, in the order of their names (links of the end of the previous step)
  → Topology Points and the other Point Sets
  → draw: every ribbon applies its rule to the final places
  ```

  In Connect (#469, `constraint-domain.md` §13) a Topology runs only when a Constraint below it links with it, and joins the
  particles where the last Constraint left them; for the first Constraint those are the places at the start of the step.

Stage C (implemented): Core lists the shared names effects read at the last advance that no accepted publisher fills
(`EffectWorld::danglingSharedReads`, C ABI `libera_effect_world_dangling_shared_reads` / `_read`); each engine warns
once about a name that stays dangling for a second. The .NET `--shared-chandelier` scenario checks that advancing two
effects in the other order gives the same results and that a publish between frames reaches both at the next frame.

## 7. Package addition

The LFXP container (format version 1, prerelease: changed in place, no old reader) gains header flag 16
(`dependencies`). When set, a table follows the template-bodies block, before the asset id (the asset id always
closes the package, so stamping a package with an identity, #141, still only touches its last 16 bytes):

```
u32 count (≤ 4096)
count × {
  u8   kind       1 = reference (embedded effect), 2 = reference (resource), 3 = read, 4 = publish,
                  5 = reference (library asset, #215/#227: category 0 Sprite Animation, 5 Point Set)
  u8   strength   0 = hard, 1 = soft, 2 = copy
  u8   category   0 = none, 1 = particles, 2 = fields, 3 = fluids, 4 = game, 5 = points (#201)
  u8   reserved   0
  16 B id         asset or resource id; a points read (#201) the shared name's registry id; otherwise all zero for
                  a channel or a path fallback
  u32 + UTF-8     name: the tag of a channel, the display name of a reference (≤ 512 bytes); a resource of a
                  package exported for one engine: the engine asset it is bound to (#217)
}
```

- Embedded effects are listed even though their content is already inside the package: they tell the runtime
  and diagnostics which effects this one plays, by asset id.
- Groups are not listed: a Group instance's content is already inside the effect.
- Core reads it with the rest of the package (`LbSpawnablePackage.cpp`) and exposes it through the C ABI
  (`LiberaPackageInfo::dependencyCount` from `libera_package_read_info`, then `libera_package_read_dependency`
  per entry), so a custom engine can read it too.
- Stage C (implemented): each engine logs the table at load (Unreal when an asset loads or gets new bytes, Unity at
  import and when a development player loads the asset, Godot the first time a package plays) and warns about hard
  dependencies it cannot resolve without loading anything: Unreal renderer object paths with no package and no
  override, Unity engine assets not in the project and not overridden, Godot `res://` resources that do not exist.
- Hard-dependency checks from the table (#217, implemented): an export for one engine names each resource entry by
  the engine asset its id is bound to (`ResourceIdentityRenderContext.EngineIdentity`; Unreal object path, Unity
  `GUID:local id`, Godot `res://`). Each engine checks every hard entry of the table without loading: a resource
  whose engine asset does not exist and is not overridden, and a resource with an id but only a display name (not
  bound for this engine), are problems; a path fallback that is not an engine asset (`builtin:...`) is the game's;
  embedded effects are inside the package, so they are always satisfied. Renderer resource keys the table does not
  list are still checked. API: Unreal `ULiberaSpawnableAsset::CheckDependencies` (warnings in `LogLiberaDependencies`
  at load), Unity `LiberaFxEffectAsset.CheckDependencies` (import warnings; a player checks the import's
  bindings), Godot `LiberaFxEffect.check_package_dependencies` (warnings at first play). Tests:
  `dependency-check.<engine>.lfxp` beside the shared chandelier fixtures, checked by each engine's shared chandelier
  test.

## 8. Rename, move and delete

- Rename and move keep the edges (IDs). A tag rename goes through the tag registry's redirect.
- **Delete impact:** the reverse closure of `reference` edges (and the readers of a channel) lists everyone who
  needs the vertex. The editor and MCP show it. The editor does not delete files today; when #201's registry
  removes a shared name, it asks with this list first.

## 9. What is not here yet

- #201 shared Point Sets, library assets and the resident cache use these edges (`points` channels, hard / soft
  `reference` edges, auto-load through the engine's own asset references).
- Auto-load through the engines' asset references (with the #201 library kind).
- Similar-name checks for other names (render target slots, ◆ topology names are effect-local and never cross
  effects).
