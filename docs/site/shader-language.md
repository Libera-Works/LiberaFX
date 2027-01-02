---
title: LIBERA FX Vela (.lsl)
---

[Documentation home](index.md) · [Integrate into your own engine](custom-engine.md) · [SDK and runtime reference](engine-integration.md)

# LIBERA FX Vela (`.lsl`)

> **Audience:** shader and engine programmers adding or modifying LIBERA FX runtime shaders, or writing a custom `IShaderBackend`.

Vela means the sails of a ship. [Carina](carina.md), the keel, is the language of effects; Vela is the language that makes them run: the VM on the GPU, the fluids, the shaders that draw, and most of the formulas that the VM on the CPU calls. If you only make effects, you do not need this page.

**LIBERA FX Vela** is the portable shader language of the **Libera Shader SDK**. Its files end in `.lsl` (Libera Shader Language, its name before). Instead of maintaining separate hand-written HLSL, Compute, GLSL, and `.gdshader` files for Unreal Engine, Unity, and Godot, each runtime shader is authored once as a `.shader.json` declaration and a `.lsl` source file under `Core/Shared/Shaders/`, and the converter generates each engine's shader files and binding manifest.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## Module layout and imports

Every shader module lives in its own folder under `Core/Shared/Shaders/<Module>/`:

- **`<Module>.shader.json`**: module declaration (resources, constants, kernels or raster passes, profiles, and per-backend outputs). JSON comments (`//`, `/* ... */`) and trailing commas are allowed.
- **`<Module>.lsl`**: portable shader source referenced by `source`. Must reside inside the module folder.
- **`snippets/`**: optional engine-specific or shared snippet files referenced by `inserts`, `before`, and `after`. Must reside inside the module folder.
- **Shared `.lsl` files** (such as `Core/Shared/Shaders/GpuShared/GpuSupport.lsl` and `GpuInterpreterCore.lsl`): included via `imports` (or `profiles.<profile>.backends.<id>.imports`). Paths are relative to the module folder and must stay inside `Core/Shared/Shaders/`.

### Import splicing

When composing a module, `ShaderModule.Compose` splices each file in `imports` in order:

- An imported `.lsl` file **cannot** contain `LIBERA_KERNELS`.
- Everything **before** `LIBERA_DECLARATIONS` in the imported file (for example `struct` definitions) is placed before the module's own declarations.
- Everything **after** `LIBERA_DECLARATIONS` in the imported file (helper functions) is placed after `LIBERA_DECLARATIONS` in `imports` order.
- Backend-specific `imports` (`profiles.<profile>.backends.<id>.imports`) follow the same rule and are also checked by the portable validator.

## Module declaration (`<Module>.shader.json`)

```json
{
  "schemaVersion": 1,
  "id": "exampleCompute",
  "version": 1,
  "prefix": "LiberaExample",
  "source": "Example.lsl",
  "imports": [ "../GpuShared/GpuSupport.lsl" ],
  "resources": [
    { "name": "InputData", "kind": "buffer", "type": "float4" },
    { "name": "OutputTex", "kind": "rwTexture2D", "format": "rgba16f" },
    { "name": "ColorMap", "kind": "texture2D", "sampler": "LinearClamp" },
    { "name": "LinearClamp", "kind": "sampler" }
  ],
  "constants": [
    { "name": "ItemCount", "type": "uint" },
    { "name": "Time", "type": "float" }
  ],
  "kernels": [
    { "name": "Simulate", "threads": [ 64, 1, 1 ] }
  ],
  "profiles": {
    "compute": {
      "outputs": {
        "unreal": { "path": "Shaders/Private/LiberaExample.usf" },
        "unity": { "path": "Runtime/Resources/LiberaExample.compute" },
        "godot": {
          "path": "src/Shaders/LiberaExample.h",
          "cppNamespace": "liberafx::shaders",
          "cppSymbol": "example_compute"
        }
      }
    }
  }
}
```

### Top-level fields

| Field | Required | Description |
| --- | --- | --- |
| `schemaVersion` | No (default `1`) | Must be `1`. |
| `id` | Yes | Unique module identifier. `id.Replace('-', '_')` must match `[A-Za-z_][A-Za-z0-9_]*`. |
| `version` | No (default `1`) | Module version. Increment when the binding layout changes. |
| `prefix` | Yes | Identifier prefix used by backends such as Unreal (`[A-Za-z_][A-Za-z0-9_]*`). |
| `source` | Yes | Relative path to the `.lsl` file inside the module folder. |
| `imports` | No | List of shared `.lsl` paths relative to the module folder. |
| `resources` | No | List of resource declarations (buffers, textures, samplers). |
| `constants` | No | List of uniform / push-constant declarations. |
| `kernels` | For `compute` | Compute entry points (`name`, `threads: [x, y, z]` all `> 0`, optional `formats` map overriding `rwTexture2D`/`rwTexture3D` format per kernel). |
| `passes` | For `raster` | Raster vertex/pixel passes (`name`, `varyings`, optional `state`). |
| `fingerprint` | No (default `false`) | `true` writes the SHA-256 of each output into the shader manifest (`textHash`), for a shader that a project may replace. |
| `profiles` | Yes | Map of `"compute"`, `"material"`, and/or `"raster"` profile configurations. |

All resource and constant names must be unique valid identifiers across both lists.

### Raster `passes` and `state`

For a `raster` profile, each entry in `passes` defines:

- `name`: pass identifier.
- `varyings`: at least one `{ "name": "<id>", "type": "<type>", "flat": false }`. `"position"` is reserved and pre-declared; `flat` is automatically `true` when `type` starts with `"int"` or `"uint"`.
- `state` (optional, emitted in Unity ShaderLab; Unreal and Godot adapters configure pipeline state in engine glue):
  - `blend`: `"alpha"` (default), `"additive"`, `"premultiplied"`, `"opaque"`, or `"dynamic"` (per-draw blend controlled via `_LiberaBlendOp`, `_LiberaSrcBlend`, `_LiberaDstBlend`, `_LiberaSrcBlendAlpha`, `_LiberaDstBlendAlpha`).
  - `cull`: `"off"` (default), `"back"`, or `"front"`.
  - `depthWrite`: `false` (default) or `true`.
  - `depthTest`: `"always"` (default), `"lessEqual"`, `"less"` or `"greaterEqual"`.
  - `depthOutput`: `false` (default) or `true` (requires `depthWrite: true`; writes pixel `.x` to `SV_Depth` / `gl_FragDepth` and disables color writes with `ColorMask 0` in Unity).

### `profiles` and `backends` options

Each profile (`"compute"`, `"material"`, `"raster"`) can specify:

- `inserts`: map of `LIBERA_INSERT(name)` to snippet file paths (checked by the portable validator).
- `backends.<id>`:
  - `declareResources` (default `true`): set `false` when a `before` snippet declares resources manually (common in `material` libraries).
  - `contextParams` / `contextArgs`: strings replacing `LIBERA_CONTEXT_PARAMS` / `LIBERA_CONTEXT_ARGS` in `material` libraries.
  - `before` / `after`: snippet file paths inserted right after declarations/varyings (before the prelude) or at the end of the body.
  - `inserts`: backend-specific `LIBERA_INSERT(name)` overrides (written in the backend's native language; not checked by the portable validator).
  - `loads` / `samples`: non-compute `{0}` (and `{1}` for samples) format templates overriding `LIBERA_LOAD` / `LIBERA_SAMPLE_LEVEL`.
  - `gradients`: the same for `LIBERA_SAMPLE_GRAD`, with `{1}` the UV, `{2}` and `{3}` its changes.
  - `sizes`: what stands for `LIBERA_TEXTURE_SIZE` of a resource.
  - `constants`: non-compute expression replacements for `LIBERA_CONST` and `LIBERA_TRANSFORM` matrices.
  - `imports`: backend-specific `.lsl` files spliced into the module.
- `outputs.<id>`:
  - `path`: output file path relative to the backend's `PluginRoot`. Godot outputs must end with `.h`; a `material` may end with `.gdshaderinc` instead, and is then that include file, for a project's own shaders. It has no stand-ins for HLSL functions that GLSL lacks (`saturate`, `fmod`, `asuint`, `asint`, `asfloat`, `isfinite`), and the generator refuses a module that calls one there: write it out, such as `clamp(x, 0.0, 1.0)`.
  - `direct3D12Path`: optional, for a Unity compute output: a second file with the same shader and `#pragma use_dxc`, for Direct3D 12. The code that loads the shader chooses between the two by the graphics API.
  - `guard`: optional `#ifndef <guard> / #define <guard> ... #endif` header guard.
  - `cppNamespace` / `cppSymbol`: required for Godot (`cppSymbol` defaults to `"source"` and generates `kLb<PascalCaseSymbol>`).
  - `shaderName`: required for Unity `raster` outputs (`Shader "<shaderName>"`).

## Resources and binding limits

| `kind` | Required fields | Optional fields | HLSL | GLSL (compute / raster) | Godot material |
| --- | --- | --- | --- | --- | --- |
| `buffer` | `type` | `rows`, `layout`, `bindingName` | `StructuredBuffer<Type>` | `readonly buffer ...` | — |
| `rwBuffer` | `type` | `rows`, `layout`, `bindingName` | `RWStructuredBuffer<Type>` | `[writeonly ]buffer ...` | — |
| `texture2D` | — | `sampler`, `bindingName` | `Texture2D<float4>` | `uniform sampler2D` | `uniform sampler2D ... : filter_linear, repeat_enable` |
| `rwTexture2D` | `format` | `bindingName` | `RWTexture2D<float4>` | `uniform [writeonly ]image2D` | — |
| `texture3D` | — | `sampler`, `bindingName` | `Texture3D<float4>` | `uniform sampler3D` | `uniform sampler3D ... : filter_linear, repeat_disable` |
| `rwTexture3D` | `format` | `bindingName` | `RWTexture3D<float4>` | `uniform [writeonly ]image3D` | — |
| `sampler` | — | `bindingName` | `SamplerState` | Combined into `sampler2D`/`sampler3D` | Combined |

A resource with `"repeat"` and a `#` in its name is several resources. `{ "name": "Texture_#", "kind": "texture2D", "repeat": "material-textures" }` becomes `Texture_0`, `Texture_1` and so on. `repeat` names a limit of `Editor/Assets/Limits/Limits.json` that has a `count`, so the number stands in one place.

### Buffers of rows

With `"rows": true`, the engine's buffer holds `uint4` rows of 16 bytes, and one element of `type` takes several of them. A layout word says which rows an element has, so a shader can read a struct whose size is known only when the effect is loaded. `LIBERA_LOAD`, `LIBERA_STORE` and `LIBERA_COUNT` still work with whole elements.

- `layout` is required with `rows`. It says where the layout word stands: the name of a `uint` or `float` constant (`ParticleLayout`), one element of a constant array or of a read-only buffer (`Header[3]`), one component of it (`Header[3].y`), or `full`, which means the macro `<Type>_FULL_LAYOUT` of the type, with every row present. The value is a whole number, also in a `float`.
- Define three macros above `LIBERA_DECLARATIONS`: `<Type>_ROWS(layout)` (the number of rows), `<Type>_LOAD(rows, index, layout)` (the body of a function that returns an element) and `<Type>_STORE(rows, index, value, layout)`.

`Core/Shared/Shaders/GpuShared/GpuLayout.generated.lsl` has these macros for `LiberaParticle`, as an example.

- **Prefer `buffer` over `rwBuffer`**: any buffer that is only read should use `buffer` (SRV / `readonly`). In GLSL, an `rwBuffer` that is never read via `LIBERA_LOAD` or `LIBERA_ATOMIC_*` is automatically marked `writeonly`.
- **Engine binding budgets**:
  - **Unreal SM5**: at most **64 SRVs** and **8 UAVs** per kernel.
  - **Unity D3D11**: at most **8 UAVs** and **128 SRVs** per kernel.

## Constants, packing, and push-constant threshold

Each constant has `{ "name": "<id>", "type": "<type>", "arrayLength": 0 }`.

- **Godot std430 block layout**:
  - `float`, `int`, `uint`, `bool`: size 4, align 4.
  - `float2`, `int2`, `uint2`, `bool2`: size 8, align 8.
  - `float3`, `int3`, `uint3`, `bool3`: size 12, align 16.
  - `float4`, `int4`, `uint4`, `bool4`: size 16, align 16.
  - `float3x3` (`mat3`): size 48 (three `vec3` columns padded to `vec4`), align 16.
  - `float4x4` (`mat4`): size 64, align 16.
- **Array restrictions**: when `arrayLength > 0`, only 16-byte-aligned types whose size is a multiple of 16 are allowed (`float4`, `int4`, `uint4`, `bool4`, `float3x3`, `float4x4`), guaranteeing identical stride in `std140` and `std430`.
- **Godot 128-byte push-constant threshold**:
  - Total size `<= 128` bytes: emitted as `layout(push_constant, std430) uniform Parameters { ... } pc;`.
  - Total size `> 128` bytes: emitted as `layout(set = 0, binding = <next>, std140) uniform Parameters { ... } pc;` and registered as a `Parameters` binding in `LiberaShaders.manifest.json`.
  - In `material` profiles, constants are emitted as `uniform` declarations.

## `.lsl` syntax and `LIBERA_*` directives

Write `.lsl` using the HLSL-style subset shared with GLSL and Godot shading language. All `LIBERA_*` expansions skip `//` and `/* ... */` comments (calls inside comments stay untouched; comments inside call arguments are stripped).

### Structural markers

| Directive | Meaning |
| --- | --- |
| `LIBERA_DECLARATIONS` | Insertion point for generated resource/constant declarations, `Varyings` structs, `before` snippets, and the GLSL prelude. Code above it goes before declarations. |
| `LIBERA_KERNELS` | Everything below this line is emitted only in the `compute` profile. |
| `LIBERA_INSERT(name)` | Placed on its own line; replaced by `profile.backends.<id>.inserts[name]` or `profile.inserts[name]`. |
| `LIBERA_EACH(Name_#){text}` | Writes `text` once for each resource of the group `Name_#` (`repeat`), with its number in place of `#`. `text` can have braces of its own, but no second `LIBERA_EACH`. |

### Context, loops, resources, and math

| Intrinsic | Expansion / Purpose |
| --- | --- |
| `LIBERA_CONTEXT_PARAMS` / `LIBERA_CONTEXT_ARGS` | Replaced by backend `contextParams` / `contextArgs` in `material` profiles; empty in `compute`. |
| `LIBERA_UNROLL` / `LIBERA_LOOP` | `[unroll]` / `[loop]` in HLSL; empty in GLSL. |
| `LIBERA_LOAD(Resource, index)` | Reads a `buffer`/`rwBuffer` (`[index]`), `texture2D`/`texture3D` (`texelFetch` in GLSL), or `rwTexture2D`/`rwTexture3D` (`imageLoad` in GLSL). |
| `LIBERA_STORE(Resource, coord, value)` | Writes to an `rwBuffer` (`[coord] = value`) or `rwTexture2D`/`rwTexture3D` (`imageStore` in GLSL). |
| `LIBERA_LOAD_ROW(Buffer, index, row)` | Reads one row of an element as a `uint4`, from a buffer with `rows`. |
| `LIBERA_STORE_ROW(RwBuffer, index, row, value)` | Writes one row of an element, in an `rwBuffer` with `rows`. |
| `LIBERA_LAYOUT(Buffer)` | The layout word (`uint`) of a buffer with `rows`. |
| `LIBERA_SAMPLE_LEVEL(Resource, uv, lod)` | `Resource.SampleLevel(Sampler, uv, lod)` in HLSL; `textureLod(Resource, uv, float(lod))` in GLSL. |
| `LIBERA_SAMPLE_GRAD(Resource, uv, acrossX, acrossY)` | Samples with mipmaps, for how fast the UV changes from pixel to pixel: `Resource.SampleGrad(Sampler, uv, acrossX, acrossY)` in HLSL; `textureGrad(Resource, uv, acrossX, acrossY)` in GLSL. |
| `LIBERA_TEXTURE_SIZE(Resource)` | Texels of the largest mipmap of a `texture2D`, as a `float2`: `GetDimensions` through a helper in HLSL, `textureSize` in GLSL. |
| `LIBERA_CONST(Name)` | Expands to the backend constant expression (Unreal `<Prefix><Name>`, Unity `_<Name>`, Godot `pc.<Name>` or `_<Name>`). |
| `LIBERA_COUNT(Buffer)` | Element count (`uint`) via `GetDimensions` helper in HLSL or `uint(<buffer>.length())` in GLSL. |
| `LIBERA_SPLAT4(scalar)` | `((float4)(scalar))` in HLSL; `vec4(scalar)` in GLSL. |
| `LIBERA_TRANSFORM(Matrix, vec)` | Multiplies a `float4x4` constant by a column vector: `mul(vec, M)` (Unreal), `mul(M, vec)` (Unity), `(M * vec)` (GLSL). |
| `LIBERA_DISCARD` | `discard` in HLSL and GLSL fragment shaders; empty in GLSL vertex shaders. |

### Atomics (`compute` profile, `uint` `rwBuffer` only)

- `LIBERA_ATOMIC_ADD(RwBuffer, index, value)` — adds `value` and returns the previous value.
- `LIBERA_ATOMIC_COMPARE_EXCHANGE(RwBuffer, index, compare, value)` — writes `value` only if current equals `compare`; returns the previous value.
- `LIBERA_ATOMIC_OR(RwBuffer, index, value)` — bitwise OR; returns the previous value.
- `LIBERA_ATOMIC_MIN(RwBuffer, index, value)` — unsigned minimum; returns the previous value.
- `LIBERA_ATOMIC_MAX(RwBuffer, index, value)` — unsigned maximum; returns the previous value.

### Portable types, math, and GLSL prelude

Backends map `float2..4`, `int2..4`, `uint2..4`, `bool2..4`, `float3x3`, `float4x4`, `lerp`, `frac`, `rsqrt`, `atan2`, `ddx`, `ddy`, and `DeviceMemoryBarrier` (`memoryBarrierBuffer` in GLSL).
In a GLSL vertex shader `ddx`, `ddy` and `fwidth` become 0, because GLSL allows them only in fragment shaders, even in functions that nothing calls.

The GLSL prelude (`#ifndef LIBERA_SDK_PRELUDE`) also provides HLSL-compatible overloads for `saturate` (1–4 components), `fmod` (1–4 float components), `asuint` / `asint` / `asfloat` (1–4 float/int/uint components), and `isfinite` (1–4 float components).

### Entry point signatures

- **Compute**: `void <KernelName>Main(uint3 id)`
- **Raster vertex**: `<PassName>Varyings <PassName>VertexMain(uint vertexId)` (assign `o.position` and declared varyings)
- **Raster pixel**: `float4 <PassName>PixelMain(<PassName>Varyings varyings)` (when `depthOutput: true`, `.x` is written as depth)

### Complete `.lsl` example

```hlsl
struct ExampleItem
{
    float4 position;
};

LIBERA_DECLARATIONS

float4 ScaleColor(float4 c, float s)
{
    return c * LIBERA_SPLAT4(s);
}

LIBERA_KERNELS

void SimulateMain(uint3 id)
{
    uint count = LIBERA_CONST(ItemCount);
    if (id.x >= count)
    {
        return;
    }

    float4 v = LIBERA_LOAD(InputData, id.x).position;
    float2 uv = (float2(id.xy) + 0.5) / 64.0;
    float4 tex = LIBERA_SAMPLE_LEVEL(ColorMap, uv, 0.0);
    LIBERA_STORE(OutputTex, int2(id.xy), ScaleColor(tex + v, 0.5));
}
```

### Portable validation rules

Every `.lsl` source, profile-level `inserts` snippet, and backend `imports` file is validated before generation. Violations abort the build:

1. **No raw `[unroll]` / `[loop]`**: use `LIBERA_UNROLL` / `LIBERA_LOOP`.
2. **No texture methods** (`.SampleLevel(`, `.Sample(`, `.Load(`, `.GetDimensions(`): use `LIBERA_SAMPLE_LEVEL`, `LIBERA_SAMPLE_GRAD`, `LIBERA_LOAD`, or `LIBERA_COUNT`.
3. **No raw `mul(`**: use `LIBERA_TRANSFORM` for matrix-vector transforms.
4. **No `static const` arrays**: not portable across HLSL and GLSL.
5. **No `SV_*` semantics or `gl_*` built-ins**: belong to backend entry points.
6. **No `#pragma`**: belongs to backend outputs.
7. **No vector comparisons inside `any(` / `all(`**: compare scalar components instead.
8. **Unsigned `switch` `case` labels**: use a `u` suffix (e.g., `case 0u:`), because Godot does not implicitly convert `int` to `uint`.
9. **No `clip(` or `discard`**: use `LIBERA_DISCARD`.
10. **No GLSL/Godot reserved words**: `input`, `output`, `sample`, `filter`, `common`, `partition`, `active`, `half`, `fixed`, `superp`, `union`, `enum`, `typedef`, `template`, `this`, `goto`, `inline`, `noinline`, `public`, `extern`, `external`, `interface`, `long`, `short`, `unsigned`, `cast`, `sizeof`, `namespace`, `using`, `precise`, `smooth`, `flat`, `varying`, `attribute`, `coherent`, `volatile`, `restrict`, `resource`, `buffer`, `shared`, `subroutine`, `patch`, `centroid`, `noperspective`, `invariant`, `lowp`, `mediump`, `highp`, `precision`, `uniform`, `layout`, `instance`, `global`, `hint_*`, `source_color`, `render_mode`, `shader_type`.
11. **No HLSL reserved words**: `point`, `line`, `lineadj`, `triangle`, `triangleadj`, `vector`, `matrix`, `string`, `technique`, `pass`, `register`, `packoffset`, `groupshared`, `snorm`, `unorm`, `nointerpolation`, `linear`.
12. **One member per line in `struct`**: do not write `float4 a, b;` inside a `struct` (Godot shading language requirement).

## Backends, manifests, CLI, and verification

- **Generated outputs and manifests**: each built-in backend (`unreal`, `unity`, `godot`) writes its generated files and `LiberaShaders.manifest.json` (listing `schemaVersion`, `sdkVersion`, `shaderAbi`, `backend`, and each shader's `module`, `moduleVersion`, `profile`, `path`, optional `sources`, and `bindings`).
- **Godot two-file split**: Godot outputs emit a `.h` header declaring `extern const char* const kLb<Symbol>;` and a sibling `.cpp` containing raw string literals (chunked for MSVC string limits) listed under `sources` in the manifest.
- **Generate and verify**:

```sh
dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders
dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders --verify
```

- **Compiler verification**:
  - `--shader-sdk` checks portable rules, determinism, manifest freshness, `SDK/compatibility.json` `shaderAbi` parity, and compiles all Unreal and Unity HLSL outputs with DXC (`cs_6_0`, `vs_6_0`, `ps_6_0` in HLSL 2018 and 2021).
  - `--shader-sdk-godot <godot.exe>` compiles all Godot GLSL and `.gdshader` outputs in Godot's Vulkan `RenderingDevice` and `Shader` compiler.
