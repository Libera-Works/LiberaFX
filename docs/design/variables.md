# Variables (#359)

An **attribute** passes a value on: Spawn, Update, the renderer and the material can read it. A **variable** remembers a
value: only the graph it is placed in can read and set it. So the name of a variable says nothing to the rest of the
particle, and a group can have a variable of the same name.

| Node | Pins | What it is |
| --- | --- | --- |
| Variable | none | name, type and initial value |
| Read Variable | Value | the value of a variable of this graph |
| Set Variable | Set (Signal), Value, Then | a new value when the signal arrives |

Now usable in the Update stage of CPU particles, one value per particle.

## Contract

- Types: Float, Vector 2 to 4, Color, Bool. Read and Set take the type of the variable they name.
- A new particle has the initial value. It is a constant; for a value that Spawn computes, use an attribute.
- Names are unique in one graph. Reading or setting a variable of another graph (the other stage, the graph of a group or
  the graph around it) is an error that says to use an attribute. The error points at the card.
- A variable takes 4 bytes per particle for each number (a Bool is one number), and only when something sets it and
  something reads it. The Variable card says how much.
- The game cannot see a variable.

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
- `Tests/VariableTests.cs`: authoring, errors, memory, and every type before and after a Set over the C ABI. The fixture
  `CpuCompare-variables` compares the batch with the interpreter bit for bit.
