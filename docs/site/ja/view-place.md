---
title: UI と 2D ゲームのエフェクト
---

[トップ](index.md) · [ゲーム I/O](game-io.md) · [SDK・ランタイムの詳細](engine-integration.md)

# UI と 2D ゲームのエフェクト

> **対象：** ゲームプログラマー（メニューや 2D のレベルにエフェクトを出す）＆ エフェクトアーティスト（そこで使えるもの）向け。

**View Place** は、エフェクトを映す画面上の四角い場所です。ボタンの光、リザルト画面の紙吹雪、2D のレベルのヒットなどに使います。エフェクトはいつもどおりメートルで作ります。四角の位置と、1 メートルを何ピクセルにするかは、ゲームが決めます。

**今 View Place があるのは Godot です。** Unity と Unreal にも同じ名前で入ります。それまでは、自分で用意したカメラとレンダーテクスチャーで UI に映してください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## ボタンにエフェクトを出す

```gdscript
var place := LiberaFxViewPlace.add_view_place(button, "Button", Vector2.ZERO, button.size)
place.margin = 40
var glow := place.add_effect(preload("res://fx/button_glow.lfxp"))
button.pressed.connect(func(): glow.send_signal("Pressed"))
```

- `add_view_place(parent, view, position, size, pixels_per_metre = 100.0)` は、Control・CanvasLayer・Node2D に場所を足します。位置は親の中での左上の角です。大きさを (0, 0) にすると親いっぱいになります。
- `add_effect(package)` は、場所の中央でエフェクトを再生し、その `LiberaFxEffect` を返します。エフェクト側の準備はいりません。
- 場所はふつうの Control です。移動、アンカー、削除もほかの Control と同じです。シーンに **LiberaFxViewPlace** ノードを手で置くこともできます。クリックは受け取らないので、下のボタンはそのまま押せます。
- 場所を消すと、`add_effect` で入れたエフェクトも消えます。

## エフェクトの大きさ

| 設定 | 意味 |
| --- | --- |
| `pixels_per_metre`（100） | 1 メートルを何ピクセルで映すか。幅 2 m のエフェクトは 200 ピクセルになります |
| `height_in_metres`（0 = オフ） | 四角の高さをメートルで決めます。ピクセルの大きさには左右されません。どの画面でもパネルいっぱいに出したいときに使います |
| `margin`（0） | 四角の外側にも描く幅（ピクセル）。光や火花が端でまっすぐ切れるときに増やします。増やした分も描画するので、必要な分だけにしてください |

四角の縁を回るようなエフェクトは、場所の大きさを受け取れます。`PlaceSize` という名前の Vector2 の **入力プロパティ**（Input Property）を作ってください。`add_effect` が場所の大きさをメートルで入れ、変わったら更新します。

## 1 つの場所にたくさん出す

ゲーム側のエフェクトを場所に立たせることもできます。エフェクトの **Render View** にタグ（例：`Battle`）を付け、ゲームは同じタグの場所を足して、`place_to_world` の位置にエフェクトを置きます。

```gdscript
hit.position = place.place_to_world(point)   # 場所の左上の角からのピクセル
hit.restart()
```

- タグは英数字と `_` で 1〜32 文字です。`Game` はゲーム本体のビューなので、場所のタグにはできません。
- 1 つのゲームで使えるタグは **4 つ**までです。同じタグの場所はいくつでも作れ、エフェクトは自分が立っている場所にだけ映ります。
- エフェクトが入った後は、場所のタグを変えられません。

## 2D のレベル

画面全体を覆う場所を 1 つ作り、`Camera2D` に付いて動かします。

```gdscript
# レベルで 1 回：キャラクター（z_index 0）と前景（z_index 10）の間
var place := LiberaFxViewPlace.add_view_place(level, "Battle", Vector2.ZERO, Vector2.ZERO)
place.follow_canvas = true
place.z_index = 5

# ヒットのたびに
hit.position = place.place_to_world(enemy.global_position)
hit.restart()
```

`follow_canvas` をオンにすると、`place_to_world` にはレベルの中の位置を渡します。カメラが動いても、ズームしても、回っても、エフェクトはレベルの同じ位置に残るので、軌跡や煙がずれません。このとき、位置、大きさ、`margin`、`height_in_metres` は使われません。

1 つの場所のエフェクトは、すべて同じ重なり順になります。キャラクターの後ろと前の両方に出すときは、タグを分けて場所を 2 つ作ってください。

## ゲームを一時停止しているとき

場所は描画を続けます。中のエフェクトが動くのは、エフェクトの **Process Mode** が **Always** のときだけです。タイムスケール 0 で止めるゲームでは、**Ignore Time Scale** もオンにしてください。

## エフェクトを作る人へ

場所の中の見た目は、同じレンダラーの 3D シーンに置いたときと同じです。ただし、エフェクトの後ろにシーンはありません。

| ノードや機能 | View Place の中では |
| --- | --- |
| Post Process カード、Distortion | 何も起きません。エフェクトの名前が入った警告が出ます |
| ライティングするマテリアル | ライトがありません。Unlit のマテリアルを使ってください |
| Soft distance、Depth Fade、シーンとの衝突、デカール | なじませる相手も、当たる相手も、貼る面もありません |
| 手前へ飛んでくるパーティクル | 大きくなりません。カメラに遠近がないためです |
| ゲームのブルーム | UI には掛かりません。光は、やわらかい加算スプライトで描いてください |
| 加算の **Engine Material** | 場所の後ろが暗くなります。LIBERA FX のマテリアルを使ってください |

**Compatibility** レンダラーでは、エフェクトの一部が再生されません。これは 3D シーンでも同じです。[Compatibility で再生できるもの](godot-compatibility.md)を参照してください。

## 負荷

隠れている場所、画面の外の場所、再生中のエフェクトがない場所は、何も描きません。動いている場所は、自分の大きさの絵を 1 枚描きます。Forward+ と Mobile では、光を 3D シーンと同じように足すため、後ろの画面のその部分もコピーします。プロジェクト設定で **HDR 2D** をオンにすると、コピーはなくなります。どちらの負荷も、ピクセルの数に応じて増えます。

## うまく映らないとき

| 見えるもの | 直し方 |
| --- | --- |
| 何も映らず、出力にエラーがある | タグが空、`Game`、使えない名前、または 5 つ目です。親がない場合もあります |
| 何も映らず、エラーもない | ゲーム側のエフェクトの Render View が場所のタグと違うか、`place_to_world` の位置に立っていません |
| エフェクトが端でまっすぐ切れる | `margin` を増やします |
| エフェクトの後ろの背景が消える、おかしい | 場所が `CanvasGroup` の中か、**Clip Children** を使う親の下にあります。そこでは Godot が画面をコピーしません。場所を外に出すか、HDR 2D をオンにしてください |
