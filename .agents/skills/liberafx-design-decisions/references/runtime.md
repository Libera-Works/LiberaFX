# Runtime and speed decisions

## Optimizations (#270)

- **No hidden fast paths** (2026-12-16). Every speed-up must help every node and every way of building a graph equally. Not allowed: superinstructions or fused macro ops for particular node patterns, per-effect generated C++, JIT (consoles and iOS forbid it). *Why:* hidden fast paths turn into folklore ("don't use that node") and bloat the VM.
- **Allowed and preferred**: converter-wide optimizations (constant folding, propagation, CSE, dead code, attribute-load merging, register allocation) in a converter-internal IR that is not stored in `.lfxp`; constant folding uses the native Core over the C ABI so it gives the runtime's exact bits; wider SIMD batches; batching across instances and effects; cost shown in statistics instead of advice about nodes to avoid.
- **Instruction fusion only in the uniform form** (2026-12-17): run consecutive per-particle instructions tile by tile (about 8–32 particles) so intermediates stay in registers / L1. No new instructions, no bytecode or ABI change, the same for every op. *Why:* a general tool cannot know which patterns its users build.
- **Measure before building**: the share of dispatch, arithmetic and memory per particle, and how many instructions an IR pass would remove, come before the IR or fusion work.
- **Unused calculations that may raise an error stay** (#270 pass 2, 2026-12-18): the IR removes an unread result only when its operation cannot stop evaluation (moves, widening, masks, matrix rows); an unread divide or anything that may become non-finite keeps running. *Why:* errors stay exactly where they were, and the gain would be about 0.5 % of instructions.
- **IR passes run on distribution CPU particle stages only, for now** (#270, 2026-12-18): not on root / child Effect Graph or Render Graph programs, whose parameters games edit by node and whose values the host reads by node. *Why:* merging or dropping a node there would drop its parameter record. Instead each instance runs the nodes that only read constants once and again after a parameter write (#297, docs/design/vm-speed.md): a write appears at the next evaluation, never earlier.
- **Converter IR: build all four passes** (2026-12-18), in the order of docs/design/vm-speed.md: (1) merge repeated attribute reads, (2) remove unused results and share common values, (3) column allocation, (4) constant folding through Core. Each pass lands on its own with bit identity and ms per frame; a pass that shows no gain stops there. Passes 1–3 start now inside today's CPU converter (#291 moves the files when it renames); pass 4 waits for #291's C ABI fold. *Why:* 1–3 stay inside the converter; 4 depends on the shared-contracts work.
- **Node bodies are sped up too** (#292, 2026-12-18): 91 % of sample particle value time is node calls (World Field 52 %, Curl Noise 8 %), which the IR cannot reach. Faster implementations of a node are allowed (they help every graph that uses it); bits, determinism (#144) and CPU/GPU identity stay. *Why:* the largest cost is there, and it is not a hidden fast path.
- **F-Curves become tables at convert time** (2026-12-17): 8 / 16 / 24-bit samples, default 512 samples × 16 bit, exact integer interpolation so CPU and GPU give the same bits. Step keys snap to the nearest sample edge with a per-sample hold marker (no in-between values across a jump). Settings: the effect's Advanced card (default) with a per-node Advanced override; off = exact keys.

## Shared contracts and one implementation (#291, design: `docs/design/shared-contracts.md`)

- **C# never re-implements a value computation** (2026-12-17). When C# needs a value the runtime would compute (constant folding, preview, validation, twin tests), it calls the native Core over the C ABI. C# keeps only code emission (lowering to HLSL and other targets). *Why:* two implementations of the same math drift apart, and digest twin tests only catch part of it. This widens the constant-folding rule above to every value computation.
- **One definition, generated declarations**: operators, types, layouts and limits are written once (feature-block definition → generated C++ headers, C ABI declarations, C# tables, engine and shader declarations). Parts not generated are cross-checked in CI (offset, stride, enum values, limits).
- **The command-line converter ships and loads Core (user 2026-12-18)**: `Tools/Converter` always has `liberafx_native` beside it and loads it, as the editor does (one build rule, `Tools/Packaging/Native/LiberaFxNative.targets`: CMake build, then copy; the release archive's `Converter` folder holds the library). Why: C# computes no values (rule above), so F-Curve tables and the #270 constant folding come from Core, and a package converted in the editor and one converted by the CLI must have the same bits.
- **Converter names (#291, user 2026-12-18, option A)**: the GPU converter `Converter/Gpu` becomes `Converter/Gpu` (assembly and namespace `LiberaFx.Converter.Gpu`). The CPU converter `Converter/Cpu` becomes `Converter/Cpu` (namespace `LiberaFx.Converter.Cpu`) and stays compiled into the editor assembly (no dependency split). The CLI stays `Tools/Converter` (`LiberaFx.Converter`). *Why:* they are converters (parsing, pre-folding, lowering), not compilers or a runtime core, and the CPU and GPU sides follow one rule. The rename (about 600 files, mechanical) is done in one go at the end of batch 10, after the batch's other branches land, before the full batch run.
- **Node pack ids (#291, user 2026-12-18)**: a pack id is `<owner>.nodes.<area>`. The `libera.` prefix is reserved for packs LIBERA FX ships; the built-in GPU pack is `libera.nodes.gpu`. A project uses its own owner prefix. The pack id is the namespace of its pack-local operator ids (`libera.nodes.gpu/Add`), and graphs and packages store that full name, never a number. *Why:* "core" already means the native runtime Core; the prefix shows who ships the pack; ids never collide between projects. Design: `docs/design/shared-contracts.md` §8.
- **Node packs are split in two (user 2026-12-18)**: #294 (RC前, batch 11, after the converter rename) fixes only the format and engine contract. Graphs and packages store operators as `pack/op` names, resolved to instruction numbers at load; built-ins reserve 0..1023 and pack operators start at 1024; every packet carries the hash of its instruction table, and an engine whose table differs refuses the packet and names the pack. The owner prefix is the top-level `owner` in `project.lfxsettings`, shared with #300 material parameters; details in `docs/design/shared-contracts.md` §8.6. #293 holds the rest (the pack loader and the settings screen listing the packs found in the node folder, one checkbox per pack, used by the editor's node lists and by the headless converter; moving the built-ins into `libera.nodes.gpu`; project interpreter variants; CPU twins; docs), at the very end of RC前. *Why:* what lands in `.lfxp` and the engine contract must be fixed before RC; moving the built-ins changes no output. Allowed CPU sides of a pack operator: a C++ twin through the custom node ABI, lowering to built-in operations, or a GPU-only mark.

## Batching and pools

- **GPU children of one template are processed together**, not per instance (#274). A group of one goes straight to the plain path.
- **One GPU pool across effects and packages, keyed by program content** (#278 stage 2, option B, 2026-12-17). No case may get slower than unbatched.
- **Draws of the same template are batched across effects** (#265); no case may get slower, and statistics must keep counting batched draws.
- **Stopping an effect or tearing down its world releases its GPU and render work at once**, not when garbage collection runs (#274 follow-up, 2026-12-17). A level change must not leak.

## Values, determinism and time (#144)

- VM values are float; Matrix 3×3 / 3×4 / 4×4 types, Quaternion = Float4; Owner/Draw matrices and Game I/O use 3×4.
- **CPU results are bit-identical across platforms**: Core's own sin/cos/exp, no FMA contraction, golden-bits tests.
- Double-precision origin fixed per instance; Game I/O has a "World Position" Float3 kind.
- Accumulated time is kept exact (integer ticks), converted to float only at use; differences are taken before conversion.
- **Bit-identical within the same LOD**; LOD, tier and switch times are inputs (#146).

## Time steps (#250, #283)

- Fixed-step simulation with **render interpolation on by default** (2026-12-17).
- **Draws attached to the owner are drawn at the owner's present pose** between steps (#283): Core corrects the owner-derived Draw Matrix rows at draw-time reads; the simulation is untouched.
- Camera cuts and owner switches (teleport, bone change) are a **generic owner-discontinuity signal** from Game I/O, handled by ordinary graph nodes (kill, offset by delta, prefill), not a per-effect policy enum (#128, 2026-12-11).

## Instance game tags and time source (#289, user 2026-12-17)

- **No layers, no named clocks, no clock table in Core.** Core advances an instance by the delta it is given. The time source is an engine-runtime setting per component, in each engine's words: Unity scaled vs unscaled time (`useUnscaledTime` style); Godot the node's `process_mode` + ignore `Engine.time_scale`; Unreal `bTickEvenWhenPaused` + game delta (Global / Custom Time Dilation) vs Use Real Time (real delta, and it ticks through the pause). Authoring and package do not change for time. Design: `docs/design/instance-tags-and-time.md`.
- **Effect tags and game tags are never mixed.** Effect tags (Field layer tags, `WorldFieldTable.EffectTags`) are the effect designer's world (World Field etc.). Game tags are the team's game rules: set effect-wide on the asset (own card) and passed as a required container at instance creation; instance set = union. **Game tags are free-input plain strings: no tag list, registry or fetch anywhere** (the game may use enums, hashes or Gameplay Tags; mapping is the engine runtime's business; Core compares strings, `.` children match). *Why (user):* effect space is the effect designer's, the game world is the team's rules.
- **LIBERA FX makes no game judgment.** It offers operations by game-tag query (default any, optional exclude): hide, hide and freeze, show, find handles, and **one Stop with an optional signal name**: empty name or no Signal input of that name → kill at once (GPU buffers too); otherwise send that Signal once and let the effect decide. *Why (user):* designers often say "just pop it", so the game passes one name and only effects that care handle it.
- **Render View is unchanged** (default `Game`). Instance creation takes one extensible options struct (`size` first) that #290 builds on.

## Threads (#251)

- Engines provide threads; **Core never creates threads** (2026-12-16). Either the engine passes one parallel-for function, or engine-made workers call `libera_worker_main(i)`; neither = single thread.
- One flat parallel-for over work units (an effect, or a particle range of a big system), no nesting; engines gather all effects into one advance per frame. Results are bit-identical for any thread count. *Why:* games run 100+ systems at once and want to own core assignment.

## Spawning, budget, quality and LOD

- **Emit ≠ instance** (#257): one `.lfxp` per element, components created at load or actor spawn, emission through Signals with values (position, timing). Creating components at fire time causes hitches; steer "spawn effect at location" requests to this pattern.
- **Budget is opt-in and Unlimited by default** (#233, 2026-12-16); all limits unlimited = no ranking work, output identical to no budget. New scalability features default to off / unlimited / today's behaviour.
- **LIBERA FX has its own quality setting**, passed by the game to Core; engines' own quality settings are not read (#146, 2026-12-12).
- One effective level = min(quality, LOD, budget) with per-effect / per-instance overrides; LOD never changes the graph (no LOD wiring for authors); Stop keeps connections valid.
- **Quality and LOD only change drawing**; spawn and simulation never stop by tier or LOD (#247, 2026-12-16). Per-tier simulation cost stays with the Scalability node. One unified table (Spawnable Group ▸ draw ▸ renderer card, parent wins), one LOD set per effect, no LOD by default.
- **No update-rate LOD inside LIBERA FX** (user, 2026-12-18, #235 closed): simulation runs once for every view, and distance to a camera is known only per view at draw time, so LIBERA FX cannot pick a simulation rate by distance without a "one camera only" rule, which is not allowed. The game decides instead (game tags #289, and the manual step / time scale in #290).
- **The game API** (user, 2026-12-19, #290; design in `docs/design/game-api.md`):
  - The soft end (stop emitting, let the rest end) is called **`Finish`** in every engine; it replaces `RequestNaturalEnd`.
  - **No seek.** Forward only, plus "play as if started *t* seconds ago". Scrubbing inside the engines' editors is a separate issue with the cutscene tracks.
  - **Values set from code stay after Restart or Stop and Play** until they are cleared (`ClearProperty`).
  - **Finish with GPU particles at the effect root**: emission stops (the CPU decides it, also for GPU particles), the drawing stays for the longest lifetime the particles can have, then the effect ends. With no known upper bound (particles that live forever) the converter says so and the effect ends at once; a game is expected to call Stop for those.
  - **Finish takes an optional time in seconds** (user, 2026-12-19): the caller decides how long the rest may take, not a setting of the effect. Without a time, Finish waits for the longest lifetime; with one, the effect ends at that time at the latest, so particles that live forever can fade out too.
  - **Particles can read that Finish was called** (user, 2026-12-19): a node gives every CPU and GPU particle the same effect-wide values (is finishing, time since Finish, progress 0 to 1 over the time given), passed like the other per-frame values, not stored per particle.
