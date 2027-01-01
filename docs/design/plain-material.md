# One plain material for every renderer without one (#647)

**Status:** design, 2027-01-01. Nothing of it is built. **Decided by the user (2027-01-01):** a renderer without a material gets one plain LIBERA FX material that the compiler adds, and every renderer then draws in one way, in all three engines, on CPU, GPU and Direct. It may be somewhat slower than today's plain look; that is not measured, and the old way is not kept as a choice.
**[read]**: read in the source, not run. Numbers of lines are counted in the files as they are today; what comes is an estimate.

## In short

- The plain material is a **Procedural Material of the package**, as the compiler adds one already for a CPU ribbon that compensates exposure (#562, `RibbonRendererSchema.Compensation`). The author sees an empty Material pin, as today.
- Four of the five looks can be said as such a material today: sprite, CPU ribbon, GPU ribbon, and the surface of metaballs in Unreal, which is unlit already.
- **Two cannot**, and need an answer first (section 6): the *lit* surface of metaballs in Unity and Godot, and decals, which take no Procedural Material at all.
- **A picture still reaches the built-in shaders in two ways** (section 2). Both become Procedural Materials that read the picture. For the Sprite editor that needs one new thing: a Procedural Material that reads a texture of the engine.

## 1. What draws without a material today

| Renderer | Name in the package | Unreal | Unity | Godot |
| --- | --- | --- | --- | --- |
| Sprite (CPU, GPU, Direct) | `builtin:default-sprite-alpha` | `M_LiberaSprite_Alpha`, `_Additive` | `Libera/Sprite` without a program | `defaultShader` |
| Ribbon, CPU and Direct | `builtin:default-ribbon` | `M_LiberaRibbon` | `LiberaGeneratedTexture.shader` | `builtInRibbonShaderCode` |
| Ribbon, GPU | `builtin:default-ribbon` | the strip's own shader | `LiberaGpuTopologyDraw.shader` | the strip's own shader |
| Metaballs | `builtin:default-metaball` | unlit, on the procedural master | `LiberaMetaball.shader`, lit | a lit shader |
| Decal | `builtin:default-decal` | `M_LiberaDecal` | Shader Graph `Decal` of URP | a texture, no shader |

## 2. Who can still put a picture there [read]

| Way | Who reaches it | Proof |
| --- | --- | --- |
| Sprite: an Engine Material node that names `builtin:default-sprite-alpha` or `-additive`, with a parameter `Texture` | **anybody**: *Apply* of the Sprite editor makes it when nothing is wired; the samples FluidFire, FluidSmoke and FluidShallowWater have one; a fluid can show its picture there | `ParticleSpriteAuthoring.Apply`, `.CreateBuiltinMaterial`; `RenderNodeSchema` lets the names pass |
| Ribbon: a Fluid 2D bound to the card itself (`builtin:generated-texture`) | **anybody**: the fluid's list of targets has every Ribbon card as *main texture*; MCP `fluid-consumer-bind` too | `GpuProgramDelivery.DrawTextureTargets`, `RibbonRendererCompiler` line 347 |
| Ribbon: a texture of the engine as its asset | nobody: the compiler writes one of four `builtin:` names | the same lines; only a fixture written by hand did it |
| Ribbon: `builtin:procedural-texture`, and the field `proceduralTexture` of every draw | nobody: the sprite's is a constant null, and no other writer exists | `CpuParticleCompilation.Draws.cs` line 246 |
| Decal, metaballs, GPU ribbon, text, Live Preview | no picture: they have a colour only, or an Engine Material of their own | `GpuProgramDelivery` lines 1055, 1082 |

The two that nobody reaches are taken out of Core's reader, Unity and Godot with #647, before this design. Unreal follows after the one-component stack, and with it the field `proceduralTexture` in the package and the C interface.

## 3. What the compiler adds

| Renderer | Operations | Blend |
| --- | --- | --- |
| Sprite | white; opacity = *Depth Fade* × *Camera Fade*, each only when its value on the card is not 0. The renderer multiplies by the particle's colour, as it does for every Procedural Material | alpha, both sides |
| Ribbon | white, with *Exposure Compensation* when the card has one | alpha, both sides |
| Metaballs | see section 6 | opaque |

- **Same bytes, one material.** The added node has a fixed id for each kind of renderer, not one for each card, and the same operations give the same bytes. Two effects without a material then ask for the same look. Soft edges and exposure are constants of the program, so they make another *material object*, never another *shader*.
- **No built-in name in the package.** A name such as `builtin:plain-sprite` would need a second place that knows what it looks like, in Core or in every plugin. Bytes that are always the same are shared without one.
- **Shaders.** Nothing new is compiled. Unreal draws it with the masters that ship (`M_Procedural_Sprite_Alpha_Double`, `_Ribbon_Alpha_Double`, `_Mesh_Opaque_Single`), so the first use is prepared as for every other Procedural Material. Unity loses two shaders, and one of the kinds of `Libera/Sprite`. Godot loses two and uses what it makes for Procedural Materials.
- **To prove before the switch:** that effects with equal bytes share one material object *and* one batch in each engine. Today's batches of CPU sprites join by the look (`draw-batching.md`); a Procedural Material that reads the time is not joined, and the plain one reads none.

## 4. Soft edges: one place

Today [read]: **Soft distance**, **Camera fade start** and **Camera fade length** stand on the Sprite card and belong to the built-in material. With any material connected a value other than 0 is an **error of the compiler** ("use the material's Depth Fade and Camera Fade instead", `SpriteSoftParticles.Resolve`). So they do not stop working in silence, but connecting a material to a soft sprite breaks the effect until the values are cleared.

| | |
| --- | --- |
| **The one place at run time** | the material: *Depth Fade* and *Camera Fade*. Draw, package, C interface, Core and the plugins lose their three numbers (`LiberaDrawInfo`, `LiberaGpuRendererInfo`, `LiberaDrawMaterial`) |
| **The card** | keeps the three values as settings of the plain material: the compiler writes them into it. Sprites without a material keep their soft edges, and no project changes |
| **With a material connected** | the card hides the three, and the compiler leaves them out without an error; their help text says that the material has its own. This is the proposal: an author who tries a material and takes it away again gets the soft edges back |

## 5. The two pictures

1. **A fluid on a ribbon card.** The compiler adds the plain ribbon material with one *Texture Sample* that reads the fluid. That way exists (#488): the converter turns V, divides by alpha and keeps the edge. Tile then repeats as for every material, by Core's rule. `builtin:generated-texture`, `showsPicture` and the flag `mainTexture` go.
2. **The Sprite editor's picture.** A Procedural Material with *Sprite Flipbook* over that texture. New: **an Engine Texture node may be wired to a texture pin of a Procedural Material.** The shaders have real texture slots, and fluids fill them already; missing are the path in the package's list of textures, and that each plugin puts the bound asset there. *Apply* then makes such a material in place of the Engine Material. The old node in a project is read as the same material by the compiler, so that no project has to be converted.
   - Also to carry over: mipmaps. Godot's procedural slots are `filter_linear`, which uses them in Forward+ and Mobile and not in Compatibility (seen with the built-in sprite). `Tests/Engines/sprite_mips.py` asks for it.

## 6. To decide before the large change

| | Question | Recommended |
| --- | --- | --- |
| 1 | **Metaballs are lit in Unity and Godot, unlit in Unreal.** A Procedural Material has no light. Which look is the plain one? | The colour × (0.3 + 0.7 × how much the surface faces the camera), from *Surface Angle*. It shows the shape, and is the same in every engine; HDRP looks like this today. It no longer follows the sun: **pictures change in all three engines**, so the user should see them first. The other ways: unlit as in Unreal (the shape is hard to see), or keep a lit shader for this one renderer |
| 2 | **Decals.** No engine path runs a Procedural Material on a decal, and a Godot decal takes textures only, no shader | leave them out. The plain decal stays the engine's own, with a colour only. It is a different way of drawing in all three engines anyway |
| 3 | An Engine Texture on a Procedural Material (section 5) | yes: without it `M_LiberaSprite_*`, `defaultShader` and half of `Libera/Sprite` have to stay for the Sprite editor |
| 4 | The additive built-in name (`builtin:default-sprite-additive`) | goes with the node: read as the same material with the blend *additive* |

## 7. What goes, in lines

Counted today; whole files and functions only. What comes is an estimate and stands in the last column.

| | Goes | Comes |
| --- | --- | --- |
| Unity | `LiberaGeneratedTexture.shader` 115 and its material 32, `LiberaMetaball.shader` 128 (with answer 1), `LiberaGpuTopologyDraw.shader` 498 (most of it generated), the sprite's default branch and soft values | binding of an engine's texture |
| Godot | `defaultShader` and `builtInRibbonShaderCode` with their uniforms, the two lit metaball shaders, the strip shader of a GPU ribbon without a material | the same |
| Unreal | makers and assets of `M_LiberaSprite_Alpha`, `_Additive` and `M_LiberaRibbon`, `FLiberaRibbonRenderer`'s texture, the strip's own pixel shader | the same |
| Core, C interface | `SoftParticles`, `showsPicture`, four `builtin:` names, `LIBERA_DRAW_MATERIAL_BUILTIN` of the draw list | one path in the list of a material's textures |
| Converter | `SpriteSoftParticles`' payload, `mainTexture` | the three plain materials, in one place |

**A GPU ribbon without a material** is the largest step. Its strip shader makes the vertices in the vertex stage; with a material the strip is written into a mesh by compute first (`LiberaGpuTopologySurface`). One way means the second one for all. That way has a limit of its own for the vertices of a strip, and it has to be as large for a plain ribbon as today's: that is checked first.

**The draw list** (`draw-list.md`) then knows one kind of material less: `LIBERA_DRAW_MATERIAL_BUILTIN` and the three soft numbers go, and the trial of the list needs no `M_LiberaSprite_*`.

## 8. Order, and how it is proved

One commit for each, and each can land alone: it changes one renderer in Core, Unity and Godot; Unreal follows after the one-component stack.

1. **Sprites**, CPU, Direct and GPU, with the soft edges.
2. **Ribbons of the CPU**, with the fluid's picture.
3. **Ribbons of the GPU.**
4. **The Sprite editor's picture** (answer 3); then the built-in sprite shaders go.
5. **Metaballs** (answer 1).
6. Fog then stands in the Procedural Material alone ("Receive Fog", decided 2027-01-01).

- **Pictures before and after**, in the running engines, with the scenes of `Tests/Engines` that have a renderer without a material: the same within one step of a screen (1/255), or named with the reason.
- **Number of materials and draws** of 100 effects without a material, from the statistics: not more than today.
- **Godot's Compatibility:** plain sprites and ribbons play there today. Whether a Procedural Material draws each of them is asked before step 1.
- **To say in the release notes:** whatever differs in the pictures.
