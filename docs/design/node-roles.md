# The roles of the nodes, one by one (#648, step 3)

The work list for step 3 of [nodes-out-of-the-body.md](nodes-out-of-the-body.md): which word each definition gets, and which list in the code then goes. A word is added only when two places ask for it, or one place lists several nodes.
Places in the code: brought up to `bfbe5704ef` on 2027-01-02; the search itself was made at e3f170becd. Read: every line of `Editor` and `Converter` that compares a node with a name in quotes or with `GraphNodeKind.X` (1,547 lines, without samples, catalogues of ids and AI tools), and the lists behind constants such as
`PointSetTable.EventsKind`, as far as a search for them went. A list that is built in another way can still be missing.

**Step 3 is done:** the loader knows every word of sections 1 and 2, and refuses an unknown word with the file, the word, its place and the nearest known one. `GraphNodeDefinition.Roles` (`NodeRoles.cs`), `IsInternalRuntime`, `IsListed`, and `Passes`, `Space` and
`Gives` at a pin or a value give them to the program. In the files stand `internal`, `sink` and `listed`. Each other word is written with the step that removes its list. The rows for these three say what has gone.

## In short

- **Ten words for a node, and eight kinds of a value.** The plan did not have four of the words: kind of renderer, what a Field collects, "comes from the engine", "not offered".
- **Ten questions follow by themselves** from types, places and content, and need no word.
- **Two lists looked as if they did not agree** (section 5). One was a fault and is repaired; the other is right as it is.
- Words for the life of an effect and for the borders of groups are not made. Those cards belong to the compiler.

## 1. Words for a value: whose name is it?

**Done (step 4a).** `"editor": { "kind": "pointSet" }` at a value: it takes the name of a Point Set, and the editor offers the names of the document. Nobody lists choices there, and the text for "none" comes with the kind. `"typed": true` beside it: the name is typed in a text field, and no list
is offered. Code asks `NamedThings` (`Taken`, `Given`, `Renamed`, `ReadsPointSet`, `ReadsField`) and does not compare cards or the ids of their values. The other kinds (`choices`, `slider`, `pictures`, `multiline`, `font`, `radio`, and those of an Inspector extension) are controls only.

| `kind` | Nodes and values | Typed (`"typed": true`), as before; a list would be better for most of them, and is a change that a user sees |
| --- | --- | --- |
| `pointSet` | `pointSet` of Point Set, Point Set Sample, Info, Count, Curve Sample, Curve Follow, Emit from Shape, Burst per Event, Event of Particle, Topology Surface Edges, Geometry Copy to Points, Sweep, Revolve, Point Set, Image Distance to Lines; `fitTo` of Point Set Sample | `pointSet` of World Field Derived |
| `field` | `field` of Collide Field and Point Set Constrain; `pushedBy` of Fluid 2D and 3D | `field` of the particle's World Field |
| `topology` | `topology` of both Ribbon renderers; `stretchTopology` and `bendTopology` of Constraint Solver and Point Set Constrain | `topology` of Point Set Topology, World Field Derived, World Field Line Velocity |
| `attribute` | `attribute` of Read Attribute, Set Attribute, Render Particle Custom | `attribute` of World Field Gather |
| `pointAttribute` | `attribute` of Point Set Sort and Weight, `stripAttribute` of Sort: the file lists the columns that they can read | `attribute` of Point Set Read Attribute |
| `variable` | `name` of Read Variable and Set Variable | |
| `system` | `system` of Point Set Events | `system` of Point Set Particles, World Field Derived, World Field Gather |
| `event` | `eventName` of Point Set Events | |

**The value that gives a name** is the other side: `name` of Point Set Output, Topology Output and Variable, `fieldName` of the 14 World Field cards, `eventName` of Emit Event. It gets `"gives": "pointSet"` and so on, so that renaming can find both sides.

| Went | File |
| --- | --- |
| `IsPointSetChoice`, `IsFieldChoice`, `IsTopologyChoice`, `IsAttributeChoice`, `IsVariableChoice`, `IsEventSourceChoice`, `IsEventNameChoice` | `NodeParameterEditorViewModel.cs:140-215` |
| `ContainsPointSets`: has a value of the kind `pointSet`, an input `Location`, or a value of the kind `topology` in a Constraint Solver | `GraphLayers.cs:60` |
| `PointSetReaders`, `FieldReaders` | `RootFlow.cs:38-47` |
| `IsAuthored`: **stays**. It names the cards that the host lowers, which is an operation | `HostPointSetLowering.cs:19` |

## 2. Words for a node

| Word | Nodes | Goes |
| --- | --- | --- |
| `"births"` (**done, 4d**; code asks `EmissionBirths`) | `endless`: Emitter Rate. `onSignal`: Emission Burst. `finite`: Burst per Event, and Point Set Count with `"birthsWhen": { "parameter": "domain", "equals": "events" }`. Every other node: no word, which counts as endless | the cards in `EmissionEnds.cs`, `TextCapacityHints.cs`. A card with `onSignal` that passes no Signal on comes with every Signal at its inputs. The rate of 0 and the Duration stay C# in `BurstTiming`: they are settings of one node |
| `"passes"` (**done, 4d**; code asks `SignalPasses`) at an output: the inputs whose Signal comes out there | Delay, Sequence, Branch, Quality Branch, Signal Capture: `signal`. Signal And, Signal Or: `a`, `b` (not `reset`). Emission Burst: `signal` | the table in `EmissionEnds.cs`, but for reroutes and borders. An output that the file does not list, such as a further one of Sequence, counts as all of them |
| `"space"` (**done, 4d**; code asks `CardSpace`) | `effect`: World Field of the particle, Collide Field, Plane, Sphere, Box. `world` at the output: Point Set External Points, Particles, Events; and, at the node because its file lists no outputs, Particle Input Vector3 and Vector4. `emitter` at the outputs `matrix` of Emitter Input (its older names `position`, `trMatrix`, `scale` are not listed and count as it) and `matrix`, `previousMatrix` of Emitter Context; Emit from Shape with `"spaceWhen": { "parameter": "followEmitter", "equals": true }`; Curve Follow with `"spaceUnlessWired": "matrix"` | all three lists in `EmitterMatrixHints.cs` |
| `"sink": true` | 24: CPU and GPU Particle, Particle Spawn and Update, Debug Model, Debug Text, Geometry Result, Image Result, Render Output, Output Property, Output Signal, Instance Output Property and Signal, Spawn Output Signal, Variable, and the nine Group Outputs | the list of names in `AddDefinition`. Renderers and Signal nodes without an output are let through by other rules, which stay. The other names of the list have an output by now, or do not name their outputs at all, and just go |
| `"internal": true` | 98: every kind that begins with `TemporalPrevious`, `MatrixRuntime`, `LifecycleRuntime`, `LogicRuntime`, `VariableRuntime`, `MathRuntimeFast`, `GameIoRuntime`, `CpuParticlePointSetRuntime`, `CpuParticleLocationRuntime`, `CpuParticleEmitterRuntime`; and the names that the same property lists one by one | the list of names in `IsInternalRuntime`. A tool writes the word into the 97 files once; a test compares it with the old rule before that goes |
| `"listed": false` (new) | Quality Branch, GPU Particle, and the 15 cards for one attribute: Position, Velocity, Color, Size, Life, Age, Id, Seed, Step Delta, and Set Position, Velocity, Color, Size, Life, Age | `GraphConversionRegistry.cs:68-73`. Variants of a family go on following from `GraphPolymorphism` |
| `"draws"` (**done, 4b**; only for the standard renderers: a project's own has `"renderer"`, the name of its drawing code) | `sprite`, `model`, `decal`, `light`, `metaball`, `ribbon`: one CPU and one GPU card each. `radialBlur`: CPU only | `MaterialParameterPins.cs:62-63`, `RendererNeeds.cs:168-172`, `RendererCards.cs:32`, `VertexAnimationPins.cs:27`, `ParticleSpriteAuthoring.cs:66`, `SpriteAnimationLibrary.cs:142`, `ParticleAttributeLowering.cs:83`. Code asks `RendererDrawings`. Six ids of types in `CpuParticleCompilation.cs`, which the limit does not see, went too. The pairs in `RunsOnLowering.cs:163-168` follow: the same word, the other target |
| `"collects"` (**done, 4b**; code asks `FieldCollections`) | World Field Collect Particles: `particles`; Collect Fluids: `fluids`; Collect Fields: `fields`; Collect External: `game` | `EffectDependencies.cs:163-166`, `GpuFieldReadback.cs:75`, `RootFlow.cs:123`, `GraphNodeViewModel.cs:140`, `GraphWorkspaceViewModel.Layers.cs:448`, `LayerFlowView.cs:616`. The number in the package (`WorldFieldTable.cs:184`) is an operation and stays |
| `"from": "engine"` (**done, 4b**; code asks `EngineCards`, and the output says which of the three it is) | Engine Material, Engine Model, Engine Texture | about 15 lines: `ReferencedResource.cs:95`, `ResourceAssignment.cs:90-96`, `ResourceIdentityExport.cs:200-251`, `RendererNeeds.cs:143-164`, `RenderNodeSchema.cs:28-33`, `GpuProgramDelivery.cs:466-888`, `CpuParticleCompilation.Draws.cs:186,423`, `ProceduralProgramBindings.cs:18`, `RibbonRendererCompiler.cs:307`, `HostReadOutputLowering.cs:65`, `ParticleModelPayload.cs:22` |
| `"size": [width, height]`: what a card needs besides its pins and fields. **Written** (step 4c) | 40 cards. The height of its picture needs no word: a node with a `pixelOperator` or a `geometryOperator` has one | `CardSize.cs:106-114`, gone |

Everything in "Goes" keeps its question and loses its names: `node.Kind.Value is "A" or "B"` becomes one question to the definition.

## 3. What follows by itself

| Question | Follows from | Goes |
| --- | --- | --- |
| is a Field card (**done, 4a**) | a value that gives the name of a Field | `WorldFieldTable.Kinds.cs:52`, 14 names |
| may stand in a Local Field (**done, 4b**) | a Field card with the place `localField`. The fluid cards give no such name, so they stay apart | `WorldFieldTable.Local.cs:20`, 9 names |
| reads a Point Set without naming it | an input `Location` and an output with a value (Point Set Read, Read Attribute). Particle Stage Output only stores one | part of `ContainsPointSets` |
| is replaced by its content | it has `content`. Cards that C# goes on lowering (Color Ramp, Select) stay in the list | `PackageParameterDelta.cs:158`, `HostReadOutputLowering.cs:67`, the calls in `GraphPolymorphism.cs:309` |
| is read by the host and not by the VM | container, renderer or `"from": "engine"`, or a made resource | `HostReadOutputLowering.cs:60-65` and `PackageParameterDelta.cs:247`, which ask the same and have two lists |
| is a material, or a made texture | the type of the output, `Material` or `ProceduralTexture` | `RendererNeeds.cs:164`, `ReferencedResource.cs:93` |
| is a made model | the type of the output is **not** enough: 17 cards of Point Sets give `Model` too. It has `ProceduralModel` in the code already (`ShapeCards.IsModel`); the other lines call that | 12 lines that compare the name again |
| is a number with a box | it has one value, `value`, no input and no runtime | `GraphNodeViewModel.cs:285,436`, `GraphEditorView.Editing.cs:264`, `CardSize.cs:33`: gone, they ask `ConstantFormula.Is`. Left: `FixedChoiceLowering.cs:175`, `TextCapacityHints.cs:211,345` |
| is a card of a picture | it has a `pixelOperator`. Which node runs an operator is asked at one place, `ProceduralPixelGraph.Definition`; for a model it is `ProceduralGeometryGraph.Definition` | `GroupExposedItem.cs:40`, `CardSize.cs:75,110`, and 12 places that made a name from `"Image"` or `"Geometry"`: gone |
| is a curve | the card on the canvas has one (`Curve`). Only the making of a card and the check of a file ask for the name | 6 lines, gone |
| is a clock of the effect | the flag "reads from outside" in the catalogue, which Phase Time, Current Phase, Branch Time, Curve, Enum Select and Logical still lack | `GpuStageInputs.cs:19`, `RenderGraphCompilation.cs:240` |

## 4. Names that stay in the code

| Names | Lines (guessed) | Why |
| --- | --- | --- |
| On Start, On Destroy, Owner Destroy, Life Time, Instance Remaining, Instance Normalized Age, Emission Start | 45 | the life of an effect. The compiler gives them their meaning, and there is one of each |
| Input and Output Property and Signal, their Instance and Spawn forms, Current Camera, Owner Matrix | 90 | the border to the game |
| View, Particle and Context of a Render Graph (`RenderView`, `RenderParticle`, `RenderContext`) | not counted here | they are the inputs that the compiler gives to a Render Graph. Proposed on 2027-01-02: count them as its own cards |
| Group and Spawnable borders, layers, reroutes, particle stages | not counted here | structure (section 2.2 of the plan) |
| the nodes that a lowering places: Add, Compose Vector and others | 150 | the compiler counts on the standard nodes (section 3.3) |
| operation tables: `VfxProgram.CompilationHelpers`, `GpuRenderGraph.*`, the writes of a stage (`GpuRenderGraph.Stage.cs:81-104`) | 200 | no role. They go to the catalogue with step 7 |
| Spring, Arrive, Collide, Curve, Emit from Shape, in the file that holds them | 60 | content, steps 6a and 6b |
| the types `Float`, `Bool`, `Color` | 120 | a type is not a node |

## 5. Two lists that looked wrong

1. **Local Topology was not internal: a fault, repaired.** Add Node and the AI tools offered this container, which no canvas shows. The test asked for the three root layers only; now it asks for every hidden container (`GraphLayers.IsHidden`).
2. **Collide with Scene Depth is rightly missing** where the other Collide cards stop the hint about an unread Emitter Matrix. A plane, a sphere or a box stays at the origin of the effect, and particles that went on with the owner would leave it. What the camera sees has no place in the effect,
so such a system can go with its owner, and the hint is good advice. `EmitterMatrixHintTests` has this case. So in step 3 this card gets **no** `"space"`.

## 6. Color Ramp, the newest node

It needs no word of its own. It is a value card with a Color output, it is offered in lists, and it makes the same Lerp nodes for every target before the conversion. Two things to know:

- **It stays C#** (`ColorRampLowering`). It makes one Lerp for each key, and turns that follow the length of a list are not in Carina (row 4 of section 2.3 of the plan), like the Repeats of a Burst.
- Its keys have the type `colorKeys`, which has an editor already. Only Color Ramp and Image Color Ramp have such a value.

## 7. Order of the work

In the steps of the plan: 1 is step 3; 2 is 4a and 4b; 3 is 4d.

1. The loader knows the words, and refuses an unknown one. `internal`, `sink` and `listed` first: no screen and no package can change, and a test compares the sets with the old lists.
2. The kinds of values (section 1), then `draws`, `from` and `collects`.
3. `births`, `passes` and `space` last. They decide about hints and about when an effect ends, so each needs its own tests.

The safe defaults: no `births` counts as endless; no `passes` means that the Signal starts here; no `space` gives no hint away; a missing `sink` fails while the definitions load. Each step leaves every package of the samples the same bytes.

## 8. What step 4c left, with a proposal for each

No word was added for these. The places are those that the limit still counts.

| Names | Where | Proposal |
| --- | --- | --- |
| Loop Clock, Force Current, Force Effect, Owner Discontinuity | `IdleEndHints.cs` (when an effect ends by itself) | They belong to the life of an effect, like On Start and Life Time (section 4). Count them as the compiler's own cards; no word |
| Scalar F-Curve | `GraphValidator.cs:71`, `GraphNodeViewModel` (a new card gets its first curve) | It is one node, and the two places are the one that makes its curve and the one that checks it. They stay |
| Add, Subtract, Multiply, Divide at the keys + − × ÷ | `GraphEditorView.Editing.cs` | The language has the same four signs (`EffectForm.Signs`). One table of signs for both, when step 7 gives the signs to the catalogue |
| Add, Multiply, Divide that are read, not made | `EmissionEnds.cs:105`, `GpuEventSpawnLowering.cs:106-114`, `TextCapacityHints.cs:310` | They follow a sum or a product to its parts. The first goes with step 4d; for all three the question is "which operation", so the catalogue answers it after step 7 |
| Geometry Shape | `GraphWorkspaceViewModel.Editing.cs:191,517` | What a new card begins with; stays |
| Float and Int, one of them with Bool | `FixedChoiceLowering.cs:175`, `TextCapacityHints.cs:211,345` | One number each, without the vectors. They are own cards, so the limit does not count them; they stay |
