# Sound: the effect sends Signals, the game plays them (#352)

Decided by the user (2026-12-21): LIBERA FX plays no sound itself. An effect sends Signals; the engine, or a sound
middleware, plays. Volume, priority, number of voices and distance belong to the receiver. LIBERA FX sets no limit on how
many Signals are sent.

How sure each statement is: **[code]** read in this repository or in an engine's source or manual, **[tried]** run,
**[assumed]** neither. Everything without a mark is a proposal. Nothing in this memo is built yet.

## 1. Is one Signal enough?

**Yes, for a Signal sent by the effect, a group, a running instance, or a global one.** [code]

| Question of the receiver | What the event has |
| --- | --- |
| Which sound? | the Signal's name (or its global id) |
| Where? | the Position pin of Output Signal; when it is not connected, the place of the sending instance or effect |
| How strong? | the Signal's own Value, and every Output Property of the sender by name |

| | Position | Property by name |
| --- | --- | --- |
| C interface | `LiberaGameIoEvent.position` | `libera_spawnable_host_game_io_event_property` |
| Unreal | `FLiberaGameIoEvent::Position` (cm, world) | `ULiberaGameIoEventLibrary::GetPropertyFloat` and the other types |
| Unity | `LiberaFxGameIoEvent.Position` | `TryGetProperty` |
| Godot | `LiberaFxGameIoEvent.position` | `get_property` |

So no second kind of event is needed.

**Not for a Signal sent by a particle.** A particle's Output Signal reaches the graph around the CPU Particle, and an
ordinary Output Signal there sends it to the game. Three things are wrong on that way:

1. **All Signals of one step carry the same values.** [code] The Output Properties of the particle stage are pins of the
   CPU Particle, and each pin holds one value per step: that of the living particle with the highest ID. If 200 sparks hit
   the ground in one step, the game gets 200 events with one position and one strength.
2. **After 4,096 messages in total, the particles go silent.** [tried in part] The messages go into two queues: one for
   the graph and one for the function "Pop CPU Particle Event". When either is full, the message is dropped for both.
   Nothing in the plugins empties the second one by itself. Tried with an existing fixture at the C interface: with a
   reader 0 messages were lost in 121 steps; without one, everything after the first 4,096 was lost, and losses had begun
   by step 10. That the graph gets nothing more either is read in the code; the first test of stage 1 shall show it.
3. **The queue fills mostly with values that nobody asked for.** [code] Each living particle puts one message per Output
   Property into it in each step, whether it sends a Signal or not.

Two limits stay, and the pages must say them: GPU particles cannot send Signals, and a particle's Signal arrives one
simulation step later. [code]

### The smallest change

*A particle's Signal carries the Output Property values of the particle that sent it.*

- No new node, pin or package field. The author connects the particle stage's Output Vector 3 to the Position pin of
  Output Signal, and its Output Float to Value, as they would today.
- Before the graph handles a particle's Signal, the pins of the CPU Particle are set to that particle's values, and what
  depends on them is computed again. A game's Signal with a value already works this way. After the last Signal the pins
  hold the value of the highest ID again, so graphs that only read the pins do not change.
- Property values no longer take a place in the queue: one value per pin and step is kept.
- The queue for the graph is separate from the one for "Pop CPU Particle Event". A full second queue drops and counts
  there only. The queue for the graph grows, because the user decided that we set no limit on sending.
- Effects without particle outputs do nothing new.

Strength must be connected to the Signal's **Value**, not to an Output Property of the effect: Output Properties are one
picture per sender and step, so 200 events of one step share it. [code] Value can hold up to a matrix; one number is
enough for a sound.

Open until tested: whether messages of an instance's very last step are lost when the instance ends in that step. [assumed]

**A part that could go:** "Pop CPU Particle Event" (C interface and three engines). When Signals carry their particle's
values, it does nothing that a Signal does not do better. Question 1 below.

## 2. The receiver

One component (Unreal, Unity) or node (Godot) named **Libera Sound**. It holds a table and is set up without programming.

| Column | Meaning |
| --- | --- |
| Signal | the name of a Signal of the effect, or a global Signal from the project's list |
| Sound | the engine's own sound asset |
| Sound Name | free text for a middleware; the built-in player ignores it |
| Volume | a fixed number, the Signal's Value, or an Output Property by name |
| Pitch | the same choice |

The place is always the event's position. Attenuation, buses and random variants belong to the engine's sound asset and
player settings, so the table has no columns for them.

*Which effects it hears.* Rows with a name hear the effect on the same object, or one that is assigned. Rows with a global
Signal hear every effect of the game. One Libera Sound in a level therefore also covers effects that game code spawns and
that have no component of their own.

*The open end.* The component builds a finished call and hands it to one function, which the project may override:

`Play(sound, soundName, position, volume, pitch, event)`

The built-in version plays with the engine. A middleware needs one small class with this one function. This is a
Blueprint event in Unreal, a virtual method in Unity and an overridable method in Godot, as with clips.

### 200 events in one frame

LIBERA FX hands over all 200. What is heard is the receiver's setting:

- **Unreal:** each is played at its place; the sound's concurrency asset decides how many are heard and which one stops.
  Sounds out of range are skipped, and nothing plays on a dedicated server. [code: engine source]
- **Unity:** one Audio Source has one place, so the component keeps a few. The project's voice settings and the source's
  priority decide what is heard, but there is no maximum per sound. [code: manual]
- **Godot:** one player node has one place, so the component keeps a few here too. `max_polyphony` counts the sounds of
  one node only. [code: manual]

Unity and Godot therefore need one more column, **Voices** (default 8): how many players the row keeps. The next sound
takes the oldest one. This is no limit on sending: an overridden `Play` still gets all 200. Unreal has no such column,
because its concurrency asset does this already. Question 3.

## 3. A sound that goes on

A flame, an engine, a beam. Proposal: **do not send start and end. Say the state with an Output Property.**

A row can be set to **Loop**. It then has no Signal, and its Volume names an Output Property:

- Volume above 0 while the effect plays: the sound plays. Volume, pitch and place are followed each frame.
- Volume 0, or the effect has stopped, failed or been destroyed: the sound fades out (**Fade Out**, seconds) and ends.

The component compares what should sound with what does sound, so no message can be missing. With a start and an end Signal
the end would be missing in the cases that matter: Stop sends no Signal [code], and a destroyed effect answers nothing.

| Case | What happens |
| --- | --- |
| The effect loops | the sound goes on; the author's curve on the property shapes it |
| Stop, destroy, failure | fade out; the component needs no answer from the effect |
| Pause | the sound pauses and goes on with the effect |
| Hidden, or outside the view | simulation and Signals go on [code], so the sound does too; the game mutes if it wants to |
| Stopped by the effect budget | held particles send nothing [code]; a Loop row follows its property's last value |
| Server without graphics | effects send Signals [code]; values read back from the GPU stay empty; the component plays nothing |

*Limit:* an Output Property inside a Spawnable Group shows the youngest running instance. [code] One loop per effect works;
one loop per rocket needs the Output Properties of each instance and is a later step.

`Play` handles one-shots only. A Loop row needs a second function, `Follow(row, playing, position, volume, pitch)`, that a
middleware overrides in the same way.

## 4. The live preview

No sound plays there. The author should still see that a Signal was sent, because it is otherwise hard to tell "not sent"
from "nobody plays it". Today the editor shows no sent Output Signals. [code: a search found no use]

Proposal: the Output Signal card flashes and shows how many it sent since the last restart. This helps every use of
Signals, not only sound. The numbers must come from the engine that shows the preview, so it is a stage of its own.

## 5. The other direction

The game measures loudness with its engine's tools and sets an Input Property (for example `Loudness`) each frame, or a
global one for all effects. Nothing new is needed. The page shows one short example per engine.

## 6. Cost, tests, sample, pages

**Cost to measure:** a CPU Particle with 10,000 particles and Output Properties but no Signals (should get cheaper: fewer
messages); 200 and 2,000 Signals in one step, sending and receiving apart. No numbers exist yet.

**Tests without a loudspeaker:** they compare the finished calls, not what is heard. A recording version of `Play` writes
down sound name, position, volume and pitch, and the three engines are checked against one shared list of expected calls.
Unreal runs with sound switched off, Unity without graphics, Godot headless. One test per engine checks that the built-in
player asks the engine to play the right asset. How it sounds is not tested; somebody has to listen once per engine.

**Tests of stage 1:** 200 particles send in one step and arrive as 200 events, each with its own position and value; more
than 4,096 messages without a reader, and Signals still arrive; the same result from the interpreter, blocks and several
threads; pins read without Signals keep today's value.

**Sample:** sparks that send `Hit` with place and speed, and a flame with the Output Property `Burn`.

**Pages (EN and JA):** a part "Sound" in *Game I/O* with the table, a Loop row, a middleware class and the loudness
example. *SDK and runtime details* still says that a full particle queue stops the effect with an error; the code drops
and counts. [code] Stage 1 corrects it.

**Unity:** a project can switch the engine's audio module off, so the component goes into its own assembly that is only
compiled when the module is there.

## 7. Stages

Each one can land alone.

1. **A particle's Signal carries its particle's values**, and a full queue no longer silences the graph. Core, tests, the
   corrected pages. Useful without sound: decals, damage, camera shake.
2. **Libera Sound with one-shot rows**, one engine per landing, with the page and the sample's `Hit`.
3. **Loop rows**, one engine per landing, with the sample's `Burn`.
4. **The editor shows sent Signals.**
5. Later, if asked for: one loop per running instance.

## 8. Questions for the user

1. **May "Pop CPU Particle Event" go, in the C interface and all three engines?** Recommended: yes, together with stage 1
   or right after it. Signals then do the same with less for the project to write, and unused public parts are to go before
   the release candidate. Until the answer it stays, separate from the graph's queue.
2. **A sound that goes on follows an Output Property instead of a start and an end Signal?** Recommended: yes. An end can
   get lost; a state cannot.
3. **A column "Voices" in Unity and Godot, where the oldest sound gives way?** Recommended: yes, default 8. Without it, 200
   hits need 200 players. It belongs to the receiver and limits no sending.
4. **One component for both the effect's own and the global Signals, named Libera Sound?** Recommended: yes. Two would have
   the same table.
5. **A hidden effect keeps its sound, a paused one pauses it?** Recommended: yes. Hiding is about the picture, pausing is
   about time.
6. **Show sent Signals on the card in the editor?** Recommended: yes, as its own stage after the sound works.
