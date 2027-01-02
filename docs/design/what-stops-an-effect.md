# What still stops an effect (#581)

The rule of 2026-12-26: **a value never stops an effect in a game.** Core goes on with 0 or the nearest allowed value and tells it once for each node
([one-vm-source.md](one-vm-source.md), decision B). This page lists every reason for which Core still ends an effect, found by reading Core at batch 18.
It is a list for a decision. Rows 1 and 2 were repaired with it, and rows 3, 4 and 6 on 2027-01-01.

## How an effect stops

`SpawnableHost::advanceStepImpl` keeps the first result of a step that is neither `Ok` nor `QueueRejected` in `Impl::failure`. Every later advance
returns the same result, so the effect stands still until it is started again. `recordOperationResult` and the end of a Signal between two advances do the
same. A call that is refused before the step begins (a time that is not a number, `Busy`, a finished effect) changes nothing and is not in the table.

What does **not** stop an effect any more:

| Reason | What happens |
| --- | --- |
| `NonFinite`, `DivideByZero`, `ArithmeticOverflow` and `InvalidArgument` of an operation, a curve or a parameter node | the operation once more by `value_rules`, or 0; told once |
| `InstructionBudgetExceeded` in `LbVfxInstanceSignals.cpp`: Signals that start each other without end | the rest of this step's Signals is dropped; told once |
| The same in `LbSpawnableHostScheduling.cpp` (316, 374, 655): groups that start each other without end | after 65,536 rounds new starts are dropped; told once. The result itself needs a second time 65,536 rounds, with nothing started: only an error in Core. Line 341 (one finish inside another, three deep) cannot happen either |
| `QueueRejected`: the game has not read its events | the step waits; the game reads and advances again |
| More instances or particles than the limits or the memory budget allow | the new ones are left out and counted |

## The table

"Tried" says whether the case was played, or only found in the code. "Reachable" means: by an author or a game, with an undamaged package.

| # | Reason | Where | When | Reachable | Tried | Recommendation |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `InvalidArgument` | `LoopClock::reset`, `LbPhasePrimitives.cpp` | **Loop Clock** whose **Interval** is 0 (typed or wired) and whose count is not limited, when it starts or is reset | **yes, easily** | yes: it stopped in the first step, in the Effect Graph and in the Update of a particle | **repaired: warns and goes on**. The clock stands still: time 0, index 0, no boundary |
| 2 | `CounterOverflow` | `LoopClock::advance`, `LbPhasePrimitives.cpp` 81; `LbLogicalNodes.cpp` 225 | the same clock with an Interval so small that more than 2^53 loops have passed: 1e-20 after one step | yes, by a wired value that comes close to 0 | yes: it stopped one step after the start. 1e-12 plays | **repaired: warns and goes on**, the same as Interval 0 from that step on |
| 3 | `NonFinite`, `InvalidArgument` | `refresh` of a Point Set in `LbCpuParticlePointSets.cpp`: a **Procedural Model** that changes over time or follows a spline, and gets a place that is not a number. (The colour rule cannot: it gives 0 or the own colour of the point) | a spline of the game at the end of the numbers (1e38), an effect older than 1e9 seconds | only by wrong places from the game | yes, with a Sweep along such a spline | **repaired: warns and goes on** with the points of the step before |
| 4 | `NonFinite`, `InvalidArgument` | the Particle Points, `buildPointSetTopology`, `ConstrainedPoints` and `ConstraintSolver` | places or speeds that a float cannot hold | in theory: what a stage leaves is always a number. A Constraint could store a speed that was none | yes, in the tests of Core | **repaired: warns and goes on** with the points and lines of the step before. A point that a Constraint would move out of the numbers stays where it is |
| 5 | `InsufficientWork` | every `std::bad_alloc` in a step (`LbSpawnableHostAdvance.cpp` 543, `LbCpuParticle*.cpp`, `LbCpuParticleConstra*.cpp`) | the computer has no memory left | yes, but then the game is in trouble too | no | **end the effect**: half a step cannot be taken back |
| 6 | `CounterOverflow` | `LbLogicalNodes.cpp` 453 and the particle's gate: **Signal to Number** as a counter | 2^53 Signals without a reset: 4.8 million years at 60 a second | no | yes, in the tests of Core | **repaired: stays at the largest number**, without a word |
| 7 | `CounterOverflow`, `InsufficientWork` | `LbPhasePrimitives.cpp` 18, 53, 119; `LbSpawnableHostExecution.cpp` 297, 610 | 2^64 phases, resets, instances or delays in one effect | no | no | leave as it is |
| 8 | `NonFinite` | `LbCpuParticleNodes.cpp` 94, 348, 369 (neighbours and the order of a ribbon) | a kept place that is not a number | no: what leaves a stage is a number (`value_rules::leaving`) | no | leave as it is: a guard. Lines 146 and 272 belong to a node, whose errors give 0 already |
| 9 | `NonFinite` | `LbLogicalNodes.cpp` 144, `LbTemporalNodes.h`, `LbVariableNodes.h` | a wrong value at a logic node | no: `callLogical` gives it 0 | no | leave as it is: a guard |
| 10 | `UnknownCustomNode` | a node pack that this game does not have | the effect does not start | yes | no | **end the effect**, as today |
| 11 | `InvalidBinary`, `UnsupportedBinary`, `InvalidValueType`, `InvalidHandle`, `NodeNotFound`, and the `InvalidArgument` of a wrong width, a missing buffer or an unknown configuration | everywhere | a damaged package, one of another version, or an error in Core or an engine's plugin | no | the tests of damaged packages | **end the effect** |

## What remains to decide

- 1 and 2 were real holes in the rule: one typed 0 stopped the whole effect. `sampleLoop` (`LbLogicalNodes.cpp`) now lets the clock stand still until it is
  reset with a length that can be counted, and tells the note `Loop`. GPU particles cannot hold a Loop Clock.
- 3 and 4: `PointSetLibrary::playsOn` keeps the set of the step before and tells it once in the game's log (`Points`). It does nothing while the
  effect is loaded: the converter still refuses a model that cannot be made at time 0.
- 5, 10 and 11 are the reasons for which ending is right: there is nothing to go on with.

## What an engine does not have

A Point Set of **bones and sockets**, of a **shared name**, of a **mesh** or of a **soft library** is empty when the game has none. The effect
plays, and the log says why, once. A **texture** that Point Attributes read gives 0, and the points stay.

Meshes and textures (#581): a plugin gives what it finds and leaves out the rest. Core does the rest of the work in one place
(`LbCpuParticleHostPointSets.cpp`): `pointSetMeshIdentities` and `pointSetTextureIdentities` list what is still missing, `nextPointSetMessage`
names the Point Set and the asset, and `takePointSetAssetsTurn` says twice a second that the plugin may try again. So it does not matter how the asset
comes: by a binding, by a component that is added, or by a level that is loaded. A mesh that the engine cannot read, or whose skin Core refuses, counts
as missing. `Tests/Engines/missing_points.py` asks all three engines.

What a renderer draws is different: without the mesh or the material of a Model Renderer the effect does not start (`Tests/Engines/missing_assets.py`).
