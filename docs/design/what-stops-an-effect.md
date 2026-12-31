# What still stops an effect (#581)

The rule of 2026-12-26: **a value never stops an effect in a game.** Core goes on with 0 or the nearest allowed value and tells it once for each node
([one-vm-source.md](one-vm-source.md), decision B). This page lists every reason for which Core still ends an effect, found by reading Core at batch 18.
It is a list for a decision. Rows 1 and 2 were repaired with it; nothing else in Core was changed.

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
| 3 | `NonFinite` | `refresh` of a Point Set in `LbCpuParticlePointSets.cpp`: a **Procedural Model** or a colour rule that changes over time and gets a place that is not a number | a curve or a scale that leaves the range of a float | in theory | no | **warn and go on** with the points of the step before |
| 4 | `NonFinite`, `InvalidArgument` | the topologies and constraints of the Particle Points, `buildPointSetTopologies` and `ConstraintSolver` | places further away than about 1e19 m | in theory: what a particle keeps is always a number | no | **warn and go on** with the lines of the step before |
| 5 | `InsufficientWork` | every `std::bad_alloc` in a step (`LbSpawnableHostAdvance.cpp` 543, `LbCpuParticle*.cpp`, `LbCpuParticleConstra*.cpp`) | the computer has no memory left | yes, but then the game is in trouble too | no | **end the effect**: half a step cannot be taken back |
| 6 | `CounterOverflow` | `LbLogicalNodes.cpp` 453 and the particle's gate: **Signal to Number** as a counter | 2^53 Signals without a reset: 4.8 million years at 60 a second | no | no | **stay at the largest number**; simplest together with 1 and 2 |
| 7 | `CounterOverflow`, `InsufficientWork` | `LbPhasePrimitives.cpp` 18, 53, 119; `LbSpawnableHostExecution.cpp` 297, 610 | 2^64 phases, resets, instances or delays in one effect | no | no | leave as it is |
| 8 | `NonFinite` | `LbCpuParticleNodes.cpp` 94, 348, 369 (neighbours and the order of a ribbon) | a kept place that is not a number | no: what leaves a stage is a number (`value_rules::leaving`) | no | leave as it is: a guard. Lines 146 and 272 belong to a node, whose errors give 0 already |
| 9 | `NonFinite` | `LbLogicalNodes.cpp` 144, `LbTemporalNodes.h`, `LbVariableNodes.h` | a wrong value at a logic node | no: `callLogical` gives it 0 | no | leave as it is: a guard |
| 10 | `UnknownCustomNode` | a node pack that this game does not have | the effect does not start | yes | no | **end the effect**, as today |
| 11 | `InvalidBinary`, `UnsupportedBinary`, `InvalidValueType`, `InvalidHandle`, `NodeNotFound`, and the `InvalidArgument` of a wrong width, a missing buffer or an unknown configuration | everywhere | a damaged package, one of another version, or an error in Core or an engine's plugin | no | the tests of damaged packages | **end the effect** |

## What remains to decide

- 1 and 2 were real holes in the rule: one typed 0 stopped the whole effect. `sampleLoop` (`LbLogicalNodes.cpp`) now lets the clock stand still until it is
  reset with a length that can be counted, and tells the note `Loop`. GPU particles cannot hold a Loop Clock.
- 3 and 4 have no known effect that reaches them. A guard that keeps the points of the step before is cheap, because the old set is still there.
- 5, 10 and 11 are the reasons for which ending is right: there is nothing to go on with.
