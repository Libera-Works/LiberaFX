# Draw order, quality and LOD

- **Draw order** (#130, docs `draw-order.md`): inside a scope (the effect root, or each Spawnable Group) renderer
  cards draw in **Draw Stack** order: first = behind. Sections: one per **Sort Group** under the Framebuffer, one per
  Render Texture slot. Read it with `libera_draw_order`; reorder with `libera_draw_order_move` (rendererId, index,
  optional groupIndex; never across scopes or Targets); edit groups with `libera_draw_order_groups` (add / rename /
  globalOrder / remove; scopeId omitted = effect root). A Sort Group's **Global Order** (−128..127) sorts the whole
  group against other effects, higher in front. Storage: each renderer's hidden `sortGroup` (group name, `''` = first
  group; unknown = first) and `sortOrder` (int, lower first); the root's groups are saved with the document, a
  Spawnable Group's in its hidden `sortGroups`. New renderers are appended (max + 1 of their section). In the engine
  every scope sorts from the effect owner's position, 1 mm per stack place, Global Order = engine priority; engines
  that do not apply it yet are listed in docs `engine-differences.md`.
- **Quality and LOD** (#146/#185/#247, docs `quality-lod.md`): which renderer cards draw at each quality tier (0..4,
  passed by the game; the engine's own setting is never read) and camera distance. One table for the whole effect:
  rows are draws (CPU Particle / GPU Particle / Direct Draw) with their cards, and Spawnable Groups with their rows.
- Per row and tier: `all`, LOD indices, or `never` (new rows: all everywhere). A row draws only where every row above
  it draws (parent rule; edits under an off parent are refused).
- One set of LOD bands per tier for the effect (increasing metres; LOD i = nearer than bands[i]; beyond the last only
  `all` rows draw) from a project preset (`presetId`, baked at compile, missing preset → saved copy + note) or custom,
  and one `hysteresis` (0..0.5); no bands (default) = every distance; each Spawnable instance measures from its own
  position.
- An Effect node row plays its own effect's bands (all / never only; inner rows read-only).
- Each camera draws its own LOD; the simulation is untouched, except rows with When off = Stop (#231: Spawnable Group
  and CPU / GPU Particle rows, hidden `whenOff` "stop"): at the quality tiers where they are off their simulation
  stops (particles/instances end, spawns dropped) and resumes empty, no catch-up; LOD distances never stop. No
  per-tier spawn amount (#232 closed): make one system per tier set to Stop instead. Cards off at the tier or in every
  camera's band are not built (#236, state `off (quality/LOD)`).
- #249 LOD Fade: a Render Graph LOD Fade node (Fade, Progress, Direction) makes a draw that turns off/on at a border
  keep drawing through the effect's transition window (`transition` seconds, default 0.5, 0 = instant) and fade;
  graphs without it switch at once. Each view (split screen) reads its own value (the card is built once more per
  group of views only while they disagree). Decals do not fade (they read 1 and switch at once); ribbons read the
  strongest view's value. Project default: `libera_quality_settings` action `transition`.
- Read/edit Quality and LOD with `libera_quality_lod` (action read / hysteresis / transition / preset / bands /
  membership with `nodeId` / whenOff with `nodeId` + membership "stop"|"hide"; band edits keep each row on its
  distances); project tier names, default tier, LOD presets and LOD transition (the window effects use unless they set
  their own; `transition` with seconds) with `libera_quality_settings`.
- Budget (#233) is opt-in, unlimited by default: the effect's group / priority / whenOver (hide|stop|never) with
  `libera_quality_lod` action budget, the project's group names with `libera_quality_settings` action budgetGroups;
  the numbers (number or `unlimited`) live in the game's `.lfxprofile` (`budgetEffects`, `maxCpuParticles`,
  `maxGpuParticles`, `[budget.<Group>]`).
- Storage: hidden `drawLevels` (`""` or a 5-entry JSON array) on cards, draws and Spawnable Groups; root `LodLevels`;
  an Effect node copy's derived `lodLevels`.
- Cards under a Render Texture target draw into the slot while any camera's band draws them (slots are not per
  camera). The timeline's LOD distance field previews a fixed distance in every connected engine (Auto = each camera's
  own); Godot reserves visual layers per camera (`libera_fx/lod/first_view_layer`, `libera_fx/lod/view_layer_count`).
- When a value may drop on weaker hardware, prefer **Scalability** (`Scalability`, group Logic; parameters `low`
  `medium` `high` `ultra` `cinematic`) over lowering it for everyone: the value follows the quality tier the game
  passes to LIBERA FX, live (High until the game provides one; engine quality settings are never read; the project may
  rename the five slots, the runtime only uses 0-4). **Quality Tier** (`QualityTier`) outputs 0 Low … 4 Cinematic. In
  GPU Particle Spawn/Update kernels use the GPU op `Scalability` (no inputs, `value` = the five tier values; DSL
  `scalability(0.25, 0.5, 1, 1, 1)`) and the `qualityTier` uniform. Both also work in CPU and GPU Render Graphs (same
  live tier); Custom Topology rule graphs do not take them. Platform limits (effects, memory, particle counts) belong
  to the game's `.lfxprofile`, not the effect. CPU spawns beyond capacity are dropped and counted, not errors
  (docs/site/scalability.md).
- Do not add visibility or distance switches to save drawing work: the engines already skip the render data of
  renderer cards no camera drew for 2 frames (the simulation keeps running; one frame in 8 still builds; slot draws,
  ribbons, fluids and debug draws always build; GPU cards only with Fixed bounds). The first frame back may show the
  last built data. Give GPU cards a Fixed bounds box when they should be skippable
  (docs/site/scalability.md#unseen-draws).
