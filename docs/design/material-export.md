# Procedural Materials as shaders of the engine

Issue #357 (what may follow it). Status: study, 2026-12-22. **Nothing here is built**, except the
import of textures as assets (section 9). The pixel interpreter of
[procedural-textures-2.md](procedural-textures-2.md) goes in as it is; this text is about what could come after it.
The numbers are from a throw-away generator, on one machine; the milliseconds are still to be measured (section 6).

## 1. The question

A Procedural Texture is baked by a compute shader and then costs one read. That stays. A Procedural Material runs in every
pixel, and today one shader, the interpreter, runs all of them: it reads the steps of the program as data. That gives

- values that change at once, with no compiler, in the editor and in a game;
- one shader for all materials, compiled once, and packages that need no compiler.

It costs a loop, a choice of operation and a choice of register in each step of each pixel, and a limit of 8 registers.
Could the program be written out as a real shader instead?

## 2. One source: the packet becomes `.lsl`

Nothing may be maintained twice. So there is no generator for each engine. The converter writes the **packet** out as one
portable `.lsl` function, and the backends that make every other shader of LIBERA FX
(`SDK/LiberaFx.Shaders.Backends`) make USH, HLSL and the Godot language from it:

```
float4 EvaluatePixel(float2 uv, ParticleMaterialValues particle LIBERA_CONTEXT_PARAMS)
{
    float2 pixelSize = LIBERA_PIXEL_SIZE(uv);
    float4 v0 = PixelImage(1030u, 0u, 0u, 0u, float4(uv, 0.0, 1.0), LIBERA_CONST(Values)[0], ...);
    v0 = PixelFinite(v0) ? clamp(v0, ...) : float4(0.0, 0.0, 0.0, 0.0);
    float4 v1 = PixelMaths(1002u, v0, v0, LIBERA_CONST(Values)[1], ...);
    ...
}
```

- Each step is one call of the function that the interpreter calls. The compiler of the shader removes the other
  operations, because the number of the operation is a literal.
- The input is the packet, not the graph: fusing, removing steps and checking are done once, before it.
- `EvaluatePixel` keeps its name and its parameters, so every shader around it (particle, model, ribbon, sprite) can include
  either one.
- The test is a picture: the interpreter and the generated shader must give the same one, for every operation and every
  bundled material. Not the same bits: a compiler may fold and reorder literals. The limit is that of the parity tests.

**This route was tried and works.** A script of about 60 lines wrote twelve programs as `.lsl`, and the unchanged command
`LiberaFxConverter shaders` made the files of the three engines. The Unity ones compile with FXC and DXC (section 4). The
Unreal and Godot ones were written, not compiled.

### What must change in the shared source

1. `PixelInterpreter.lsl` is cut in two files: the operations, and the loop with its registers. A generated material imports
   the first. A move, no new code.
2. `PixelRow` becomes a `LIBERA_INSERT`, so that ramps and curves read the values of the material instead of the rows of the
   program. The script replaced the line.
3. Tables stay values, also in the literal variant. Portable `.lsl` has no constant arrays; written as a chain of `if`s, the ramps of the
   flames made 72,000 DXC instructions in 228 s, and FXC failed. Read from the values they make 3,700 in 7 s.
4. The loop hint of `PixelMaths` must go in a generated shader: with a literal exponent FXC stops with X3531 ("can't unroll
   loops marked with loop attribute"). Found with the fireworks.

## 3. Literals, or a block of values

| | Literals | Values |
| --- | --- | --- |
| In the shader | the steps and the constants of their inputs; ramps and curves are values here too | the steps only: the **shape** of the graph |
| A changed number | another shader: compile | a parameter: at once |
| Two materials of one shape | two shaders | one shader, two sets of values |
| A value wired from the effect graph | must be a parameter anyway | a parameter like the others |
| The compiler can fold constants | yes | no |

The shape is: the steps, which input each one reads, where its table begins, and the output. The keys of a ramp or a curve
are values, also their number.

**How many shaders the bundled content needs** (the samples and modules in `Editor/Assets`, 78 effects with materials):

| | Programs | Different programs (literals) | Shapes (values) | Most in one effect |
| --- | --- | --- | --- | --- |
| Procedural Materials | 139 | 22 | **15** | 3 |

96 of the 139 have the same shape. The packet stores equal constants once, so two graphs of one shape whose
numbers happen to be equal in one of them count as two shapes; a generator that numbers each input separately would find
at most as many. Real projects have more pictures of their own than the samples do.

## 4. What the compilers make of it

The Unity file, with a small pixel shader around it, compiled from the command line on a machine that did other work: compare the
sizes, take the times as an order of size.

Instructions in the file, and the time of one compile:

| Program | Steps | FXC, literals | FXC, values | DXC, literals | DXC, values |
| --- | --- | --- | --- | --- | --- |
| *The interpreter, any program* | | *2,976 in 6.3 s* | | *4,809 in 0.6 s* | |
| Light | 2 | 14 in 0.1 s | 18 in 0.0 s | 57 in 0.5 s | 67 in 0.1 s |
| Tornado | 14 | 613 in 0.3 s | 746 in 0.2 s | 1,148 in 1.4 s | 1,439 in 1.0 s |
| Smoke | 23 | 759 in 0.5 s | 916 in 0.3 s | 1,542 in 2.9 s | 1,979 in 1.5 s |
| Fireworks | 16 | 647 in 0.3 s | 675 in 0.3 s | 934 in 1.2 s | 1,400 in 0.8 s |
| Soft flame | 49 | 1,941 in 3.2 s | 3,090 in 3.5 s | 3,706 in 7.1 s | 5,999 in 5.5 s |
| Toon flame | 49 | 1,917 in 3.0 s | 3,066 in 3.4 s | 3,661 in 6.1 s | 5,954 in 5.6 s |
| 8 layers blended by masks | 82 | 4,224 in 3.9 s | 4,670 in 4.9 s | 7,478 in 8.5 s | 8,861 in 9.7 s |
| 8 layers blended by masks, normal map | 333 | 16,902 in 88 s | 18,202 in 202 s | 29,775 in 52 s | 34,372 in 78 s |
| 10 layers added, one mask in ten places | 45 | 2,676 in 1.2 s | 2,931 in 1.7 s | 4,580 in 3.7 s | 5,481 in 4.7 s |
| Magic circle | 37 | 805 in 0.4 s | 1,037 in 0.6 s | 2,080 in 2.1 s | 2,459 in 2.4 s |
| Smoke with light | 77 | 2,755 in 1.4 s | 3,882 in 2.7 s | 5,075 in 6.4 s | 7,564 in 7.7 s |
| 12 patterns, each read for colour and for edge | 57 | 3,713 in 3.2 s | 4,011 in 3.9 s | 5,915 in 4.5 s | 7,288 in 6.3 s |

- The interpreter's instructions run once for each step, the others once for each pixel, so the sizes are not the speed.
- **One named property for each value**, which a saved Unity material needs (section 5), instead of an array: the same number of instructions with both
  compilers, for the four bundled programs. Rows of ramps and curves are looked up by number and stay in the array there. Its milliseconds come with the same run.
- **Values against literals:** 4 to 60 % more FXC instructions and 15 to 63 % more with DXC, most in the two flames, where many constants
  fold away. Compile times are alike below 100 steps. What it means in milliseconds is for the run in Unity.
- Up to about 80 steps a shader compiles in seconds with either compiler. 333 steps (a Normal Map that runs its picture four times) take one to
  three minutes. A written material needs a limit too, and the advice to bake such a height stays.
- One compile is not one material: multiply by the kinds of draw, blends and passes (section 6).

## 5. For each engine

What #326 does already the same way: `shaders --project` composes a module in the converter, checks it with
`PortableSource.Check`, sends it through the same backends, writes only what changed, and names the version of the shipped text
it was made from. The rules of its section 8.7 (compile with DXC before an engine sees the file; fall back when a shader does
not compile) are needed here too. Different: #326 makes one shader for a project, this makes one for each shape.

**What the backends have, and lack, for a pixel stage.**

| Need | Today |
| --- | --- |
| A material library without an entry point | there: the `material` profile. `EvaluatePixel` comes out of it now |
| Textures | `LIBERA_SAMPLE_LEVEL` only: always level 0, no mip levels. The same as the interpreter, so nothing is lost; a better picture far away would need a `LIBERA_SAMPLE` with derivatives, which exists only in pixel code |
| Derivatives | `ddx` / `ddy` are mapped for Godot, `fwidth` has the same name everywhere. Enough: `LIBERA_PIXEL_SIZE` is taken once |
| The block of values | an array constant works in compute and in Unity. The Unreal and Godot material profiles do not declare resources (`declareResources: false`); each needs a snippet, as the program texture has now |
| Output files | the paths are fixed in `.shader.json`, below the plugin. A generated material needs its path and its name given by the caller, as `Compose` of #326 does. The Godot backend writes C++ strings; a `.gdshader` needs the bare text |
| The engine's lighting | none. LIBERA FX's materials are unlit in all three engines today, so an equal picture needs none. Lit materials are another feature: more outputs (normal, roughness), and each engine's own surface code around the function |

**What remains by hand for each engine**

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| Asset | a `.shader` with the passes of `LiberaProcedural.shader` (URP, HDRP and Built-in; forward, depth, normals) and one other include line. The passes must stay one file: a template that both use | a `UMaterial` per draw kind and blend, made by the code that makes `M_Procedural_*` now, with another text in the Custom node | a `Shader` with the text that the plugin puts around the function now |
| Who makes it | the converter writes the file or the ScriptedImporter adds it to the asset | the editor module at import: a `UMaterial` cannot be written from outside. The include goes into a mapped folder; `/LiberaProject` has the limits of section 8.7 of [shared-contracts.md](shared-contracts.md) | the plugin, from text in the package; also in a running game |
| Values | one named `Vector` property for each row: arrays are [not saved in a material asset](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/Material.SetVectorArray.html). `SetVectorArray` is for the measurement only, which has both forms | a Custom node has no array input: a small texture of rows, as the program is today, or one vector parameter for each row | `uniform vec4 _Values[N]` |
| A package loaded in a running game | **cannot compile**: interpreter | **cannot compile**: interpreter | compiles; a stop at first use |

So the interpreter stays in every engine, whatever is decided: for packages that come without shaders, for the editor, and as
the way back when a shader does not compile.

## 6. What it costs, what it gives

**Costs**

- *Shaders and pipeline states.* One shader for each shape, times the kinds of draw (sprite, model, ribbon, metaball), times the blend
  and side variants, times the passes. In Unreal the 24 masters are that product for one interpreter; every shape
  would have its own row of it. Only the combinations an effect uses may be made.
- *Compile time at import*, section 4, times those variants, on every machine without a shared cache.
- *First use.* A pipeline for each shader, where the interpreter needs one for all. The prewarm of #304 must know the list.
- *Batching (#265, #300).* Draws merge when shader and values are the same. The program is in the batch key today as well, so two
  different materials do not merge now either; copies of one effect merge as before. What is lost is only the shared
  pipeline between draws, a cheaper change of state. In Unity the values of one shape can be in the property block.
- *Live preview.* None, if the editor keeps the interpreter (section 7).

**Gives**

- *Speed.* The size of it is **not known yet**: the run in Unity compares the interpreter, literals and values in the same
  rounds, for the twelve programs of section 4. The result goes here. What the interpreter costs in Godot is measured: section 6.1.
- *No limit of 8 registers.* The compiler of the shader finds its own. But a material that has only a generated form play on the
  interpreter of a game; sections 7.4 and 7.5 say what happens then.
- *Imported models (#380).* Mostly not a question of the generator: the interpreter needs the same shader around it for
  the engine's mesh. A generated `UMaterial` or `.shader` does make it an ordinary material that any mesh takes.
- *Vertex movement (#379).* A real gain. The part of the program that World Offset needs becomes a function of its own in the
  vertex stage, only in the materials that use it. With the interpreter, every shader gets a second copy or a second set.
- *An artist goes on with the material in the engine.* True for Unity and Godot text. In Unreal the picture is a call in a Custom node,
  not a graph of nodes, so there is little to edit. An edited copy is no longer updated by LIBERA FX in any engine.

### 6.1 What the interpreter costs in Godot

Godot 4.8, Forward+, AMD Radeon RX 6700 XT, 1280 × 720, 2026-12-25. The PC did other work at the same time (builds and other
engines), so take the times as an order of size. **No written shader was measured**: this says what there is to gain, not how much of it
a written shader gets.

*The price of a pixel.* Four transparent cards, each larger than the picture, so 3.7 million pixels a frame. The same picture without
them takes 0.80 ms, which is taken off. Steps are those of the compiled program. Each value is the middle of 120 frames; where two runs
differed, both are given.

| Material of the cards | Steps | Frame | For the cards | For one pixel of one card |
| --- | --- | --- | --- | --- |
| None: the built-in sprite | (its own shader) | 1.44 ms | 0.6 ms | 0.17 ns |
| One colour | 0 | 2.18 ms | 1.4 ms | 0.4 ns |
| Soft round light | 4 | 6.4 ms | 5.6 ms | 1.5 ns |
| Cloud, with a noise texture | 12 | 10.6 to 11.2 ms | 9.8 to 10.4 ms | 2.7 to 2.8 ns |
| Bolt, with a texture of distances | 12 | 10.9 to 11.5 ms | 10.1 to 10.7 ms | 2.7 to 2.9 ns |
| Flame, with a noise texture and Depth Fade | 14 | 11.4 to 11.9 ms | 10.6 to 11.1 ms | 2.9 to 3.0 ns |
| Streak | 16 | 12.8 to 14.3 ms | 12.0 to 13.5 ms | 3.3 to 3.7 ns |

So a pixel costs about 0.4 ns, and 0.2 to 0.3 ns more for each step. One card of 12 steps over the whole picture takes about 2.6 ms
at 1280 × 720. The built-in sprite takes 0.16 ms for the same card.

*What it does to an effect.* The weather of a short film, the slowest frame of each part. Each frame has 1.34 ms in it for the
letters behind and the bloom.

| Part | Before | After | What was changed |
| --- | --- | --- | --- |
| Light from the sky | 9.3 ms | 1.8 ms | the wide cards are built-in sprites: about 200 thin strips, and the bloom makes them soft |
| Lightning, two strikes at a time | 9.4 ms | 3.3 ms | a program of 12 steps instead of one of 72, a smaller halo, no size after the last drawing |
| Clouds | 5.8 ms | 3.3 ms | 44 cards instead of 130, no Depth Fade |
| Rain and its rings on the floor | 2.4 ms | 1.5 ms | the drops are built-in sprites (1,000, before 800), fewer rings |
| Nine cuts of a sword | 2.2 ms | 1.6 ms | an arc has no size while it is dark |

- More than the material changed in most rows, so they show what an author can reach today and not the share of the interpreter.
- With the cards out of view the cost is gone, and without MSAA it is nearly the same: it is the work for each pixel.
- A sprite whose colour has no strength costs as much as a bright one. A size of 0 costs nothing.

## 7. Four ways

| | (a) Always the interpreter | (b) Interpreter in the editor, generated in the shipped game | (c) On request, for one material | (d) The converter chooses: simple ones interpreted, complex ones written |
| --- | --- | --- | --- | --- |
| Changing a value | at once | at once in the editor; a parameter in the game | at once; a parameter once exported | as (b) |
| Compile time | none | every shape | what was asked for | the complex shapes |
| Speed in the game | as today | best | best where asked for, if somebody thinks of it | best where it matters |
| Larger than 8 registers | refused, or computed again | plays | plays when exported | plays |
| Two forms of one picture | no | everywhere | where asked | the complex ones |
| Work for the author | none | none | must know what is slow | none, and can overrule it |
| A package at run time (Unity, Unreal) | works | interpreter | interpreter | interpreter |

**Recommendation: (d), the user's proposal, with values instead of literals.** It is better than (c), which an earlier version of this text
recommended: an author should not have to know which picture is slow, and the converter does know. (c) stays inside it, as a setting. The
machinery is the same, so the order of work is: the written form and its picture test, then the setting, then Auto.

### 7.1 What is complex

A material is written out when one of these is true:

1. **It does not fit.** Its values cannot be placed in 8 registers, or placing them means computing much again. The compiler knows both
   (`TooLarge` and `ComputedAgain`, 042eadb66, another branch). Refused today; it would play.
2. **It has more steps than a line L.** The line is a number of **steps**, not the weight that the cost display shows. The interpreter's
   own cost, reading a step and choosing, is paid once for each step. A noise costs about the same in both forms, so a picture of two
   heavy noises is expensive and still gains little. The weight stays what the author sees; it is not what decides. *This is
   reasoning; the run in Unity tests it, with programs of 1 to 64 plain steps beside the real ones.*

L is one number in the converter, the same for all engines, so that a project behaves the same everywhere.
It is not known yet: it comes from the run (section 6). **If the written form already wins clearly at 1 or 2 steps**, speed is no reason to keep simple
materials on the interpreter. The reasons left are the number of shaders, the first use and packages without shaders, and the text will say so.

A written material is compiled from its own packet, with the registers of a bake (128): nothing is computed again. For the
picture of 12 patterns that is 45 steps instead of 57.

### 7.2 The setting

`Shader: Auto / Interpreter / Engine material` on the Procedural Material, with Auto as the default.

- The cost display shows the result and the reason in one line: "Interpreter: 5 steps", "Engine material: 45 steps, more than L",
  "Engine material: needs 13 values at one time". A click on the reason goes to the setting.
- *Interpreter* on a graph that does not fit gives the error of today, with the node that should become a texture.
- *Engine material* on a simple graph is allowed; the line names the cost: one more shader.
- Auto decides when the package is made, never while editing, so a graph that goes to and fro over the line starts no compiler.

### 7.3 The picture must not change at the line

Both forms call the same functions of the same file, from packets that the same compiler made. The test renders **both ways**, for every
operation, every bundled material and the pictures of section 4, in each engine, and compares within the limit of the parity tests. It uses the
setting to force each form, whatever Auto says. An Auto that is wrong then costs speed, never a picture.

What can differ by a little: a compiler that folds or reorders, and a value computed again. Where a picture depends on such bits (a
checker's edge, a step), single pixels may move. That is so today between two engines.

### 7.4 A graph that does not fit, while it is edited

The editor and the live preview always run the interpreter; only its register form differs.

- The small pictures in the editor have the registers of a bake already and show every graph.
- The live preview in an engine would use the form with 32 registers (`LIBERA_PIXEL_LARGE`, the same source, one define) for graphs that do not
  fit 8. Of the designers' pictures measured, none needs more than 13. It is a second set of shaders **in the editor only**: the game does not have it. In Unreal that
  is up to 24 more masters to store or make at first use, so make them when the first such graph is opened.
- Above 32: a message, and the node to make a texture. A written shader would take it, but the author could not see it while editing.
- The preview's speed is not the game's. The cost display must say so when the material will be written.

### 7.5 Packages loaded in a running game

Unreal and Unity cannot compile there; Godot can. A package therefore always holds the interpreter's packet **as well**, when there is one:

- It fits 8 registers, perhaps with values computed again: it plays on the interpreter, slower, with the same picture.
- It does not fit at all: the converter warns when the package is made, and the engine refuses that material by name. Shipping the 32-register form in every
  game for this case is possible, but every game would pay with its shaders; not recommended.
- Packages that are imported in the engine's editor, the normal way, have none of this.

### 7.6 Engine Models (#380)

**An Engine Model uses the interpreter, with the shader that draws a Procedural Model** (2026-12-25; before, 2026-12-22, it was to take only the written material).
The reason of the older rule was that the engine's meshes would need new interpreter shaders. They do not: in all three engines that shader is an ordinary
mesh material with instances, and it draws an imported mesh as it is. So a simple graph on a model costs no shader of its own, #380 does not wait for this work,
and a package loaded in a running game has its Procedural Material on a model too. Material export keeps its own reasons (section 7.1).

- The same material is on every slot; the materials of the model itself are neither packaged nor needed.
- The vertex colour of the mesh is not read.
- V grows down in the pattern on every model: Unity gives the program `1 - v` for an imported mesh, by one value of the draw and not by another shader.
- World Offset (#379) stays with the written material: the interpreter gets no vertex stage (section 8.4).

### 7.7 The bundled effects under this rule

139 materials in 78 effects. The numbers for each line L that is possible:

| Written when it has more than | Materials written | Shaders (shapes) | Effects with one | Stay on the interpreter |
| --- | --- | --- | --- | --- |
| 0 steps (always) | 137 | 14 | 77 | 2 |
| 2 steps | 37 | 11 | 21 | 102 |
| 4 steps | 32 | 9 | 20 | 107 |
| 8 steps | 19 | 6 | 10 | 120 |
| 12 steps | 7 | 4 | 5 | 132 |
| 16 steps | 2 | 1 | 1 | 137 |

97 of them have one step. All fit 4 registers, so none is written because of size. The number of shaders is for one kind of draw, blend and pass.

*Batching:* copies of one effect merge as now. A written and an interpreted material never merge, but two different programs do not
merge today either. So the bundled effects lose no merge; an effect with both forms changes the pipeline once more.

### 7.8 Rules that go with it

1. Changed values need no new shader. The effect names the shape its shader was made for; when the graph has another shape, or the shader is missing or did not compile,
   the interpreter plays and the engine says so once.
2. One shader for each shape in a project, not for each effect.
3. Unreal comes last: it is the engine with the most work by hand.

**When not to do it:** if the run in Unity shows less than about a third of the time saved for the pictures above any sensible L, baking the parts that do not change
gives more, for no new machinery (`procedural-textures-2.md`). Case 1 of section 7.1 would then be the only reason.

## 8. What the engines must provide

Read from the code of the branch of #375 (`feat/375-material-axes`), not run. It is needed for a written material on **any** model, one that LIBERA FX
made or one that was imported, and it should be built once for both.

### 8.1 The material setup, apart from the mesh asset

A model draw has a mesh and a set of materials (slots, parameters, textures, graph inputs, generated textures). Today the second is prepared only
together with a mesh **asset**. That is why an Engine Material on a Procedural Model plays in Unity alone, and why the converter refuses the pair until
this is built (6032f703c).

Since then (#380): an Engine Material on a Procedural Model draws in every engine, and a Procedural Material on an Engine Model draws with the interpreter
(section 7.6). The table is how it was before.

| | Today | Needed |
| --- | --- | --- |
| Converter | refuses an Engine Material on a Procedural Model, and a Procedural Material on an Engine Model: `CpuParticleCompilation.Draws.cs` (CPU, Direct Draw), `GpuProgramDelivery.cs` (GPU) | a Procedural Material that is written out is delivered as an Engine Material on every slot; both refusals go |
| Core | `LbGpuPayloadProgram.cpp` refuses the first pair in a GPU payload, and a Procedural Material without a Procedural Model. The CPU description takes the first pair | the GPU payload takes it too |
| Unity | CPU: the materials are resolved without a mesh, and drawn. GPU: `ConfigureProceduralModel` makes its own material for one slot | the GPU model takes the prepared materials |
| Unreal | `ReadModel` finds the mesh asset, takes the slots from it and checks the parameters in one function. `UpdateCpuProceduralModel` and `CreateGpuProceduralModel` make a material of `M_Procedural_Sprite_*` | the part after the mesh becomes a function of its own, with one slot for a Procedural Model; both places use its result. The CPU batch keeps its materials when the mesh is made again |
| Godot | `readModel` checks the slots against the mesh asset, and `applyMaterials` puts the materials on a **copy of the mesh** | a Procedural Model has one surface and its mesh changes, so there the material belongs on the instance (`material_override`), as the interpreter's does now |

The setup does not depend on the triangles, only on the number of slots. So a mesh that changes each frame must not make materials again.

### 8.2 What a written material reads

| | LIBERA FX's own model | Imported model |
| --- | --- | --- |
| **UV** | first set, V as LIBERA FX defines it | first set. Unity's V grows up there, so the Unity wrapper gives the program `1 - v`; Unreal and Godot give it as it is. One value for the draw, not another shader. Without a UV set the picture is one colour: say so once in the log |
| **Normal, tangent** | not read: the materials are unlit | the same. World Offset along a normal (#379) would need the normal in the vertex stage; lit materials would need both, and the tangent only with a normal map |
| **Vertex colour** | Unity and Unreal multiply it, Godot does not | read in no engine, because imported meshes often keep masks there (2026-12-25, #380) |
| **Particle colour** | from the draw, as today | the same |
| **Age, lifetime, random, custom values** | as LIBERA FX's own material parameters (#337, `LiberaModelParticle.hlsl` and its counterparts) | the same parameters. An Engine Material can receive them already (#300); the written wrapper must read them, and the converter must pass them for an Engine Model as it does for a Procedural Model now |
| **Scene depth, camera distance, LOD Fade** | from the wrapper | the same |
| **Values and textures of the program** | set on the material (section 5) | the same, once for every slot that has it |

### 8.3 What a draw needs from the material and the mesh

- **Unreal:** the generated `UMaterial` must have *Used with Instanced Static Meshes*. Without it the model is not drawn, which `CheckInstancedUsage` reports.
- **Unity, many particles in one draw:** a CPU or Direct Draw model goes through the merged route only when its mesh is readable and, with parameters, its row
  channel is free. Otherwise each particle is a draw. A Procedural Model never takes the GPU route today, in Unity or in Godot (in Godot because the kernel does not take its pivot).
- **Slots:** the same material on all slots, as with the interpreter (section 7.6). A material for each slot can come later.
- **Skinned meshes:** a Model Renderer draws static meshes only. Not part of this.
- **To look at in a picture:** a Nanite mesh with a translucent written material in Unreal.

### 8.4 Changing the shape: vertex movement in the written material (#379)

The user decided (2026-12-22): an imported mesh does **not** become the source of a Procedural Model. It stays the engine's own model, and its shape changes
only by vertex movement in the written material. So #379 needs the written material, and #380 does not wait for it (section 7.6). The interpreter gets no vertex stage.

**What it can do.** A vertex moves to another place; that is all.

| Possible | Not possible |
| --- | --- |
| offset, wave, noise, twist, bend, taper, swirl, round: the place depends on the vertex's own place, the time and the particle's values | new vertices: Subdivide, Solidify, Array, a Mirror that keeps the original |
| inflate along the normal, on a smooth mesh. At a hard edge the vertices have different normals and the edge opens | cuts, holes, joining, other triangles. A masked material can hide pixels, which looks like a hole |
| a different shape for each particle | a smooth bend of a mesh with few vertices |

A movement that reads the UV instead of the place can open a UV seam in the same way.

**What the program needs.** A World Offset output, compiled to a function of its own that has only the steps it needs, and an input that does not exist today: the vertex's place **in
the model**, in LIBERA FX's axes and metres. Twist, bend and taper also need the axis and the model's box. The deformers of the Procedural Model
(`ProceduralModelEvaluation.cpp`) are C++; if they are to be nodes here, they are written once in `.lsl` and tested against the C++ ones.

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| **Vertex stage** | the wrapper's vertex function, one function that every pass calls | World Position Offset of the generated `UMaterial`, from a Custom node | `vertex()` of the generated shader |
| **Place in the model** | the mesh's position | the position before the instance's transform; to be tried with instances in the vertex stage | `VERTEX` |
| **Values and textures of the program** | the same block | must be readable in the vertex stage | uniforms are |
| **Normals after the movement** | not needed while unlit, but the depth-normals pass writes them. Moved in the vertex stage from two neighbouring places, or taken from the pixel's derivatives (flat facets) | the same choice, for a lit material; the engine does not turn the normal by itself | the same |
| **Depth and shadow passes** | every pass must move the vertices, or depth and picture part | the engine uses World Position Offset in its other passes too | the same `vertex()` serves them |
| **Bounds, culling** | the draw's bounds | the draw's bounds, and the engine culls each instance by the mesh's own box. #375 can only turn that off for the whole draw | the draw's bounds |

- **Shadows:** LIBERA FX's draws cast none today, except a Unity GPU Model with an Engine Material. If that model gets a written one, its shadow pass must move too.
- **Bounds:** #375 measures how far a port moves the vertices, because the values are one for each particle. A program that runs in each vertex cannot be measured on the
  CPU. The author gives a largest distance, and the Auto bounds grow by it; without one the converter refuses Auto bounds or takes the box of a known movement (a wave of 0.2 m).
- **Cost:** the program runs once for each vertex of each particle, in each pass. The cost display must say it with the vertex count of the model where that is known.
- **A package loaded in a running Unity or Unreal game** has no written material, so no movement either.

### 8.5 Order

1. The setup apart from the mesh (8.1) with ordinary Engine Materials on a Procedural Model. It needs no written material and can be tested alone.
2. The written form with its picture test, on LIBERA FX's own models (section 7).
3. The written form on Engine Models: the UV rule, the particle values, all slots, as the interpreter has them (#380, section 7.6).
4. Vertex movement (#379), directly after 3 and in the same wrappers: first a free World Offset, then twist, bend and the others as nodes. The wrappers of 3
   should already have the empty vertex function, so that 4 does not touch every pass again.

## 9. Import: textures and materials as assets

*Built: the textures, in Unreal, Unity and Godot. Not built: materials as assets.*

The user's wish: dropping an `.lfxp` into the engine gives its textures and materials too, linked, as an FBX does. The concern: people
move assets into the folders of their project, so **a reimport must never make one a second time**. Textures are built after this design;
materials wait for the measurement of 7.1. The first table is read from the code as it was before. Statements
about the engines have a link; what has none is marked to be tried.

### 9.1 What the importers do today

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| `.lfxp` | `LiberaFxSpawnableImporter`: one ScriptableObject, sub-asset id `package` | `ULiberaSpawnableFactory`: one `ULiberaSpawnableAsset` in the folder of the drop | `liberafx_import_plugin.gd`: one `LiberaFxPackage` `.res` below `.godot/imported` |
| Its textures and materials | no assets: made when the effect plays | the same; the `M_Procedural_*` masters come with the plugin | the same |
| Reimport finds the effect by | the file itself and its `.meta` | the source path in `AssetImportData`; the object is updated in place | the file itself and its `.import` |
| A replacement chosen by the user | `materialOverrides`, `resourceOverrides`, in the import settings (`.meta`) | `ResourceOverrides`, hard references in the asset | `resource_overrides`, in the resource |
| `.lfxbundle` (#244): the files it writes, on reimport | GUIDs in the importer's `userData` (`.meta`) | by name in the library folder. The effect has a soft reference for each slot (`SoftLibraries`), but the import does not look at it | uids in the imported `.res` |

#244 decided the rule already: *reimport never duplicates, and nothing is searched* ([shared-libraries.md](shared-libraries.md), 5.4). This section extends it.
Two gaps in it mattered here. Both were real and are repaired (#381):

- **Unreal** looks only at `<library folder>/<name>`. After a move inside the editor a redirector may still lead to the library; after *Fix Up Redirectors* nothing does, and a
  reimport would write a second one. The cure is small: ask the slot's reference first.
- **Godot** keeps the uids in `.godot/imported`, a folder that [is not committed](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/import_process.html). A fresh clone has lost them, so
  a library that was moved would be written again.

### 9.2 The default: visible assets beside the effect

**Decided by the user on 2026-12-23: nothing is hidden.** An import makes the effect's textures and materials as ordinary assets of the engine, in the folder of the effect.
A setting turns this round and keeps them inside the effect.

| | Assets beside the effect (**default**) | Kept inside (setting) |
| --- | --- | --- |
| The author can see, pick and edit them | yes, in every engine | no; Unity shows them under the effect, Unreal and Godot in the effect's own window only |
| Something can be made twice | the rules of 9.4 prevent it | no |
| Files | one for each texture and material | none |
| Several people, clone, build machine | the cases of 9.5 | nothing to decide |

- **Project setting:** *Textures and materials of an effect*: **Beside the effect** or *Inside the effect*. It decides about those that have no asset yet. What was made stays linked: a project setting must
  not change the look of effects that somebody painted for.
- **Choice of one effect**, in its import settings: *As the project* (default), *Beside the effect*, *Inside the effect*. *Inside* also stops using the assets that were made. They stay in the project and their rows
  stay in the table, with one line in the log. Back to *Beside*, the same assets are linked again and nothing is made twice.
- **Inside always exists.** It is what plays when an asset is missing, and what a package loaded in a running game has.

An FBX behaves like this in Unreal. In Unity an FBX keeps its [materials inside until *Extract Materials*](https://docs.unity3d.com/6000.0/Documentation/Manual/FBXImporter-Materials.html), and Godot has
[the same action](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_3d_scenes/advanced_import_settings.html). LIBERA FX does the same in all three engines.

### 9.3 Three things, not two

The proposal separates the shader from the values. A third part makes "what did the user change" easy:

| Part | Belongs to | Where | Reimport |
| --- | --- | --- | --- |
| **1. Shader / parent material**, one for each shape (section 3) | LIBERA FX | one generated folder in the project, file name = hash of the shape and of the shipped source | written when missing, never merged. Effects of one shape share it, so it cannot be inside one of them |
| **2. The effect's values** | LIBERA FX | inside the effect | always overwritten |
| **3. The material asset** | the user, once it is made | made beside the effect, then where the user moves it | what the user changed is never overwritten |

**How a changed value is recognised: it is an override.** In Unreal and Unity part 3 is a child of part 2 and stores only what was changed:

- Unreal: a Material Instance of the effect's Material Instance. It [inherits everything from its parent](https://dev.epicgames.com/documentation/en-us/unreal-engine/instanced-materials-in-unreal-engine).
- Unity: a [Material Variant](https://docs.unity3d.com/6000.0/Documentation/Manual/materialvariant-concept.html): changes of the parent reach the child, except the overrides.

A new value from the effect then arrives by itself, a changed one stays, and "back to the effect's value" is the engine's own command. No comparison is written by us.

Godot's materials have no parent. There the `ShaderMaterial` asset keeps, as metadata, the values of the last import. For each value: *equal to the last import* → take the new one;
*different* → the user's, keep it. When both changed, the user's stays and one line in the log names it.

This needs values with **names** the author knows ("Noise 2: Scale"), from the node and its input, not rows of an array. The keys of ramps and curves stay a texture or hidden
rows that are not for editing.

**Textures.** Only a Procedural Texture that does not change can be a file: no time, no wired value. Core says which (`constant`, with an identity of its content). The others stay inside. The pixels come from
the engine's own bake, so that the picture is the same: half floats, linear, no compression and no mip levels when it is made. The user may change those import settings and may paint over the file.
Two values decide about an update: the identity the file was made from, and a hash of the file as it was written.

| Effect's texture | File | Reimport |
| --- | --- | --- |
| the same | any | nothing is written |
| changed | as written | written again, in place; its import settings stay |
| changed | edited by the user | kept, and used; one line in the log |

### 9.4 The id and the table

- **The id** is the id of the effect and the id of the node. The package has the node id today (`nodeId` of each procedural program), also for nodes in groups, where it is derived from the group's node and stays the
  same. Names are no key: Unity's own remap uses [type and name](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/AssetImporter.SourceAssetIdentifier.html), and in Godot a renamed material
  [loses its link](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_3d_scenes/advanced_import_settings.html). The effect's own id is there too: `AssetId`
  in the package header (#141). It is empty for a project that was never saved; the textures and materials of such an effect stay inside, and the import says so. A project file copied outside the editor keeps its id, and then counts as the same effect.
- **The table**, id → asset, belongs to the effect and must be in a file that is **committed**:

| | Table | Reference | Id in the made asset, for the search |
| --- | --- | --- | --- |
| Unity | serialized in the importer (`.meta`), as `materialOverrides` | GUID: follows a move with its `.meta` | a [label](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/AssetDatabase.FindAssets.html) |
| Unreal | a property of `ULiberaSpawnableAsset` | hard reference: follows a move in the editor, by [redirector](https://dev.epicgames.com/documentation/en-us/unreal-engine/asset-redirectors-in-unreal-engine) when the effect was not loaded | asset user data with a [registry tag](https://dev.epicgames.com/documentation/en-us/unreal-engine/asset-registry-in-unreal-engine), found without loading (to be tried for a class that is not ours; otherwise a class of our own) |
| Godot | **not** the imported `.res`: a small `.tres` beside the `.lfxp` | `uid://`, in the text of the `.tres` | metadata, but there is no search: see below |

- **What an asset was made from is on the asset itself**, so it stays right when two effects link it: the id, the hash of the content, the hash of the file as it was written, and the effect that made it. Unity:
  `userData` of the texture's importer. Unreal: asset user data (`ULiberaMadeTexture`). A Godot texture has no such place, so there these fields are in the table.
- **Godot's table** is `<source file name>.assets.tres` beside the source (`Fire.lfxp.assets.tres`), one for everything that an import made for it: also the libraries of a bundle (#381). A plain `Resource` without a script,
  metadata `liberafx_assets` = {section: {key: row}}. Section `textures`: key = `<effect id>-<node id>`, fields `asset` (uid), `content`, `written` (SHA-256), `owner` (uid of the `.lfxp`).
- **Where Godot differs.** An import cannot search, so rule 4 looks at the records in the effect's folder, and at a file of the new name with exactly the picture that would be written (a record that was lost). An edited file without
  a record is the user's own: when the record is lost and the file was edited, the next import makes a second file, and the edited one stays as it is. *Make again* and *Forget* are one import option, *Missing Files*, because the import dock has no buttons. In the editor, an effect is imported again when a picture it uses was edited or deleted.
- **The file name** is `<effect>_<name of the node>`, for example `Fire_Flame.exr`. The converter writes the node's name into the package, and Core makes one spelling of it for every engine (`draw::assetName`):

| Rule | |
| --- | --- |
| A character that a file system or an engine refuses, and a space | becomes `_` |
| A long name | is cut to 96 bytes, never inside a character |
| An empty name | `Texture` or `Material` |
| The name is taken: by an equal name in the effect, or by a file of the user | 2, 3 … is added, in the order of the nodes in the package |
| The node is renamed later | the file keeps its name and stays linked: only the id counts |

**What a reimport does, for each material.** This corrects step 2 of the proposal in two places:

1. *There is a row and its asset exists:* use it, wherever it is. Update only what section 9.3 allows.
2. *There is a row and its asset is gone:* **do not make it again.** Either the user deleted it, or a colleague has not committed it. The effect plays with its inside material, which is always there. One warning, with
   the choice *Make again* or *Forget* (no further warning).
3. *There is no row:* the material is new. Continue with 4, or keep it inside when the setting says so.
4. *Before a new asset is made,* and only then, search for the id. This is the one exception to "nothing is searched", through an index: Unity's labels, Unreal's asset registry (which
   [fills asynchronously](https://dev.epicgames.com/documentation/en-us/unreal-engine/asset-registry-in-unreal-engine): wait for it). Godot has no such index, so it looks in the chosen folder only. A hit counts only when it was
   made from the same content. **Exactly one**: link it. None: make it. Several: link none, name them.

### 9.5 The cases

| Case | What happens |
| --- | --- |
| Moved or renamed by the user | the reference follows. Unity: moved without its `.meta`, or Unreal: moved outside the editor, is "gone" (rule 2); *Make again* searches first |
| Deleted by the user | rule 2: stays deleted |
| Material removed from the effect | its row goes, the asset stays, one line in the log. LIBERA FX never deletes an asset that a user may have edited |
| Material renamed in the effect | same id: same asset. The file keeps its name |
| Graph changed to another shape | part 1 and 2 are new, part 3 gets the new parent. Overrides of values that no longer exist have no effect |
| Two effects with the same group | two ids, because the group's node is part of the id, so two materials. The shader is shared. A material meant for both is an Engine Material |
| Two effects with the same picture | two ids, so two files: changing one effect must not change the other |
| The same `.lfxp` dropped twice, in two folders | two effect assets, one id. The second finds the first one's asset (rule 4) and links it. If the first is of an older version, the content differs, and the second makes its own. Godot looks only in the folder of the effect (9.4), so there two folders have two files |
| An asset linked by two effects, then one of them changes | the asset belongs to the effect that made it: only that one writes it. The other, whose content no longer matches, gets its own. When the maker is gone, the other becomes the owner |
| The name is taken by another file | a number is added. A file that LIBERA FX did not make is never written |
| The setting is switched | 9.2: the project's for what is new, the effect's for all of it; nothing is deleted, nothing is made twice |
| The effect is in a folder that cannot be written (a Unity package) | inside |
| Version control has locked the `.meta` of the `.lfxp` (Unity) | the import asks for it. When it is refused, new textures stay inside, with one message, because the table could not keep their rows |
| The user puts another material in its place | an override, as today, under the key of the id. It wins over everything and no import touches it |
| Two assets with one id, after a copy | the row decides, the copy is the user's own. Only without a row do both count, and then rule 4 links none |
| An effect that was in the project before this version | it has no table. Its next import makes the assets (Unity imports every `.lfxp` again after the update). An import that runs twice, or whose table was not saved, finds the assets of the first by rule 4 |
| Several people import | the first import makes the assets and the table; they are committed with the effect. After that nobody's import makes anything. If the effect was committed without them, the others see rule 2 (a table, no asset) or make them (no table). The generated shaders have the same names and contents for everyone, but Unity would give each person's file another GUID: refer to them by name or path, never by GUID, and commit the folder |
| An import on a build machine | makes no asset, because nobody would commit it: what has no asset plays from inside, and the log says so |
| A package loaded in a running game | no import: interpreter (section 7.5) |

### 9.6 The proposal, point by point

| Proposed | Result |
| --- | --- |
| 1. Stable id, table in the effect | **Confirmed.** Both ids are in the package already. In Godot the table cannot be in the imported resource |
| 2. Reference, then search, then make | **Corrected.** A row whose asset is gone is not made again, and the search runs only before something new is made |
| 3. Shader ours, values the user's | **Extended.** The effect's values stay ours as a parent; the user's material holds the overrides. Godot needs the comparison |
| 5. Sub-assets as the default | **No** (user, 2026-12-23): visible assets beside the effect; a setting keeps them inside |

### 9.7 Order, and what to try first

Interpreted materials have no shader of their own, so only materials that are written out (section 7) become assets, once the line of 7.1 is measured. Textures do not depend on that and come first. To try, before anything is built:

1. **Unity:** a Material Variant whose parent is a sub-asset of an effect imported by a ScriptedImporter. Does it follow the parent after a reimport? If not, part 2 becomes a file in the generated folder.
2. **Unreal:** a Material Instance inside the effect asset as the parent of one in another package. Does it save, cook and show in the Material Instance editor? The same way out.
3. **Unreal:** the time to import one shape (section 10).
4. **The two gaps of #244** (9.1): done with #381; tests move a library and import again.

## 10. Not known yet

- The milliseconds (section 6), on one GPU so far; no phone and no other maker was measured.
- Whether the Unreal and Godot files give the same picture. They were written and not run.
- The line L (section 7.1), and whether steps are the right measure for it.
- Import time in Unreal for one shape, with all its vertex factories.
