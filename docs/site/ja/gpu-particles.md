---
title: Particles on the GPU
---

[トップ](index.md) · [Particles](cpu-particles.md) · [画面リファレンス](editor-reference.md) · [標準ノード図鑑](node-reference.md)

# Particles on the GPU

> **対象：** エフェクトアーティスト・デザイナー向け — CPU と同じ **Particle** カード・同じグラフのまま、大量のパーティクルを GPU で動かします。

LIBERA FX のパーティクルカードは **Particle** の 1 種類です。インスペクター先頭の **動かす場所**（Runs on）で、**CPU**（既定）か **GPU** を選びます。GPU でも、Flow（**Emission → 生成 → 更新 → Connect → 描画**）、**パーティクルステージ入力 / Output** と **Emitter 入力** ノード、**標準モジュール**、**Graph Group**、**変数（Variable）**、**カスタム属性** など、編集のしかたは CPU と同じです。両方で共通の仕組みは [Particle](cpu-particles.md) を参照してください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## いつ GPU を選び、どう切り替えるか

**GPU** は、砂嵐・雪・霧・Fluid に乗る火花・無数の火の粉のように、大量の粒で空間を埋めるときに選びます。1 粒ごとの CPU の Signal 制御、近くの粒を探す処理（**近傍のパーティクル** / **ID 指定でパーティクルを読み取る**）、エフェクトグラフへ値を返す処理が要るときは **CPU** を使います。

**Particle** カードの追加と切り替えは次のとおりです。

- **最初から GPU で作る：** キャンバスの追加メニューにある **CPU Particle を追加** と **GPU Particle を追加** は、どちらも同じ **Particle** カードを置きます。**GPU Particle を追加** のほうは **動かす場所** が **GPU** で始まります。
- **既存のカードを切り替える：** **Particle** カードを選び、インスペクターの **動かす場所** を **CPU** と **GPU** の間で切り替えます。GPU で動かないものは灰色になり、理由が出ます。切り替えても変わるのはこの設定だけで、グラフ・線・カスタム属性・変数・レンダラーはすべてそのまま残ります。戻せば元のファイルと同じ状態になり、切り替えは Undo 1 回で戻せます。

エフェクトごとに独自のシェーダーを書く必要はありません。格子状の煙・炎・水には [Fluid](fluid.md) を使います。用語の意味は [GPU の用語集](glossary.md#gpu) にあります。

## GPU で動かないものと、エディターの表示

**動かす場所** を **GPU** にした **Particle** カードの中では、エディターが次のように案内します。

- ノード一覧、`Space` 検索、右クリックメニュー、ワイヤーを空白へドロップしたときの候補には、GPU で動くノードだけが出ます。
- 切り替えや貼り付けでグラフに残った「GPU で動かないノードやピン」はそのまま残り、**グレー表示** と理由の文が付きます。カードには動かない数が表示され、問題（診断）の一覧にも項目が並び、クリックすると該当箇所へ移動します。
- Spawn や Update の **Signal と Signal ピン** は GPU では動きません。警告として表示され、その Signal の鎖だけが省かれて残りは再生されます。値を書くノード（**パーティクルカスタム属性を設定**・**パーティクルステージ出力**・**Spring**・**衝突** など）は、GPU では Signal 線の代わりに **Condition**（Bool）入力で毎ステップ実行されます。
- **エフェクトグラフへの出力（Particle Output）** は GPU では動かず、コンパイルエラーになります。
- **CPU 専用のステージノード**（**近傍のパーティクル**・**ID 指定でパーティクルを読み取る**・**Loop Clock**・**Signal Capture**・**Previous Value**・**Follow Curve**・**Current Phase**・**Enum Branch Time**・**Debug Model**・**Debug Text**）は GPU では動きません。**Point Set** や **World Field** を読むノードは、再生中に線で切り替えるのではなくノード上の名前で指定します。
- **整数（`Int` ノード）** は GPU では `16,777,216` まで正確で、それより大きい数は丸められます（CPU では `2,147,483,647` まで）。ノイズの **Seed** と **Octaves** には粒ごとの計算値ではなく固定の数を指定します。
- **GPU の Render Graph** にはノイズ（**Curl Noise**・**Fbm**・**Gradient Noise**・**Turbulence**）と乱数ノードがありません。時間は **Time** のみ（**Delta Time**・**Effect Age**・**Instance Age**・**Instance Normalized Age** はなし）で、`Render Particle → ID` もありません。

CPU 側でのステージの実行方法は [Particle](cpu-particles.md#speed) を参照してください。

## エフェクトグラフからの入力と経過時間

エフェクトグラフの値は、`Particle Input` ピン（`Scalar`・`Bool`・`Vector 3`・`Vector 4`）を通して CPU と同じように GPU の **Particle** カードへ入ります。1 枚のカードにつき、Spawn と Update を合わせて最大 **22 個の数値** を渡せます。成分が多い型から詰められ、両方のステージにつないだピンは 1 回分だけ数えます。線をつないでいないピンは定数になり、この枠を使いません。22 個を超えると診断がそのカードを示します。

**Effect Age**・**Instance Age**・**Instance Normalized Age**・**Phase Time** も、Spawn と Update の中に直接置けます。

**Owner Discontinuity**・**Finish State**・**Quality Tier**・**Scalability** も、CPU と同じく Spawn・Update・Render Graph で使えます（[品質とプラットフォームの上限](scalability.md#in-gpu-particles)）。

## 大量のパーティクルと容量

**Particle** カードの **パーティクル上限**（既定は `1,024`）と、**Emission** グラフの放出数の設定は CPU と同じです（[Emission](cpu-particles.md#emission-host-graph)）。上限は生きた GPU パーティクルを保持する枠であり、1 秒に出す数ではありません。枠がいっぱいのときは CPU でも GPU でも新しい発生を落とすため、**動かす場所** を切り替えても同じ挙動になります。

| `Assets/Samples` のサンプル | 内容 |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | **Curl Noise** と **Turbulence** で動く青いパーティクル雲（上限 `4,096`、毎秒 `320`）。まずはこちら。 |
| `GpuFluidVelocity.lfxproj` | **Fluid 2D** の煙の速度と密度に乗って動くパーティクル。 |
| `GpuCurl100k.lfxproj` | 大量のカールノイズの例（上限 `100,000`、毎秒 `12,500`）。対象 GPU の負荷を確認しながら試してください。 |
| `GpuCollideDebris.lfxproj` | **Collide Shape** で地面と箱に跳ね返る火の粉。強い **Hit** で **イベントを発行** を出し、CPU の閃光が光ります（[イベント](#gpu-events)）。 |
| `GpuFireworks.lfxproj` | 柳の花火。GPU のロケットが消えると、CPU を通さずその場に `96` 個の GPU の星を出します（[イベント](#gpu-events)）。 |

<span id="gpu-fluid-velocity"></span>

### Fluid の速度と World Field

`GpuFluidVelocity.lfxproj` では、`Particles following fluid` カードの Update 内の **World Field** ノードが、同じスコープの [Local Field](local-field.md#read-a-field-from-gpu-particles) グラフにある `Fluid 2D smoke` の **velocity** と **density** を名前で読み取ります。Flow の先頭にも **Local Field** カードがあり、読めるローカルの Field が並びます。流体の領域外では 0 になり、Fluid は同じフレームでパーティクルより先に計算されます。[別の GPU パーティクルを動かす](fluid.md#drive-another-gpu-particle-system) も参照してください。

**World Field** ノードは CPU と GPU のどちらでも **Position** ピンを持ち、粒の現在位置以外の場所でも Field を読めます。カード側の **World Field に書き込む** をオンにすると、ほかのエフェクトの World Field グラフがこの GPU パーティクルを集められます。

## 衝突

<a id="bounce-off-planes-spheres-and-boxes"></a>
### Collide Shape と形状の衝突ノード {#bounce-off-planes-spheres-and-boxes-inner}

Spawn や Update で **平面に衝突**・**球に衝突**・**箱に衝突**、または **Collide Shape** を使います。

- **Collide Shape** はインスペクターで **形状**（平面・球・箱・球の中・箱の中）と **出力**（position・velocity・hit）を選び、CPU の **平面に衝突**・**球に衝突**・**箱に衝突** と同じ結果になります（[平面・球・箱で跳ね返す](cpu-particles.md#collide-with-planes-spheres-and-boxes)）。`GpuCollideDebris.lfxproj` で動作を見られます。
- **サイズから半径** をオンにして **サイズの倍率** を設定すると、半径がパーティクルの `Size` の小さいほうの辺の半分に合わせて自動で決まります（[サイズから半径を決める](cpu-particles.md#radius-from-the-size)）。

### Field に衝突（SDF Field と Scene Depth）

**Field に衝突**（Collide Field）は CPU でも GPU でも使え、名前で選んだ **Field** の面でパーティクルを跳ね返します。

- 画面外の形やメッシュにも当たる **SDF Field**、またはカメラに映っている物に当たる **Scene Depth** フィールドを選びます（[シーンに当てて跳ね返らせる](fields.md#collide-with-the-scene-scene-depth)）。
- 移動後の **位置**、**速度**、**半径（m）**（または **サイズから半径** と **サイズの倍率**）、**Bounce**（`0〜1`）、**Friction**（`0〜1`）をつなぎ、跳ね返ったあとの **位置**・**速度**・**Hit**（当たったステップで `1`、ほかは `0`）を受け取ります。

## イベント：死亡とイベントを発行 {#gpu-events}

GPU で動かす **Particle** カードも [イベントの点](point-sets.md#gpu-event-points) の元になれます。パーティクルの死亡は **Events** Point Set が読むときに自動で記録され、ほかのタイミングで出すには Spawn や Update に **イベントを発行**（Emit Event）を置きます（入力が `0.5` より大きいとき、そのステップ開始時の状態で記録）。GPU の読み手には 1 フレーム後、CPU の読み手には 2〜3 フレーム後に届きます。

- **当たりから生む：** **Hit** を **イベントを発行** につなぎ、当たった所で消すには **Lifetime** に `1 − Hit` を掛けます（`GpuCollideDebris.lfxproj` では火の粉を残したまま CPU の閃光を出しています）。
- **GPU のイベントから GPU で生む：** 2 つ目の GPU **Particle** カードの **Emission** で、イベントの Point Set の **Point Set Count**（**これまでのイベント数**）× *K* を **Spawn requests** に足し、**Spawn** では **Point Set Sample**（`Index = Floor(生成インデックス ÷ K)`）で各イベントから子を出します。すべて GPU で完結し、イベントの 1 フレーム後に生まれます（`GpuFireworks.lfxproj`）。*K* は `1`〜`1,024`、**パーティクル上限** を超えた分は捨てられ、GPU の Constraint とは併用できません。

## Point Set と放出形状 {#choose-the-initial-spawn-shape}

GPU で動かす **Particle** カードでも、**形状から放出**（**新規: 球**・**新規: 箱**・**新規: 円**、または **Attribute Graph** の形状）と Point Set ノード（**Point Set Sample**・**Read Point Attributes**・**Point Set Info**）が CPU と同じように使えます（[Procedural Mesh の上に生成する](cpu-particles.md#emit-from-a-procedural-mesh-point-sets)）。ただし Point Set は再生中に線で切り替えるのではなくノード上の名前で指定し、存在しない名前があるとコンパイル時にその名前でエラーになります。[形状から放出](point-sets.md#emit-from-shape) も参照してください。

## Constraint {#gpu-constraints}

**Connect**（**+ 追加 ▸ Topology** と **+ 追加 ▸ Constraint**、`InvMass`、任意の `RestScale`・`Tension`、**Constraint Solver** + **Constraint Shape**）でロープ・鎖・布を作る流れは CPU と同じです。[Constraint](constraint.md) と [Constraint Solver](constraints.md) を参照してください。

**動かす場所** が **GPU** のときの上限は次のとおりです。

- Particle カード 1 つにつき **Constraint は最大 6 つ**、1 粒あたりのつながりは Constraint ごとに **8 本まで**（相手 ID が小さい順に残ります）。
- 1 粒あたり最大 **512 バイト**。Constraint 1 つが `64` バイトを使い、残りをカスタム属性が使います。
- 1 システムで使う **Topology は合計 8 つまで**（Ribbon レンダラー・Topology Points・Constraint が使うつながり用 Topology の合計。**Merge** の各枝は 1 つと数え、さらに別の Constraint が使うならその分も数えます）。
- 1 ステップあたりの計算量は `パーティクル数 × 8 本 × 反復回数 × サブステップ` です。GPU イベントからの生成とは併用できません。

## レンダラーとマテリアル {#gpu-renderers-and-materials}

**Particle** カードで使うレンダラーのカードは CPU と GPU で共通です。**Sprite Renderer**、**Model Renderer**、**Metaball Renderer**、**Ribbon Renderer**、**Decal Renderer**、**Light Renderer** が **Target** カード（**ターゲット: フレームバッファー** や Render Texture スロット）の下に入ります（[Render Target](render-targets.md)）。GPU カードにはレンダラーを **0 個**（イベントや World Field に書き出すだけのシステムなど）、**1 個、または複数** 置けます。

マテリアルとモデルはカード外側の `*カード名: Material*` ピン（**Engine Material** / **Procedural Material**）と `*カード名: Model*` ピン（**Engine Model** / **Procedural Model**）につなぎます。テクスチャはカードではなくマテリアル側に入れます。

| レンダラーカード | Material 未接続 | Engine Material | Procedural Material |
| --- | --- | --- | --- |
| **Sprite Renderer** | パーティクル色の無地の四角（アルファ合成） | 各四角形を描画（フリップブックと Render Graph の色を読める。[エンジンのマテリアル](engine-integration.md#engine-materials)） | 各四角形を描画 |
| **Model Renderer** | モデル自身のマテリアル（Engine Model）または白（Procedural Model） | Engine Model のマテリアルを置換、または Procedural Model を描画（スロット 0） | Procedural Model、または Engine Model の全スロットを描画 |
| **Metaball Renderer** | 組み込みのライティング付き頂点カラーの面 | そのマテリアルで面を描画（Godot では `libera_metaball.gdshaderinc` 経由） | そのマテリアルで面を描画 |
| **Decal Renderer** | パーティクル色のデカール箱 | エンジン用デカールマテリアルを投影（[デカールのレンダラー](decal-renderer.md)） | 使えません |
| **Ribbon Renderer** | 組み込みの白い帯 × 点の色 × Tint | カメラ向きの帯として 1 つのマテリアルで描画（[リボンレンダラー](ribbon-renderer.md#ribbons-of-gpu-particles)） | 帯にテクスチャを貼り合成方式を決定 |
| **Light Renderer** | マテリアル不要 | — | — |

- **GPU リボンの上限：** パーティクル上限 `1〜65,536`。**Trail** は `上限 × トレイル点数 ≤ 2,097,152`、**Spatial**・**Shortest Path**・**Neighbor Propagation**・**Custom Topology** は上限 `8,192` までです。
- **並べ替えと割り当て：** **パーティクルの並べ替え**（[煙を奥から順に描く](cpu-particles.md#sort-particles)）、**パーティクルの値 → マテリアル**（Metaball を除く）、**ウィンドウ → スプライトアニメーション**（**選択ノードに適用**・**フレームブレンド**）も CPU と同じように使えます。

## 標準モジュール・Graph Group・独自ノード

<a id="gpu-standard-modules"></a>
### 標準モジュール {#gpu-standard-modules-heading}

[標準モジュール](cpu-particles.md#standard-modules) は CPU でも GPU でも Spawn と Update の中にそのまま置けます（`GpuStandardModules` が同じモジュールを CPU と GPU で並べて動かしています）。**距離で発生**（Spawn per Unit Distance）は **Emission** に、**カメラ方向へずらす**（Camera Offset）はレンダラーの **Render Graph** に置きます。

<a id="gpu-graph-groups"></a>
### Graph Group {#gpu-graph-groups-heading}

**Graph Group** も CPU と同じく Spawn と Update で使えます（[Graph Group と Spawnable Group](groups.md)）。ライブラリの共有 Group には中のノードから自動判定された表示（**Runs on: CPU and GPU / CPU only / GPU only**）と制限しているノード名が出ます。GPU の Particle カードでは CPU 専用 Group は追加検索に出ません。

<a id="own-gpu-nodes"></a>
### 自分のノード（ノードパック） {#own-gpu-nodes-heading}

プロジェクトのノードパックのノードは、標準ノードと同じように Spawn と Update に置け、CPU でも（GPU 側の実装があれば）GPU でも動きます。[自分のノードを作る](node-packs.md)を参照してください。

* <a id="own-code-nodes"></a>[C# のコードで作るノード](node-packs.md#own-code-nodes)
* <a id="own-nodes-cpu"></a>[同じノードを CPU パーティクルで使う](node-packs.md#own-nodes-cpu)
* <a id="own-shader-nodes"></a>[シェーダー関数を使うノード](node-packs.md#own-shader-nodes)（Godot と Unity）

## 乱数と行列 {#random}

- **乱数：** CPU と GPU は同じ乱数列を引きます。パーティクルの **シード** はカードの **シード**（`0〜16,777,215`、既定 `1`）・生まれた順番・エフェクトのインスタンスシードと、各 Random ノードの **ノードシード**（`0〜65,535`）から決まります。放出形状・Point Set サンプリング・レンダラー側のシードも同じ規則なので、**動かす場所** を切り替えても乱数の見た目が保たれます（[同じ見た目をくり返す、毎回変える](time-and-determinism.md#seeds)）。GPU は 32 ビット浮動小数、CPU は一部 64 ビットで計算するため、何ステップも後のカオス的な動きではわずかにずれることがあります。
- **行列：** **動いた道に沿って発生させる**（[動く Emitter の道に沿った発生](cpu-particles.md#births-along-the-way)）、**Emitter 入力**（**Emitter 行列**・**差分行列**）、**Owner Discontinuity**、**Transform を分解**、**座標を変換**、**方向を変換** は CPU と GPU で同じように動きます。

## 以前の `GPU Particle` ファイルの扱い

以前のバージョンで作られた、専用の **GPU Particle** カードとカーネルグラフを持つファイルは、開いたときに自動で変換されます。カーネルは、**動かす場所** が **GPU** の **Particle** カードの通常の **Spawn** / **Update** グラフと標準ノードになります。すでに出力済みの `.lfxp` パッケージは変わりません。

自動変換できない箇所があった場合は、その部分だけが理由を示す **封印されたカード** として残ります。ファイル自体はそのまま開けるので、中身を確認し、ノードを置き換える（**Replace Node**）か削除してから出力してください。

## MCP

- **`gpu_create_particle`** は、**動かす場所** を **GPU**（`runsOn = 1`）にした **Particle** カードを作ります。
- その中の Spawn・Update・Emission・Connect・レンダラーの編集や、`runsOn` の切り替え（CPU `0` / GPU `1`）には、通常の **`libera_graph_*`** ツール（`libera_graph_enter`、`libera_graph_set_parameter` など）を使います。
- **`gpu_read_program`**・**`gpu_compile`**・**`gpu_export_source`**・**`gpu_export_bundle`** は、GPU 用に変換されたプログラムの内容確認とエクスポート用です（読み取り・出力専用）。
- **`gpu_apply_plan`** と **`gpu_open_workspace`** は **Fluid 2D** と **Fluid 3D** 用です。

各ツールの詳細は [MCP ガイド](mcp-guide.md) を参照してください。

## コンパイル・出力・エンジン上での確認

CPU のときと同じくコンパイルして `.lfxp` パッケージに出力し、同じリリースのエンジン SDK を使ってエンジン上で再生を確認します（[接続からゲームでの再生まで](production-workflow.md)）。

## 次に進む

- [Particle（ステージ・Emission・モジュール・衝突・上限）](cpu-particles.md)
- [エンジンに接続してエフェクトを再生する](production-workflow.md)
- [表示されない・思った動きにならないときの確認](troubleshooting.md)
- [標準ノードの働きを調べる](node-reference.md)
