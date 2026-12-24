# Custom attributes of CPU particles (#359)

A CPU particle has a list of **Custom Attributes**, as a GPU particle has: each has a name and a type (Float, Vector 2 to 4,
Color, Bool). Everything that reads or writes one chooses it by its name. An attribute passes a value on; a value that only one
stage needs is a [variable](variables.md).

| Where | How |
| --- | --- |
| Particle Stage Input, Read Particle By ID | an output pin of its type for each attribute |
| Particle Stage Output | an input pin for each; a wire writes it in every step |
| Particle Custom Attribute | reads the one chosen on the card |
| Set Particle Custom Attribute | writes the one chosen on the card when its Signal comes |
| Render Particle Custom | reads one in a Render Graph; a Bool is 1 or 0 there. On a Ribbon card see [ribbon-materials.md](ribbon-materials.md), section 4 |
| Particle values → Material | links one to a material parameter; without a link a parameter takes the attribute of its name and width |
| Particle Field, Gather Attribute | the mean of one; a Vector 4 or Color gives its first three values |

## Contract

- An attribute is 0 until something writes it. The list says so beside one that nothing writes.
- Each number of an attribute takes 4 bytes for each particle, a Bool one number. Every attribute in the list is stored, also one
  that nothing writes. (A GPU particle leaves such a one out.)
- The list is edited in the Inspector of the particle or of a stage card. A new name or type goes to every card, pin and link in one
  undo step. Wires that a new type does not fit go. What names a removed attribute stays and is an error when compiling.
- A material value that the particle writes itself (Set Material Param) goes before an attribute of the same name.
- Automatic links by name work on Sprite and Model cards. A Ribbon card needs a link; Metaball and Decal cards have none.
- Projects of older previews have numbers (Custom 0, a slot, `customCount`). They are refused with an error that points at the card
  and says to choose the attribute by its name. There is no conversion.

## Implementation

- `Editor/Models/Graph/ParticleAttributeSchema.cs`: the list (parameter `attributes`, JSON, on the particle card), the pins
  (`attribute:<name>`) and `Synchronize`, the one edit that keeps the cards right. Stage cards hold a copy of the list and the
  cards that name one attribute hold its type, because a node's pins depend on its own parameters only.
- `Converter/Cpu/ParticleAttributeLowering.cs`: after the variables and before everything else, names become the numbered Float
  channels that the CPU format has always had: an attribute's place is the sum of the widths before it. The internal nodes
  `CpuParticleCustomRead` and `CpuParticleCustomWrite` read and write one channel. The package and the engines are unchanged.
  The channels of goals, render attributes, variables and constraints follow the list.
- `Converter/Cpu/ParticleChannels.cs`: a value taken apart into channels and put together again, shared with variables.
- `Editor/Views/Graph/ParticleAttributesView.cs`: the list in the Inspector.
- `Tests/ParticleAttributeTests.cs` (`--particle-attributes`): every type, written by pin and by card, read by pin, card and ID over
  the C ABI, and 0 before the first write; the Render Graph; errors; the list with undo.
