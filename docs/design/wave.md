# Wave (#207)

A value that swings over time: a bundled, locked Graph Group (user, 2026-12-23), not a node of its own. An author can open it and copy it to the project
library. For use see [Scalar math nodes](../site/scalar-math-nodes.md#wave); for groups in every place [graph-group-inputs.md](graph-group-inputs.md).

`value = shape(fraction(time × frequency + phase)) × amplitude + offset`

| Shape | p = fraction(…), 0 to 1 | At p = 0 |
| --- | --- | --- |
| Sine | sin(2π p) | 0, rising |
| Triangle | 1 − 4 · abs(fraction(turns + 1/4) − 1/2) | 0, rising |
| Square | p < 1/2 ? 1 : −1 | 1 |
| Saw | 2p − 1 | −1, rising |

- Every shape goes from −1 to 1. Frequency is waves per second; phase is in turns.
- Fraction is x − floor(x), so a negative frequency runs the wave backwards. At a jump the new half counts.
- The fraction is taken before the sine, so the shape loses nothing in a long effect; the phase is as exact as time × frequency is in a Float.
- No state: when the frequency changes, the phase of the whole time changes with it, and the wave jumps. For a smooth change the author adds up
  frequency × delta time and wires that to Time, with Frequency 1.
- The pin **Time** has the card Time as its default, the time of the effect in every place. A wave over a particle's life takes Particle Age by a wire.
- **Shape** is a setting without a pin (**recommendation, not confirmed**), so only the nodes of the chosen shape are in the finished effect.
- The sine follows the project (fast: about 1e-6 off, #361): the angle is always between 0 and 2π, and it is the same on every CPU.

There is no operation, GPU instruction, shader or package field for it. The one definition is the module `Editor/Assets/Modules/2900000000004000800000000000002a.lfxgroup`.
`Tests/WaveGroupTests.cs` (`--wave`) compares a CPU particle and a GPU kernel with the table.
