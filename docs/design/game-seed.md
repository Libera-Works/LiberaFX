# Game seed: random numbers a game can control (#416)

Status: design, 2026-12-23. Nothing is built. The rule that turns a seed into random numbers stays as it is
([shared-random.md](shared-random.md)); this note says **where the seed of a play comes from** and **who may choose another one**.
What is promised about time and replays is in [time-determinism.md](time-determinism.md).

## 1. What was decided, and what is a reading

Decided by the user on 2026-12-23:

- The same game must be able to repeat its random look: cutscenes, a bug that appears only in production, a replay from recorded
  inputs. Fire, ice, lightning in this order always look the same; lightning, fire, ice may look different.
- A checkbox **Use Seed**. On: a fixed number. Off: a choice of the generator (the shared one, or truly random).
- The first state is as today: fixed, 0.
- The game may hand over its own generator; else LIBERA FX has one inside.
- The parts of an effect (CPU particles, GPU particles, Effect Graph) choose for themselves, and each domain gets a seed handed in.

Readings, to be corrected by the user if wrong:

- The setting is **in the effect** (the Effect Graph and each particle system), not three lines on the placed component.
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
| **Use Seed** off, **Random from: Effect** (first state) | 乱数の元：エフェクト | the instance seed, as today |
| **Use Seed** on | シードを使う | 0: only its own number counts, always the same |
| **Use Seed** off, **Random from: Truly Random** | 完全にランダム | a new number for each play |

The number field stays visible in all three states, because the number also tells two systems apart (§6).

Every choice is only *which instance seed the system receives*. CPU: the argument of `instanceSystemSeed`. GPU: `EmitterSeed`, which is already
a value for each program and instance. So there is no new shader, no new instruction and **no cost for an effect that leaves everything alone**.

**The first state of a system must be off (follow), not on.** Child instances have seeds other than 0, so with "on" all copies in a
Spawnable Group would suddenly look alike, and a seed set by the game would reach nothing.

CPU and GPU systems with the same number and the same choice receive the same seed, so "CPU and GPU particles draw the same numbers" holds. For Truly
Random the number of the play is drawn once and shared by all truly random systems of that instance, so it holds there too.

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

`seed of a play = word(game seed, counter, "PLAY")`, then `counter += 1`. The game seed and the counter are 32-bit numbers, so the whole state is
two numbers. Integers only: the same on every platform.

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| Object | `ULiberaRandom` (GameInstance subsystem, category **Libera Runtime / Random**) | static `LiberaFxRandom` | singleton `LiberaFxRandom` |
| Start | `SetGameSeed(int64 Seed)` | `SetGameSeed(uint seed)` | `set_game_seed(seed)` |
| State | `GetState()`, `SetState(FLiberaRandomState)` | `State` (`LiberaFxRandomState`) | `get_state()`, `set_state(state)` |
| Own generator | `SetSource(FLiberaSeedSource)`, `ClearSource()` | `Source` (`Func<uint>`, null = none) | `set_source(callable)`, `clear_source()` |

`SetGameSeed` sets the counter back to 0. The state goes into a save game, and into a replay that starts in the middle. C ABI, for other engines: a
play seed from game seed and counter (`libera_random_play_seed`) and the effect's own setting (`libera_package_seed_setting`); the counter is the
engine's.

**No seed from the game (open, §10):** one is made when the first play asks for it, and written to the log once.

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

**One number is taken at the Play or Restart call that really starts the play, on the main thread, and only if the effect's top setting is Shared
and the placement does not override it.** Systems inside never ask the source.

### Two proposals that were tried and rejected

- *Every play draws, whatever its settings.* Then a menu effect that is opened during a replay moves every later effect, and **Use Seed could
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
| Editor preview, live preview, timeline scrubbing in the editor | never the game's source: a Shared effect uses 0 there, so an edit can be compared |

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
each client in the editor have their own; it survives a level change), Unity the running game, Godot the scene tree (two viewports share it).
Split screen shares it.

Server and client do **not** stay in step by themselves: they start different effects. A look that must be equal on both sends the number and
uses `SetSeed`.

## 6. From above to below

### Child instances: a gap of today

A spawned instance's seed comes only from its slot id and container id (`LbGeneratorPool.cpp`), **not from the root's seed**. Two plays with
different seeds have different root particles but the same children. For a random look that would be wrong. New rule:

`child seed = instanceSeedOf(spawn seed) xor mix(seed of the parent's play)`

`mix(0) = 0`, so with seed 0 every picture stays as it is, bit for bit and without a branch. "Seed of the play" is handed down unchanged through
nested groups; a group with its own setting replaces it for all that is below it.

### Siblings

Two systems with the same system Seed draw the same numbers, today too: in the 98 samples no system has a Seed of its own (258 CPU and 34 GPU systems, all
at the default 1), and 69 samples have two or more CPU systems. Mixing the system's place or id in would change nearly every picture. Instead
**the editor gives a newly added or pasted system the smallest number no other system of this effect has**. The node's default stays 1, so saved effects
do not change. A CPU and a GPU twin that should match get the same number typed in.

### The domains

The list is from the `places` of the node definitions.

| Domain | Draws random numbers today? | From which seed | Above it | Own setting |
| --- | --- | --- | --- | --- |
| Effect Graph | Random nodes | typed Seed, mixed with the instance seed | the play | yes (§3) |
| Spawnable Group, Effect node | Random nodes | typed Seed, mixed with the child's seed | parent's play | later (request 3) |
| Emission | Random nodes | typed Seed, mixed with the instance seed; **not** with the system's | its particle system | follows it (request 2) |
| CPU Particle: Spawn, Update | Random nodes, emitter shapes, Point Set Sample | the particle's Seed (system Seed + birth order) | Effect Graph | yes (§3) |
| GPU Particle: Spawn, Update | `random()`, the same shapes and samples | the same | Effect Graph | yes (§3) |
| Render Graph (CPU, GPU) | Random nodes (CPU), Render Particle Seed | the particle's Seed | its particle system | follows it |
| Custom Topology | Random nodes; the points carry the particle's value | typed Seed only, **no** instance seed | its particle system | later (request 5) |
| Constraint | no draw; broken links carry a value made from two particle Seeds | the particles | its particle system | follows it |
| World Field, Local Field | no draw; Noise has a Seed | typed | Effect Graph | later: one number in the constants |
| Fluid 2D, Fluid 3D | force noise has a Seed; Spray uses the effect's seed in its design | typed | Effect Graph | later: one number in the constants |
| Point Attributes | Random nodes, Point Noise | typed Seed only | Effect Graph | fixed number only (below) |
| Procedural Model | Geometry Noise, Copy to Points | typed | — | fixed number only (below) |
| Procedural Texture | Noise, Tiles, Curl Noise | typed | — | fixed number only (below) |
| Procedural Material | the same, and Particle Seed | typed; the particle's value | its particle | as today: connect **Particle Seed** |

**Noise is not a draw.** The Seed of Curl Noise, Gradient Noise, FBM and Turbulence picks a pattern, and it stays as typed. Who wants another pattern for
each play connects a Random node or the new value **Effect Seed** (エフェクトのシード): the instance seed as a whole number below 2^24, a value like Time
and Age, usable where Time is. So a domain needs no hidden mixing to *receive* a seed.

### Results that are made once

A Procedural Texture, a Procedural Model that does not move and a frozen Point Set are made once and shared by all instances. A seed for each play
would mean one for each instance:

- Texture: 1024 x 1024 with 4 bytes a texel is 4 MiB, 5.3 MiB with mips. 100 instances: more than 500 MiB, and 100 bakes.
- Model and Point Set: a buffer and an evaluation for each instance, and instances that no longer draw together in one call.

So they offer a fixed number only, and the inspector says why. The cheap ways to variety exist: **Particle Seed** in the material (an offset into the same
texture), or a few variants from which a Random node picks.

## 7. Truly random beside repeating

Truly Random is taken from the operating system once for each play and instance, before the first step. After that the run is as repeatable as any other.
It never touches the shared source. But these paths carry it into a part that should repeat:

| Path | Carried |
| --- | --- |
| Event Points: deaths and Emit Event of a system start particles or instances elsewhere | count, place, moment |
| Particle Points, Topology Points, Point Sets shared between effects | places |
| Particle Field, World Field with Collect Libera Particles or Fluids | forces |
| Signals from particles to the Effect Graph and to the game | whether and when |
| An effect that ends when its particles are gone | its length |
| Random nodes in Effect Graph or Emission | nothing: they do not read the system |

Answer: **a warning in the editor for a path inside one effect** (a truly random system is read by one that repeats, or sends a Signal), on the
reading card, once for each pair; the converter does not refuse. Between effects (tags, World Field) and into the game only the guide can say it.

GPU to CPU readbacks arrive 2 to 3 frames late, depending on the machine. A CPU part that reads GPU particles does not repeat exactly **even with
fixed seeds**. The warning says this too.

**For tests and replays** the game can turn Truly Random into Shared as a whole: `SetRepeatEverything(true)` (request 6). Then a recorded session
repeats such effects too, and a bug in them can be found.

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
| **1** | Core: child seeds, `libera_random_play_seed`. Package and editor: the Effect Graph's setting instead of Fixed Seed, MCP `libera_seed`. Engines: Override Seed, shared source with game seed and state. Guide page EN and JA | **the replay and the cutscene** |
| 2 | Setting of CPU and GPU systems (MCP edit `seed` with `from`), Emission follows its system, number for a new system, warning of §7 | the wish for three places |
| 3 | Setting of Spawnable Groups and Effect nodes | alike or different copies |
| 4 | The game's own generator in three engines | the engine's or game's generator |
| 5 | The value **Effect Seed**; Fields, Fluids and Custom Topology follow | seeds for the other domains |
| 6 | `SetRepeatEverything` | recordings with truly random parts |

Request 1 can go in as Core and editor first and the engines after it; only both together serve a replay. Until request 2, a truly random effect is truly random as a
whole.

Open for the user:

1. A game that sets no seed: make one and write it to the log once (recommended), or start from 0 each time?
2. Only plays that ask for the shared source take a number from it (recommended, §5), instead of every play?
3. Fixed Seed goes away (recommended, §3)?
