---
title: Unity の Particle System（Shuriken）から移る
---

[トップ](index.md) · [Particle](cpu-particles.md) · [GPU で動かす Particle](gpu-particles.md) · [Render Graph](render-graph.md)

# Unity の Particle System（Shuriken）から移る

> **対象：** Unity の組み込み Particle System（Shuriken）を使ってきたエフェクトアーティスト・デザイナー向け — 知っている機能が LIBERA FX のどこにあるかを、Effect Graph だけ（CPU / GPU パーティクル・Direct Draw・マテリアル・カーブ・Render Graph・Scalability）で引けます。

表の印：**✓ あり**（同じ考え方の機能がある）、**↔ 別のやり方**（ノードを組み合わせて作る、または考え方が違う）、**✗ なし**（Effect Graph だけではまだできない。番号は対応する課題）。

この印は、その考え方が LIBERA FX にあるかどうかを表します。使うエンジンで確認済みかどうかは、[エンジンごとの違い](engine-differences.md#marks)にあります。自動で取り込む機能はありません。このページは、エフェクトを手で作り直すときに使ってください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 用語の対応

| あなたの知っているもの | LIBERA FX |
|---|---|
| Particle System component | エンジンの `LiberaFxEffect` コンポーネントが再生するエフェクト（`.lfxproj`） |
| 1 つの Particle System | 1 つの **Particle** ノード（**動かす場所** で **CPU** / **GPU** を選択） |
| 子の Particle System | 1 つの Effect Graph に複数のパーティクルノード |
| Main モジュール（開始時の値） | **Spawn** ステージ |
| Emission モジュール | パーティクルの **Emission** グラフ |
| …over Lifetime のモジュール | **Update** ステージ |
| Renderer モジュール | レンダラーのカード（それぞれ **Render Graph** つき） |

1 つの層（炎の 1 層など）は、Spawn で初期値を 1 回だけ決め、Update で毎ステップ動かし、レンダラーのカードで描きます。よく知っているモジュールは、Spawn や Update に置く [標準モジュール](cpu-particles.md#standard-modules)（Initialize Particle、Add Velocity、Size / Color over Life、Drag、Noise Force など）で、設定はインスペクターで変えます。ほかは数個のノードの組み合わせです。よく使う組み合わせは Graph Group にして再利用できます。同じノードとモジュールが CPU と GPU の両方で動きます（[GPU で動かすパーティクル](gpu-particles.md#gpu-standard-modules)）。

## 機能の対応表

### Main モジュール

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Duration, Looping | ↔ 別のやり方 | **寿命** つきの **Spawnable Group**、または Emitter Rate 0 と **アイドル時に自動終了**。 |
| Prewarm | ✓ あり | ルートの [Effect Warmup](time-and-determinism.md#effect-warmup)。エフェクト全体に働きます（CPU・GPU パーティクルが対象。流体は対象外）。 |
| Start Delay | ✓ あり | パーティクルを始める Signal の前に **遅延**。 |
| Start Lifetime / Speed / Size / Rotation / Color | ✓ あり | Spawn の **パーティクルの初期化**（Initialize Particle）標準モジュール：Life の乱数、Size（± Size Random）、Color、Rotation の乱数、Inverse Mass を 1 つのノードで。[標準モジュール](cpu-particles.md#standard-modules) を参照。 |
| Gravity Modifier | ✓ あり | 標準モジュール **重力 (Gravity Force)** を **移動積分** へ。 |
| Simulation Space (Local / World) | ↔ 別のやり方 | パーティクルはエフェクトの空間で動く。**Emitter 行列**（Emitter Matrix）に変換をつなぎ、Update に **Emitter 追従 (Follow Emitter)** を足すとエミッターと一緒に動く。 |
| Simulation Speed | ↔ 別のやり方 | ゲームが自分の時間でエフェクトを進める（一時停止・スローも従う）。グラフの中にエフェクトごとの速さの設定はない。 |
| Scaling Mode | ↔ 別のやり方 | **親の行列** のスケールが Draw / Emitter の行列に届く。 |
| Max Particles | ✓ あり | パーティクルの **パーティクル上限**（固定。超えた分は[生まれず、数えられる](limits-and-costs.md#what-is-counted)）。 |
| Random seed | ✓ あり | パーティクルの **Seed**。同じグラフと Seed なら同じ結果（[時間と決定性](time-and-determinism.md)）。 |
| Stop Action, Culling Mode | ↔ 別のやり方 | Bounds と [誰も見ない描画](scalability.md#unseen-draws)。 |

### Emission と Shape

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Rate over Time | ✓ あり | パーティクルの [Emission](cpu-particles.md#emission-host-graph) グラフの **連続放出 Emitter**。 |
| Rate over Distance | ✓ あり | Emission グラフの **距離で発生**（Spawn per Unit Distance）標準モジュール。Emitted Total を Spawn requests に足す。 |
| Bursts (cycles, interval, probability) | ↔ 別のやり方 | 繰り返す Signal（タイムラインのキー、**遅延**）を **Burst** に入れる。Burst 自体に回数・確率の設定はない。 |
| Shape: Sphere, Cone, Donut, Box, Circle | ✓ あり | Spawn の **形状から放出**（新規: 球・箱・円）と、標準モジュール **Sphere / Box / Torus / Cone Location**。 |
| Shape: Edge, Rectangle | ↔ 別のやり方 | 2 点の間を **スカラー乱数** か Particle ID で **線形補間**。 |
| Shape: Mesh, Skinned Mesh Renderer | ✓ あり | [Point Set](point-sets.md)：Procedural Model・Engine Mesh・Skeletal Mesh の上で **Point Set Sample**（ボーンのグループ・セクション・重み）。 |

### 寿命の間の変化

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Velocity over Lifetime (linear, orbital, radial) | ✓ あり | **寿命で速度**（Velocity over Life）（追加の速度、Start → End）、**渦フォース (Vortex Force)**（軸の周り）か **放射初速 (Radial Velocity)**（外向き）。 |
| Limit Velocity over Lifetime (Drag) | ✓ あり | 標準モジュール **ドラッグ (Drag)**。 |
| Limit Velocity over Lifetime (speed limit) | ✓ あり | **速度の制限**（Limit Velocity）標準モジュール（Max Speed、Dampen）。 |
| Inherit Velocity | ✓ あり | Spawn の **速度の継承**（Inherit Velocity）標準モジュール（Amount）。追いかけ続けるには Update の **Emitter 追従 (Follow Emitter)**。 |
| Force over Lifetime | ✓ あり | 好きな加速度を **移動積分** の Acceleration に足す。 |
| Color over Lifetime | ✓ あり | Update の **寿命で色**（Color over Life）（Start → End Color、Fade In / Out、Alpha Curve）または **寿命でアルファ**（Alpha over Life）標準モジュール。 |
| Color by Speed / Size by Speed | ✓ あり | Update の **速さでサイズ**（Size by Speed） / **速さで色**（Color by Speed）標準モジュール。 |
| Size over Lifetime | ✓ あり | **寿命でサイズ**（Size over Life）標準モジュール（Start / End Scale と Scale Curve）。速さでは **速さでサイズ**。 |
| Rotation over Lifetime / by Speed | ✓ あり | ロールは **回転の速さ**（Rotation Rate）（毎秒の度、± 乱数）か **寿命で回転**（Rotation over Life）標準モジュール。メッシュは **Orientation**（クォータニオン）を書く。 |
| External Forces | ✗ なし | Effect Graph だけではできない。エフェクトをまたぐ風や力の範囲は [World Field](fields.md)（「その先」参照）。 |
| Noise | ✓ あり | 標準モジュール **ノイズフォース (Noise Force)**（流れるカールノイズ）、または Update の **カールノイズ**・**タービュランス**・**FBM**・**グラディエント ノイズ** ノード（CPU・GPU 共通）。 |
| Collision (Planes, World) | ✓ あり | Update の **平面に衝突**・**球に衝突**・**箱に衝突**・**Collide Shape**（CPU・GPU 共通）。跳ね返り、摩擦、球や箱の中に閉じ込める、当たったら消す・数える・そこから生むための **Hit** の出力（Emit Event → [Event Points](point-sets.md#event-points)）。[衝突](cpu-particles.md#平面球箱との衝突) を参照。レベルそのものとの衝突は、Update で **Field に衝突**（Scene Depth の Field や SDF の Field。CPU・GPU 共通）、または CPU の **シーンの深度に衝突**（Field なし。画面に映っている物だけで、深度は 1〜2 フレーム前のもの。[カメラに映る物との衝突](cpu-particles.md#collide-with-the-scene-depth) を参照）。 |
| Triggers | ✓ あり | Update の **球の中で消す**（Kill in Sphere） / **箱の中で消す**（Kill in Box）標準モジュール（Invert で外側を消す）。 |
| Sub Emitters (Birth, Collision, Death) | ✓ あり | パーティクルごと：CPU・GPU パーティクルの Update の **イベントを発行**（Emit Event）でパーティクルに印を付け（死亡時・**Hit** 時・任意の条件）、[Event Points](point-sets.md#event-points) でその位置から生む。GPU パーティクルのイベントは、GPU パーティクルには 1 フレーム後、CPU パーティクルには 2〜3 フレーム後に届き、CPU では一部を取りこぼすことがある（[GPU のイベント](point-sets.md#gpu-event-points)）。エフェクトの部品ごと：**Destroy (natural)** で [Spawnable Group](groups.md) を生み、入力を受け渡す。 |
| Texture Sheet Animation | ✓ あり | スプライトのレンダラーに [Sprite Animation](sprite-animation.md)（自由なセル配置・フレームごとの時間・**フレームブレンド**）。 |
| Custom Data | ✓ あり | **パーティクルカスタム属性** / **パーティクルカスタム属性を設定**（CPU でも GPU でも名前で選ぶ）。Render Graph では **描画パーティクルのカスタム属性** で読む。 |

### 描画

デカール、ソフトパーティクル、ディストーション、流体、GPU パーティクルは、プロジェクトのレンダラーによっても変わります。[レンダラーごとに描けるもの](engine-differences.md#renderers)を参照してください。

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Lights module | ✗ なし | [Light のレンダラー](light-renderer.md)が動くのは、今は Godot だけ（#150）。 |
| Trails module | ✓ あり | パーティクルのトレイルに沿う **Ribbon Renderer**（CPU・GPU 共通）、またはリボン点履歴を描く **Direct Ribbon Renderer**。軌跡の長さを一定に保つ（**長さ（距離）** / **最大の長さ**）、テクスチャをワールドに固定する（UV モード **タイル (ワールド)**）、長さに沿って細く・薄くする（Render Graph の **Normalized Age**）ことができる。[リボンレンダラー](ribbon-renderer.md) を参照。 |
| Render Mode: Billboard, Stretched Billboard | ✓ あり | Render Graph の向きのプリセット：**Camera Billboard（カメラを向く）**・**Particle Facing（速度の向き）**・**速さで伸ばす（速度の向き）**（速いほど長い）・**Target LookAt**。固定の軸には **Facing** ノード。 |
| Render Mode: Horizontal / Vertical Billboard | ↔ 別のやり方 | Render Graph の **Facing (Axis)**（水平・垂直のビルボードなど）。 |
| Render Mode: Mesh | ✓ あり | **Model Renderer** カード（Engine Model か Procedural Model。CPU・GPU 共通）。 |
| Material, Trail Material | ✓ あり | レンダラーの Material ピンに **エンジンマテリアル (Engine Material)** か **Procedural Material**。色はインスタンスごとのデータとして届く。 |
| Sort Mode | ✓ あり | **Sprite Renderer** / **Model Renderer** の **パーティクルの並べ替え**（CPU・GPU 共通）：奥行き・距離・古い順・新しい順（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。正確か、速い近似の[並べ替えの方法](cpu-particles.md#sort-method)を選べます。レンダラー・エフェクトどうしの順番は [Draw Order](draw-order.md)。 |
| Sorting Fudge, Order in Layer | ✓ あり | [Draw Order](draw-order.md) のカードの **Draw Stack** と Sort Group。 |
| Soft Particles (shader) | ✓ あり | [Procedural Material](procedural-resources.md#soft-particles) の **深度フェード**（ソフトパーティクル）と **カメラフェード** をアルファに掛ける。Engine Material でもできる。Material をつながないスプライトのレンダラーでは、**ソフト距離** と **カメラフェード** の設定で同じことができる。 |
| GPU instancing | ✓ あり | レンダラーごとに全パーティクルをまとめて描く。パーティクルごとのシーンオブジェクトは作らない。 |

## まだないもの

Effect Graph だけではまだ作れないものと、その課題です。近いものを作る方法は表の右の列にあります。

* External Forces：Effect Graph だけではできない。エフェクトをまたぐ風や力の範囲は [World Field](fields.md)（「その先」参照）。
* [Light のレンダラー](light-renderer.md)が動くのは、今は Godot だけ（#150）。

## 参考エフェクトを開く

定番のエフェクトを Effect Graph と放出用の簡単な形状で作ったサンプルが同梱されています。**ファイル → 開く** で `Assets/Samples` から開き、Spawn・Update・レンダラーのカードを見比べてください。どのサンプルも Field・Topology のグラフを使わず、Attribute Graph にはその形状だけがあります。

| サンプル | 内容 |
|---|---|
| `ReferenceFire.lfxproj` | 炎：炎・火の粉・上の煙（ループ）。 |
| `ReferenceSmoke.lfxproj` | 煙：上がりながら大きくなるアルファブレンドの煙。 |
| `ReferenceSparks.lfxproj` | 火花：重力で落ちる、速度の向きに伸びた筋。 |
| `ReferenceExplosion.lfxproj` | 爆発（1 回）：閃光・火球・破片の火花・煙・衝撃波のリング・焦げ跡。 |
| `HitMarkBasic.lfxproj` | ヒットマーク（1 回）：白い芯・長さのそろわないトゲ・火花。 |
| `ReferenceMuzzleFlash.lfxproj` | マズルフラッシュ（1 回）：コア・+Z へのコーン・煙。 |
| `ReferenceMagicCircle.lfxproj` | 魔法陣：回る 2 つの Direct Draw の円、地面のやわらかい光、上がる光の粒。 |
| `SparkPortal.lfxproj` | ポータル：曲がりながら燃える火花の輪と、その向こうに見える別の場所。これだけは例外で、火花のほとんどは GPU で動きます。カードは CPU のものと同じで、輪の形も同じ 4 本の線で受け取ります。 |
| `ReferenceTrail.lfxproj` | 軌跡：光る頭が回りながら上下し、テクスチャがワールドに固定された 3 m の軌跡と、頭の光と火花を残す。 |
| `ReferenceLandingDust.lfxproj` | 着地の土ぼこり（1 回）：地面に沿って広がる土煙と、地面で跳ねる小石（Collide Plane）。 |
| `ReferenceSplash.lfxproj` | 水しぶき（1 回）：速度の向きに伸びて落ち、地面で止まるしずく、霧、波紋のリング。 |
| `ReferenceAura.lfxproj` | オーラ：キャラクターの周りで上がり、カールノイズで揺れる炎、火花、足元で回るリング。 |
| `ReferenceBeam.lfxproj` | ビーム：動く 2 点の間に約 10 m、脈打つ太さと、ビームに沿って流れる光（マテリアル「光る線」の Direct Ribbon を 2 点の間の変換で置く）、根元の光、当たった所の火花。 |
| `ReferenceToonFlame.lfxproj` | トゥーンの炎：くっきりした輪郭と塗り分けの色。ブレンドが **マスク** の Procedural Material で、粒が年を取ると欠けて消える。 |
| `ReferenceMagicFire.lfxproj` | 焚き火と魔法の炎：焚き火はカメラの露出に従い、魔法の炎はどの露出でも同じに見える（[露出の打ち消し](procedural-resources.md#exposure-compensation)）。 |

ほかの軌跡や帯は [リボンレンダラー](ribbon-renderer.md) を参照してください。

## その先：ほかのエンジンにないもの

* [World Field](fields.md)：エフェクトをまたいで力・風・密度を共有します。Scene Depth の Field で、GPU パーティクルがカメラに映る物と衝突します。
* [Topology](particle-topology.md)：パーティクルどうしのつながり（リボン・最短経路・伝わる波）。
* [Point Attributes](point-sets.md)：形の上の点に、名前つきの値を持たせて放出に使います。
* [Fluid](fluid.md)：煙・炎・水のグリッドのシミュレーション。
* 1 つのエフェクトを Unreal・Unity・Godot で同じように再生します（違いは [エンジンごとの違い](engine-differences.md) にまとめています）。

## 次に読む

* [最初の噴水を作る](first-fountain.md)：Spawn・Update・レンダラーを 1 つずつ触ります。
* [Particle](cpu-particles.md)・[GPU で動かすパーティクル](gpu-particles.md)：ステージ・標準モジュール・上限。
* [Render Graph](render-graph.md)：向き・色・サイズを描く直前に決めます。
