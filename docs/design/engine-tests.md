# One test for every engine

Issue #602. Status: in use. The old tests moved on 2026-12-30; what is still written by hand has its reason [below](#what-stays-by-hand).

The same question used to be written three times: in C++ for Unreal, in C# for Unity and in GDScript for Godot. The three drifted apart
(a check that one engine has and another does not), and nobody could see what an engine was never asked. Now a test is written once.

## Who does what

| Part | Where | What it does |
|---|---|---|
| Test | `Tests/Engines/<name>.py` | the question, the scenes to play, and what must be true of what the engines read |
| Player | one for each engine: `LiberaEngineTests.cpp`, `LiberaEngineTests.cs`, `engine_tests.gd` | plays every scene in one start of the engine and writes down what it read; it judges nothing |
| Judge | `Tools/Engine-Tests.py`, `Tools/liberatools/engine_tests.py` | writes the scenes for the players, judges the records and prints the table |

A player has no knowledge of a test. A new test needs no line in an engine, unless it needs a step that the players do not know yet.

## A test

A Python file whose first line of text is the question. `SCENES` names what is played; `check` gets one record for each scene.

```python
"""A life of n whole steps ends in step n, on the CPU and on the GPU."""
scene = Scene('spread-births/life-steps.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0})
```

- A scene is one or more effects of the fixtures (`Effect`: its place, the systems that are read, the textures and meshes that it is given)
  and steps. The words, each with its explanation, are the methods of `Scene` in `Tools/liberatools/engine_tests.py`:
  - time: `step` (frames of 1/60 s, with the owner moving and turning), `pause`, `restart`, `play`, `stop`, `finish`, `until_finished`;
  - the owner: `place`, `new_parent`, `report_jump`, `report_discontinuity`;
  - the game: `signal`, `set`, `clear`, `set_initial`, `clear_initial`, `set_instance`, `tier`;
  - the world: `publish` (points under a shared name), `move_source`, `remove_source`, `field_source`, `change_field`, `receiver`, `camera`;
  - what is written down: `read`, `picture`, `water`; `lose` drops read-backs of the GPU on their way.
- A read has the living particles of each system, what a GPU system that is born from events has counted itself (`births`), the Signals that
  the game has heard (`heard`), the values of the effect, its statistics, its fluids, and whether it still plays. `told` has what the
  plugin wrote into the log.
- `step(rendered=True)` gives the engine a frame of its own after each step. What comes back from the GPU, and pictures, need it.
- A scene with a `View` is seen by a camera without perspective, in black, under a white sun that shines straight down. `picture` keeps
  what it shows, and `check` asks for the color at a place of the effect. Unity plays such scenes in the built-in pipeline and in URP, which is a column of its own.
  The window has a camera too, so every picture also asks what a second camera changes.
- `View` says how the camera stands: `metres` (height of the view), `eye`, `at`, `up`; `fov` gives it perspective, `ground` a black floor, `white` a white
  one, `sun` turns the light, `size` is the picture. `look` changes the view in the middle of a scene, `beside` is a second camera.
- `Picture` answers in the coordinates of the effect: `at(place)` is the color there, `where` its pixel, `ray` the line of sight through a pixel, `bright`
  the brightest color. Colors are as written in the picture (sRGB).
- `spline` gives the owner a path, `signal_at` sends a Signal with a place, `turn_sun` turns the light, `fact` reads a number from a fixture's own file.
- `Scene(only='unity')` is for a scene that makes sense in one engine only. Say why in the test.
- `must(condition, text)` says what is wrong, with the numbers.
- Godot's Compatibility renderer and Unreal's mobile one (`LIMITED`) have no GPU particles and no moving textures. They answer only the scenes
  that name them: `Scene(..., also=LIMITED)`. `record.gpu_parts` says whether the parts on the GPU must be there.
- `record.engine` is `godot`, `unity` or `unreal`, for a value that an engine rounds in its own way. Say why where it is used.
- `WITHOUT = {'godot': 'why'}` says that an engine, or one renderer of it (`godot.gl_compatibility`), has no such feature. The question is
  written for all engines all the same, and the engine plays it: its answer is `OK` as long as it is wrong. When it is right one day, the
  run is red until the line is taken out. The test says so and never the engine, or a broken feature would excuse itself.

## Coordinates

All numbers, of a scene and of a record, are in the axes and metres of the effect. A player turns the way of its owner into the axes of its
engine (Godot's Z points the other way). So every engine must read the same numbers, and the judge compares them: where `check` is content
with two renderers, but one read another particle or a value that is more than `APART` (2 mm) away, the run is red. A test may set `APART`.

## The table

One question is one row, one renderer of an engine is one column, and a cell is `PASS`, `FAIL`, `OK` (the engine has no such feature) or
`NONE` (this renderer is not asked). A
missing record is a `FAIL`: an engine that did not play a scene has not passed.

`Tools/Engine-Tests.py check <records>` takes `--expect <r1,r2,...>` with the renderers that must answer (`godot.forward_plus`,
`godot.mobile`, `godot.gl_compatibility`, `unity.builtin`, `unity.urp`, `unreal.deferred`, `unreal.forward`, `unreal.mobile`). When `--expect`
is left out, at least one renderer of each engine (`godot`, `unity`, `unreal`) must answer. An expected renderer without a folder or with an
empty one, an unknown folder, or a folder not named in `--expect` is a `FAIL`. A run of one engine alone passes `--expect` with its
renderer.

## One feature, one question, one place

A test that each engine has under its own name gets forgotten in one of them. So, as far as it can be, **one feature has one test, and it is
written here, once**. A red one says what is wrong, where and with which number, so nothing has to be split to find the place.

`Tools/test-features.json` has the list, in the feature graph: each feature has its `questions`. `{}` is a test of this folder. Any other
names its tests for the three engines and says why it is not here: `byHand` with the reason, or `toShare` until somebody moves it. An
engine without a test needs its reason too: `without` (it has no such feature) or `open` (nobody asks it yet).
`Select-Tests.py --check` refuses an empty cell, a question by hand without a reason, an engine test in no question and a question in two features. It prints how many are left;
[feature-graph.md](feature-graph.md) shows them feature by feature.

A new feature adds its question here, for all engines, also for the ones that do not have it yet (`WITHOUT`).

## What stays by hand

A test stays in the language of its engine when the thing it asks about is written in that engine only, so that a shared question would need
a part of its own for each engine anyway.

| What | Why |
|---|---|
| Editor windows, Inspector, import, packages that are refused or replaced, library bundles, texture assets, live preview, debugger, profiler | they are the engine's own tools and files |
| Clips, Timeline, Sequencer, AnimationPlayer, `playback_frame` | the animation tools differ; what they play is one table for all three already (`playback_table`) |
| The scripting API: handlers, coroutines, Globals, game tags, Blueprint, initial values, `instance_io` | the names, threads and errors of each language |
| Instance limit, Signal values, `budget`, thread provider, game without graphics | settings and messages of each engine |
| Materials of the project: Engine Material, material parameters, Lit Sprite, decals, render targets, a fluid in a material | the material language of each engine is what is asked about |
| Scene Depth and Post Process as a camera sees them, exposure | hooks into each engine's frame. What a given depth does is shared (`scene_depth`) |
| "Saves work": culling, LOD, Per-View, metaballs, batched and instanced draws, CPU sprites and models on the GPU | no picture shows it: the tests count what each plugin builds and sends |
| Skeletal meshes, bones as slots | the skeleton and scene tree of each engine |
| Memory: pools, leftovers, shared programs, shader cache, end of the game | what each engine allocates and frees |
| GPU arithmetic (canonical results, noise, sort) | runs a kernel alone, without an effect |
| Samples as pictures | for a person to look at; Godot only |

The feature page has every one of them with its reason, and which engine nobody asks yet.

## When an old test may go

Only when the new one notices the same deliberate faults. A fault goes into the shared Core or into the adapter of one engine; both tests
run, and both must be red.

### The trial (2026-12-30)

Eight faults, each in the three engines: seven in the particle program of the GPU, the last in the adapter of each engine. "old" are the tests that ask the same question by hand.

| Fault | Godot old | Unity old | Unreal old | the shared test |
|---|---|---|---|---|
| a birth stays at the place of the emitter | red | red | red | red in all three |
| a life of whole steps ends one step late | red | **green** | **green** | red in all three |
| a birth lives through its first step as a whole | red | red | red | red in all three |
| a particle that stays ends early | red | red | red | red in all three |
| the last birth of a step is lost | red | red | red | red in all three |
| Time Since Finish is one second too large | red | red | red | red in all three |
| each event gives one birth too few | red | red | red | red in all three |
| events give births also after Finish | red | red | red | red in all three |

### The move (2026-12-30)

About fifty more faults, in ten rounds, each built into the three engines. Every shared question was red in each engine at least once, and
the old tests went only after that. Some old tests had not noticed the fault that the shared question saw:

| Fault | Old test that stayed green |
|---|---|
| an effect's origin is one percent off | Unreal, placed pictures |
| the warm-up is twice as long | Godot, Effect nodes |
| the size of a GPU model is wrong | Unreal, GPU model |

The shared pictures also found two mistakes of the plugins that no old test had asked about:

- **Unreal:** a Flow Map of a texture that was made in the same frame never started.
- **Godot:** with two cameras, sprites that face the camera lost their place in the Draw Stack.
