---
title: Render Graph
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [Topology ・リボン](particle-topology.md)

# Render Graph

すべてのレンダラーは **Render Graph** を持ちます。Render Graph は、各パーティクルを
**ビューごとに** どう描くかを決める、小さく純粋なグラフです。シミュレーションは 1 回だけ実行し、
Render Graph はエンジンが描画するときに *レンダラー × ビュー × パーティクル* 単位で評価されます。
そのため、複数カメラ（分割画面・シーンキャプチャ・エディタビューポート）に向くビルボードや、
カメラ以外を向くビルボードも、レンダラーの設定ではなく通常のグラフ編集で作れます。

## 開き方と編集

CPU パーティクルの Flow でレンダラーカードをクリックすると、通常のノードエディタで
そのレンダラーの Render Graph が開きます。パンくず・元に戻す・コピー＆ペーストが使えます。
新しいレンダラーには、カメラに向く Sprite ビルボードと同じ結果になる既定グラフが入っています。

`Render View → Matrix Axes →（X Axis, Y Axis）→ Render Output（Right, Up）`

グラフはプロジェクトに保存され、パッケージにコンパイルされます。Render Graph のない
レンダラーは不正です。従来動作へのフォールバックはありません。

## コンテキストノード

以下のノードは Render Graph の中だけで使えます。

| ノード | 出力 | 説明 |
|---|---|---|
| **Render View** | View Matrix | 描画中のビューのカメラ（ワールドのエフェクト座標）。列は Right・Up・Forward・Position です。**Matrix Axes** で分解します。 |
| **Render Particle** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed | 読み取り専用。Position と Velocity はワールドのエフェクト座標、Size は描画スケール込みです。Seed は ID から求めた安定した 0〜1 の値です。 |
| **Render Particle Custom** | Value | CPU カスタム属性のスロットを 1 つ読みます（**Slot** で選択）。 |
| **Render Context** | Draw Matrix | シミュレーション空間からワールドのエフェクト座標への描画変換です。 |
| **Render Output** | — | レンダラーと一緒に作られ、グラフに 1 つだけあります。ピンはレンダラーの契約で決まり、未接続のピンは既定値を使います。 |

それ以外の値ノード（数学・ベクトル・行列・ノイズ・カーブ・Graph Group）は使えます。
Signal を持つノード、Game I/O、ライフサイクルノード、パーティクルステージ、
シミュレーションコンテナは使えません。描画がシミュレーションの状態を変えることはありません。

## Sprite の契約

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| Right | Vector3 | Direction | (1, 0, 0) |
| Up | Vector3 | Direction | (0, 1, 0) |
| Size | Vector2 | Length | パーティクルの Size |
| Color | Color | — | パーティクルの Color |

空間は、エンジンが各値を自分の座標系と単位に変換する方法を表します。
位置は変換、方向は回転のみ、長さはスケールだけが適用されます。

## 例

* **カメラに向くビルボード** — 既定グラフです。
* **固定方向を向く** — Right/Up を未接続のままにするか、定数をつなぎます。
* **速度方向に伸びる筋** — 正規化した Velocity を Up に、Up とビューの Forward 軸の外積を Right につなぎます。
* **パーティクルごとの色のフェード** — Color に Normalized Age のカーブを掛けます。

## GPU パーティクル

GPU の **RenderSprite** ステップは、それぞれ **GPU Sprite** または **GPU Sprite Animation** レンダラーノードを持ちます（CPU の Sprite / Sprite Animation レンダラーに対応）。2 つを切り替えてもグラフは保たれます。
Sprite の契約と既定グラフは CPU と同じです。ノードはフローのステップと一緒に作られ、削除されます。
手動では配置できません。Flow のカードの **Open Render Graph** から開きます。
グラフは小さな Render ステージの GPU プログラムにコンパイルされ、エンジンが GPU 上でビューごとに評価してから、
その出力から Sprite の四角形を作ります。シミュレーションが二重に走ることはありません。

CPU の Render Graph との違い:

* **Render Particle** は Position、Local Position、Velocity、Color、Size、Age、Life、
  Normalized Age、Seed を出力します。**ID** は GPU では使えません。
* **Render Particle Custom** は GPU のカスタムスロット 0〜2 を読みます。
* 使えるノード: 四則演算、Min/Max/Clamp、Lerp、Mad、三角関数、Abs、
  Floor/Ceil/Round/Fraction/Sign/Modulo、Pow/Sqrt/Exp/Log、Saturate、ベクトルの合成・分解・変換、
  Normalize、Length、Dot、Cross、Matrix Axes、Time、定数。それ以外はコンパイルエラーになります。
* GPU Ribbon レンダラーにはまだ Render Graph がありません。

## シミュレーショングラフでのカメラ行列

**Current Camera** は **Camera Matrix** と **Valid** を出力します。位置や軸は
**Matrix Axes**（または Decompose Transform）で Translation と各軸を取り出します。
Current Camera はシミュレーション用にゲームが渡す 1 台のカメラです。ビューごとの描画には
Render Graph 内の **Render View** を使ってください。

## エンジン対応

| エンジン | 状態 |
|---|---|
| Unreal Engine 5.7 以降 | CPU Sprite（シーンプロキシでビューごとに評価）と GPU Sprite（描画前のコンピュートパスでビューごとに評価）に対応。各カメラ・シーンキャプチャ・エディタビューポートで正しい向きになります。 |
| Unity, Godot | 未実装です。Render Graph を使うレンダラーを含むパッケージは、これらのランタイムでは読み込みを拒否します。 |

Unreal では、Render Graph の Sprite はビューごとに作るダイナミックメッシュです。
独自の CPU Sprite マテリアルは、パーティクルの色を **Vertex Color** で受け取ります（UV0 は Sprite の UV）。
マテリアルの詳しい契約は Unreal の `USAGE.txt` を参照してください。

拡張: 今後追加するレンダラーは独自の Render Output 契約を宣言するだけで、
編集可能な Render Graph が自動的に使えます。Topology やフィールドの読み取りは、
コンテキストノードとして追加する予定です。
