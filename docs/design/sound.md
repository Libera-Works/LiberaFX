# Sound: the effect sends Signals, the game plays them (#352)

Decided by the user (2026-12-21): LIBERA FX plays no sound itself. An effect sends Signals; the engine, or a sound
middleware, plays. Volume, priority, number of voices and distance belong to the receiver. LIBERA FX sets no limit on how
many Signals are sent.

Decided by the user (2026-12-23): a sound that goes on gets a start and an end Signal, and both must really arrive. It does
not follow an Output Property. *Why:* the position is there for distance and 3D hearing; the loudness is made even when the
sound is made, and games set the volume of whole groups, not of one sound. Following a value would need a reference that
the effect writes all the time, and that is not started here.

**The principle** (user, 2026-12-23): we are not building a sound player. Writing one is a thought experiment that shows
which API the effect core needs. When the receiver learns reliably *which* effect something came from (an ID or handle), that
should be enough. So whatever this memo adds is public API that a game's own player can use, and every other feature has to
show first that the ID alone is not enough.

How sure each statement is: **[code]** read in this repository or in an engine's source or manual, **[tried]** run,
**[assumed]** neither. Everything without a mark is a proposal. Stage 1 is built (#402), "Pop CPU Particle Event" is gone, stage 2 (#352), stage 4, the sample and the pages are built. Libera Sound (section 3) is not.

## 1. Is one Signal enough?

**Yes, for a Signal sent by the effect, a group, a running instance, or a global one.** [code]

| Question of the receiver | What the event has |
| --- | --- |
| Which sound? | the Signal's name (or its global id) |
| Where? | the Position pin of Output Signal; when it is not connected, the place of the sending instance or effect |
| Anything else? | the Signal's own Value, and every Output Property of the sender by name; not needed for sounds |

| | Position | Property by name |
| --- | --- | --- |
| C interface | `LiberaGameIoEvent.position` | `libera_spawnable_host_game_io_event_property` |
| Unreal | `FLiberaGameIoEvent::Position` (cm, world) | `ULiberaGameIoEventLibrary::GetPropertyFloat` and the other types |
| Unity | `LiberaFxGameIoEvent.Position` | `TryGetProperty` |
| Godot | `LiberaFxGameIoEvent.position` | `get_property` |

So no second kind of event is needed.

**It was not enough for a Signal sent by a particle**, until stage 1 (#402). A particle's Output Signal reaches the graph
around the CPU Particle, and an ordinary Output Signal there sends it to the game. Three things were wrong on that way:

1. **All Signals of one step carried the same values.** [code] The Output Properties of the particle stage are pins of the
   CPU Particle, and each pin holds one value per step: that of the living particle with the highest ID. If 200 sparks hit
   the ground in one step, the game gets 200 events with one position and one strength.
2. **After 4,096 messages in total, the particles went silent.** [tried in part] The messages go into two queues: one for
   the graph and one for the function "Pop CPU Particle Event". When either is full, the message is dropped for both.
   Nothing in the plugins empties the second one by itself. Tried with an existing fixture at the C interface: with a
   reader 0 messages were lost in 121 steps; without one, everything after the first 4,096 was lost, and losses had begun
   by step 10. That the graph gets nothing more either is read in the code; the first test of stage 1 shall show it.
3. **The queue filled mostly with values that nobody asked for.** [code] Each living particle puts one message per Output
   Property into it in each step, whether it sends a Signal or not.

Two limits stay, and the pages must say them: GPU particles cannot send Signals, and a particle's Signal arrives one
simulation step later. [code]

### What stage 1 changed

*A particle's Signal carries the Output Property values of the particle that sent it.*

- No new node, pin or package field. The author connects the particle stage's Output Vector 3 to the Position pin of
  Output Signal, and its Output Float to Value, as they would today.
- Before the graph handles a particle's Signal, the pins of the CPU Particle are set to that particle's values, and what
  depends on them is computed again. A game's Signal with a value already works this way. After the last Signal the pins
  hold the value of the highest ID again, so graphs that only read the pins do not change.
- Property values no longer take a place in the queue: one value per pin and step is kept.
- The Signals for the graph have a list of their own, which grows, because the user decided that we set no limit on sending.
- Effects without particle outputs do nothing new.

A number of one particle must be connected to the Signal's **Value**, not to an Output Property of the effect: Output
Properties are one picture per sender and step, so 200 events of one step share it. [code]

Messages of the very last step are not lost: an effect or an instance waits until they are handed over. [tested] The test
found another fault: when the Life Time of a group's instance was over while its particles still lived and sent, `advance`
failed and the whole effect stopped. Now the graph of such an instance runs on, as for any other late Signal.

**A part that is gone** (decided by the user, 2026-12-23): "Pop CPU Particle Event", in the C interface and all three engines,
with its queue and without a shim. Signals carry their particle's values now, so it did nothing that a Signal does not do
better. The CPU Particle's "Event queue size" only limits the Signals into the particles now, so it is called "Signal queue size".

## 2. The ID and the State Signal

Decided by the user (2026-12-23). Built in Core and the C interface (`StateSignals.h`), not yet in the engines:

- Every Signal carries an ID of the Play.
- The system itself always tells when an effect is **gone**, **hidden**, **shown**, **paused** or **resumed**, whether anything is wired or not, and
  without a node, like the "then" of a spawn. It does so through **one function, State Signal, that gets the type**.
- An Output Signal only goes out. It gets no input with another meaning, so no pin that ends it.
- Fading a sound out is the work of the sound engine.

**The effect ID.** A number that Core gives at each Play. It is never used again in this run of the game, also when the
prepared host is.

- It is on **every** Output Signal and changed Output Property, of the effect itself or global, in the same way in all three
  engines and the C interface.
- The game can ask a playing effect for its ID, and **find the effect by its ID**. Once that Play is over the answer is
  "nothing", also when the same object plays again.

Today every event names the effect *object*. [code] That is not enough: it is the same after a Restart, it is empty once the
object is gone, and then nobody can tell which sounds were its own.

**The instance number.** One playing effect with many group instances is the fast way for many effects (#394). There every
flame has the same effect ID, so each Signal also says which instance sent it: 0 is the effect itself. [proposal]

- Core has such a number already: each instance gets one when it starts, counted over all groups of the effect and not used
  again within the Play (`scopeTag`). [code] The event only has the group's ID and a number that counts within that group;
  a global Signal has neither. [code]
- Put the Output Signal **in the group**: then the number is always there. A Signal that leaves the group by a wire keeps the
  number too, like the values that the group gives with it (game-api.md §8), as long as it goes to the card at once. When it
  waits outside, for example in a Delay, it is the effect's own: 0. With one group in another, the inner instance sent it.
  The number of a particle's Signal is that of the instance its CPU Particle is in. [tested]

**The State Signal.** One event for the whole game: `StateSignal(effect ID, instance, type, reason)`.

| Type | Sent when |
| --- | --- |
| Gone | the Play is over, however it ended; the only type with a reason |
| Hidden, Shown | the effect as a whole stops or starts to be drawn |
| Paused, Resumed | the effect's own time stops or goes on: Pause, or Freeze by game tag |

| Reason of Gone | When |
| --- | --- |
| Ended | it ran out by itself; also after Finish or a Stop with a Signal |
| Stopped | Stop, Force, Restart, another package |
| OwnerGone | the object, the level or the scene goes away |
| Failed | it cannot go on |
| SwitchedOff | only for an instance: quality, distance or the budget stopped it |

- Type and reason are enumerations. A new type later is a new value, not a new function, so a receiver **ignores types it does
  not know**. The page says so, and the reference does it.
- The author's Output Signals keep their own event, which gets the effect ID and the instance number.
- **Only one place for the whole game**, beside the one for global Signals; none on the single component. A receiver that
  cares for one effect compares the ID. A component may be destroyed before its Gone is due, and handlers bound to it would be
  gone too. The place for the whole game does not have this problem.
- Where nobody listens, no event is made.
- No type "started": the author's first Signal brings the ID, and before it the receiver has nothing to do. A sound for the
  start is an Output Signal on On Start.

**When, and in which order.** With the next frame, never inside the game's own call, so the rule in game-api.md 2.6 needs no
exception. It also comes while the effect or the game is paused. The object that advances all effects delivers it. Each engine
has one. The list is in Core: once per frame it looks at each effect that plays, so the result does not depend on threads, and what
ends in a handler comes with the next frame.

*While a level goes away* the receiver has to belong to the game, not to the level. The place for the whole game stays, and the
next frame delivers. In Godot and Unity the object that delivers survives a change of the scene, and runs in a paused game. [code]
In Unreal it did not: what the old level had sent waited until the new level had an effect with a global, and nothing came while
the game was paused, because the engine calls the hook we used only while actors tick. Now the end of every world tick delivers
the rest (test: `Libera.Runtime.Globals`). Within one frame, for one effect:

1. Shown or Hidden, Resumed or Paused: what has changed;
2. the author's Signals, the effect's own and global ones;
3. Gone of instances;
4. Gone of the effect. After it nothing comes with this ID, by either event.

The state is compared once per frame with what was sent last. Hidden set three times gives one Signal, and hidden and shown
again within a frame give none. An effect that starts hidden or paused says so before the author's first Signal. After a
Restart the new ID begins as shown and running, so a state that still holds is sent again. A hidden effect that ends gives
only Gone, and so does one that is hidden and goes in the same frame: nothing is sent about a state that nobody can use.

**What counts as hidden.** One definition for all engines, which Core has already ("draw nothing, by the game or the
budget"). [code]

| | Hidden? |
| --- | --- |
| The game hides the effect, alone or by game tag | yes |
| The game hides the object the effect is on (Unreal: actor or component; Godot: the node or one above it) | yes: the effect is not drawn then. Unity has no such switch for an object: disabling it stops the effect, which is Gone |
| The budget hides **or stops** the whole effect | yes; Shown when it comes back |
| Out of the camera's view, too far away, behind something | no |
| Quality or distance switches single rows off | no, the effect is still there. Instances of a stopped row are Gone with SwitchedOff |
| The game's own pause | no Paused: the game knows, and pauses its sounds by its own rules |

**Group instances** have only Gone, with their number, once for each instance that had sent a Signal: it ran out, was forced
to end (Stopped) or was switched off. An instance inside another one has its own. When the whole effect goes there is only
the one Gone with 0, which stands for everything in it.

- *Cost:* one mark, which fits into free room of the instance's record; the number in the event (8 bytes); one event for each
  instance that sent a Signal. Instances leave a running effect in one function, forced or not. [code] Nothing is measured.
- Unreal and Unity have an event for instances today (`OnHostEvent`, `HostEventReceived`): start, natural end and stop. Godot
  has none. It uses the number that counts within a group and does not tell a forced end from a normal one. [code] It stays
  as it is in this stage.

`Finished(reason)` on the component is planned (game-api.md) and is not raised when the object is destroyed. Gone is the same
news without that gap. Whether both are needed is decided in stage 2, before `Finished` is built. Clips (#370) have reasons
too, but these tell why a section of an *animation* ended.

**Where the author learns about it.** There is no node, and an author can do nothing with it. So one line in the help of the
Output Signal card ("The game also learns by itself when the effect is gone, hidden or paused") and a part on the page *Game
I/O* are enough.

### A sound that goes on

- **One per effect:** the effect sends `Burn` when it starts. The receiver plays a sound and remembers it under the effect ID.
  Gone with this ID stops it. The author wires one Signal, and nothing can be missing.
- **An earlier end:** the author sends a second, ordinary Signal, for example `BurnEnd`. It has the same effect ID.
- **The game stops hard:** it tells its player to stop the sounds of this ID, or leaves it to Gone.
- **The place while it plays:** the receiver finds the effect by its ID and follows it like any other object.
- **One per group instance** (many flames in one playing effect): the same with one Signal at the start of the group.
  **The Output Signal has to be inside the group.** Outside it, a Signal can lose its number (after a Delay, for example), and
  the flames cannot be told apart. The receiver remembers the sound under effect
  ID and instance number, and Gone with both stops it.
- **One per particle:** in the first version there is no sure end, because no message comes when a particle dies (decided by the
  user, 2026-12-23). Short sounds such as hits need none. When the end matters, use a group instance for each; the guide says so.
- **Hidden and paused:** the receiver silences or pauses the sounds of the ID until Shown or Resumed.

### Left out

| Left out | Why | What is missing without it |
| --- | --- | --- |
| An Output Signal that "lasts", with a pin for its end | decided by the user: an output only goes out. Effects and instances end with Gone, others with a second Signal | a sound for each *particle* gets no sure end when its particle dies |
| A number for each single sound, and its position by number | effect ID and instance number tell the sender | following one particle or one instance |
| A fade at the end | decided by the user: the sound engine does it | a possible click in the reference |

### What cannot be guaranteed

The receiver is gone or stopped listening (it then stops its own sounds); the program ends or crashes; a handler that fails.

## 3. Libera Sound, the reference

A small component (Unreal, Unity) or node (Godot) that shows whether the API is enough. It is the same in all three engines and
uses only what a game can use too. A project with its own sound system writes its own and needs nothing of this one.

- A table with two columns: **Signal** (a name of the effect, or a global Signal) and **Sound** (the engine's sound asset).
- Rows with a name hear the effect on the same object; rows with a global Signal hear every effect.
- A Signal plays its sound at the event's position with the engine's own player. It remembers the player under the effect ID and
  the instance number.
- Gone calls its public function **`StopEffect(effect ID, instance = 0)`**, which stops what is remembered: of one
  instance, or with 0 everything of the effect. The game can call it too. When the component goes away, it stops everything it started.
- Hidden **mutes** the sounds of the ID and Shown lets them be heard again. They go on meanwhile, as the simulation of a
  hidden effect does. Stopping and starting again would play a hit a second time. A Signal that comes while the effect is
  hidden starts muted, so the reference remembers which IDs are hidden or paused until they are gone.
- Paused pauses them and Resumed lets them go on. The players of all three engines can mute and pause. [assumed]
- It keeps at most 8 players and then takes the oldest: a constant in the code, not a setting. All Signals still arrive.

It has no volume, pitch, voices, fades, loops or middleware settings. Whether a sound repeats is the engine's own setting;
where the player and not the asset has it (Unity), the reference needs an answer when it is written. [assumed]

## 4. The live preview

No sound plays there. The author should still see that a Signal was sent, because it is otherwise hard to tell "not sent"
from "nobody plays it". Before stage 4 the editor showed no sent Output Signals.

The user's view (2026-12-23): a card that flashes all the time during the preview would be annoying; in a debug mode it is
useful. So the proposal is: **off by default, and nothing flashes in the normal preview.** Only while debugging is switched on
does the Output Signal card flash and show how many it sent since the last restart. This helps every use of Signals, not only
sound. The numbers must come from the engine that shows the preview, so it is a stage of its own, after the State Signal.

**Built** as proposed here, with one difference: the engine always counts, which is one addition for each sent Signal, and the
switch only decides what the editor shows ([preview-report.md](preview-report.md)).

**Where the switch goes.** The Debug panel (*Window → Debug*) is the right place, but the execution debugger in it
(`ExecutionDebugPaneViewModel`) is not the right switch. [code]

- The debugger is not connected to the preview. It opens a local pipe with an invitation that somebody enters in a running
  game, and it works on Windows only.
- It follows one scope, the root or one instance, and the editor reads only the latest visited node. Signals between two
  reads would be missed, so it cannot count.
- It ends as soon as the graph is edited or another document is opened. The preview goes on in both cases.
- The same panel already has a switch of the kind we need: the one for Debug Text and Debug Model
  (`MainViewModel.IncludePreviewDebugDraw`). It is off at every start, is not saved in the project, and is sent to the engine
  with the preview.

Proposal: a second switch beside that one, "Show sent Signals", with the same rules. While it is off the engine counts and
sends nothing for it. While it is on, the counts come back the way the preview's statistics do (`PreviewTelemetryStore`), one
number per Output Signal card. [proposal]

## 5. The other direction

The game measures loudness with its engine's tools and sets an Input Property (for example `Loudness`) each frame, or a
global one for all effects. Nothing new is needed. The page shows one short example per engine.

## 6. Cost, tests, sample, pages

**Cost**, measured on 2026-12-24 on a quiet machine, in the editor's own runtime (`CommentImageSmokeTests
--particle-signal-timings`, middle of 300 steps):

| CPU particles | One step | Reading the events |
|---|---|---|
| 10,000, no output pins | 1.64 ms | 0.00 ms |
| 10,000, a place and a number on output pins, no Signal | 2.35 ms | 0.00 ms |
| 200, the same pins, no Signal | 0.045 ms | 0.00 ms |
| 200, each sends in every step | 0.058 ms | 0.09 ms |
| 2,000, the same pins, no Signal | 0.46 ms | 0.00 ms |
| 2,000, each sends in every step | 0.58 ms | 0.90 ms |

So a Signal costs about 60 ns to send and 450 ns to read. The time to read is that of the C# test program, which makes a
new object for each event; an engine's own code was not measured. The two pins cost 70 ns for each particle in each step, also
when nobody sends: wire only what a Signal needs.

**Tests without a loudspeaker:** they compare what the reference asks the engine to play and stop, not what is heard. How it
sounds is not tested; somebody has to listen once per engine.

**Tests of stage 1:** 200 particles send in one step and arrive as 200 events, each with its own position and value; more
than 4,096 messages without a reader, and Signals still arrive; the same result from the interpreter, blocks and several
threads; pins read without Signals keep today's value.

**Tests of stage 2:** in Core and in each engine, for every way to end (runs out, Finish, Stop with and without a Signal, Force,
Restart, failure, object destroyed, level or scene change, another package, back into a pool): exactly one Gone, after the
last Signal, with the right ID and reason. Also: Restart in the same frame; a handler that stops or destroys the effect; the
ID finds the effect while it plays and nothing afterwards. Hidden, Shown, Paused and Resumed: each change once, in the order of
section 2, also while the game is paused, from the start, over a Restart, and by the budget; none for an effect that leaves
the view, and none before the Gone of the same frame. For instances: runs out, forced, switched off, one inside another, two groups at once, and only one Gone when the whole effect goes.

**Sample:** `SoundSignals`: sparks that send `Hit` with their place and speed, and a flame that sends `Burn` and stops with Gone.

**Pages (EN and JA):** a part in *Game I/O* on the effect ID and the State Signal, with a sound of a flame as the example, then many flames in one
effect with the rule "the Output Signal has to be inside the group" right beside it, and the
loudness example. *SDK and runtime details* said that a full particle queue stops the effect with an error; stage 1 corrects it.

**Unity:** a project can switch the engine's audio module off, so the component goes into its own assembly that is only
compiled when the module is there.

## 7. Stages

Each one can land alone.

1. **A particle's Signal carries its particle's values**, and a full queue no longer silences the graph. Core, tests, the
   corrected pages. Useful without sound: decals, damage, camera shake.
2. **The effect ID, the instance number and the State Signal** (section 2), approved. First the open test of a level that goes
   away, then Core and the C interface, then one engine per landing, with the page. All the rest builds on it, and it is useful without sound.
   *Built on 2026-12-24 for Core and the three engines.*
3. **Libera Sound**, the reference, with the sample. What it turns out to need goes into stage 2's API.
4. **The editor shows sent Signals**, only while its debug switch is on (section 4). *Built.*

## 8. Questions for the user

Decided by the user on 2026-12-23: "Pop CPU Particle Event" goes; Paused and Resumed are types of the State Signal; the long
sound of a single particle has no sure end in the first version; sent Signals are shown in the editor only in a debug mode, off
by default (section 4). No question is open.
