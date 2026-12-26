# Value logic: And, Or, Xor, Not, Select, Branch (#359, #361)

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
- Inputs are Bool only. A number is made a Bool by Compare; a Bool is made a number by Bool to Scalar.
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
  first. A Bool to Scalar before each input and the internal node `LogicRuntimeBool` after the last keep the lowered graph
  well typed (it is checked again); both only pass the number on. `LogicRuntimeBool` keeps the authored node's id.
- **GPU kernels**: `Converter/Gpu/GpuLogicLowering.cs`, a late lowering handler. Their Bools are a type of their own, which Min
  and Max do not take, so the nodes become Selects: And = select(a, b, false), Or = select(a, true, b),
  Not = select(a, false, true), Xor = select(a, not b, b).
- The test runs every combination of unwired, False and True for two to four inputs through Core and through the lowered
  kernel, and compares both with the truth table.

# Select

One node for "if" and "switch": **Select** gives one of its inputs. The search finds it by select, if and switch.

## Contract

- **Choose** takes a number or a Bool. A number is rounded down and names the pin: 0 is the first input, 1.9 is input 1.
  With a Bool the first two inputs are named False and True (False = 0, True = 1). Without a wire, the number on the card.
- 2 to 16 inputs ("+"). An input without a wire is the number on its pin (Bool: False, Matrix: the identity).
- Types: Float, Vector 2 to 4, Color, Bool, Matrix, and in the stages of CPU particles Point Set (below). The first wire on an input decides the type of all inputs and of the
  output; without one, what the output is wired to; without both, Float. When the last wire goes, the type goes back. The
  editor refuses another type while the wire is dragged. GPU kernels have no Matrix type, so no Matrix there.
- **Out of range**: Stop at the last input (below 0: at the first), or Wrap.
- A wrong value behind an input that is not chosen is ignored, for example a division by zero. Behind the chosen input the author is
  told, with the node that divided (#581).

The result is the one of computing the chosen input only. The time is not: the CPU also computes the other inputs, since
particles run in blocks whose members may choose differently, and nodes with a state behind an input keep running.

## Implementation

- `Editor/Models/Graph/SelectSchema.cs` holds the type rule, for the editor's wires and `GraphPolymorphism`.
- **CPU and both Render Graphs**: `Converter/Cpu/SelectLowering.cs`. N inputs become N − 1 internal nodes
  `LogicRuntimeSelect<type>`: number < limit ? below : reached. The table operations `SelectF1` to `SelectF4` and
  `SelectM33` to `SelectM44` do that; a Render Graph on the GPU uses its LessThan and Select. Wrap is number − floor of
  number / N times N, before the first one.
- **GPU kernels**: the operator `Choose` (card title Select, `choose(["wrap",] number, a, b, …)` in kernel text) becomes
  the same chain in `Converter/Gpu/GpuLogicLowering.cs`.
- **Inputs that are not chosen**: the converter marks the instructions only a Select reads (`VfxProgram.ForSelect`), with
  bit 0 of the instruction's flags ([bytecode.md](bytecode.md)). Such an instruction gives the
  same value as any other (`LbValueRules.h`), but tells nothing. The interpreter remembers which words hold a value with something wrong
  behind it (`WrongSources`), and the first unmarked Select that chooses one tells the node. The batch only sees that something was wrong. It has the
  interpreter run the block at the 1st, 2nd, 4th, 8th ... such block, since a graph may divide by 0 for every particle where no Select
  looks. The first operations of a chain, and a Select in a Select, are marked themselves. An instruction that
  something else reads too, an output, a node a debugger watches and a node with a state are never marked.
- **Point Sets**: the card **Point Set** (`PointSet`) names a set and gives it as a value of the type PointSet, to a
  Select or to the Point Set input of Point Set Sample, Point Set Info, Sample Curve and Follow Curve. Without a wire those
  read the name on their card. `Converter/Cpu/PointSetChoices.cs` turns a card into the set's index in the scope's table,
  so the Select chooses between numbers and the runtime nodes take the number as an input: no new operation. Every set a
  wire can bring is packed. The rules of a single set stay: an index wraps by the chosen set's own count, a missing
  attribute reads zeros, and a stored Location stays on the set it was picked from. The converter refuses, with the name
  of the card or of the set, a Select of Point Sets with an unwired input, and a curve pick that can get a set that is not a curve.
  A GPU kernel has no such wire: pick a Location on each set and choose between the Locations with a Select.
- `Tests/SelectNodeTests.cs` compares numbers in and out of range, both settings and every type on the CPU, and the same
  numbers in a lowered kernel, with the rule above.

# Branch (#361)

**Branch** sends a Signal to True or to False by a Bool. It took the place of Quality Branch in the lists; the search
finds it by "Quality Branch" too.

## Contract

- Every Signal goes one way, with the values it carries, also when several arrive in one step.
- The condition is the one at the moment the Signal arrives. A value that a Signal of the same step changed counts, also the
  one the Signal carries. A Signal that the game sends comes between two steps and reads what the last step worked out, as
  everything does that it starts. Without a wire, the checkbox on the card.
- Usable wherever Signals are: Effect Graphs, Spawnable Groups, Graph Groups, Emission and the stages of CPU particles.

## Implementation

`Converter/Cpu/BranchLowering.cs` makes one Signal node for each way that has a wire, and one condition node. Each way gets
a **branch guard**, the record that keeps nodes behind an Enum Select closed: Core looks at the guard when a Signal
arrives and drops the Signal when the condition has the other value. The condition node is an EnumValue instruction with
the number 0 or 1. So Core, the package format and the batches of CPU particles have nothing new. Behind an Enum Select
the guard has the one of the case as its parent, and both must be open. Without a wire on the condition there is no guard:
the way that is not taken gets no Signal at all.

Two ways that look simpler are different, and `Tests/BranchTests.cs` keeps the proof:

- **Compare or Not with Signal AND** passes one Signal in a step and swallows the others, because Signal AND sends at most once
  in an update.
- **Quality Branch as a Branch with Quality Tier** is not the same node: its output Last comparison is a number that stays 0
  until the first Signal and then keeps the result of the last one, and a quality that the host calls unknown stops the
  effect with an error, where Quality Tier says High. So old cards stay Quality Branch and play as before; only the lists leave it out
  (`GraphConversionRegistry.IsNeverListed`).

For the order, the count and the values of the Signals, the test compares Branch with Quality Branch, which is one operation
of Core.
