# Formation (#138)

Status: agreed (user, 2027-01-01). Nothing is built; it comes after foundation version 2. This replaces the first draft, which compared four editing
screens for things without life that only follow the clock.

**Formation gives each particle its own place by the clock, hands a push on to its neighbours, and brings each particle back
to its place.**

## 1. What is decided (user, 2027-01-01)

- Formation is about particles: how they are placed, how they move, how a force is handed on from one to the next.
- It stands beside Attribute, Topology and Constraint. The motion, the seven parts and the sum of home and displacement stand.
- It is not a stack inside one particle: it is a graph of cards and wires like the one of Topology, because one effect may hold
  several Formations.
- No new editing screen based on a timeline. A later screen of its own would be node based.
- No preview picture inside the editor. Previews stay in the engine.
- The Timeline and the F-Curves that exist are used where they fit. No second ones are built.
- The overview card shows overview pattern 1.

The user also asked whether standing in line by the clock and moving by a force can hold together, since a particle can have
endless life. Section 2 is the answer: yes.

## 2. Home now + displacement

    place of a particle = home now (time, member number) + displacement (state)

- **Home now** is a pure function: arrangement, order, delay, change to another arrangement. Asked twice, it gives the same bits.
- **Displacement** is state, stepped each frame: a push arrives, is handed on, and springs back to 0.
- **Letting go** means that the home is no longer added. The particle keeps its place and speed and is an ordinary particle.

Rotation works the same way (home turn, then a small turn), and scale by a factor that is 1 at rest.

The displacement is an attribute of its own. It is never found by subtracting the home from the position, so it is exactly 0
where nothing pushed.

Measured with a small simulation outside the product (letters that come in one after the other, hit at 0.85 s):

| Question | Result |
| --- | --- |
| No push, 24/30/60/144 Hz | displacement exactly 0; bit-identical to the home |
| The same by adding up a velocity | 8.0 / 4.0 / 2.0 cm off after 3 s at 30 / 60 / 120 Hz |
| Pushed: distance from the home | 9 cm at 1.5 s, 3.7 cm at 2 s, 3 mm at 3 s |
| Pushed: difference from 480 Hz, at most | 0.13 / 0.11 / 0.05 m at 30 / 60 / 120 Hz, of a swing of about 0.6 m |
| Start late at time T with displacement 0 | home exact; the swing that is missing is 0.49 m at T = 1.0 s, 0.09 m at 1.5 s, 1 cm at 2.5 s |
| Fast home, spring on the place itself | lags 0.20 m at 4 m/s with a return time of 0.16 s |
| Fast home, spring on the displacement | lags 0 |

So the arrangement is exact at any step length, and the swing after a push is not: it is as exact as any stepped particle.

- **Riding along** is the default. A lag that is wanted (**Follow: late**) feeds the acceleration of the home into the
  displacement.
- **Speed at letting go** is read from the home at two moments 1 ms apart. The difference over one step was wrong by
  0.16 m/s of 3.8 m/s at 60 Hz.
- A 32-bit clock has steps of 0.24 ms after one hour and 7.8 ms after one day. Effects that run for a day need the time since
  the start of a change, not the time since the start of the effect.

Why pushes are stepped and not a formula of the time since the hit: a formula costs members x hits, cannot go around holes or
come back from an edge, and cannot take a magnet that moves. Steps cost members x links, whatever the number of hits.

## 3. One count in one place

The Arrangement card says how many members there are. Emission then shows "count from Formation" and has no count of its own.
**Particle capacity** stays the upper limit.

- **Life.** Members stay until the effect ends (the setting that exists today), unless the count or Let Go says otherwise.
- **Count goes up.** New members come in as the Come and Go card says, each to its own place.
- **Count goes down.** Members with a number of at least the new count leave as the card says.
- **The others make room.** With 8 to 9 members on a ring of 1 m, a whole number jumps by up to 0.60 m in one frame. A count
  that glides over one second moves them by 1.1 cm a frame. The arrangements therefore take the count as a real number.
- **CPU.** The particle keeps a `Member` number from birth to death.
- **GPU.** Today a slot is the spawn index modulo the capacity. Proposal: with a Formation the slot is the member number, so
  nothing has to be searched. This is a different way to give out slots, and probably the largest change in the GPU stages.

## 4. The graph

One **Formation Graph** an effect, beside the Attribute Graph on the overview. It holds any number of Formations side by side.
Each ends in a **Formation Output** with a name, sign **⬢**. Cards are joined from the dot at the bottom to the dot at the top, as
in the Topology and Attribute Graphs. There is one kind of wire; it carries the members with their homes and their push.

**How the siblings do it today, and what Formation follows**

| | Where the graph lives | Name | Reader picks it |
| --- | --- | --- | --- |
| Attribute Graph | in the effect | ◎ | by name |
| World / Local Topology | in the effect, or in a scope | ◆ | by name |
| a particle's Topology (#469) | in a card of its stage Connect | ◆ | by name |
| **Formation Graph** | in the effect, as the Attribute Graph | ⬢ | by name, in Connect |

A graph inside the Connect card would be nearer to the particle's Topology, but two particles could not share anything.

**The card in Connect** (**+ Add ▸ Formation**) says at which place in the order the Formation acts. It holds

- the **⬢** to stand on, and **Edit Graph**;
- the **links**: a ◆ of a Topology above it, by default the nearest one, as a Constraint takes it. So a Formation knows no
  particle's ◆ and several particles can use it;
- the **inputs** of the Formation. A Signal or value that comes from outside (`Open`, `Hit`) has a name in the graph and
  becomes a pin of the particle, as a Group Input does today. Two particles on one ⬢ can be hit at different times.

A particle takes at most one Formation, because it has one home. A second card is an error that points to Change and Merge.
The clock is that of the scope of the particle that picks the ⬢, so each instance of a Spawnable Group starts from 0.

**The simple case** is one click: **+ Add ▸ Formation** on the particle makes Arrangement → Push → Pass On → Answer → Output, names it
after the particle and picks it. It reads from top to bottom as the stack did.

**Direct Draw: not now.** It has no particles, so nobody would keep the displacement. Particles that stay until the effect ends
give the same picture. Homes without particles would come with the exit "homes as a ◎" (section 7).

### What wires give beyond a stack

| Wire | Example | Version |
| --- | --- | --- |
| **Shared arrangement** | two Formations start from one Arrangement: count and shape are changed once | 1 |
| **Branch** | the same homes and push, two answers: the tiles go in, their glow jumps out | 1 |
| **Join of arrangements** | Change takes *now* and *to*. With its course driven by a wire it blends the two | 1 |
| **Join of pushes** | Merge adds two pushes that are handed on in different ways (Ripple and Spread) | 1 |
| **Nesting** | an Arrangement wired into another stands in place of each of its members | 2 |

- Two Push cards in a row add up. Merge is needed only when each push has its own Pass On.
- Merge takes only wires that come from the same members. Anything else is an error on the card.
- A Change to an arrangement with another count: the count glides from one to the other, as in section 3. By default the second
  arrangement takes the count of the first.

### Two particle systems on one Formation

**Each has its own members.** Count and homes come from the same formula, so they are equal without anything being shared. The push
and the displacement are state, and state belongs to the particle system, as with a Constraint.

- No system waits for another, and one may run on the CPU and the other on the GPU.
- The cost is that a push is computed once for each system.
- Two answers can drift apart when the links depend on the places. Measured with a push of up to 1.7 and answers of -0.2 m and
  +0.2 m: with links by distance (Spatial) the two pushes differed by up to 0.17, and by up to 0.05 after half a second. With links
  that never change (Surface Edges, Chain) they were equal. For a branch that must match exactly, use such links.
- On the CPU and the GPU the push is not promised to have the same bits.

### The cards

Only the cards that are needed are placed. "Exists" says what does part of the work today.

| Card | Says | Settings | Exists | Version |
| --- | --- | --- | --- | --- |
| **Arrangement** | how many, where | kind, count, size, turn, facing | only ◎ Point Sets | 1 |
| **Come and Go** | when they come, how they leave | start, order, delay, course, first pose, way out | One by One, Arrive | 1 |
| **Change** (two wires in) | to another arrangement | who goes where, start, delay, course | one Lerp per shape, by hand | 1 |
| **Push** | what pushes, how much | ◇ Field or an input with a place, strength, limit, radius, once or always | Field forces (reach no neighbour) | 1 |
| **Pass On** | how neighbours hand it on | Ripple or Spread, speed, half-life; the ◆ is picked in Connect | nothing | 1 |
| **Merge** (two wires in) | adds two pushes | none | Merge of Topology | 1 |
| **Answer** | what a pushed member does | move, direction, tilt, return time, wobble, follow | Spring (return only) | 1 |
| **Let Go** | when it leaves its home | push over a limit, order or Signal; back after | by hand | 1 |
| **Formation Output** | the name ⬢ | name | as Topology Output | 1 |
| **Stick** | what it touches becomes its home | ◇ Field, distance, holding force, particles on particles 0 to 8 | nothing | 2 |

With Stick comes a second start, **These Particles**: the members are those that Emission made, as the Source of a Topology Graph.

- **Arrangements of version 1:** ring, spiral, grid (square, hexagonal), ball (even, hexagons), ◎ Point Set.
- **Not built again:** points of a mesh, a text, a curve, an image or a file come from a Point Set. A Formation arrangement
  is only for shapes that follow from a count and move every frame.
- **Later:** nesting, layers, along a curve beyond ◎, Relay.
- **Every number has a pin.** A wire from the time or an F-Curve moves it.
- **Who goes where** is decided once, at the start of a change. Ball to spiral, 162 members, mean and longest way: by number
  1.43 / 2.52 m, in order from the top 1.12 / 1.94 m, nearest free place 0.33 / 2.12 m.
- The material can read `Push` and `Member`, as it reads `Tension` of a constraint.

### What the graph costs beyond the stack

- **Editor:** a sixth card on the overview, a new graph with named outputs, the list of ⬢ in Connect, the pins for the inputs.
- **Names:** ⬢ joins the dependency graph: unique in the effect, renamed and deleted safely, shown with its readers.
- **Converter:** it walks from the picked Output upwards and gets a list of cards in order; every card keeps its own instructions.
  New errors: a loop, a Merge of different members, two Formations on one particle, an Output that nobody picks (a hint).
- **Runtime:** nothing for a straight line: the list is the one of the stack. Each further Pass On keeps a push of its own, 2 floats
  a member. A part that two systems share is computed by each of them.

### Ways to pass on

Links of 0.2 m, 3 m/s. Time and height of the peak at 0.6 / 1.2 / 1.8 m:

| | Peak after | Height of the peak |
| --- | --- | --- |
| **Ripple** | 0.2 / 0.4 / 0.6 s | 0.12 / 0.054 / 0.029 |
| **Spread** | 0.22 / 0.70 / 1.27 s | 0.033 / 0.0048 / 0.0011: for near neighbours only |
| **Relay** (later) | 0.28 / 0.48 / 0.68 s | 0.36 / 0.27 / 0.20 |

Ripple arrives at the same time at 30, 60 and 120 Hz. A push moves at most half a link per pass, so a higher speed needs more
passes in a step.

## 5. The border to the neighbours

| Feature | Its question | Border |
| --- | --- | --- |
| **Attribute** | What does a point have? | Formation takes the points as ◎ and makes no shapes from meshes or text. |
| **Topology** | Who is linked to whom? | The Connect card takes the links as ◆. Formation makes none. |
| **Constraint** | What must hold (length, pin, floor)? | It corrects within the step. How far a pull reaches follows from substeps and iterations (8, 12 or 16 links in our test), not from a speed. |
| **Field** | What acts at this place? | Field knows no neighbours. The Push card reads it. |
| **Formation** | How many, where now, and how is a push handed on? | Its home is a formula; its push has a speed. |

The graph belongs to the effect; the card that picks a ⬢ stands in the stage Connect, beside Topology and Constraint. It uses a
Topology above it, and a Constraint below it corrects afterwards.

## 6. F-Curves, Timeline and Signals

| Card | An F-Curve drives | A Signal decides |
| --- | --- | --- |
| Arrangement | size, turn, count: one value for all, by a wire | – |
| Come and Go, Change | **course**: one curve, read by each member at its own time; **delay**: member number (0 to 1) across, waiting time up | the start |
| Push | the strength of a push that lasts | the moment of the hit |
| Answer | the amount: one value for all | – |
| Let Go | the delay over the members | the moment |

**Works today**

- An F-Curve can be read by each particle at its own time, on the CPU and on the GPU. Both read the same kind of table (512
  samples, 16 bits by default), so the number of keys does not change the cost.
- Cost: about 30 clock cycles per particle and read on the CPU, measured before the tables. That is about 0.1 ms for 10,000
  members. GPU: not measured.
- Runtime Signal keys of the Timeline are in the package and fire in the engine at their time.
- The easing names stay as the short way; a curve is for what they cannot say, such as going a little too far.
- In the main example the tables moved a member by at most 0.2 mm against the exact curves.

**Missing**

1. A setting that **holds** a curve and opens it in the F-Curve window. A wire carries one value, so it cannot give each member
   its own time. The window edits F-Curve nodes today.
2. Repeat for an F-Curve. Outside its keys it holds the end value.
3. A place for a hit. A Signal carries none, so the Push card needs an input for it.

**Exactness.** With a Timeline key the start is known beforehand and the home stays a pure function of time. With a Signal of the
game, each particle system keeps one number, the time of the start; from then on the home is a function of time again.

## 7. Together with the other domains

Formation uses the exits and names that exist. What runs later in a step is read as the step before
([dependency-graph.md](dependency-graph.md) §6). Read in the documentation, not tried.

- **Works:** with what exists, once Formation moves the particles.
- **Small:** needs a small exit, or an input on a card of version 1.
- **Not now:** left out.

| Domain | Formation gives | Formation takes |
| --- | --- | --- |
| **Field** | speed and crowding, through a Particle Field: **works**. `Push`, as the attribute that a Particle Field gathers: **small** | the force of a Field, by Push: **small**. The Field it touches, by Stick: **not now** |
| **Topology** | the places now, for Spatial and Chain: **works** | links ◆, by Pass On, from the step before: **small** |
| **Constraint** | its places, corrected by a Constraint below: **small** | the correction, added to the displacement: **small**. Without it the next step would forget the correction |
| **Attribute / Point Set** | its particles, as Particle Points of the frame before: **works**. The homes alone as a ◎: **not now** | points ◎, by Arrangement: **small** |
| **Fluids** | speed, through a Particle Field, as a force of the fluid: **works**. Members as sources or walls: **not now** | the flow, a Field like any other, by Push: **small** |
| **Draw** | particles to every renderer, links to a Ribbon: **works**. `Push` and `Member` in a material: **small** | nothing |

Delays: a Particle Field of a CPU system is one frame late, of a GPU system 2 to 3 frames. CPU particles read a fluid 2 to 3
frames late.

### Loops

Formation moves particles, a Particle Field reads them, and the Field pushes the Formation. The delay makes the order clear, so
no loop has to be forbidden. Whether it calms down depends on its strength. Measured with one member (return time 0.18 s,
wobble 0.3): the strongest push of the Field, as a multiple of the pull of the spring, that still dies away.

| The Field pushes | Hz | 1 step late | 2 | 3 |
| --- | --- | --- | --- | --- |
| **along the displacement** (pulls together) | 30 / 60 / 120 | 1.0 | 1.0 | 1.0 |
| **against the displacement** (keeps apart) | 30 | 4.8 | 2.7 | 1.9 |
| | 60 | 9.6 | 5.1 | 3.5 |
| **along the speed** (stirred air carries it) | 30 | 1.5 | 1.6 | 1.7 |
| | 60 | 1.4 | 1.5 | 1.5 |
| **against the speed** (drag) | 30 | 4.8 | 3.3 | 2.6 |
| | 60 | 8.4 | 5.5 | 4.2 |

- Pulling together runs away above 1 with no delay too. The delay is not the cause.
- Keeping apart starts to tremble because of the delay, and sooner at a low frame rate. A Fixed Step makes it the same everywhere.
- The Push card therefore has a **limit**. With a push three times too strong and a limit of 0.3 m, the member stayed at 0.3 m
  at 30, 60 and 120 Hz instead of flying away.
- This is one member, not a whole Formation: neighbours can add up their pushes.

### Two strong combinations

1. **The shield stirs the smoke, and the smoke rocks the shield.** A hit → Ripple moves the tiles → a Particle Field gathers their
   speed → it is a force of a fluid → Push reads the flow. This is a loop along the speed: keep the force below the spring.
2. **A hit jumps to another Formation.** A Particle Field gathers `Push` of the shield → Push of a floor of boxes reads that Field →
   a wave of the same shape rises in the floor. The two Formations meet only by the name of a Field.

Version 1 needs three things for this: the Push card reads any Field, `Push` is an attribute that others can read, and Formation
takes back what a Constraint corrected.

## 8. Today and with a Formation

The sample `CpuDroneShowBreak`: 420 lights go from a pad through four shapes and back, fly around a visitor, and break when hit.

| | Today (counted) | With a Formation (estimate) |
| --- | --- | --- |
| Places where 420 is written by hand | 2 (the burst, and the division that spreads them along a line) | 1 (the first Arrangement; the others follow it) |
| Attribute Graph | 8 nodes | the same 8: heart and butterfly stay Point Sets |
| Spawn | 15 nodes | none for the places |
| Update | 123 nodes | lights, beating wings and the hit on the floor stay |
| Formation | – | 14 cards: 5 x Arrangement, 5 x Change, Push, Answer, Let Go, Output |
| One more shape | a Point Set and a row in Update | a Point Set, an Arrangement and a Change |

What gets less is the wiring for placing, changing and coming back. What belongs to one effect alone does not get less.

## 9. Examples

Each ends in a Formation Output.

| Example | Cards | Version |
| --- | --- | --- |
| Ball of 162 hexagons, opens as a spiral, becomes a ring of rings that turns inside out, passes on hits meanwhile | Arrangement x 4, Change x 2, Push, Pass On (Ripple 2.4 m/s), Answer | 1; the ring of rings needs 2 |
| Three Formations in one effect: tiles and their glow (branch), a floor with two pushes (Merge) | see section 4 | 1 |
| Letters come in one after the other and are pushed while they do | Arrangement ◎, Come and Go, Push, Pass On (Ripple 4 m/s), Answer | 1 |
| Shield of hexagons | Arrangement, Push, Pass On (Ripple 2.4 m/s), Answer, Let Go | 1 |
| Wave of 442 boxes | Arrangement, Push, Pass On (Ripple 1.5 m/s), Answer | 1 |
| Spikes under a magnet | the same four, with Spread 1.2 m/s | 1 |
| Balls that stick to a magnet and fall | Stick, Answer, Let Go | 2 |

## 10. Limits

- **Speed is not measured**, on the CPU or the GPU. State is about 14 floats per member, and 2 more for each further Pass On.
- On the GPU a Topology by distance takes at most 8192 particles.
- A ball of hexagons exists only for some counts (12, 42, 92, 162, ...), and 12 of its tiles are pentagons. The even ball takes
  any number.
- A wave that curls over needs a moving home. Foam is another particle.
- The number of spikes is the number of members; they do not split when the magnet gets stronger.

## 11. Decided (user, 2027-01-01)

1. **Stick belongs in Formation**, not in Constraint. The home moves onto the partner, so leaving and
   coming back need no new rule. In Constraint, the end of a rope or a cloth could stick more easily.
2. **The size of version 1:** the graph, the five arrangements, the seven parts, Merge and Output, CPU and GPU
   together. Nesting and Stick follow in version 2.
