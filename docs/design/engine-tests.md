# One test for every engine

Issue #602. Status: in use; the old tests move over one after the other.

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

- A scene is an effect of the fixtures, the systems that are read (by the role names of the text file beside the effect), and steps:
  `step` (frames of 1/60 s, with the owner moving and turning), `read`, `signal` (the game sends one), `finish`, `stop`, `until_finished`.
- A read has the living particles of each system, whether the effect still plays, the Signals that the game has heard so far (`heard`), and
  what a GPU system that is born from events has counted itself (`births`).
- `must(condition, text)` says what is wrong, with the numbers.
- `WITHOUT = {'godot.gl_compatibility': 'why'}` leaves out an engine or one renderer of it. The reason is shown in the table.

## Coordinates

All numbers, of a scene and of a record, are in the axes and metres of the effect. A player turns the way of its owner into the axes of its
engine (Godot's Z points the other way). So every engine must read the same numbers, and the judge compares them: where `check` is content
with two renderers, but one read another particle or a value that is more than `APART` (2 mm) away, the run is red. A test may set `APART`.

## The table

One question is one row, one renderer of an engine is one column, and a cell is `PASS`, `FAIL` or `NONE` (not asked, with a reason). A
missing record is a `FAIL`: an engine that did not play a scene has not passed.

## What stays by hand

What only one engine has: its editor's windows, its assets, its animation tools. Such a test stays in the language of the engine.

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
