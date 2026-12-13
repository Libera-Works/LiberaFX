---
title: Niagara から移る
---

[トップ](index.md) · [CPU パーティクル](cpu-particles.md) · [Render Graph](render-graph.md)

# Niagara から移る

> **対象：** Unreal Engine の Niagara を使ってきたエフェクトアーティスト・デザイナー向け — 知っている機能が LIBERA FX のどこにあるかを、Effect Graph だけ（CPU / GPU パーティクル・Direct Draw・マテリアル・カーブ・Render Graph・Scalability）で引けます。

表の印：**✓ あり**（同じ考え方の機能がある）、**↔ 別のやり方**（ノードを組み合わせて作る、または考え方が違う）、**✗ なし**（Effect Graph だけではまだできない。番号は対応する課題）。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 用語の対応

| あなたの知っているもの | LIBERA FX |
|---|---|
| Niagara System | エフェクト（`.lfxproj`）。ルートの Effect Graph |
| Emitter | Effect Graph の **CPU Particle** / **GPU Particle** ノード |
| Emitter Spawn / Emitter Update | パーティクルの **Emission** グラフ |
| Particle Spawn | **Spawn** ステージ |
| Particle Update | **Update** ステージ |
| Render（レンダラー） | レンダラーのカード（それぞれ **Render Graph** つき） |
| Module / Scratch Pad | ノード・標準モジュール・Graph Group |
| User Parameters | ゲーム I/O の入力・Spawn Input・Owner Matrix |
| Niagara Component | エンジン側の Spawnable コンポーネント（SDK） |

1 つの層（炎の 1 層など）は、Spawn で初期値を 1 回だけ決め、Update で毎ステップ動かし、レンダラーのカードで描きます。モジュールの多くは、数個のノードの組み合わせとして Spawn や Update に置きます。よく使う組み合わせは Graph Group にして再利用できます。

## 機能の対応表

### 放出と初期値

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Spawn Rate | ✓ あり | パーティクルの [Emission](cpu-particles.md#emission-host-graph) グラフの **連続放出 Emitter**。 |
| Spawn Burst Instantaneous | ✓ あり | Emission グラフの **Initial Burst**（開始時に 1 回）か、Signal を入れる **Burst**。 |
| Spawn Per Unit | ↔ 別のやり方 | Emission グラフで **Emitter Context**（今と前の変換）から計算して作る。1 つのモジュールはまだない（#170）。 |
| Shape Location (box, sphere, torus, cone) | ✓ あり | Spawn の **Emitter Box / Sphere / Circle** と、標準モジュール **Sphere / Box / Torus / Cone Location**。 |
| Shape Location (cylinder) | ↔ 別のやり方 | **Emitter Circle** とランダムな高さ（**浮動小数点乱数**）。 |
| Static / Skeletal Mesh Location | ✓ あり | [Point Set](point-sets.md)：Procedural Model・Engine Mesh・Skeletal Mesh の上で **Point Set Sample**（ボーンのグループ・セクション・重み）。 |
| Initialize Particle (lifetime, size, colour…) | ↔ 別のやり方 | **Spawn** ステージのノード：**浮動小数点乱数 / 3D ベクトル乱数**（パーティクルの Seed）を **パーティクルステージ出力**（Life・Size・Color・Rotation）へ。1 つのモジュールはまだない（#170）。 |
| Add Velocity / Add Velocity in Cone | ↔ 別のやり方 | **3D ベクトル乱数** と基本の向きを **方向を変換**（Emitter Input の行列）で Velocity へ。外向きの速さは **放射初速 (Radial Velocity)**。コーン状の広がりはノードで作る（#170）。 |
| Inherit Velocity | ↔ 別のやり方 | **Emitter Input → Delta Matrix**、または標準モジュール **Emitter 追従 (Follow Emitter)**。 |
| Local Space | ↔ 別のやり方 | パーティクルはエフェクトの空間で動く。**Emitter Matrix** に変換をつなぎ、Update に **Emitter 追従 (Follow Emitter)** を足すとエミッターと一緒に動く。 |
| Warmup Time | ✓ あり | CPU Particle の **ウォームアップ時間 (秒)**、ルートの **Effect Warmup**。 |
| Max particles (fixed allocation) | ✓ あり | パーティクルの **Capacity**（固定。超えるとエラーで止まる）。 |
| Deterministic random seed | ✓ あり | パーティクルの **Seed**。同じグラフと Seed なら同じ結果（[時間と決定性](time-and-determinism.md)）。 |

### 毎フレームの動き

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Solve Forces and Velocity | ✓ あり | Update の **移動積分**（位置・速度・加速度・ステップ）。 |
| Gravity Force | ✓ あり | 標準モジュール **重力 (Gravity Force)** を **移動積分** へ。 |
| Drag | ✓ あり | 標準モジュール **ドラッグ (Drag)**。 |
| Vortex Velocity / Force | ✓ あり | 標準モジュール **渦フォース (Vortex Force)**。 |
| Acceleration Force / Linear Force | ✓ あり | 好きな加速度を **移動積分** の Acceleration に足す。 |
| Point Attraction Force | ↔ 別のやり方 | GPU：**Spring / Arrive**（[Goal](particle-goals.md)）。CPU：向き × 強さを加速度に作る。モジュールはまだない（#170）。 |
| Curl Noise Force | ✓ あり | CPU パーティクル：標準モジュール **ノイズフォース (Noise Force)**（流れるカール ノイズ）、または Update の **カール ノイズ**・**タービュランス**・**FBM**・**グラディエント ノイズ** ノード。GPU パーティクル：プログラムの `curlnoise`・`turbulence`・`fbm`（同じ値）。 |
| Scale Color / Color from curve | ↔ 別のやり方 | Update で **年齢の正規化 (Normalize Age)**（または Age ÷ Life と **Saturate**）を **線形補間** / **LerpVector4** や **Fカーブ（スカラー）** へ。グラデーションのモジュールはまだない（#170）。 |
| Scale Sprite Size / Scale Mesh Size | ↔ 別のやり方 | Update で **年齢の正規化 (Normalize Age)**（または Age ÷ Life と **Saturate**）を **線形補間** / **LerpVector4** や **Fカーブ（スカラー）** へ。グラデーションのモジュールはまだない（#170）。 |
| Sprite Rotation Rate / Mesh Rotation | ↔ 別のやり方 | Update で **Rotation**（ロール、ラジアン）か **Orientation**（クォータニオン）を書く。クォータニオンの補助ノードは #156。 |
| Limit velocity | ↔ 別のやり方 | **LengthVector3**・**最小値**・**NormalizeVector3** で作る。モジュールはまだない（#170）。 |
| Kill Particles in Volume | ↔ 別のやり方 | Update で **数値比較**（または **ステップ**）と **線形補間** を使い Life を今の Age（または 0）にする。消す範囲のモジュールはまだない（#170）。 |
| Collision | ✓ あり | CPU の Update で **平面に衝突**・**球に衝突**・**箱に衝突**（Field なし）、GPU の Update で **Collide Shape**。跳ね返り、摩擦、球や箱の中に閉じ込める、当たったら消す・数える・そこから生むための **Hit** の出力（Emit Event → [Event Points](point-sets.md#event-points)）。[衝突](cpu-particles.md#平面球箱との衝突) を参照。 |
| Sub UV Animation | ✓ あり | スプライトのレンダラーに [Sprite Animation](sprite-animation.md)（自由なセル配置・フレームごとの時間・**フレームブレンド**）。 |
| Dynamic Material Parameters / custom attributes | ✓ あり | **パーティクルカスタム属性** / **パーティクルカスタム属性を設定**（CPU は 64 スロット、GPU は名前つき）。Render Graph では **描画パーティクルのカスタム属性** で読む。 |
| Simulation stages, Grid 2D / 3D | ✗ なし | Effect Graph だけではできない。グリッドのシミュレーションは [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md) と World Field（「その先」参照）。 |
| Neighbor Grid 3D | ✗ なし | Effect Graph だけではできない。近くのパーティクルを調べるのは Topology と World Field（「その先」参照）。 |
| GPU simulation, custom HLSL | ✓ あり | **GPU Particle** ノード。カーネルを編集するか [.lsl シェーダー](shader-language.md) を書く。 |

### 描画

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Sprite Renderer | ✓ あり | **CPU / GPU Sprite Renderer** のカードと、その [Render Graph](render-graph.md)。 |
| Facing and alignment modes | ✓ あり | Render Graph の向きのプリセット：**Camera Billboard（カメラを向く）**・**Particle Facing（速度の向き）**・**Target LookAt（対象を向く）**。固定の軸は **Facing** ノード。 |
| Mesh Renderer | ✓ あり | **CPU / GPU Model Renderer** のカード（Engine Model か Procedural Model）。 |
| Ribbon Renderer | ✓ あり | パーティクルのトレイルに沿う **CPU/GPU Ribbon Renderer**、またはリボン点履歴を描く **Direct Ribbon Renderer**。軌跡の長さを一定に保つ（**長さ（距離）** / **最大の長さ**）、テクスチャをワールドに固定する（UV モード **タイル (ワールド)**）、長さに沿って細く・薄くする（Render Graph の **Normalized Age**）ことができる。[リボンレンダラー](ribbon-renderer.md) を参照。 |
| Light Renderer | ✗ なし | ライトのレンダラーはまだない（#150）。 |
| Decal Renderer | ✗ なし | デカールのレンダラーはまだない（#171）。 |
| Component Renderer | ✗ なし | パーティクルごとのシーンオブジェクトはない。ゲームのコードは Game I/O のスクリプトアクションで呼ぶ。 |
| Sort mode (view depth, distance) | ✓ あり | CPU の Sprite / Model Renderer の **パーティクルの並べ替え**：奥行き・距離・古い順・新しい順（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。GPU のレンダラーはまだ。レンダラー・エフェクトどうしの順番は [描画順](draw-order.md)。 |
| Camera Offset | ↔ 別のやり方 | Render Graph で Position を **描画ビュー** の方へずらす。モジュールはまだない（#170）。 |
| Materials, dynamic parameters | ✓ あり | レンダラーの Material ピンに **エンジンマテリアル (Engine Material)** か **プロシージャルマテリアル**。色はインスタンスごとのデータとして届く。 |
| Distortion / custom render targets | ✓ あり | **Target** カードで **Distortion** などの Render Texture のスロットに描く（[レンダーターゲット](render-targets.md)）。 |
| Soft particles / depth fade (material) | ✗ なし | 組み込みのマテリアルにはソフトパーティクル・カメラのフェードはまだない（#169）。Engine Material ならできる。 |
| Fixed bounds | ✓ あり | [描画順](draw-order.md#bounds) のカードの Bounds。 |

### イベントと制御

| 機能 | 状態 | LIBERA FX では |
|---|---|---|
| Event handlers (death, collision, location) | ✗ なし | パーティクルごと：まだない（#152）。エフェクトの部品ごと：**Destroy (natural)** で [Spawnable Group](groups.md) を生み、入力を受け渡す。 |
| Emitter / System State (loop, inactive, complete) | ✓ あり | [Signal とライフサイクル](signals-and-lifecycle.md)：**開始時**・**遅延**・フェーズ（Start・Loop・End）・**アイドル時に自動終了**・**自然終了時**。 |
| User Parameters | ✓ あり | [ゲーム I/O](game-io.md) の入力、Spawnable Group の **Spawn Input**、エンジンが渡す **親の行列**。 |
| Export particle data / Data Channels | ↔ 別のやり方 | [ゲーム I/O](game-io.md) の出力とイベント。プログラマーは SDK で CPU パーティクルを読める。 |
| Effect Types and Scalability | ✓ あり | **スケーラビリティ** ノードとプラットフォームのプロファイル（[品質とプラットフォームの上限](scalability.md)）。 |
| Fixed tick delta | ✓ あり | エフェクトのルートの **固定ステップ**：30・60・120 Hz、既定はオフ（[固定ステップ](time-and-determinism.md#fixed-step)）。CPU のシミュレーションが対象で、GPU パーティクルと流体はフレームごとに進み、描画は最後のステップを表示する（補間なし）。 |

## まだないもの

Effect Graph だけではまだ作れないものと、その課題です。近いものを作る方法は表の右の列にあります。

* CPU パーティクルはまだシーンの深度と衝突できない（#167）。平面・球・箱は Field なしで、シーンの深度は GPU パーティクルの Scene Depth の Field で。
* パーティクルごとのシーンオブジェクトはない。ゲームのコードは Game I/O のスクリプトアクションで呼ぶ。
* デカールのレンダラーはまだない（#171）。
* 固定ステップは、まだ GPU パーティクルと流体には効かず、ステップの間の描画の補間もない（#147）。
* Effect Graph だけではできない。グリッドのシミュレーションは [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md) と World Field（「その先」参照）。
* ライトのレンダラーはまだない（#150）。
* Effect Graph だけではできない。近くのパーティクルを調べるのは Topology と World Field（「その先」参照）。
* 組み込みのマテリアルにはソフトパーティクル・カメラのフェードはまだない（#169）。Engine Material ならできる。
* GPU の Sprite / Model レンダラーは、まだ粒を並べ替えない（#168）。CPU のレンダラーは並べ替えられる（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。
* パーティクルごと：まだない（#152）。エフェクトの部品ごと：**Destroy (natural)** で [Spawnable Group](groups.md) を生み、入力を受け渡す。

## 参考エフェクトを開く

定番のエフェクトを Effect Graph だけで作ったサンプルが同梱されています。**File → Open** で `Assets/Samples` から開き、Spawn・Update・レンダラーのカードを見比べてください。どのサンプルも Field・Topology・Attribute のグラフを使っていません。

| サンプル | 内容 |
|---|---|
| `ReferenceFire.lfxproj` | 炎：炎・火の粉・上の煙（ループ）。 |
| `ReferenceSmoke.lfxproj` | 煙：上がりながら大きくなるアルファブレンドの煙。 |
| `ReferenceSparks.lfxproj` | 火花：重力で落ちる、速度の向きに伸びた筋。 |
| `ReferenceExplosion.lfxproj` | 爆発（1 回）：閃光・火球・破片の火花・煙・衝撃波のリング。 |
| `ReferenceHitImpact.lfxproj` | ヒット（1 回）：閃光・火花・リング。 |
| `ReferenceMuzzleFlash.lfxproj` | マズルフラッシュ（1 回）：コア・+Z へのコーン・煙。 |
| `ReferenceMagicCircle.lfxproj` | 魔法陣：回る 2 つの Direct Draw の円と、上がる光の粒。 |
| `ReferenceRainSnow.lfxproj` | 雨と雪：箱の中の雨の筋と、漂う雪。 |
| `ReferencePortal.lfxproj` | ポータル：立てて回るリングと渦、中心へ吸い込まれる粒。 |
| `ReferenceTrail.lfxproj` | 軌跡：光る頭が回りながら上下し、テクスチャがワールドに固定された 3 m の軌跡と、頭の光と火花を残す。 |

ほかの軌跡や帯は [リボンレンダラー](ribbon-renderer.md) を参照してください。

## その先：ほかのエンジンにないもの

* [World Field](fields.md)：エフェクトをまたいで力・風・密度を共有します。Scene Depth の Field で、GPU パーティクルがカメラに映る物と衝突します。
* [Topology](particle-topology.md)：パーティクルどうしのつながり（リボン・最短経路・伝わる波）。
* [Point Attributes](point-sets.md)：形の上の点に、名前つきの値を持たせて放出に使います。
* [Fluid 2D](fluid-2d.md) / [Fluid 3D](fluid-3d.md)：煙・炎・水のグリッドのシミュレーション。
* 1 つのエフェクトを Unreal・Unity・Godot で同じように再生します（違いは [エンジンごとの違い](engine-differences.md) にまとめています）。

## 次に読む

* [最初の噴水を作る](first-fountain.md)：Spawn・Update・レンダラーを 1 つずつ触ります。
* [CPU パーティクル](cpu-particles.md)・[GPU パーティクル](gpu-particles.md)：ステージ・標準モジュール・上限。
* [Render Graph](render-graph.md)：向き・色・サイズを描く直前に決めます。
