---
title: Godot のパーティクルから移る
---

[トップ](index.md) · [CPU Particle](cpu-particles.md) · [Render Graph](render-graph.md)

# Godot のパーティクルから移る

> **対象：** Godot の GPUParticles3D / CPUParticles3D と ParticleProcessMaterial を使ってきたエフェクトアーティスト・デザイナー向け — 知っている機能が LIBERA FX のどこにあるかを、Effect Graph だけ（CPU / GPU パーティクル・Direct Draw・マテリアル・カーブ・Render Graph・Scalability）で引けます。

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
| GPUParticles3D / CPUParticles3D ノード | Effect Graph の **GPU Particle** / **CPU Particle** ノード |
| 複数のパーティクルノードを置いたシーン | 複数のパーティクルノードを持つ 1 つのエフェクト（`.lfxproj`） |
| ParticleProcessMaterial（開始時の値） | **Spawn** ステージ |
| ParticleProcessMaterial（毎フレーム） | **Update** ステージ |
| Amount, Explosiveness | パーティクルの **Emission** グラフと **Capacity** |
| Draw Passes とマテリアル | レンダラーのカード（それぞれ **Render Graph** つき） |

1 つの層（炎の 1 層など）は、Spawn で初期値を 1 回だけ決め、Update で毎ステップ動かし、レンダラーのカードで描きます。よく知っているモジュールは、Spawn や Update に置く [標準モジュール](cpu-particles.md#standard-modules)（Initialize Particle、Add Velocity、Size / Color over Life、Drag、Noise Force など）で、設定はインスペクターで変えます。ほかは数個のノードの組み合わせです。よく使う組み合わせは Graph Group にして再利用できます。同じモジュールを、GPU パーティクルのカーネルにも置けます（[GPU の標準モジュール](gpu-particles.md#gpu-standard-modules)）。

## 考え方の違い {#mindset}

LIBERA FX に来ると、3 つの習慣が変わります。

* **エフェクトは 1 度置き、シグナルで出す。** ヒットのたびにパーティクルのシーン（One Shot）をインスタンス化するのではなく、レベルやアクターにエフェクトを 1 つ置いておき、ヒットの位置を付けてシグナルを発火します。発火ごとに Spawnable のインスタンスが 1 つできます。プレイ中にエフェクトを作る時間はかからず、1 つのエフェクトにすべての種類（ヒットのすべての属性、敵のすべての技）を入れられます。[エフェクトを増やさずに出す](emit-without-new-effects.md) を参照してください。
* **ドメインをつないで作る。** 点（Point Set）、Field、エフェクトのパーティクル、Topology、描画はそれぞれ別のグラフで、データは明示的なつながりで渡します。ルートの一覧でつながりが見えます。あるエフェクトが書いた World Field（たとえば風）はワールドのすべてのエフェクトが読み、共有の点はその名前を読むすべてのエフェクトが読みます。
* **1 回作れば 3 エンジンで同じ。** 同じ `.lfxp` が Unreal Engine・Unity・Godot で同じシミュレーションで動きます。シーン、カメラ、描画の呼び出しはエンジンが受け持ちます（[エンジンごとの違い](engine-differences.md)）。

## 機能の対応表

### 放出

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Amount | ↔ 別のやり方 | パーティクルの **パーティクル上限**（固定。超えた分は[生まれず、数えられる](limits-and-costs.md#what-is-counted)）。 |
| Lifetime | ✓ あり | Spawn の **パーティクルの初期化**（Initialize Particle）標準モジュール：Life の乱数、Size（± Size Random）、Color、Rotation の乱数、Inverse Mass を 1 つのノードで。[標準モジュール](cpu-particles.md#standard-modules) を参照。 |
| One Shot / Explosiveness | ✓ あり | Emission グラフの **Initial Burst**（開始時に 1 回）か、Signal を入れる **Burst**。 |
| Preprocess | ✓ あり | ルートの [Effect Warmup](time-and-determinism.md#effect-warmup)。エフェクト全体に働きます。CPU パーティクルだけが対象です。 |
| Speed Scale | ↔ 別のやり方 | ゲームが自分の時間でエフェクトを進める（一時停止・スローも従う）。グラフの中にエフェクトごとの速さの設定はない。 |
| Randomness / Seed | ✓ あり | パーティクルの **Seed**。同じグラフと Seed なら同じ結果（[時間と決定性](time-and-determinism.md)）。 |
| Fixed FPS / Interpolate | ↔ 別のやり方 | エフェクトのルートの **固定ステップ**：30・60・120 Hz、既定はオフ（[固定ステップ](time-and-determinism.md#fixed-step)）。CPU・GPU パーティクルと流体が対象で、パーティクルは最後の 2 ステップの間を補間して描く（1 ステップ遅れ、ゲーム側で切れる）。流体は最後のステップを描く。 |
| Visibility AABB | ✓ あり | [Draw Order](draw-order.md#bounds) のカードの Bounds。 |
| Local Coords | ↔ 別のやり方 | パーティクルはエフェクトの空間で動く。**Emitter 行列**（Emitter Matrix）に変換をつなぎ、Update に **Emitter 追従 (Follow Emitter)** を足すとエミッターと一緒に動く。 |
| Emission Shape: Point, Sphere, Box, Ring | ✓ あり | Spawn の **形状から放出**（新規: 球・箱・円）と、標準モジュール **Sphere / Box / Torus / Cone Location**。 |
| Emission Shape: Points / Directed Points (from mesh) | ✓ あり | [Point Set](point-sets.md)：Procedural Model・Engine Mesh・Skeletal Mesh の上で **Point Set Sample**（ボーンのグループ・セクション・重み）。 |
| Sub Emitter (Constant, At End, At Collision) | ✓ あり | パーティクルごと：CPU・GPU パーティクルの Update の **イベントを発行**（Emit Event）でパーティクルに印を付け（死亡時・**Hit** 時・任意の条件）、[Event Points](point-sets.md#event-points) でその位置から生む。GPU パーティクルのイベントは、GPU パーティクルには 1 フレーム後、CPU パーティクルには 2〜3 フレーム後に届き、CPU では一部を取りこぼすことがある（[GPU のイベント](point-sets.md#gpu-event-points)）。エフェクトの部品ごと：**Destroy (natural)** で [Spawnable Group](groups.md) を生み、入力を受け渡す。 |

### ParticleProcessMaterial

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Direction, Spread, Initial Velocity | ✓ あり | **速度を足す**（Add Velocity）標準モジュール（Direction のまわりのコーン、ランダムな速さ）、外向きの速さは **点から速度を足す**（Add Velocity from Point）。エミッターの向きには **方向を変換** で合わせる。[標準モジュール](cpu-particles.md#standard-modules) を参照。 |
| Angle, Angular Velocity | ✓ あり | ロールは **回転の速さ**（Rotation Rate）（毎秒の度、± 乱数）か **寿命で回転**（Rotation over Life）標準モジュール。メッシュは **Orientation**（クォータニオン）を書く。 |
| Orbit Velocity, Radial / Tangential Accel | ↔ 別のやり方 | **渦フォース (Vortex Force)**（軸の周り）か **放射初速 (Radial Velocity)**（外向き）。 |
| Linear Accel | ✓ あり | 好きな加速度を **移動積分** の Acceleration に足す。 |
| Gravity | ✓ あり | 標準モジュール **重力 (Gravity Force)** を **移動積分** へ。 |
| Damping | ✓ あり | 標準モジュール **ドラッグ (Drag)**。 |
| Velocity Limit | ✓ あり | **速度の制限**（Limit Velocity）標準モジュール（Max Speed、Dampen）。 |
| Scale, Scale Curve, Scale over Velocity | ✓ あり | **寿命でサイズ**（Size over Life）標準モジュール（Start / End Scale と Scale Curve）。速さでは **速さでサイズ**（Size by Speed）。 |
| Color, Color Ramp, Initial Ramp | ✓ あり | Update の **寿命で色**（Color over Life）（Start → End Color、Fade In / Out、Alpha Curve）または **寿命でアルファ**（Alpha over Life）標準モジュール。 |
| Hue Variation | ↔ 別のやり方 | 色相のばらつき：Spawn で **浮動小数点乱数** を色の **LerpVector4** へ。 |
| Animation (Anim Speed, Offset) | ✓ あり | スプライトのレンダラーに [Sprite Animation](sprite-animation.md)（自由なセル配置・フレームごとの時間・**フレームブレンド**）。 |
| Turbulence | ✓ あり | CPU パーティクル：標準モジュール **ノイズフォース (Noise Force)**（流れるカールノイズ）、または Update の **カールノイズ**・**タービュランス**・**FBM**・**グラディエント ノイズ** ノード。GPU パーティクル：プログラムの `curlnoise`・`turbulence`・`fbm`（同じ値）。 |
| Collision + GPUParticlesCollision nodes | ✓ あり | CPU の Update で **平面に衝突**・**球に衝突**・**箱に衝突**（Field なし）、GPU の Update で **Collide Shape**。跳ね返り、摩擦、球や箱の中に閉じ込める、当たったら消す・数える・そこから生むための **Hit** の出力（Emit Event → [Event Points](point-sets.md#event-points)）。[衝突](cpu-particles.md#平面球箱との衝突) を参照。レベルそのものとの衝突は、CPU の Update で **シーンの深度に衝突**（Field なし。画面に映っている物だけで、深度は 1〜2 フレーム前のもの。[カメラに映る物との衝突](cpu-particles.md#collide-with-the-scene-depth) を参照）。GPU パーティクルは Scene Depth の Field に **Collide**。 |
| GPUParticlesAttractor (sphere, box) | ✓ あり | CPU：**点への引力**（Point Attraction Force）標準モジュール（Strength、Radius で減衰）。GPU：同じモジュールを [Update カーネルに](gpu-particles.md#gpu-standard-modules)置く、または **Spring / Arrive**（[Goal](particle-goals.md)）。 |
| GPUParticlesAttractor (vector field) | ✗ なし | Effect Graph だけではできない。Flow Map などの [World Field](fields.md) でパーティクルを動かす（「その先」参照）。 |
| Custom process shader / custom data | ✓ あり | **パーティクルカスタム属性** / **パーティクルカスタム属性を設定**（CPU でも GPU でも名前で選ぶ）。Render Graph では **描画パーティクルのカスタム属性** で読む。 |

### 描画

デカール、ソフトパーティクル、ディストーション、流体、GPU パーティクルは、プロジェクトのレンダラーによっても変わります。[レンダラーごとに描けるもの](engine-differences.md#renderers)を参照してください。

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Draw Pass meshes (quad, mesh) | ✓ あり | **CPU / GPU Model Renderer** のカード（Engine Model か Procedural Model）。 |
| Particle billboard mode | ✓ あり | **CPU / GPU Sprite Renderer** のカードと、その [Render Graph](render-graph.md)。 |
| Align Y to Velocity | ✓ あり | Render Graph の向きのプリセット：**Camera Billboard（カメラを向く）**・**Particle Facing（速度の向き）**・**Target LookAt（対象を向く）**。固定の軸は **Facing** ノード。 |
| Trails (ribbon / tube) | ✓ あり | パーティクルのトレイルに沿う **CPU/GPU Ribbon Renderer**、またはリボン点履歴を描く **Direct Ribbon Renderer**。軌跡の長さを一定に保つ（**長さ（距離）** / **最大の長さ**）、テクスチャをワールドに固定する（UV モード **タイル (ワールド)**）、長さに沿って細く・薄くする（Render Graph の **Normalized Age**）ことができる。[リボンレンダラー](ribbon-renderer.md) を参照。リボンそのものの筒の形はまだない。決まった曲線に沿う筒は、[Sweep](procedural-resources.md#sweep-along-a-spline) から始まる **Procedural Model**（Procedural Model）で作る（#192）。 |
| Draw Order (View Depth, Lifetime) | ✓ あり | CPU・GPU の Sprite / Model Renderer の **パーティクルの並べ替え**：奥行き・距離・古い順・新しい順（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。正確か、速い近似の[並べ替えの方法](cpu-particles.md#sort-method)を選べる。レンダラー・エフェクトどうしの順番は [Draw Order](draw-order.md)。 |
| Proximity Fade / Distance Fade | ✓ あり | [Procedural Material](procedural-resources.md#soft-particles) の **深度フェード**（ソフトパーティクル）と **カメラフェード** をアルファに掛ける。Engine Material でもできる。Material をつながないスプライトのレンダラーでは、**ソフト距離** と **カメラフェード** の設定で同じことができる。 |
| Decal node | ✓ あり | Direct Draw の **Direct Decal Renderer**。パーティクルごとに 1 枚なら **CPU Decal Renderer**。[デカールのレンダラー](decal-renderer.md)を参照。 |
| Lights in particles | ✓ あり | パーティクルのほかの描画カードと並べる **CPU Light Renderer**、または Direct Draw の **Direct Light Renderer**。影は出ない。[Light のレンダラー](light-renderer.md)を参照。 |
| Materials | ✓ あり | レンダラーの Material ピンに **エンジンマテリアル (Engine Material)** か **Procedural Material**。色はインスタンスごとのデータとして届く。 |
| Screen-reading (distortion) shaders | ✓ あり | **Target** カードで **Distortion** などの Render Texture のスロットに描く（[Render Target](render-targets.md)）。 |

## まだないもの

Effect Graph だけではまだ作れないものと、その課題です。近いものを作る方法は表の右の列にあります。

* ベクトル場によるアトラクター：Effect Graph だけではできない。Flow Map などの [World Field](fields.md) でパーティクルを動かす（「その先」参照）。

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
| `SparkPortal.lfxproj` | ポータル：曲がりながら燃える火花の輪と、その向こうに見える別の場所。これだけは例外で、火花のほとんどは GPU パーティクルで、輪の形を Attribute Graph から読みます。 |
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
* [CPU Particle](cpu-particles.md)・[GPU Particle](gpu-particles.md)：ステージ・標準モジュール・上限。
* [Render Graph](render-graph.md)：向き・色・サイズを描く直前に決めます。
