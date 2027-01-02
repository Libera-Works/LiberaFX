# Time, Signals and lifetime

## Curves, keys and clocks

- Time: `libera_graph_set_curve` replaces F-Curve keys (seconds, slopes per second); `libera_graph_set_signal_keys`
  replaces timeline keys on a Signal entry. Runtime keys are relative to the owning scope's start. The node Time, and
  an F-Curve without a wire, give the seconds of the effect or Spawnable instance everywhere, also in a particle's
  Spawn and Update. For a curve over a particle's life wire Particle Age (seconds) or Normalize Age (0-1) into its
  Time.
- Time is exact (ticks): Delay / timeline keys / Life Time of whole frames end on that frame after any play length;
  absolute effect time read as float coarsens (~8 ms a day in), so prefer age / phase time.
- Play runs a **start step** (time 0, delta 0) in every engine: a burst at time 0 is born at Play on CPU and GPU and
  has not moved yet; frame N after Play shows N frame deltas of motion (Unreal, Unity and Godot alike, #224). When a
  user sees a burst "one frame late" or "already moved" in one engine, that is a bug. See
  time-and-determinism.md#start-step.

## Signals with a value

Signals with a value (#196): Input Signal / Output Signal and Instance Input / Output Signal have **valueType** (0
None, 1 Float, 2 Vector2, 3 Vector3, 4 Vector4, 5 Color, 6 Matrix, 7 World Position; note: not the property indices).
A valued Input Signal gets a **value** output pin: each firing writes its value before Then runs, so wire Value into
the Spawn Input of the Spawnable that Then spawns when every spawn needs its own value (two hits in one frame).

A valued Output Signal gets a **value** input pin and its events carry it. Use a property when only the latest state
matters. An Input Property's **initialValue** (its own type; none for Matrix or a global property) is what the preview
and the game start with, until the game sets one; cards that share a name need the same one.

A Signal's preview keys use **previewValue** (Vector4). The game must fire with exactly the type's value count; 256
valued firings per frame unless the platform profile's `signalValuesPerFrame` (1-65536) sets another limit; one more
returns QueueRejected and is counted (`signalValueRejects`, limit game-signal-values-per-frame).

In the live preview (#263) the engine sends the count to the editor, which shows a warning in the status bar and in
Preview Connections; `libera_preview_clients` returns it per peer (`statistics`, `statisticsWarning`).

Sample `SoundSignals`: a spark's hit with place and speed, and a flame's start; the game plays the sounds.

## End an effect

Ending an effect (#290): the game calls `Finish(seconds)` (stops emission, lets the rest end, at the latest after the
seconds; without them it waits until all has ended; Owner Destroy and On Destroy fire, 0 seconds included) or `Stop`
(gone at once, neither fires).

To fade out, wire **Finish State** (Is Finishing, Time Since Finish, Progress 0-1; CPU and GPU stages, Render Graphs)
into a Render Graph's alpha as 1 - Progress. After Finish nothing new is born at the root, event bursts included; for
an ending that plays something (a hit, an explosion) wire an **Input Signal** that ends the loop and spawns the ending
instead (signals-and-lifecycle, "Ending an effect with a Signal").

GPU particles at the root are waited for as long as their Lifetime allows; `libera_graph_compile_spawnable` returns
that as `rootGpuLifetime`. When it is not known, give Finish a time and turn `AutoDestroyWhenIdle` off.

- **When life ends** (#465, node parameter `whenLifeEnds` of a CPU or GPU Particle): 0 disappear (default), 1 stay
  until the effect ends. For something that opens and then stands, use 1 with the Lifetime of the opening, never a
  Lifetime of 1e6 s. The Age stops at `ageStopsAt` (0 to 1, default 1) x Lifetime, so drive a movement that never ends
  by Time, not by Age. Finish, a Life Time or the end of the Spawnable instance plays the rest of the life; Stop
  removes at once. See cpu-particles.md#stay.

## Many hits from one effect

Emit without new effects (#257): for hits, shots and enemy moves build a *launcher*: one effect placed once,
`AutoDestroyWhenIdle` false (the inspector's Effect lifetime card; the root page's Effect card then shows "Waits for
signals"), one valued Input Signal per variant whose Then spawns a Spawnable Group and whose Value feeds that group's
Spawn Input. Never suggest creating an effect per hit. Raise Max Active Per Template for many live instances. For
hundreds of game-owned objects (bullets) send points to an External Points slot and let particle n follow point n − 1
(Particle IDs start at 1). Samples `ElementHits`, `BulletHell`; docs emit-without-new-effects. The place of each
instance goes into the **Instance Matrix** pin of its group
([placement-and-cameras](placement-and-cameras.md#owner-matrix-and-instance-matrix)). A sibling spawned by Destroy
(natural) gets its anchor from the ending instance's **Group Output (Matrix)** wired into its Instance Matrix pin
(#273; sample Fireworks: launch end point → burst).

## Fixed Step, seed and Game Tags

- **Fixed Step** (#147, effect root only, off by default): `libera_fixed_step` reads it, or sets `rate` 0 / 30 / 60 /
  120 Hz and `maxSteps` 1-16 (default 4), undoable. On: the whole simulation (CPU particles, topologies, constraints,
  World Field, effect graph, Signals, timeline, spawns; in the engines also GPU particles and fluids, once per step)
  runs whole steps of 1/rate s of effect time, so it looks the same at any frame rate; a frame needing more than
  maxSteps drops the rest of its time. Drawing is interpolated between the last two steps (#250: smooth at any display
  rate, one step of delay; the game can turn it off per effect to draw the last step).
- #283: an effect attached to a moving owner (Draw Matrix = Owner Matrix, or Owner Matrix in a Matrix Multiply /
  Transform Parent) is drawn at the owner's present pose every frame; particles emitted at the owner in world space
  are placed once per step, so for a fast owner draw them in the owner's space or raise the rate.
- The timeline's **Game FPS** previews the effect at a game frame rate (e.g. 30). Suggest it for effects that must
  match across frame rates (gameplay-visible, cutscenes). See time-and-determinism.md#fixed-step.
- **Use Seed** (#416, effect root only): `libera_seed` reads or sets where the random numbers of a play come from
  (undoable). `from=fixed` with `seed` (0-4294967295; the default, 0): every play looks the same; use it for cutscenes
  and hand-tuned looks, and try other numbers for other looks. `from=shared`: the next seed of the running game; use
  it for gameplay effects that should vary (hits, explosions): a replay repeats them. `from=trulyRandom`: menus and
  decoration only, a replay does not repeat it. Spawned instances get seeds of their own made from the play's. A
  placed effect's Override Seed wins. See time-and-determinism.md#seeds.
- A CPU or GPU Particle has its own choice of seed: node parameter `seedFrom`, 0 follows the effect (default), 1
  always the same (only its `seed` counts), 2 truly random at every play. Its Emission follows it. Systems with the
  same `seed` and `seedFrom` draw the same numbers; the editor gives a new system a free `seed`. With 2, whatever
  reads the system's particles or Signals varies too.
- A Spawnable Group or Effect node has the same `seedFrom` and `seed`: 1 makes all its copies alike.
- A Random node has `seedFrom` too: 0 as what it is in (default), 1 always the same, 2 truly random, 3 shared (game).
  Not in a Render Graph, Custom Topology or Point Attributes: there pass the number on as an attribute. For another
  noise pattern at each play, wire a Random Int into the Seed of the noise.
- A Random node's **Node Seed** (0-65535, `nodeSeed`) gives that node its own sequence. See gpu-particles.md#random.
- **Game Tags** (#289, effect root only): `libera_game_tags` reads them; `tags` (comma or new-line separated free
  text, up to 64, each 1-255 bytes) sets them as one undo step; an empty string clears them. Game tags are the team's
  game rules (the game hides, freezes, stops or finds effects by them at run time); they are never effect tags and
  never take part in Fields. Do not invent a tag list: ask the user for the team's names. See game-tags.md.
