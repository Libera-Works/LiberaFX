---
title: Render Graph
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md) · [Topology・リボン](particle-topology.md)

# Render Graph

> **対象：** エフェクトアーティスト・デザイナー向け — 描画時のパーティクルの位置・向き・サイズ・色を調整します。

Sprite・Model・Metaball のレンダラーは、それぞれ **Render Graph** を持ちます。Render Graph は、
各パーティクルをどこにどう描くかを決める、小さく純粋なグラフです。シミュレーションは 1 回だけ実行し、
Render Graph はエンジンが描画するときに、描画先のカメラを使って描くパーティクルごとに評価されます。
カメラに向くビルボード、速度方向に伸びる筋、何かの方を向くモデルなども、
レンダラーの設定ではなく通常のグラフ編集で作れます。

Render Graph は値を読むだけで、シミュレーションを変えることはできません。
Render Graph のないレンダラーは不正で、組み込みの代替動作はありません。

## 開き方と編集

* **CPU パーティクル**：パーティクルの Flow で、**CPU Sprite Renderer**・
  **CPU Model Renderer**・**CPU Metaball Renderer** のカードの **グラフを編集** を選びます。
* **GPU パーティクル**：**GPU Sprite Renderer**・**GPU Model Renderer**・
  **GPU Metaball Renderer** のカードの **グラフを編集** を選びます。

Render Graph は通常のノードエディタで開き、階層バーやコピー＆ペーストが使えます。
新しいレンダラーには既定のグラフが入っています。

* Sprite：カメラに向き、パーティクルの Rotation で回転するビルボード。
  `Facing（Camera）→ Roll Axes（Angle = Render Particle の Rotation）→ Render Output（Right, Up）`
  に加え、Position・Size・Color を **Render Particle** からつないでいます。
* Model（CPU・GPU）：モデルの軸は **Draw Matrix** とパーティクルの Orientation の積です
  （`Render Context の Draw Matrix ＋ Render Particle の Orientation → Orient Axes → Render Output（X/Y/Z 軸）`）。
  Orientation を設定しないパーティクルは Draw Matrix の軸のままです。
* Metaball：Position と Color を **Render Particle** からつなぎ、Radius（`0.25`）と
  Weight（`1.0`）は既定の定数になっています。

グラフはプロジェクトに保存され、パッケージにコンパイルされます。

**Ribbon レンダラー**（**Direct Draw** の Ribbon カードと、CPU パーティクルの中の
Ribbon レンダラー）にも Render Graph があります。[Ribbon の契約](#ribbon-contract-direct-draw)
を参照してください。帯の設定はこれまでどおりインスペクターで行います
（[Topology・リボン](particle-topology.md)）。

## コンテキストノード

![Render Graph の流れ：シミュレーション結果を受け取り、カメラごとに Sprite・Model・Metaball・Direct Ribbon の契約へ出力](../images/diagrams/render-graph-pipeline.png)

以下のノードは Render Graph の中だけで使えます。

| ノード | 出力 | 説明 |
|---|---|---|
| **Render View** | View Matrix, Projection | 描画先のカメラ（ワールドのエフェクト座標）。列は Right・Up・Forward・Position です。**Matrix Axes** で分解します。Projection は（0 透視／1 平行投影、縦の画角（ラジアン）または平行投影の高さ（メートル）、縦横比、ニア（メートル））です。 |
| **Render Particle** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed, Rotation, Orientation | 読み取り専用。Position と Velocity はワールドのエフェクト座標、Size はレンダラーの描画スケール込みです。Seed はパーティクルごとに決まる安定した 0〜1 の値です。Rotation はパーティクルのロール（ラジアン）、Orientation はシミュレーション座標でのクォータニオン（x, y, z, w）です。設定しないパーティクルでは 0 と単位クォータニオンになります。 |
| **Render Particle Custom** | Value | パーティクルのカスタム属性スロットを 1 つ読みます（**Slot** で選択）。 |
| **Render Context** | Draw Matrix | シミュレーション空間からワールドのエフェクト座標への描画変換です。 |
| **Render Output** | — | レンダラーと一緒に作られ、グラフにちょうど 1 つあります。ピンはレンダラーの契約で決まり、未接続のピンは既定値を使います。 |

CPU では、それ以外の値ノード（数学・ベクトル・行列・ノイズ・カーブ・Graph Group）を使えます。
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

<a id="facing-and-orientation-nodes"></a>

## 向きを作るノード

描画するビューとパーティクルから、Right / Up やモデルの軸を作るノードです。
ふつうのベクトル計算にコンパイルされるので、CPU と GPU で同じように動きます。

| ノード | 入力 | 出力 | 説明 |
|---|---|---|---|
| **Facing** | Position, Velocity, Axis | Right, Up | **Camera** はビューに向きます（ビューの Right と Up）。**Velocity** と **Axis** は Up をパーティクルの Velocity か固定の Axis に沿わせ、Right を見る人の方へ回すので、スプライトはその方向に伸びます。方向がゼロのときや見る人を向いているときは Camera に戻ります。Position と Velocity は未接続ならパーティクルの値を読みます。 |
| **Roll Axes** | Right, Up, Angle | Right, Up | Right と Up を Angle（ラジアン）だけ回します。Right が Up の方へ回ります。 |
| **Orient Axes** | Matrix, Orientation | X 軸, Y 軸, Z 軸 | Matrix × Orientation。クォータニオンで単位軸を回し、Matrix（たとえば Draw Matrix）でスケールごとワールドへ運びます。Matrix は未接続なら単位行列です。 |

パーティクルはステージの中で Rotation と Orientation を設定します（CPU はパーティクル属性のピン。
GPU では Rotation は組み込みで、Orientation はパーティクルが宣言する Float4 の属性 `Orientation` です）。

<a id="render-view"></a>

## 描画ビュー

エフェクトと各 Spawnable Group は、描き込む **描画ビュー** を名前で持ちます
（インスペクターの **Render View**、既定は `Game`）。いまのエンジンは `Game` ビューだけを描きます。
ほかの名前は `Game` として描き、一度だけログを出します。設定はパッケージに入るので、
あとから名前付きのビュー（メニュー、画面分割）を足してもパッケージは変わりません。

<a id="model-contract"></a>

## Model の契約

**CPU Model Renderer** と **GPU Model Renderer** が使います。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| X 軸 | Vector3 | Direction | (1, 0, 0) |
| Y 軸 | Vector3 | Direction | (0, 1, 0) |
| Z 軸 | Vector3 | Direction | (0, 0, 1) |
| スケール | Vector3 | — | (1, 1, 1) |
| Color | Color | — | パーティクルの Color |

軸でモデルを回し、スケールで大きさを掛けます。色はインスタンスごとのカラーとして
モデルのマテリアルに渡ります（これを読まないマテリアルでは無視されます。エンジン側のシェーダーヘルパー仕様は
[SDK・ランタイムの詳細](engine-integration.md) を参照してください）。

<a id="metaball-contract"></a>

## Metaball の契約

**CPU Metaball Renderer**・**Direct Metaball Renderer**・**GPU Metaball Renderer** が使います。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| 半径 (Radius) | Float | Length | 0.25 |
| 重み (Weight) | Float | — | 1.0 |
| Color | Color | — | パーティクルの Color |

有効なパーティクル（`Radius > 0`・`Weight > 0`）を Marching Cubes で 1 つの滑らかな
3D メッシュとして生成します。寄与するパーティクルの色は、表面の頂点カラーとして滑らかにブレンドされます。

<a id="ribbon-contract-direct-draw"></a>

## Ribbon の契約（Direct Draw）

Direct Draw の Ribbon カードは、点リストまたは位置履歴の点ごとに Render Graph を評価します。
CPU パーティクルの Ribbon レンダラー（と Field・Point Set のトポロジーのリボン）は、
幅の倍率と Tint を掛けたあとの帯の点ごとに評価します。Render Particle の Position・Size・Color は、
点の位置・幅・色です。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | 点の位置 |
| 幅（X） | Vector2 | Length | 点の幅 |
| Color | Color | — | 点の色 |
| 法線（ねじれ） | Vector3 | Direction | (0, 0, 0) |

法線はその点での帯の面の向きです。ゼロでない法線を出すと、帯がそこで進む向きを軸に回ります（ねじれ）。
ゼロならリボンの Facing 設定のままです。幅は Vector2 スロットの X です。
GPU パーティクルのリボンは既定のグラフだけを使えます。グラフを変えるとビルドがエラーになります。

## レンダーターゲット

Render Graph は、レンダラーがどこに描くかに左右されません。Render Texture の[ターゲット](render-targets.md)の下でも
同じグラフがクアッドを置き、マテリアルが画面ではなくスロットに RGBA を書きます。
色の出力はこれまでどおりマテリアルに届くので、そのアルファでゆがみを弱められます。

## 例

* **カメラに向くビルボード** — Sprite の既定グラフです。
* **固定方向を向く** — Right/Up を未接続のままにするか、定数をつなぎます。
* **速度方向に伸びる筋** — 正規化した Velocity を Up に、Up とビューの Forward 軸の外積を Right につなぎます。
* **パーティクルごとの色のフェード** — Color に Normalized Age のカーブを掛けます。
* **進行方向を向くモデル** — 正規化した Velocity からモデルの軸を作ります（固定の上方向との Cross など）。

## GPU パーティクル

GPU パーティクルの Sprite・Model・Metaball の描画ステップは、それぞれの契約を持つ
**GPU Sprite Renderer**・**GPU Model Renderer**・**GPU Metaball Renderer** ノードを持ちます。
ノードはレンダラーのカードと一緒に作られ、削除されます。手動では配置できません。
グラフは小さな GPU プログラムにコンパイルされ、エンジンが描画の前に GPU 上で実行します。
シミュレーションが二重に走ることはありません。

CPU の Render Graph との違い:

* **Render Particle** は Position、Local Position、Velocity、Color、Size、Age、Life、
  Normalized Age、Seed、Rotation、Orientation を出力します。**ID** は GPU では使えません。パーティクルごとの安定した値には Seed を使います。
  Orientation はパーティクルの Float4 属性 `Orientation` を読みます（ない場合は単位クォータニオン）。
* **Render Particle Custom** は GPU のカスタムスロット 0〜2（Custom0〜Custom2）を読みます。
* 使えるノード：GPU の Render Graph のメニューには、定義でここで使えるとされたノードだけが出ます。
  Scalability と品質ティアは実行中の品質ティアに追従します（[品質とプラットフォームの上限](scalability.md#in-render-graphs) を参照）。
  下の一覧はノード定義から生成しています。Reroute・Named Reroute・Group・Comment も使えます。
  使えないノードを貼り付けたり読み込んだりすると、理由付きの赤枠になり、コンパイルはそのノードを指すエラーになります。
  [ノードを使える場所](editor-reference.md#node-availability) を参照してください。

<!-- node-availability:gpuRender:begin -->
0〜1に制限、2 次元ベクトル、2の累乗、3 次元ベクトル、4 次元ベクトル、AbsVector2、AbsVector3、AbsVector4、Clamp、Color から Vector4、Compose Vector4、Cos、CrossVector3、DegToRad、DotVector2、DotVector3、DotVector4、Facing（向き）、Floor、LengthVector2、LengthVector3、LengthVector4、LerpVector2、LerpVector3、LerpVector4、Log、Log10、Mad、MaxVector2、MaxVector3、MaxVector4、MinVector2、MinVector3、MinVector4、NormalizeVector2、NormalizeVector3、NormalizeVector4、Orient Axes（軸の向き）、PI、Pow、RadToDeg、Roll Axes（軸のロール）、Round、Sign、Sin、Sqrt、Tan、TwoPI、Vector2 から Vector3、Vector2 から Vector4、Vector2 乗算、Vector2 分解、Vector2 加算、Vector2 減算、Vector2 除算、Vector3 から Vector2、Vector3 から Vector4、Vector3 乗算、Vector3 分解、Vector3 加算、Vector3 減算、Vector3 除算、Vector4 から Color、Vector4 から Vector2、Vector4 から Vector3、Vector4 乗算、Vector4 分解、Vector4 加算、Vector4 減算、Vector4 除算、イージング (Ease)、カラー、スカラー、スカラーから Vector2、スカラーから Vector3、スカラーから Vector4、スケーラビリティ、ステップ、ゼロ方向に切り捨て、乗算、切り上げ、剰余、加算、品質ティア、小数部分、座標を変換、座標を平行移動、指数関数、描画コンテキスト、描画パーティクル、描画パーティクルのカスタム属性、描画ビュー、描画出力、方向を変換、時間、最大値、最小値、減算、滑らかなステップ、絶対値、線形補間、行列の積 (親 × ローカル)、行列の軸、行列を作成、行列を行に分解、逆線形補間、除算
<!-- node-availability:gpuRender:end -->

<a id="camera-matrix-in-simulation-graphs"></a>
## シミュレーショングラフでのカメラ行列

**Current Camera** は **Camera Matrix**・**Valid**・**投影**・**カット** を出力します。
位置や軸は **Matrix Axes**（または Decompose Transform）で Translation と各軸を取り出します。
投影は x が 0 で透視・1 で平行投影、y が縦の画角（ラジアン）か平行投影の高さ（メートル）、
z がアスペクト、w がニアです。カットはカメラが飛んだフレーム（カメラカットやテレポート）
だけ 1 になるので、天候のエミッターが飛んだ距離を埋めずにリセットできます。エミッターの移動量を測る
**Previous Value** の **Reset** に **カット** をつないでください。履歴をリセットしても、生成済みの粒子は消えません。

**ビュー** の設定で、どのカメラを読むかを選びます。

* **Game**（既定）：プレイヤーのカメラ。
* **Menu**：メニュー用に割り当てたカメラ（画面に固定した平行投影のカメラなど）。
  Unreal はスポナブルコンポーネントの **Menu Camera**、Unity もスポナブル
  コンポーネントの **Menu Camera**、Godot はエフェクトプレイヤーの `menu_camera_path` です。
* そのほかの名前（英数字と `_`）：ゲームから名前で渡されるカメラ（[SDK・ランタイムの詳細](engine-integration.md) を参照）。

1 つのエフェクトに Current Camera はビューごとに 1 つまで置けます。Current Camera は
シミュレーションの処理用です。描画には Render Graph 内の **Render View** を使ってください。
エンジンは、ビューが 1 フレームでカット距離（既定 10 m、**Camera Cut Distance** /
`camera_cut_distance`）より遠くへ動いたときもカットを報告します。

<span id="engine-support"></span>
## エンジン対応

3 つのエンジンすべてが、CPU・GPU の Sprite と Model のレンダラーで Render Graph を評価します。

| エンジン | Render View に使うカメラ |
|---|---|
| Unreal Engine | GPU レンダラー：描画するすべてのビュー（各カメラ・シーンキャプチャ・エディタビューポート）。CPU レンダラー：1 台の描画カメラ。エフェクトコンポーネントの **Effect Camera Override**、なければプレイヤーのカメラ、なければアクティブなレベルエディタのビューポートです。 |
| Unity | CPU レンダラー：レンダラーのビルボード用カメラ、なければ `Camera.main`。GPU レンダラー：エフェクトを描く各カメラ（カメラを指定した場合はそのカメラだけ）。 |
| Godot | ビューポートのアクティブな `Camera3D`。 |

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

フリップブックの再生については[パーティクルのアニメーション](sprite-animation.md)、マテリアルのシェーダー仕様については[エンジンのマテリアル](engine-integration.md#engine-materials)を参照してください。
