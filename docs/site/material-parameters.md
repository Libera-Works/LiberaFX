---
title: Material Parameters
---

[Home](index.md) · [Render Graph](render-graph.md) · [CPU particles](cpu-particles.md) · [GPU particles](gpu-particles.md) · [Engine integration](engine-integration.md)

# Material Parameters

> **Audience:** Effect Artists and Technical Artists — let a material you made in the engine read values of each particle, such as a glow colour or a dissolve amount.

A material in Unreal, Unity or Godot can read **material parameters** by name:
four numbers (x, y, z, w) that LIBERA FX passes with each particle. Effects
that use them still share one material, so the engine can still merge their
draws. An Engine Material parameter that a graph animates does the same job
with one material for each effect, and its draws do not merge.

There are two lists:

- **LIBERA FX's own**, `libera.params/…`: the particle's colour, the sprite
  animation, and the particle's age, lifetime and random number.
- **The project's**, `<owner>.params/…`: values you name, at most 32.

**Settings ▸ Project ▸ Material Parameters** shows both, with a copy button for each
name, the meaning, and what x, y, z and w hold. The Inspector shows the same
list for an **Engine Material** node.

## Name a parameter {#project-list}

1. Open **Settings ▸ Project ▸ Material Parameters**.
2. Type the project's **owner** (lower case, for example `studio`). It is the
   first part of every name and stays fixed once a parameter exists.
3. Type a name, for example `Glow`, its meaning, what x, y, z and w hold, and
   the default values. Press **Add**.

The list is in the [Project settings file](workspace-tour.md), so everyone who
uses that file sees the same names. It only grows: an entry keeps its place,
and **Retire** takes one out of use without giving its place to another.

## Pass it from an effect {#pass}

1. Open the Render Graph of a Sprite or Model Renderer and select its
   **Render Output**.
2. In the Inspector, under **Material parameters**, tick **Pass to the
   material**. The parameter becomes an input pin.
3. Connect a Float4 value, for example from **Render Particle Custom**. A pin
   with nothing connected holds the default.

A Sprite Renderer always passes LIBERA FX's own values. A Model Renderer always
passes the colour, and passes `libera.params/ParticleTime` when you tick it. A
renderer passes at most 10 parameters besides those it always passes.

| Renderer (CPU and GPU) | Material parameters |
|---|---|
| Sprite, Model | Yes |
| Metaball, Ribbon, Decal | No. There is no value per particle to carry them: a metaball surface and a ribbon are one shape made of many particles, and engines draw decals without instance data. The material shows the defaults. |

## Read it in the engine {#read}

The engine needs the project's names as a shader file. Write it once for each
change of the list, with the converter's
[`parameters` command](batch-conversion.md#material-parameters):

```powershell
.\LiberaFxConverter.exe parameters --project "C:\FX\project.lfxsettings" `
    --plugin unity --outdir "C:\Game\Assets\LiberaFxProject\Params"
```

The plugins never change your materials. A package whose names or numbers do
not fit the file is refused in the editor, with the name in the message.

### Unreal {#unreal}

Write the file to `<Project>/LiberaFx/Shaders`. In the material, add the
**Libera Parameter** node (category *LIBERA FX*) and choose the name from its
list. Its outputs are the whole value and x, y, z and w. Turn on **Used with
Instanced Static Meshes** in the material.

In a **Custom** node, connect a Libera Parameter node to an input; the include
file `/LiberaProject/<owner>.ush` has the channel numbers and the defaults.

### Unity {#unity}

Write the files to a folder of the project, for example
`Assets/LiberaFxProject/Params`.

**Shader Graph** (CPU models): add the sub graph **`<owner>Parameter`** and
choose the name from its list. Without a project list, use
**LiberaParameter** (*Create Node › LIBERA FX*). An entry the list no longer has
shows magenta. Sprites and GPU models need a shader with procedural instancing,
which Shader Graph does not write: use a text shader there.

**Text shader** (every renderer):

```hlsl
#pragma target 4.5
#include "UnityCG.cginc"
#include "Assets/LiberaFxProject/Params/studio.hlsl"
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; nointerpolation float4 glow : TEXCOORD0; };
v2f vert(appdata v)
{
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    o.glow = LIBERA_PARAMETER(studio, Glow, v.liberaRow);
    return o;
}
float4 frag(v2f i) : SV_Target { return float4(i.glow.rgb * i.glow.w, 1); }
```

For sprites and GPU models, include `LiberaSprite.hlsl` or `LiberaGpuModel.hlsl`
before it, as in [Engine integration](engine-integration.md). For LIBERA FX's
own names, include `Runtime/LiberaParams/Parameters.hlsl` and write
`LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow)`. CPU models use the mesh's
UV channel 6 for this. To read a model's `libera.params/Color` in an effect
that passes no other parameter, give the shader a hidden Float property named
`_LiberaReadsParameters`. A model that has its own UV channel 6 draws one particle
at a time, and the statistics say so.

### Godot {#godot}

Write the file to `res://liberafx/params`.

**Visual Shader**: add the **Libera Parameter** node (category *LIBERA FX*) in
the *Vertex* stage and choose the name from its list. Carry the value to the *Fragment* stage with a
varying.

**Text shader**:

```glsl
shader_type spatial;
#include "res://liberafx/params/studio.gdshaderinc"
varying flat vec4 glow;
void vertex() { glow = LIBERA_PARAMETER(studio_Glow); }
void fragment() { ALBEDO = glow.rgb * glow.w; }
```

For LIBERA FX's own names, write `LIBERA_PARAMETER(libera_ParticleTime)`. A
project without a list includes
`res://addons/liberafx/shaders/params/parameters.gdshaderinc` instead.

## Directions, positions and lengths {#space}

A material gets the numbers exactly as the graph computed them: X right, Y up,
Z forward, in metres, and a position counted from the effect's origin. That is
right for a colour or an amount. A value with a place or a direction in it
must be turned in the material:

| The value `p` is | Unreal | Unity | Godot |
|---|---|---|---|
| a direction | `float3(p.z, p.x, p.y)` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| a distance and direction, such as a velocity | `float3(p.z, p.x, p.y) * 100` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| a length | `p.x * 100` | `p.x` | `p.x` |

The result is along the axes of the engine's world. The same holds for an
Engine Material parameter that a graph animates.

- **Do not pass a position.** The material does not know the effect's origin.
  Pass the vector from the particle to the place instead, and add it to the
  particle's position in the material.
- **Godot:** in `fragment()`, `NORMAL` and `VERTEX` are seen from the camera.
  Turn the direction first: `(VIEW_MATRIX * vec4(direction, 0.0)).xyz`.
- **Unity HDRP:** the *World* space of a Position node is counted from the
  camera. *Absolute World* is the engine's world.

## When the value is wrong {#troubleshooting}

- **A direction points the wrong way in Unreal or Godot, or a length is 100
  times too small in Unreal:** turn the value in the material; see
  [Directions, positions and lengths](#space).

- **The default shows in every particle.** The renderer does not pass the
  parameter: tick it on the Render Output, and export the effect again.
- **The effect is refused: the name is not in the file.** The list changed after
  the shader file was written. Run the `parameters` command again.
- **The draws do not merge.** The statistics' **Unmerged** lines say which
  material keeps them apart, and why.

## For AI clients

`libera_material_parameters` lists both lists (`parameters` and `libera`),
appends and retires. To pass values, set `materialParameters` of the renderer's
Render Output to full names, comma-separated, and connect the pins
`param_<Name>` or `libera_<Name>`.
