---
title: Your Own Renderer
---

[Home](index.md) · [Your own nodes](node-packs.md) · [Particles](cpu-particles.md) · [Engine differences](engine-differences.md)

# Your Own Renderer

> **Audience:** Programmers — draw particles with code of your project, from a renderer card that your artists use like any other.

An artist adds your card to a Particle or Direct Draw. LIBERA FX gives your code the living particles once a frame, as arrays. You draw them with whatever your engine has.

It works in Unreal, Unity and Godot, for particles on the **CPU** and for Direct Draw.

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

<!-- code: Plugins/Unity/Editor/Tests/Renderer/LiberaProjectRendererSample.cs -->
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

`rings.gd`:

<!-- code: Plugins/Godot/Tests/project_renderer/rings.gd -->
```gdscript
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

<!-- code: Plugins/Godot/Tests/project_renderer/register.gd -->
```gdscript
extends Node

func _enter_tree() -> void:
	LiberaRenderers.register("studio.renderers.fx/Rings", "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", preload("res://rings.gd").new)
```

For the preview in the editor, make both scripts `@tool`.

## 4. The code in Unreal {#unreal}

Add `LiberaRuntimeForUnreal` to the dependencies in your module's `Build.cs`. This is C++ only.

<!-- code: Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaTests/Private/Runtime/LiberaProjectRendererSample.cpp -->
```cpp
#include "Render/LiberaRenderers.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

class FRings final : public ILiberaRenderer
{
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Items;

public:
    void Begin(const FLiberaRendererSetup& Setup) override
    {
        auto* Parent = Setup.Parent.Get();
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        for (auto Index = 0; Index < 64; ++Index)
        {
            auto* Item = NewObject<UStaticMeshComponent>(Parent->GetOwner(), NAME_None, RF_Transient);
            Item->SetStaticMesh(Mesh);
            if (Setup.Material.IsValid()) Item->SetMaterial(0, Setup.Material.Get());
            Item->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Item->SetupAttachment(Parent);
            Item->RegisterComponent();
            Items.Add(Item);
        }
    }

    void Draw(const FLiberaRendererFrame& Frame) override
    {
        const auto Places = Frame.Column<FVector3f>(TEXT("position"));
        for (auto Index = 0; Index < Items.Num(); ++Index)
        {
            auto* Item = Items[Index].Get();
            if (!Item) continue;
            Item->SetVisibility(Index < Places.Num());
            if (Index < Places.Num()) Item->SetRelativeLocation(FVector(Places[Index]));
        }
    }
};

void RegisterRings()
{
    FLiberaRenderers::Register(TEXT("studio.renderers.fx/Rings"), TEXT("7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11"),
        [] { return MakeUnique<FRings>(); });
}
```

Call `RegisterRings()` in your module's `StartupModule`, and `FLiberaRenderers::Unregister` with the same name in `ShutdownModule`. For the preview in the editor nothing else is needed.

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
