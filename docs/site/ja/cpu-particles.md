---
layout: bilingual
title: CPU パーティクルと Emitter
lang: ja
translation_url: /cpu-particles/
---

# CPU パーティクルと Emitter

**CPU Particle** では、通常のグラフノードでパーティクルの初期位置・動き・寿命・見た目を作れます。ノードをダブルクリックして Flow を開き、上から **Emission → 生成 → 更新 → Topology → 描画** の順にカードを進めます。

手順を追って作るなら、まず[最初の噴水を作る](first-fountain.md)から始めてください。このページでは各ステージと変更できる設定を説明します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## エディターの画面を順に見る

新しく置いた CPU Particle のエディター画面です。画像をクリックすると、ピンやインスペクターの項目を原寸で確認できます。

### 1. 親グラフ：パーティクルを置く

**CPU Particle** を選ぶと、インスペクターで **パーティクル上限**・**Seed**・キューの容量を設定できます。ピンには **Emitter Matrix**（Emitter の位置）と **Draw Matrix**（描く位置）をつなぎます。どちらもつながないとワールド原点です。エフェクトを再生するオブジェクトから出すには **Owner Matrix → Emitter Matrix** をつなぎます（[エフェクトをワールドに置く](authoring.md#world-placement)）。生まれる数は、ここではなく Emission ステージで決めます。

[![CPU Particle を置いた親グラフとインスペクター](../images/editor/cpu-particles-root-ja.png)](../images/editor/cpu-particles-root-ja.png)

### 2. CPU Particle の中：Flow

パーティクルをダブルクリックすると Flow が開きます。各カードから、そのステージのグラフや設定を開きます。順番は固定で、ステージの中は自由にノードをつなげます。**Flow のメモ** にはパーティクルについてのコメントを残せます。

[![Emission・生成・更新・Topology のカードが並ぶ CPU パーティクル Flow](../images/editor/cpu-particles-stages-ja.png)](../images/editor/cpu-particles-stages-ja.png)

### 3. 生成：生まれたときに一度だけ値を決める

生成ステージは、パーティクルが生まれたときに一度だけ実行されます。新しいパーティクルは Emitter の位置から `(0, 2.5, 0)` の速度で上へ進み、1.5 秒生き、大きさは 0.16 × 0.16 です。値を変えたり、形状やランダム値に置き換えたりして、**Particle Stage Output** につなぎます。

[![Particle Stage Output を選んだ生成グラフ](../images/editor/cpu-particles-spawn-ja.png)](../images/editor/cpu-particles-spawn-ja.png)

### 4. 更新：生きているパーティクルを動かす

更新ステージは、生きているすべてのパーティクルにシミュレーションの各ステップで実行されます。最初のグラフでは **移動積分** で重力（Y に `-9.81`）をかけています。**移動積分** の前に **Gravity Force**・**Drag**・**Vortex Force**・**Radial Velocity** を足すと、計算ノードを自分で組まずに動きを作れます。

[![移動積分とインスペクターが表示された更新グラフ](../images/editor/cpu-particles-update-ja.png)](../images/editor/cpu-particles-update-ja.png)

### 5. 描画：見た目を選ぶ

描画（Renderer）のカードは最後に並びます。カードを選ぶと、インスペクターでマテリアル・合成方式（通常合成／加算）・描画スケールを設定できます。**+ 描画 (Renderer) を追加** で増やせます。

| Renderer | 描くもの |
|---|---|
| **CPU Sprite Renderer** | パーティクルごとにカメラを向くスプライト。 |
| **CPU Ribbon Renderer** | パーティクルの ◆ トポロジーに沿ったリボン。[パーティクルをリボンで描く](#draw-particles-as-a-ribbon)を参照。 |

[![CPU Flow で Sprite の描画を選んだ画面](../images/editor/cpu-particles-draw-ja.png)](../images/editor/cpu-particles-draw-ja.png)

エンジンは 1 つの描画のパーティクルをまとめて描きます。パーティクルごとにシーンのオブジェクトは作りません。

<a id="emission-host-graph"></a>

## Emission：生まれる数を決める

**Emission** カードからは、CPU と GPU のパーティクルで共通のグラフを開きます。新しいパーティクルには次のノードが入っています。

- **連続放出 Emitter**：1 秒あたりの数。端数は持ち越されるので、毎秒 2.5 なら 2 秒ごとに 5 個です。
- **Initial Burst**：Emitter の開始時に **Emission Start** から一度だけ発火する **Burst**。
- **Spawn requests**：パーティクルにいくつ作るかを伝える出力。

このグラフで使えるほかのノード：

- **Burst**：Signal を受け取るたびに **Count** を足します。
- **Emitter Context**：Emitter の現在と前回の変換・時刻。動く Emitter の軌跡に沿って出すときなどに使います。
- **Previous Value**：前回のシミュレーションステップの値を覚えます。
- **Group Input**：ここに置いた Group Input は、外側の CPU／GPU Particle の入力ピンになります。Group Input Signal と **Burst** を使うと、親グラフからバーストを発火できます。

## 放出の形を作る

生成・更新ステージでは次のノードを使えます。

* **Emitter Box / Sphere / Circle**：箱の中・球の中・円周上のランダムな点。外向きの **Normal** も出るので、放射状の速度や向きにそのまま使えます。
* **Emitter Input**：**Emitter Matrix**・**Delta Matrix**・**Effect Time**・**Seed**・**Rate**・**Capacity**。
* **Mesh Surface** と **Mesh Vertex**：つないだ **Procedural Model** 上の点。[プロシージャルメッシュから放出する](#プロシージャルメッシュから放出する)を参照。
* **標準モジュール**：**Normalize Age**・**Drag**・**Gravity Force**・**Vortex Force**・**Radial Velocity**・**Follow Emitter**。**移動積分** と組み合わせて使います。

ランダム値はパーティクルの **Seed** とパーティクル ID から決まるので、同じグラフと Seed なら再生のたびに同じ結果になります。**Particle ID** と **Seed** を Random ノードにつなぐと、再現できる乱数を自分で作れます。

動く Emitter にパーティクルを追従させるには、**CPU Particle → Emitter Matrix** に変換をつなぎ、更新ステージで **Follow Emitter** モジュールを使います（**Emitter Input → Delta Matrix** を自分でつないでも構いません）。最初のステップや Emitter Matrix が未接続のときは動きません。

生成・更新ステージの中では：

* Position などの読み取りノードは、ステージ開始時の値を返します。同じステージで先に書いた値は返しません。
* **Particle Step Delta** はシミュレーションのステップ時間（生まれた瞬間は 0）です。**Frame Delta** はゲームのフレーム時間です。
* 年齢が寿命に達したパーティクルは消えます。

## プロシージャルメッシュから放出する

CPU パーティクルは **Procedural Model** の表面から出せます。エンジンのメッシュを取り込まずに、Emitter の形をエディターの中だけで作れます。

1. 親グラフに **Procedural Model** と **CPU Particle** を置き、モデルの形（たとえば Sphere）を選びます。
2. モデルの出力を **CPU Particle → Emitter Mesh** につなぎます。
3. **CPU Particle → 生成** を開き、**Mesh Surface Position** をパーティクルの位置につなぎます。
4. 表面から外へ飛ばすには、**Mesh Surface Normal** に速さを掛けて速度に使います。
5. エフェクトを再生します。新しいパーティクルが形の上に現れ、外へ進みます。

`CpuMeshSurface` サンプルにこの接続があります。**Mesh Surface UV** と **Mesh Surface Color** は同じ表面上の点を読みます。Color はメッシュの頂点色で、テクスチャではありません。Emitter の位置は **Emitter Matrix** で決めます。

モデルが時間で変わる場合、新しいパーティクルはその時点の形を使い、すでにいるパーティクルはそのまま動き続けます。エンジンのメッシュ（Static Mesh・Skeletal Mesh）や GPU パーティクルは Emitter のメッシュには使えません。

## 値を出し入れする

生成・更新ステージの中に、名前を付けた **Particle Input** / **Particle Output**（Float・Vector3・Vector4）を置くと、CPU Particle ノードのピンになります。

* **生成** の入力は各パーティクルが生まれたときに、**更新** の入力は毎ステップ読まれます。
* **Particle Input Signal** は更新ステージに置きます。親グラフからの Signal は、次のステップですべてのパーティクルに届きます。
* **Particle Output** はパーティクルごとに値を送ります。多くのパーティクルが 1 つの出力に書く場合は、一番新しいパーティクルの値が残ります。

ゲームのコードで各パーティクルの出力イベントを受け取ることもできます。[CPU パーティクルのイベント](engine-integration.md#cpu-particle-events)を参照してください。

## 近くのパーティクルに反応する

生成・更新ステージに **近傍のパーティクル** を置くと、同じ CPU Particle のほかのパーティクルに反応できます。たとえば、群れから煙を押し出したり、固まった火花を薄くしたりできます。**Radius** を決めて、出力を使います。

* **Count** と **Found**：Radius より近いほかのパーティクルの数。
* **Nearest ID** と **Nearest Distance**：一番近いパーティクル。Nearest ID を **ID 指定でパーティクルを読み取る** につなぐと、その値を読めます。近くに誰もいなければ Nearest ID は 0、Nearest Distance は Radius です。
* **Center**：近くのパーティクルの平均位置。Position から引くと、群れから離れる向きになります。
* **Complete**：**Search Limit**（既定 256）に達すると false。上限を上げるか Radius を小さくします。

すべてのパーティクルがステップ開始時の位置を読むので、パーティクルの順番で結果は変わりません。GPU Particle では使えません。

## ほかのパーティクルやエフェクトに反応する（World Field）

生成・更新ステージに **World Field** ノードを置くと、ファイルの World Field グラフのフィールドを読めます。ほかのエフェクト（または自分）のパーティクルとの距離、引き寄せる力、集めたパーティクルでできたリボンなどです。たとえば、流れの近くを漂う間だけ火花を光らせられます。`CpuRibbonGlow` サンプルと [World Field](fields.md) を参照してください。

<a id="draw-particles-as-a-ribbon"></a>

## パーティクルをリボンで描く

1. パーティクルの **Topology** カードで **グラフを編集** を選びます。パーティクルをトレイル・チェーン・放射でつなぎ、**Topology Output** で名前（たとえば `Wake`）を付けます。[Topology・リボン](particle-topology.md)を参照してください。
2. Flow に戻り、**+ 描画 (Renderer) を追加 → CPU Ribbon Renderer**（GPU では **GPU Ribbon Renderer**） を選びます。新しいカードには、まだトポロジーが選ばれていないと表示されます。
3. Ribbon のカードを選び、インスペクターの **トポロジー** で **◆ Wake** を選びます。テクスチャ・幅・乗算色もここで設定します。

[![◆ Wake を描く Ribbon 描画。トポロジーはインスペクターで選ぶ](../images/editor/ribbon-renderer-ja.png)](../images/editor/ribbon-renderer-ja.png)

トポロジーを作る前に描画を追加しても構いません。トポロジーを選ぶまでは何も描きません。GPU Particle にも同じ Ribbon 描画があります。両端を固定した縄のように、パーティクルではない線を描くときは[帯・軌跡を作る](ribbon-draw.md)を参照してください。

<a id="spawnable-ownership"></a>

## Spawnable の中のパーティクル

CPU Particle は Spawnable Group の中にも置けます（入れ子も可）。生成されたインスタンスはそれぞれ自分のパーティクルを持ち、Capture／Live の入力はそのインスタンスの親を読みます。Spawnable の寿命が終わると放出は止まり、残ったパーティクルが寿命を終えてから消えます。親を止めると、その親の子だけが消えます。

## テクスチャシートをアニメーションさせる

**CPU Sprite Renderer** に、Sprite エディターで作ったアニメーションを適用します。セルの並び・フレームの順番・フレームごとの長さ・再生範囲・ループ・重ねたパーツを自由に作れます。

1. パーティクルの Flow で **CPU Sprite Renderer** のカードを選びます。
2. **ウィンドウ → スプライトアニメーション** を開き、テクスチャを選んでセルとタイムラインを編集します。等間隔のシートなら **Grid (px)** にセルの大きさを入れ、**グリッドからトラックへ自動配置** を選びます。
3. CPU Particle を選び、Sprite エディターの **選択ノードに適用** をクリックします。アニメーションはレンダラーに保存され、テクスチャはレンダラーのマテリアルに入ります（つないだ Engine Material の最初のテクスチャ。何もつないでいなければ、組み込みの **Sprite マテリアル** を新しく作ります）。
4. エフェクトを再生します。新しいパーティクルはそれぞれ自分のアニメーションを始め、エフェクトを一時停止・スローにするとアニメーションも止まる・遅くなります。ループしないクリップは最後のフレームで止まります。
5. もう一度編集するには、描画を選んで **選択ノードの設定を読み込む** を選びます。

詳しい手順は[パーティクルのアニメーション](sprite-animation.md)を参照してください。組み込みの Sprite マテリアルはそのままアニメーションを再生します。自作のマテリアルは、レンダラーのフリップブックの値を読む（`LiberaFlipbookSample`、または Procedural Material の Sprite Flipbook ノード）と再生し、読まなければテクスチャ全体を表示します。**フレームブレンド** をオンにすると、スローモーション時にコマ間をなめらかにつなぎます。

## 制限

* CPU Particle はルート・Graph Group・Spawnable Group に置けます。パーティクルのステージの中に、別のパーティクル・描画ノード・Delay や Life Time などの寿命ノードは置けません。
* 親グラフからの Signal はすべてのパーティクルに届きます。特定の 1 つだけには送れません。
* メッシュの描画・衝突・Cone 形状はまだありません。
* **パーティクル上限** とキューの容量は固定です。数が多すぎると、黙って捨てずにエラーで止まります。上限を上げて再生し直してください。
* エフェクトを逆再生することはできません。時間を戻すには再生し直します。
* 半透明のパーティクル同士の前後は並べ替えません。
* エディターとエンジン SDK は同じリリースのものを使います。

## 次に読む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)
- [プレビューが出ない・結果がおかしいとき](troubleshooting.md)
- [ノードを調べる](node-reference.md)
