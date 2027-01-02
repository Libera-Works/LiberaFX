# Game seed: random numbers a game can control (#416)

Status: design, 2026-12-23, every question answered by the user the same day. All requests are built (§10). The rule that turns a seed into random numbers stays as it is
([shared-random.md](shared-random.md)); this note says **where the seed of a play comes from** and **who may choose another one**.
What is promised about time and replays is in [time-determinism.md](time-determinism.md).

## 1. What was decided, and what is a reading

Decided by the user on 2026-12-23:

- The same game must be able to repeat its random look: cutscenes, a bug that appears only in production, a replay from recorded
  inputs. Fire, ice, lightning in this order always look the same; lightning, fire, ice may look different.
- A checkbox **Use Seed**. On: a fixed number. Off: a choice of the generator (the shared one, or truly random).
- The first state is as today: fixed, 0.
- The game may hand over its own generator; else LIBERA FX has one inside.
- **A game that sets no seed starts from a fixed number made from a name** (`LiberaFX.Core`), the same on every machine and every start. Never from the time: long
  ago a random number made from the start time hid a bug that could not be repeated. Fixed numbers for the domains are made from names in the same way.
- **Only who asks takes a number from the shared source**: an effect whose random numbers are Shared, or one with a Random node that chose so for itself.
- **Fixed Seed goes away**; Use Seed replaces it. No old name is kept.
- The parts of an effect (CPU particles, GPU particles, Effect Graph) choose for themselves, and each domain gets a seed handed in.

Readings, to be corrected by the user if wrong:

- The setting is **in the effect** (the Effect Graph and each particle system), not three lines on the placed component.
- A Random node has the same choice as a domain (§6).
- "Each domain gets a seed" means: it receives the seed of what stands above it and may use its own setting instead.

## 2. The rule in one sentence

> **A seed set on the placed effect wins over the effect's own setting, and a particle system that follows takes what the effect has.**

```
placed effect: Override Seed (off)          the placement or the game says a number
   else Effect Graph: Use Seed (on, 0)      a number | the shared source | truly random
      -> one 32-bit instance seed for this play
            -> each domain: From Effect (first state) | Always the Same | Truly Random
```

Code today already works this way below the first arrow. One instance seed feeds the Random nodes of the Effect Graph and of Emission
(`Instance::setInstanceSeed`), every CPU system (`CpuParticleWorld::setInstanceSeed`) and every GPU system (`EmitterSeed`), each through
`instanceSystemSeed`. So one number from outside is enough for a play.

## 3. The settings

### Effect Graph (the root's inspector)

| Label EN | Label JA | Values |
| --- | --- | --- |
| **Use Seed** | シードを使う | on (first state) / off |
| **Seed** (while on) | シード | 0 to 4294967295, first 0 |
| **Random from** (while off) | 乱数の元 | **Shared (game)** 共通（ゲーム）, **Truly Random** 完全にランダム |

First state on, 0 = the instance seed of today.

**This replaces Fixed Seed**, which goes away with its card, its package field and `libera_fixed_seed` (MCP: `libera_seed`). Two things
change on purpose:

- A placed effect may override it. Fixed Seed could not be overridden, so two placements could not differ.
- Spawned instances still differ from each other; they only repeat from play to play. Fixed Seed made all of them alike. Who wants that sets
  a number on the Spawnable Group (request 3).

None of the 98 samples uses Fixed Seed.

### Particle systems

Each CPU and GPU Particle has a system Seed today (default 1), which is mixed with the instance seed. It stays: it says *which* sequence the
system draws. New beside it:

| Label EN | Label JA | The system receives |
| --- | --- | --- |
| **Random from: Effect** (first state) | 乱数の元：エフェクト | the instance seed, as today |
| **Random from: Always the same (its Seed)** | いつも同じ（自分のシード） | 0: only its own number counts, always the same |
| **Random from: Truly Random** | 完全にランダム | a new number for each play |

One list instead of the check box Use Seed and a second list, because the number is used in all three states: a check box would seem to switch it off. It is an
ordinary parameter of both cards (`seedFrom`), so the inspector, undo, copies and MCP need nothing of their own.

The number field stays visible in all three states, because the number also tells two systems apart (§6).

Every choice is only *which instance seed the system receives*. CPU: the argument of `instanceSystemSeed`. GPU: `EmitterSeed`, which is already
a value for each program and instance. So there is no new shader, no new instruction and **no cost for an effect that leaves everything alone**.

**The first state of a system must be off (follow), not on.** Child instances have seeds other than 0, so with "on" all copies in a
Spawnable Group would suddenly look alike, and a seed set by the game would reach nothing.

CPU and GPU systems with the same number and the same choice receive the same seed, so "CPU and GPU particles draw the same numbers" holds. For Truly
Random the number of the play is drawn once and shared by all truly random systems of that instance, so it holds there too: each receives
`word(number of the play, instance seed, "LiberaFX.Runtime/Domain.TrulyRandom")`, so copies differ. The package says with a header flag that a system asks, and the
engine draws at the Play call, once and before a warm-up (#419) runs. **Override Seed also stands in for that number**, so one typed seed repeats the whole play.

### Placed effect

| Engine | Property | Functions |
| --- | --- | --- |
| Unreal `ULiberaEffectComponent` | `bOverrideSeed` **Override Seed** シードを上書き, `Seed` | `SetSeed(int64)` (turns the override on), `ClearSeed()`, `GetInstanceSeed()` |
| Unity `LiberaFxEffect` | `overrideSeed`, `Seed` | `Seed` setter (turns it on), `ClearSeed()`, `InstanceSeed` |
| Godot `LiberaFxEffect` | `override_seed`, `seed` | `set_seed(seed)` (turns it on), `clear_seed()`, `get_instance_seed()` |

First state off. Because the effect's own first state is 0, the pictures are those of today. A cutscene places the same effect three times and
gives each its number. `GetInstanceSeed` also answers for a play from the shared source or a truly random one: the number from a log, put into
Override Seed, repeats that play.

## 4. The shared source

`seed of a play = word(game seed, counter, seedOfName("LiberaFX.Runtime/Play"))`, then `counter += 1`. The game seed and the counter are 32-bit numbers, so the whole state is
these two numbers and the counter of Repeat Everything (§7). Integers only: the same on every platform.

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Object | `ULiberaRandom` (GameInstance subsystem, category **Libera Runtime / Random**) | static `LiberaFxRandom` | singleton `LiberaFxRandom` |
| Start | `SetGameSeed(int64 Seed)` | `SetGameSeed(uint seed)` | `set_game_seed(seed)` |
| State | `GetState()`, `SetState(FLiberaRandomState)` | `State` (`LiberaFxRandomState`) | `get_state()`, `set_state(state)` |
| Repeat Truly Random too (§7) | `SetRepeatEverything(bool)` | `RepeatEverything` | `set_repeat_everything(on)` |
| Own generator | `SetSource(FLiberaSeedSource)`, `ClearSource()` | `Source` (`Func<uint>`, null = none) | `set_source(callable)`, `clear_source()` |

`SetGameSeed` sets both counters back to 0. The state goes into a save game, and into a replay that starts in the middle. C ABI, for other engines: a
play seed from game seed and counter (`libera_random_play_seed`) and the effect's own setting (`libera_package_seed_source`); the counter is the
engine's.

**No seed from the game:** the game seed is `seedOfName("LiberaFX.Core")` = `0xe461574d`. Every start of the game then gives the same looks in the same order, and a bug
report needs no number from a log.

### Numbers from names

`seedOfName(name)` = FNV-1a over the bytes, then the mixer. One place holds the names, `Core/include/liberafx/engine/Math/LbSeeds.h`, with known answers in
`QuaternionRandomTests.cpp`. **A published name is frozen**: another spelling is another look.

| Name | For | Request |
| --- | --- | --- |
| `LiberaFX.Core` | the game seed of a game that sets none | 1 |
| `LiberaFX.Runtime/Play` | the stream of the seeds of plays | 1 |
| `LiberaFX.Runtime/TrulyRandom` | the stream of truly random plays (§7) | 1 |
| `LiberaFX.Runtime/Domain.Spawn` | the seed of a play on its way into child instances | 1 |
| `LiberaFX.Runtime/Domain.TrulyRandom` | the truly random number of a play on its way into its systems | 2 |
| `LiberaFX.Runtime/Domain.Topology`, `Domain.Node`, `Domain.Field`, `Domain.Fluid` | the same for these domains | when they receive one |

A domain receives `domainSeed(seed, name)` = `word(seed, 0, name)`, and **0 for seed 0**. So with a fixed 0 each domain draws what it draws today, and with another seed the
domains draw apart from each other. A name goes in with its first use, not before, because it cannot change afterwards.

- **No name for the particle systems and the Effect Graph.** They receive the seed itself, through the stream `INST`, as today. A name would change every picture whose seed is not 0
  (all child instances) and separate nothing: a particle's Seed already has its own stream. So CPU and GPU systems stay equal.
- **A name cannot separate siblings.** Two particle systems are the same domain. That needs their own numbers (§6).
- **The shaders need no table.** They receive finished seeds. C# asks Core through the C ABI. So nothing is generated and there is one source.

### The game's own generator replaces ours; it is not a third entry

Reasons: an artist who picks Shared should not have to know what the programmer connected; an entry without a connected generator needs an error
case; and moving a finished effect to another game would need an edit. A game that wants to keep its gameplay generator apart from effects hands over a
second generator of its own; nobody was found who needs both ours and theirs at once.

What a callback can break:

| Risk | Answer |
| --- | --- |
| It throws, is gone, or gives no whole number | One warning, and this play takes its number from our source. The effect plays |
| It starts an effect itself | That inner Play returns Busy; without this it could call itself without end |
| The generator advances by one for each play that asks | That is the point, but adding an effect then moves the *game's* later numbers too. The guide says: hand over a generator of its own for effects |
| Save and replay | The game saves its generator. Our state does not contain it |

## 5. Who draws, and when

**At the Play or Restart call that really starts the play, on the main thread, an effect takes one number if anything in it is set to Shared, else none.** Never more than one: every
Shared part makes its value from that number and its own identity (system Seed, Node Seed, slot of the child, name of the domain). So a second Shared part moves neither another part nor
another effect.

- **The package says whether it asks** (one bit, written by the converter from the whole content, also from parts that a quality tier switches off). The engine reads it at the call, before anything is loaded or
  made. A soft library that the converter cannot read counts as asking.
- **A play has two numbers**: the *effect seed*, which everything follows, and the *shared number*, which only the parts set to Shared use. With the effect itself on Shared they are the same.
- **Override Seed sets both** and takes nothing from the source. So one typed number repeats the whole play.

### Two proposals that were tried and rejected

- *Every play draws, whatever its settings.* (Decided against by the user.) Then a menu effect that is opened during a replay moves every later effect, and **Use Seed could
  not prevent it**: the effect would be fixed itself and still push the others. With "only who asks", Use Seed or Truly Random is the way out for UI
  and client-only effects, and **no second named source is needed**. The price: changing an effect's setting moves the plays after it. That is a
  change of content, and a replay across changed content is not promised anyway. Changing a *system* moves nothing.
- *Draw where the host is made.* With an unbound soft library the host is made later, and twice. The number would depend on loading.

### Each way to start an effect

| Start | Draws? |
| --- | --- |
| Play on an idle or finished effect; Restart; auto play (`BeginPlay`, `OnEnable`, `_ready`) | yes |
| Play on a playing or paused effect; Resume; Play while it waits for a library | no: the same play goes on. Unity goes through `Restart()` while it waits, which must be kept from drawing again |
| The start after the libraries came | no: keeps the number of the call |
| Loop, Phase change, warmup, fixed step | no |
| Child instances (Spawnable Group, Effect node) | no: from the parent (§6) |
| Animation notify, clip in a timeline while the game runs, function that spawns an effect | yes, once for each start |
| A missing socket, wrong thread, not registered, no package | no: no play was started. The same in both runs |
| A start that fails later (pool full, package not usable) | the number is taken. Whether the pool is full can differ between two runs |
| Culled, over budget, low quality tier, server without graphics | yes: these come after the start |
| Editor preview, live preview, timeline scrubbing in the editor | never the game's source: a Shared effect uses 0 there, so an edit can be compared; Truly Random is random there too |

- **Quality tiers:** a tier can switch off systems and child instances, never the root's play, so the order stays.
- **Restart, Unity `OnEnable`, a pooled object used again:** a new play, so a new number. Who wants the same look uses the number.
- **Threads:** Play already works only on the main thread in all three engines (else Busy). The source has the same guard and no lock.
- **Clips:** a cutscene that can jump back should use fixed numbers. In the game a clip's restart is a new play.

### Order at the start of a level

| Engine | Order of auto play |
| --- | --- |
| Godot | Tree order, children before parents: documented |
| Unity | Order between objects is documented as not to be relied on |
| Unreal | No promise found in the official documents; users report differences between editor and build |

So auto-played Shared effects of one level can swap their numbers between two builds. This is written in the guide, with the way out: a number on
those placements, or start them from the game's code in a chosen order.

### One source for what

One for each running game, with the scope of the Global Game I/O store ([global-game-io.md](global-game-io.md) §4): Unreal the GameInstance (server and
each client in the editor have their own; it survives a level change), Unity the running game, Godot the process (one game; every viewport shares it), as `LiberaFxGlobals`.
Split screen shares it.

Server and client do **not** stay in step by themselves: they start different effects. A look that must be equal on both sends the number and
uses `SetSeed`.

## 6. From above to below

### Child instances: a gap of today

A spawned instance's seed comes only from its slot id and container id (`LbGeneratorPool.cpp`), **not from the root's seed**. Two plays with
different seeds have different root particles but the same children. For a random look that would be wrong. New rule:

`child seed = instanceSeedOf(spawn seed) xor domainSeed(seed of the play, "LiberaFX.Runtime/Domain.Spawn")`

With seed 0 every picture stays as it is, bit for bit. "Seed of the play" is handed down unchanged through nested groups; a group with its own setting replaces it for all that is below it.

### Siblings

Two systems with the same system Seed draw the same numbers, today too: in the 98 samples no system has a Seed of its own (258 CPU and 34 GPU systems, all
at the default 1), and 69 samples have two or more CPU systems. Mixing the system's place or id in would change nearly every picture. Instead
**the editor gives a newly added or pasted system the smallest number no other system of this effect has**; a number that is free stays, and systems pasted together
with the same number still match. The node's default stays 1, so saved effects
do not change. A CPU and a GPU twin that should match get the same number typed in.

### The domains

The list is from the `places` of the node definitions.

| Domain | Draws random numbers today? | From which seed | Above it | Own setting |
| --- | --- | --- | --- | --- |
| Effect Graph | Random nodes | typed Seed, mixed with the instance seed | the play | yes (§3) |
| Spawnable Group, Effect node | Random nodes | typed Seed, mixed with the child's seed | parent's play | yes: as the system's (§3); no Shared |
| Emission | Random nodes | typed Seed, mixed with the instance seed; **not** with the system's | its particle system | follows it (request 2) |
| CPU Particle: Spawn, Update | Random nodes, emitter shapes, Point Set Sample | the particle's Seed (system Seed + birth order) | Effect Graph | yes (§3) |
| GPU Particle: Spawn, Update | `random()`, the same shapes and samples | the same | Effect Graph | yes (§3) |
| Render Graph (CPU, GPU) | Random nodes (CPU), Render Particle Seed | the particle's Seed | its particle system | follows it |
| Custom Topology | Random nodes; the points carry the particle's value | the particle's Seed, as in a Render Graph | its particle system | follows it |
| Constraint | no draw; broken links carry a value made from two particle Seeds | the particles | its particle system | follows it |
| World Field, Local Field | Random nodes that give a number of a card run in the Effect Graph; Noise has a Seed | typed, or a wire from a Random node | Effect Graph | on the Random node |
| Fluid 2D, Fluid 3D | force noise has a Seed; Spray uses the effect's seed in its design | typed | Effect Graph | on each noise: **Another pattern at each play**, off in the first state |
| Point Attributes | Random nodes, Point Noise | typed Seed only | Effect Graph | fixed number only (below) |
| Procedural Model | Geometry Noise, Copy to Points | typed | — | fixed number only (below) |
| Procedural Texture | Noise, Tiles, Curl Noise | typed | — | fixed number only (below) |
| Procedural Material | the same, and Particle Seed | typed; the particle's value | its particle | as today: connect **Particle Seed** |

**Noise is not a draw.** The Seed of Curl Noise, Gradient Noise, FBM and Turbulence picks a pattern, and it stays as typed. Who wants another pattern for
each play connects a Random Int. A value Effect Seed was planned for this; a Random Int is the same number with a range, so there is no second node. So a domain needs no hidden mixing to *receive* a seed.

### Random nodes

A Random node has **Seed** (which draw; unconnected in a particle stage it is the particle's Seed), **Sample Index** and **Node Seed** (the node's own sequence). None of them says *where the randomness comes
from*, so one line is added, not a fourth number:

| **Random from** (乱数の元) | The node's Seed becomes |
| --- | --- |
| **As Its Graph** グラフと同じ (first state) | what it is today |
| **Fixed** 固定 | mixed with 0 instead of the graph's seed: the typed numbers alone decide |
| **Shared (game)** 共通（ゲーム） | mixed with `domainSeed(shared number, "LiberaFX.Runtime/Domain.Node")` |
| **Truly Random** 完全にランダム | mixed with the truly random number of the play |

- The line is under Details while it is in its first state, and on the card when it is not.
- In a particle stage the particle's Seed stays in the mix, so every particle still has its own value. Fixed there needs the birth order instead of the particle's Seed, which carries the
  system's: a Random Int with the system's typed Seed and the ID as Sample Index gives the node its Seed (`RandomSeedLowering`).
- **No cost in the first state**: the converter adds the mixing only to nodes that chose something else, and the VM reads the number as a value.
- **Shared and Truly Random in a particle stage:** a Random Int beside the card makes one number below 2^24, which goes into the stage by a pin. There a second Random Int mixes it into the particle's Seed. Ordinary nodes, the same on the CPU and the GPU: no new uniform, instruction or function.
- **Shared in a Spawnable Group** gives the same number in every copy: it is mixed with no instance seed.
- **Not in** a Render Graph, Custom Topology, Point Attributes or a group in them: the editor hides the line, and the converter names the node. An attribute carries the number there.

### Results that are made once

A Procedural Texture, a Procedural Model that does not move and a frozen Point Set are made once and shared by all instances. A seed for each play
would mean one for each instance:

- Texture: 1024 x 1024 with 4 bytes a texel is 4 MiB, 5.3 MiB with mips. 100 instances: more than 500 MiB, and 100 bakes.
- Model and Point Set: a buffer and an evaluation for each instance, and instances that no longer draw together in one call.

So they offer a fixed number only, and the inspector says why. The cheap ways to variety exist: **Particle Seed** in the material (an offset into the same
texture), or a few variants from which a Random node picks.

## 7. Truly random beside repeating

Truly Random is the one place whose look a developer could never get back. So it is a **second source of the same kind**: one number from the operating system when the first truly random play
starts, then `word(that number, its own counter, "LiberaFX.Runtime/TrulyRandom")` for each play. The number is written to the log once, because this one cannot be known otherwise. Three ways lead back to a look:

1. `GetInstanceSeed()` gives the seed of a play. Typed into Override Seed it repeats that play.
2. `SetRepeatEverything(true)` starts this source from the game seed instead. Then a recorded session repeats completely. For recordings, tests and hunting a bug; it does not move the shared source.
3. The number from the log, set as the game seed together with `SetRepeatEverything(true)`, repeats the truly random plays of that session.

After its start a truly random play is as repeatable as any other.
It never touches the shared source. But these paths carry it into a part that should repeat:

| Path | Carried |
| --- | --- |
| Event Points: deaths and Emit Event of a system start particles or instances elsewhere | count, place, moment |
| Particle Points, Topology Points, Point Sets shared between effects | places |
| Particle Field, World Field with Collect Libera Particles or Fluids | forces |
| Signals from particles to the Effect Graph and to the game | whether and when |
| An effect that ends when its particles are gone | its length |
| Random nodes in Effect Graph or Emission | nothing: they do not read the system |

Answer: **the inspector says it for a path inside one effect**, on both ends: on the system the cards that read its particles by name or carry its
Signals, on such a card the system. The converter does not refuse. Topology Points and fluids that collect particles are not named yet. Between effects (tags, World Field) and into the game only the guide can say it.

GPU to CPU readbacks arrive 2 to 3 frames late, depending on the machine. A CPU part that reads GPU particles does not repeat exactly **even with
fixed seeds**. The guide says this.

## 8. What is really the same

With the same game seed (or generator state), the same package, the same calls in the same order and the same steps of time:

| | Same? |
| --- | --- |
| The seed of every play, on every platform | yes |
| The random numbers of particle n of a system, CPU and GPU | yes |
| CPU particles, Effect Graph, Signals, child instances | yes, bit for bit, on the same platform and build |
| The same at another frame rate | only with **Fixed Step**, and only while no time is dropped |
| Truly random parts | no |

What breaks it today:

- **Frame times.** A replay from inputs alone has other frame times. Without Fixed Step the CPU result differs, and with it the frame of a Signal. For
  gameplay effects: Fixed Step on, or the game runs its replay with the recorded times.
- **What the game hands in:** place and velocity of the owner, Input Properties and Signals, camera, scene depth, physics hits, skinned meshes. They must be equal at the
  same steps.
- **Budget, distance and visibility** can stop or thin out an effect by camera and load. They do not move the order of the seeds.
- **GPU particles:** the same only on the same GPU and driver; readbacks arrive late.
- **Other platform or compiler:** last bits can differ, and grow in a long simulation.

The guide says therefore: *"The same game seed and the same calls give every effect the same random numbers"*. It does not say "the same picture on
every machine".

## 9. Tests, recordings and samples

- First states give today's pictures: samples, recordings and engine tests need no new setting.
- Tests that use Fixed Seed move to the Effect Graph's setting (`--gpu-modules`, `--quaternion-random`). Tests that call `SetSeed` stay.
- Pictures that change: only child instances under a root seed other than 0.
- New known answers: play seeds for a few pairs of game seed and counter in Core, and in each engine the same sequence through its API; child seeds for parent seed 0 (as
  before) and 5.
- New engine test, the user's own example: fire, ice, lightning twice after `SetGameSeed` give the same three seeds; another order gives another effect another
  number; a fixed effect in between moves nothing; an unbound library in between moves nothing.

## 10. Requests

| | Content | Gives |
| --- | --- | --- |
| **1** | Core: numbers from names, play seeds, child seeds. Package (setting, number, "asks the shared source"), converter, editor: the Effect Graph's setting instead of Fixed Seed, MCP `libera_seed`. Engines: Override Seed, shared source with game seed and state, truly random source, Repeat Everything. Guide EN and JA | **the replay and the cutscene** |
| 2 | Setting of CPU and GPU systems (parameter `seedFrom`), Emission follows its system, number for a new system, warning of §7 | the wish for three places |
| 2b | **Random from** of a Random node, the values Shared Seed and Effect Seed | one node that follows the game |
| 3 | Setting of Spawnable Groups and Effect nodes | alike or different copies |
| 4 | The game's own generator in three engines | the engine's or game's generator |
| 5 | Fields, Fluids and Custom Topology follow | seeds for the other domains |

Built: 1 and 2 (2026-12-23 to 24), 2b, 3, 4 and 5 (2027-01-02). The engine writes the seed of the effect instance into the settings of a fluid once (`instanceSeed`), before its first step.
Where Core makes the constants (`fluidNoiseSeed` in `LbFluid2D.h`), a force noise with the switch `eachPlay` adds it to its own Seed, through the domain `LiberaFX.Runtime/Domain.Fluid`.
The sum keeps 24 bits, because the shaders hold it in a float. The switch is off in the first state, so no finished fluid changes its look.

Request 1 can go in as Core and editor first and the engines after it; only both together serve a replay. Before request 2, a truly random effect was truly random
as a whole.
