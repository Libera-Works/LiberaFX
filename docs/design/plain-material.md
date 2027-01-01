# One plain material for every renderer without one (#647)

**Status:** design, 2027-01-01. Built: step 1 of section 8. **Decided by the user (2027-01-01):** a renderer without a material gets one plain LIBERA FX material that the compiler adds, and every renderer then draws in one way, in all three engines, on CPU, GPU and Direct. It may be somewhat slower than today's plain look; that is not measured, and the old way is not kept as a choice.
**[read]**: read in the source, not run. Numbers of lines are counted in the files as they are today; what comes is an estimate.

## In short

- The plain material is a **Procedural Material of the package**, as the compiler adds one already for a CPU ribbon that compensates exposure (#562, `RibbonRendererSchema.Compensation`). The author sees an empty Material pin, as today.
- Four of the five looks can be said as such a material today: sprite, CPU ribbon, GPU ribbon, and the surface of metaballs in Unreal, which is unlit already.
- **Metaballs** get a light of their own from the camera, the same in every engine, in place of two lit looks and an unlit one. **Decals stay out** (section 6).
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
| Sprite | white. The renderer multiplies by the particle's colour, as it does for every Procedural Material | alpha, both sides |
| Ribbon | white, with *Exposure Compensation* when the card has one | alpha, both sides |
| Metaballs | the colour × (0.3 + 0.7 × how much the surface faces the camera), from *Surface Angle* | opaque |

- **Same bytes, one material.** The cards without a material share one added node within a scope, and the same operations give the same bytes. Two effects without a material then ask for the same look. The exposure of a ribbon is a constant of the program, so it makes another *material object*, never another *shader*.
- **No built-in name in the package.** A name such as `builtin:plain-sprite` would need a second place that knows what it looks like, in Core or in every plugin. Bytes that are always the same are shared without one.
- **Shaders.** Nothing new is compiled. Unreal draws it with the masters that ship (`M_Procedural_Sprite_Alpha_Double`, `_Ribbon_Alpha_Double`, `_Mesh_Opaque_Single`), so the first use is prepared as for every other Procedural Material. Unity loses two shaders, and one of the kinds of `Libera/Sprite`. Godot loses two and uses what it makes for Procedural Materials.
- **To prove before the switch:** that effects with equal bytes share one material object *and* one batch in each engine. Today's batches of CPU sprites join by the look (`draw-batching.md`); a Procedural Material that reads the time is not joined, and the plain one reads none.

## 4. Soft edges: the material alone (user, 2027-01-01)

*Soft distance*, *Camera fade start* and *Camera fade length* **leave the sprite card altogether**: CPU, GPU and Direct, in the editor, Carina, MCP, package, Core and plugins. Only the material has them, as *Depth Fade* and *Camera Fade*, as only the material blends (#342). No hidden values, and old ones are not read.

- Before, they belonged to the built-in material, and with any material connected a value other than 0 was an error of the compiler (`SpriteSoftParticles.Resolve`).
- No project of the repository loses anything: of 177 Sprite Renderer cards in 238 project files, none has one of the three values (2027-01-01).
- The plain material of a sprite is then the same bytes for every sprite.

## 5. The two pictures

1. **A fluid on a ribbon card: gone** (the coordinator, 2027-01-01). A project that has it gets an error that says what to connect: a Procedural Material whose *Texture Sample* reads the fluid (#488), as the sample FlameInWind does. No project of the repository had it. `builtin:generated-texture`, `showsPicture` and the flag `mainTexture` go.
2. **The Sprite editor's picture.** A Procedural Material with *Sprite Flipbook* over that texture. New: **an Engine Texture node may be wired to a texture pin of a Procedural Material.** The shaders have real texture slots, and fluids fill them already; missing are the path in the package's list of textures, and that each plugin puts the bound asset there. *Apply* then makes such a material in place of the Engine Material. **The old names `builtin:default-sprite-alpha` and `-additive` are not read any more**: a project that has one gets an error that says what to do. The samples and the past projects of `Tests/PastAssets` that still have one are made again, after #564 has landed.
   - Also to carry over: mipmaps. Godot's procedural slots are `filter_linear`, which uses them in Forward+ and Mobile and not in Compatibility (seen with the built-in sprite). `Tests/Engines/sprite_mips.py` asks for it.

## 6. Decided (2027-01-01)

| Question | Answer |
| --- | --- |
| **The light of metaballs.** Unity and Godot light the plain surface, Unreal does not; a Procedural Material has no light | the user, in principle: the colour × (0.3 + 0.7 × how much the surface faces the camera), the same in every engine. It no longer follows the sun. **The user sees pictures of the three looks before it lands** |
| **Decals.** No engine runs a Procedural Material on a decal, and a Godot decal takes textures only, no shader | the user: they stay out. The plain decal is the engine's own, with a colour only |
| **Soft edges on the card** | the user: they leave the card (section 4) |
| **An Engine Texture on a Procedural Material** (section 5) | the coordinator: yes, and the old built-in names go at once, without reading them |

## 7. What goes, in lines

Counted today; whole files and functions only. What comes is an estimate and stands in the last column.

| | Goes | Comes |
| --- | --- | --- |
| Unity | `LiberaGeneratedTexture.shader` 115 and its material 32, `LiberaMetaball.shader` 128, `LiberaGpuTopologyDraw.shader` 498 (most of it generated), the sprite's default branch and soft values | binding of an engine's texture |
| Godot | `defaultShader` and `builtInRibbonShaderCode` with their uniforms, the two lit metaball shaders, the strip shader of a GPU ribbon without a material | the same |
| Unreal | makers and assets of `M_LiberaSprite_Alpha`, `_Additive` and `M_LiberaRibbon`, `FLiberaRibbonRenderer`'s texture, the strip's own pixel shader | the same |
| Core, C interface | `SoftParticles`, `showsPicture`, four `builtin:` names, `LIBERA_DRAW_MATERIAL_BUILTIN` of the draw list | one path in the list of a material's textures |
| Converter | `SpriteSoftParticles`' payload, `mainTexture` | the three plain materials, in one place |

**A GPU ribbon without a material** is the largest step, and the last. With a material the strip is written into a mesh by compute first (`LiberaGpuTopologySurface`), and that mesh holds 65,536 quads at most (`kLbRibbonSurfaceMaxVertices`, 25 MB), where the strip of today draws every point, up to 1,048,576 with Interpolate. So the one way is the strip, not the mesh (the coordinator, 2027-01-01): its shader makes the vertices, as today, and runs the Procedural Material in its pixels, as GPU sprites do. The mesh stays for an Engine Material. **Until then a GPU ribbon without a material keeps today's strip, and the compiler adds no plain material there.**

**The draw list** (`draw-list.md`) then knows one kind of material less: `LIBERA_DRAW_MATERIAL_BUILTIN` and the three soft numbers go, and the trial of the list needs no `M_LiberaSprite_*`.

## 8. Order, and how it is proved

One commit for each, and each can land alone: it changes one renderer in Core, Unity and Godot; Unreal follows after the one-component stack.

1. **Ribbons of the CPU**; the fluid on a ribbon card goes. Built. Left of it: the fields `mainTexture` and `proceduralTexture` of the package, which nothing writes.
2. **An Engine Texture on a Procedural Material**, and the Sprite editor's picture with it.
3. **Sprites**, CPU, Direct and GPU; the soft edges leave the card, and the built-in sprite shaders go.
4. **Metaballs**, after the pictures.
5. **Ribbons of the GPU** (section 7), after a page of their own here. In Unreal they then also take part in the draw order; today they are drawn after all other translucency.
6. Fog then stands in the Procedural Material alone ("Receive Fog", decided 2027-01-01).

- **Pictures before and after**, in the running engines, with the scenes of `Tests/Engines` that have a renderer without a material: the same within one step of a screen (1/255), or named with the reason.
- **Number of materials and draws** of 100 effects without a material, from the statistics: not more than today.
- **Godot's Compatibility:** plain sprites and ribbons play there today. Whether a Procedural Material draws each of them is asked before its step.
- **To say in the release notes:** whatever differs in the pictures.
