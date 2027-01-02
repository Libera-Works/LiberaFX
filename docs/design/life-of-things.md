# What is drawn has the life, a scope has one switch (#664)

Status, 2027-01-02: **design, no code.** The rule is the user's decision of 2027-01-02 (`.agents/skills/liberafx-design-decisions/references/runtime.md`). It is built after #648 and before the first release candidate.
Read for this page: the code of `together/b-features` at 89024fafaf with #654 merged in. What was read is stated plainly; nothing was run. *Not read* marks the rest.
A *scope* is the effect's root, an instance of a Spawnable Group, or an instance of an Effect node.

## Questions for the user

1. **Finish and a group with something endless in it.** **Decided as recommended (user, 2027-01-02):** Stop takes everything away at once and fires nothing; Finish is the soft end, and hands it down. The game calls Finish without a time. A group holds an endless Direct Draw, or particles at a rate, and has no Owner Destroy. Today the effect waits for that group for good, because Finish does not
   end groups (settled 2026-12-19). Until now a Life Time in the group could end it; that node goes.
   *Recommended:* the end is handed down. A group that does not listen to Owner Destroy begins to end with its owner: nothing new is born, endless things are let go, and what has a length plays to its end. A group with Owner Destroy goes on as its author
   built it. The ring of Destroys that starts itself again would then end too.
2. **A soft end of a group from inside.** Life Time also said "stop emitting now and let the rest die", for a wired rate too. Duration of Emitter Rate does it for a fixed rate. For a Signal there is only Force Current, which cuts.
   *Recommended:* a node **End Current**, the soft twin of Force Current, as the last step. No sample needs it, so it can also wait until after the release candidate.

## 1. What the author sees

| Thing | Its length |
| --- | --- |
| Particle | its Lifetime, as now |
| Trail | its length, as now |
| Direct Draw | **Lifetime**, a pin and a number on the node. At first endless |
| Fluid 2D, Fluid 3D | **Lifetime**, the same. At its end the sources stop. Then **Fade out**, in seconds |
| Root, Spawnable Group, Effect node | none. One switch: **End when everything in it is over**, or **Live on** |

- The nodes **Life Time**, **Instance Normalized Age** and **Instance Remaining** go. **Instance Age** stays. For a value from 0 to 1, divide Instance Age by the length.
- The switch of an Effect node is that of the effect's own file, as now: an effect ends inside as it does alone.
- The time counts from the start of the scope. For a later start: a Delay and a group.

## 2. When a scope is over

One function in Core decides it for all three: `endScopeIfDone`, which has most of it since #369. An ordinary group uses it too from now on.

**Nothing is left** when no line of this table holds the scope.

| What | Holds the scope | How Core knows |
| --- | --- | --- |
| CPU particles | while one lives | it counts them |
| CPU emission | while something can still be born: a rate without Duration, a wired rate, a burst that waits, a burst that a Signal of the game can start | the converter's answer (`EmissionEnds`) |
| GPU particles | from the last birth, as long as the longest Lifetime | the bound in the package. Nothing is read back from the card: machines would differ, and a server has none |
| Births from events that the GPU reports later | parent's longest life + 0.1 s + child's longest life | the same bound |
| GPU particles without a longest life, particles that stay (#465) | always | the same |
| Direct Draw, fluid | until Lifetime, a fluid until Lifetime + Fade out; always when endless | a time that is fixed at the start |
| Delay, a start that waits on a Destroy, a Signal under way | until it has run | it has the queue |
| A Loop Clock that can start a group or a burst | until its count is reached; always without a count | **new**, see below |
| A running group or effect inside | while it runs. One with Owner Destroy holds only while something endless is in it: the end is what it waits for | a count |
| A paused group (#515) | while it is paused | as now |
| Destroy or a Signal of a group that is wired | nothing more than the line above: the group holds while it runs, and what it starts holds then | a count |

**These do not hold it:**

- **A Signal of the game that the scope listens to**, if it starts a group or only changes values. To wait for the game is the other value of the switch. **But a burst on such a Signal does hold** (the table, second line). So it is today for the root (#393), and it
  stays: otherwise an effect that the game feeds with bursts would end before the first one. A group with such a burst cannot end by itself either, and the inspector names the burst.
- **A Field alone** (the user's decision). Today a Field that is still published holds the root.
- **Sound.** LIBERA plays none. A State Signal gets its end when its scope is over, and a longer sound is the game's.
- **Output Properties, post process values and everything else that is a value.** Today an effect that gives only post process values stays. From now on it needs *Live on*, and Graph problems says so (`Root.OnlyValues`).
- **Trails.** They come after the end, see section 3.

**New: the Loop Clock.** By reading, an effect whose Loop Clock starts a group every 2 s, and whose group lives 1 s, ends today in the first gap. Nobody asks the clock, because `EmissionEnds` looks only at what feeds bursts. Every node with a Signal output will say
in its own file whether it sends by itself: `"sends": "onSignal"`, `"once"` or `"goesOn"`. A node that sends and has no answer is refused. **Compare** sends when a value changes; in front of a start it counts as one that goes on.

## 3. The two moments of the end

1. **Nothing is left.** On Destroy of the scope runs, then **Destroy (natural)** fires, and the next group starts in the same step. The owner no longer waits for it.
2. **The Trails are gone.** The engine takes the instance away.

Commit a210b73fb3 of #654 is this, with the right rule. Read again with the new rule in mind, two things are left:

- In the time between the two moments an endless Direct Draw stays visible as long as the Trail (after a Finish, for example). It has to go at moment 1; only Trails are left.
- It knows only Trails of CPU particles. Now that a group waits for its GPU particles, their Trails belong in the same number.

**At the end, endless things are let go.** Finish, the end of the owner (question 1) and the time given to Finish close a scope. An endless Direct Draw holds nothing then, and goes at moment 1. A fluid stops its sources and fades out; the effect waits for the
fade. Today Finish does not wait for a fluid at all.

## 4. Lifetime of a Direct Draw and a fluid

**Read once, when the scope starts**, also when it is wired. So Core knows the end from the first step, the card needs to know nothing, and a server comes to the same end. Life Time is read the same way today.

| Place | Endless is |
| --- | --- |
| Editor | the field shows **Endless**; typing a number makes it finite, clearing it makes it endless again |
| File and text | no `lifetime` at all. `directDraw(…, lifetime: 0.45)` is finite |
| A wired value | 1,000,000,000 s or more. 0 or less is over at once, as for a particle. What is not a number is 0, and the author is told (#581) |
| Package | no entry for the thing |
| Core | the end time is infinity |
| Card | nothing. It gets no work and no draw when the thing is over |

0 is not "endless": a wired value that runs down to 0 must not turn into for ever.

**One table for everything that is drawn without particles.** Each scope of the package has a list: the node, its Lifetime (a number or the value that it is wired to), its Fade out. Core works out the ends at the start. A draw or a fluid names its row, and the next
thing of this kind is one row more. The Lifetime is *not* that of the hidden particle of a Direct Draw, for two reasons: a Ribbon card leaves that particle (`RibbonRendererSchema.Lift`), and a fluid has none.

**The end is exact.** Core cuts the frame at the end of a Direct Draw or a fluid, as it does for a Life Time now. Particles die at the end of a step, as now.

**Off at a Feature Level:** a Direct Draw that is off still counts. An effect has one length at every quality.

**Fluids.**

- At the end of the Lifetime all sources stop. In the fade the fluid goes on, and what is drawn of it goes to nothing, evenly over time. After it there is no step and no draw, and the grid goes back to the pool.
- Core makes the numbers for the shaders (`LbGpuWorkFluid2D.cpp` and its twin for 3D), so the fade is one factor there and no engine needs a rule. *Not read:* whether the colour's alpha reaches every way of drawing (water surface, fire, a fluid as a
  texture in a material). Where it does not, the factor needs a place of its own.
- **Fade out** is 1 s at first. It also plays when Finish comes.
- **Source stops after** of Fluid 3D stays. It is the length of the puff; Lifetime is the length of the fluid. An explosion has 0.1 s of the one and 4 s of the other.

## 5. What emits without end, and how the editor says it

With the switch on, a scope with something endless in it never ends by itself. That is allowed: the author's word counts. The editor says it in two places, and both come from one function, which replaces `IdleEndHints.GoesOn`, `StayEmpty` and `Of`.

- **In the inspector, beside the switch**, for the root and now for each group: "Ends by itself", or "Does not end by itself, because of:" and a list. Each line names the thing and jumps to it. So it is for the root today.
- **In Graph problems** only what is most likely a mistake: a group that lives on with nothing left in it; an effect with only values; a loop that nothing from the game can stop; a group that has the switch on, is started more than once and cannot end.

| Reason | What the line proposes |
| --- | --- |
| Emitter Rate without a Duration | a Duration |
| A wired rate or count | – |
| A burst on a Signal of the game | – |
| Loop Clock without a count | a count |
| GPU particles without a longest life | a Lifetime with an upper limit |
| Particles that stay | a Lifetime, and *Disappear* |
| Endless Direct Draw or fluid | a Lifetime |
| A group inside that lives on or cannot end | goes to that group's own reasons |

## 6. What reads Life Time today

| Place | Becomes |
| --- | --- |
| Nodes `LifeTime`, `InstanceNormalizedAge`, `InstanceRemaining`, and the compiler's `LifecycleRuntimeNormalizedAge` and `LifecycleRuntimeRemaining` | gone, with their two functions in Core, the rules about one Life Time in each scope and the help texts |
| `GraphSnapshot.AutoDestroyWhenIdle` (root) and `EndWhenIdle` (effect in an Effect node) | one value for every scope. The file writes it only when the scope lives on |
| A file or text with `lifeTime(…)` | refused like any unknown word. Our own files are changed once; there is no step of conversion before the first release |
| Package: the id of the Life Time in each template, header flag 4096, the switch of templates (flag 4) | gone. The switch stands in each scope. New: the table of section 4. The GPU bound and the Trail of a template are there for ordinary groups too |
| `ScopeRecord::life`, `lifeEnd`, `emitsUntil` | the time until which the scope is held for certain, and `ending` |
| The cut of a frame (`advanceFrames`) | at the ends of the table |
| Instances of an ordinary group and GPU particles: not waited for | waited for, as in an Effect node |
| Engines refuse an effect with the switch on and GPU work without a known end (one check in each engine) | that check goes: such a scope simply does not end |
| Auto preview range, length measurement | the fluid has a length now ("has no lifetime" goes). An endless Direct Draw says so as the reason. Otherwise the same run |
| Preview of a group, seconds on the group's card | the card shows the switch. A predicted length is the measurement's |
| MCP: `GameEffects` sets the seconds of Life Time; the texts of the inspection | sets the Lifetime of the Direct Draw; lists the reasons of section 5 |
| Pools of hosts and grids | nothing new to reset but the table's times. The grid comes back at the end of the fade, not of the effect |
| Servers without graphics | the same end: every time is known to the CPU |
| Finish(seconds) | as now: what is left at that time is dropped |
| Owner Destroy, On Destroy | as now; question 1 |
| The message of Unreal's animation notify, usage texts, the manual in both languages | new words |
| Tests | About 50 files name it. Most only need an instance that ends |

## 7. The samples

Each place was read in its file. "No" means: the same picture at the same time.

| Sample | Life Time | Becomes | Look changes |
| --- | --- | --- | --- |
| DirectDomeBurst, root | 1.4 | both Direct Draws: 1.4 | no |
| ProceduralShockwave, root | 0.75 | Direct Draw: 0.75 | no |
| ProceduralSlash, root | 0.45 | Direct Draw: 0.45 | no |
| HitSlash (template), group | 0.3 | Direct Draw: 0.3 | no |
| MagicCircle (template), group | 2 | Direct Draw: 2 | no |
| HitShield, Hit | 0.9 | Direct Draw of the wave: 0.9 | no |
| ElementHits, Fire hit | 0.9 | nothing; the last particle dies by 0.8 s | no |
| ElementHits, Ice hit | 0.9 | nothing; by 0.85 s | no |
| ElementHits, Thunder hit | 0.9 | nothing; by 0.24 s | no |
| FieldParentExplosion, Debris group | 8 | nothing; at 7 s | no. The effect ends 1 s earlier |
| Fireworks, Launch | 1.2 | nothing; the rocket lives 1.2 s | no at 60 frames a second. Where 1.2 s is no whole number of steps, the burst comes up to one step later |
| Fireworks, Burst | 2.5 | nothing; by 1.9 s | no. The effect ends 0.6 s earlier |
| Fluid3DExplosion, Explosion | 4 | fluid: 3, Fade out 1 | yes, the last second fades. Today it is cut |
| Fluid3DThickSmoke, Smoke | 6 | fluid: 5, Fade out 1 | the same |

**Two samples without a Life Time change as well.** Today a Direct Draw at the root does not hold the effect; from now on an endless one does.

| Sample | Today | Becomes |
| --- | --- | --- |
| ReferenceExplosion | ends with its smoke, by 4 s. Scorch mark and ring go at that moment | both Direct Draws: 4 |
| ReferenceSplash | ends with its drops, by 1.3 s | ripple: 1.3 |

Their particles have random lives, so today's end is a little before these numbers. The same happens to every effect of a user that has a burst and a Direct Draw at the root: it goes on until it gets a Lifetime. The inspector names the Direct Draw, and **the release
notes must say it first**. CpuConstraintClothOnBall also changes, after 600 s. The other samples with a Direct Draw or a fluid at the root emit without end, or live on already.

`LaunchAndBurst` and two projects of `Tests/PastAssets` (`AfterimageGate`, `FeatureScopeLife`) have Life Times too, nine in all. Two more past assets mix Direct Draws with particles at a root that ends and have to be looked at: `CpuTopologyRibbons` and `ReferenceHitImpact`.

## 8. What it costs

Today only Effect nodes and the root ask each step whether they are over. Now every group does, so the question has to be cheap. In this order, and the first yes ends it:

1. Is the scope held until a known time that has not come? One comparison. The time is the latest end of its Direct Draws, its fluids and the GPU bound.
2. Does something endless hold it, or a group inside? A flag and a count. The count changes only when an instance starts or ends. Today `childrenKeep` searches all instances for each scope that asks; with 500 groups that would be 500 × 500.
3. Does a CPU particle live? The number is there.
4. Only then the rest: bursts, Delays, Signals under way.

- **Memory:** the time of point 1 takes the place of `life`. An effect without Direct Draws and fluids has no table.
- **The limit** (user, 2026-12-22): small effects stay within 2 % of the instructions, and memory per host does not grow. Measured with `SmallEffectBenchmarks` and `HostPoolBenchmarks` before and after, 1 and 8 lanes, and two new cases: 500 effects of one short Direct
  Draw, and one effect with 500 running groups.
- **A gain:** an effect with a finite fluid gives its grid back; a forgotten group no longer stays for good.

## 9. Steps

Each is red first: its test is written and fails before the change. Nothing starts before #648 is in, because nodes, operations and package blocks then have one place each.

| | What | What proves it |
| --- | --- | --- |
| **L0** | Lock today's ends: a record of every sample, past asset and fixture with the step of each Destroy, On Destroy and end, 1, 2 and 8 lanes, and the two new benchmark cases | the record itself; it is compared after every step |
| **L1** | The question of section 8 in Core, with counts in place of searches; still only for root and Effect nodes | L0 equal to the byte; instructions not higher |
| **L2** | `"sends"` in the files of the nodes, and the Loop Clock holds | red: an effect with a clock of 2 s and groups of 1 s ends after 1 s |
| **L3** | Table of lifetimes: package, Core, Lifetime of Direct Draw, moment 1 and 2 | red: two Direct Draws of 0.1 s and 0.5 s in one group; a Ribbon card; a wired value, endless, 0 and not a number; a pause; exact end at 30, 60 and 144 frames a second. One picture test in each engine |
| **L4** | Lifetime and Fade out of the fluids, for every way of drawing | red: no source after the end, and half the picture at half the fade; grid back in the pool. All three engines |
| **L5** | The switch for groups, GPU particles waited for, GPU Trails, the end handed down (question 1) | red: a group of GPU particles fires Destroy before they are gone; Finish with an endless group never ends |
| **L6** | Editor: switch, field *Endless*, reasons, Graph problems, preview range, MCP | red: each row of section 5 in a small graph is named |
| **L7** | Files of samples, templates and tests; the three nodes, package fields and checks go | L0 against the tables of section 7: no other difference. A search finds no Life Time |
| **L8** | Manual in both languages, release notes, `root-as-spawnable.md`, `game-api.md` §6, `spawnable-group.md` | documentation checks |
| **L9** | End Current (question 2) | red: a group at a rate, ended by a Signal, keeps its last particles |

L3 to L7 change package and files. They go to main together, so that no main has both rules.

**Where an addition goes afterwards.** A new thing that is drawn without particles: a row of the table. A new node that sends by itself: one word in its file. A new reason to hold a scope: one line in Core's function and one in the editor's.

## 10. Decided here, by recommendation

1. The switch is on for new groups (already in the decision), and a file without the word means on.
2. A running group holds its owner unless it listens to Owner Destroy and has nothing endless in it. Today only a group that leads on or emits without end does. The owner hears Signals longer that way, and the end comes at the same time.
3. Lifetime is read once at the start, also when it is wired.
4. Endless is "no value" in the file and 1,000,000,000 or more on a wire; 0 is over at once.
5. A Direct Draw or fluid cuts the frame at its end; a particle does not.
6. Post process values do not hold a scope.
7. Fade out is 1 s at first and also plays at Finish; Finish waits for it.
8. *Source stops after* stays beside Lifetime.
9. GPU particles are waited for by their bound in every scope, never by reading the card.
10. Things that are off at a quality or a Feature Level still count.
11. A burst on a Signal of the game holds its scope, a group on such a Signal does not: as today at the root.
12. Changed ends are listed in the release notes, with no switch for the old behaviour (user's rule of 2026-12-22).
