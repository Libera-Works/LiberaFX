---
title: ゲーム I/O
---

[トップ](index.md) · [グラフ制作の基本](authoring.md) · [SDK・ランタイムの詳細](engine-integration.md)

# ゲーム I/O

> **対象：** エフェクトアーティスト（入出力ポートの配置）＆ ゲームプログラマー（C# / C++ / GDScript からの操作）向け。

ゲーム I/O は、ゲームとエフェクトがやり取りするための仕組みです。ゲームから値（溜めの量、色など）を渡したり、イベント（「Impact」など）を送ったり、エフェクトから「始まった」「値が変わった」といった知らせを受け取ったりできます。このページでは、エフェクトに名前付きの入出力を追加し、エディターで試し、Unity・Unreal Engine・Godot から呼び出すまでを説明します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 4 つのゲーム I/O ノード

![ゲーム I/O の契約：ゲームコードとエフェクト間の Input Property・Input Signal・Output Property/Signal](../images/diagrams/game-io-contract.png)

ノード一覧の **ゲーム I/O** グループにあります。どのノードにも **名前** があり、ゲームはその名前でポートを探します。名前はエフェクト担当とプログラマーの間の約束です。

| ノード | 向き | 用途 |
| --- | --- | --- |
| **入力プロパティ** | ゲーム → エフェクト | ゲームが設定する値。**種類** は Scalar・Vector2・Vector3・Vector4・Color・Matrix・Bool・World Position から選びます。**Value** ピンからグラフへ値を渡します。 |
| **入力 Signal** | ゲーム → エフェクト | ゲームが送るイベント。**Then** ピンから処理を始めます（例：Spawnable Group の **Spawn**）。**値の型** を選ぶと **Value** ピンも付き、その発火でゲームが送った値が出ます（[値を持つシグナル](#signal-values)）。 |
| **出力プロパティ** | エフェクト → ゲーム | ゲームが受け取る値。値が変わるとゲームに通知されます。 |
| **出力 Signal** | エフェクト → ゲーム | Signal が届くたびにゲームへイベントを送ります。**値の型** を選ぶと、イベントに **Value** ピンの値も載ります。 |

**親の行列（Owner Matrix）** と **現在のカメラ** もゲームから来る値ですが、エンジンが自動で渡します。[エフェクトをワールドに置く](authoring.md#world-placement) と [Render Graph](render-graph.md#camera-matrix-in-simulation-graphs) を参照してください。

## 決まりごと

* ゲーム I/O ノードは、ルートの Effect Graph、**Graph Group**、**Spawnable Group** の中に置けます。パーティクルやレンダラーと、そのステージの中には置けません。どこに置いても、そのエフェクトの項目です。ゲームからは同じ名前と同じ呼び出しで使います。インスタンスが複数あるときの動きは [Spawnable Group の中に置く](#inside-a-spawnable-group) を見てください。**1 つの** インスタンスとやり取りするには [インスタンス別ゲーム I/O](#talk-to-one-spawned-instance) を使います。
* どのノードにも名前が必要です。UTF-8 で 1〜128 バイト、制御文字なし、先頭と末尾に空白なし。1 つの名前が表すのは、入力と出力を合わせて、1 つの種類と 1 つの値の型だけです。ルートに置いたノードは、それぞれ別の名前にします。グループの中のノードは[同じ名前を共有](#inside-a-spawnable-group)できます。親の行列を使うエフェクトでは `OwnerMatrix` が予約されています。
* 1 つのエフェクトのゲーム I/O ポートは最大 256 個です。
* 入力プロパティは、プレビューでもゲームでも **初期値** から始まり、ゲームが最後に設定した値を保ちます。同じ名前を共有するノードは、初期値も同じにします。Matrix は単位行列から始まります。ゲームは種類に合った個数の値を渡します：Scalar と Bool は 1、ベクトルは 2・3・4、Color は 4、Matrix は 16、World Position は 3。値は有限の数値である必要があります。
* **World Position** はワールド座標の点です。ゲームは絶対位置を送受信し、エフェクト内ではエフェクトの原点からの相対値になるので、ワールド原点から遠くても精度を保ちます。[広いワールドと長時間プレイ](large-worlds.md#world-position-properties) を見てください。
* ゲーム I/O はコンパイル済みの `.lfxp` パッケージに含まれます（**ファイル → VFX を書き出す...** またはコンバーター）。ポート名を変えたら書き出し直してください。エンジンが知っているのは書き出したときの名前だけです。

## 1. 入出力を追加する（5 分）

ゲームが「Impact」を送るとバーストが出て、始まったことをゲームへ返す例です。

1. **Effect Graph** に **入力 Signal** を追加し、**名前** を `Impact` にします。
2. その **Then** を、バーストを作る Spawnable Group の **Spawn** につなぎます（Spawnable を使ったサンプルなら何でも構いません。[花火サンプル](fireworks.md) には 2 つあります）。
3. **出力 Signal** を追加して名前を `ImpactStarted` にし、Spawnable Group の **Then (immediate)** につなぎます。Spawn のたびに 1 回送られます。
4. **入力プロパティ** を追加し、名前を `Charge`、**種類** を Scalar にします。ゲームから操作したい場所へ **Value** をつなぎます。たとえば Spawnable Group の **スポーン入力（Scalar）** のピンにつなぐと、バーストごとに発射時の溜めの量が渡ります。
5. ゲームへ値を返したいときは **出力プロパティ** を追加し、**種類** を選んで **Value** ピンに値をつなぎます。

Spawnable Group の **Destroy (natural)** は、同じ階層の別の Spawnable Group を起動するためだけに使えます。生成されたインスタンスの出来事をゲームへ知らせたいときは、Group の中に **Group 出力（Signal）** を置き、Group に現れたピンを出力 Signal へつなぎます。

<a id="signal-values"></a>
## 値を持つシグナル

入力プロパティは「いまの状態」を保ち、入力 Signal は「何かが起きた」ことを伝えます。着弾した位置や強さのように、出来事そのものに付いた値は Signal と一緒に送ります。こうすると、1 フレームに 2 発当たってもそれぞれが自分の位置を持ちます。別のプロパティで送ると、2 発とも後から送った位置を読んでしまいます。

* Signal の **値の型** を選びます：なし（既定。値を持たない）、Scalar、Vector2、Vector3、Vector4、Color、Matrix、World Position。その型の **Value** ピンが付きます。
* **入力 Signal**：発火のたびに、まず値を書き込んでから **Then** を実行します。その発火が始めた処理は、その発火の値を読みます。**Value** を、**Then** で生成する Spawnable Group の **スポーン入力** につなげば、生成された各インスタンスは生成時の値を持ち続けます。途中の計算（Value × 2 など）も同じ値を見ます。
* **出力 Signal**：イベントごとに、そのときの **Value** ピンの値がイベントの `Values` に入ります。
* 発火はゲームが呼んだ順に実行され、どのマシンでも同じ結果になります。
* 値を持つ Signal は、型に合った個数（1・2・3・4・16）の値で発火させます。値の型がない Signal には値を渡しません。それ以外は *InvalidValueType* を返し、何も実行しません。値はプロパティではないので、Signal の名前でプロパティを設定すると *NodeNotFound* になります。
* **World Position** はプロパティと同じで、ゲームは絶対位置を送り、エフェクト内ではエフェクトの原点からの相対値になります。
* **インスタンス入力Signal** と **インスタンス出力Signal** にも同じ値の型があり、生成された 1 つのインスタンスに対して同じように動きます。

```csharp
// Unity：1 フレームに 2 発。それぞれのワールド位置を渡す（メートル・Y が上に変換）
fx.SendSignal("Impact", hitA.point);
fx.SendSignal("Impact", hitB.point);
fx.SendSignal("Charge", 0.8f);                           // Float の Signal。値はそのまま
```

```gdscript
# Godot
$LiberaFxEffect.send_signal("Impact", hit_position)
$LiberaFxEffect.send_signal("Charge", 0.8)
```

Unreal では **Send Signal Location**（cm を 1 回だけ変換）、**Send Signal Float**・**Send Signal Color**・**Send Signal Transform**・**Send Signal Values**、**Send Signal Spatial** を使います。

## 2. エディターで試す

* **値を持つ Signal。** 値を持つ入力 Signal には **プレビューの値**（数値 4 つまで。Scalar・Vector2・Vector3 では先頭から使います）があります。プレビューSignalキーと ▶ ボタンは、この値で発火させます。書き出しには含まれず、ゲームは常に自分の値を送ります。Matrix の Signal は単位行列でプレビューします。
* **タイムラインのキーで入力 Signal を送る。** 入力 Signal を選び、**タイムライン** で **＋ プレビューSignalキー** を使います。プレビューではその時刻に、ゲームから送られたのと同じように Signal が届きます。プレビュー用のキーは書き出されません（**＋ 実行用Signalキー** は別物で、書き出され、エフェクトを再生するたびに自動で発火します。[Signal とライフサイクル](signals-and-lifecycle.md) を参照）。
* **送信ボタン。** エンジン接続でエンジンのビューアーがつながっていれば、入力 Signal（または Signal）ノードの ▶ ボタンで、現在の再生位置に 1 回だけ送れます。一時停止中でも使え、プロジェクトは変わりません。ビューアーがつながっていない場合は送信されません。Spawnable Group の中では使えません。
* **入力プロパティ。** インスペクターで **初期値** を変えます。Scalar はスライダー、Bool はチェック、Color は色で決めます。値を変えても、プレビューは最初に戻らずに続きます（グループの中のカードでは、最初から再生し直します）。ゲームも同じ値から始まるので、ゲームが値を入れるまでは、見えているとおりになります。**World Position** は、エフェクトの位置から数えます。Matrix とグローバルのプロパティには初期値がありません。**Effect ノード** のピンも、この値から始まります。何もつないでいないときに使われます。

<a id="call-from-the-engine"></a>
## 3. エンジンから呼び出す

初めての方は、[ゲームからエフェクトを操作する](control-from-the-game.md)から読んでください。作る、再生する、終わらせる、片づけるまでを、1 つのエフェクトで順に説明しています。

| | Unity（`LiberaFxEffect`） | Unreal（`ULiberaEffectComponent`） | Godot（`LiberaFxEffect`） |
| --- | --- | --- | --- |
| 入力 Signal を送る | `SendSignal("Impact")` | **Send Signal**（Blueprint カテゴリー *Libera Runtime \| Game I/O*） | `send_signal("Impact")` |
| 値を持つ Signal を、値をそのまま渡して送る | `SendSignal(name, double[])`、`SendSignal(name, float)`、`SendSignal(name, Color)` | **Send Signal Values / Float / Color** | `send_signal(name, value)` |
| 位置・向き・トランスフォームをエンジンの座標で渡して送る | `SendSignal(name, Vector3 worldPosition)`、`SendSignal(name, Matrix4x4)`、`SendSignalSpatial(name, kind, values)` | **Send Signal Location**、**Send Signal Transform**、**Send Signal Spatial** | `send_signal(name, position)`（World Position の Signal）、`send_signal_spatial(name, kind, values)` |
| 入力プロパティを設定 | `SetProperty("Charge", 0.8f)`。`bool`・`Color`・`double[]` も渡せます。`ClearProperty(name)` で[始まりの値](#start-values)に戻ります | **Set Property Float**・**Set Property Bool**・**Set Property Color**、または **Set Property Values**（double の配列） | `set_property("Charge", 0.8)`。読むのは `get_property(name)`、[始まりの値](#start-values)に戻すのは `clear_property(name)` |
| エンジンの世界の位置を設定（[メートル・Y が上に変換](engine-differences.md#units)） | `SetProperty(name, Vector3 worldPosition)` | **Set Property Location** | World Position には `set_property(name, position)`。ふつうの Vector3 には `set_property_spatial(name, 0, PackedFloat64Array([p.x, p.y, p.z]))` |
| エンジンの世界の向きを設定（軸だけを変換） | `SetPropertySpatial(name, SpatialValueKind.Direction, values)` | **Set Property Spatial** で種類を Direction にする | `set_property_spatial(name, 2, values)` |
| 大きさなど、ただの 3 つの数を設定（何も変換しない） | `SetProperty(name, double[])` | **Set Property Values** | ふつうの Vector3 には `set_property(name, Vector3(1, 2, 3))`、または数の配列 |
| エンジンの世界のトランスフォームや、ほかの種類の値を設定 | `SetProperty(name, Matrix4x4)`、`SetPropertySpatial(name, kind, values)` | **Set Property Transform**、**Set Property Spatial** | `Transform3D` を `set_property(name, transform)` で渡す。`set_property_spatial(name, kind, values)` |
| 出力を受け取る | `SignalReceived` と `PropertyChanged` イベント（`LiberaFxGameIoEvent`：`Name`・`Values`・`ContainerId`・`InstanceId`）。`SendSignal` への答えは呼び出しの中ではなく、エフェクトの次のフレームで届きます。`TryGetProperty(name, out …)` ならいつでもプロパティを読めます | **On Signal** と **On Property Changed**（`Name`・`Values`・`Container Id`・`Instance Id`） | `signal_received(event)` と `property_changed(event)` シグナル（`LiberaFxGameIoEvent`：`name`・`values`・`container_id`・`instance_id`） |
| 出力Signal を 1 つだけ受け取る | `BindSignal("Hit", handler)`、`UnbindSignal(name, handler)` | **Bind Signal**、**Unbind Signal** | `bind_signal("Hit", handler)`、`unbind_signal(name, handler)` |
| 出力の位置・向き・トランスフォームをエンジンの座標にする | `ConvertEffectToWorld(kind, values, out world)`、`EffectPositionToWorld(position)` | **Convert Effect To World**（kind、values）、**Effect Location To World** | `convert_coordinates(values, kind, true)` のあと、位置には `get_effect_origin()` を足す |
| ポートの一覧 | `GetGameIoPorts()` | **Get Game Io Ports** | `get_game_io_ports()` |

<a id="start-values"></a>
### 置いたもの 1 つだけ、始まりの値を変える（コードなし）

どのエンジンでも、コンポーネントにエフェクトの入力プロパティが並び、それぞれの初期値が見えます。そこで値を変えると、そのオブジェクトだけがその値から始まります。たとえば、同じたいまつを、パッケージを増やさずに緑にできます。戻す矢印、または行のメニューで、初期値に戻ります。

| Unity | Unreal | Godot |
| --- | --- | --- |
| インスペクターの **Input Properties**。`SetInitialProperty(name, value)`、`ClearInitialProperty(name)` | 詳細パネルの **Libera Input Properties**。**Set Initial Property Float**、**Bool**、**Color**、**Values** と **Clear Initial Property** | インスペクターの **Properties**。`set_initial_property(name, value)`、`clear_initial_property(name)` |

Play の前でも再生中でも、ゲームが入れた値が優先されます。その値は、止めてもう一度再生しても残ります。**Clear Property** でここで決めた値に戻り、**Clear Properties** ですべて戻ります。World Position と Matrix は一覧に出ません。ワールドの中の場所なので、ゲームが入れます。

```csharp
// Unity
var fx = GetComponent<LiberaFxEffect>();
fx.SignalReceived += e =>
{
    if (e.Name == "ImpactStarted") Debug.Log("Impact started");
};
fx.SetProperty("Charge", 0.8f);
fx.SendSignal("Impact");
```

```gdscript
# Godot
$LiberaFxEffect.signal_received.connect(func(e):
    if e.name == "ImpactStarted":
        print("Impact started"))
$LiberaFxEffect.set_property("Charge", 0.8)
$LiberaFxEffect.send_signal("Impact")
```

どの呼び出しも結果を返します。OK 以外のときは何も反映されていません。存在しない名前は *NodeNotFound*、値の個数違いは *InvalidValueType*、再生していないエフェクトへの Signal は *NotReady* です。例外が 1 つあります。値のない Signal で *QueueRejected* が返ったときは、エフェクトのイベントキューがいっぱいです。Signal は受け付けられていて、残りの処理は次のフレームで終わるので、送り直さないでください。イベントはエフェクトが進むときに、エンジンのメイン（ゲーム）スレッドで届きます。Godot では、入力 Signal の結果のイベントは次の更新で届きます。

**出力プロパティ** は、最初に評価されたときと値が変わったときにだけイベントを送ります。毎フレームではありません。

場所を読むときは、型のある読み取りを使います。Unreal は **Get Property Location** と **Get Property Transform**、Unity は `Vector3` か `Matrix4x4` の `TryGetProperty`、Godot は `get_property` です。設定のちょうど逆で、軸と単位だけを変換し、エフェクトの原点は足しません。ワールドの場所を入れるプロパティの型は **World Position** にしてください。エフェクトの原点がどこでも、値は絶対座標です。

出力の数値はエフェクトが計算したままの値で、メートル・Y が上です。World Position は絶対座標です。Vector3 や Matrix に入った位置は、エフェクトがそう計算するので、ふつうは原点からの相対値です（[単位](engine-differences.md#units)）。次の変換は、この相対値にだけ使います。World Position に使うと、原点を二重に足してしまいます。位置や向きでない数値はそのまま使えます。Unreal では **Effect Location To World** が位置を cm のワールド座標にし、**Convert Effect To World** が Position・Vector・Direction・Transform（16 個、行優先）・Rotation（クォータニオン、4 個）・Length（1〜4 個）を同じように変換します。位置とトランスフォームにはエフェクトの原点が足され、ベクトルは軸と単位が、向きと回転は軸だけが、長さは単位だけが変わります。Unity にも同じ組（`ConvertEffectToWorld`、`EffectPositionToWorld`）があります。Godot では `convert_coordinates(values, kind, true)` で座標系を変換し、位置には `get_effect_origin()` の最初の 3 つの値を足します。

<a id="names-as-numbers"></a>
### 名前の番号を一度だけ取る

LIBERA FX は名前を番号で比べます。文字で呼ぶと、そのたびに番号を計算します。毎フレーム呼ぶときは、番号を一度だけ取って持っておき、文字の代わりに渡します。

```csharp
// Unity
static readonly LiberaFxName Speed = new LiberaFxName("Speed");   // 一度だけ
void Update() => fx.SetProperty(Speed, body.velocity.magnitude);  // 毎フレーム
```

```cpp
// Unreal、C++
const FLiberaName Speed{TEXT("Speed")};  // 一度だけ：クラスのメンバー
Effect->SetPropertyFloat(Speed, Body->GetVelocity().Size());  // 毎フレーム
```

```gdscript
# Godot
var speed := LiberaFxEffect.name_id("Speed")      # 一度だけ
func _process(_delta: float) -> void:
    fx.set_property_id(speed, velocity.length())  # 毎フレーム
```

Unreal のブループリントでは、**Libera Name** 型の変数を作り、既定値に名前を入力して、**Set Property Float (Name)** や **Send Signal (Name)** につなぎます。**Set Property** と **Send Signal** のどのノードにも、この 2 つ目のノードがあります。文字から名前を作るのは **Make Libera Name** です。毎フレームではなく、一度だけ使ってください。

Godot では、番号を受け取るメソッドの名前は `_id` で終わります。

* 使えるのは、プロパティの設定・読み取り・クリア、Signal の送信、Signal での停止です。エフェクトにも、[生成された 1 つのインスタンス](#talk-to-one-spawned-instance)にも使えます。
* 番号を取るのにエフェクトは要りません。どのエフェクトでも同じ番号で、パッケージを読み込み直しても変わりません。
* イベントにも番号があります。Unity では `e.NameId == Hit`、Unreal の C++ では `Event.NameId == Hit.GetId()`、Godot では `event.name_id == hit` と比べます。
* エフェクトにないプロパティや Signal の番号は、知らない名前と同じく *NodeNotFound* になります。空の名前も、Unity と C の関数の `null` も同じです。
* Unreal の C++ では、名前で呼ぶ関数の多くに、文字用と `FLiberaName` 用の 2 つの形があります。このような関数に `GET_FUNCTION_NAME_CHECKED` を使うとコンパイルできません。関数名を文字で書いてください：`FName(TEXT("SendSignal"))`。
* 番号はファイルに保存しないでください。保存するのは文字です。

## エフェクトからゲームのコードを呼ぶ（スクリプトアクション）

ルートの出力 Signal で、名前が `action.` で始まるもの（例：`action.Shake`）は、ゲーム側のハンドラーを実行できます。

* Unity：`BindScriptAction("action.Shake", e => { /* … */ return new double[] { 1 }; }, "ShakeResult")`
* Godot：`bind_script_action("action.Shake", callable, "ShakeResult")`

ハンドラーはメインスレッドで動きます。結果のプロパティ名を渡すと、ハンドラーが返した値がその入力プロパティに書き込まれ、次の評価で使われます。ハンドラーがない `action.` Signal は警告になるだけです。Unreal にはスクリプトアクションの登録がないので、**On Signal**（または **Bind Signal**）で出力 Signal を受けてください。プロジェクト独自の C++ ノードは [エフェクトを拡張する](engine-integration.md#extend-an-effect) を参照してください。

<span id="inside-a-spawnable-group"></span>
## Spawnable Group の中に置く

Spawnable Group の中のゲーム I/O ノードと **現在のカメラ** は、そのグループの全インスタンスをまとめて表します。

| ノード | インスタンスが複数あるとき |
| --- | --- |
| **入力プロパティ**、**現在のカメラ** | どのインスタンスも、ルートと同じように毎ステップ値を読みます。 |
| **入力Signal** | 実行中のすべてのインスタンスで発火します。Signal の値も、同じ呼び出しの中で届きます。 |
| **出力Signal** | 到達したインスタンスごとにイベントが 1 つ届きます。値は、発火したインスタンスのものです。 |
| **出力プロパティ** | **いちばん新しく生成された実行中のインスタンス** の値が届きます。1 つも動いていないときは最後の値のままで、イベントは届きません。 |

* **1 つの名前は 1 つの項目です。** 名前、種類、値の型が同じノードは、どこにあっても同じ項目を共有します。同じ名前で種類か型が違うとエラーになり、両方のノードの名前が出ます。ルートに直接置いた 2 つのノードは、同じ名前にできません。ごくまれに、違う名前でも 1 つのエフェクトに一緒に置けない組み合わせがあります。そのときは書き出しのエラーに両方の名前が出るので、どちらかを変えてください。
* **出力Signal** は、Spawnable Group の中とエフェクトのほかの部分の両方から、同じ名前で発火できます。どのイベントも、発火した場所の値を持ちます。Spawnable Group の外で値を渡せるノードは 1 つだけです。
* その Signal がグループの外で **遅延**（Delay）を通る場合、イベントの値はインスタンスが最後に送った値です。グループの外にも値のワイヤーがあれば、そのワイヤーの値になります。
* イベントの[位置](#signal-position)は、発火したインスタンスの位置です。
* **出力プロパティ** は、Spawnable Group **か** エフェクトのほかの部分の、どちらか一方から値を受け取ります。同じ名前で両方から渡すと、コンパイル時にエラーになります。どちらかを別の名前にしてください。
* **Group 出力** の値を、親の出力プロパティや出力Signal の値につないだときも、同じ動きになります。
* **Effect ノード** で再生するエフェクトでは、これらのノードは Effect ノードのピンになります。グループの中にあるものも同じです。値を持つ Signal には、もう 1 つ「名前: value」というピンが付きます。同じエフェクトを 2 回置けばピンも 2 組になるので、名前はぶつかりません。

<a id="signal-position"></a>
## 出力Signal が送られた位置

**出力Signal** のイベントには、必ず位置が入ります。そのため、音を鳴らすのに Signal 1 つで足ります。名前でどの音か、値で大きさ、位置で鳴る場所がわかります。

* **位置** ピンにつなぐと、衝突した点など、自分で決めた場所から送れます。
* つながないときは、カードが入っている Spawnable Group の **インスタンスの行列**（Instance Matrix）につながっていればその位置、なければエフェクトの位置になります。
* ゲームは、そのゲームのワールド座標で受け取ります。Unreal と Unity では `Position`、Godot では `position` です。
* **インスタンス出力Signal** にはこのピンがありません。イベントの位置はエフェクトの位置です。
* **Effect ノード** で再生するエフェクトでは、つないだ位置は「名前: position」というピンになります。親の出力Signal の位置につないでください。つながないと、親の場所の位置になります。
* Spawnable Group の外では、同じ名前のカードは 1 つのイベントを共有します。このとき 1 つだけに位置をつなぐとエラーになります。別の名前にしてください。

<a id="particle-signals"></a>
## パーティクルから送る Signal

CPU で動かすパーティクルは、ゲームへ Signal を送れます。例えば、火花が地面に当たった場所を知らせられます。パーティクルのステージに **パーティクル Signal 出力**、場所のための **パーティクル Vector3 出力**、強さのための **パーティクル Scalar 出力** を置きます。**Particle** カードの外で、これらのピンを出力 Signal の **Signal**・**Position**・**Value** につなぎます。

* イベントごとに、送ったパーティクル自身の値が入ります。1 ステップに火花 200 個なら、場所と強さがそれぞれ違うイベントが 200 個届きます。
* ピンと出力 Signal の間のノード（Multiply など）も、その値で計算します。前の値を覚えるノード（数値比較、Previous Value）は、そのステップの値のままです。
* Signal がないとき、**Particle** カードの出力ピンは一番新しいパーティクルの値です。
* 強さは Signal の **Value** に入れてください。出力プロパティの値は 1 ステップに 1 つなので、同じステップの Signal がすべて同じ値になります。
* イベントは、パーティクルが送った次のシミュレーションステップで届きます。LIBERA FX は数を制限しません。
* GPU で動かすパーティクルは Signal を送れません。

<a id="signal-properties"></a>
## Signal と一緒に届く出力プロパティ

Signal を受け取ったゲームは、そのイベントからエフェクトの **出力プロパティ** を読めます。値は Signal が送られたときのものです。ゲームが処理するころにエフェクトが先へ進んでいても変わりません。

* 値は、Signal が送られたステップの終わりのものです。1 フレームに何ステップも進むときは、プロパティの最新の値がもっと後のステップのものになっていることがあります。
* Spawnable Group から送られた Signal には、いちばん新しいインスタンスではなく、**送ったインスタンス** の値が入ります。そのインスタンスがちょうど終わったところでも同じです。
* **インスタンス出力Signal** には、そのインスタンスの **インスタンス出力プロパティ** が入ります。
* ハンドラーの中で読んでください。ハンドラーが戻ったあと（Blueprint の Delay、コルーチン、`await` のあと）イベントに残るのは、Signal 自身の値と位置だけです。

```csharp
// Unity
effect.BindSignal("Hit", e => { if (e.TryGetProperty("Strength", out float strength)) Shake(strength); });
```

```cpp
// Unreal。OnHit は const FLiberaGameIoEvent& を受け取る UFUNCTION。Blueprint では Bind Signal と Get Property Float (Event)
FLiberaSignalHandler Handler;
Handler.BindUFunction(this, "OnHit");
Effect->BindSignal(TEXT("Hit"), Handler);
// OnHit の中で
ULiberaGameIoEventLibrary::GetPropertyFloat(Event, TEXT("Strength"), Strength);
```

```gdscript
# Godot
effect.bind_signal("Hit", func(event): shake(event.get_property("Strength")))
```

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| イベントのプロパティを読む | `TryGetProperty(name, out …)`（`float`・`bool`・`Color`・`Vector3`・`Matrix4x4`・`double[]`） | **Get Property Float / Bool / Color / Location / Transform / Values (Event)** | `get_property(name)` |
| 読めないとき | `false` | *NodeNotFound*・*InvalidValueType*・*NotReady* | `null` |

* 位置と Matrix は、エフェクトからプロパティを読むときと同じく、エンジンの座標で届きます。
* 同じ名前のハンドラーは登録した順に呼ばれ、そのあとに全体のイベント（**On Signal**・`SignalReceived`・`signal_received`）が来ます。同じハンドラーを 2 回登録しても 1 回と数えます。
* 登録したハンドラーには、Spawnable Group のインスタンスの Signal も届きます。登録は停止や再スタートのあとも残ります。ハンドラーの中での登録と解除は、次のイベントから効きます。
* 再生中のエフェクトにない名前は *NodeNotFound* になり、使える名前がログに出ます。再生する前はどの名前でも登録でき、間違っていれば開始のときに警告が出ます。
* ハンドラーの中でエフェクトを停止、再スタート、破棄してもかまいません。イベントは、停止や再スタートのあとでも、ハンドラーが戻るまで読めます。

自作のエンジンでは [C インターフェイス](custom-engine.md#signal-properties)を使います。

<span id="talk-to-one-spawned-instance"></span>
## 生成された 1 つのインスタンスとやり取りする（インスタンス別ゲーム I/O）

**インスタンス別ゲーム I/O** グループには、生成された 1 つのインスタンス用に同じ 4 種類のノードがあります：**インスタンス入力プロパティ**・**インスタンス入力Signal**・**インスタンス出力プロパティ**・**インスタンス出力Signal**。Spawnable Group の中に直接置きます（ルートや Graph Group の中には置けません）。実行中のインスタンスごとに別々のポートになります。

* **出力** は、ルートの出力と同じイベントで届き、Spawnable のコンテナー ID とインスタンス ID が入っています。
* **入力** にはこの 2 つの ID が必要です。生成イベント（Unity の `HostEventReceived`、Unreal は C++ だけで `OnHostEvent`）か、インスタンスの出力イベントから受け取ります。
  * Unity・Unreal：`GetInstanceTarget(container, instance, out generation)` で取得した generation を使い、`SetInstanceProperty`・`GetInstanceProperty`・`FireInstanceSignal` を呼びます。
  * Godot：イベントの UUID 文字列を使い、`set_instance_property(container_id, instance_id, name, values)` と `fire_instance_signal(container_id, instance_id, name)` を呼びます。
  * 値の型を持つインスタンス入力Signal には値を渡します：Unity は `FireInstanceSignal(generation, container, instance, name, values, kind)`（kind が `null` ならそのまま、`SpatialValueKind` なら Unity の座標から変換）、Unreal は **Fire Instance Signal With Values**・**Fire Instance Spatial Signal**、Godot は `fire_instance_signal_value(container_id, instance_id, name, values, kind = -1)`（0〜5 で位置〜トランスフォーム、7 で回転、8 で長さを Godot の座標から変換）。
* インスタンスが終わった後の呼び出しは *InvalidHandle* を返します。
* インスタンス別ゲーム I/O には `.lfxp` パッケージが必要です。

<a id="owner-discontinuity-cuts-switches-teleports"></a>
## 持ち主の不連続（カット、切り替え、テレポート）

エフェクトが追っているものが跳ぶことがあります。カメラのカット、あるカメラ
（やボーン）から別のものへの切り替え、テレポートなどです。それが「同じ場所で
角度だけ変わった」のか「一方そのころ、別の場所では」なのかはゲームにしか
わかりません。そこで Libera は 1 つの汎用の信号を送り、どうするかはグラフが
決めます。

エフェクトに **Owner Discontinuity** ノード（ゲーム I/O グループ）を置きます。
跳んだフレームで **Then** が発火し、**Happened** が 1 になります。**Kind**、
**Offset**（新しい位置 − 前の位置）、**Distance**、**Delta Matrix**
（新しい行列 × 前の行列⁻¹）、**Previous Matrix**、**New Matrix** がその
内容で、次の報告まで値を保ちます。

だれが報告するか：

| | Unity（`LiberaFxEffect`） | Unreal（`ULiberaEffectComponent`） | Godot（`LiberaFxEffect`） |
| --- | --- | --- | --- |
| ゲームが両方のトランスフォームで | `ReportOwnerDiscontinuity(previous, next, kind)` | **Report Owner Discontinuity** | `report_owner_discontinuity(previous, next, kind)` |
| ゲームが、持ち主の前と今の位置で | `ReportOwnerJump(kind)` | **Report Owner Jump** | `report_owner_jump(kind)` |
| 別の親に付け替えられた（Kind −1） | `detectReattach` | **Detect Reattach** | `detect_reattach` |
| 1 フレームで一定距離より遠くへ動いた（Kind −2） | `teleportDistance`（0 で無効） | **Teleport Distance** | `teleport_distance` |
| Game カメラのカット（Kind −3） | `detectCameraCut` | **Detect Camera Cut** | `detect_camera_cut` |

ゲーム自身の Kind は 0 以上で、意味は自由に決めます（たとえば 0 = 同じ場所、
1 = 遠く）。自動検出はエフェクトごとに切り替えます。

どうするかは普通のグラフの作業で、隠れた方針はありません。

- **残す**：なにもしません。
- **先に埋める**：Then を Emission の外部 **Burst** ピンにつなぎます。
- **消す**：Happened をパーティクルの Scalar 入力につなぎ、Update で Life を
  それ ×（Step Delta > 0）の分だけ 0 へ Lerp します。このステップで生まれた
  パーティクルは残ります。
- **置き直す**：Update で同じように、位置を Emitter Delta Matrix で
  Transform Point します（または Offset を足します）。
- **分岐**：先に Distance や Kind を Step や Compare で調べます。

サンプルは対照的な 3 つの組み方です。`CameraRainVolume`（反応のいらない
[Camera Wrap](render-graph.md#camera-wrap-rain-snow-dust) のボリューム）、
`CameraSnowFollow`（**Camera Anchor** でエミッターをカメラに置き、5 m 未満の
跳びは雪を残し、遠くへの跳びでは消して新しく出す）、`CameraDustAhead`
（位置とヨーを追う Camera Anchor で 6 m 前方。跳んだら置き直す）。
**Camera Anchor** は Current Camera の行列をエミッター行列にします。Follow は
Position（ワールドの軸）、Position and yaw（ピッチもロールもなし）、
Full rotation で、自分の軸での Offset を足せます。

**GPU で動かすパーティクル** も同じように反応できます。Emission のバーストのほかに、
GPU でも Spawn と Update の中で **Owner Discontinuity** と **Emitter 入力 → Delta Matrix** が
CPU と同じように使えます。ステージの前に値を絞ったり変えたりしたいときは、**Owner Discontinuity** の
出力を **Particle** カードの入力ピン（**パーティクル入力**）につなぐこともできます。Update では、
（**パーティクルステージ入力** の）**Age** と **Step Delta** を比べて（`Age > Step Delta`）、
このステップで生まれたパーティクルを残します。`GpuCameraSnowFollow` は `CameraSnowFollow` の
GPU 版です。`CameraDustAhead` のように GPU パーティクルを置き直すには、アンカーの変化
（新しい行列の Camera Anchor × 前の行列の Camera Anchor の逆行列）を **Delta Matrix** に
つなぎ、前からいるパーティクルをその行列で動かします。

<a id="global-game-io"></a>
## すべてのエフェクトに共通の入出力（グローバルゲーム I/O）

風向き、時刻、落雷、エフェクトが鳴らしたい音など、どのエフェクトでも同じ値やイベントがあります。
**入力プロパティ**、**入力 Signal**、**出力 Signal** の **スコープ** を **グローバル** にすると、
カードは自分だけの名前ではなく、プロジェクトの一覧の項目を使います。

1. **設定 ▸ プロジェクト ▸ グローバルゲーム I/O** を開き、項目を追加します。名前、種類、型と、入力プロパティなら初期値を決めます。
   名前はコードの名前になるので、最初は英字、続けて英数字か `_` を使います。
2. カードの **スコープ** をグローバルにし、インスペクターで項目を選びます。型は項目のものになります。
   どのグローバルなのかは、カードに表示されます。
3. 同じ欄に新しい名前を入力することもできます。このときカードには **未登録** の印が付きます。エフェクトの中では動きますが、
   ゲームからは使えません。**プロジェクトに登録** を押すと一覧に書き込みます。よく似た名前が一覧にあれば、先にそれを候補に出します。

知っておくと役に立つこと：

* 一覧はプロジェクト設定ファイルに入るので、チームで共有できます。エフェクトは項目を ID で参照します。
  名前を変えてもエフェクトを保存し直す必要はなく、変わるのは生成コードだけです。
* 型や初期値の変更は、開いているすべてのエフェクトとプレビューにすぐ届きます。カードのワイヤーが新しい型に合わないときは、
  そのカードだけが前の型のまま残り、ログに名前が出ます。カードでグローバルを選び直してから、つなぎ直してください。
* グローバルのカードも、ほかのゲーム I/O ノードと同じく、ルート、Graph Group、Spawnable Group の中に置けます。別のエフェクトから
  再生されるエフェクトの中でもグローバルのままで、**Effect** ノードにピンは出ません。
* 同じグローバルのカードは、いくつ置いてもポート 1 つ分です。値か自分の位置を持つ出力 Signal だけは、カードごとに 1 つ使います。
* 新しい値は、次のフレームからすべてのエフェクトに届きます。後から生まれたエフェクトは、最初のステップからその値を持ちます。
  グローバルの Signal は、そのとき再生中のエフェクトに届きます。一時停止中や凍結中のエフェクト、
  後のフレームで始まるエフェクトには届きません。
* 一覧には、項目ごとに使っているエフェクトの数が出ます。エフェクトが使っていなくてもゲームのコードが使っていることがあるので、
  自動では消しません。
* エンジンの Material Parameter Collection やグローバルシェーダー値は読みません。マテリアルには[エンジンのマテリアル](engine-integration.md#engine-materials)を使ってください。

名前はコードになります。コンバーターの [`globals` コマンド](batch-conversion.md#globals)か、設定ページでプラグインのフォルダーを決めたときは
エディターが、グローバルごとの ID と、入力ごとの型付きの関数を書き出します。

### ゲームでグローバルを使う {#globals-in-the-game}

書き出したファイルをゲームのコードに加え、一覧の場所をプラグインに教えます。

| エンジン | 一覧 `project.lfxsettings` の置き場所 |
| --- | --- |
| Unreal | コンテンツブラウザーにインポートし、できたアセットを **Project Settings ▸ Plugins ▸ Libera Render Targets ▸ Project Asset** で選びます。変更したら再インポートします。パッケージしたゲームには、プラグインが入れます。 |
| Unity | *Resources* という名前のフォルダーに、ファイル名を変えずに置きます。 |
| Godot | **Project Settings ▸ Libera Fx ▸ Runtime ▸ Project Settings File** で指定します。LIBERA FX プラグインが有効なら、ゲームに必要な分が書き出しに入ります。 |
| 独自エンジン | `LiberaFxConverter globals-list --project project.lfxsettings --output globals.bytes` で作り、ゲームでは `libera_global_io_load_list` に渡します。 |

ゲームは JSON を読みません。インポートや書き出しのときに小さなバイナリーの一覧に変え、間違った項目があればそこで名前を知らせます。別の一覧をゲームに渡すときは、`LiberaFxGlobalList.Convert`（Unity のエディター側）、`LiberaFxGlobals.convert_list`（Godot）、または上のコマンドで作ったものを `SetList`／`set_list` に渡します。

一覧がなくても、エフェクトが自分のグローバルを持ってきます。その場合、グローバルの値を読んだり決めたりできるのは、それを使うエフェクトが一度始まってからです。

エンジンのエディターでグローバルを選べるようにするには、自分のコンポーネントに ID のフィールドを作ります。プロジェクトのグローバルが名前で並ぶ一覧になります。

| エンジン | フィールド | 種類を絞るとき |
| --- | --- | --- |
| Unreal | *Libera Global Id* 型のプロパティ（C++ でも Blueprint でも可）。Libera Globals の関数の **Id** ピンも同じ一覧です。 | C++ のプロパティに `meta = (LiberaGlobalKind = "InputProperty")` |
| Unity | `LiberaFxGlobalId` 型の、シリアライズされるフィールド | `[LiberaFxGlobal(LiberaFxGlobalKind.InputProperty)]` |
| Godot | `@export_custom(PROPERTY_HINT_NONE, "libera_global") var wind: StringName`（LIBERA FX プラグインを有効にしておきます） | `"libera_global:input_property"` |

ほかの種類は *InputSignal* と *OutputSignal* です（Godot では `input_signal` と `output_signal`）。フィールドに保存されるのは ID なので、LIBERA のエディターで名前を変えてもかまいません。一覧を保存すると、ここにも新しい名前が出ます。一覧からなくなった ID は **Not in the list** と表示され、ほかのものを選ぶまでそのまま残ります。

```csharp
// Unity
LiberaGlobals.SetWindDirection(Vector3.right);
LiberaGlobals.SendLightning();
LiberaFxGlobals.BindSignal(LiberaGlobals.Outputs.Boom, e => Shake(e.Effect));
```

```cpp
// Unreal。Blueprint では Libera Globals の Set Global Property …、Send Global Signal、Bind Global Signal
LiberaGlobals::SetWindDirection(this, FVector(1, 0, 0));
LiberaGlobals::SendLightning(this);
ULiberaGlobals::Get(this)->BindSignal(LiberaGlobals::Outputs::Boom, Handler);
```

```gdscript
# Godot
LiberaGlobals.set_wind_direction(Vector3(1, 0, 0))
LiberaGlobals.send_lightning()
LiberaFxGlobals.bind_signal(LiberaGlobals.Outputs.ID_Boom, func(event): shake(event.effect))
```

* 動いているゲームには **グローバルが 1 組** あります。レベルやシーンが変わっても残り、次に実行すると初めからになります。Unreal の Play In Editor では、クライアントごとに別です。エディターとプレビューでは初期値で再生されます。
* 値を決める、読む、初期値に戻す、Signal を送る操作は **どのスレッドからでも** できます。ハンドラーの登録と解除はメインスレッドで行います。
* グローバルの出力 Signal は 1 フレームに 1 回、全エフェクトが自分のイベントを渡し終えてから届きます。その ID のハンドラーが先で、全体のイベント（**On Signal**・`SignalReceived`・`signal_received`）が後です。エフェクト自身のハンドラーには届きません。
* イベントはエフェクト自身のものと同じ型で、送り主の **Effect**（なくなっていれば空）と **Global Id** も入っています。[出力プロパティ](#signal-properties)は送り主のものです。送り主がなくなっていても、ハンドラーの中で読めます。
* 書き出した関数は、グローバルごとの型に合わせて値を渡します。プラグインを直接呼ぶときは、エフェクト自身のプロパティと同じく、Unity の `Vector3` と Unreal の *Location* は必ずワールドの位置になります。位置ではない Vector3 のグローバル（方向や風など）には、Unity では `double[]`、Unreal では *Values* で 3 つの数値を渡してください。Godot は宣言した型に従います。
* プロジェクトにない ID は *NodeNotFound*、型の違う値は *InvalidValueType* になり、ログには ID ごとに 1 回出ます。ファイルを書き出し直してください。
* グローバルの型を変える前に書き出したエフェクトは初期値のままになり、警告に名前が出ます。書き出し直してください。

自作のエンジンでは [C インターフェイス](custom-engine.md#global-game-io)を使います。

## どのエフェクトが送ったか、どうなったか（State Signal） {#state-signal}

Signal を受けてゲームが始めた長い音、ライト、デカールは、エフェクトが終わったら一緒に終わらせる必要があります。急に止めたときも同じです。そのために、どのイベントにも 2 つの番号が入っています。

* **エフェクト ID**：1 つのエフェクトの 1 回の再生です。Restart も含めて、再生のたびに新しくなります。
* **インスタンス番号**：出力 Signal を送った Spawnable Group のインスタンスです。エフェクトの全グループを通して数えます。`0` はエフェクト自身と、グループの外で待ってから送られた Signal（**Delay** のあと）です。

さらに、全エフェクトに共通のイベントが 1 つゲームに届きます。これが **State Signal** で、エフェクト ID、インスタンス番号、種類、理由を持ちます。送るノードはなく、グラフの設定もいりません。

| 種類 | いつ届くか |
| --- | --- |
| **Gone** | 終わったとき。エフェクト ID ごとに 1 回だけ届き、そのあと同じ ID のものは何も届きません。 |
| **Hidden**・**Shown** | ゲーム（単体、タグ、置いてあるオブジェクトごと）または負荷の予算が、エフェクト全体を隠したときと、また描くとき。画面の外に出ただけでは届きません。 |
| **Paused**・**Resumed** | **Pause** やタグの凍結でエフェクトの時間が止まったときと、また進むとき。ゲーム全体の一時停止では届きません。 |

**Gone** には理由が付きます。*Ended*（自分で終わった）、*Stopped*（止めた）、*Owner Gone*（オブジェクト、レベル、シーンがなくなった）、*Failed*（続けられない）、インスタンスだけの *Switched Off*（品質、距離、予算で切られた）です。あとで増えることがあるので、知らない種類と理由は無視してください。

```csharp
// Unity
fx.SignalReceived += e => { if (e.Name == "Burn") sounds[(e.EffectId, e.InstanceNumber)] = StartFlame(e.Position); };
LiberaFxGlobals.StateSignal += (effect, instance, type, reason) =>
{
    if (type == LiberaFxStateSignalType.Gone) StopSounds(effect, instance); // 0 ならこのエフェクトの全部
};
```

```cpp
// Unreal. In Blueprint: On State Signal of Libera Globals
ULiberaGlobals::Get(this)->OnStateSignal.AddDynamic(this, &AFlameSounds::OnState);

void AFlameSounds::OnState(int64 EffectId, int64 InstanceNumber, ELiberaStateSignalType Type, ELiberaGoneReason Reason)
{
    if (Type == ELiberaStateSignalType::Gone) StopSounds(EffectId, InstanceNumber); // 0 ならこのエフェクトの全部
}
```

```gdscript
# Godot
LiberaFxGlobals.state_signal.connect(func(effect_id, instance_number, type, reason):
    if type == LiberaFxGlobals.STATE_GONE:
        stop_sounds(effect_id, instance_number)) # 0 ならこのエフェクトの全部
```

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| イベント | Libera Globals の **On State Signal** | `LiberaFxGlobals.StateSignal` | `LiberaFxGlobals.state_signal` |
| エフェクトの ID | **Get Effect Id** | `EffectId` | `get_effect_id()` |
| ID のエフェクト | **Find Effect By Id** | `LiberaFxGlobals.FindEffect` | `LiberaFxGlobals.find_effect` |
| イベントの中の 2 つの番号 | **Effect Id**・**Instance Number** | `EffectId`・`InstanceNumber` | `effect_id`・`instance_number` |

* 1 フレームの中では、Hidden・Shown・Paused・Resumed が先、次にエフェクトの Signal、最後に Gone の順です。1 フレームの間に元へ戻った変化は届きません。
* エフェクト全体が終わると、中のもの全部に対して、インスタンス `0` の **Gone** が 1 回届きます。1 つのインスタンスの **Gone** は、そのインスタンスが Signal を送っていたときだけ届きます。
* 1 つのエフェクトにたくさんの炎があるときは、**Output Signal** をグループの *中* に置きます。炎ごとに番号と終わりが付きます。パーティクル 1 つ 1 つには付きません。終わりが大事なときはグループのインスタンスを使ってください。
* Unity では、オブジェクトを無効にしたエフェクトは「隠れた」ではなく「終わった」になります。
* 誰も受け取っていない間は、負荷がかかりません。

自作のエンジンでは [C インターフェイス](custom-engine.md)を使います。

## エフェクトの音、音で動くエフェクト {#sound}

LIBERA FX は音を鳴らしません。エフェクトが Signal を送り、ゲーム（エンジンやサウンドの仕組み）が鳴らします。サンプル **SoundSignals** に両方の例があります。

* **短い音：** 地面に当たった火花が、場所と速さを付けて `Hit` を送ります。その場所で音を鳴らします。速さが音の大きさの目安です。
* **続く音：** On Start が `Burn` を送ります。音を鳴らし始めてエフェクト ID で覚えておき、上のコードのように State Signal の **Gone** で止めます。

音が鳴らないときは、**ウィンドウ → デバッグ** の **送った Signal を表示** をオンにします。出力 Signal がそれぞれ何回送られたかがエディターに出ます。

**逆の向き：** 音楽や声に合わせて動くエフェクトは、`Loudness` のような **入力プロパティ** を読みます。音の大きさをエンジンで測り、毎フレーム入れてください。[グローバル](#globals-in-the-game)の入力プロパティなら、すべてのエフェクトに一度に届きます。

```csharp
// Unity: Audio Source のあるオブジェクトに付けます
readonly float[] samples = new float[256];

void Update()
{
    source.GetOutputData(samples, 0);
    float sum = 0;
    foreach (float s in samples) sum += s * s;
    fx.SetProperty("Loudness", Mathf.Sqrt(sum / samples.Length));
}
```

```cpp
// Unreal: Audio は UAudioComponent です。鳴っている間、音の大きさが届きます。Blueprint では On Audio Single Envelope Value
Audio->OnAudioSingleEnvelopeValue.AddDynamic(this, &AMyActor::OnLoudness);

void AMyActor::OnLoudness(const USoundWave* Wave, const float Loudness)
{
    Effect->SetPropertyFloat(TEXT("Loudness"), Loudness);
}
```

```gdscript
# Godot: オーディオバスの音の大きさ
func _process(_delta):
    var decibel = AudioServer.get_bus_peak_volume_left_db(AudioServer.get_bus_index("Music"), 0)
    $LiberaFxEffect.set_property("Loudness", db_to_linear(decibel))
```

## 制限

* プレビュー中に入力プロパティを設定したり、特定のインスタンスを狙って送ったりする操作はエディターにありません。
* 値を持つ Signal の発火は、エフェクト 1 つにつき 1 フレーム 256 回まで（ルートとインスタンスの Signal の合計）です。プラットフォームプロファイルの `signalValuesPerFrame`（[品質とプラットフォームの上限](scalability.md)）で 1〜65536 に変えられます。超えた呼び出しは *QueueRejected* を返し、エフェクトが進むまで何も実行せず、統計に数えられます（`signalValueRejects`。エンジンのログにも警告を 1 度出します）。ライブプレビューで再生しているあいだは、エンジンがこの数を LIBERA FX にも送り、ステータスバーと **プレビュー接続** に数と上限の警告が出ます。作っている途中で上限に気づけます。[制限とコスト](limits-and-costs.md) と、1 フレームに数百のゲームオブジェクトを扱うときは [エフェクトを増やさずに出す](emit-without-new-effects.md) を参照してください。

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

## 次のステップ

* [Signal とライフサイクル](signals-and-lifecycle.md)：届いた Signal で何を始められるか、エフェクトがどう終わるか。
* [Graph Group と Spawnable Group](groups.md)：生成するインスタンスへ値を渡す。
* [接続からゲームでの再生まで](production-workflow.md)：エンジン SDK を入れてパッケージを再生する。
