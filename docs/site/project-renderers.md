---
title: Your Own Renderer
---

[Home](index.md) · [Your own nodes](node-packs.md) · [Particles](cpu-particles.md) · [Engine differences](engine-differences.md)

# Your Own Renderer

> **Audience:** Programmers — draw particles with code of your project, from a renderer card that your artists use like any other.

An artist adds your card to a Particle or Direct Draw. LIBERA FX gives your code the living particles once a frame, as arrays. You draw them with whatever your engine has.

It works in **Unity and Godot**, for particles on the **CPU** and for Direct Draw. In Unreal the card is left out for now.

<details class="page-toc" markdown="1">
<summary>On this page</summary>

* TOC
{:toc}

</details>

## 1. The card {#card}

Put a JSON file into the **Project node definitions directory** (**Settings > Project > Projects and Folders**):

```json
{ "schemaVersion": 1, "typeId": "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11",
  "namespace": "Studio", "kind": "Rings", "name": "Rings",
  "renderer": "studio.renderers.fx/Rings",
  "rendererTarget": "Cpu",
  "rendererCards": { "cpuParticle": { "name": "Rings" }, "directDraw": { "name": "Direct Rings" } },
  "inputPorts": [{ "id": "material", "name": "Material", "portType": "Material", "category": "Parameter" }],
  "parameters": [{ "id": "rings", "name": "Rings", "type": "int", "defaultValue": 3 }],
  "renderGraph": { "outputs": [
    { "id": "position", "name": "Position", "portType": "FloatX3", "space": "Position", "default": { "particle": "position" } },
    { "id": "radius", "name": "Radius", "portType": "Float", "space": "Length", "default": { "value": [1] } } ] } }
```

* `renderer` is the name that your code registers. It starts with the project's owner (**Settings > Project > Node Packs**).
* `typeId` is a new GUID of your own.
* What differs from particle to particle is an output of the Render Graph. `position` must be there. What is the same for all is a parameter.

## 2. The code in Unity {#unity}

```csharp
using LiberaFx.Unity;
using UnityEngine;

sealed class Rings : ILiberaRenderer
{
    readonly Transform[] items = new Transform[64];

    public void Begin(LiberaRendererSetup setup)
    {
        for (var index = 0; index < items.Length; ++index)
        {
            items[index] = GameObject.CreatePrimitive(PrimitiveType.Sphere).transform;
            items[index].SetParent(setup.Parent, false);
            if (setup.Material) items[index].GetComponent<Renderer>().sharedMaterial = setup.Material;
        }
    }

    public void Draw(LiberaRendererFrame frame)
    {
        var places = frame.Count > 0 ? frame.Column<Vector3>("position") : default;
        for (var index = 0; index < items.Length; ++index)
        {
            items[index].gameObject.SetActive(index < frame.Count);
            if (index < frame.Count) items[index].localPosition = places[index];
        }
    }

    public void End() { }

    [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
    static void Register() => LiberaRenderers.Register("studio.renderers.fx/Rings",
        "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", () => new Rings());
}
```

For the preview outside Play mode, register in `[InitializeOnLoadMethod]` too.

## 3. The code in Godot {#godot}

```gdscript
class_name Rings
extends LiberaRenderer

var items: Array[MeshInstance3D] = []

func _begin(setup: LiberaRendererSetup) -> void:
	for index in 64:
		var item := MeshInstance3D.new()
		item.mesh = SphereMesh.new()
		item.material_override = setup.get_material()
		setup.get_parent().add_child(item)
		items.append(item)

func _draw(frame: LiberaRendererFrame) -> void:
	var places: PackedVector3Array = frame.get_column("position")
	for index in items.size():
		items[index].visible = index < places.size()
		if index < places.size():
			items[index].position = places[index]
```

Register it once, in an autoload:

```gdscript
func _enter_tree() -> void:
	LiberaRenderers.register("studio.renderers.fx/Rings", "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", Rings.new)
```

For the preview in the editor, make both scripts `@tool`.

## What your code gets {#frame}

* **A parent.** Put your objects under it. It stands at the effect's place and does not turn or scale, so a position of the frame is a local position. It goes away with the effect, and your objects with it.
* **The outputs of the card**, by their id, in the engine's axes and units, and each particle's id, age and life. They are sorted when the card has a Sort Mode.
* **The card's parameters**, and the Engine Material on its Material pin with its inputs set.
* **Count 0** when nothing may be seen: no particles, a hidden effect, or a [LOD](quality-lod.md) band that is off. Hide everything then.

The arrays are good until `Draw` returns. Copy what you keep (in Godot they are copies already).

## Good to know {#rules}

* Each draw of each playing effect has its own object.
* Your code runs on the main thread, after all effects of the frame. It may stop or destroy any effect.
* You can register while effects play. The last registration of a name wins, so a reload of your code is a second registration.
* Nobody registered the name, or the `typeId` is another one: the effect plays without that draw. One warning says so, and the statistics name the renderer.
* A C# exception is logged once. That draw then stops until you register again. The effect plays on.
* LIBERA FX does not know how large your drawing is, so it never skips the frame because it is out of sight.
* What needs the camera in its Render Graph is made for one camera, as for a [Decal](decal-renderer.md).
