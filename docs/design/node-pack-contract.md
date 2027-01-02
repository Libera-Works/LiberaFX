# The contract of a node pack (#320)

Status: **2026-12-20.** Built: the converter's own side of §2 and §3, for the built-in pack (§8), and what happens to an operator whose
pack is missing (§5). Of #323: packs are found and read (§1), and their operators are
converted (§1.1). Of #324: the packs are ticked on the settings page **Node Packs**. Of #325: a pack's DLL and its permission (§9). What a package records (U3) was decided with #326. Choices marked **U1** to **U7** are visible to users or fix a file
format; everything else is internal and may change.

| Choice | State |
|---|---|
| U1 one file, U7 the DLL contract's name | as recommended (project coordination, 2026-12-20) |
| U3 what a package records about its packs | only when the effect uses a shader function of the pack: the pack's id, its version, a hash of how the used operators are called, and one of the shader files. Other inputs are refused; changed maths plays and is told, never as a warning. No header flag (decided by the user, 2026-12-22; shared-contracts §8.8) |
| U2 the choice of packs is in `project.lfxsettings` | follows from #324: the command line follows the same choice. The file lists the packs that are **not** used |
| U5 a missing pack keeps the node | follows from #323 and #117 |
| U6 `graph` is a short formula, for example `0.5 + 0.5 * sin(time)` | decided by the user, 2026-12-20 |
| **U4** a pack's author may change an operator and keep its name; there is no rule and no check | decided by the user, 2026-12-20, against the recommendation |

Background: [shared-contracts.md](shared-contracts.md) §8 (goals, names, numbers, what reaches a game). This note replaces the
interface sketch in §8.2. Already decided by the user: one pack is one definition JSON and at most one C# DLL; pack ids are
`<owner>.nodes.<area>`; C# converts and never computes values; packs are chosen on a settings screen, and the command line
follows the same choice.

## 1. What a pack is

A pack is a folder. The folder name has no meaning; the `id` inside counts.

```
<node folder of the project>/
  MyNode.json                     a node definition, as today
  studio_fx/                      a pack
    liberafx-node-pack.json       the definition: who it is, and its operators
    StudioNodes.dll               optional, one at most (#325, §9)
    shaders/*.lsl                 optional (#326)
    nodes/*.json                  optional: node definitions of the pack (#648)
```

**Node definitions of a pack (#648, step 8a, first part).** They lie in the sub-folder `nodes`, because a DLL may have `.json` files of its own beside it. `namespace` is the pack's `id`, so the name that an effect saves tells the
pack, also when it is missing. `NodePackFile` reads what tells the nodes apart (`namespace`, `kind`, `typeId`) and refuses the whole pack for a mistake there. `PackNodes.Load` reads the rest, for the editor and the command line; a
mistake there takes away one node in the editor and stops the command line. A pack with node files needs no `operators`. The files are in the hash of the pack's content. They need no permission: they are data, and only a DLL runs.

```json
{
  "schemaVersion": 1,
  "id": "studio.nodes.fx",
  "version": "1.2.0",
  "operators": [
    {
      "id": "Pulse", "displayName": "Pulse", "typePolicy": "FloatUnary",
      "inputs": [{ "id": "time", "type": "Float" }],
      "graph": "0.5 + 0.5 * sin(time * 6.2831853)"
    }
  ]
}
```

- An entry in `operators` has the fields of the built-in pack's `operators.json` (§8.2) plus how it is made: exactly one of `graph` (#323),
  `handler` (#325) and `lsl` (#326). The built-in file has none of these, because its instructions follow from `Operations.json`.
- The first part of `id` must be the `owner` in `project.lfxsettings`. `libera` is refused.
- An unknown field, a wrong type or a name used twice refuses the **whole pack**, with file, operator and field. Half a pack is
  never loaded.

**Built for #323** (`NodePackFile`, `ProjectNodePacks`):

- A pack is searched in the direct sub-folders of the node folder only. One id in two folders refuses both.
- `typePolicy` may be one of those that look at the input types alone (`ArithmeticBroadcast`, `FloatBroadcast`, `FloatUnary`, `NumericUnary`,
  `VectorUnary`, `Length`, `Compose`, `Select`, `Dot`, `Cross`, `Distance`, `Remap`, `ScalarComparison`), with the number of inputs it needs.
  The others belong to one built-in operator. Inputs are never Matrix or Quaternion, and at most 5, the parser's limit for a call. More can be allowed later; less cannot.
- `graph` is the operator's formula (§1.1). `cpu` and `renderNodes` are §1.2 (#328). `renderGraph`, `outputs` and `dslName` are refused as
  unknown until something uses them.
- A pack in the node folder is used unless `nodePacksOff` in `project.lfxsettings` names it (#324, U2). Such an entry changes nothing when no pack has
  that id. While a pack in the folder has the project's `owner` in its id, the owner stays, as with material parameters.
- `convert` and `batch` take `--project <project.lfxsettings>`. The editor uses the active project's node folder and settings.

### 1.1 The formula

`graph` is one expression in the language of the kernel text, read by the same parser (`GpuDsl`); only what a name means is different.
`0.5 + 0.5 * sin(time)` needs an input `time` in the operator's `inputs`:

```json
{ "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "0.5 + 0.5 * sin(time)" }
```

**`time` is that input, never the effect's clock.** To pulse with the effect, the artist wires the kernel's Time to it; wired to Age, the same
operator pulses with the particle. What a node does depends only on its wires.

| A formula may use | It may not use, and the message says so |
|---|---|
| its own inputs, by id | particle attributes, uniforms |
| numbers, `true`, `false`, `float2(…)` to `float4(…)`, `.x`, `.xyz` | `let`, assignments, a second expression |
| `+ - * /` and the built-in functions whose value their inputs alone decide | functions with a setting, a resource, state or a Matrix |
| operators of the same pack: `Pulse(time)` | operators of another pack. `sky.Pulse(x)` can be added later |

- **Checked when the pack is read**, with every combination of input types that `typePolicy` allows; the result must have the type the policy
  says. Numbers are Float, so `a * 2` does not fit `ArithmeticBroadcast`, which also takes Int.
- **Limits**: 256 nodes and 4096 steps per formula, with everything it calls. Operators that call each other twice double each time. The second
  limit is for those that only call and add no node. Circles are refused with their path.
- **Errors** name file, operator, line and column in the formula, and show the line with a mark under the place. A problem inside a called
  operator is shown at the call, with that operator's name.
- **Conversion**: `NodePackFormula.Expand` puts the nodes in place before every other step of `GpuCompiler.Lower`. Their ids start with the
  operator's full name, because the order of ids is the order of instructions: another pack changes no effect's bytes.

### 1.2 On the CPU (#328)

A CPU graph is made of nodes with a definition. For a formula it is made from the operator (#411, below). `renderNodes` names one that somebody wrote, in the form of the built-in pack
(shared-contracts §8.2): `"Studio.Pulse"`, or `{ "node": "Studio.Pulse", "inputs": ["b", "a"] }` when the operator takes the node's ports in
another order. `cpu` says how the CPU computes it:

| `cpu` | The CPU plays | Needs in the game |
|---|---|---|
| `"graph"` | the operator's formula, as built-in nodes that the converter puts in the node's place | nothing |
| the `typeId` of the node (C++) | an ordinary custom node. Its definition file has `"runtime": { "kind": "custom", "abiVersion": 1, "execution": "parameter" }` | the C++ node, registered as today (`host::ProjectNodeRegistry`, `libera_custom_nodes_register`, `FLiberaNativeNodes::Register`) |
| left out | nothing: the operator is **GPU only** | — |

- **Fields.** A `typeId` in `cpu` without `renderNodes` is refused, and so is `"graph"` for an operator with `lsl` or `handler`, which has no formula. A node belongs to one operator, and it is a
  node of the project: names of `LiberaFx` are refused. The node's ports are Float, FloatX2, FloatX3 or FloatX4, and their types must fit `typePolicy`.
- **Nodes made from the pack's file** (#411, `PackNodes.Load`). A formula without `renderNodes` is the node `<pack id>.<operator id>`, and a name in
  `renderNodes` without a definition file is made too. Ports, order, types and defaults are the operator's `inputs`; the result is `value`. Its type id is a
  hash of the node's name, so it is the same on every computer, and saved graphs open. Nothing is written to disk: two files with the same ports would
  drift apart. A written file with that name wins. Operators with `lsl`, `handler` or a C++ version, and those with an Int, UInt or Bool port, get
  none. Without the pack the node is an unknown node like any other. A pack that is switched off while the editor runs leaves its nodes in the
  open graphs; they are refused by name. Changed inputs need a new start, as with a definition file, because registered types never change.
- **GPU only** is an error wherever a CPU computes: Effect Graph, CPU particle stages, Render Graphs of CPU particles. It names the node, the
  operator and the change that would help. The node search does not offer the node there. A formula without `cpu` is GPU only too, and the message
  says that `"cpu": "graph"` is enough.
- **The same value.** `PackNodeLowering` (`Converter/Cpu`) makes the built-in nodes just before the graph's types are resolved; no VM operation is new.
  Each function becomes the node of the same operation, and both run the same formula (`Core/Shared/Vm/Formulas.lsl`). Something divided by 0 is 0 on both, and so are the root and
  the logarithm of a negative number; the CPU also tells the author which node had it (#581). `--node-pack-cpu` compares every function with the GPU reference.
- **What still differs.** A result that is larger than a float is 0 on both (#581). Sine and
  cosine of angles above about a million differ, as the built-in nodes do.
- **Formulas the CPU does not take**, with a message at the place: Int and UInt maths, `random`, a noise seed or octave count or an ease type that
  is not a number written in the formula, whole numbers above 16777216.
- **GPU Render Graph.** The node is the operator itself there, so its formula is expanded as in a kernel and `cpu` is not asked. `remap` and
  the noise functions do not exist in a GPU Render Graph, and `lsl` operators are refused by name until its shader has the project's functions.
- **Custom Topology** counts as a CPU place for this check, also for GPU particles.

**U1. One file or several?** §8.2 has a manifest, an `operators.json` and node files; the user's decision says one definition JSON.

| Option | For | Against |
|---|---|---|
| **A. Manifest and operators in one file (recommended)** | what was decided; one file to copy and review | a large pack is a long file |
| B. Manifest and `operators.json` apart | same layout as the built-in pack | two files that must fit |

With A, an operator that should also be a Render Graph node needed its normal node definition file (ports, names, places), named in
`renderNodes`. Since #411 a formula does not (§1.2).

**U2. Where is the choice of packs stored?**

| Option | For | Against |
|---|---|---|
| **A. `project.lfxsettings`: `"nodePacks": [{ "id": …, "version": … }]` (recommended)** | one file in version control: the whole team, the command line and CI agree. It already has `owner` | a change affects everyone, which is the purpose |
| B. The user's own profile | nothing shared changes | two people convert the same effect differently; CI has no profile |

**Built for #324: A, but the file lists the packs that are switched off**, `"nodePacksOff": ["studio.nodes.sky"]`, not the ones in use with their versions.

- A pack was put in the folder on purpose, so a new one is ticked and works at once. With a list of the packs in use, a new pack would be neither
  ticked nor refused by anyone, and the editor would have to write the file by itself to tick it.
- The same folder and the same settings file give the same result on every computer and on the command line.
- The version is not stored: nothing compares it (U4).
- A changed choice in two branches touches only the line of that pack. The editor reads the file again before it saves one.

The page **Settings ▸ Project ▸ Node Packs** has one checkbox a pack, with its comment, version and nodes. A refused pack has no checkbox and shows its
error. The project's `owner` can be set there, because without it every pack is refused. MCP: `libera_project_settings_file` lists the same packs, and `nodePack` with
`useNodePack` changes the choice. The same page asks for the permission of a pack's DLL (#325, §9).

With A, `convert` and `batch` need a `--project <project.lfxsettings>` option beside `--nodes`; `parameters` has one already.

**U3. What does an effect record about its packs?**

| Option | For | Against |
|---|---|---|
| **A. The project file: only full names, as today. The package: also id and version of the packs it used (recommended)** | project files do not change when a pack is updated; a package says what it was made with | an effect file alone does not say which version it was made with |
| B. Versions in the project file too | complete | every pack update touches every effect file |

**Decided with #326** (project coordination, 2026-12-20). The project file keeps only full names. A package records nothing about packs for now: a
formula operator is expanded by the converter, so a runtime needs no pack. Ids and versions matter only for operators with a shader. They
need a new flag in the package header, which older runtimes refuse. A package without such operators must stay byte-identical.

**Since 2026-12-22** (decided by the user): no flag, because a runtime without the pack refuses the package by name. The record is in shared-contracts §8.8.

**U4. An operator must change after effects use it.**

| Option | For | Against |
|---|---|---|
| A. An operator keeps its meaning; a changed one gets a new id (was recommended) | old effects never change silently | a wish for the whole game needs an edit of every effect |
| B. A version per operator with conversion rules | tidy ids | a second migration system |
| **C. No rule: the author decides each time (the user's decision, 2026-12-20)** | a change for the whole game is one edit | an old effect can look different after its next conversion, which is wanted |

The user's reason: to make every blink in the game faster, one changes the operator and keeps its name. For one effect, one makes a second
operator, or the operator has an input such as `speed` from the start. So there is no check, warning or refusal when a formula changes, and no
comparison of versions. **A change must reach every effect that uses the operator**:

- `convert` and `batch` read the packs each time they run, and never skip an effect as unchanged.
- The editor watches the node folder. After a change it reads the packs again, and the preview and the effect's length are made again
  (`NodeDefinitionCatalog.PacksChanged`). An exported package keeps the old formula until it is exported again.

This is about packs of projects only. The rules for LIBERA FX's own operators stay as they are.

## 2. One way in for all operators

Three sources fill one table, and the converter looks only at the table:

| Source | When | What it adds |
|---|---|---|
| Built-in data | generated C#, as since #318 | descriptors of the 76 operators |
| Built-in handlers | `LiberaGpuPack.Register`, compiled in | code for the operators that need it (#321, #322) |
| Project pack | JSON, only when a project uses packs (#323); DLL later (#325) | descriptors and `graph`, later handlers |

```csharp
internal interface IGpuNodePack { void Register(IGpuPackRegistry registry); }          // Converter/Gpu/GpuNodePacks.cs

internal interface IGpuPackRegistry
{
    void Lower(GpuLoweringStage stage, string idPrefix, IGpuLoweringHandler handler, params GpuOp[] operators);
    void Encode(IGpuInstructionHandler handler, params GpuOp[] operators);
}
```

This is built. A project pack also needs `Operator(string fullName)`, which gives the number of its operator; that comes with the table
below. The id prefix stands here for the built-in pack only; a project pack gets one made from its name (§3).

An operator without a handler is a plain instruction. It can have one lowering handler, one instruction handler, or one of each
(Decompose is lowered to its row form, which then needs its `aux` word). Two of one kind for one operator is an error at start. A pack may register only its own operators.
`Register` must not use a descriptor (§7).

**The built-in pack uses nothing that a project pack could not.** That is the test of the contract. What does not fit while #321 and
#322 are built changes the contract, not the rule.

### Inside the converter

`GpuNode.Op` is an enum, so a name the enum does not know cannot be held at all today. Proposal:

- Operators of project packs get numbers from 1024 in memory (pack id, then operator id). They are never written to a file.
- A name that is not found gets a number too, and the table keeps its text. Writing gives back the same name, so **nothing is lost**.
- Descriptors and handlers are found by this number in an array.

Interpreter instructions of #326 are numbered separately (§8.6). A `graph` operator never gets one.

## 3. What a handler gets and returns

This is the draft of the converter's own side. What a project's DLL gets is §9.

The contract has no way to compute a value. A handler that needs one calls Core's C ABI itself (`libera_vm_evaluate`, shared-contracts §4).

```csharp
public interface IGpuOperatorChecks                              // both kinds; empty by default
{
    void Validate(GpuNodeView node, IGpuDiagnostics diagnostics);
}
public interface IGpuLoweringHandler : IGpuOperatorChecks
{
    void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes);
}
public interface IGpuInstructionHandler : IGpuOperatorChecks
{
    void Resources(GpuNodeView node, IGpuResources resources);   // which slots the operator needs
    GpuInstructionWords Encode(GpuNodeView node, IGpuEncoding encoding);
}
```

| | Lowering handler | Instruction handler |
|---|---|---|
| Purpose | replaces nodes by other operators | fills the extra words of one instruction |
| Gets | read-only view of **all** its nodes in one kernel, and a builder | one node, slot numbers of declared resources, the constant pool |
| Returns | through the builder: new nodes, and for each old node exactly one node that takes over its id | `aux`, immediate values, the integer word, operand `d`; optionally another instruction (F-Curve → `CurveLut`) |
| Cannot | change other nodes, writes, attributes or flow | add nodes, or choose registers and the order |

- **All nodes of a kernel at once**, because Scalability reads the tier once for all its nodes, and Goal does the same with the time step.
- **Per kernel, not per program**, because GPU Render Graphs lower single kernels.
- **Missing inputs are filled with their defaults** before a handler runs.
- The builder refuses an unknown input, an id used twice and a node that was not replaced. The error names the id prefix, the operator and
  the node.
- A handler keeps nothing between calls. It may run on several threads.

**Order.** The converter's order today is: matrices, Goal, Collide, constraints, orientation, Scalability. Three stages cover
the operators in it:

1. project packs, until none of their operators is left;
2. `Early` (matrices);
3. `Normal` (Goal, Collide);
4. the converter's own steps (constraints, orientation);
5. `Late` (Scalability).

Within a stage the order of registration counts. A pack's result may therefore use every built-in operator. A circle between pack
operators is found when the packs load.

**Byte identity depends on the generated node ids.** Instructions are ordered by node id (ordinal), so `__gpuGoal_3` decides where an
instruction goes. #321 must keep each prefix, the counting order and the order of the steps. Project packs get a prefix made from
their full name.

**Stays in the converter**, because it belongs to the program and not to an operator: recording Home and Source Color, the spawn shape of
the flow, constraints, the orientation default, and the rows of a Matrix value (handlers ask the builder for them).

## 4. How the built-in operators move

| Issue | Operators | Kind | What the contract must give them |
|---|---|---|---|
| #321 | Spring, Arrive, Arrive Progress, Arrive Color | lowering | time step, `Ease` |
| #321 | Collide Shape | lowering | output chosen by the node |
| #321 | Scalability | lowering | also in GPU Render Graphs |
| #321 | Decompose, Transform Point, Transform Direction | lowering; Decompose also instruction | matrix rows, several outputs |
| #321 | F-Curve | instruction | another opcode, table in the constant pool, equal tables shared |
| #321 | Emitter Box, Sphere, Circle: removed with #192, 2026-12-23 | — | — |
| #322 | Flow Map, Sample Field, Field Inside, World Field | instruction | resource slots, World Field list |
| #322 | Scene Depth, Collide | instruction | a slot the converter adds itself |
| #322 | Point Set Sample, Read, Count | instruction | Point Set list, columns |
| stay in the converter | Constant, Read Attribute, Read Uniform, Read By ID, Component, Reroute, Emit Event | — | they are the graph itself; other operators are built from them |

World Field's input was registered as Float against its own type rule; corrected with #322.

With each move, the operator's cases in `GpuCompiler` (validation) and `RegisterBytecode` go. `GpuDsl` (text form) also has
cases per operator. It is not part of this contract: until it reads the table, a project operator has the plain call form.

Whether a GPU Render Graph may use an operator is data: `renderGraph` in `operators.json`. No built-in operator is limited to Spawn or
to Update, so there is no field for that.

## 5. A missing pack or operator

Built with #320, in the way of unknown effect nodes (#117). Before, one such operator kept the whole project from opening.

**U5. What should happen?**

| Option | For | Against |
|---|---|---|
| **A. As for unknown nodes: it opens, the node is kept and marked, saving loses nothing, conversion stops (recommended; #323 asks for it)** | work goes on without the pack; nobody loses data | the editor must show a node without ports data: they come from the wires |
| B. Refuse to open, as now | nothing to build | one missing pack locks the project |

How A is built:

- A name `<pack>/<operator>` that nobody knows gets a number from 1024 on, in this process only (`GpuOperatorNames.TryRead`). The node
  keeps all its fields and is written with the same name. A name without a pack is still refused, as before.
- `GpuOperationRegistry.Describe` gives such an operator a stand-in. The editor draws the inputs the node was saved with, marks the node
  with the same band as an unknown effect node and shows no settings, since nobody knows what they mean. The log says it once on opening.
- `GpuCompiler.Validate` reports `MissingOperator`; `UnknownNodes.RequireNone` stops the conversion and lists all of them (the text
  shows eight). It looks only when this process has read such a name, so other conversions pay nothing.
- The text view of a kernel with such a node, or with any operator of a pack, stays empty: the language has no word for it. A text is not applied to it (it stays a
  draft with the reason), because that would delete the node.
- A saved node may have at most 64 inputs and 64 values.

The messages (editor: on the node and in its diagnostics; command line: the same text and a failed exit code). They
come from `ProjectNodePacks.Problem`:

| Case | Message |
|---|---|
| Not in the node folder | `GPU Particle "Sparks", node "pulse": 'studio.nodes.fx/Pulse' needs node pack 'studio.nodes.fx', which is not installed.` |
| There, but switched off | `… needs node pack 'studio.nodes.fx', which is switched off in the project settings.` |
| Pack there, operator not | `… 'studio.nodes.fx/Pulse' is not an operator of pack 'studio.nodes.fx' 1.1.0.` |
| Pack refused | as "not in the node folder", and then `A pack was refused:` with the pack's own error |

Conversion reports all such nodes at once, not only the first. A package that is already converted needs no pack: the engine
knows only instructions.

## 6. Deliberately not possible yet

| Not possible | Comes with |
|---|---|
| Project operators at all: #320 to #322 only move the built-in ones | #323 |
| A project's own `.lsl` instruction | #326 (trial), #327 |
| The C++ version of an operator in the editor's own preview, which has no C++ of the project (§1.2) | open; preview it in the engine. The editor does not say so yet: a mark on such a node is an open piece of its own |
| Replacing or changing a built-in operator | not planned |
| New resource kinds, attributes or uniforms from a pack | not planned |
| New type rules; a pack picks one of the existing `typePolicy` names, also for an operator of a DLL | when a pack needs one |
| Reloading a DLL while the editor runs | not planned; restart, as for editor extensions |

**U6. How is `graph` written?** (Needed for #323, not for #320.) **Decided by the user, 2026-12-20: A**, a short formula such as
`0.5 + 0.5 * sin(time)`.

| Option | For | Against |
|---|---|---|
| **A. The text language of GPU programs, inputs by name (recommended)** | short, reviewable; the parser and its checks exist | inputs as names must be added to it |
| B. A list of nodes in JSON, like a saved kernel | no language; the editor could export it | long and hard to write by hand |

Both end as the same nodes, so the CPU version (#328) does not depend on the choice.

**U7. Name of the DLL contract.** A DLL author refers to it, so it is fixed from #325 on. Recommended: a new assembly
`LiberaFx.Nodes.Abstractions` with its own API version, apart from `LiberaFx.Extensions.Abstractions`: that one is for the
editor, and the command line does not load it. It holds the types a handler needs (`GpuType`, the views, the interfaces) and nothing of the
converter. In #320 these are `internal` in the converter; the split is made in #325.

## 7. Cost

| When | Built-in operators | With project packs |
|---|---|---|
| Start | nothing | nothing |
| First use of a GPU operator | the generated table as now, plus one `Register` call: about 20 operators with a handler, no JSON, no reflection | JSON read once per process, again only when a file changes |
| Conversion | one array look-up per node, one call per handler and kernel that has its nodes. No JSON, no name strings | the same; `graph` is parsed when the pack loads, then copied |
| In the game | nothing | nothing |

- **Rule: using a packet, a name or a hash never builds the descriptors.** Reading or writing a packet, its hash, an instruction's name or
  a pack's id must work without them; they are built when an operator is first used. Most effects have no GPU operator, but their
  sprites still write GPU packets. #318 broke this rule at first, through one static initializer, and every conversion paid about 10 ms.
- The same holds for packs: their JSON is read when the first operator name that is not built-in is looked up, or when the editor
  shows its palette. Handlers are created with the descriptors.
- Guard: `GpuOperationRegistry.Built`. `--gpu-program-export` converts an effect without GPU operators in a fresh process and fails when
  the descriptors were built; `Converter/Gpu.Tests` checks the packet hash, names and outputs alone. #323 extends it to pack files.
- Known: reading and parsing the 76 operators as JSON took 10 to 15 ms in a cold process (#318, busy machine). That is the order of size for a large pack,
  and only for projects that have one. A project without packs must not pay for the feature.
- Not known: the cost of the handler objects at that first use. #320 measures it as #318 did (alternating builds, start and the largest
  samples). The limit is "not slower".

## 8. Steps of #320

1. The table by number with room for unknown names (§2). Files do not change.
2. The interfaces, the registry and the stages; the converter's `Lower` runs them. No operator moved yet.
3. Two operators as proof, one of each kind: **Scalability** (also in Render Graphs) and **F-Curve** (other opcode, constant pool).
   #321 and #322 then repeat the pattern.

**Built ahead, because no answer to U1-U7 changes it** (#321 and #322, 2026-12-20): the two handler interfaces, the stages
and all handlers of the built-in operators in §4, with their checks. What it taught us about §2 and §3:

- One handler serves a **group** of operators (Goal's four, the three matrix operators). They share generated ids and values, so
  the order of their nodes in the kernel must be kept. Two handlers would number differently.
- An instruction handler can also set the **type** (F-Curve is always Float).
- A Matrix value's rows come from the builder (`MatrixRows`).
- A handler that does not give its last node the authored id (the formula of a project's pack) uses `Replace(id, by)`, which points every
  reader at another node.
- `Validate` is two calls: the node's settings before its input types are checked, its resource after. The order of the messages depends on it. A
  handler also says which settings its nodes may carry at all (`Payload`).

**Also built, independent of U1 to U7** (#320): the registry and its errors, the builder's checks, `renderGraph` as data, and the axes of a
Flow Map, which its handler now puts into the integer word (the register compiler named that operator before).

**Left out on purpose:**

- `OutputType`. An operator with a chosen output lists its outputs with their types as data (Decompose does), and its handler's `Validate`
  checks the node against them. No caller needs a method as well.
- Read-only views instead of `GpuNode`. They are the types of the DLL's assembly and belong to #325 (U7); two sets of the same types
  inside the converter would only cost.

Step 1, the unknown names, is §5. With it #320 is complete; #323 builds on it.

Done when every sample, past asset and fixture is byte-identical, start and conversion are not slower, and no interface offers a way to
compute a value.

**The issue names stage 1b of #291 as a precondition.** Its definition (`Editor/Assets/Gpu/Layout.json`) exists since request 0089 of the local CI. We see no
need for it here: a handler returns words, not memory layouts. #326 does need it, because a project shader includes the layout.

## 9. The DLL of a project's pack (#325)

Status: built, 2026-12-23. For the operators that data cannot express: loops, attributes read once for many nodes, constants looked at while
converting. It works in the editor and on the command line, and nothing of it reaches a game.

### 9.1 The pack file

`"assembly": "StudioNodes.dll"` at the top, and `"handler": true` in each operator that the DLL makes. The name is a file in the pack's own folder, never a path.
An assembly without such an operator, or the other way round, refuses the pack: nobody shall be asked to trust a file that has nothing to do.
Ports, types and names stay in the JSON, so the editor can show an operator without running anything.

The DLL's step runs for Spawn, Update and the kernel of a GPU Render Graph (`GpuKernelStage`). It makes GPU nodes only. On the CPU such an operator is GPU only,
or a C++ version that `cpu` names (§1.2); the C++ version needs `renderNodes` and is part of the game, not of this DLL.

### 9.2 Trust

**No code of a DLL runs before the user has said yes to exactly its content.** A DLL is a program; there is no sandbox.

| | Rule | Why |
|---|---|---|
| What is trusted | the SHA-256 of the DLL, together with the pack's id. Several contents of one pack can be allowed | a name, a path or a version can be given to another file. Two projects can use two versions of a pack, and must not take each other's permission away |
| One file | the DLL may refer to .NET and `LiberaFx.Nodes.Abstractions` only; read from its metadata, before anybody is asked | otherwise the hash would not cover all the code |
| What is run | the bytes that were hashed, from memory, not the file a second time | the file could be exchanged in between |
| Changed content | the permission does not fit it, at once. The DLL is noticed like every other file of the pack | also after the user's own build; there is no "always trust this folder" |
| Where the editor keeps it | `LiberaFx/node-pack-dlls.json` in the user's application data | **never in the project**: a project from elsewhere could bring its own permission |
| Who can give it | the question on the page **Node Packs**, which shows id, file and hash. MCP shows the state and cannot change it | an assistant or a script must not answer for the user |
| Taking it back | unticking removes the content that is shown, and the page says so | another project may still use the other one |
| A list that cannot be read | allows nothing, and a new permission is refused instead of written over it | the others would be lost |
| Command line | `--trust-pack <pack id>=<sha256>`. It does not read what the editor saved, and a DLL with another hash stops the command | the same command gives the same result for everybody; a build script names what it has checked |

This replaces `packs.lock.json` of shared-contracts §8.2: a lock file in the repository would have let a project trust itself.

A content that was allowed once stays allowed until it is taken back, so an older build of a pack runs again without a question.

`LIBERAFX_DATA_ROOT` moves the application data, and this list with it; the tests need that. It is no way around the permission: whoever can set the environment
of the editor can already start programs as this user.

The JSON and the shader files need no permission. The command `shaders --project` reads only these: it never runs a DLL, takes no `--trust-pack`, and writes the
shader operators of a pack whose DLL is not allowed. A pack whose DLL may not run still gives its formula operators; the others are marked in the graph like
those of a missing pack, and the message says what to do.

**One content in a process.** Code that has run cannot be taken back, so a DLL that is rebuilt after it ran needs a restart, as decided for editor extensions. Before
the first run no restart is needed: a yes takes effect at once. The file is never locked, so a build does not fail because the editor is open.

### 9.3 The contract: `LiberaFx.Nodes.Abstractions`

An assembly of its own (U7), without anything of the converter in it. Its assembly version is the API version: another major one, or a newer minor one than the
program's, is refused when the pack is read.

- `IGpuNodePack.Register` names a handler for each operator with `"handler": true`. A missing, a foreign or a second one is an error of the pack.
- `IGpuLoweringHandler.Lower` gets all nodes of its operators in one kernel and adds others: constants, attributes, values of the effect, components, and operators whose inputs
  alone decide their value (the ones that a formula may use, §1.1), with the formula and shader operators of its own pack. It replaces each of its nodes by one value.
- The builder checks each call: types, inputs, names. `GpuNodeException` is a message for the artist on the node. Every other exception stops this conversion and names the operator; the editor goes on.
- `NodePackCode.Expand` runs before the formulas, because a handler may use them. The ids start with the operator's full name, as in §1.1.
- `Samples/NodePack.Studio.Handler` is a pack made this way, and the code on the page `docs/site/node-packs.md` is its code. Suite `--node-pack-handler-sample` builds it with the
  page's command and goes through the page's steps, the permission included.
- The contract has no maths. It cannot stop a handler from calculating a constant in C#; the difference to Core's result is then the pack's own.

**Left out, because nothing needs it yet.** All of it can be added without breaking a pack:

| Left out | Why |
|---|---|
| An instruction handler (§3) | it fills the extra words of an instruction. An operator of a project has an instruction only with `lsl`, whose function gets numbers alone |
| Settings on a node | a pack operator has inputs only, whatever makes it |
| Operators with a setting, a resource or state, from a handler | the builder would need their settings |
| A check while the graph is edited, apart from the conversion | the editor converts a program to check it |

### 9.4 Cost

A project without a pack DLL pays nothing. A DLL is read and hashed with its pack, and started when an operator of a pack is first looked up or listed.
