---
title: GPU パーティクル制作
---

[トップ](index.md) · [画面リファレンス](editor-reference.md) · [標準ノード図鑑](node-reference.md)

# GPU パーティクル制作

> **対象：** エフェクトアーティスト・デザイナー向け — 大量のパーティクルを GPU 上で高速にシミュレーションします。

大量のパーティクルを動かすには **GPU パーティクル** を使います。ダブルクリックすると Flow が開き、CPU Particle と同じ **Emission → Spawn → Update → Topology → 描画** の順に編集します。

- **Emission**：CPU Particle と共通のグラフです。[Emission](cpu-particles.md#emission-host-graph) を参照してください。
- **Spawn / Update**：パーティクルごとの値を計算するカーネルです。カーネルの中では、**Particle Stage Input** が各パーティクルの値を、**Emitter State Input** が `DeltaTime`・`Time`・Emitter の位置と行列を出します。ノード検索（`Space` キー、または右クリックの **GPUノードを追加…**）で、計算ノードと **Ease**（31 種類のカーブ）を追加できます。つないでいない入力は既定値を使います。
- **Topology**：パーティクルの ◆ トポロジーを一覧します。**グラフを編集** で [Topology グラフ](particle-topology.md)を開き、トレイル・チェーン・放射でパーティクルをつなぎます。
- **描画**：**+ 描画 (Renderer) を追加** で **GPU Sprite Renderer**・**GPU Model Renderer**・**GPU Metaball Renderer**・**GPU Ribbon Renderer**・**GPU Decal Renderer**（[デカールのレンダラー](decal-renderer.md#gpu-パーティクル)）を追加できます（CPU Particle と同じ選択肢）。Sprite・Model・Metaball のカードの **グラフを編集** で、その [Render Graph](render-graph.md) が開きます。CPU Particle と同じく、描画のカードごとに GPU Particle のピン（*レンダラー名: Material*、Model のカードには *レンダラー名: Model* も）があります。どの Material ピンにも Engine Material と Procedural Material のどちらもつなげ、Model ピンには Engine Model か Procedural Model をつなぎます。カード自身はマテリアル・モデル・テクスチャの設定を持たず、テクスチャはマテリアルを通してだけ届きます。カードごとの描き方は [GPU のレンダラーとマテリアル](#gpu-renderers-and-materials) を参照してください。Engine Material の入力をグラフの値につなぐと、毎フレーム更新されます。Model や Metaball のカードの **モデルとマテリアル** を押すとレンダラーが選ばれ、インスペクターで設定を選べます。Render Graph の色は、Model ではインスタンスごとのカスタムデータとして、Metaball では生成メッシュの頂点カラーとして渡ります。Ribbon のカードは **インスペクター** を押して ◆ トポロジーを選びます。最初は何も選ばれていません。GPU パーティクルのリボンには、パーティクル上限 1〜65,536 が必要です。トレイルでは「上限 × トレイルの点数」が 2,097,152 以下、近傍・最短経路・伝搬・カスタムトポロジーでは上限 8,192 までです。
- **ターゲット**：CPU Particle と同じく、描画のカードは Target カードの下に並びます。先頭が **ターゲット: フレームバッファー**（削除でき、ターゲットがなければ何も描きません）、続いて使っている Render Texture スロットです。**+ ターゲットを追加** でフレームバッファーや **Distortion** などのスロットの下にレンダラーを置きます。Target カードごとの **+ 描画 (Renderer) を追加** は、どのターゲットの下でも Sprite・Model・Metaball・Ribbon を出し、Decal はフレームバッファーの下だけに出します。[Render Target](render-targets.md)を参照してください。

Flow の先頭には、このパーティクルが読める Field を一覧する **Local Field** カードもあります。[Local Field](local-field.md) を参照してください。

メイングラフの **GPU パーティクル** には、**発生位置（既定値）**・**Emitter の行列**（Spawn の放出形状を動かす）・**描画行列**（描くパーティクルを置く）のピンと、描画のカードごとの *レンダラー名: Material* ピン（Model Renderer には *レンダラー名: Model* も）があります。行列をつながないとワールド原点です。エフェクトを再生するオブジェクトに合わせるには **Owner Matrix** をつなぎます（[エフェクトをワールドに置く](authoring.md#world-placement)）。インスペクターの **World Field に書き込む** をオンにすると、ほかのエフェクトの World Field グラフがこのパーティクルを集められます。エフェクトごとに独自のシェーダーを用意する必要はありません。

[![GPU Sprite Renderer と ◆ Trail を描く Ribbon で終わる GPU パーティクルの Flow](../images/editor/gpu-flow-ja.png)](../images/editor/gpu-flow-ja.png)

外側のグラフはエフェクトのタイミングと Signal、GPU カーネルはパーティクルの値を扱います。格子状の煙・炎・水には [Fluid](fluid.md) を使います。言葉の意味は [GPU の用語集](glossary.md#gpu)で確認できます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 同梱サンプルを触る

サンプルは編集できる出発点で、画像の読み込みは不要です。動きを見るには、[制作フロー](production-workflow.md)に沿ってエンジンのプレビューを接続します。コンパイルだけでは描画されません。

| `Assets/Samples` のサンプル | 内容 |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | カールノイズで動く青いパーティクル雲。タービュランスで速さを変えます。まずはこちら。 |
| `GpuFluidVelocity.lfxproj` | Fluid2D の煙の速度出力をパーティクルが読み取ります。 |
| `GpuCurl100k.lfxproj` | より大きなカールノイズの例。上限 100,000、毎秒 12,500 パーティクルです。負荷を確認してから試してください。 |
| `GpuCollideDebris.lfxproj` | **Collide Shape** で、Field を使わずに破片を地面と箱で跳ね返します。 |
| `GpuCollideSplash.lfxproj` | GPU の雨。当たった粒の **Hit** で **Emit Event** を出して粒を消し、その場所から CPU のしぶきを出します（[イベント](#gpu-events)）。 |
| `GpuFireworks.lfxproj` | 柳の花火です。GPU のロケットが消え、消えた所で CPU を通さずに GPU の星を 96 個ずつ出します。尾は GPU Ribbon Renderer が描きます（[イベント](#gpu-events)）。 |

### カールとタービュランスでパーティクルを動かす

渦に沿って漂う青いパーティクル雲を作るサンプルです。**Curl Noise** が流れる方向を作り、
**Turbulence** が場所や時間によって速さを変えます。フルイドの計算は使いません。

1. **File → Open** で `Assets/Samples/GpuCurlTurbulence.lfxproj` を開き、
   **Save As** で作業用のコピーを保存します。`GpuCurlTurbulence` をダブルクリックします。
2. Flow の **Spawn**・**Update**・**GPU Sprite Renderer** は、それぞれ生成時の設定、
   生きている間の動き、見た目を担当します。**最大パーティクル数** は `4096`、
   毎秒 `240` 個生まれます。半径 `1.5` の球の中に、青いパーティクルが生まれます。
3. プレビューを接続し、FPS を `60`、再生範囲を `0–1200` にして再生します。
   青いパーティクルが徐々に増えて漂います。最大パーティクル数は上限なので、
   最初からその数が表示されるわけではありません。発生と1秒のフェードインを待ちます。
4. **Spawn → グラフを編集** で **カーネルグラフ** を開きます。**ステージ出力** の Lifetime
   につながる `Constant : Float` を探し、値を `12` から `6` に変えます（ノード上でもインスペクターでも変えられます）。
   寿命は生成時に決まるため、先頭から再生し直すと違いを比べやすくなります。
   同様に `サイズ (Size)` につながる `Constant : Float2` を選び、
   `0.025, 0.025` を `0.05, 0.05` にすると、新しく生まれるパーティクルが大きくなります。
5. **フローへ**で戻り、**Update → グラフを編集** を選びます。ノードが多い場合は
   **全体を表示**や拡大・移動を使い、`Curl Noise : Float3` の出力から
   `Mul : Float3` の A へ線をたどります。その Mul の B につながる
   `Constant : Float` を選び、`1.2` を `0.5` にします。
   渦に沿う動きが弱くなります。上向きの動きは別に加えられるため、停止はしません。
6. 同じ Update で `Turbulence : Float` の出力につながる `Mul : Float` を探します。
   その Mul の A につながる `Constant : Float` の `0.65` を `0` にすると、
   タービュランスによる速さの変化を減らせます。同時に全体の速度係数も小さくなります。
   **コンパイル**で診断を確認し、先頭から再生して元の値と比べてみましょう。

`Constant` の値はノード上とインスペクターに表示されます。同じ名前のノードが
複数あるので、上記の接続先と型を目印にしてください。

<span id="gpu-fluid-velocity"></span>

### Fluid2D の速度でパーティクルを運ぶ

1. `Assets/Samples/GpuFluidVelocity.lfxproj` を開き、別名で保存します。
   `Particles following fluid` は Effect Graph に、`Fluid 2D smoke` ノードはルートの [Local Field グラフ](local-field.md#open-the-local-field-graph) にあります。
   両方は同じスコープにあり、パーティクル側がフルイドの Field を名前で読むため、グラフの線は不要です。
2. `Particles following fluid` を開きます。Flow の先頭の **Local Field** カードに `velocity` と
   `density` があり、`Fluid 2D smoke` の速度と密度の Field を読みます。流体の範囲外では 0 を読みます。
   フルイドの計算は同じフレームでパーティクルより先に実行されます。
3. **Update → グラフを編集** で **カーネルグラフ**を確認します。
   **Particle Stage Input** の `Position` から `Sample Field · velocity` へ線がつながり、
   その位置のフルイドの速度を読みます。速度は `Velocity` に出力され、
   **Emitter State Input** の `DeltaTime` と掛け合わせて位置を進める計算にも使われます。
   `Sample Field · density` は煙の濃い所でパーティクルの不透明度を上げます。
   Spawn は煙の発生源近くにパーティクルを置きます。上限 `2048`、毎秒 `100` パーティクル、寿命 `4` 秒です。
4. 対応エンジンに接続し、`60` FPS・`0–600` フレームで再生します。
   黄色いパーティクルが煙に運ばれ、煙の濃い所で明るくなります。パーティクルを見やすくするため
   フルイドの出力面はオフにしています。煙と比べたいときはフルイド画面の **出力面** をオンにします。

パーティクルを流れにゆっくり追従させるには、Update のノードを次のように変更します。
線は出力ピンから入力ピンへ（または入力ピンから出力ピンへ）ドラッグしてつなぎます。

1. カーネルグラフ上で `Space` キーを押すか右クリックし、`Mul`（`Vector3`）を追加します。
   新しい `Mul` の B につながる `Constant : Vector3` を選び、**Inspector** パネルで `X / Y / Z` を `0.5, 0.5, 0.5` に編集します。
2. `Sample Field · velocity` の出力を、新しい `Mul : Vector3` の A につなぎます。
   もともと A につながっていた線は置き換わります。
3. 新しい `Mul` の出力を、元からある時間を掛ける `Mul : Vector3` の A につなぎます。
   その Mul の B には **Emitter State Input** の `DeltaTime` がつながっています。
4. 新しい `Mul` の出力を **ステージ出力** の `Velocity` に直接つなぎます。
   これで速度の出力と位置を進める計算の両方に同じ倍率がかかります。
5. **コンパイル**で診断を確認し、先頭から再生して比べます。
   黄色いパーティクルが、変更前よりゆっくり流れに沿って進みます。

流体の範囲外ではこの Field は 0 を読みます。[Local Field](local-field.md#read-a-field-from-gpu-particles) と
[Fluid の説明](fluid.md#drive-another-gpu-particle-system)も参照してください。

<a id="bounce-off-planes-spheres-and-boxes"></a>
### 平面・球・箱で跳ね返す

Spawn か Update の **Collide Shape** は、Field もシーンの深度も使わずに、パーティクルを平面・球・箱で跳ね返します。Inspector で **形**（平面、球、箱、球の中、箱の中）と **出力**（position、velocity、hit）を選びます。出力ごとに 1 つのノードを使い、入力は同じものをつなぎます：動いたあとの **position**、**velocity**、**settings**（半径, Bounce, Friction）、**center**（平面の点か形の中心）、**size**（平面の法線、（球の半径, 0, 0）、箱の半分の大きさ）。カーネルのテキストでは `collideShape("box inside:velocity", next, @Velocity, float3(0.05, 0.5, 0.1), center, halfSize)` と書きます。CPU の [平面に衝突・球に衝突・箱に衝突](cpu-particles.md#collide-with-planes-spheres-and-boxes) と同じ結果になり、普通の GPU の計算になるので、どのエンジンでも動きます。`GpuCollideDebris` を開いてみてください。

Inspector の **サイズから半径** をオンにすると、settings の最初の数の代わりに、パーティクルの Size × **サイズの倍率** から半径を決めます。Bounce と Friction は settings のままです。決まりは [CPU のノードと同じ](cpu-particles.md#radius-from-the-size)です。1 つの衝突の出力には、すべて同じ倍率を使ってください。カーネルのテキストでは、出力のあとに `:size` か `:size 1.5` を付けます：`collideShape("plane:position:size 1.5", …)`。Scene Depth や SDF の Field を使う **Collide** にも同じ設定があります。

### イベント：死亡と Emit Event {#gpu-events}

GPU システムを [イベントの点](point-sets.md#gpu-event-points) の元にできます。死亡はそのまま記録されます。それ以外の時点で記録するには、Spawn か Update に **Emit Event** を置きます。入力が 0.5 より大きいと、そのステップの始めの状態のパーティクルがイベントになります。カーネルのテキストでは `let fired = emitEvent(saturate((@Age - 0.1) * 1000));` と書きます。GPU の読み手には 1 フレーム後に、CPU の読み手には 2〜3 フレーム後に届きます。

**当たった所から生む。** Collide Shape の **hit** 出力は、形に触れたステップで 1 になります。これを Emit Event につなぐと当たりがイベントになり、Lifetime に 1 − hit を掛けるとそこでパーティクルが消えます：`let fired = emitEvent(hit); @Lifetime = @Lifetime * (1 - hit);`。イベントは当たったステップの始めのパーティクルなので、表面から最大 1 ステップ分の移動だけ上にあります。`GpuCollideSplash` が雨粒でこれを行い、CPU の Splash が当たりを読みます。

**GPU のイベントから GPU で生む。** 別の GPU システムは、CPU を通さずにイベント 1 つにつき K 個を生めます。その Emission で、イベントの点のセットの **Point Set Count**（Count は **これまでのイベント数**）× K を Requested total に足し、Spawn で Point Set Sample（Index = Floor(**生成インデックス** ÷ K)）を使って子をそれぞれのイベントから始めます。イベントを数えるのも、生成の範囲を決めるのも、子を生むのも GPU で、イベントの 1 フレーム後に生まれます。K は 1〜1024 です。1 ステップで生まれるのは容量までで、残りは捨てます。GPU の Constraints とは一緒に使えません。`GpuFireworks` がこれを行います（[イベントの点](point-sets.md#gpu-event-points)）。

### シーンに当てて跳ね返らせる

エフェクトの World Field グラフに **Scene Depth** を置き、Update で **Collide** を使います。次の位置、速度、
（半径, 反発, 摩擦）を受け取り、当たった後の位置と速度を返します。当たるのは画面に映っているものだけです。
[Field: シーンに当てる](fields.md#collide-with-the-scene-scene-depth)を参照してください。

### プロシージャルメッシュの上に生成する（Point Set）

エフェクトの **Attribute Graph** に Point Set を作ります（プロシージャルモデルを **Point Set Output** につなぎます。
[CPU パーティクル](cpu-particles.md#emit-from-a-procedural-mesh-point-sets) を参照）。Spawn カーネルでは次のように使います。

1. **Point Set Sample** で、セット上の場所を選びます。セットと、**surface**（三角形の面積に比例）または
   **vertex** を選びます。インデックスを -1 のままにするとランダムに選びます。1 つのカーネルで無関係な場所を
   2 つ選ぶときは、**Stream** に別の番号を指定します。
2. **Read Point Attributes** で、その場所の Position、Normal、Tangent、UV0、UV1、Color を読みます。
3. **Point Set Info** で、点の数か三角形の数がわかります。

Attribute Graph にない Point Set 名を使うと、その名前を示すメッセージでコンパイルが止まります。

### Constraint {#gpu-constraints}

GPU パーティクルの Flow（Update の後）にある **コンストレイント** カードは、このパーティクルの ◆ トポロジーで
つながったパーティクル同士の距離を、CPU の [Constraint Solver](constraints.md) と同じように保ちます。
Update の後、描画の前に動くので、レンダラーやトポロジーには拘束後の位置が届きます。

1. パーティクルの **Topology Graph** でつながりを作ります。ロープなら Source → **Chain** → Topology Output
   （別々の束がつながらないよう **Break longer than** を設定）、布なら行の隣と 1 行下をつなぐ
   **Custom Topology** です。Spatial、Shortest Path、Neighbor Propagation も使えます。Trail と Radial は
   ペアを作りません。Merge はすべての枝をつなぎます。
2. **コンストレイントを追加** を押します。同時に `InvMass` 属性も宣言されます。
3. **Stretch links（伸びのつながり）** にトポロジー名を入力します。必要なら **Bend links（曲げのつながり）**
   にも別の名前を入れます（**曲げのコンプライアンス** でつなぎ、折れ曲がりにくくします）。両方にある
   ペアは Stretch のリンクです。
4. Spawn で `InvMass` を書くとパーティクルを固定できます。0 で固定、1（既定）で自由に動きます。負の値や有限でない値も固定になります。
   力に `@InvMass` を掛けておくと、固定したパーティクルは押されません（たとえば計算ノードで `min(mod(Particle ID, 8), 1)` を組むと、8 個ごとの先頭を固定できます）。

5. ソルバーを調整します。
   * **反復回数**（1–32）と **サブステップ**（1–8）: 大きいほど、Compliance で決めた硬さにリンクが近づき、負荷も増えます。
   * **コンプライアンス:** 0 で伸びません。大きくするとリンクが伸びます。
   * **減衰**（0–1）: 毎ステップ、速度をこの割合だけ減らします。
   * **切れる伸び率:** 0 なら切れません。1 より大きいと、自然長 × その値より長くなったリンクが
     切れ、元に戻りません。
   * **形を追加:** [Constraint Shape](constraints.md#constraint-shapes)（平面・球・箱、8 つまで）が、つながった
     パーティクルを外側か内側に保ちます。**Collide radius** と **Collide friction** はすべての形に効きます。

ステップの終わりに作られたトポロジーが、次のステップをつなぎます。リンクはトポロジーが与えている間は
自然長を保ち、両端がそろって生きている最初のステップに、その Update 後の位置から自然長を決めます。
トポロジーが与えなくなったリンクは忘れられ、切れたリンクは両端が生きている間は切れたままです。
任意の Float 属性が 2 つあります。`RestScale`（既定 1）はリンクの自然長を両端の平均で拡大縮小し（負の値は 0 と同じ）、`Tension` には
毎ステップ後、そのパーティクルのリンクの最大の伸びが入ります。補正と減衰を受けるのは生きたリンクを
持つパーティクルだけで、ほかは Update の位置と速度のままです。1 パーティクルのリンクは最大 8 本
（相手の ID が小さい順に残ります）、1 システムの Ribbon レンダラー・Topology Points・リンク用トポロジー
（Merge の枝ごとに 1 つ）は合わせて 8 つまでです。カードには負荷（パーティクル数 × 8 リンク × 反復回数 ×
サブステップ）が表示されます。

## パーティクルプログラムを開く

1. ノード一覧の **Core / GPU** から **GPU パーティクル** をメイングラフに追加します。
2. **GPU パーティクル** をダブルクリックして Flow を開きます。
3. Spawn または Update カードの **グラフを編集** を押すと、計算グラフを編集できます。
   **フローへ** でフローに、**メイングラフへ** でメイングラフに戻ります。

カードはステージが実行される順番で、実行中のトレースではありません。

| ステージ | 編集する内容 |
| --- | --- |
| **Spawn** | Position・Velocity・Lifetime・Size・Color などの初期値。Size は幅と高さそのもの（メートル）で、CPU パーティクルと同じです。Size (1, 1) のスプライトは、どちらでも 1 × 1 m です。 |
| **Update** | 生きている間の動き。現在の値から次の値を計算して書き戻します。毎秒の変化量には `deltaTime` を掛けます。 |
| **描画** | 見た目：Sprite、Model、Metaball の面、◆ トポロジーに沿った Ribbon。どれも自分の Material ピンのマテリアルで描きます。Sprite と Model はそれぞれ Render Graph でカメラに対する置き方を決めます。変わるのは描画だけで、パーティクルの値は変わりません。 |

### 初期 Spawn 形状を選ぶ

Spawn カードの **Spawn の放出形状** で、新しいパーティクルの出る場所を選びます。**点** か、Attribute Graph の形状です。**新規: 球**・**新規: 箱**・**新規: 円** を選ぶと、形状をその場で作ります。続けて、大きさと **選び方**（内側・表面・縁・点）を決めます。形状に合わない選び方はグレーになり、理由が出ます。[形状から放出](point-sets.md#emit-from-shape)を参照してください。形状は Spawn で書く Position（書いていなければ Emitter の位置）にランダムなずれを加えます。

**最大パーティクル数** はプログラム全体のパーティクル容量です。チェックマークで変更を適用します。
パーティクルの保持数に関わる設定で、発生頻度ではありません。

<a id="gpu-renderers-and-materials"></a>
## GPU のレンダラーとマテリアル

GPU Particle の描画のカードには、それぞれ GPU Particle 上に自分の **Material** ピン（*カード名: Material*）があり、GPU Model Renderer には **Model** ピンもあります。Material ピンには **Engine Material** か **Procedural Material** を、Model ピンには **Engine Model** か **Procedural Model** をつなぎます。レンダラーにはテクスチャのピンも設定もありません。テクスチャはマテリアルに入れます（Engine Material のテクスチャピンにつないだ **Engine Texture**、または Procedural Material の中の **Procedural Texture**）。

| カード | Material なし | Engine Material | Procedural Material |
|---|---|---|---|
| **GPU Sprite Renderer** | パーティクルの色の無地の四角（アルファ合成） | 各四角形をそのマテリアルで描きます。フリップブックと Render Graph の色を読めます（[エンジンのマテリアル](engine-integration.md#engine-materials)） | 各四角形をそのマテリアルで描きます |
| **GPU Model Renderer** | モデル自身のマテリアル（Engine Model）、または白（Procedural Model） | **Engine Model** 自身のマテリアルを置き換えます。**Procedural Model** も描けます（マテリアルはスロット 0 の 1 つ） | **Procedural Model** に色を付けます |
| **GPU Metaball Renderer** | 組み込みのライティング付き頂点カラーの面 | 面をそのマテリアルで描きます（Godot では `libera_metaball.gdshaderinc` 経由） | 面をそのマテリアルで描きます |
| **GPU Decal Renderer** | デカールの箱全体をパーティクルの色で塗ります | それを投影します（エンジンのデカール用のマテリアル） | 使えません |
| **GPU Ribbon Renderer** | 組み込みの白い帯（点の色と乗算色を掛ける） | 毎フレーム帯をカメラに向いた面に展開し、そのマテリアル（ちょうど 1 つ）で描きます | 帯にそのテクスチャを貼ります |

GPU Model Renderer では、Engine Material はどちらの種類のモデルにも使えます。Procedural Material は Procedural Model だけに使え、Engine Model につなぐとビルドがメッセージを出して止まります。GPU のリボンの詳細は [リボンレンダラー](ribbon-renderer.md#ribbons-of-gpu-particles) を参照してください。

通常合成の GPU のスプライトやモデルも、カードの **パーティクルの並べ替え** で奥から順に描けます。CPU のレンダラーと
同じです（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。

カードに Procedural Material をつなぐと、カードのインスペクターに **パーティクルの値 → マテリアル** が出ます。マテリアルの **ParticleParam** ごとに、どのパーティクルの値を渡すかを選びます。**自動** のときは、名前と成分の数が同じ属性を使います。そのような属性が GPU Particle にないときは、値を選ぶまでコンパイルできません。Metaball のカードには出ません（面が多くのパーティクルを融合するため）。面の色は Render Graph の Color で決めます。

## Spriteエディターのアニメーションとパーツ合成を使う

**ウィンドウ → スプライトアニメーション** でセル・コマの順番・コマごとの長さ・パーツを作ります。GPU パーティクルを選んで **選択ノードに適用** を押すと、アニメーションは GPU Sprite Renderer に、テクスチャは GPU Sprite Renderer の Material ピンにつないだマテリアルに入ります（Engine Material なら最初のテクスチャ。何もつないでいなければ、組み込みの Sprite マテリアルを新しく作ります）。Procedural Material は自分のテクスチャを使うので、マテリアルの中で設定します。再編集は **選択ノードの設定を読み込む** で行えます。アニメーション用のカーネルを自分で組む必要はありません。

各パーティクルは自分の経過時間からアニメーションを再生します。重ねたパーツは、パーティクルを増やさずに各パーティクルの中でキーと順番を保ちます（パーツが多いほど描画の負荷は増えます）。FPS・再生範囲・ループは Sprite エディターの設定を使います。アニメーションはマテリアルが再生します。組み込みの Sprite マテリアルはそのまま再生し、自作のマテリアルは Procedural Material の **スプライトのフリップブック** を使う（またはエンジン側のシェーダーでフリップブックの値を読む。[エンジンのマテリアル](engine-integration.md#engine-materials)参照）と再生します。スローモーション時にコマ間をなめらかにつなぐには、GPU Sprite Renderer の **フレームブレンド** をオンにします。

## カーネルを編集する

[![GpuCurlTurbulence サンプルの Update カーネルグラフ](../images/editor/gpu-kernel-ja.png)](../images/editor/gpu-kernel-ja.png)

1. Spawn カーネルを開き、**ステージ出力** の **Lifetime** につながる `Constant` を選びます。最初の試し方として、
   **インスペクター** で値を変えてコンパイルします。これはパーティクルの寿命で、それを含むエフェクトの寿命ではありません。
   エフェクトが [Finish](signals-and-lifecycle.md#finish) で終わるときは、ルートの GPU パーティクルをこの Lifetime の最長の時間だけ待ちます。
2. 計算を追加するときは、キャンバスで `Space` キーを押す（または右クリック）と演算を検索でき、出力を互換性のある入力へつなぎます。
   ノードを選ぶと、**インスペクター** で設定（`X / Y / Z / W` のベクトル成分、結果の型、カスタム属性など）を確認・編集できます。
3. **Particle Stage Input** のピン（`Position`・`Velocity`・`Age`・カスタム属性・**Particle ID**）と
   **Emitter State Input** のピン（`DeltaTime`・`Time`・`Emitter Matrix`・`Delta Matrix`・`Emitter Position`）から計算ノードへつなぎ、
   結果を **ステージ出力** のピン（`Position`・`Velocity`・`Color`・`Size`・`Rotation`・`Age`・`Lifetime`・カスタム属性）へつなぎます。
   ノードを選んでいないときは、**インスペクター** にステージの設定が出ます。Update では **Age 更新をノード化**（しなければ Age は自動で進みます）、
   **カスタム属性** の一覧（**+ カスタム属性を追加** で名前と型を付けて追加。どのカーネルも書き込まない属性は、メモリーを使わず、読むと 0 になり、一覧にその旨が出ます）、**Alive** です。
   生まれる数はここではなく [Emission](cpu-particles.md#emission-host-graph) グラフで決めます。
   型の不一致、入力不足、フローの不正は **診断** で確認します。

グラフの線は出力ピンから入力ピンへ（または入力ピンから出力ピンへ）ドラッグしてつなぎます。入力に別の線をつなぐと、
元の接続は置き換わります。ノードを置くだけではパーティクルの値は変わらないため、
計算結果を使うノードや **ステージ出力** までつながっているか確認してください。

目標へ向かわせたり Home へバネで戻したりするには、カスタム属性 `Target`・`TargetColor`・`Home` を宣言し、**Spring**・**Arrive**・**Arrive Progress** の演算を使います。[Goal](particle-goals.md#gpu-particles) を参照してください。

### カーネルで標準モジュールを使う {#gpu-standard-modules}

[CPU の標準モジュール](cpu-particles.md#standard-modules)には GPU 版があります。計算と設定の名前が同じ、短いカーネルの文です。Spawn か Update のカーネルのテキストに貼り付けて使います。MCP のツール `gpu_modules` が一覧を返し、いくつかを設定つきで 1 つの文にまとめます。サンプル `GpuStandardModules` は、同じモジュールを CPU の列と GPU の列で並べて動かします。

| ステージ | GPU のモジュール |
| --- | --- |
| Spawn | **Initialize Particle**（Mass はなし）、**Sphere Location**（Inner Radius Ratio が 0 なら内側、1 なら表面）、**Box Location**、**Torus Location**（Minor Radius を 0 にすると円）、**Add Velocity**、**Add Velocity from Point**、**Inherit Velocity** |
| Update | **Size / Color / Alpha / Velocity / Rotation over Life**、**Rotation Rate**、**Size by Speed**、**Color by Speed**、**Limit Velocity**、**Point Attraction Force**、**Kill in Sphere**、**Kill in Box** |

たとえば、既定の設定の Initialize Particle：

```
@Lifetime = lerp(1, 2, random(@Seed, 1000u));
let initializeParticle_variation = lerp(1 - 0, 1 + 0, random(@Seed, 1001u));
@Size = float2(0.2, 0.2) * initializeParticle_variation;
@Color = float4(1, 1, 1, 1);
@Rotation = lerp(0, 0, random(@Seed, 1002u)) * 0.017453292519943295;
```

* モジュールは、乱数を使うものも含めて、CPU のモジュールと同じ結果になります。同じ Seed で同じ順番に生まれた CPU のパーティクルと、同じ乱数を引くからです（[乱数](#random)を参照）。3 つのエンジンで、サンプルを使って確かめています。
* **Location** の文は、Position に場所を足します。Position を決める行の後に置いてください。Attribute Graph の形から出すときは、代わりに Spawn ステップで形を選びます。
* **以前の Emitter Box・Emitter Sphere・Emitter Circle ノードを置き換えるとき：** Box Location には全体の大きさを入れます。以前のノードは半分の大きさだったので、数値を 2 倍にしてください。Torus Location は地面に寝た向き（XZ）です。以前の円は立っていました（XY）。立てるには、文の最後の行で 2 番目と 3 番目の値を入れ替えます。立っている半径 1 の円は、次のように書けます。

  ```
  let ring = random(@Seed, 0u) * 6.283185307179586;
  @Position += float3(cos(ring), sin(ring), 0);
  ```

* CPU のモジュールのカーブ（**Scale Curve**、**Alpha Curve**）は文に入っていません。カーネルのグラフで FCurve を足してください。
* **Spawn per Unit Distance** と **Camera Offset** に GPU の文はありません。GPU Particle の Emission グラフと、レンダラーの Render Graph で CPU のモジュールをそのまま使います。

### 自分の GPU ノード {#own-gpu-nodes}

組み込みのノードを組み合わせた短い数式で、プロジェクト独自の GPU ノードを作れます。プロジェクトのノードフォルダーの中にサブフォルダーを作り、`liberafx-node-pack.json` という名前のファイルを置きます。

```json
{
  "schemaVersion": 1,
  "id": "studio.nodes.fx",
  "version": "1.0.0",
  "operators": [
    { "id": "Pulse", "displayName": "Pulse", "typePolicy": "FloatUnary",
      "inputs": [{ "id": "time", "type": "Float" }],
      "graph": "0.5 + 0.5 * sin(time)" }
  ]
}
```

パックの id の最初の部分は、プロジェクトの owner（ここでは `studio`）です。**設定 > プロジェクト > ノードパック** で一度だけ決めます。

これで、カーネルのノード検索に出ます。**設定 > プロジェクト > ノードパック** には、フォルダーにあるパックがチェックボックス付きで並びます。チェックが付いているあいだ、そのパックが使われます。チェックを外すと、パックのノードは一覧に出なくなります。すでに使っているエフェクトでは、ノードは消えずに印が付き、もう一度チェックを付けるまで変換できません。間違いのあるパックには、その理由が出ます。この選択は[プロジェクト設定ファイル](editor-reference.md)に入るので、チームとコマンドラインも同じ選択に従います。

```json
"owner": "studio",
"nodePacksOff": ["studio.nodes.sky"]
```

数式の `time` はこのノード自身の入力で、エフェクトの時計ではありません。**Time** でも **Age** でも、好きな値をつなぎます。数式に使えるのは、自分の入力、数値、`+ - * /`、入力だけで結果が決まるカーネルの関数、同じパックの別のノードです。入力は 5 つまでです。数式に間違いがあると、その行と場所に印を付けて知らせます。

パックのノードを変えると、それを使うすべてのエフェクトが、次の変換から変わります。開いているプレビューはすぐに変わります。一部のエフェクトだけを変えたいときは、入力を足すか、別のノードを作ります。

このノードがあるカーネルには、テキスト表示がありません。コマンドラインでは `--nodes` と `--project` を付けます（[一括変換](batch-conversion.md)）。

#### C# のコードで作るノード {#own-code-nodes}

くり返しや、パーティクルの属性、条件による組み立てなど、数式では書けないノードは、C# の DLL が組み込みのノードから組み立てられます。DLL が動くのはエフェクトの変換のときだけで、ゲームの中では動きません。そのため、どのエンジンでも使えます。

1. .NET 10 のクラスライブラリを作り、`LiberaFx.Nodes.Abstractions.dll` を参照します。このファイルは、エディターやコンバーターと同じフォルダーにあります。使えるのは .NET とこのファイルだけです。
2. どのコードがどのノードを作るかを、公開クラス 1 つに書きます：

```csharp
using LiberaFx.Nodes;

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry) => registry.Lower(new Ripple(), "Ripple");

    private sealed class Ripple : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes)
            {
                var sum = kernel.Constant(0);
                for (var wave = 1; wave <= 4; wave++)
                {
                    var scaled = kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave));
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", scaled));
                }
                kernel.Replace(node, sum);
            }
        }
    }
}
```

3. DLL をパックのフォルダーにコピーします。パックのファイルに DLL の名前を書き、`"graph"` の代わりに `"handler": true` と書きます：

```json
"assembly": "StudioNodes.dll",
"operators": [
  { "id": "Ripple", "typePolicy": "FloatUnary",
    "inputs": [{ "id": "x", "type": "Float" }], "handler": true }
]
```

**DLL は、あなたの権限で動くプログラムです。** LIBERA FX が勝手に動かすことはありません。**設定 > プロジェクト > ノードパック** で **… をこのコンピューターで実行することを許可する** にチェックを付け、ファイルが表示される確認に答えてください。それまで、DLL が必要なノードは一覧に出ず、変換もできません。同じパックの数式のノードは使えます。

- 許可は、このコンピューターのあなたのものです。プロジェクトには保存されないので、ほかの人のプロジェクトと一緒に許可が届くことはありません。
- 許可は、今のファイルの内容に対するものです。ファイルが変わると、自分でビルドし直したときも、もう一度確認します。前に許可した版の許可は残るので、2 つのプロジェクトで別々の版のパックを使えます。チェックを外すと、表示されている版の許可だけを取り消します。前の DLL がすでに動いていたときは、エディターを再起動すると新しい DLL が使えます。
- コマンドラインでは、パックと DLL の SHA-256 を指定します：`--trust-pack studio.nodes.fx=<sha256>`。指定がなければ DLL は動きません。DLL が必要なエフェクトのメッセージに、指定する文字列がそのまま出ます。エディターでの許可は、コマンドラインでは使われません。

DLL で作るノードは数式の中では使えません。持てるのは入力だけで、独自の設定項目は持てません。

#### 同じノードを CPU パーティクルで使う {#own-nodes-cpu}

パックのノードは、CPU での計算のしかたを書くまでは GPU のカーネル専用です。CPU パーティクル、Effect Graph、CPU の Render Graph に GPU 専用のノードを置くと、何を足せばよいかを書いたエラーになります。

1. 演算にノードを用意します。ノードフォルダーに[ノード定義ファイル](editor-reference.md)を置きます（ポートは `Float`、`FloatX2`、`FloatX3`、`FloatX4`）。たとえば `Studio.Pulse` なら、パックに `"renderNodes": ["Studio.Pulse"]` と書きます。
2. CPU での計算のしかたを `"cpu"` に書きます。
    * `"cpu": "graph"`：同じ数式を CPU で計算します。値は GPU と同じです。ビルドはいりません。
    * C# のコードで作るノードとシェーダー関数のノードでは、C++ 版を[カスタムノード](engine-integration.md)として書き、定義ファイルに `"runtime"` を付けて、その `typeId` をここに書きます：`"cpu": "5d1c2a40-…"`。C++ のノードは、ほかのカスタムノードと同じようにゲームが登録します。2 つの版の結果をそろえるのは、書く人の役目です。
    * `"cpu"` を書かなければ、GPU 専用のままです。

```json
{ "id": "Pulse", "typePolicy": "FloatUnary",
  "inputs": [{ "id": "time", "type": "Float" }],
  "graph": "0.5 + 0.5 * sin(time)",
  "renderNodes": ["Studio.Pulse"], "cpu": "graph" }
```

`"cpu": "graph"` の数式では、`random`、整数（`Int`、`UInt`）の計算、入力から来るノイズのシードは使えません。メッセージがその場所を示します。エディター自身のプレビューでは C++ 版は動きません。そのエフェクトはエンジンでプレビューしてください。

#### シェーダー関数を使うノード（Godot と Unity） {#own-shader-nodes}

数式では足りないとき、自分でシェーダーに書いた関数をノードから呼べます。Godot と Unity の、Spawn と Update のカーネルで使えます。[エンジンの違い](engine-differences.md)を見てください。数式で書けるものは数式で書いてください。どのエンジンでも動き、この手順もいりません。

1. パックのファイルで、`"graph"` の代わりに `"lsl": "StudioWobble"` と書きます。`typePolicy` は `FloatUnary` か `FloatBroadcast`、入力は `Float` を 1〜4 個です。
2. パックの `shaders` フォルダーの `.lsl` ファイルに関数を書きます：`float StudioWobble(float time, float speed) { ... }`。名前は、プロジェクトの owner から始めます（`studio` なら `Studio`）。関数は数値を受け取って数値を返すだけで、パーティクルやテクスチャは読めません。
3. プロジェクトのシェーダーを書き出します：`LiberaFxConverter shaders --project project.lfxsettings --nodes <フォルダー> --engine godot --outdir <Godot プロジェクトの中のフォルダー>`。Unity では `--engine unity --outdir <フォルダー>` とし、Unity プロジェクトの `Assets` の下の、`Resources` という名前のフォルダーを指定します。
4. Godot では、プロジェクト設定 `libera_fx/shaders/project_interpreter` に、できた `libera-interpreter.json` を指定します。Unity は、できた 2 つのファイル（`LiberaProjectGpuParticle.compute` と `LiberaProjectInterpreter.json`）を名前で見つけます。書き出したゲームにも、これらのファイルが入ります。

**Unity では、関数を変えるたびに、このシェーダーのコンパイルに数分かかります**（手元の PC で 3〜5 分）。待つのは、変えたあと最初に GPU のエフェクトを再生するときです。変わっていないファイルは書き直さないので、そのときはコンパイルも起きません。**Godot では、最初の GPU エフェクトを再生するときの約 5 秒です。** 自分の関数がないときと同じです。カーブなどをいろいろ試すあいだは、数式のほうが早く済みます。数式を変えても、シェーダーのコンパイルは起きません。

関数がコンパイルできないときは、パックのファイル名と行の付いたエラーが 1 つ出ます。そのパックの関数を使うエフェクトは再生されず、ほかのエフェクトは再生されます。LIBERA FX のプラグインを更新したあとは、手順 3 をやり直すように求めるエラーが出ることがあります。

関数はエフェクトではなく、ゲームのシェーダーに入っています。パックを変えたあとにすることは、次のとおりです。

| パックで変えたもの | 今あるエフェクト | すること |
|---|---|---|
| 関数の中身 | 新しい中身で再生される | シェーダーを書き出し直す（手順 3） |
| パックの別のノード | 今までどおり再生される | シェーダーを書き出し直す |
| ノードの入力（追加、削除、名前、順番）や `typePolicy` | 再生されず、メッセージにノードの名前が出る | シェーダーを書き出し直し、そのノードを使うエフェクトも書き出し直す |
| ノードの削除や名前の変更 | 再生されず、メッセージにノードの名前が出る | そのノードを使うエフェクトを直す |

書き出したあとに中身が変わった関数でエフェクトが再生されると、エンジンのログに、パックごとに 1 行、両方のバージョンが出ます。警告ではありません。エフェクトの統計（Godot は `get_statistics()` の `node_packs`、Unity は `Statistics` の `NodePacks`）には、使っているパックが並び、変わったものに印が付きます。この行を消したいときは、エフェクトを書き出し直します。パックを変えたら `version` も上げてください。LIBERA FX はバージョンを比べませんが、メッセージに出ます。

### 乱数 {#random}

GPU と CPU のパーティクルは、同じ乱数を引きます。パーティクルの **Seed** は、システムの **Seed** と、パーティクルが生まれた順番から作られます。たとえば Seed 1 の GPU Particle の 5 番目のパーティクルは、Seed 1 の CPU Particle の 5 番目と同じ Seed を持ちます。`random(@Seed, n)` は、同じ Seed で **Sample Index** が n の CPU の **Random Float** ノードと同じ値になります。エフェクトを CPU から GPU に移しても、乱数による見た目は変わりません。

* システムの Seed は、MCP の編集 `seed` で決めます（0〜16777215、既定は 1。CPU Particle と同じ）。
* エフェクトのインスタンスは、それぞれ自分の **インスタンスシード** をシステムの Seed に混ぜます。CPU でも GPU でも同じで（Effect Graph と Emission の Random ノードの Seed にも混ぜます）、インスタンスごとに見た目がばらつきます。インスタンスシードが同じなら結果も同じで、CPU と GPU のパーティクルは同じ乱数を引きます。置いたエフェクトのインスタンスシードはゲームが決めます。Unity と Unreal の Spawnable コンポーネントの **Seed**（Blueprint では **Set Seed**）、Godot の `LiberaFxEffect` の `seed` です（既定は 0）。再生の前に決めてください。生成されたインスタンスは、それぞれ安定したシードを持ちます。
* **固定シード**（エフェクトのインスペクター、MCP の `libera_fixed_seed`）：すべてのインスタンスがこのシードを使います。デモや比べるときに使います。既定はオフです。
* CPU の Random ノードの **ノードシード**（0〜65535）は、そのノード専用の乱数列を選びます。ノードシードだけが違う 2 つのノードは、違う値を引きます。GPU では `random(seed, sampleIndex, nodeSeed * 65536u)` が同じ値になります。
* `random(seed)`、`random(seed, sampleIndex)`、`random(seed, sampleIndex, stream)` は整数（`uint`）を取ります。省いた入力は 0 です。値は 0 以上 1 未満です。
* エミッターの形、Point Set のサンプル、レンダラーのパーティクルの乱数（Render Particle の **Seed**、Particle Points の UV0.y）も同じ決まりに従います。
* 乱数のあとの計算は、浮動小数の丸めでわずかに違うことがあります（GPU は 32 ビット、CPU は一部 64 ビットで計算します）。

### 行列

**Emitter State Input** は **Emitter Matrix** と **Delta Matrix** を行列のピンで出します。名前も値も CPU の Emitter Input と同じです。Delta Matrix は前のステップからの Emitter Matrix の変化（最初のステップは単位行列）で、**Emitter Delta Position** はその移動量です。不連続のピンには Owner Discontinuity の **Delta Matrix** もあります。行列のピンをつなげるのは次の演算だけです。

* **Decompose Transform**: 出力をインスペクターで選びます。**Position**・**Rotation（度）**（X ロール、Y ピッチ、Z ヨー）・**Scale**（鏡像は X が負）・**Valid**・**Rotation（Quaternion XYZW）**。CPU のノードと同じ値になります。移動・回転・拡大縮小で表せない行列（せん断や透視）では 0、単位 Quaternion、Valid 0 になります。
* **Transform Point**（行列全体で点を動かす）と **Transform Direction**（回転と拡大縮小だけ）。

つないでいない行列の入力は単位行列です。テキストでは `decompose("quaternion", emitterMatrix)`、`transformPoint(emitterDeltaMatrix, @Position)`、`matrix(16 個の数, 行の順)` と書きます。同じ Decompose Transform は GPU レンダラーの [Render Graph](render-graph.md) でも使えます。

弱いハードウェアで処理を減らすには、**Scalability**（品質ティアごとに 1 つの値）を置くか、**品質ティア** のユニフォームを読みます。どちらもゲームの品質設定にその場で追従します。[品質とプラットフォームの上限](scalability.md#in-gpu-particles) を参照してください。

## コンパイル・出力・エンジン上での確認

**コンパイル** を実行して診断を解消し、CPU のエフェクトと同じ `.lfxp` パッケージとして出力します。コンパイルが成功しても GPU で動いたことにはなりません。エンジンでパッケージを再生し、動きと見た目を確認してください。エンジン SDK は同じリリースのものを使います。[接続からゲームでの再生まで](production-workflow.md)を参照してください。

セルの切り出し・コマの配置・適用の手順は [Sprite Animation](sprite-animation.md)を参照してください。

## 次に進む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。
