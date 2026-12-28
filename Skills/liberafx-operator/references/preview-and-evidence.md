# Preview and evidence

## Connect an engine

To see the effect in an engine, ask the user to click **Connect to LIBERA FX** (Unreal: **Connect to Libera** in the
LIBERA FX Preview tab; Unity: the LIBERA FX Preview window, which plays the effect in the Scene view; Godot: the
LIBERA FX bottom panel, which plays the effect in the editor's 3D viewport). In Unity and Godot **Place at** puts it
at the world origin or on the selected object. On Windows it finds LIBERA FX on the same PC; elsewhere the user pastes
the invitation from **Window → Preview connections**. Never ask for the invitation or certificate text yourself.

## Play and look

1. Inspect `libera_preview_clients` and choose the intended peer by engine, project and capabilities. If several peers
   are connected, pass `clientId` explicitly. If a peer is stuck, `libera_preview_reconnect` asks only that editor to
   reconnect; confirm the new peer afterwards.
2. Compile when needed: `libera_graph_compile` for the effect package; `libera_graph_compile_spawnable` to inspect
   Signal/Spawnable templates, capture mappings, render configurations and GPU payloads. Unsupported nodes are errors,
   not working runtime features.
3. Control the shared Timeline with `libera_preview_playback`. Its `frame` argument is in frames, not seconds, and is
   clamped to the existing range. Read the returned FPS and range. Do not silently change the user's playback settings
   or leave playback paused without saying so. `loop` / `loopCount` set Loop and the pass count (0 = forever, N = stop
   on the last frame after N passes). A wrap only rewinds the displayed time; effect time (ForwardSeconds) keeps
   running. The first engine to connect starts playback by itself.
4. Read `libera_render_status` (and `gpu_runtime_status` for GPU work): the expected node and asset, program sequence,
   evaluation time, `rendered` state, material values and errors. Allow shaders to compile, but do not wait
   indefinitely.
5. If required, use `libera_preview_watch_values` and `libera_preview_telemetry` for native values, and
   `libera_preview_profile_control` to capture profiles on peers that advertise profiling. Correlate program sequence
   and evaluation time; stale telemetry is not fresh evidence, and an unscoped watch is not proof of a particular
   Spawnable instance.
6. Inspect the actual engine viewport or an authorized engine-side capture. Render feedback confirms application, not
   pixel visibility. If viewport inspection is unavailable, say so and ask the user to confirm.
- **Preview pictures** (#354): `libera_preview_pictures` lets you see a short effect. A connected engine plays the
  previewed effect in a world of its own (grey background, `seed`, `camera` and `target` in metres, FOV 45°) and
  returns one sheet of pictures at `times` (seconds, whole steps of 1/60 s, up to 16, up to 30 s; `size` 64-512). Look
  at it after every change of a hit, a flash or an explosion; `compare: true` puts the pictures of the call before
  above the new ones. `ended` tells which pictures are after the end. Grey shows black smoke, which a dark background
  hides. Not every engine can do it: the call says so.

## Range and motion of the preview

- **Preview range** (#178, effect root only): `libera_preview_range` reads it; `mode: "auto"` (default) plays until
  the effect ends, then starts over. The editor measures the length on the native runtime (root finished, with
  AutoDestroyWhenIdle forced on: that flag only decides engine destruction). GPU particles end at last spawn + the
  longest constant-bounded Lifetime.
- Endless (`endless: true`, no wrap, `length.reason` says why): no end within 60 s (continuous emitter, root Draw,
  Signal wait), GPU fluids, GPU particles at a rate or with an unbounded Lifetime.
- `mode: "custom"` with `start`/`end` seconds saves the range in the .lfxproj (undoable) so everyone who opens the
  file gets it. Prefer Auto; set a custom range only when the user asks for one or for GPU/endless effects. The range
  is preview only: it never changes the runtime lifetime.
- **Preview motion** (#179, effect root only): `libera_preview_motion` reads and sets how the engine previews move the
  effect's owner (it reaches the effect only through its Owner Matrix). `kind`: `stationary` (default), `circle` /
  `sphere` (`radius` m, `speed` rad/s), `drag` (the user drags on the motion pad; `release` `stay`/`return`;
  `dragX`/`dragY`/`dragZ` move the owner now, live, not saved), `path` (`points` [[x,y,z],...] m, Catmull-Rom,
  `pathSpeed` m/s, `pathEnd` `loop` closes the path / `pingPong`, `pathOrient` faces along the path), `scatter`
  (`scatterCount` 1-64 copies of the same effect at random places inside ±`scatterSize` [x,y,z] m, `scatterYaw` random
  turn around Y, `scatterSeed`; re-drawn every loop; each copy is its own instance, and all instances step together in
  the engine's shared effect world, so they write to and read from World Fields together like game instances), `graph`
  (#187, the Motion graph; `scatterCount` copies).
- `graph` makes the graph when there is none and returns `graphNodeId`: enter that node and edit it with the ordinary
  node tools. **Preview Copy** gives `index`, `count`, `loop`, `seed`; Time is the timeline; wire a matrix into Render
  Output's `matrix`. Random nodes without a wired Seed draw per copy and loop. Only pure value nodes (no Signals,
  Previous Value, Loop Clock, Game I/O). `asGraph` true turns circle / sphere / scatter into the graph. `problem` says
  why a graph cannot run.
- Use Preview motion to check Spawn per Unit Distance, Inherit Velocity, trails, many copies at once and field
  interaction between copies (overlapping wind adds up). Saved in the .lfxproj (undoable), never in a package; the
  result has `offset` and the `instances` owner matrices (row-major, column vectors, effect space).

## Write pictures

- **Pictures of a fluid or a texture** (#400, #425): `libera_write_pictures` (`nodeId` of a Fluid 2D, a Fluid 3D or a
  Procedural Texture) writes one PNG sheet or one PNG per frame, with transparency, so that a light sprite can take
  its place. A connected engine draws a fluid alone: `start` skips the time in which the box fills, `loop` is only for
  a fluid that keeps going, and the sprite is `widthMetres` x `heightMetres` large. The editor draws a texture itself;
  frame k of n shows `start` + k x `seconds` / n. Multiply the sprite's color by the returned `brightness`. Hand-drawn
  timing: take the returned `spriteData`, set the order and `durationFrames` of its frames, use the cell `Dark` for a
  frame that shows nothing, and put it into the Sprite renderer. `folder` (a full path) is required each time: ask the
  user where the pictures belong. Nothing is imported: the user imports the PNG and names the texture. The other
  settings stay with the card: `nodeId`, `folder` and `replace` write a changed card again.
