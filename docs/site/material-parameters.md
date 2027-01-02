---
title: Material Parameters
---

[Home](index.md) · [Render Graph](render-graph.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Engine integration](engine-integration.md)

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

A material that plays a movement from a texture needs only `libera.params/ParticleTime`: see
[Textures that you have already](vertex-animation.md#engine-material).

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
before it, as in [Engine integration](engine-integration.md).

**A sprite shader needs one more line**, in its Properties. Without it the
sprites have no color, flipbook or parameters, and the log names the shader:

```hlsl
Properties { [HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1 }
```

For LIBERA FX's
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

## World Offset and World Direction {#world}

Two names of LIBERA FX's own list arrive in the engine's world, on every
Sprite and Model Renderer with an Engine Material:

| Name | Give it, in the Render Graph | The material gets |
|---|---|---|
| `libera.params/WorldOffset` | a way in metres, X right, Y up, Z forward | the engine's axes and units |
| `libera.params/WorldDirection` | a direction in the same axes | the engine's axes, the same length |

Tick them on the **Render Output** like any other parameter and connect the
pin. World Offset is made for bending: multiply it by a weight of the
vertex, such as its height or a noise, and add it to the vertex. Without a
weight the whole particle moves, which its Position does already.

| | Read it | Add it |
|---|---|---|
| Unreal | **Libera Parameter** node | to **World Position Offset** |
| Unity, Shader Graph | sub graph **LiberaParameter** | to the *Absolute World* position, then **Transform** to *Object* for the vertex **Position** |
| Unity, text shader | `LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz` | to the world position in the vertex stage |
| Godot | `LIBERA_PARAMETER(libera_WorldOffset).xyz` | `VERTEX += inverse(mat3(MODEL_MATRIX)) * offset;` in `vertex()` |

- **The way from a particle to a place** is the place minus the particle's
  Position. In the material, add it to the particle's own position.
- **The effect's own turn and scale are not added.** Use the Owner Matrix or the
  Draw Matrix in the graph.
- **Bounds.** *Auto* bounds grow by the longest World Offset, so keep the weight
  at 1 or less. With *Fixed* bounds, which every GPU renderer has, make the box
  large enough yourself.
- **Particles far apart in Unreal.** Unreal normally leaves out each particle
  that is outside the view. It cannot do that when World Offset moves the
  vertices, so it draws all particles of the renderer or none: while any part
  of their common box is in view, the vertices of every particle are processed.
  Particles close together are in view together anyway. For many particles spread over a level, use several
  smaller effects, each with its own box, or a renderer without World Offset.
- **The shadow of a GPU model in Unity** is drawn by your shader's
  `ShadowCaster` pass. Add the offset there too, or the shadow stays behind:

```hlsl
// In the forward pass and in the ShadowCaster pass, after UNITY_SETUP_INSTANCE_ID(v):
float3 world = mul(unity_ObjectToWorld, float4(v.vertex.xyz, 1)).xyz;
world += LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz * weight;
float4 position = UnityWorldToClipPos(world); // ShadowCaster: UnityApplyLinearShadowBias(position)
```

## The model's own space, in Unity {#model-space}

A gradient from the bottom of a model to its top, a dissolve or a bend needs the
place **in the model**. In Unreal, Godot and on Unity's GPU particles the
material has it as usual. For CPU particles and Direct Draw, Unity gets all
copies of the model as one mesh that is in the world already. There Unity's
*object* space is the world, so the particle's rotation, scale and position are
missing. With one particle at the origin that is not turned or scaled, it looks right.

LIBERA FX never changes your material, so the material asks for them. The answer
is the same however the model is drawn.

1. Give the shader a hidden Float property named `_LiberaReadsParameters`. In a
   text shader: `[HideInInspector] _LiberaReadsParameters("", Float) = 1`. In Shader Graph: a
   Float property with this *Reference*. An effect that passes a material parameter
   works without it. If it is missing, the editor says so in the Console.
2. Use the sub graphs or the functions:

| Shader Graph (*Create Node › LIBERA FX*) | Text shader | Gives |
|---|---|---|
| **LiberaModelSpace** | `LiberaModelPosition`, `LiberaModelNormal` | the position and the normal in the model |
| **LiberaModelToObject** | `LiberaModelToObjectPosition`, `LiberaModelToObjectNormal` | the way back, for the vertex **Position** and **Normal** |
| | `LiberaModelToWorld(v.liberaRow)` | the particle's transform, a `float4x4` |

```hlsl
#include "UnityCG.cginc"
#include "<LIBERA FX>/Runtime/LiberaParams/ModelSpace.hlsl"
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; float height : TEXCOORD0; };
v2f vert(appdata v)
{
    v2f o;
    float3 place = LiberaModelPosition(v.vertex.xyz, v.liberaRow);
    o.height = place.y;     // from the bottom to the top of the model
    place.x += 0.3;         // along the model's own X axis
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(place, v.liberaRow), 1));
    return o;
}
```

For GPU models, include `LiberaGpuModel.hlsl` before it and call the functions after
`UNITY_SETUP_INSTANCE_ID(v)`. A moved vertex can leave the box of the draw: give
*Auto* bounds some padding, or use *Fixed* bounds.

## UV: what is the same in every engine {#uv}

A UV, a flow or a speed is a plain number and is never converted. LIBERA FX's
own materials, textures, shapes and ribbons use these rules in every engine:

| | Rule |
|---|---|
| U and V of a picture | (0, 0) is its top left; U grows to the right, V **down** |
| On a sprite | the picture is upright: V grows down |
| On a Plane, a Box or another shape made by LIBERA FX | V is 0 at the **bottom** and grows up, so the picture is upside down |
| On a ribbon that faces you | V grows to the **left** of the way it runs: up when it runs to the right |
| A flow or offset of (0, 1) | V grows at every place, so the picture moves towards V = 0: **up** on a sprite, **down** on a shape |
| A positive rotation of the UV | on a sprite the sampling place turns **clockwise**, so the picture turns the other way |
| Speed 1 | one UV unit a second, whatever the size of the plane |
| A Procedural Texture | the same pixel at the same UV |
| A Normal Map | red towards U = 1, green towards V = 1 (**Flip Y** = 0) |

In your own Engine Material the UV and the images follow the engine. This is
what it must turn:

| In your material | Unreal | Unity | Godot |
|---|---|---|---|
| A flow, offset or rotation of LIBERA FX, on a sprite or an imported model | nothing | use `float2(uv.x, 1 - uv.y)` | nothing |
| An image of the engine, on a sprite or an imported model | nothing | nothing | nothing |
| An image of the engine, on a ribbon that runs to the right | use `1 - V`, or it is upside down | nothing | use `1.0 - UV.y`, or it is upside down |

The picture of a fluid in a Procedural Material is a picture of LIBERA FX: it
is upright on a sprite and upside down on a ribbon that runs to the right, in
every engine. Read it at `1 - V` there.

*Tests check pictures of this second table: in Unity on sprites, models and
ribbons, in Unreal and Godot on sprites and ribbons. The rows for an imported
model in Unreal and Godot are read from the code.*

A Procedural Texture and its Normal Map go into a Procedural Material, not into
an Engine Material, so there is nothing to turn for them.

## Any other direction, position or length {#space}

For a world vector, use [World Offset or World Direction](#world) first. Every
other parameter reaches the material exactly as the graph computed it: X
right, Y up, Z forward, in metres, and a position counted from the effect's
origin. That is right for a colour or an amount. If you pass a third world
vector through a parameter of your own, turn it in the material:

| The value `p` is | Unreal | Unity | Godot |
|---|---|---|---|
| a direction | `float3(p.z, p.x, p.y)` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| a distance and direction, such as a velocity | `float3(p.z, p.x, p.y) * 100` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| a length | `p.x * 100` | `p.x` | `p.x` |

The result is along the axes of the engine's world. The same holds for an
Engine Material parameter that a graph animates.

- **Do not pass a position.** The material does not know the effect's origin.
  Pass the way from the particle to the place as World Offset instead.
- **Godot:** in `fragment()`, `NORMAL` and `VERTEX` are seen from the camera.
  Turn the direction first: `(VIEW_MATRIX * vec4(direction, 0.0)).xyz`.

## When the value is wrong {#troubleshooting}

- **A direction points the wrong way in Unreal or Godot, or a length is 100
  times too small in Unreal:** pass it as [World Offset or World
  Direction](#world), or [turn the value in the material](#space).
- **A picture is upside down or flows the wrong way in Unity:** see
  [UV](#uv).
- **A gradient or a bend ignores the particle's rotation and scale in Unity:** see
  [The model's own space](#model-space).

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
