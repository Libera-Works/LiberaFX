# Line Velocity Field (#350)

A small Field node that answers one question: **how fast is the nearest place on a moving line?** It follows the rule of [field-kinds.md](field-kinds.md) §1.5 (small nodes, combined): Derived Field gets no new switch, and nearness comes from a Derived Field of the same topology through Composite Field, **Multiply**.

**Node.** `WorldFieldLineVelocity` (World Field and Local Field graph): Field name, Topology (◆), Radius, Strength. Velocity is that of the nearest place within Radius, mixed between the two points of its segment, and not weighted. Force = Velocity × Strength, as for the Simulation, Fluid and Particle Fields. Influence, Distance, Direction, Along and Tangent are those of a Derived Field from the topology.

**How it lowers.** Like a Derived Field from a topology: a hidden Topology Points set with an internal tag, read by a self-only ribbon row. The row's `selfOnly` byte is 2 (a Derived Field's is 1), and the set's source byte has the flag 0x40. A Derived Field of the same topology shares the set, so the Trails are built once. An effect without the node exports the same bytes as before.

**Where a point's velocity comes from** (`Core/Source/Topology/LbLineVelocity.*`).

- It is measured: (place now − place one step before) ÷ the step, by point id, in the effect's space. So heads that are moved by their Position have a velocity too, and a movement of the whole effect does not count.
- A **Trail** keeps the velocity its head had when it laid the point (the topology's per-point values, #341). The other rules give the points' velocity now. Subdivisions and Max Length mix the velocities of the two points around them.
- A point without an earlier place takes its CPU particle's Velocity, else 0.
- **A jump is not a movement.** A step more than 4 times faster than the one before it keeps the velocity from before; the next step is compared with the jump, so it counts again. A head that starts from rest is therefore one step late. A head that jumps in two steps running is not told apart from a fast one. A step of length 0 keeps the velocity and takes the new place. Time going back starts again.

**GPU.** The segments' velocities follow the Field's segments in the packed words (word 23, flag 8), and `WorldField.lsl` mixes them as the CPU does. GPU particles can read the Field. Lines **made by** GPU particles are refused by the converter: their points come back without a velocity. The message says to use a CPU particle system for the heads.

**Cost**, only for a topology that such a Field reads: 56 bytes a source point (two steps), 16 bytes a line point, 24 bytes a captured point, and 32 bytes a segment in the GPU words; the time is one pass over the points. For other lines nothing is measured, stored for a point or packed; an effect with two Trails that a Derived Field reads allocates as often as before this node, and holds 48 bytes more (an empty pointer and empty lists). `liberafx_line_velocity_cost_tests` counts an effect with such a Field and without.

**Fading** has no setting. Across the line: Multiply with a Derived Field. In time: the Trail's length in seconds and its point count, and the reader's own Drag. Along each line: not possible yet, because Along counts over all lines of the topology together.

**Possible follow-ups:** lines made by GPU particles; an Along per line.
