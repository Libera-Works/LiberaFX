# Value logic: And, Or, Xor, Not (#359)

A Bool is a value that stays, like a number; a Signal is an event of one update. The two stay separate types. Signals have
**Signal AND** and **Signal OR** ([logical-signals.md](../logical-signals.md)); Bools have the four nodes of this page.
**Compare** gives both: Condition (Bool) and Event (Signal).

## Contract

| Node | Inputs | True when |
| --- | --- | --- |
| And | A, B, … up to 16 ("+") | every connected input is True |
| Or | A, B, … up to 16 ("+") | at least one connected input is True |
| Xor | A, B, … up to 16 ("+") | an odd number of connected inputs are True |
| Not | A | the input is False |

- An input without a wire does not count, so a pin added with "+" and not wired yet changes nothing. And with no wire at
  all is True, Or and Xor are False. Not without a wire is True.
- Inputs are Bool only. A number is made a Bool by Compare; a Bool is made a number by Bool to Float.
- Usable in Effect Graphs, Spawnable Groups, CPU particle stages, GPU kernels, and the CPU and GPU Render Graphs.

## One card on CPU and GPU

`Editor/Assets/Nodes/And.json` (and the other three) holds the name, the search words, the pins and the description. The
operators of a GPU kernel (`Converter/Gpu.Nodes/operators.json`) have the same ids, and
`Editor/Services/Gpu/GpuNodeCards.cs` gives their cards what the node files say. `growsTo` in operators.json gives an operator
the "+" button and says up to how many inputs. `Tests/ValueLogicTests.cs` compares both cards, and both node lists: an
operator with the function of a CPU node must have its name, or be written there as a known difference.

## Implementation

There is no new VM operation, GPU instruction, shader or package field.

- **CPU, and both Render Graphs**: `Converter/Cpu/ValueLogicLowering.cs`, called first in `GraphPolymorphism.LowerWithOutputs`.
  A Bool is the number 0 or 1 at run time, so And = Min, Or = Max, Not = 1 − a, Xor = |a − b|: one node per input after the
  first. A Bool to Float before each input and the internal node `LogicRuntimeBool` after the last keep the lowered graph
  well typed (it is checked again); both only pass the number on. `LogicRuntimeBool` keeps the authored node's id.
- **GPU kernels**: `Converter/Gpu/GpuLogicLowering.cs`, a late lowering handler. Their Bools are a type of their own, which Min
  and Max do not take, so the nodes become Selects: And = select(a, b, false), Or = select(a, true, b),
  Not = select(a, false, true), Xor = select(a, not b, b).
- The test runs every combination of unwired, False and True for two to four inputs through Core and through the lowered
  kernel, and compares both with the truth table.
