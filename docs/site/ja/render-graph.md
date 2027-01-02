---
title: Render Graph
---

[ホーム](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Topology](particle-topology.md)

# Render Graph

> **対象：** エフェクトアーティスト・デザイナー向け — 描画時のパーティクルの位置・向き・サイズ・色を調整します。

粒を描くときに、1 つずつ向きを変えたり、伸ばしたり、大きさや色を変えたりできます。いつもカメラを向く煙、速いほど長く伸びる火花、進む方を向く矢などです。粒の動きはそのままで、見え方だけが変わります。

Sprite・Model・Metaball のレンダラーには、そのための **Render Graph** が 1 つずつあります。粒の値と、見ているカメラの両方を使えるので、画面を分割しても、それぞれの画面で正しく見えます。よく使う向きには、ノードのモードか、置くだけのグループがあります（[向き](#which-way-it-faces)）。

Render Graph は粒の値を読むだけで、変えることはありません。レンダラーには必ず 1 つ要るので、消さずに中身を変えてください。

## 開き方と編集

* **Particle カード（CPU・GPU 共通）**：パーティクルの Flow で、**Sprite Renderer**・**Model Renderer**・**Metaball Renderer** のカードの **グラフを編集** を選びます。

Render Graph は通常のノードエディタで開き、階層バーやコピー＆ペーストが使えます。
新しいレンダラーには既定のグラフが入っています。

* Sprite：カメラに向き、パーティクルの Rotation で回転するビルボード。
  `Facing（Camera）→ Roll Axes（Angle = Render Particle の Rotation）→ Render Output（Right, Up）`
  に加え、Position・Size・Color を **描画パーティクル** からつないでいます。
* Model（CPU・GPU）：モデルの軸は **描画行列**（Draw Matrix）とパーティクルの Orientation の積です
  （`Render Context の Draw Matrix ＋ Render Particle の Orientation → Orient Axes → Render Output（X/Y/Z 軸）`）。
  Orientation を設定しないパーティクルは Draw Matrix の軸のままです。
* Metaball：Position と Color を **描画パーティクル** からつなぎ、Radius（`0.25`）と
  Weight（`1.0`）は既定の定数になっています。

グラフはプロジェクトに保存され、パッケージにコンパイルされます。

**Ribbon レンダラー**（**Direct Draw** の Ribbon カードと、**Particle** カードの中の **Ribbon Renderer**）にも Render Graph があります。[Ribbon の契約](#ribbon-contract-direct-draw)を参照してください。帯の設定はこれまでどおりインスペクターで行います（[Topology](particle-topology.md)）。

## コンテキストノード

![Render Graph の流れ：シミュレーション結果を受け取り、カメラごとに Sprite・Model・Metaball・Direct Ribbon の契約へ出力](../images/diagrams/render-graph-pipeline.png)

以下のノードは Render Graph の中だけで使えます。

| ノード | 出力 | 説明 |
|---|---|---|
| **Render View** | View Matrix, Projection | 描画先のカメラ（ワールドのエフェクト座標）。列は Right・Up・Forward・Position です。**Matrix Axes** で分解します。Projection は（0 透視／1 平行投影、縦の画角（ラジアン）または平行投影の高さ（メートル）、縦横比、ニア（メートル））です。 |
| **描画パーティクル** | Position, Local Position, Velocity, Color, Size, Age, Life, Normalized Age, ID, Seed, Rotation, Orientation, Tangent | 読み取り専用。**Tangent**（詳細ピン、リボンの Render Graph だけ）はリボンの点での帯に沿った単位方向（ワールドのエフェクト座標）です。ほかのレンダラーのグラフで読むとコンパイルエラーになります。Position と Velocity はワールドのエフェクト座標、Size はレンダラーの描画スケール込みです。Seed はパーティクルごとに決まる安定した 0〜1 の値です。Rotation はパーティクルのロール（ラジアン）、Orientation はシミュレーション座標でのクォータニオン（x, y, z, w）です。設定しないパーティクルでは 0 と単位クォータニオンになります。 |
| **描画パーティクルのカスタム属性** | Value | パーティクルのカスタム属性を 1 つ読みます。名前（**属性**）で選びます。ピンはその属性の型になり、Bool は 1 か 0 です。 |
| **描画コンテキスト** | Draw Matrix | シミュレーション空間からワールドのエフェクト座標への描画変換です。 |
| **描画出力** | — | レンダラーと一緒に作られ、グラフにちょうど 1 つあります。ピンはレンダラーの契約で決まり、未接続のピンは既定値を使います。スプライトレンダラーとモデルレンダラーでは、**マテリアルパラメーター** が、[エンジンのマテリアルが読む値](material-parameters.md)のピンを増やします。 |

CPU では、それ以外の値ノード（数学・ベクトル・行列・ノイズ・カーブ・Graph Group）を使えます。
Signal を持つノード、Game I/O、ライフサイクルノード、パーティクルステージ、
シミュレーションコンテナは使えません。描画がシミュレーションの状態を変えることはありません。

標準モジュールの **カメラ方向へずらす**（Camera Offset）は、描く Position をカメラの方へ **Offset** m ずらします（メッシュの手前に出す光、壁にめり込まないスプライト）。Render Particle の Position を入れ、出力の Position を Render Output につなぎます。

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
| **Facing** | Position, Velocity, Axis, Target | Right, Up | **Camera** はビューに向きます（ビューの Right と Up）。**Velocity** と **Axis** は Up をパーティクルの Velocity か固定の Axis に沿わせ、Right を見る人の方へ回すので、スプライトはその方向に伸びます。方向がゼロのときや見る人を向いているときは Camera に戻ります。**Target** は、その点に置いたカメラがパーティクルを見ているかのように点の方へ向きます（上はワールドの Y）。目標がパーティクルの真上・真下・同じ位置のときは Camera に戻ります。Position と Velocity は未接続ならパーティクルの値を読みます。 |
| **Roll Axes** | Right, Up, Angle | Right, Up | Right と Up を Angle（ラジアン）だけ回します。Right が Up の方へ回ります。 |
| **Orient Axes** | Matrix, Orientation | X 軸, Y 軸, Z 軸 | Matrix × Orientation。クォータニオンで単位軸を回し、Matrix（たとえば Draw Matrix）でスケールごとワールドへ運びます。Matrix は未接続なら単位行列です。 |
| **Ribbon Facing** | Position, Tangent, Target, Axis, Twist | 法線, 幅の方向 | リボンの Render Graph だけ（CPU のリボン）。帯の Tangent を保ったまま、リボンの面を **カメラ**（描画ビューの位置。平行投影では -Forward）、**対象の位置**、**固定の軸** の方へ向けます。方向を Tangent に垂直な面へ射影したものが法線です。**Twist**（ラジアン）はそのあと法線を Tangent まわりに回します。幅の方向は Tangent × 法線です。Position と Tangent は未接続ならリボンの点の値を読みます。[リボンの向き](#ribbon-orientation)を参照してください。 |

パーティクルはステージの中で Rotation と Orientation を設定します（CPU はパーティクル属性のピン。
GPU では Rotation は組み込みで、Orientation はパーティクルが宣言する Float4 の属性 `Orientation` です）。

<a id="which-way-it-faces"></a>

## 向き

粒がどちらを向くかは、Render Graph だけで決まります。レンダラーの **グラフを編集** で開きます。
描画出力の次のピンにつないだものが、いつもそのまま使われます。ほかの場所の設定で変わることはありません。

| レンダラー | ピン | 新しいグラフでは |
|---|---|---|
| スプライト | **右方向**、**上方向** | `向き（カメラ）→ 軸のロール（回転）`：カメラを向きます |
| モデル | **X・Y・Z の軸** | `描画行列 ＋ 向き → 軸の向き` |
| リボン | **法線** | つながっていません。リボンの **カメラ向き** か **固定上方向** が使われます |

向きを変えるには、ノードのモードを変えるか、ノード一覧の **向き** からグループを置きます。

| したいこと | 使うもの |
|---|---|
| スプライトを速度の向きに | ノード **向き** のモード「速度」 |
| スプライトをある点に向ける | ノード **向き** のモード「対象」 |
| スプライトを立てたままにする | ノード **向き** のモード「軸」 |
| スプライトを地面に寝かせる（輪、魔法陣） | グループ **地面に寝かせる** |
| 速いほど長くなる筋（火花、雨） | グループ **速さで伸ばす** |
| モデルをある点に向ける | グループ **モデルを対象に向ける** |
| リボンをカメラや点に向ける、地面に寝かせる | ノード **リボンの向き** を **法線** につなぎ、モードを選ぶ（カメラ、対象の位置、固定の軸） |

グループは、置いてから、出力を描画出力の同じ名前のピンにつなぎます。置いただけでは、線もノードも変わりません。
Size、Position、Rotation は、つなぐまでは粒の値が使われます。そのため、グループの前にも後ろにも自分のノードを置けます。

**速さで伸ばす** には 2 つの設定があります。

- **Length per m/s**：速さ 1 m/s ごとに、もとの長さの何倍ぶん伸びるかです。0.05 なら、20 m/s の火花は 2 倍の長さになります。遅い粒には、1 のように大きな値を使います。
- **Front End**：0 ならスプライトの真ん中、1 なら先の端が粒の位置に来ます。1 にすると筋が粒の後ろに伸びるので、火花が当たった物に食い込みません。**Position** もつないでください。

自分で作った向きも同じように使えます。ノードを Graph Group にまとめて保存すると、ノード一覧でこれらと並びます。
一覧に出るのは、中のノードが使える場所だけです。**リボンの向き** や **接線** が入ったグループは、リボンの Render Graph だけに出ます。

対象の位置は、ワールドのエフェクト座標です。オーナーと一緒には動きません。

MCP：`libera_render_graph_orientation` で、これらのピンを決めているものを読めます。変えるときは、上と同じようにノードを置いてつなぎます。グループは `libera_graph_insert_module` で置きます。

<a id="render-view"></a>

## 描画ビュー

エフェクトと各 Spawnable Group は、描き込む **描画ビュー** を名前で持ちます
（インスペクターの **描画ビュー**（Render View）、既定は `Game`）。エフェクトのシミュレーションは 1 回だけで、
そのスコープは、このビューを描くカメラにだけ描かれます。

- ビューのタグがないカメラは `Game` だけを描きます。
- タグを付けたカメラは、リストにあるビューだけを描きます（ゲームのエフェクトも描くときは `Game` もリストに入れます）。
  タグは、Unreal では **Libera Render Views** コンポーネント（カメラまたは Scene Capture のアクター）、
  Unity では `LiberaFxRenderViews` コンポーネント、Godot ではグループ `libera_view_<名前>` で付けます。
  `SetCameraView` で割り当てたカメラも、そのビューを描きます。
- スコープの Render View ノード、カメラ向き、Camera Wrap、Camera バウンズは、そのビューを描くカメラを使います。
- どのカメラも描かないビューはどこにも描かれず、エンジンがログを出します。

VR では両目とも、両目の中央を向きます。左右の目に同じスプライトが見えます。
Unreal の GPU パーティクルは `Libera.RenderViews.StereoFacing 1` で目ごとに向けられます。
Godot のレイヤーの決まりは[エンジンごとの違い](engine-differences.md)を参照してください。

<a id="chosen-cameras"></a>
### 選んだカメラにだけ見せる

画面分割の片方だけにインクを出す、1 つのカメラにだけ雨を降らせる、といったときに使います。ゲームが再生ごとに決めます。エフェクトのファイルは変えません。

1. 上のどれかの方法で、カメラにビューの名前（たとえば `Left`）を付けます。
2. **再生（Play）の前に**、エフェクトの **Render View** を `Left` にします。Unreal では Libera Effect コンポーネントの `RenderView`、
   Unity では `LiberaFxEffect` の `RenderView`、Godot では `LiberaFxEffect` ノードの `render_view` です。エンジンのエディターでも設定できます。

作者が `Game` に描いたものは、すべて `Left` に描かれます。作者がほかのビューに入れたものは、そのままです。シミュレーションは 1 回だけです。
Render View ノード、カメラ向き、Camera Wrap、Camera バウンズは選んだカメラに従うので、雨はそのカメラのまわりにだけ降ります。

- **空のとき：** 作者が作ったとおりに描きます。
- **1 つのカメラ以外のすべてに見せるとき：** ほかのカメラ全部に名前（たとえば `Others`）を付け、エフェクトを `Others` にします。
- **タグを付けたカメラ**のリストには、`Game` も入れてください。入れないと、ほかのエフェクトが映りません。
- **再生中**は変わりません。新しいビューは、次の Play から使います。
- **デカールとエンジンのライト**はシーンのものです。Unity と Unreal では、どのカメラにも映ります。
  [エンジンごとの違い](engine-differences.md)を見てください。

<a id="camera-wrap-rain-snow-dust"></a>
## Camera Wrap（雨・雪・ちり）

**Camera Wrap** は、カメラと一緒に動く箱の中にパーティクルを描きます。
各位置を、カメラの位置に **Box centre** を足した点のまわりで **Box size**
ごとに折り返します。箱の面から出たパーティクルは反対の面から戻るので、
小さなシミュレーションの箱が果てしなく見え、しかも粒はワールドの位置を
保ちます。変わるのは描く位置だけで、シミュレーション、衝突、World Field は
シミュレーションの位置を見ます。箱はカメラの位置だけを追い、回転は追わない
ので、カメラを回しても雨は渦を巻きません。

Render Particle の Position をつなぎ、出力の Position を Render Output の
Position に（速度で向ける Facing を使うなら Facing の Position にも）つなぎます。
**Edge Fade** は箱の中で 1、面に向かって **Edge fade** メートルで 0 に
なります。アルファに掛けてください。レンダラーのバウンズは
**カメラの位置のボックス**（CPU なら自動でも可）にします。固定ボックスは
コンパイルエラーです。全体の組み方は `CameraRainVolume` サンプルにあります。

これはプレイヤーのまわりの天候を作る、独立したオプションの 1 つです。ほかの
オプション（Camera Anchor、Owner Discontinuity）は
[ゲーム I/O](game-io.md#owner-discontinuity-cuts-switches-teleports) にあります。
ショットに合わせて組み合わせてください。サンプルの選び方は出発点です。

<a id="model-contract"></a>

## Model の契約

**Model Renderer**（CPU・GPU）と **Direct Model Renderer** が使います。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| X 軸 | Vector3 | Direction | (1, 0, 0) |
| Y 軸 | Vector3 | Direction | (0, 1, 0) |
| Z 軸 | Vector3 | Direction | (0, 0, 1) |
| スケール | Vector3 | — | (1, 1, 1) |
| Color | Color | — | パーティクルの Color |

Model が[Vertex Animation](vertex-animation.md)の間は、**Model Renderer**（CPU・GPU）にも **アニメーション**（Float）が出ます。
アニメーションの中の位置を 0〜1 で渡します。つながなければ、自動で再生します。

軸でモデルを回し、スケールで大きさを掛けます。色はインスタンスごとのカラーとして
モデルのマテリアルに渡ります（これを読まないマテリアルでは無視されます。エンジン側のシェーダーヘルパー仕様は
[SDK・ランタイムの詳細](engine-integration.md) を参照してください）。

<a id="metaball-contract"></a>

## Metaball の契約

**Metaball Renderer**（CPU・GPU）と **Direct Metaball Renderer** が使います。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| 半径 (Radius) | Float | Length | 0.25 |
| 重み (Weight) | Float | — | 1.0 |
| Color | Color | — | パーティクルの Color |

有効なパーティクル（`Radius > 0`・`Weight > 0`）を Marching Cubes で 1 つの滑らかな
3D メッシュとして生成します。寄与するパーティクルの色は、表面の頂点カラーとして滑らかにブレンドされます。
1 より大きい色は光り、アルファは 1 より大きくも、0 より小さくもできます。0〜1 に収めるには、Render Graph に **Saturate** か **Clamp** を入れます。
頂点カラーはリニアの光です。0〜1 しか使えない場合が 2 つあります。Unreal のモバイルレンダラーと、Godot で
`LIBERA_METABALL_VERTEX` を呼ばない Engine Material です（[エンジンのマテリアル](engine-integration.md#engine-materials)）。

<a id="metaball-shapes"></a>

**箱・カプセル・リング。** カードの **形状**（Shape）で、すべてのパーティクルの形を変えます。出力の **形状** につなぐと、パーティクルごとに選べます。このとき、次の出力も使います。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| 形状 (Shape) | Float | — | カードの形状：0 球、1 箱、2 カプセル、3 リング |
| Size | Vector3 | — | 0.5, 0.5, 0.5 |
| 溶け合う幅 (Melt Width) | Float | Length | 0.1 |
| X 軸・Y 軸・Z 軸 | Vector3 | Direction | 1, 0, 0 · 0, 1, 0 · 0, 0, 1 |

* **Size** は、形を囲む箱の全体の大きさ（メートル）です。カプセルは Y 方向に立ち、Y が長さ、X が直径です。リングは水平で、X が外側の直径、Y が太さ（X の 3 分の 1 まで）です。
* **軸** が形の向きを決め、軸の長さが Size に掛かります。新しいカードでは、パーティクルの Orientation につながっています。
* **溶け合う幅** は、表面からどこまで離れた相手に届くかです。**Voxel Size** より小さくはなりません。すき間が溶け合う幅の半分くらいになると、2 つの形は 1 つにつながります。
* **球** は半径だけを使います。すべてのパーティクルが球なら、この計算はまったく行いません。

<a id="decal-contract"></a>

## Decal の契約

**Decal Renderer**（CPU・GPU）と **Direct Decal Renderer** が使います（[デカールのレンダラー](decal-renderer.md)）。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| X Axis | Vector3 | Direction | (1, 0, 0) |
| Y Axis | Vector3 | Direction | (0, 1, 0) |
| Z Axis | Vector3 | Direction | (0, 0, 1) |
| Size | Vector3 | — | (1, 0.5, 1) |
| Color | Color | — | パーティクルの Color |

パーティクルごとに箱を 1 つ置きます。中心・軸・大きさ（メートルで幅・投影の深さ・長さ）です。デカールは −Y Axis の
向きに、箱の中の面へ投影します。Color はデカールの色に掛かり、アルファで薄くなります。

<a id="light-contract"></a>

## Light の契約

**Light Renderer**（CPU・GPU）と **Direct Light Renderer** が使います（[Light のレンダラー](light-renderer.md)）。

| 出力 | 型 | 空間 | 既定 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| Color | Color | — | パーティクルの Color |
| Brightness | Float | — | 1 |
| Radius | Float | Length | 3 |

パーティクルごとに、Radius メートル以内のシーンを照らします。Color、そのアルファ、Brightness を掛けたものが強さです。
1 のとき、1 m 先で光のほうを向いた白いつや消しの面が白になります。

<a id="radial-blur-contract"></a>

## Radial Blur の契約

**CPU Radial Blur Renderer**・**Direct Radial Blur Renderer** が使います（[Radial Blur](draw.md#radial-blur)）。

| 出力 | 型 | 空間 | 既定 |
|---|---|---|---|
| Position | Vector3 | Position | パーティクルの Position |
| Strength | Float | — | 1 |
| Reach | Float | Length | 5 |
| Length | Float | — | 0.25 |
| Falloff | Float | — | 1 |
| Spin | Float | — | 0 |
| Inner Radius | Float | — | 0 |
| Softness | Float | — | 0.5 |
| Opacity | Float | — | 1 |
| Depth Margin | Float | Length | 0 |

パーティクルの 1 つ 1 つが、放射ブラーの中心になります。値の意味は、Output Property の `PostProcess.RadialBlur` と同じです
（[ポストプロセス](engine-integration.md#post-process)）。Reach が 0 なら画面全体です。カメラを読む Render Graph は、カメラごとに計算し直します。

<a id="ribbon-contract-direct-draw"></a>

## Ribbon の契約（Direct Draw）

Direct Draw の Ribbon カードは、点リストまたは位置履歴の点ごとに Render Graph を評価します。
**Particle** カードの **Ribbon Renderer**（と Field・Point Set の Topology のリボン）は、
幅の倍率と Tint を掛けたあとの帯の点ごとに評価します。Render Particle の Position・Size・Color は、
点の位置・幅・色です。Age・Life・Normalized Age は時間ではなく、帯の中の場所です。Age はいちばん新しい点からの距離、
Life は帯の長さなので、Normalized Age はいちばん新しい点で 0、いちばん古い点で 1 です。Velocity は 0 です。

| 出力 | 型 | 空間 | 既定値 |
|---|---|---|---|
| Position | Vector3 | Position | 点の位置 |
| 幅（X） | Vector2 | Length | 点の幅 |
| Color | Color | — | 点の色 |
| 法線（ねじれ） | Vector3 | Direction | (0, 0, 0) |
| 幅の向き | Vector3 | Direction | (0, 0, 0) |

法線はその点での帯の面の向きです。ゼロでない法線を出すと、帯がそこで進む向きを軸に回ります（ねじれ）。
ゼロならリボンの Facing 設定のままです。幅は Vector2 スロットの X です。
**幅の向き**（Width Direction）は、リボンの両端の位置を決めます。点から両側へ、この向きに幅の半分ずつ離れたところが端になります。
進む向きに対して斜めでもよいので、刃や翼に沿ったリボンを作れます。長さは関係なく、向きだけを使います。
ゼロでない点では、法線や Facing 設定より優先します。向きが自動で反転することはなく、きつい曲がりでも幅は細くなりません。
リボンの途中で符号を変えないでください。変わったところでリボンが交差します。
GPU パーティクルのリボンは、Topology を作ったあと、作った帯の点ごとに GPU でグラフを評価します。点は Position、Size（幅, 幅）、Color、Tangent をエフェクトのワールドで持つ Render Particle です。ノードは GPU の Render Graph で使えるものに限られ、Render Particle の ID と Seed は使えません。既定のグラフは評価しません。

**Particle** カード（CPU・GPU）の Ribbon カードでは、**描画パーティクルのカスタム属性**（Render Particle Custom）で、
そのパーティクルのカスタム属性を読めます。たとえば、パーティクルごとに持たせた幅や向きを使えます。
つながった 2 つのパーティクルの間では、値がなめらかに変わります。軌跡の点は、色と同じように、置かれたときの値を持ち続けます。
**動かす場所** が **GPU** のときは、カードのマテリアルと Render Graph を合わせて数値 16 個まで読めます。描画パーティクルのカスタム属性では、整数の値は選べません。
リボンは、カードが入っているパーティクルの粒をつなぐものにしてください。点リスト、点履歴、Field、Point Set、
ほかのパーティクルをつなぐリボンにはこの値がなく、書き出すときにエラーで知らせます。

<a id="ribbon-orientation"></a>

### リボンの向き

**Ribbon Facing** は、リボンが経路に沿ったまま、面をカメラ・目標・軸の方へ向けます。
帯の点ごとに、方向（カメラへ、目標へ、または軸）をその点の Tangent に垂直な面へ射影し、それを法線にします。
リボンの幅は Tangent × 法線の方向に広がります。Render Particle の **Tangent** は点での帯の方向です
（前の点から次の点へ。両端は片側。前の点と同じ位置の点は、その点の方向を引き継ぎます）。
Render Graph が点を動かす前の位置で測ります。

壊れやすいケースとそのときの動き：

* **方向が Tangent と平行**（帯の真正面にカメラがある、固定軸が上で帯が垂直など）：その点には自分の幅の方向がないので、
  前の点の幅の方向を引き継ぎ、リボンが急に回りません。帯の最初の点は Tangent に垂直な軸に戻ります。
* **方向がゼロ**（目標が点と同じ位置、Axis がゼロ）：法線はゼロになり、その点はリボンレンダラー自身の向き
  （カメラ向き／固定上方向）を使います。
* **隣り合う点での裏返り**：CPU リボンのすべての帯で、前の点の幅の方向から 90° より大きく回る幅の方向は反転します。
  法線とその逆向きは同じ面を表すので、法線がグラフから来てもリボンレンダラーの向きから来ても、リボンが蝶ネクタイ状に折れることはありません。
* **ねじれ**：Ribbon Facing の Twist は法線を Tangent まわりに回します（定数でも、Normalized Age などをつないでも可）。
  ほかのゼロでない法線の出力でもリボンはねじれます。隣り合う 2 点のあいだで 90° を超えるねじれは裏返り（上）として扱われるので、
  ねじれは数点かけて少しずつ付けてください。

GPU パーティクルのリボンでも、Render Graph の Normal には同じ連続性が効きます。グラフのあと、帯ごとに 1 つの GPU スレッドが順にたどります。Normal が 0 の点はリボンレンダラーの向きを使い、これは GPU で点ごとに作るので、隣どうしの反転は直しません。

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
* **何かの方を向くリボン** — サンプルの `CpuRibbonFaceCamera` は、1 つのカーブのループを、
  **リボンの向き** の 3 つのモードで並べて描きます。左はループの中心の点の方を向き（結晶を囲む帯のように）、
  上はカメラの方を向き、右は固定軸を上にして地面に沿って平らです。

## GPU パーティクル

**動かす場所** が **GPU** のときは、**Particle** カード内の **Sprite Renderer**・**Model Renderer**・**Metaball Renderer**・**Ribbon Renderer** の各カードがそれぞれの Render Graph を持ちます。
グラフは小さな GPU プログラムにコンパイルされ、エンジンが描画の前に GPU 上で実行します。
シミュレーションが二重に走ることはありません。

CPU の Render Graph との違い:

* **描画パーティクル** は Position、Local Position、Velocity、Color、Size、Age、Life、
  Normalized Age、Seed、Rotation、Orientation を出力します。**ID** は GPU では使えません。パーティクルごとの安定した値には Seed を使います。
  Orientation はパーティクルの Float4 属性 `Orientation` を読みます（ない場合は単位クォータニオン）。
* **描画パーティクルのカスタム属性** は、**Particle** カードの属性を **名前で** 読みます。**属性** の一覧から選んでください。
  Value ピンは、選んだ属性の型（たとえば Float3）になります。Bool は 1 か 0 です。Int と UInt の属性は一覧に出ません。
  属性の名前を変えると、ノードもついていきます。どこからも書き込まれない属性は 0 になります。
  GPU パーティクルの Ribbon レンダラーでは、このノードはまだ使えません。

  [![GPU で動かす Sprite Renderer の Render Graph。属性 Heat が Vector3 から Vector4、Vector4 から Color を通って、描画出力の色に入る](../images/editor/gpu-render-attribute-ja.png)](../images/editor/gpu-render-attribute-ja.png)

* 使えるノード：GPU の Render Graph のメニューには、定義でここで使えるとされたノードだけが出ます。
  Scalability と品質ティアは実行中の品質ティアに追従します（[品質とプラットフォームの上限](scalability.md#in-render-graphs) を参照）。
  下の一覧はノード定義から生成しています。Reroute・Named Reroute・Group・Comment も使えます。
  使えないノードを貼り付けたり読み込んだりすると、理由付きの赤枠になり、コンパイルはそのノードを指すエラーになります。
  [ノードを使える場所](editor-reference.md#node-availability) を参照してください。

<!-- node-availability:gpuRender:begin -->
0〜1 に収める、2 次元ベクトル、2 点の間の変換、2の累乗、3 次元ベクトル、3D ベクトル乱数、3x3 行列に変換、3x4 行列に変換、4 次元ベクトル、4x4 行列に変換、AbsVector2、AbsVector3、AbsVector4、ATan、ATan2、Clamp、Color から Vector4、Compose Vector4、Cos、CrossVector3、DegToRad、DotVector2、DotVector3、DotVector4、FBM、Finish の状態、Floor、Fカーブ（スカラー）、Int32 乗算、Int32 加算、Int32 減算、Int32 除算、Int32→スカラー、LengthVector2、LengthVector3、LengthVector4、LerpVector2、LerpVector3、LerpVector4、Log、Log10、Mad、MaxVector2、MaxVector3、MaxVector4、MinVector2、MinVector3、MinVector4、NormalizeDeg、NormalizeRad、NormalizeVector2、NormalizeVector3、NormalizeVector4、PI、Pow、RadToDeg、Remap Vector2、Remap Vector3、Remap Vector4、Round、Sign、Sin、Sqrt、Tan、TR 行列を抽出 (Scale なし)、Transform を分解、TwoPI、Vector2 から Vector3、Vector2 から Vector4、Vector2 を合成、Vector2 マスク、Vector2 乗算、Vector2 分解、Vector2 加算、Vector2 減算、Vector2 除算、Vector3 から Vector2、Vector3 から Vector4、Vector3 を合成、Vector3 マスク、Vector3 乗算、Vector3 分解、Vector3 加算、Vector3 減算、Vector3 除算、Vector4 から Color、Vector4 から Vector2、Vector4 から Vector3、Vector4 マスク、Vector4 乗算、Vector4 分解、Vector4 加算、Vector4 減算、Vector4 除算、かつ、ではない、どちらか一方、または、インスタンス正規化経過時間、インスタンス経過時間、イージング、エフェクト経過時間、オイラー角からクォータニオン、カメラで折り返す、カールノイズ、クォータニオン、クォータニオン XYZW 合成、クォータニオンからオイラー角、クォータニオンでベクトル回転、クォータニオンを行列に、クォータニオン乗算、クォータニオン単位回転、クォータニオン正規化、クォータニオン球面補間、グラディエント ノイズ、スカラー、スカラー→Int32（ゼロ方向に切り捨て）、スカラーから Vector2、スカラーから Vector3、スカラーから Vector4、スカラー乱数、スケーラビリティ、ステップ、ゼロ方向に切り捨て、タービュランス、デルタ時間、リボンの向き、乗算、位置・回転・スケール、共役クォータニオン、切り上げ、列挙値、列挙選択（Color）、列挙選択（Scalar）、列挙選択（Vector 2）、列挙選択（Vector 3）、列挙選択（Vector 4）、剰余、加算、単位球内の乱数、単位球面上の乱数、向き、品質ティア、均等な方向、小数部分、座標を変換、指数関数、描画コンテキスト、描画パーティクル、描画パーティクルのカスタム属性、描画ビュー、描画出力、整数、整数乱数（Scalar）、方向を変換、時間、最大値、最小値、減算、滑らかなステップ、真偽値、真偽値からスカラー、範囲の変換、絶対値、線形補間、色、色のグラデーション、行列の積 (親 × ローカル)、行列の軸、行列を作成、行列を行に分解、軸のロール、軸の向き、軸角からクォータニオン、逆クォータニオン、逆線形補間、逆行列、選ぶ、除算
<!-- node-availability:gpuRender:end -->

## GPU で描く CPU スプライト {#cpu-sprites-on-the-gpu}

グラフが GPU で動くノードだけでできている **Sprite Renderer**（**動かす場所** が **CPU** のとき）は、エンジンの GPU スプライトの経路で描かれます。
エディタは Render Graph を GPU プログラムにもコンパイルし、エンジンは毎フレーム生きている CPU パーティクルをアップロードして、
そのプログラム・描画順・スプライトのインスタンス作成を GPU で実行します。規則は CPU のままです。
**ID**・**Seed**・**Normalized Age**・**Orientation**・**描画パーティクルのカスタム属性** は CPU の値を読み、**Time** はどちらの経路でも
エフェクト（システムが Spawnable の中にあるときは、その Spawnable インスタンス）が始まってからの秒数を読み、
ワイヤーのない F カーブもそれに従います。カーブはキーから正確に評価され、コンポジションのパーツはパーツごとに描かれます。変わるのは精度だけです。
CPU は倍精度、GPU は単精度で評価するので、位置や色が単精度の最後の桁で違うことがあります。

Render Texture のターゲットの下にあるスプライトや、Engine Material のスプライトも同じ経路を通ります。
グラフが **Render Particle Tangent** を使うとき（コンパイルが理由を出します）と、
Procedural Material と Sort Mode を持つスプライトが Render Texture のターゲットの下にあるときは、
CPU の経路のままです。Unreal、Godot、Unity で使えます。
Godot でエンジンのレンダラーが Compatibility のときは RenderingDevice がなく、Unreal の Shader Model 5 未満のモバイルレンダラーではこの処理が動かず、Unity でコンピュートシェーダーを使えないデバイスでは処理を流せないので、そこでは CPU の経路のままです。
Bounds が Fixed でないとき、カリング用の箱は描くフレームのパーティクル位置の箱を、スプライトがそこからはみ出す分だけ広げたものです
（はみ出す量は 1〜2 フレーム後に GPU で測り、余裕を持たせます）。グラフの Position がパーティクルの位置でないとき
（たとえばグラフで足したオフセット）は、カリング用の箱がありません。Fixed のバウンズを付けない限り、カリングもスキップもされません。
環境変数 `LIBERAFX_CPU_SPRITES_GPU=0` を設定すると、比較のためにすべての CPU スプライトを CPU の経路で描きます。

Godot では **Model Renderer**（CPU 時）も同じ経路を通ります。Render Graph を GPU で実行し、各モデルの配置と色を
描画に使う MultiMesh へ直接書き込みます。マテリアルは何でもよく、何も足す必要はありません。
配置が鏡像になるモデル（負のスケール）は、CPU の経路と同じく鏡像用の 2 つ目の MultiMesh で描きます。
Procedural Model は CPU の経路のままです。この経路で描いたモデルの数は描画統計の `cpu_model_gpu_draws` で分かります。
Unreal と Unity、および Decal・Metaball・Ribbon レンダラーでは、CPU パーティクルは引き続き CPU で評価します。

<a id="camera-matrix-in-simulation-graphs"></a>
## シミュレーショングラフでのカメラ行列

**現在のカメラ**（Current Camera）は **Camera Matrix**・**Valid**・**投影**・**カット** を出力します。
位置や軸は **Matrix Axes**（または Decompose Transform）で Translation と各軸を取り出します。
投影は x が 0 で透視・1 で平行投影、y が縦の画角（ラジアン）か平行投影の高さ（メートル）、
z がアスペクト、w がニアです。カットはカメラが飛んだフレーム（カメラカットやテレポート）
だけ 1 になるので、天候のエミッターが飛んだ距離を埋めずにリセットできます。エミッターの移動量を測る
**Previous Value** の **Reset** に **カット** をつないでください。履歴をリセットしても、生成済みの粒子は消えません。

**ビュー** の設定で、どのカメラを読むかを選びます。

* **Game**（既定）：プレイヤーのカメラ。
* そのほかの名前（英数字と `_`、たとえば `Minimap`）：ゲームが `SetCameraView` / `set_camera_view` で
  その名前に渡すカメラ、またはその名前のタグを付けたカメラ（[SDK・ランタイムの詳細](engine-integration.md) を参照）。
  名前はプロジェクトで自由に決めます。特別な意味があるのは `Game` だけです。

1 つのエフェクトに Current Camera はビューごとに 1 つまで置けます。Current Camera は
シミュレーションの処理用です。描画には Render Graph 内の **Render View** を使ってください。
エンジンは、ビューが 1 フレームでカット距離（既定 10 m、**Camera Cut Distance** /
`camera_cut_distance`）より遠くへ動いたときもカットを報告します。

Unity の `Game` は、メイン画面に描く有効なカメラのうち、最後に描くものです。メイン画面に描くカメラがなければ、
テクスチャや別のディスプレイに描くカメラのうち、最後に描くものを使います。
`LiberaFxEffect` の **Effect Camera Override** で、カメラを自分で指定できます。

<span id="engine-support"></span>
## Render View に使うカメラ

| エンジン | Render View に使うカメラ |
|---|---|
| Unreal Engine | スプライト、モデル、リボン、メタボール：描画するすべてのビュー（各カメラ・シーンキャプチャ・エディタビューポート）。デカールとレンダーターゲットのスロット：1 台の描画カメラ。エフェクトコンポーネントの **Effect Camera Override**、なければプレイヤーのカメラ、なければアクティブなレベルエディタのビューポートです。プレイヤーがいないワールドで、描くビューが Scene Capture だけのときは、**Effect Camera Override**（**Libera FX > Playback**、Blueprint からも設定可）に、キャプチャと同じ位置のカメラを入れてください。入れないと、スプライトがキャプチャのほうを向きません。 |
| Unity | スプライト、モデル、リボン、メタボール：エフェクトを描く各カメラ。デカール、ライト、レンダーターゲットのスロットに描く CPU のカード：1 台のカメラ。エフェクトの **Effect Camera Override**、なければ[上で説明した](#camera-matrix-in-simulation-graphs) `Game` のカメラです。`MainCamera` のタグは要りません。有効なカメラがないあいだは、最後のカメラを使い続けます。スクリプトから手動でレンダリングするカメラでも使えます。 |
| Godot | スプライト、モデル、リボン、メタボール：エフェクトを描く各 `Camera3D`。デカール、ライト、レンダーターゲットのスロットに描く CPU のカード：エフェクトの **Camera Path**、なければビューポートのアクティブな `Camera3D`。 |

[描画ビュー](#render-view)が `Game` でないスコープは、どのエンジンでも、そのビューを描くカメラを使います。

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

フリップブックの再生については[Sprite Animation](sprite-animation.md)、マテリアルのシェーダー仕様については[エンジンのマテリアル](engine-integration.md#engine-materials)を参照してください。
