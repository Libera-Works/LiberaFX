# Foundation version 2

**Status:** design, agreed with the user on 2026-12-31. Built so far: the border in all three engines (E1, E2 and G5, section 2.6). Issues: #574 (shared code), #611 (one interface for drawing), #609 (asset adapters), #572 (package), and the review of
Carina, Pyxis and Vela (comment on #574 of the same day). It starts from [shared-plugin-code-left.md](shared-plugin-code-left.md), whose row numbers are used here.

Aim: **the engine tells Core what only it knows, Core answers with finished lists, and the engine carries them out.** The converter does the same on its side: one instruction
language with one meaning, and each target only writes it down.

**Why (user, 2026-12-31): touching several places for each optimisation and each new feature is what hurts.** So version 2 is done when this is true, and each row is tried once with a real example:

| To add | One place | Follows from it |
| --- | --- | --- |
| A calculation | its function in Vela and its line in the catalogue | CPU VM, GPU VM, the shader of Pyxis → Vela, pictures, the checks |
| An optimisation of calculations | one pass over Pyxis | every target. A target may refuse a pass, with its reason in the catalogue |
| An optimisation of drawing or of a step | Core, where the frame is made | three engines and every own engine |
| A normal renderer | Core and its shader | the draw executors do not change |
| Something that only an engine can do | that plugin, and `limits` if others lack it | – |

The VM and the shader from Pyxis are two ways to run, but not two sources: both call the same function of Vela. What Carina, Pyxis, Vela and the platform's compiler each answer for: [effect-ir.md](effect-ir.md), section 2.1.

## 1. What version 1 taught

Version 1 moved about 15 areas, and the plugins shrank by 774 (Unreal), 2,059 (Unity) and 4,407 (Godot) lines where 10,000 to 13,000 were expected. New features added lines in the same
days. The main reason is in the survey, section 3.2: Core answered *questions*. For each question a plugin still collects 15 to 35 numbers, packs them, keeps the buffers and unpacks the answer.

Rules that follow:

1. **No question whose answer goes back into Core.** If a plugin fetches a value from Core to give it to another function of Core, Core does both.
2. **No copy of a description.** A plugin keeps the handle of a description and reads it in place.
3. **A step counts what it takes away.** Its commit has the lines expected and the lines reached, per engine. Under half of what was expected: stop and look before the next step.
4. **Moved code is deleted in the same step.** No switch between old and new stays.
5. Same picture, same numbers, no new allocation in a frame. Where moving alone makes it slower, that is a fault to repair.

What counts for an own engine is not the size of our plugins but what it has to write: two executors and one frame loop (section 2.4).

## 2. The frame

### 2.1 Today and after

| | Today | After |
| --- | --- | --- |
| Values of a step (births, distance, matrices, fields) | each plugin reads them from the host and packs them (rows 1 and 2) | Core fills them: it owns the host, the births and the packets already |
| Compute | Core makes a list per feature, the plugin packs the input of each | Core makes **one** list per frame and group of effects |
| Draws | each plugin decides and keeps state per renderer | Core makes a **draw list**; one executor |
| Buffers | each plugin grows, clears and frees them | Core names a buffer, its size and its end of life; the engine makes it |
| Read-backs | three rings of three slots by hand | an entry of the list with a tag; the engine hands the bytes back with the tag |

### 2.2 One call

```
advance(world, time, cameras, limits)   game thread; Core steps all effects of the world
take(world) -> Frame                    a finished block that nobody changes: buffers, uploads, compute list, draw list, read-backs, messages
give(world, tag, bytes)                 what a read-back brought, at any later time
```

- `Frame` is one block of memory with offsets, as `LiberaGpuWorkList` is today. C# reads it in place: one native call a frame, none per draw.
- A frame belongs to the engine from `take` until it gives it back. Two or three exist, so a render thread reads one while the next is made. This answers the main danger of row 1:
  Core holds no state that two threads touch.
- `LiberaGpuWorkList` stays as it is and becomes a part of the frame. The functions that make single lists stay inside Core and leave the C API; until the RC it may still change.
- `cameras`: place, projection, what they see, and the few numbers that only an engine has (its scaling of the picture, no perspective or perspective).
- `limits`: what this engine can do, asked once. A draw or a dispatch that is not possible there never comes; one message names what was left out.

#### Read-backs, as step F3 makes them

`liberafx/Readbacks.h` (C) and `LbReadbacks.h`, `LbGpuSource.h` (C++). F4 keeps this: only the lists move into the `Frame`.

- **`libera_effect_world_give(world, tag, bytes, size)`** from any thread, also with a tag whose effect is gone. No bytes: the copy was lost. World 0 is for a host that no world advances: a preview, a
  tool. The bytes only wait there; Core reads them in the next publish, on the thread of the host.
- **A tag is a number of Core's**, not a place in a list of the engine's. The executors of version 1 used it as an index. Unity and Godot now give the bytes in the callback of the copy itself; Unreal gets one list of copy and tag for the whole device, asks it once a frame and gives.
- **A source** is what the CPU reads of one GPU system or fluid: its coarse cells, the grid of a Particle Field, the coarse grid of a fluid, a Point Set. The engine makes it with the system, places it, puts it into its lists and
  releases it with the system. `libera_spawnable_host_publish_gpu_sources` does the rest once a frame: whether somebody reads it, whether its system is stopped, its registration, where its box stands, what came back.
- **A read-back of the engine's own** (`libera_readback_*`) for the rows of decals and engine lights, for which the engine still makes the objects. It goes with F6.
- **Who owns what:** the points and registrations belong to the thread of the host, the entries to the thread that makes the lists. Between them are only atomics and the twelve numbers of a grid behind a lock. The read-backs
  and points allocate nothing in a steady frame. Handing over a **grid** still makes one block for each delivery, as before F3: a binding of the last frame may still hold the one before.
- **A list that is refused** (`libera_gpu_work_make` returns an error) gives its tags back by itself, and a region that it would have cleared is cleared by the next one.
- **What goes first:** when the world is released, what is on its way is lost and its sources ask for nothing any more; make them anew for the next world. When the host goes, or goes back to its pool, its sources stay out of the lists.
- **Constraints and topologies** name their place in the package (`payload`, `program`, `constraint` or `draw`) instead of 16 and 45 copied numbers. The values of the step come from the frame of F2.

What the survey had not seen, or had otherwise:

- The rows 5 to 7 were read as three rings. The larger part is the talk with the host around them, four kinds in three engines: is it collected, is it stopped, register it, say whose it is, name its grid, take it out. All of it is a
  question whose answer goes back into Core.
- In F3 the Draw Matrix still comes from the engine (`libera_gpu_source_place`), because its rows are values of the step. With F2 Core places the sources of particle systems itself; the domain of a fluid stays with the engine until F7.
- The camera of the fake lights: Core keeps how large its sum is and reads the projection (`libera_fake_light_next`). The matrix into camera space and the passes stay.
- Only Godot fades a decal by a cosine (`decal::normalFade`); Unity gives its projector two angles.
- `libera_spawnable_host_set_gpu_field_source` stays in the C API: the preview without an engine hands its own points over.

#### The values of a step, as step F2 makes them

`liberafx/GpuFrame.h` (C) and `LbGpuFrame.h` (C++). The plugins follow, file by file: [f1-f2-plugins.md](shared-plugin-code-left/f1-f2-plugins.md).

- **A system** (`libera_gpu_system_create`) is one GPU program or fluid of one scope. The host knows it only as long as the engine holds it. Core admits it before the engine makes a buffer: the GPU systems of an effect may hold
  512 MiB, particles and fluids together, the same in all engines. A refusal names the effect, what it wants, what it holds and the limit. The payload has to be that of the scope.
- **A frame** has five lists: scopes, systems, steps, topologies, views, and behind them the words of the World Fields and the 28 rows of the field mappings. `LiberaGpuWorkStepValues` of a step is finished: births, seed, time, emitter
  matrix, events. The engine adds its buffers and, in place, the rows 0 to 15 of the scene depth, which only it has.
- **The order** is the order of the list: by step of the host; in each step the fluids by their order in the effect, then the particles. A step says whether it is the last one, whether the engine keeps the particles before it (render
  interpolation), and whether Point Sets are published before it.
- **begin, add, end, take, give:** hosts are added on their thread, each after its advance. Any thread takes the frames in their order and gives each back; a taken frame does not change. None may be left out, because births would be
  missing. At most eight wait; the ninth is refused before any system has moved. `give` takes the number of the frame, too: the same memory gets the next frames, and a second give that comes late must not free
  one of those. Whoever releases the frames while some are out does not wait: they stay until the last give. That fits an engine that unloads its scripts while a render thread still reads.
- **A frame that fails** leaves every system and source of its host as it was, and the other hosts in the frame alone.
- **A Draw Matrix without an inverse** (a scale of 0, a common way to hide something) is no error. No World Field is there for that system, all readings are 0, and it steps on. Numbers that are not finite are an error.
- **A stop by the quality tier** ends the way of the emitter, too: the first step after it has no Emitter Delta.
- **Several advances in one frame** (after `BUSY` or `onlyDraw`): the births of all of them come, but only as many as the last advance had are spread along its way; the others stand where the emitter is at the end. The number of births is
  right; the place and the age of those from the advances without a frame are off, at most by the way and the time of these advances. It needs an engine that is eight frames behind, or a pause that
  moves time. To put it right, the host would have to keep a way for each advance until a frame takes it, and the kernel to read several. That is not worth it while F4 is coming: there an advance makes its frame itself.
- **Who owns what:** births, burst counter, the matrix of the step before, times and the count of snapshots belong to the system and are touched on the thread of the host only. The frame belongs to whoever has taken it. A steady frame
  allocates nothing.
- **For F4:** the world owns one `GpuFrames` and does begin, add and end in `advance`. `take` and `give` stay as they are.

What the survey had not seen, or had otherwise:

- The engines did not agree. Now all do as listed: the time of a system is the effect clock less its start (Godot), not a sum of floats; Emitter Delta moves only in a step (Unreal, Unity); snapshots of Point Sets and the taking of
  events go by step (Unreal), not by frame; the 512 MiB counted fluids only in Unity and Godot. Two limits are gone, because they refused what fits: a million GPU particles an effect (Godot; Core reads at most that many
  for one scope, which stays) and 256 MiB a scope (Unreal; a budget from its first GPU assets, no limit of a buffer or of the graphics interface).
- **Procedural resources** are not in the sum. The host could read their sizes with the package, but not all (a Vertex Animation and a model that reads Point Sets are known only when they are made), and it does not know which are alive or shared. G4
  gives Core their life and adds them. Until then Unreal, which counted them with the rest, admits up to that much more than before; the limits of their own in Unity and Godot stay.
- Unreal learns its cameras on the render thread. `libera_gpu_frame_view` makes the rows of a camera there; the frame has them for engines that know their cameras before.
- The limit of 4,096 renderers in Unreal counts CPU draws, too. It belongs to the draw list (F5, F6).
- A step with a fixed rate is recorded for one advance. So an engine makes a frame for each advance, also when it draws none of them.

#### Descriptions in place, as step F1 reads them

C++ has had it since #562: `EffectPlan::gpu` hands out one shared `ScopePayload`. C# had only copies of packets, lists and texts; `libera_gpu_payload_text` and `libera_gpu_payload_list` give their address until the payload is released. A
record (`libera_gpu_payload_program` and the like) is one struct of Core, read when an asset is looked up, not kept in a class. Nothing of a frame needs the description any more: the nodes of matrices, bursts, rate and discontinuity are Core's.

### 2.3 The draw list (#611)

One entry is one object of the engine's scene.

| Part | Content |
| --- | --- |
| Who | a number that stays the same from frame to frame, and what changed: made, shape, material, values, instances, order, box, gone. Nothing changed: no entry |
| Shape | the quad, a model of the engine (slot of the package), or a buffer of vertices and indices by its number |
| How many | instances from a buffer of the list with first and count, or an indirect argument buffer |
| Material | one of ours (shader module and state) or an Engine Material (slot), its values as one block with the names from the package, its textures: file, generated picture, fluid, Render Target slot |
| Where | matrix, box, order, cameras, target slot, fade of the level of detail, **mirrored** (the front side is the other one) |

- **The mirrored models of GPU particles** (#631) have two entries, one of them `mirrored`. Until F6, each engine makes the second draw itself: Core's `gpu_work::addMirroredModels` looks for the first mirrored model in some of the lists (`GpuMirroredModels.lsl`, Look), the engine reads one word back, and from then on Split moves the mirrored ones to a second buffer of instances. Nobody pays for a second buffer before that. Unity draws it with a copy of the mesh whose triangles are turned, because a material of the user keeps its own Cull (`LiberaGpuParticleRuntime.Mirrored.cs`); Godot with a second MultiMesh below a mirrored node (`LiberaFxGodotGpuMirrored.cpp`). F6 keeps the kernels and removes these two files.
- Core decides what is one draw. An engine may say "do not join" or "at most n"; that is a number in `limits`, not a second logic.
- Not on the list, as decided before: passes over the whole picture (fake lights, blur, distortion, the volume of a fluid). They stay in the plugins and get their numbers from the frame.
- Lights and decals of the engine: an entry of their own kind with place and values. The engine makes its light or decal from it.
- Procedural Textures and fluids: their pictures are buffers and textures of the frame; the step is compute.

#### 2.3.1 The opening for a faster way of an engine's own (user, 2027-01-02)

Core decides and the plugin carries out. Where one engine really needs a faster way, it does not get a second logic beside Core's. Core has one opening for it, and the code stands in the plugin:

- A plugin may **take** a kind of entry (for example "instances of one mesh"). Core then hands it the same finished entries, with their rows, order and boxes, and the plugin draws them in its own way.
- Nothing is taken at first. All three plugins must work with every opening left empty, and an own engine never has to fill one.
- What is taken changes how something is drawn, never what: the same picture, the same numbers. The shared questions run with it and without it.
- An opening is made when somebody fills it, and its commit says what it gains. None is made in advance. The exact form in the C API comes with F5.

### 2.4 What an own engine writes

| Stage | It writes | Limit, lines |
| --- | --- | ---: |
| Play, advance, events | the loop | 200 |
| Sprites, models, ribbons of CPU particles | the draw executor | 500 |
| GPU particles, sort, topology, metaballs, fluids | the compute executor | 500 |
| Read-backs, Render Targets | two more kinds of entries | 150 |
| Live preview | the three callbacks | 100 |

The limits are goals, not measurements. An example engine in the CI has exactly these files, and the CI counts them. It draws into memory without a graphics card, so that it proves the lists and
not a picture; the pictures are proved by our three plugins, which use the same two executors.

### 2.5 Order, with what the survey expects

Lines away are the estimates of the survey, made by reading. They are the upper end. F1 and F2 have the numbers of the second reading (section 2.8): the first one had put much of F1 into F2. Their trials in Unity and Godot gave less: F1 about 600 and 249 lines, F2 318 and 338 ([what was counted](shared-plugin-code-left/f1-f2-plugins.md)). F2 comes first, with the little of F1 that it needs, and is judged by the rules that exist once.

| Step | Content (row of the survey) | Unreal | Unity | Godot | Danger |
| --- | --- | ---: | ---: | ---: | --- |
| E1 | Unreal: tests and editor code leave the runtime modules (section 2.6) | about 16,800 lines move, none go away | – | – | medium: saved assets, build of a Shipping game |
| E2 | The same border in Unity and Godot, and the check in the CI | – | moves | moves | low |
| F1 | Descriptions are read in place (9) | 1,600 | 1,500 | 1,200 | low |
| F2 | Values of a step and of the emitter in Core (1, 2) | 1,000 | 750 | 450 | medium to high: threads, fixed steps |
| F3 | Read-backs with a tag, field cells, constraints, topology settings (5, 6, 7). Done: Unity 1,010 lines, Godot 1,150, Unreal 880; Unreal's constraint and topology settings went with F1 | 590 | 940 | 920 | low |
| F4 | One frame and one compute list; the queues of the pools (10). What it really is after F2 and F3, with a count: section 2.11 | 70 | 410 | 130 | medium |
| F5 | Draw list: **sprites first** (3, 8) | 1,080 | 840 | 1,060 | medium, the hottest path |
| F6 | Draw list: models, ribbons, metaballs, decals, lights; views (11, #571) | not estimated | | | medium |
| F7 | Fluids (4) | 150 | 310 | 700 | medium |
| F8 | Example engine and its limits, `docs/site/custom-engine.md` | – | – | – | low |

**No stop rule for speed any more** (user, 2027-01-02, takes the place of the next two paragraphs where they speak of time, and of point 11 of section 6): the draw list goes in without a measurement, for sprites and then for the rest,
because one clean way is worth more. Picture, numbers and allocations are checked as before. Its speed is read once at the end, with everything else. Where it must be faster, the opening of section 2.3.1 is the place.

**Stop rule of F5:** one engine first (Unreal: its CPU side is the most sensitive). If the sprites of the benchmark scenes get slower than what the measurement can tell apart, or the sprite code of the engine
does not come under 500 lines, we stop and look at the design again. F6 starts only after that.
**Changed on 2027-01-01 (section 6, point 11):** F5, F6 and G4 are one piece of work, and the limit of 500 lines gave way to "fewer lines than today in each engine after F6".

### 2.6 What a game needs, and what the editor needs (user, 2026-12-31)

The part that a finished game needs and the part for the engine's editor stand apart, in modules of their own, so that each can be read, built and moved alone.

Counted on 2026-12-31 (518a7166de):

| Engine | Apart already | Still mixed |
| --- | --- | --- |
| Unreal | `LiberaRuntimeForUnrealEditor`, `LiberaGpuEditor` (gone since 2027-01-01); `LiberaLivePreview` is not in Shipping | `LiberaRuntimeForUnreal` uses `UnrealEd` in editor builds: about 2,300 lines under `WITH_EDITOR` in 46 files (making materials, import, the preview of clips). Tests: 13,275 lines in it, 1,187 in `LiberaGpuRuntime` |
| Unity | `LiberaFx.Unity.Editor` and the tools are assemblies of their own | 29 files of the runtime name `UNITY_EDITOR` |
| Godot | the editor part is scripts; the library for release exports has no live preview | 9 files of the library ask whether the editor runs |

Four kinds of code, each with its place:

| Kind | Unreal | In a finished game |
| --- | --- | --- |
| Runtime | `LiberaRuntimeCore`, `LiberaGpuRuntime`, `LiberaRuntimeForUnreal`: never `UnrealEd` | yes |
| Development: live preview, debug drawing, statistics | `LiberaLivePreview`, for all but Shipping | only in development builds |
| Editor: import, making materials, details, thumbnails | the two editor modules; `LiberaUncooked` for what a game that runs from the project's sources (`-game`) needs too | no |
| Tests | `LiberaTests`, `LiberaEditorTests` | no |

- **Direction:** editor → runtime, never back. Where the runtime needs something of the editor (a material that is still missing while the author works), it has a small interface that the editor module fills. A finished game leaves it empty.
  In Unreal (built) this is `ILiberaEditorServices`, filled by `LiberaUncooked`; Unity and Godot are described below.
- What may stay under `WITH_EDITOR` in the runtime: data that Unreal saves only for the editor, and the functions that the engine calls on a class of the runtime. Each place is on a list with its reason.
- A class that changes its module keeps its saved assets, with a redirect.
- **Check in the CI:** a runtime module that names an editor module, or a place that is not on the list, is red. All three engines are checked by one tool, `Tools/Test-PluginParts.py`, with a data file each (`Tools/plugin-parts/unreal.json`, `unity.json`, `godot.json`): the parts, the names that a part never uses, and the places that stay, each with its reason. The tool plants a fault for every rule and must find it. A Shipping game is built and started, as before a release today.
- **The runtime alone is tried, not only searched** (user, 2026-12-31). A copy of the plugin without its editor, development and test parts is built and plays effects that were imported before:

  | Engine | Taken away | What must work |
  | --- | --- | --- |
  | Unreal | the editor, live preview and test modules, from the folder and the `.uplugin` | a packaged Development and Shipping game builds, starts and gives the expected values of a few shared questions |
  | Unity | the `Editor` folders and the tools | a player builds from a project whose effects are imported already, with the same questions |
  | Godot | the editor scripts and the debug library | an exported release game, with the same questions |

  The questions: a CPU sprite, a GPU particle, a ribbon, a model, a fluid, a Signal from the game. The full plugin gives the same values, so a difference shows what the runtime took from the editor.
  It runs after E1 and E2, at the end of the batch and before a release; the search for forbidden names runs on every change.
- **Lines are counted for the runtime alone** (user, 2026-12-31). The start, at 518a7166de, all lines of C++, C# and GDScript without generated files, samples and shaders:

  | Lines | Unreal | Unity | Godot |
  | --- | ---: | ---: | ---: |
  | **Runtime** | **42,469** | **34,507** | **44,119** |
  | Development | 2,245 | 1,481 | 1,653 |
  | Editor | 7,573 | 4,917 | 3,685 |
  | Tests | 31,364 | 28,094 | 22,678 |

  With the border (E1, E2 and G5): runtime 41,636 / 34,470 / 43,016, development 2,220 / 2,715 / 3,512, editor 7,969 / 3,689 / 2,162, tests 31,677 / 28,222 / 23,649.
  `python Tools/Count-PluginLines.py [--modules] [--than <commit>]` counts by module, sorted by folder, file name and editor-only blocks, and each step gives the runtime row before and after.
  It gives the numbers above for 518a7166de, but for 59 lines of Unity (the debugger's calls, the inspection of draws) and 22 of Godot (a read-back for tests), which it names development and tests; the live preview of the two is development there, not editor.
  Code that only moves from the runtime to another row is named apart: it makes the runtime clearer, but it is not code that went away.
  What the steps take away is in sections 2.5 and 2.7.
- **Built for Unity and Godot (E2):**
  - Unity: the runtime names no `UnityEditor`. It asks `ILiberaFxEditor` (`Runtime/Host/LiberaFxEditor.cs`), which `Editor/LiberaFxEditorServices.cs` fills before any effect wakes; in a player nobody does. The live game is the assembly `LiberaFx.Unity.Live`, which only the editor and Development Builds have; it fills `LiberaFxDevelopment`. The tests are the assembly `LiberaFx.Unity.Editor.Tests`.
  - Godot: `src/Live` is what the library for release exports leaves out (debug player, live game, asset overrides, live preview); `LiberaFxGodotNoDevelopment.cpp` stands in its place, with a `LiberaLiveGameEndpoint` that starts nothing, so a scene with that node still loads. The runtime asks `inEditor()`. Test hooks are in `*TestHooks.cpp` files, which only a build for tests compiles.
  - The trial of the runtime alone: `Tools/Test-UnityFinishedGame.py --runtime-only` and `Tools/Test-GodotFinishedGame.py --runtime-only`.
    Both store the imported effects as the engine's own resources first (`.asset`, `.res`): neither engine reads what an importer made when the importer is gone.
  - Result of the trial: Unity (Built-in with Mono, URP with IL2CPP; D3D11 and D3D12) and Godot (three renderers and headless) build, start and answer all six questions.
    Godot's pictures are those of the editor with the full plugin, value for value; Unity's differ from them as much as with the full plugin.
- The example engine shows the same border: it has no editor part at all.

### 2.7 The rest of the runtime, read on 2026-12-31

The first survey read 39,379 lines. The other 86,323 (840 files, with the headers and Unreal's editor-only blocks in them) are read now: [playback](shared-plugin-code-left/left-play.md),
[drawing](shared-plugin-code-left/left-render.md), [GPU and Fields](shared-plugin-code-left/left-gpu.md); one row for each file is in the `.tsv` beside each.
What Core counts of the memory on the GPU, for the game, the preview and the export: [gpu-memory-count.md](shared-plugin-code-left/gpu-memory-count.md).

| | Unreal | Unity | Godot |
| --- | ---: | ---: | ---: |
| Lines read | 31,508 | 24,534 | 30,281 |
| Written in the other engines too, needs nothing of an engine (SAME) | 7,492 | 9,693 | 6,791 |
| Lines away, the ten largest pieces of each part: playback | 1,510 | 2,050 | 1,220 |
| drawing | 1,490 | 2,065 | 1,455 |
| GPU and Fields | 223 | 462 | 624 |
| **Lines away in this part** | **3,220** | **4,580** | **3,300** |
| Lines away of section 2.5 | 3,990 | 3,720 | 4,450 |
| **Runtime after both, from section 2.6** | **about 35,300** | **about 26,200** | **about 36,400** |

These are upper ends again, and a few pieces of the two surveys touch each other. Not in them: what one draw executor takes away of the *engine* code of each renderer. Only the trial F5 can tell that.

Checked by hand: `LiberaFluidGrids.cs` is Core's `LbFluidGridShare.h` written again in C#, though its GPU calls must stay; `EmitterDelta.cs` likewise. Only tests called `FLiberaRenderDispatcher` (Unreal, 126 lines; gone with E1).
`LiberaFxDebugPlayer` of Godot (`LiberaFxGodotDebugPlayback.h`, 923 lines) is used by smoke tests only, yet every library registers it, also the one for finished games: G5 takes it out.
Two pieces of code said to be unused are in use.

New steps, beside those of section 2.5:

| Step | Content | Lane |
| --- | --- | --- |
| G1 | Playback in Core: start, seed, limits, values kept until a start, Signal bindings, budget, tags, clips, bone slots, dangling reads | Frame, after F2 |
| G2 | Fit messages, dependencies, checks of a package | Frame, any time |
| G3 | Unity's constants, structs and wrappers are generated with `LiberaNative.generated.cs`: done, 818 lines (section 2.9). The tables of material channels and post process modules are not a part of it any more: section 2.9 says why | done |
| G4 | Render Targets: slots, life, order; procedural resources: plan and life; Render Views | Drawing, after F5 |
| G5 | Code that only tests or the debugger use leaves the runtime | with E1 and E2 |

### 2.8 Why the plugin has a line at all: steps H1 to H3 (2026-12-31)

The module `LiberaRuntimeForUnreal` was read with one question, "why does the plugin need this?": [why-unreal.md](shared-plugin-code-left/why-unreal.md). A quarter is work that Core could do and a step has already. What no step had
is the way in which our own classes are joined. All numbers are estimates, made by reading.

| Step | Content | Lines away | When |
| --- | --- | ---: | --- |
| H1 | Dead code | 284 | after E1, before F2 |
| G5, made larger | All that only development needs leaves the runtime: live game, asset override, editor connection, debug drawing, the debugger in the component | 1,500 move | after E1 and E2 |
| H2 | One way to the host: the render state holds the Core host and a handle of its scope, with one guard (Unity too) | 1,150 | before F2, so that F2 writes no new wrappers |
| H3 | One component for one effect (Unreal only) | 700 | with G1 |
| F5, made larger | One primitive with two sources of rows, one way to make materials, one upload of values. The CPU way of today, which is also the fallback without compute shaders, becomes the second source | 730 more | F5 |

The other parts were read with the same question: [why-unreal-gpu.md](shared-plugin-code-left/why-unreal-gpu.md), [why-unity.md](shared-plugin-code-left/why-unity.md), [why-godot.md](shared-plugin-code-left/why-godot.md).
Development code is still in "today"; every number below it is an estimate, and those of Godot are the least sure.

| Runtime lines | Unreal | Unity | Godot |
| --- | ---: | ---: | ---: |
| Today, without tests | 42,676 | 35,978 | 45,839 |
| After the planned steps | 35,300 | 25,200 | 37,200 |
| After H1 to H3 and the larger steps | 31,600 | 23,900 | 36,300 |
| With development code moved out | 29,700 | 22,150 | 33,300 |

What follows from it:

- **Unity:** the layer between C# and Core, written by hand, is the largest piece (3,644 lines, about 2,300 away; it became 818, section 2.9). So G3 comes right after E2.
- **Godot:** H2 and H3 have nothing to do there. The code for raster shaders, pipelines, samplers and textures is written again and again: one helper takes about 400 lines away (**G6**, any time after E2; it became 399). Its loop for CPU sprites
  stays, as the Compatibility renderer has no compute.
- **Godot needs twice the engine code of Unity** (16,623 lines): raster passes, copies into textures and the shader cache are its own work.

### 2.9 What G3 and G6 really took away, and why H2 is not needed in Unity (2027-01-01)

Counted with `Tools/Count-PluginLines.py`, before and after. Generated files are not runtime.

| Step | Estimate | Lines away | Why |
| --- | ---: | ---: | --- |
| G3, Unity | 2,300 | **818** | The public methods stay, with their names, parameters and answers to wrong calls; a call became one line, but the method around it is still there. About 1,700 of the 3,644 lines are types that a game sees, texts, caches of names and buffers that grow: no header knows of them |
| G6, Godot | 400 | **399** | `LiberaFxGodotRaster.h`: shader, pipeline, sampler, texture, uniform |
| H2, Unity | 420 | **0** | Tried: 28 lines, and the code was not easier to read, so nothing is changed. The 561 lines are not one guard written 25 times. Most guards are one line, "no host: `NotReady`". The others differ for a reason: `Finish` without a host is `Ok`, a connected debugger takes some calls and refuses others, a forced end tries again after it has emptied the queue, some calls refuse another thread. They stay |

**The tables of G3.** Unity's table of post process modules is generated already (`Tools/Write-PostProcessModules.py`); what is left in the three plugins is the camera and the materials of the engine. The files with
`LIBERA_CHANNEL_` belong to the project, whose own parameters stand in them. No build of ours can know them, so a plugin has to read them. What is common to all in the values of materials is a piece of F5.

**F1 and F6 of Unity, tried on one file each.** Both trials compile for Unity 6.3 and 7.0; they were not run and are not landed. The call into Core of the second one is a stub, because Core has no such card yet.

| Trial | Lines before | After | Away |
| --- | ---: | ---: | ---: |
| F1, `LiberaGpuMetadata.cs`: C# keeps Core's structs, a name is a view of one line | 232 | 179 | **23 %** (the estimate: 70 %) |
| F6, the CPU metaball renderer with its memory (257 + 55): Core reads the particles, evaluates, filters and builds the surface | 312 | 183 | **41 %** (the estimate: 51 %) |

The metaball is the best case of F6, so its share does not hold for the others. The other files were read and estimated one by one:

| Step | Estimate of the reading | Now | Of it |
| --- | ---: | ---: | --- |
| F1 | 1,500 | **about 600** | metadata 53 (counted); render description 110; GPU programs 120 (one reader of lists in place of three); payload classes 120; fluid settings 140 (if Core gives the struct that it takes); files not opened 60 |
| F6 | 1,800 | **about 540** | metaball 129 (counted); models 150; materials that are resolved several times 120; topology on the GPU 60; decals 40; ribbon 40; lights 0 |

What stands in the way:

- **F1:** most of these lines do not copy. They look for the asset of a project, check it and say what is wrong with it, and that is C# in any design. Text ids stay where a project's binding is found by its text.
- **F6:** the light and the ribbon are in the wanted form already (`LiberaFxLightCard`, `libera_ribbon_adapter_*`). What is left is Unity's own: meshes and their upload, materials, submissions, projectors, models written out into one mesh, one mesh for each group of cameras.
- F6 moves lines into Core. How many Core gets, and whether Unreal and Godot save theirs, was not counted.

**F2, F7 and G4 of Unity, tried in the same way.** The three trials compile for Unity 6.3 and 7.0; they were not run and are not landed, and the calls into Core are stubs.

| Trial | Before | After | The whole step: estimate | Now |
| --- | ---: | ---: | ---: | ---: |
| F2, all places that read a step's values: `LiberaFxRenderScope.cs` 953 to 807, the Emitter Delta file (130) goes, and eight more | | **318 away** | 750 | **about 320** |
| F7, `LiberaFluid2DInstance.cs` | 352 | 304 | 220 | **about 90** (the 3D fluid has the placing, but no water mesh) |
| G4, `LiberaFxRenderTargetDraw.cs`, the largest file | 374 | 372 | 350 | **about 40** (mostly the key under which procedural resources are shared) |

What each step gives beside the lines:

| Step | One place for a new feature | Fewer faults | Speed | Worth it? |
| --- | --- | --- | --- | --- |
| F2 | **Yes.** A new value of a step is read, checked and passed on in three plugins today, in Unity twice: once for a frame, once for a fixed step | **Yes.** Unity has the rule of the Emitter Delta in C# beside Core's. Of the last four faults mended in `LiberaFxRenderScope.cs`, two had to be mended in all three plugins | Calls from C# into Core for a GPU system with all inputs: about 20 a step, then one. The time was not measured | **Yes, for the rules, not for the lines** |
| F7 | A little: the water mesh and the placing of the domain stand in each engine | A little: the work of a fluid is in Core already | No | **Not as a step of its own.** The mesh and the placing fit into F1, which gives the settings as Core takes them |
| G4 | A little: size, clearing and order of a slot are three short rules | No fault was mended in this file since September 2026 | No | **No, for Unity.** Look at Godot first, where the estimate is 900 lines |

F2 was tried with one block of values for each system. The interface that Core has got on `feat/f2-frame-values` gives whole frames, with the World Fields and the steps; it may take some more lines away, and needs some to take and give back a frame.

**The goals.** The first version of this section compared numbers with different bases: the reading of section 2.8 starts from 35,978 lines with development files, the goals of section 2.7 from 34,507 without them. This table has one base, the runtime of
`Tools/Count-PluginLines.py` at the commit of the reading.

| Runtime lines | Unity | Godot |
| --- | ---: | ---: |
| At the reading | 34,470 | 43,016 |
| All planned steps, as estimated, with G3 and G6 as counted | 25,200 | 34,000 |
| The same with F1 and F6 as above | 27,300 | not tried |
| The same with F2, F7 and G4 as above | **28,200** | not tried |
| First goal | 26,200 | 36,400 |
| Against the goal | **2,000 above** | 2,400 below |

**Unity does not reach 26,200 with the planned steps.** The larger steps of section 2.8 without H2 take about 880 more, which gives about 27,300. F3, F4, F5, G1 and G2 (3,850 lines away in Unity) were estimated by the same kind of reading and may shrink too, and so may
all steps of Godot.

**Rule for all three engines: before a step starts, try it on one file and count.** The trial is the smallest honest version, it compiles, and it is not landed. The count replaces the estimate of the reading in this document. Beside the lines it says
what else the step gives: one place for a new feature, fewer faults, speed. A step may be worth it without many lines, or not worth it with them.

**Which step brings "one addition touches one place"** is answered from the changes since batch 16: [places-per-change.md](shared-plugin-code-left/places-per-change.md). F2 first, then F3, F5 and F6.

### 2.10 What H1, G5 and H2 really took away in Unreal, and the distance to the goal (2027-01-01)

Counted with `Tools/Count-PluginLines.py` on the branch, each step before and after.

| Step | Estimate | Runtime lines away | Why |
| --- | ---: | ---: | --- |
| H1 | 284 | **489** | The mixed GPU path had no user left, nor had the functions around it |
| G5, made larger | 1,500 move | **595**, of which about 570 moved to development | The live game endpoint and the debugger's public functions stay as small classes, because Blueprints hold them. The asset override itself stays: the runtime plays it |
| H2 | 1,150 | **491** | The guard was only two to five lines in each wrapper. The draws still need their own small reads (`LiberaSpawnableRenderRead.cpp`), and the functions that a game calls stay |

H2 is at 43 % of its estimate, under the half where rule 3 says to look. It is worth it for its rule, not for its lines: `FLiberaEffectPlay::AccessHost` is the one place that knows when nobody may touch the host.
While the step debugger's worker has it, every reader is refused (`Busy`). The post process and the places of the radial blur then keep their last answer, so a halt does not change the picture.

**Distance.** The runtime of Unreal has 40,303 lines; the first goal is 35,300, so 5,003 are left. **All numbers below are estimates by reading, of 2027-01-01**, none was tried on a file:

| Step | F1 | F2 | F3 | F4 | F5, made larger | F6 | F7 | G1, G2, G4 | H3 | Sum |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Lines away | 1,100 | 700 | 400 | 150 | 1,300 | 1,100 | 150 | 700 | 600 | 6,200 |

**One way to play a GPU particle (2027-01-01).** A GPU program without its effect could still be exported as a file `.lfxgpu`, imported as an asset (Unreal) or set on a component (Unity), and played alone. It was a second way through both
plugins, with its own file reader in Core and its own exporter, while every effect has its programs in the package. It is gone, in the engines, Core, the converter and the MCP tool, without a bridge, as this is a prerelease:
export the effect as a package. Unreal's runtime lost 438 lines and its editor 162 (the module `LiberaGpuEditor`), Unity's 75 and 28. `FLiberaGpuEffect`, which holds a program and its textures in Unreal, is no UObject and cannot be saved.
Still there in Unity: `Step`, `StepCircular` and `StepSpawnable` of `LiberaGpuParticleRuntime`, which only the low-level tests call.

At 70 % of this sum the runtime ends near 36,000. The goal needs F5, F6 and H3 all together; F1 to F4 alone end near 38,000. The trials in Unity (section 2.9) reached less than their estimates in F1 and F6, so these two are the least sure here too.

**Next in Unreal: one component for an effect** instead of two, accepted 2027-01-01 and not built yet: [unreal-one-component.md](unreal-one-component.md).

### 2.11 What F4 really is after F2 and F3 (2027-01-01)

F2 took the values of a step out of the plugins, and F3 the read-backs. What is left of "one frame and one compute list" are four things of different worth. The measure is the last goal (user, 2027-01-01): **a new value, a new rule of births
or time, or a new node touches no line of a plugin.** A new value or a new rule of births or time reaches that goal with F2 already: no part of F4 is needed for it, as long as the value is in the record of the step and needs no buffer of its own.
A new node that needs work of its own on the graphics card does not reach it yet.

| Part | What it is | Against the last goal? |
| --- | --- | --- |
| A. The queue of the pools | What waits for the systems that share a dispatch, and how it becomes lists | A new value: no. A new kind of work that can wait (today: step, copy, mix): yes, three queues. A new reason why systems cannot share: no, Core has it (`programFallback`) |
| B. The order inside a step that is needed at once | Snapshots, clears, Spawn, constraints, links, Update, topologies, sources | **Yes, the most.** A node with a pass between two others is put into three orders by hand |
| C. The packing of each kind of work | Give buffers, fill the input, run | **Yes.** A node with a kernel of its own needs an input, its buffers and a call in each plugin |
| D. One list for all effects of a world | The world owns the `GpuFrames`; one call a frame | No. It saves native calls and submissions, and no rule |

**A. The queue of the pools.** All three plugins ask Core which systems step together (`StepOrder`), and each still does by hand what is around it:

| Rule | Unity (before the trial) | Godot | Unreal |
| --- | --- | --- | --- |
| Who may be put off | `PutsOff`, slot | `canPutOffGpuStep` | `bPooled` |
| A copy of the field rows and textures of each entry, until the step runs | `rows`, `shown` | staged with the frame | `mappings`, `textures` |
| A number for the system, and its place, for Core's order | chunk and slot | chunk and slot | pointer and place |
| A list holds a chunk or a system once; the next one begins a new list | `Chunk.list`, `Slot.list`, `Slot.blend` | `LiberaFxGodotGpuWorldBatch.cpp` | not needed: a graph for each run |
| One scratch buffer of registers for a chunk | `Chunk.registers` | the same | from the list |
| Filling the batch and its members | `AddBatch`, `AddStepBatch`, `AddStepMember` | `LiberaFxGodotGpuBatch.cpp` | `DispatchBatch` |
| A mix with 1, or without a step before, is a copy | yes, with a shader of its own | yes | in part: it mixes with 1, and draws the particles themselves when there is no step before |
| Run what waits before something touches the particles | `FlushAll` | `flush` | the order of the render commands |

Core hands out one finished list instead (`PooledSteps`, C: `LiberaGpuWorkPooled`). The engine reports what happened, in its order: kind, chunk, slot, buffers, values. Order, batches, rounds, registers, names of the buffers and the copy are Core's.
Only the last row stays in an engine, and the copy of the textures, because only the engine holds them.

**Counted in Unity, really converted (branch `feat/f4-unity-pool-queue`):** 131 lines of C# by hand are gone (and 18 generated ones, and the copy shader with its 27). Core grew by 66 lines, once for all engines. The particles are the same as without pools, also with fixed steps and scene depth (LiberaGpuPoolVerification). Nothing moved to another file of the plugin. The plan expected 410 lines for
all of F4 in Unity. What else it gives: a list that fails has one place to say so, a fixed step needs no second shader, and the lists of several rounds are one submission.
By the same kind of reading, and not counted: Godot about 150 of 383 lines, Unreal about 90 of 222 (with its queue). In Unreal the slots are taken, and a system that was stopped is left out, on the render thread: that stays.

**B. The order of a step that is needed at once.** It stands three times: in Unity in `LiberaGpuParticleRuntime.cs`, its `Constraints`, `Sources`, `Topology` and `PointSets` parts and `LiberaFxRenderScope.cs`; in Godot in `LiberaFxGodotGpu.cpp` and `recordParticleSimulation`;
in Unreal in `LiberaGpuParticleDispatch.cpp`. The order is the same in all: Point Set snapshots, installs, events cleared, a stopped system cleared, the copy for the mix, Spawn, constraints begin, links of the first constraint, Update,
solve (and the links of the next), topologies, sources, then the mix and what each frame needs of the topologies. Core orders the kinds inside **one** list already. What a plugin orders are the lists, because links and topologies depend on what an earlier list made, and one list cannot build the topology twice.
Core would hand out a list for a whole step: the engine says "system 7, its buffers", and Core adds all of the above from the program and the frame (`GpuFrame` knows steps, rounds, clears and stops). For that a list must take the same topology more than once, as `pooled` now takes the same system more than once (`number`).

**C. The packing of each kind.** Unity's `LiberaGpuWork.cs` knows 25 kinds of work. Each has an array, a count, an `Add`, a line in Clear, Empty, the pins, the inputs and for some the results: eight places for a new kind. About 490 of its 860 lines are this. Godot has 25 places that begin a list and Unreal
about 27 that run one, each in the file of its feature. Most of them belong to the drawing side (sort, Render Graph, instances, parameters, metaballs, boxes, lights, surfaces of ribbons): F5 and F6 take those. Fluids are F7. F4 has the kinds of a step: steps, Point Sets, installs, events,
constraints, links, topologies, reduces and gathers.
Core would hand out the **buffers by number, with size, stride, first content and end of life**, as the pools do for particles. Then no kind has a name in a plugin: the engine makes buffer 12 with 4,096 elements, and binds 12 where the list says 12. That is what makes a new node free of plugin lines. What an engine gives itself stays: textures, scene depth, meshes, and the buffers that other parts of the engine draw from.

**D. One list for the world.** Today each effect has its `GpuFrames` in Unity, and the scope of the pools is a frame of the stage. When the world owns it, begin, add and end go into `advance`. This is small once B is done, and worth little before.

**Every leftover of this kind, and the last goal:**

| Leftover | Stands against it? | Goes with |
| --- | --- | --- |
| The queue of the pools in Godot and Unreal | only for a new kind of work that can wait | A |
| `PutsOff` in Unity: decals, lights, a model and sorting need the particles at once | yes, if a new renderer reads particles in the step | B, then F6 |
| Order of snapshots, constraints, links, topologies and sources | yes | B |
| One `Run` for each part of a step | no, only submissions | B |
| `Add…` for each kind, and its buffers | yes | C; the drawing kinds with F5 and F6, fluids with F7 |
| `ModuleOf` in Unreal: a kernel's module number to its shader class, by hand | yes, one line for a new kernel | generated from the shader manifest, with C |
| One particle shader for a list in Unity: a project with its own shader functions has another one, and then what waits runs first | no | stays, costs no rule |
| The engine makes, clears and frees the buffers of a chunk | no | stays |
| Procedural textures, baking, scene depth, post process | no: they are not in the step | engine, or G4 |

**Recommended order:** A in Godot and Unreal is optional and can wait for the files to be open anyway. **C before B**, because a list for a whole step needs the buffers by number, or the plugin packs them all at once instead of one by one. Trial for C and B together: one system with a constraint and a ribbon in Unity. D last. F7 uses C.
F5 and F6 need C as well, for the buffers of the drawing side.

**Objects of the engine that Unity's GPU particles still have (decided 2027-01-01).** `LiberaGpuParticleRuntime` is a plain object that the render scope owns, since the lone play is gone (2027-01-01). The object of a scope stays: decals and engine lights hang on
it, and sorting, LOD and bounds take its place. `LiberaGpuRetirement` waits. It is a component only for its coroutines: read-backs, one frame, a fence, then a buffer goes. **Open point: who looks at the waiting buffers once a frame when no effect is left?** Just then they wait.
Two candidates: `LiberaFxSharedSimulation`, if it always outlives the last effect (not checked), or an entry in the player loop of Unity. A mistake here is a leak, or a buffer that goes while the graphics card reads it.

## 3. Pyxis, one language

### 3.1 Today

`Converter/Ir` is one container with one set of passes. The operations are three tables (CPU, GPU, pictures), a type is a different number in each, and constants, slots and reads of the
host have numbers of their own from 0x10000. It works. But a new target would have to know one of the three.

### 3.2 The catalogue

One file, `Editor/Assets/Vm/Operations.json`, says for every operation of Pyxis:

- its name and its inputs and result with **real types** (Float, Float2 to 4, Int, UInt, Bool, Quaternion, Matrix), the same words as in Carina;
- what it does beside the value: reads the particle, reads outside, writes, stands alone;
- for each target its number, or that it does not exist there. **The numbers in packages stay.**
- **the nodes that are this operation** (`"nodes"`, #648, step 7a). Those of the operation itself count for the CPU and the GPU, those of a target come on top. An entry is the name of a
  standard node. Its operands are its pins in their order, or its `value` when it has no pins; `{"node": "Transform", "inputs": ["position", "rotation", "scale", "order"]}` names pins and values where that is not enough.
  Nobody writes the form (`AddF3`): it follows from the types of the pins. A call (a node with a `runtime`) stands here only to say its `uses`: `reads Position`, `writes Velocity`, `uniform deltaTime`, `reads others`.
  `Tools/liberatools/vm_nodes.py` refuses an unknown node, one that is there twice, a wrong number of operands and types that no form takes, with the file, the entry and the nearest known name. In `gpu` the same list (step 7b) names the nodes
  that are one operator of a GPU Render Graph; there every operand is a pin. In `picture` it names (step 7c) the nodes that are exactly one step and have no values. So a new node that is one operation is its file and one word here, for both targets.

`Tools/Write-VmOperations.py` writes the C#, the C++ and, new, the names for the interpreters in Vela, in the place of `op == 7u`. The hand-kept `PixelStepKind` and `PixelOperation` come from it too.
`IrOperation` then is an entry of the catalogue, and `Type` one of its types. Constants, uniforms, attributes and resources become ordinary operations (`Constant`, `ReadUniform`, `ReadAttribute` …).

### 3.3 The program says what it uses

`IrProgram` gets a head: attributes read and written, uniforms, resources, whether it reads other particles. The passes keep it right. The particle record, the upload of CPU particles and the bindings of a
Render Graph come from it and no longer from the graph of one target. This was wanted already ([effect-ir.md](effect-ir.md), section 3.2).

### 3.4 What moves behind the start of Pyxis

| Step of the converter | Today | After |
| --- | --- | --- |
| Formulas of node packs, variables, matrices as rows | twice: on the graph for the CPU, on the `GpuProgram` for the GPU | once, where the graph becomes Pyxis |
| Shape of a spawn, goals, constraints, collision | the GPU's own, as the CPU has another way to run them | stays |
| Which branch runs (`Select`, Enum Select) | the CPU skips branches, the GPU calculates all | stays different, but the program says it in one form |

### 3.5 Rules that stay

- One node keeps its own instructions. No pass and no target makes one instruction of several nodes, and `--ir-owners` proves it. Only a value that two nodes calculate exactly alike is calculated once, as decided on 2026-12-29 ([effect-ir.md](effect-ir.md), section 2.2).
- The VM is the reference. Whatever comes later is compared with it.
- Authors see Carina only.

### 3.6 Order

| Step | Content | Proof |
| --- | --- | --- |
| P1 | Pyxis as text: `LiberaFxConverter inspect <file> --pyxis`; one line per instruction with its node | golden texts of a few samples |
| P2 | One catalogue and real types; generated names in the interpreters | **every package of the samples has the same bytes as before**, for three engines |
| P3 | The head of the program; record and bindings from it | the same bytes |
| P4 | Formulas, variables, matrices once | the same bytes, or each difference explained; the shared questions |
| P5 | An operation that nobody reads goes on the CPU too (`MayFail` is no reason since #581) | only the warnings of values that nobody reads disappear |
| P6 | `canonicalJson` leaves the package, the hash is of what runs (#572) | size before and after |
| P7 | Pyxis → Vela, first part: plain calculations of a Spawn and an Update | below |
| P8 | Pyxis → Vela for the rest: Render Graphs, then the operations that read fields, Point Sets and other particles | the shared questions, with the VM beside it |

**P7 and P8: one clean way is the aim, not speed** (user, 2026-12-31). Carina → Pyxis → Vela is built because every effect then goes one way that can be read at each step. Somewhat slower than
today is accepted; faster is welcome. P7 writes one statement for each instruction, with the name of its node beside it. Compared with the VM: the same values within the tolerance of the shared
questions. The time on the graphics card with 1,000, 100,000 and 1,000,000 particles is measured so that we know it, not to decide whether to go on.

P7 must answer before P8 begins: when such a shader is compiled (at export, by the engine), how long that takes, how many shaders a project gets, and what plays until one is there. A change in the live preview must
still show at once, so the VM stays for that and as the reference. Only a result that is much slower, or a compile time that a project cannot bear, goes back to the user.

**P1 is built (2026-12-31).** `Converter/Ir/IrText.cs` writes a program, each target names what it has (`IIrNames`), and `IrListing` hands every program to one listener as it is written. The text shows a program after its
passes; a node is named by its line in the effect, one that the converter made stands in brackets. `Tests --pyxis-text` holds four samples, and the cards that no sample has (`Tests/Fixtures/Nodes`), against `Tests/Fixtures/Pyxis`.

**P2 is built (2026-12-31).** `Editor/Assets/Vm/Operations.json` has 157 operations, each once, with real types and its number on each target. A name in an interpreter is `LIBERA_OP_…`, in a picture
`LIBERA_STEP_…`; the generator refuses a number there. No package changed by a byte, and the compiled shaders are the same. `IrCatalogue.Fault` holds an instruction against its entry, and `Tests --ir-owners` asks
it for every instruction of all samples. In a picture every value has four lanes and on the CPU an operand names words, so only the GPU's inputs are held against their types.

How "the same bytes" was proved, for P2 and again for P3: the converter of the commit before (5b866119e5) and the new one each converted the same 279 projects for Godot, Unity and Unreal, and the SHA-256 of the
packages were compared. **837 packages, 0 different, 0 missing, 0 new.** The projects are those in `Editor/Assets/Samples`, `Samples` and `Tests/PastAssets`, and those that `regen-fixtures.py` writes, one set for
both converters. The command is

```powershell
LiberaFxConverter.exe batch-list <list> <folder>   # a line of the list: the project, a tab, <name>.lfxp; it writes <name>.<engine>.lfxp
Get-ChildItem <folder> -File | Get-FileHash -Algorithm SHA256
```

The shaders: FXC gives the same bytes for the 15 kernels of Unity's compute shaders. In all 27 generated files of the three engines nothing but names and comments differs, once the names are replaced by their numbers.

**P3 is built (2026-12-31).** Each instruction carries its uses (`IrUse`: an attribute that it reads or writes, a uniform, a Field, a Point Set, an event, a texture, another particle), and `IrProgram.Head` collects
them from the instructions that are there, so no pass can make it wrong. From the head come the particle record, what a step remembers of other particles, the rows and inputs of uploaded CPU particles, the tables
of Fields and textures and the emitter matrices of a GPU Particle, and whether a compiled draw depends on the camera. `HeadOfResults` leaves out what no output depends on: a Render Graph on the CPU is written without
passes, so an unread Render View is still in its program. `Tests --ir-heads` holds the CPU's program, the GPU's packet and the graph of 276 Render Graphs against each other. No package changed by a byte.

Still from a graph, because it is asked before there is a program: which channel an attribute of a CPU particle gets, the table of inputs that is written into a Render Graph's CPU program, and the camera question of a
card that is not compiled yet. On the CPU the head does not name Fields, Point Sets and events yet: their nodes have only numbers there. The head of a picture is empty.

**P4 is built (2026-12-31).** No package changed by a byte (the same 837 packages as for P2 and P3).

- **Formulas of node packs.** On the CPU each function is now the node of the same operation, without other nodes around it. Those kept a wrong number away from a node that stopped the effect; since #581 both
  targets give 0 there. 115 formulas give the same as the GPU for 22,348 inputs (`--node-pack-cpu`). An effect with such a node gets fewer instructions, and the CPU tells the author about a wrong number, as for
  a built-in node. No sample that is exported has one, so this is the one change that the comparison of the packages does not show.
- **Matrices.** `GraphTypedMatrixLowering` decides for both targets where a matrix comes from, which type it has and what Transform and Extract TR are made of. The GPU makes rows of what is left
  (`GraphMatrixLowering`). Only these rows are the GPU's own.
- **Variables.** `Converter/Ir/IrVariables.cs` says what is remembered, what is only its initial value and what must be written at a birth. The effect, the CPU's particles, the GPU's kernels and the two editors ask
  it; each says only where its memory is.

Not once yet: Transform Point and Transform Direction in the text of a kernel (`GpuMatrixLowering`) and in a graph are two spellings of the same rows.

**P5 is built (2026-12-31).** The flag "may fail" is gone from the catalogue, so nothing can ask it. A calculation on the CPU that nobody reads goes, as on the GPU and in a picture. What does more than give a
value stays: a call of a custom node, a Signal, a curve that is a table of the host. 201 of the 837 packages (67 projects for three engines) changed, each is smaller, together by 57,672 bytes.

**P6 is built (2026-12-31).** `canonicalJson` had left the package with #589 (counted then: 36.04 MB to 27.47 MB over the bundled samples). Now `contentHash` is the hash of what the simulation of a GPU Particle
runs, and Core calculates it again when it loads the package ([effect-ir.md](effect-ir.md), section 4.3). The size does not change: 64 digits before, 64 after; 108 of
837 packages have another hash and are otherwise the same bytes. Reading the largest GPU block of the samples (38.9 KB, 3 programs) takes 0.24 ms instead of 0.12 ms, once for each load, and for that moment memory of
the size of its packets.

**P7 is built (2026-12-31).** `Converter/Gpu/GpuVela.cs` writes a Spawn or an Update as text of Vela: one statement for each instruction of Pyxis, in its order, with the name of its node beside it. No product uses it
yet; `LiberaFxConverter inspect <file> --vela` shows it, and `--shaders <folder>` writes whole shaders.

- **The catalogue names the function**: `gpu.vela` in `Operations.json`, for example `"float: LiberaGpuPow({float a}, {float b})"`. The writer knows types, no operation. The interpreter calls the same functions. One had to be
  made: the uniforms stood inside its loop and are now `LiberaGpuParticleUniform`.
- **The shader is the interpreter's module with the statements in the place of its loop.** What a particle does before and after its program, the bindings, the constants and the packet stay. So the two can take turns between any two
  steps, with the same buffers. The registers are not needed: with 1,000,000 particles and 40 register words that is 160 MB.
- **One node keeps its own statement.** The writer sees one instruction at a time. `Tests --vela` reads the text back for every program of all samples: a line gives the value of its own instruction, reads the values that this
  instruction reads and no others, and names its node; a text with two instructions in one statement is refused. `--ir-owners` has the way from the node to the instruction.
- **What it cannot write is refused by name**, and the interpreter runs that program: operators of a project's pack, and Render Graphs.
- **What reads something else has a function in the module too** (Point Sets, World Fields, Scene Depth, Emit Event, Read Particle By ID), and the interpreter calls the same one. A program that reads other particles still needs the register buffer: the dispatch before the step keeps their values there.
- **The name of an operation stands only where an operation is meant.** `Write-VmOperations.py` refuses a number in a `switch (op)`, and a `LIBERA_OP_…` in any other: the slots of the four Flow Maps had such names, with the right numbers by chance.
- **Values**: `Tests --vela-godot <godot>` runs both on the graphics card, from the same particles in each step: every program of the samples, 6 steps each, every operation with every combination of types it takes, and every way to read a World Field, a Point Set, Scene Depth or another particle, with the data that Core packs for 13 effects, the six with Point Sets once more with own columns and bones on every set, and three made-up tables of fields: captured points with colours, shapes with channels, a hot fluid. 14,702,592 values, 99.8 % with the same bits, and the events of Emit Event; 1e-5 of the value is allowed, absolute below 1. Seven values are further off, by 1.2e-5 to 2.2e-5, and the test names each one with a bound that comes from the inputs of its operation: a made-up Lerp of 380 and -975, since the driver joins another multiplication with the addition, and the Velocity of one spark of SparkPortal in three steps. There the shader joins 0.9 * 1.75 + 1 (the middle of the ring, `transformPoint`), which the interpreter rounds twice: one rounding, 2.4e-7. The made-up waves of the test make the ring 0.7 mm small, and Normalize(place on the ring - middle) turns that into 2.2e-5. The shader's sum is the nearer one; the Velocity of the interpreter is the nearer one by chance (9.6e-6 from the exact result against 1.3e-5). The interpreter itself gives the same bits as before its operations became functions. 221 of the 231 made-up reads gave something else than 0; the other ten have nothing to give (UV0 of a place on a curve, UV1 of a set without it, a particle with an ID that nobody has). This is Godot on one graphics card; Unity and Unreal only compile them so far

| Question | Answer |
| --- | --- |
| How much is covered? | All 63 operations of the GPU (2027-01-01). Of the 105 samples 12 have GPU Particles, and all their 34 programs are written whole. Not yet: Render Graphs and the operators of a project's pack |
| How long does one take to compile? | A sample has 11 to 88 statements. FXC (Unity) 0.5 s, at most 0.7 s; DXC (Unity on Direct3D 12, Unreal) 0.5 s, at most 0.8 s; Godot 24 to 42 ms and 3 ms in the driver (the interpreter 106 to 201 ms). With 1,408 statements 2 to 3 s; with 688 of which 16 are Curl Noise 8 s (FXC). The interpreter itself takes FXC 163 s. Measured beside other work, without the engine's own part. **A read of a World Field is the exception**: its function holds every kind of field, and each statement gets a copy. FXC takes about 10 s with 2 reads, 40 s with 3 and 105 s with 5, DXC 2, 2 and 4 s (7 s with 9), and the driver of Godot's Vulkan over 1 s for such a program, against 10 s for the interpreter, the first time. Point Sets cost next to nothing: 1 to 3 s with 8 reads. See "The time that a read of a World Field costs FXC" below |
| When is it compiled? | **Godot**: by the game, from the text, as the interpreter is today; the text can be in the package. **Unity**: at the import; the converter writes a `.compute` file beside the package, since a game cannot compile one. **Unreal**: in the editor and at the cook. A global shader needs a class in C++, so a shader for each effect needs another way there: see below |
| How many does a project have? | One for each Spawn and each Update of a GPU Particle: 2.8 for a sample that has any, at most 8. Programs with the same text share one; the names of the nodes are not part of the text that ships. 100 such effects are about 280 shaders: 2 to 3 minutes of FXC on one core, and only what changed is compiled again |
| What plays until it is there? | The interpreter, from the same packet and the same buffers. The shader takes over at the next step. The live preview always uses the interpreter |
| How fast is it? | **A trial points to a large gain** (table below); to be measured again in the quiet window. `Tests --vela-godot <godot> time` runs an Update of five samples, one with a fluid and one with Point Sets, with 1,000, 100,000 and 1,000,000 particles, both ways in turn, 40 rounds after a start that does not count; it checks that all particles live, and takes about two minutes. Each measurement is 20 million particles or 1,000 dispatches: with less the card stays at a low clock. It needs a computer that does nothing else |

**The trial of the time** (2027-01-01, Godot, one graphics card of the middle class, beside other work; the Update alone, without births, sorting and drawing). 1,000,000 particles; a second run gave the same within 5 %. It is **a trial, not the measurement**: that waits for the
quiet window, and whether products use the shaders is decided after it. The interpreter stays for the live preview and until a shader is there.

| Update | Interpreter | Shader from Vela | |
| --- | --- | --- | --- |
| `GpuCurlTurbulence` | 2.64 ms | 0.75 ms | 3.5 times |
| `GpuFireworks`, its four | 0.73 to 2.47 ms | 0.23 to 0.29 ms | 3.1 to 8.6 times |
| `GpuFluidVelocity` | 1.61 ms | 0.25 ms | 6.3 times |
| `GpuPointSetBand` | 6.08 ms | 0.78 ms | 7.8 times |
| `GpuStandardModules` | 4.72 ms | 0.24 ms | 20 times |

**The time that a read of a World Field costs FXC** (2027-01-01; processor time of `fxc` with `cs_5_0`, one run each beside other work, so differences below a fifth mean nothing). Every number has reads whose result is used: FXC drops the others, and an
earlier table that said "2 to 3 s for each further read" had measured those. No part alone is to blame. With 2 reads (11 s) leaving out one kind of field saves 1 to 5 s, whichever it is; the time grows faster than the length of the program.

| What | 3 reads | 5 reads | Bits |
| --- | --- | --- | --- |
| As it is | 38 to 43 s, 5,091 instructions | 103 to 109 s, 7,921 | |
| Only one kind of field in the function | 2 to 3 s | 4 to 5 s | the same formulas |
| Ribbon, published and procedural fields | 7 s | | the same formulas |
| Without Composite | 17 s | | the same formulas |
| Without the shift by the velocity ("carry") | 28 s | | the same formulas |
| `[branch]` on every `if` | 32 s | 91 s | the same formulas |
| A `switch` over the kinds, or eight separate `if` | 36 to 40 s | | the same formulas |
| Only the outputs that the read wants | 44 s | 102 s | the same formulas |
| `/O0`, `/O1`, `/O3` | 31 to 35 s | | not compared |
| `/Od` (no optimisation) | 5 s | | not compared, and a slower shader |

"The same formulas" means that only code that cannot run was taken away, or its order written differently; the values were not compared on a card. Two samples: the Update of `GpuRibbonDust` (3 reads) 49 s, with its two kinds only 7 s, without Composite too 4 s; that of `GpuFluidVelocity` (2 reads) 10 s, 1.4 s and 0.6 s.

The options were: (1) the shader of an effect names the kinds of field that the effect has; (2) attributes and another order of the function: 0 to 20 %, not worth a change of the shared function; (3) DXC, where the engine lets us: no problem at all,
but Unity on Direct3D 11 needs FXC; (4) `/Od` for such shaders: fast to compile, but it gives away what the shader is for. **(1) is built** (2027-01-01):

- **The converter knows every kind.** A row of an effect's Field table has its kind from the package for good. What comes from the scene (shapes of the game, particles, fluids, fields that other effects publish) fills a row that collects;
  it never adds a row and never changes a kind, and no function of a plugin sets one while the game runs. A Composite counts with the fields that it combines. `Tests --vela` compares the converter's answer with the block that Core
  packs, for every program of the samples and of the made-up effects that have the other kinds: they must be equal, not only enough.
- **Only a branch that no field of the effect can take is left out** (`Converter/Gpu/GpuFieldKinds.cs`): its condition becomes `false`. Each read keeps its own statement and calls the same function. What is not known keeps the whole function. A branch
  whose text the converter does not find is an error, so the function and the list cannot drift apart unseen. The shipped shaders and the packages are the same bytes as before.
- **Two effects can have the same packet and other kinds**, since a packet names a field only by its row. So the kinds belong to the identity of a written shader: its text, and the pool that it steps (see the plan below).
- **The values** (`Tests --vela-godot <godot> kinds`, Godot on one graphics card): every program of the samples and the made-up effects that reads a field, and every output of every row of their tables, have the same bits as with the whole
  function. With three hand-made tables 258 of all 8,232,960 values are off by one rounding (at most 1.2e-7): influence, density and temperature of a hand-made fluid. The statements are the same, so it is most likely the driver, which joins
  other multiplications with additions once the rest is gone; a constant in the shader cannot promise more.

| Update of a sample, `fxc` with `cs_5_0` | Whole function | Its own kinds |
| --- | --- | --- |
| `GpuRibbonDust`, 3 reads | 61.4 s, 5,692 instructions | 2.1 s, 1,894 |
| `GpuRibbonSleeve`, 2 reads | 20.0 s, 3,961 | 1.7 s, 1,588 |
| `GpuFluidVelocity`, 2 reads | 12.6 s, 3,607 | 0.7 s, 1,115 |

**The interpreter would gain less, and cannot have it.** `fxc` takes 249 s for it (measured beside other work, 163 s before), 194 s without Composite, 147 s with ribbons and procedural fields only, 126 s with fluids only and 96 s without any field. The shipped one plays every effect, so it needs every kind; only an interpreter made for one project could leave some out, and that file would have to be made again with each effect that brings a new kind. Nothing is built.

**The plan for handing the shader to Unity and Godot** (2027-01-01; nothing of it is built, it is decided after the timing). Lines are estimates from reading the places named here.

| | Godot | Unity |
| --- | --- | --- |
| What is written | In the package: for each Spawn and Update the pieces that differ from the shipped interpreter, as "so many bytes of the shipped text, then this text". A whole shader is 183 KB (47 KB zipped): the eight of `GpuFireworks` would make a package of 46 KB into one of 1.5 MB. The pieces, compared line by line for three samples, are 1 to 9 KB for each program, 6 to 19 KB for an effect before zipping | One `.compute` file for each different shader, in a folder beside the package, named by the hash of its text; effects with the same text share it. One file for all graphics APIs: with the kinds FXC needs no second file for DXC |
| Who compiles, and when | The game, the first time, as the interpreter today; `sharedCompute` keeps the binary for the next start (#311). Prewarm includes it | Unity, at the import. The importer puts a reference to the shader into the asset, so a build takes it along and leaves out those of deleted effects |
| Core (shared) | One optional row for each kernel: the hash of the shipped text it was made for, the kinds, the hash of the shader, and for Godot the pieces. Reading, checking, putting the pieces together: about 90 lines. `LiberaGpuWorkStep.reserved` becomes the number of the shader, which a dispatch carries to the engine; the same in the batch: about 25 lines | the same |
| Plugin | About 60 lines: compile it (`LiberaFxGodotGpuPrograms.cpp`), and take the pipeline of the dispatch's shader where the list is run (`LiberaFxGodotGpuWork.cpp`, one place for binding and one for the check) | About 110 lines: the reference in the importer and its dependency (40), a `LiberaGpuModule` for each shader, since its bindings and last constants belong to one `ComputeShader` (40), the choice in `LiberaGpuWork.Dispatch` (15), the check that the kernel is supported (15) |
| Converter | about 80 lines for the pieces and the row | about 60 lines for the files, and removing those that no package of the folder names |

- **The interpreter plays when anything is missing**, one Spawn or Update at a time, between any two steps, since both use the same buffers and the same packet, which stays in the package: there is no shader (an operator of a project's pack,
  an old package, Unreal); it was made for another version of the plugin (the hash of the shipped text, as for a project's own interpreter today); it is not compiled yet, does not compile, or its kernel is not supported (said once,
  with the compiler's message); or its kinds are not those that Core finds in the effect's fields. Core compares them once, when it loads the package: no work in a frame, and no field that silently reads as 0.
- **The pool's key gets the hash of the shader** as one more packet (`LiberaGpuPoolProgram.packets` is made for "what the engine tells programs apart by"). Then systems of one batch always have one shader. Without it two effects with one
  packet and other kinds would step with the shader of whichever came first.
- **Registers**: the buffer stays at first, because the interpreter may have to take over. Leaving it out is a step of its own, with its own measurement (160 MB with 1,000,000 particles and 40 words).
- **What is the same everywhere**: the live preview always uses the interpreter. PrepareSpawn, constraints, sort and drawing do not change. A setting of the project turns the written shaders off, for a comparison and for a driver that fails.
- **An Unreal package** has neither the row nor the pieces, and nothing beside it: Unreal keeps the interpreter until way A below is tried. The converter knows the engine that it writes for, so this is one condition. If one is found all the same, the plugin ignores it.
- **Tests**: every shared question about GPU Particles with both ways and the pictures compared; one for each reason to fall back, which must name the reason and draw the same; two effects with one packet and other kinds at once; a Unity build that holds the shaders.
- **Order**: Core's row and the number in the lists, then Godot (no new files, all in one place), then Unity. Stop after Godot if the timing in a game does not show what the bare dispatch showed.
- **Open**: whether Godot can compile such a shader beside the frame. Today `sharedCompute` compiles on the render thread, and the first play of an effect would stop for its shaders (24 to 42 ms each and the driver) unless it was
  prewarmed.

**Unreal: how a compute shader for each effect gets into a project and a cooked game** (2027-01-01, from reading the source of 5.8 and 5.9; nothing is built or run yet). The kinds of shader that belong to an asset are a
closed list in the engine (`SHADER_TYPE_LIST`: Global, Material, MeshMaterial, Niagara, OCIO, ComputeKernel, NNERuntimeIREE), so a plugin cannot add its own.

| | A. A compute shader of a material | B. Global shaders made from a list of files | C. ComputeFramework, or a shader map of our own |
| --- | --- | --- | --- |
| How | The import makes a material with one Custom node that holds the statements. One `FMaterialShader` in the plugin has the interpreter's text around it. The engine's volumetric clouds and Niagara's vertex export have such shaders, the second one from a plugin | At start-up the plugin registers one shader type for each file in the project's folder | A Compute Graph with a kernel from text; or the engine's own way built again |
| Lines in the plugin (estimate) | 150 to 200 | 100 to 150, and a list that must be in the game before the engine starts | A graph of ours would run through its worker, not in our order of passes: its shader class is private. Built again: about 1,700 lines in the engine for the map, the compile jobs and the cache alone |
| Cook and derived data cache | the engine's: the shaders are in the material's asset | the global shader map: every effect is always loaded, and an effect that comes later (DLC) cannot be added | the engine's, only for its own graphs |
| Live reload in the editor | the engine's, as for each material; until it is ready `TryGetShaders` says no and the interpreter plays | a changed file: yes. A new effect: only after a restart in 5.8 (types must be there at start-up; 5.9 has a switch for the editor) | as A |
| Only our shader is compiled | a class of ours from `UMaterial` gives a resource that refuses all others (`AllocateResource`, `ShouldCache`; Landscape does this for its thumbnails) | yes | yes |
| Platforms | where the engine compiles materials | all | all |
| Versions, risk | the functions needed are public and the same in 5.8 and 5.9. Risk: the text of a material around our statements makes the compile longer, and the statements have to stand in a function of the material | start-up order, staging | a beta plugin, off by default, would have to be on in every project |

**Recommended: the interpreter only in Unreal, until the timings say what an effect gains there. If it is worth it, way A.** The aim of version 2 is a small plugin, and A adds a second way to run, a class of assets and a step at the
import. Nothing is lost without it: the picture is the same, and the catalogue and the functions of Vela are shared either way.

**The smallest trial of A**: one shader class, one material made by hand in a test from the text of `GpuCurlTurbulence`, one step with both ways, the values compared as in `--vela-godot`; then the same in a cooked game. It must show (1) that
the statements compile inside the function of the material without a view, (2) how many shaders one effect compiles, and how long, (3) that the cooked game finds it. **Stop** when it needs a change of the engine or a private header, when 5.8
and 5.9 need different code, when an effect compiles more than our one shader for each program, when one takes more than 5 s, or after 200 lines without the cooked game. Then Unreal keeps the interpreter for good.

### 3.7 After P8: what is left of Carina, Pyxis and Vela, in the same version (user, 2026-12-31)

When the way Carina → Pyxis → Vela stands, the issues around it are worked off **together, as part of version 2** and not one by one later.

**The points of the review of 2026-12-31** (comment on #574). Each must be done or answered when version 2 ends:

| Point | Where |
| --- | --- |
| Three operation tables become one with types | P2 |
| The program says what it reads and writes; the particle layout comes from it | P3 |
| Lowerings that exist once for each target | P4 |
| Pyxis as text | P1 |
| `MayFail` keeps operations that nobody reads | P5 |
| Carina still has a word for the target: `particle.*` and `gpuParticle.*` | **done (P9, 2027-01-01).** A GPU particle is `particles(runsOn: .Gpu)` with `particle.*`. A file with `gpuParticle.*` is refused. Inside the converter the seven `GpuParticle` kinds stay: they are its form of a GPU system after the lowering, and nobody sees them |
| *Later work:* the Particle card compiled directly, without `GpuParticle` | `RunsOnLowering` would build the `GpuProgram` itself instead of a card with a `gpuState`; the readers of that state (`SpawnableGroupPackage`, `RenderProgramBindings`, `GpuKernelGroups`, constraints, Point Sets, Fields) would take the program and the renderers from the Particle card; the kernel view and the about 60 tests that write kernels as text need a text form of a `GpuProgram` that is no card |

**The issues**, by what they need. Each is read again first: some may be done by then and are only closed.

| Group | Issues |
| --- | --- |
| P9 Language | #621 the rest of formulas in number boxes; #612 Code node; the content of node packs in Carina; #361 old and doubled nodes |
| P10 Values between graphs | #561 values of the Effect Graph in GPU particles; #517 an own attribute on the width or colour of a ribbon; #523 a World Field that is searched once for each output (written, with #520 and #521: [field-kinds.md](field-kinds.md)). With #561, in this batch: the **Thickness of Scene Depth** becomes live. It is a constant in the shader of each reader, the one number of a Field that [field-inputs.md](field-inputs.md) cannot reach; until then its pin is refused with the reason |
| P11 Instructions and their speed | #270 passes and wide loops of the CPU VM; #151 stages that fall back to the interpreter; #225 the rest of the GPU format; #356 no limit of 32 operations in a material |
| P12 Contracts | #572 (P6); #581 its check list; #291 contracts that are generated; #512 the long compile of the GPU interpreter in Unreal, measured again when effects have shaders of their own |

An optimisation here is a pass over Pyxis (the table at the top), never a second way for one target, and one node keeps its own instructions.

## 4. Not in version 2

- Passes over the whole picture on a list; a renderer of our own.
- Loading without a stop of the game (#589): F1 and P6 take some of its work away. It is measured again after them.
- Reading files of old versions (#564), after the format is settled by P6.

## 5. Working on it

Three lanes that seldom touch the same files:

| Lane | Steps | Files |
| --- | --- | --- |
| Converter | P1 → P8, then P9 to P12 | `Converter/`, `Editor/Assets/Vm`, `Tools/Write-Vm*` |
| Frame | E1 → E2 → F2 (F1 later) → G1, G2 → F4 → F7 | `Core/Source/Host`, `Core/Source/Gpu`, the playback part of the plugins |
| Drawing | F3 → F5 → F6, G4 | `Core/Source/Renderer`, the renderer part of the plugins |

F8 grows with each step. #609 (asset adapters) fits beside them at any time.

- E1 comes first and lands alone: it moves files that the frame and the drawing lanes change afterwards. Until it is in, only the converter lane and F3 in Core work.
- P2 and F5 change the most and land alone.
- Each step lands on the batch branch only with the same picture in three engines. After F2, F5 and P4 all shared questions run in the three engines.
- One comparison of times with the start of the batch at the end, with the computer quiet. Between, a time is taken only for F5 and P7.
- The C API changes in F4 and F5. Both are done before the RC.

## 6. Decided (user, 2026-12-31)

1. The frame of section 2.2 takes the place of the single functions of `GpuWork.h` in the C API: an own engine has one way.
2. The draw list starts with sprites in Unreal and has the stop rule of section 2.5.
3. A value that nobody reads no longer warns on the CPU (P5). Nothing that is seen changes.
4. Pyxis → Vela is built for a clean way from Carina to the shader, also where it is somewhat slower. Speed is measured but does not decide (this took the place of "trial only" on the same day).
   The content of node packs in Carina comes after it, in version 2 as well (P9).
5. What a game needs and what the editor needs stand in modules of their own (section 2.6). This comes first.
6. What is left of Carina, Pyxis and Vela is worked off together after P8, in version 2 (section 3.7).
7. First goal for the lines of the runtime (section 2.7): 35,300 (Unreal), 26,200 (Unity), 36,400 (Godot). The final goal is set after the trial with sprites, F5.
8. These numbers are a stage on the way, not the end. A comparison on 2026-12-31 with an open source effect plugin for Unreal: its connection to the engine has about 7,400 lines, because its shared code makes the
   vertices and calls the engine to draw them. About 27,000 lines of ours do work that it has too (components, playback, assets, CPU sprites and models; sorted by file name, so roughly). So:
   - After E1 and before F2 and F5, these lines are read with one question: why does the plugin need this?
   - The trial F5 writes the smallest draw executor anew and adds only what is missing. It does not cut down the present code.
9. Taken by recommendation on 2026-12-31, the user can still change them before H3: saved levels and Blueprints get a one-time upgrade when the two components of Unreal become one; the public components for the editor connection
   and the live game stay in the runtime as small classes with their saved properties, and their work is in the development module (changed 2027-01-01: no redirect is needed, and a Shipping game loads a
   Blueprint that holds one; there it does nothing); a GPU effect without a package is gone (2027-01-01, section 2.10), before H3.
10. **The last goal (user, 2027-01-01): a new value, a new rule of how particles are born or how time runs, or a new node touches no line of a plugin.** It depends on the node: one that needs something
    only an engine can do (a new kind of resource, a pass of the engine, its scene) still touches the plugins, and only for that part. The numbers of point 7 stay as a guard, they do not decide.
    The GPU program without an effect went for this reason, too: each new value of a program had to be read, saved and given in two ways (section 2.10).
11. **F5, F6 and G4 are one piece of work** (user, 2027-01-01), after F2 and F3 are in all three engines. The order of the steps is F2, F3, then this. It begins with a trial in Unreal that looks only at the
    picture and the time; if sprites get slower than the measurement can tell apart, we stop. Lines are judged after F6: each engine must have fewer than today. *Why:* F5 alone adds lines, because the old
    sprite code is still needed until F6 (`draw-list.md`, section 9).

## 7. Public C++ names of the Unreal plugin that are gone or changed (for the release notes)

None of them was a Blueprint function, and neither docs, examples nor samples name one. For games stay: `ReadRootValue`, `ReadChildValue`,
`ReadCpuParticleCount`, `ReadCpuParticleAt`, `ReadCpuParticleBatch`, `ReadRenderBlend` and `SetRenderInterpolation`.

| Step | Name | Use instead |
| --- | --- | --- |
| H1 | `ULiberaSpawnableComponent::ReadCpuParticleTiming` | `ReadCpuParticleBatch`, which gives age and life too |
| H1 | `ULiberaSpawnableComponent::ReadCpuFieldBatch` | nothing; nobody called it |
| H1 | `ULiberaSpawnableComponent::GetRootRenderView` | `DrawsRootRenderView` says whether a view draws it |
| H1 | `ULiberaSpawnableAsset::HasUniqueResourceOverride` | `FindResourceOverride` |
| H1 | `FLiberaGpuEffectRuntime::GetPreviewBounds`, `LocalPreviewBounds` | nothing; the runtime measures the bounds itself |
| H1 | `FLiberaGpuEffectRuntime::GetSceneViewExtension`, `IsGpuBatching`, `GetDecalReadbacksQueued` | nothing |
| H1 | `FLiberaGpuCpuSprites::IsConfigured`, `FLiberaGpuMetaballSurface::GetMaxVertices` | nothing |
| – | `ULiberaGpuEffectAsset`, `ULiberaEffectComponent::GpuEffect` and `SetGpuEffect`, the import of `.lfxgpu` | an exported package (`.lfxp`) in **Package** |
| G5 | `FLiberaLiveGameSession` | the same class, in the module `LiberaLivePreview` (not in Shipping games); `ULiberaLiveGameEndpointComponent` stays where it is, and in a Shipping game it does nothing |
| G5 | `SetLiberaEditorConnectionMaker`, `FMakeLiberaEditorConnection` | `LiberaLivePreviewParts()`; for LIBERA FX itself |
| G5 | `FLiberaDebugDrawScope` | nothing; it belongs to the preview |
| G5 | `FLiberaProfileMeasurement` | nothing; no function gave one |
| G5 | `ULiberaSpawnableComponent::AttachExecutionDebugger`, `ULiberaEffectComponent::AttachPackageDebugger` and `AttachExecutionDebugger` | the same functions; in a Shipping game they answer `UnsupportedBinary` now |
| H2 | `ULiberaSpawnableComponent::GetHostToRead` | `AccessHost`; for LIBERA FX itself |
| H2 | `ReadCpuParticleRender`, `ReadCpuParticleMaterialBatch`, `ReadCpuParticleMaterialCustom` of the same class | `ReadCpuParticleBatch` |
| H2 | `ReadFixedStep`, `ReadFixedStepValue`, `ReadGpuStep`, `ReadGpuBirthSpread`, `ReadScopeEmissionEnd`, `ReadScopeEmissionWindow`, `TakenGpuBirths`, `IsGpuSystemStopped`, `HostQualityTier` | nothing; only the draws of LIBERA FX need them |
| H2 | `ReadInstanceAnchor`, `ReadPointSet`, `ReadWorldFieldGpuData`, `ReadFieldOrigin`, `ReadGpuPointSetReadBack`, `SetGpuPointSet` | nothing, as above |
| H2 | `SetGpuFieldSource`, `SetGpuFieldSourceDrawMatrix`, `IsGpuFieldSourceCollected`, `SetFieldSourceScope`, `SetFluidFieldSource`, `SetFluidGrid`, `GetFluidFieldSourceReaders`, `SetParticleFieldSource`, `IsParticleFieldSourceCollected` | nothing, as above |
