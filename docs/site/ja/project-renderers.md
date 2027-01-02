---
title: 自分のレンダラー
---

[ホーム](index.md) · [自分のノード](node-packs.md) · [Particles](cpu-particles.md) · [エンジンごとの違い](engine-differences.md)

# 自分のレンダラー

> **対象：** プログラマー向け — プロジェクトのコードでパーティクルを描きます。アーティストは、ほかの描画カードと同じように使えます。

アーティストは、あなたのカードを Particle や Direct Draw に足します。LIBERA FX は、生きているパーティクルを毎フレーム 1 回、配列でコードに渡します。描き方は自由です。エンジンの機能を何でも使えます。

Unreal、Unity、Godot で、**CPU** のパーティクルと Direct Draw に使えます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

<a id="card"></a>

## 1. カード

**プロジェクトのノード定義フォルダー**（**設定 > プロジェクト**）に JSON ファイルを置きます。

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

* `renderer` は、コードが登録する名前です。プロジェクトの owner（**設定 > プロジェクト > ノードパック**）で始めます。
* `typeId` には、新しく作った GUID を書きます。
* パーティクルごとに違う値は、Render Graph の出力にします。`position` は必ず要ります。全部で同じ値は、パラメーターにします。

<a id="unity"></a>

## 2. Unity のコード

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

Play モードの外でもプレビューするときは、`[InitializeOnLoadMethod]` でも登録します。

<a id="godot"></a>

## 3. Godot のコード

`rings.gd`：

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

オートロードで 1 回登録します。

<!-- code: Plugins/Godot/Tests/project_renderer/register.gd -->
```gdscript
extends Node

func _enter_tree() -> void:
	LiberaRenderers.register("studio.renderers.fx/Rings", "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", preload("res://rings.gd").new)
```

エディターの中でプレビューするときは、両方のスクリプトを `@tool` にします。

<a id="unreal"></a>

## 4. Unreal のコード

モジュールの `Build.cs` の依存に `LiberaRuntimeForUnreal` を足します。使えるのは C++ だけです。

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

モジュールの `StartupModule` で `RegisterRings()` を呼び、`ShutdownModule` では同じ名前で `FLiberaRenderers::Unregister` を呼びます。エディターの中のプレビューでも、ほかに要ることはありません。

<a id="frame"></a>

## コードに渡されるもの

* **親**：作った物は、この下に置きます。親はエフェクトの場所に立ち、回転も拡大もしません。だから、渡された位置をそのままローカル位置に使えます。エフェクトが終わると、下の物ごと消えます。
* **カードの出力**：id で取り出します。軸と単位はエンジンのものです。パーティクルの id、年齢、寿命もあります。カードに Sort Mode があれば、その順に並んでいます。
* **カードのパラメーター**と、Material ピンの Engine Material。入力の値は設定済みです。
* **個数 0**：何も見せてはいけないときです。パーティクルがない、エフェクトが隠れている、[LOD](quality-lod.md) の範囲の外、のどれかです。全部隠してください。

配列を使えるのは、`Draw` が終わるまでです。残したい値はコピーします（Godot の配列は、初めからコピーです）。

<a id="rules"></a>

## 知っておくこと

* 再生中のエフェクトの描画 1 つごとに、オブジェクトが 1 つできます。
* コードはメインスレッドで、そのフレームの全エフェクトの後に呼ばれます。どのエフェクトを止めても、消してもかまいません。
* エフェクトの再生中にも登録できます。同じ名前では最後の登録が使われます。コードを読み直したときは、もう一度登録するだけです。
* 名前が登録されていないときや `typeId` が違うときは、その描画だけを抜いて再生します。警告が 1 回出て、統計にレンダラーの名前が出ます。
* C# の例外は 1 回だけログに出ます。その描画は、次に登録するまで止まります。エフェクトは続きます。
* LIBERA FX は、あなたの絵の大きさを知りません。だから、画面の外でも呼び出しを省きません。
* Render Graph でカメラを読むときは、[Decal](decal-renderer.md) と同じで、1 台のカメラに合わせて作られます。
