---
title: Engine differences
---

[Documentation home](index.md) · [SDK and runtime reference](engine-integration.md)

# Engine differences

Every feature works the same in Unreal Engine, Unity and Godot **except the
items in this table**. A feature that is not listed here is supported and
checked in all three engines.

| Feature | Unreal | Unity | Godot |
| --- | :---: | :---: | :---: |
| [Quality Branch](signals-and-lifecycle.md) | ✓ | ✓ | ✗ |
| [Instance Game I/O](game-io.md#talk-to-one-spawned-instance) | ✓ | ✓ | ? |
| [A different orientation for each camera](render-graph.md#engine-support) (GPU renderers, several cameras drawing at once) | ✓ | ✓ | △ |
| [Scene Depth](fields.md#collide-with-the-scene-scene-depth) | ✓ | ? | ✓ |
| [Fluid 2D](fluid-2d.md) surface and [Fluid 3D](fluid-3d.md) volume: tone mapping and sorting | △ | ✓ | ✓ |
| [Metaball Renderer](render-graph.md#metaball-contract) (CPU, Direct and GPU) | ? | ? | ? |
| GPU particles, fluids and Scene Depth on Godot's Compatibility renderer | — | — | ✗ |

✓ supported · ✗ not supported · ? implemented, not verified · △ works with a limit

## Notes

* **Quality Branch, Godot:** the Godot adapter does not pass a quality level,
  so the branch cannot decide.
* **Instance Game I/O, Godot:** the calls exist, but no dedicated test has run.
* **Orientation for each camera, Godot:** all renderers face the viewport's
  active camera. CPU renderers face one camera in every engine.
* **Scene Depth, Unity:** verified with the built-in render pipeline; URP is
  not verified yet.
* **Fluids, Unreal:** the Fluid 2D surface and the Fluid 3D volume are drawn
  after tone mapping. The 2D surface is not hidden behind scene objects and is
  not sorted with other transparent objects; Unity and Godot draw it as a
  scene mesh. The 3D volume is not hidden behind objects in any engine.
* **Metaball Renderer, all engines:** C++ Core (`LbMetaballMesher`) and Shader
  SDK (`GpuMetaball`) DXC compilation are verified; live engine builds and
  rendered output in Unreal, Unity and Godot have not been run yet.
* **Compatibility renderer, Godot:** use Forward+ or Mobile. Compatibility and
  headless runs reject GPU particles and fluids, and cannot capture Scene
  Depth.

## Same feature, different call

These are not gaps. The engines do the same thing in their own way:

* **Script actions** (an `action.` Output Signal running game code): Unity
  `BindScriptAction`, Godot `bind_script_action`. In Unreal, handle the
  Output Signal in the Blueprint event **On Game Io Event** and set the Input
  Property there. See [Game I/O](game-io.md).
* **Direct Draw meshes and textures in Godot** are bound with
  `set_mesh_binding` / `set_texture_binding`. See [Direct Draw](direct-draw.md).
