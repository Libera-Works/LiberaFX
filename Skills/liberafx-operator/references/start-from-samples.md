# Start from what already works

Before building from scratch, prefer the generators. Each appends to the active document as undoable edits and leaves
existing nodes alone.

## Generators

- `libera_create_particle_sample`: complete CPU/GPU particle, Point Set, topology/ribbon, Fluid 2D and Fluid 3D
  samples, including their World Field, World Topology and Attribute graphs. Read the tool description for the current
  style list; `CpuFountain` is the simple starter. The `Reference*` styles (fire, smoke, sparks, explosion, hit
  impact, muzzle flash, magic circle, rain and snow, portal, trail, landing dust, water splash, aura, beam, toon
  flame, magic fire) use the Effect Graph only and show how modules from other tools are built from nodes. For a user
  coming from Niagara, VFX Graph, Unity's Particle System or Godot, read `moving-from-niagara.md`,
  `moving-from-vfx-graph.md`, `moving-from-shuriken.md` or `moving-from-godot.md` with `libera_docs_read`.
- `libera_create_game_effect`: simple building blocks, not a finished look; for that use a sample such as
  `HitMarkBasic` or `ReferenceExplosion` (hit impact, slash, fire, magic circle, explosion, rain, snow, lightning and
  others).
- `libera_create_effect_sample`: small render samples (color box, sprite, sprite animation, hitmark) driven by actual
  engine assets.
- `libera_graph_list_modules` and `libera_graph_insert_module`: standard group modules; which ones there are stands in
  [particles](particles.md#standard-modules).

Read the result afterwards and explain what was added in terms of the parts of an effect (`SKILL.md`).

## Looks to start from

- Hit marks (#354): start from `HitMarkBasic`, `HitMarkFire` (torn flames, black smoke) or `HitMarkCritical` (broken
  ring, long cross). Keep their clock: core and light at 0 s, largest at 0.05 s, empty middle at 0.1 s, body gone at
  0.2 s, one afterglow until 0.5 s. Change the colours in Color over Life; the fire's are in the Color Ramp of its
  material. Look at them with `libera_preview_pictures`.
- A flame of darkness that burns in one place (#357; not a natural fire): start from `DarkFlame` (soft) or `ToonFlame`
  (flat colours). One Procedural Texture draws the flame, a second, simpler one the small flames. Change the Color
  Ramp first: the shape stays. `DarkFlame` has its small flames in two layers with the same settings (behind and in
  front of the large flame): change both in the same way.
- A stream of fire (#357): start from `FireBreath`. It points along +Z and burns until the game calls Finish. The
  flames share one baked noise; each particle reads its own part and its age eats it (`Eaten by age`), so nothing
  fades.
- A lightning strike (#357): start from `LightningStrike` (realistic), `LightningStrikeToon` (painted, violet with a
  soft light) or `LightningStrikeInk` (the same painted strike, light blue with a dark line). A painted one keeps one
  of four drawn shapes (`Bolt lines`, a Distance to Lines) and blinks in it: `Time sheet` says which drawing is on in
  each 24th of a second (0 dark, 5 and later vanishing). Its input `Flicker` is on at first: let players who cannot
  take flashes turn it off.
- Drones, logos and letters that turn into each other: [point-sets](point-sets.md#shape-to-shape).
- Weather around the player: [placement-and-cameras](placement-and-cameras.md#weather-near-the-player).
