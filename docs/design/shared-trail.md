# The trail of a whole effect (#654, and item 9 of #347)

The past points of moving things are kept in one place. Several effects can add to them, and the trail is drawn to its end when the thing that made it is gone. This replaces the plan in [world-layers.md](world-layers.md) 6.3, which wanted a new buffer in the world.

## 1. What was there

- A World Field with **Remember what comes in** collects the particles of every effect with a matching tag, and a World Topology Source can name it. So a Trail through the particles of other effects could be made before this work, and it went on when their effect was gone. Nothing said so, and the line was white.
- A Trail of an effect's own particles shrank when one of them died. But the effect, or the group, ended with its last particle, and the last trail was cut.

## 2. Who has the points

**An effect that stays, the keeper.** The game or the level places it once. Its World Field finds the points; the history of its Trail is where every CPU ribbon has it. There is no buffer of the world with a life of its own: it would need an owner, a limit, and rules for a seek, a pause and a level change, and an effect has all of them.

- *How long:* **Length (seconds)** and **Points per trail** of the Trail, as for every Trail.
- *The effect of the particle ends:* the particle is not collected any more, and the Trail treats it as dead. The tail runs out.
- *The keeper ends:* its trails end with it. They belong to particles that go on, so they would not become shorter.
- *Cost without it:* none. A Field that does not remember stores nothing more, and a package without a Trail is the same file as before.
- *Engines:* all of it is in Core (`world_field::remember`, `CpuParticleWorld::readField`). No plugin has code for it.

## 3. What the line knows of its particle

Its place and its colour now (#654), with 8 bits a channel from 0 to 1, as every collected particle carries it. Not its size: that would be stored for each tagged particle in each frame, also when nobody draws a line. The width comes from the ribbon's card.

## 4. The end of an effect or a group with a Trail

The instance is drawn on for the length of its longest Trail. Everything else of its end comes as without a Trail: On Destroy, **Destroy (natural)** and what it starts, the message to the game, and the end of its owner.

- The package has one number for each scope that has a Trail of its own CPU particles (`trailSeconds`, `rootTrailSeconds`), written by the converter.
- Core holds back only the event at which an engine takes the instance away. The engines need no code.
- The effect itself sends On Destroy, and is *finished* when the trails of its root and its groups are gone. **Finish** with a time and **Stop** do not wait.
- A trail never costs a spawn: a group at its limit lets go of its oldest trails first.
- Everything else that the instance draws without a lifetime, such as a Direct Draw, stays as long as the trail.

## 5. Not done

- Points that are no particles (a socket, a model): one particle that stays at the place does this today.
- A Ribbon Point History at the end of its effect. Its point is there as long as the effect, so it would have to stop first.
- A distance or a number of frames between two stored points for the keeper: **Point spacing** of the Trail does the first.
- The size of the particle, and colours brighter than 1.
- Trails of GPU particles at the end of their group.
