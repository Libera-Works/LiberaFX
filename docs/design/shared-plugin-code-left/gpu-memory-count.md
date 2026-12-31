# The memory of an effect on the GPU: what Core does not count yet

Status 2027-01-01, read at `532014d3c3` (`feat/f2-frame-values`, Core) and `48e0840478` (`feat/f2-export-memory`, converter). For the foundation 2 work (F2) of [foundation-2.md](../foundation-2.md).

`libera_gpu_payload_bytes` (`scopeBytes`, `programBytes` and `fluidBytes` in `Core/Source/Gpu/LbGpuStepOrder.cpp`) counts the memory of one scope. The game, the preview and the export compare it with 512 MiB.
The converter still has a sum of its own beside it, `ownedBytes` in `GpuProgramDelivery.cs`, because Core's leaves out the parts of section 1. The aim is **one formula, in Core**; then the converter's goes (section 4).

In the formulas, `capacity` is the number of particles of the system, `rows` the rows of values of a ribbon's material, and a word is 4 bytes.

## 1. Missing in Core

| | What | Bytes, as the converter calculates them | Who has it |
|---|---|---|---|
| 1 | **Neighbour rules** (Spatial, Shortest Path, Propagation): history, state of a slot, counters | `capacity * 18 * 16 + capacity * 16`, and `(16 + capacity) * 4` for counters. Core counts 16 bytes and the counters of the simple rules | these ribbons, and the links of Constraints, which are topologies too |
| 2 | **Custom rules** (a rule graph): registers, output rows, ranks | `capacity * registers * 4 + capacity * stride * 4 + (2 * capacity + 1) * 4` | a ribbon with a rule graph |
| 3 | **Render Graph of a ribbon** | `points * (registers + stride) * 4`, with the points that are drawn (`pointCapacity`) | a ribbon whose material has a graph |
| 4 | **Constraints**: the buffer of links | `(4 + 9 * capacity) * 4`, once for a system | a system with Constraints |
| 5 | **Constraints**: the solver's own rows and its shapes | `capacity * 5 * 16`, and 32 for each shape. **The converter does not count these either**; the engines allocate them | a system with Constraints |
| 6 | **Events that a Point Set reads** | `capacity * copies * 64`; copies is 2, with broken links 10 (`gpu_point_set::publishCopies`) | a system with Event Points |

For 1 and 2, Core need not repeat any number: `gpu_work::topologySizes(gpu_work::topologyInput(draw, capacity))` and `customTopologyRegisters` (`LbGpuWork.h`) say what the engines allocate. Counting from them also covers trails, chains and
Interpolate, so the present special cases for `subdivisions` and Trail go. For 4 and 5 the description has `linkWordsPerParticle` and `scratchFloat4PerParticle`.

## 2. No longer on the list

An earlier list, and the comment beside `ownedBytes`, also named the read-backs. **They are counted:**

- **Point Sets**: `regionWords * 4 + scratchWords` words are the snapshot, the ring of three and the scratch.
- **World Fields** that the CPU reads: `(16 + slots * 20) * 4`, the same as the converter's; and four copies of the grid of each field that particles write.
- **Segments** of a ribbon: they are in the 52 bytes of a point (48 and 4).

## 3. How far this is proved

A formula with all of section 1 but the shapes was put into Core for a trial and both sums were printed: 49 runs of 34 samples with work on the GPU. **46 gave the same number, none gave less than the converter's.** Two gave more:

| Sample | Core more by | Reason |
|---|---:|---|
| FieldFluidCarry | 1,536 bytes | not examined; it has three scopes |
| FeatureScopeDraws | 48 bytes | not examined |

The samples prove the trails, the chains and the Render Graph (3). The neighbour rules (1), the custom rules (2), the Constraints (4, 5) and the events (6) **rest on reading** Core and the engines, so F2 needs a test of
its own for each: a payload with that part, and the number written out by hand.

Core counts a little that the converter does not: the copy of the values for a material (`points * rows * 16`). That is right, since the engines make it. The 46 equal runs have no such values.

**Counted by nobody**, before and after: the copies of particles drawn between two fixed steps, sorting, the instances and output rows of renderers, the registers of a sprite's Render Graph, the grids of metaballs, and the copies
for further cameras. They depend on the engine, the settings and the number of cameras, not only on the effect. The 512 MiB are therefore the memory of the simulation, not all of it.

## 4. What goes when Core counts them

- The sum in `GpuProgramDelivery.cs` with its check, `GpuTopologyBytes`, `RibbonRenderBytes`, `GpuConstraintLinks.OwnedBytes`, `GpuPointSetSources.OwnedBytes` and `SprayBytes`, `GpuParticleFieldBinding.OwnedBytes` and
  `GpuFieldReadback.OwnedBytes`. `Fluid3DCompiler.OwnedBytes` stays: the check of one fluid in the editor (256 MiB) uses it.
- The message that names an Interpolate node ("'Rounder' ... up to 1,048,576 points", tested in `Tests/TopologyLayerTests.cs`) takes the node from that sum today. Core's refusal has only the scope and its bytes, so the converter must
  keep the choice of the largest Interpolate and take the bytes from Core.

An effect near the limit can be refused after this that was not before, by the parts of row 5 and the copy of values: with Constraints 80 bytes a particle, so 80 MiB for 1,048,576 particles.
