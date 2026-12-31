---
name: liberafx-shader-sdk
description: Add or change a LIBERA FX runtime shader through the Libera Shader SDK (.lsl modules generated for Unreal, Unity and Godot), regenerate and verify the outputs, and avoid the dialect pitfalls each backend hits.
---

# LIBERA FX shader SDK

The contract is `docs/design/shader-sdk.md`; read it before changing a module. This skill is the working checklist.

- **Never hand-write an engine shader.**
  - Every runtime shader is a module under `Core/Shared/Shaders/<Module>/` (`<Module>.shader.json` plus `<Module>.lsl`). Shared code goes in `GpuShared/*.lsl`, listed in `imports`.
  - The only exceptions are engine glue that has no portable meaning (for example the Unreal GPU Scene writer `.usf`). Keep that glue thin.
- **Where shaders ship** (2026-12-06). Fixed runtime shaders are generated into each engine plugin; shaders generated per effect travel inside the package. Compatibility goes by the **shader ABI** number written in every generated file's banner (`docs/design/shader-sdk.md`), not by exact version match: editor and plugin versions must match only when the shader ABI changes. Change the ABI number when a change breaks that contract.
- **Declaring a module.**
  - Declare resources, constants (with `arrayLength` where needed) and kernels with their thread counts.
  - Declare one output path per backend (`unreal`, `unity`, `godot`; Godot needs `cppNamespace`/`cppSymbol`).
  - Bump the module `version` when its binding layout changes.
  - Document the data layout in the `.shader.json` comments, because every engine reads it.
- **Generate and verify.**
  - Generate with `dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders`. Commit the generated files together with the module.
  - A Godot output is two files: the `.h` at the declared path only declares `extern const char* const kLb<Symbol>;`, and the `.cpp` beside it holds the text. The manifest lists the `.cpp` under `sources`, and the GDExtension CMake compiles every listed source, so a new module needs no CMake edit (the manifest is a configure dependency: the next build reconfigures).
  - Check with `-- shaders --verify` (fails on stale outputs) and the .NET suite `--shader-sdk` (DXC compiles every HLSL kernel).
  - `--shader-sdk-godot <godot.exe>` compiles the GLSL and gdshader outputs in a real Godot. The `godot` suite runs it since #357 (a pixel function with `fwidth` in a vertex shader had passed every check without an engine: only Godot has a GLSL compiler here); by hand it launches an engine, so ask first. `--shader-sdk` checks without an engine that no compute or vertex GLSL has `discard`, `gl_Frag*` or a derivative. CI runs it in the `shader-sdk-godot` job (Godot 4.8 for Linux, software Vulkan), and CI sets `LIBERAFX_REQUIRE_DXC=1` so a missing DXC fails `--shader-sdk` instead of skipping.
  - A new material library needs stage functions that call it in `RunGodot` (as its HLSL check does), or its gdshader fails to compile there.
- **Portable-code pitfalls.**
  - **GLSL:** has no vector `<`/`>` or vector conditions. Use scalar compares or `select`-style helpers.
  - **HLSL 2021** (Unreal SM6): rejects a vector condition in `?:`.
  - **D3D11:** fails to compile dynamic vector-component writes inside `[loop]` ("can't unroll loops marked with loop attribute"). Write with selects.
  - **Unreal D3D12 (DXC):** a dynamic index into a constant-buffer or root-constant array (`EmitterRows[aux - 3u]`) reads garbage. Select the element with constant indices.
  - **Unreal RDG:** rounds buffers up to 64 KiB pages, so never validate exact sizes with `GetDimensions`.
  - **Godot RD:** push-constant blocks must equal the reflected size exactly (12 bytes is not 16).
  - **Unity:** the dialect uses inline `_linear_clamp` samplers and its own resource names. Check the generated `.compute` before assuming the Unreal names.
  - **Unity, which way up:** whether a camera draws into a texture (and so upside down on Direct3D) is not known when a draw is set up: HDR, MSAA and a post process do it without a target texture. A raster module takes its matrix from `LiberaFxDrawView.Of` and `GpuShared/UnityDrawView.lsl`; a picture that was drawn into a texture (depth, water) is read turned over when `_ProjectionParams.x` is above 0. An editor test with a target texture never sees this fault; `Tools/Test-UnityFinishedGame.py` does (shots with `"screen": true`).
  - **Unity, Direct3D 12:** a draw with a declared buffer that nobody bound is left out. Give a buffer that only some draws have a global stand-in (`LiberaFxMaterialParameters.BindNone`).
- **Compile time (#195; `docs/design/shader-sdk.md` §6.1).** Compilers inline every call, so a large function called from N places is compiled N times, and the time grows faster than N (one `Libera/Sprite` variant took about 100 s; Fluid 2D `ApplyForces` about 6 min).
  - Call a large function (the pixel interpreter, `LiberaWorldFieldEvaluate`/`Read`, an SDF, FBM) from **one** place. To call it several times, put the one call inside a `LIBERA_LOOP` and take the results with selects. Keep the same expressions so results do not change.
  - Mark loops with heavy bodies `LIBERA_LOOP`: a bare loop with a constant bound is unrolled by FXC.
  - Before a `LIBERA_LOOP`, copy constant-buffer arrays into a local array with constant indices (a dynamic constant-buffer index breaks Unreal D3D12).
  - Measure with `fxc.exe /T cs_5_0 /E <kernel> /O3` on the generated Unity file (`ps_5_0` for a pixel path), or with the Unity warm-up log.
  - The slow compiler is FXC: Unity uses it without `#pragma use_dxc`, and DXC compiles even the unfixed code in seconds. Do not add `#pragma use_dxc` to a shipped shader. The one exception is the GPU particle interpreter on Direct3D 12, the shipped one (#577) and the project's own (#327): `"direct3D12Path"` of a Unity output writes the same text a second time with the pragma, and `LiberaFxProjectShaders.NameFor` picks the file by the graphics API, never by `IsSupported`. Elsewhere the pragma breaks `Libera/Sprite` (writes to `unity_ObjectToWorld`), slows the Fluid kernels, and changes the compiler behind cross-engine parity.
- **Raw bits in a `float4`: `asuint` the whole vector, then pick the lane** (`asuint(v)[i]`, never `asuint(v[i])` with a variable `i`, #538). FXC picks a lane of a float vector with a dot product, which makes 0 of a small integer and NaN of a negative one. DXC does not, so a run on SM6 stays green. The CI's Unreal project is SM6; a project without its own renderer settings runs SM5.
- **Binding budget (GpuParticle and any big kernel).**
  - Unreal SM5: at most 64 SRVs per kernel; going over is a fatal error at editor start ("Shader is using too many SRVs").
  - Unity D3D11: at most 8 UAVs.
  - Declare read-only data as `buffer` (an SRV), and use `rwBuffer` only when the kernel writes it.
  - Per-program texture slots are capped at 4 (limit `gpu-texture-slots`), and the compiler rejects more.
  - A material reads 12 different textures (limit `material-textures`, #356). The number stands only in `Limits.json` (`count`); `Tools/Write-LimitsHeader.py` writes it for C, C# and the shaders, where `"repeat"` and `LIBERA_EACH` use it. After a change of it, generate the shaders and the Unreal masters `M_Procedural_*` again.
  - Add small per-frame rows to an existing read-only table (such as FieldMappings) instead of adding a new binding.
  - Record the binding count in the `.shader.json` comments, and check it in all three engines.
- **Buffers of 16 byte rows** (#394, #225, `docs/design/shader-sdk.md`): `"rows": true` makes the elements of a structured buffer `uint4` rows; the
  kernel still loads and stores the struct. `"layout"` says where the word is that chooses the rows of an element: a constant, a lane
  of the packet header, or `full` for an event copy. Every particle buffer is one (`Editor/Assets/Gpu/Layout.json`). Never read such a buffer by a stride written by hand: use the generated accessor.
  A named attribute of a particle is in a row behind the fixed ones: `LIBERA_LOAD_ROW` / `LIBERA_STORE_ROW` give one row; `LIBERA_STORE` leaves the named rows alone.
- **Engine binding.**
  - After generating, wire the new kernel in each engine's glue (UE first, then Godot and Unity).
  - **An operation's function in Vela stands in the catalogue too** (`gpu.vela`, foundation 2, P7): `"float: LiberaGpuPow({float a}, {float b})"`. `Converter/Gpu/GpuVela.cs` writes a Spawn or an Update as one
    statement for each instruction from it, and the interpreter calls the same function. So put the calculation in a function of a `.lsl` file and never into the loop of the interpreter. `Tests --vela` checks every
    operation with every combination of types, `--vela-godot <godot.exe>` compares the values with the interpreter on the graphics card. The statements take the place of the lines between `// BEGIN Program` and
    `// END Program` in `GpuParticle.lsl`: a name that they use (`p`, `at`, `sim`, `deltaTime`, `birth`, `bornNow`, `part`) keeps its meaning there. A written shader has only the
    kinds of World Field that its effect has (`Converter/Gpu/GpuFieldKinds.cs`; the whole function took FXC 10 s with 2 reads and 105 s with 5). **A new kind of field, or another condition of a branch in `LiberaWorldFieldEvaluate`, needs its row there
    and in `GpuWorldFieldBinding.Kinds`**; `Tests --vela` compares the kinds with Core's data, `--vela-godot <godot.exe> kinds` the bits with those of the whole function.
  - An operation stands once in `Editor/Assets/Vm/Operations.json`, with its types and a number for each target. A new GPU instruction takes the next free `gpu` number (0..1023, never reused or changed); an interpreter names it `LIBERA_OP_…` (a picture's step: `LIBERA_STEP_…`), and the generator refuses `op == 7u`, and such a name in a `switch` on anything else. As
    an operator it also gets an entry in `Converter/Gpu.Nodes/operators.json` (inputs, defaults, type policy, #318), then `python Tools/Write-VmOperations.py`. Packages stay valid; an older runtime refuses one that uses
    the new instruction, by name. Raise `GPU_CONTRACT` there only when an instruction that exists gets another meaning: then every package must be exported again (`docs/design/shared-contracts.md` §8.6).
  - Unreal also needs any new opcode in `LiberaGpuEffectAssetValidation.cpp`, and `builtin:*` resource tokens are skipped in resource keys.
  - Unreal materials that read `PerInstanceCustomData` in the pixel shader must pass it through a `VertexInterpolator` (one output, index 0); see `Procedural/LiberaProceduralMaterial.cpp`.
- **Verification.** Prove each engine with its automation (see `liberafx-local-test-suites`), not just compilation. Compare numeric results across engines at a fixed timestep.
