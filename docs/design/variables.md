# Variables (#359)

An **attribute** passes a value on: Spawn, Update, the renderer and the material can read it. A **variable** remembers a
value: only the graph it is placed in can read and set it. So the name of a variable says nothing to the rest of the
particle, and a group can have a variable of the same name.

| Node | Pins | What it is |
| --- | --- | --- |
| Variable | none | name, type and initial value |
| Read Variable | Value | the value of a variable of this graph |
| Set Variable | Set (Signal), Value, Then | a new value when the signal arrives |

Usable in the Update stage of CPU particles (one value per particle), and in the Effect Graph, a Spawnable Group and an
Emission graph (one value per running effect or instance). The Update kernel of a GPU particle has the same three cards (one
value per particle); its Set Variable has a condition where the others have a Signal.

## Contract

- Types: Float, Vector 2 to 4, Color, Bool. Read and Set take the type of the variable they name.
- **Read Variable gives the value from the start of the step.** A Set changes what the next step reads, so every Read of a step
  agrees, in whatever order the signals run; `a = b` and `b = a` swap. Of two Sets in one step the later one counts.
- In a GPU kernel a Set without a wire on its condition sets in every step. Two Sets of one variable in a kernel are refused:
  a kernel has no order, so no Set would be the later one.
- Spawn has no variables: it runs once, so there is no later step to remember for.
- Before the first Set the value is the initial value. It is a constant; for a value that Spawn computes, use an attribute.
- Names are unique in one graph. Reading or setting a variable of another graph (the other stage, the graph of a group or
  the graph around it) is an error that says to use an attribute. The error points at the card.
- In a particle a variable takes 4 bytes per particle for each number (a Bool is one number), and only when something sets it and
  something reads it. The Variable card says how much.
- The game cannot see a variable.
- **A right click turns a variable into a custom attribute and back** (Update of CPU and GPU particles), in one undo step. The cards
  keep their wires, and a constant that Spawn writes is the initial value. On the GPU a Set becomes a write; its condition becomes a
  Select between the new value and the one so far. An attribute becomes a variable only when nothing outside the graph uses it, no
  pin of a stage card, no other stage, renderer, material or Particle Field; else a message names the first user.

## Implementation

- `Editor/Models/Graph/VariableSchema.cs`: names, types, the pins for a type, and `Require`, the check of a compile. Read and
  Set keep the type beside the name, since a node's pins depend on its own parameters only (as Render Particle Custom does).
  A project whose Variable card is gone still opens; the compile names the card.
- `Editor/ViewModels/Graph/GraphWorkspaceViewModel.Variables.cs`: a new name or type of a Variable card goes to its Read and Set
  cards in the same undo step, and the wires a new type does not fit go.
- `Converter/Cpu/CpuParticleCompilation.Variables.cs`: before groups are opened into the stage, `ScopeVariables` gives each
  variable its card's id as its name. `AssignVariableSlots` then places the variables in custom channels after the user's,
  the Location's, the goals' and the render attributes', and before the Constraint Solver's. The cards become
  `CpuParticleCustomRead` and `CpuParticleCustomWrite`; initial values other than 0 are written first in Spawn. The package has
  no new field. A variable that nothing sets is a constant.
- `Converter/Cpu/VariableLowering.cs`: outside particle stages a Variable becomes one logical node that holds the value for a
  step, and each Set one that changes the next value (`Core/Source/Vm/LbVariableNodes.h`, type ids `...0133` and `...0134`).
  Both carry a Vector 4. The Set's configuration is the number of the value's node; loading a program checks it.
- `Converter/Gpu/GpuVariables.cs`: the operators `Variable`, `ReadVariable` and `SetVariable` of a kernel, their checks, and the
  lowering, the first of all: a variable that is set and read becomes a hidden attribute (`__variable0`, ...), a Set writes
  `condition ? value : the value so far`, and the flow's Spawn kernel writes an initial value other than 0. The engines get
  ordinary attributes and need nothing new. In kernel text: `variable "hits" = 0.0;`, `read("hits")` and
  `set "hits" = read("hits") + 1.0 when landed;` (without `when`: every step).
- `Editor/Services/Gpu/GpuVariableEdits.cs`: name and type go to the Read and Set cards of the kernel in one undo step.
- `Editor/Models/Graph/ParticleAttributeConversion.cs`, `Editor/Services/Gpu/GpuAttributeConversion.cs` and
  `Editor/Services/Assets/ParticleAttributeReaders.cs`: the conversion, and what reads an attribute outside the stages.
- `Converter/Gpu.Tests/VariableTests.cs`: the same cases as on the CPU, run on the lowered kernels.
- `Tests/VariableTests.cs`: authoring, errors, memory, and every type before and after a Set over the C ABI. The fixture
  `CpuCompare-variables` compares the batch with the interpreter bit for bit.
- The engine checks of the GPU standard modules (`Libera.Runtime.GpuModules`, `LiberaGpuModulesVerification`, `gpu_modules_smoke`)
  read a variable of the Effect Graph, of a CPU particle and of a GPU particle before and after its Set, with an initial value other
  than 0 (`Editor/Services/Samples/ParticleSamples.GpuModulesVariables.cs`).
