# The memory of an effect on the GPU: what Core counts

Status 2027-01-01: done (`feat/core-counts-all-gpu-memory`). For the foundation 2 work (F2) of [foundation-2.md](../foundation-2.md).

`libera_gpu_payload_bytes` (`scopeBytes`, `programBytes` and `fluidBytes` in `Core/Source/Gpu/LbGpuStepOrder.cpp`) counts the memory of one scope. The game, the preview and the export compare it with 512 MiB. It is the only formula:
the converter's own sum in `GpuProgramDelivery.cs` is gone.

## 1. What Core counts since then

`capacity` is the number of particles of the system, `rows` the rows of values of a ribbon's material.

| What | Bytes | Who has it |
|---|---|---|
| **Rules of a ribbon**: history, state of a slot, counters, output rows, ranks, registers of a custom rule | what `gpu_work::topologySizes(topologyInput(...))` and `customTopologyRegisters` tell the engines to allocate, so no number is repeated | every ribbon; trails, chains and Interpolate have no special case any more |
| **Render Graph of a ribbon** | `pointCapacity * (registers + stride) * 4` | a ribbon whose material has a graph |
| **Constraints** | `capacity * (linkWords * 4 + scratch * 16) + 16`, and 32 for each shape | a system with Constraints |
| **Events that a Point Set reads** | `slots * 64`, once for a system, with the largest `slots` of its sets | a system with Event Points |

Point Sets with their read-backs, World Fields that the CPU reads, fields that particles write and the segments of a ribbon were counted before.

## 2. How far this is proved

- The 17 samples with GPU memory, in three engines: 15 give the number of the converter's old sum. FieldFluidCarry has 512 bytes more, as Core gave before this change too. GpuFireworks has 32 bytes less: the
  old sum counted the draw arguments of its trail apart.
- Two of them were counted too low by Core alone before: GpuFireworks (7.1 MiB, now 15.4) and GpuCollideDebris (0.50, now 0.63; the difference is its events: 1,024 particles * 2 * 64).
- The samples do not prove the neighbour rules, the custom rules and the Constraints. `countedParts` in `Core/tests/Gpu/GpuFrameTests.cpp` has a payload for each of them, for a chain, a Render Graph and events, with the bytes
  calculated by hand.
- The exported packages of all samples are the same, byte for byte.

An effect near the limit can be refused now that was not before, by what the converter did not count either: the solver of the Constraints (80 bytes a particle, so 80 MiB for 1,048,576), its shapes, and the copy of a ribbon's values for a material.

## 3. Counted by nobody

The copies of particles drawn between two fixed steps, sorting, the instances of renderers, the grids of metaballs, and the copies for further cameras. They depend on the engine,
the settings and the number of cameras, not only on the effect. The 512 MiB are therefore the memory of the simulation, not all of it.

The registers and output rows of a renderer's Render Graph count since 2027-01-01 (#647), for each renderer of a GPU system. CPU particles that are drawn on the card
have such buffers too, which grow as they play and may be one batch of several effects. They are not in the sum; one draw may need no more than one effect may hold, and the
refusal is the same text of Core. No engine is asked for that refusal: the question would need a huge draw. Core's tests cover it: the pass is not added when the
registers need too much (`GpuWorkTests.cpp`), and the text (`InteropFluidTests.cpp`).

## 4. The message about Interpolate

Core's refusal has the scope and its bytes. The converter adds the Interpolate node that makes the most points of the scope (`GpuProgramDeliveryService.LargestInterpolate`), without bytes of its own.
