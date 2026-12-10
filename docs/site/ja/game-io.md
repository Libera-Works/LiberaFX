---
title: ゲーム I/O
---

[トップ](index.md) · [グラフ制作の基本](authoring.md) · [SDK・ランタイムの詳細](engine-integration.md)

# ゲーム I/O：ゲームからエフェクトを操作する

> **対象：** エフェクトアーティスト（入出力ポートの配置）＆ ゲームプログラマー（C# / C++ / GDScript からの操作）向け。

ゲーム I/O は、ゲームとエフェクトがやり取りするための仕組みです。ゲームから値（溜めの量、色など）を渡したり、イベント（「Impact」など）を送ったり、エフェクトから「始まった」「値が変わった」といった知らせを受け取ったりできます。このページでは、エフェクトに名前付きの入出力を追加し、エディターで試し、Unity・Unreal Engine・Godot から呼び出すまでを説明します。

![ゲーム I/O の契約：ゲームコードとエフェクト間の Input Property・Input Signal・Output Property/Signal](../images/diagrams/game-io-contract.png)

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 4 つのゲーム I/O ノード

ノード一覧の **ゲーム I/O** グループにあります。どのノードにも **名前** があり、ゲームはその名前でポートを探します。名前はエフェクト担当とプログラマーの間の約束です。

| ノード | 向き | 用途 |
| --- | --- | --- |
| **入力プロパティ** | ゲーム → エフェクト | ゲームが設定する値。**種類** は Float・Vector2・Vector3・Vector4・Color・Matrix・Bool から選びます。**Value** ピンからグラフへ値を渡します。 |
| **入力 Signal** | ゲーム → エフェクト | ゲームが送るイベント。**Then** ピンから処理を始めます（例：Spawnable Group の **Spawn**）。 |
| **出力プロパティ** | エフェクト → ゲーム | ゲームが受け取る値。値が変わるとゲームに通知されます。 |
| **出力 Signal** | エフェクト → ゲーム | Signal が届くたびにゲームへイベントを送ります。 |

**親の行列（Owner Matrix）** と **Current Camera** もゲームから来る値ですが、エンジンが自動で渡します。[エフェクトをワールドに置く](authoring.md#world-placement) と [Render Graph](render-graph.md#camera-matrix-in-simulation-graphs) を参照してください。

## 決まりごと

* ゲーム I/O ノードは **ルートの Effect Graph に直接** 置きます。Graph Group や Spawnable Group の中には置けません（「Game I/O nodes must be placed directly in the root graph.」と表示されます）。Spawnable Group へ値を渡すには **スポーン入力** を使い（[Group](groups.md)）、生成された 1 つのインスタンスとやり取りするには [インスタンス別ゲーム I/O](#talk-to-one-spawned-instance) を使います。
* どのノードにも名前が必要です。UTF-8 で 1〜128 バイト、制御文字なし、先頭と末尾に空白なし。名前はエフェクト内のすべてのゲーム I/O ノード（入力・出力の両方）で重複できません。親の行列を使うエフェクトでは `OwnerMatrix` が、`__LFX_CAMERA` で始まる名前が Current Camera のビュー用に予約されています。
* 1 つのエフェクトのゲーム I/O ポートは最大 256 個です。
* 入力プロパティの初期値は種類ごとの既定値（0、false、Color は白）で、ゲームが最後に設定した値を保ちます。ゲームは種類に合った個数の値を渡します：Float と Bool は 1、ベクトルは 2・3・4、Color は 4、Matrix は 16。値は有限の数値である必要があります。
* ゲーム I/O はコンパイル済みの `.lfxp` パッケージに含まれます（**ファイル → VFX を書き出す...** またはコンバーター）。ポート名を変えたら書き出し直してください。エンジンが知っているのは書き出したときの名前だけです。

## 1. 入出力を追加する（5 分）

ゲームが「Impact」を送るとバーストが出て、始まったことをゲームへ返す例です。

1. **Effect Graph** に **入力 Signal** を追加し、**名前** を `Impact` にします。
2. その **Then** を、バーストを作る Spawnable Group の **Spawn** につなぎます（Spawnable を使ったサンプルなら何でも構いません。[残像サンプル](afterimage-gate.md) には 2 つあります）。
3. **出力 Signal** を追加して名前を `ImpactStarted` にし、Spawnable Group の **Then (immediate)** につなぎます。Spawn のたびに 1 回送られます。
4. **入力プロパティ** を追加し、名前を `Charge`、**種類** を Float にします。ゲームから操作したい場所へ **Value** をつなぎます。たとえば Spawnable Group の **スポーン入力（Float）** のピンにつなぐと、バーストごとに発射時の溜めの量が渡ります。
5. ゲームへ値を返したいときは **出力プロパティ** を追加し、**種類** を選んで **Value** ピンに値をつなぎます。

Spawnable Group の **Destroy (natural)** は、同じ階層の別の Spawnable Group を起動するためだけに使えます。生成されたインスタンスの出来事をゲームへ知らせたいときは、Group の中に **Group 出力（Signal）** を置き、Group に現れたピンを出力 Signal へつなぎます。

## 2. エディターで試す

* **タイムラインのキーで入力 Signal を送る。** 入力 Signal を選び、**タイムライン** で **＋ プレビューSignalキー** を使います。プレビューではその時刻に、ゲームから送られたのと同じように Signal が届きます。プレビュー用のキーは書き出されません（**＋ 実行用Signalキー** は別物で、書き出され、エフェクトを再生するたびに自動で発火します。[Signal とライフサイクル](signals-and-lifecycle.md) を参照）。
* **送信ボタン。** エンジン接続でエンジンのビューアーがつながっていれば、入力 Signal（または Signal）ノードの ▶ ボタンで、現在の再生位置に 1 回だけ送れます。一時停止中でも使え、プロジェクトは変わりません。ビューアーがないと「Signal not sent. Connect a compiled-preview (protocol v3) client…」と表示されます。Spawnable Group の中では使えません。
* **入力プロパティ。** プレビュー中に入力プロパティを設定する操作はエディターにはなく、種類の既定値のまま動きます。一時的にテスト用の値をグラフにつなぐか、エンジン側から値を変えて試してください。

## 3. エンジンから呼び出す

| | Unity（`LiberaFxSpawnableComponent`） | Unreal（`ULiberaEffectComponent`） | Godot（`LiberaEffectPlayer`） |
| --- | --- | --- | --- |
| 入力 Signal を送る | `FireGameSignal("Impact")` | **Fire Game Signal**（Blueprint カテゴリー *Libera Runtime \| Game I/O*） | `fire_game_signal("Impact")` |
| 入力プロパティを設定 | `SetGameProperty("Charge", new double[] { 0.8 })`、または `SetGameProperty(name, bool)` | **Set Game Property**（double の配列） | `set_game_property("Charge", PackedFloat64Array([0.8]))`、`set_game_bool_property(name, value)` |
| 出力を受け取る | `GameIoEventReceived` イベント（`GameIoEvent`：`PortName`・`Values`・`ContainerId`・`InstanceId`） | **On Game Io Event** | `game_io_event(event)` シグナル（辞書：`name`・`kind_name`・`values`・`container_id`・`instance_id`） |
| ポートの一覧 | — | — | `get_game_io_ports()` |

```csharp
// Unity
var fx = GetComponent<LiberaFxSpawnableComponent>();
fx.GameIoEventReceived += e =>
{
    if (e.PortName == "ImpactStarted") Debug.Log("Impact started");
};
fx.SetGameProperty("Charge", new double[] { 0.8 });
fx.FireGameSignal("Impact");
```

```gdscript
# Godot
$LiberaEffectPlayer.game_io_event.connect(func(e):
    if e.name == "ImpactStarted":
        print("Impact started"))
$LiberaEffectPlayer.set_game_property("Charge", PackedFloat64Array([0.8]))
$LiberaEffectPlayer.fire_game_signal("Impact")
```

どの呼び出しも結果を返します。OK 以外のときは何も反映されていません。存在しない名前は *NodeNotFound*、値の個数違いは *InvalidValueType*、再生していないエフェクトは *NotReady* です。イベントはエフェクトが進むときに、エンジンのメイン（ゲーム）スレッドで届きます。Godot では `play_package` の後、最初の process tick を待ってから入力 Signal を送ってください。その結果のイベントは次の更新で届きます。

**出力プロパティ** は、最初に評価されたときと値が変わったときにだけイベントを送ります。毎フレームではありません。

## エフェクトからゲームのコードを呼ぶ（スクリプトアクション）

ルートの出力 Signal で、名前が `action.` で始まるもの（例：`action.Shake`）は、ゲーム側のハンドラーを実行できます。

* Unity：`BindScriptAction("action.Shake", e => { /* … */ return new double[] { 1 }; }, "ShakeResult")`
* Godot：`bind_script_action("action.Shake", callable, "ShakeResult")`

ハンドラーはメインスレッドで動きます。結果のプロパティ名を渡すと、ハンドラーが返した値がその入力プロパティに書き込まれ、次の評価で使われます。ハンドラーがない `action.` Signal は警告になるだけです。Unreal にはスクリプトアクションの登録がないので、**On Game Io Event** で出力 Signal を受けてください。プロジェクト独自の C++ ノードは [エフェクトを拡張する](engine-integration.md#extend-an-effect) を参照してください。

<span id="talk-to-one-spawned-instance"></span>
## 生成された 1 つのインスタンスとやり取りする（インスタンス別ゲーム I/O）

**インスタンス別ゲーム I/O** グループには、生成された 1 つのインスタンス用に同じ 4 種類のノードがあります：**インスタンス入力プロパティ**・**インスタンス入力Signal**・**インスタンス出力プロパティ**・**インスタンス出力Signal**。Spawnable Group の中に直接置きます（ルートや Graph Group の中には置けません）。実行中のインスタンスごとに別々のポートになります。

* **出力** は、ルートの出力と同じイベントで届き、Spawnable のコンテナー ID とインスタンス ID が入っています。
* **入力** にはこの 2 つの ID が必要です。生成イベント（Unity の `HostEventReceived`、Unreal の **On Host Event**）か、インスタンスの出力イベントから受け取ります。
  * Unity・Unreal：`GetInstanceTarget(container, instance, out generation)` で取得した generation を使い、`SetInstanceProperty`・`GetInstanceProperty`・`FireInstanceSignal` を呼びます。
  * Godot：`game_io_event` の UUID 文字列を使い、`set_instance_property(container_id, instance_id, name, values)` と `fire_instance_signal(container_id, instance_id, name)` を呼びます。
* インスタンスが終わった後の呼び出しは *InvalidHandle* を返します。
* インスタンス別ゲーム I/O には `.lfxp` パッケージが必要です。

## 制限

* プレビュー中に入力プロパティを設定したり、特定のインスタンスを狙って送ったりする操作はエディターにありません。

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

## 次のステップ

* [Signal とライフサイクル](signals-and-lifecycle.md)：届いた Signal で何を始められるか、エフェクトがどう終わるか。
* [Graph Group と Spawnable Group](groups.md)：生成するインスタンスへ値を渡す。
* [接続からゲームでの再生まで](production-workflow.md)：エンジン SDK を入れてパッケージを再生する。
