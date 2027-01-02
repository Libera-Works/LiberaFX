---
layout: bilingual
title: Particles
lang: ja
translation_url: /cpu-particles/
---

# Particles

> **対象：** エフェクトアーティスト・デザイナー向け — 1 枚の **Particle** カードで、CPU と GPU のどちらでも粒の発生・動き・見た目を作ります。

**Particle** カードでは、グラフノードでパーティクルの初期位置・動き・寿命・見た目を作れます。インスペクター先頭の **動かす場所**（Runs on）で **CPU**（既定）または **GPU** を選びます。切り替えても変わるのはこの設定だけで、グラフ・線・レンダラーはすべてそのまま残ります（[Particles on the GPU](gpu-particles.md)）。キャンバスの追加メニューにある **CPU Particle を追加** と **GPU Particle を追加** は、どちらも同じ **Particle** カードを置きます。ダブルクリックして Flow を開き、上から **Emission → 生成 → 更新 → Connect → 描画** の順にカードを進めます。

手順を追って作るなら、まず[最初の噴水を作る](first-fountain.md)から始めてください。このページでは各ステージと変更できる設定を説明します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## エディターの画面を順に見る

**動かす場所** を **CPU** にした **Particle** のエディター画面です。画像をクリックすると、ピンやインスペクターの項目を原寸で確認できます。

### 1. 親グラフ：パーティクルを置く

**Particle** を選ぶと、インスペクターで **動かす場所**（CPU / GPU）・**パーティクル上限**・**シード**・**Signal キューのサイズ**（CPU で動かすとき、1 ステップにパーティクルへ入る Signal の数）・**World Field に書き込む** を設定できます。ピンには **Emitter 行列**（Emitter Matrix）（Emitter の位置）と **描画行列**（Draw Matrix）（描く位置）をつなぎます。どちらもつながないとワールド原点です。エフェクトを再生するオブジェクトから出すには **親の行列 → Emitter 行列** をつなぎます（[エフェクトをワールドに置く](authoring.md#world-placement)）。生まれる数は、ここではなく Emission ステージで決めます。

[![Particle カードを置いた親グラフとインスペクター](../images/editor/cpu-particles-root-ja.png)](../images/editor/cpu-particles-root-ja.png)

### 2. Particle の中：Flow

パーティクルをダブルクリックすると Flow が開きます。各カードから、そのステージのグラフや設定を開きます。ステージの順番は固定で、中は自由にノードをつなげます。**Connect** は最初は空です。**+ 追加** で、[Topology と Constraint のカード](constraints.md#connect)を好きな順番に置けます。

[![Emission・生成・更新・Connect のステージと、フレームバッファーの描画が並ぶ CPU Particle の Flow](../images/editor/cpu-particles-stages-ja.png)](../images/editor/cpu-particles-stages-ja.png)

### 3. 生成：生まれたときに一度だけ値を決める

生成ステージは、パーティクルが生まれたときに一度だけ実行されます。新しいパーティクルは Emitter の位置から `(0, 2.5, 0)` の速度で上へ進み、1.5 秒生き、大きさは 0.16 × 0.16 です。値を変えたり、形状やランダム値に置き換えたりして、**パーティクルステージ出力** につなぎます。

[![Particle Stage Output を選んだ生成グラフ](../images/editor/cpu-particles-spawn-ja.png)](../images/editor/cpu-particles-spawn-ja.png)

### 4. 更新：生きているパーティクルを動かす

更新ステージは、生きているすべてのパーティクルにシミュレーションの各ステップで実行されます。最初のグラフでは **移動積分** で重力（Y に `-9.81`）をかけています。**移動積分** の前に **Gravity Force**・**Drag**・**Vortex Force**・**Noise Force**・**Radial Velocity** を足すと、計算ノードを自分で組まずに動きを作れます。

**Noise Force** は、時間とともに流れるカールノイズに沿って速度を押します。パーティクルは渦を巻き、一か所に溜まりません。**Strength**（カールノイズの長さはだいたい 0.5 なので、押す強さは Strength のおよそ半分の m/s²）、**Frequency**（1 m あたりの渦の細かさ）、**Flow Speed**（模様が流れる速さ）、**Octaves**（1〜8。増やすと細かい揺らぎが加わる）、**Seed** を設定します。ノイズを自分で組むときは、**ノイズ** グループの **グラディエント ノイズ**（-1〜1）・**FBM**（-1〜1）・**タービュランス**（0〜1）・**カールノイズ**（ベクトル）を使います。入力は Position・Seed・Octaves・Gain です。CPU でも GPU でも同じ式・同じ数値を使うので、同じ位置ならどちらも同じ値になります。サンプル **ReferenceFire** と **ReferenceSmoke** は Update でカールノイズを使っています。

[![移動積分とインスペクターが表示された更新グラフ](../images/editor/cpu-particles-update-ja.png)](../images/editor/cpu-particles-update-ja.png)

<a id="5-renderers-choose-how-particles-look"></a>
### 5. 描画：見た目を選ぶ

描画（Renderer）のカードは最後に並びます。**+ Renderer を追加** で増やします。カードを右クリックすると、順番の入れ替えと **削除** ができます。

| Renderer | 描くもの |
|---|---|
| **Sprite Renderer** | パーティクルごとの四角形。Material ピンのマテリアル（Engine Material または Procedural Material。なければ、パーティクルの色の無地の四角をアルファ合成）で描きます。合成のしかたはマテリアルが決めます。光らせるには、合成方式を **加算（Additive）** にした Procedural Material をつなぎます。インスペクターで **描画倍率**（Draw scale）・**フレームブレンド** を設定します。シーンと交わる所やカメラに近い所をぼかすには、Procedural Material の **深度フェード** と **カメラフェード** を使います（[ソフトパーティクル](procedural-resources.md#soft-particles)）。[Sprite エディター](sprite-animation.md)のアニメーションは、マテリアルが再生します。 |
| **Model Renderer** | パーティクルごとのモデル。Model ピンに Engine Model か Procedural Model をつなぎます。Material ピンにマテリアルをつなぐと、モデル自身のマテリアルを置き換えます。 |
| **Metaball Renderer** | 生存しているパーティクルを Marching Cubes で 1 つの滑らかな 3D メッシュとして描画します。インスペクターで **Iso Level**・**Voxel Size**・**Max Grid Resolution** を設定でき、Material ピンにマテリアルをつなげます。パーティクルの色は頂点カラーとしてブレンドされます。 |
| **Decal Renderer** | 生きているパーティクルごとに 1 枚のデカールを、箱の中の地面や壁に投影します（焦げ跡・足跡）。インスペクターで **最大の角度** を設定し、エンジンのデカール用に作った Engine Material をつなぎます。[デカールのレンダラー](decal-renderer.md)を参照してください。 |
| **Light Renderer** | 生きているパーティクルが、それぞれまわりのシーンを照らします（影は出ません）。位置・色・明るさ・半径は Render Graph で決めます。マテリアルはありません。[Light のレンダラー](light-renderer.md)を参照してください。 |
| **Radial Blur Renderer** | 生きているパーティクルを中心に、届く距離まで景色を放射状にぼかします。強さ・届く距離・長さなどは Render Graph で決めます。マテリアルは要りません。[Radial Blur](draw.md#radial-blur)を参照。 |
| **Ribbon Renderer** | パーティクルの ◆ Topology に沿ったリボン。Material ピンのマテリアル（Engine Material か Procedural Material。なければ組み込みの頂点カラーのリボン）で描きます。[パーティクルをリボンで描く](#draw-particles-as-a-ribbon)を参照。 |

どのカードも、マテリアル（Model のカードはモデルも）を **Particle** カードのピン（*カード名: Material*、*カード名: Model*）で受けます。どのピンにも両方の種類をつなげます。Engine Material と Procedural Material、Engine Model と Procedural Model です。どちらのマテリアルも、どちらのモデルにも使えます。Procedural Material は Engine Model のすべてのスロットを、モデル自身のマテリアルの代わりに描きます。Procedural Model のスロットは 0 の 1 つだけです（Decal のカードだけはデカール用の Engine Material のみ）。カードにはテクスチャのピンも設定もなく、テクスチャはマテリアルを通してだけ届きます。カードに Procedural Material をつなぐと、カードのインスペクターに **パーティクルの値 → マテリアル** が出て、パーティクルの値をマテリアルの **ParticleParam** 入力に渡せます（Metaball のカードにはありません）。

Sprite・Model・Metaball のカードの **グラフを編集** で、そのレンダラーの [Render Graph](render-graph.md) が開きます。Render Graph はカメラや表面に対して各パーティクルをどう置くかを決めます。Sprite の既定グラフはカメラを向き、Model の既定グラフは Draw Matrix に従います。Render Graph の色はインスタンスごとのカスタムデータ（Metaball では頂点カラー）としてマテリアルに渡るので、それを読むマテリアルならパーティクルごとに色を付けられます。

描画のカードは **Target** カードの下に並びます。**ターゲット: フレームバッファー** は先頭に並び、画面に描きます。新しいパーティクルはこのターゲットで始まりますが、ほかのターゲットと同じく削除できます（ターゲットがなければ何も描きません）。**+ ターゲットを追加** で、**Distortion** などの Render Texture スロットの下にレンダラーを置くと、ポストプロセス（陽炎・衝撃波）のためにマテリアルの RGBA をスロットへ書きます。Target カードごとの **+ Renderer を追加** には、そのターゲットに置けるレンダラーだけが出てきます。[Render Target](render-targets.md)を参照してください。

[![CPU Flow で Sprite の描画を選んだ画面](../images/editor/cpu-particles-draw-ja.png)](../images/editor/cpu-particles-draw-ja.png)

エンジンは 1 つの描画のパーティクルをまとめて描きます。パーティクルごとにシーンのオブジェクトは作りません。

<a id="emission-host-graph"></a>

## Emission：生まれる数を決める

**Emission** カードからは、CPU と GPU のパーティクルで共通のグラフを開きます。新しいパーティクルには次のノードが入っています。

- **連続放出 Emitter**：1 秒あたりの数。端数は持ち越されるので、毎秒 2.5 なら 2 秒ごとに 5 個です。**続く時間（秒）** を入れると、エフェクトか Spawnable Group の開始からその時間で終わります。0 なら終わりません。
- **Initial Burst**：Emitter の開始時に **Emission Start** から一度だけ発火する **Burst**。
- **Spawn requests**：パーティクルにいくつ作るかを伝える出力。

生まれる数を決めるのは Emission だけで、CPU と GPU のパーティクルで同じです。スクリプトやツールが Emission グラフなしで作ったパーティクルは、エフェクトを開くときと書き出すときに既定の Emission を受け取ります。中身はそのパーティクルに保存されていた放出レートと Initial Burst から作るので、エンジンでもエディタと同じように再生されます。

このグラフで使えるほかのノード：

- **Burst**：Signal を受け取るたびに **Count** を足します。[1 つの Signal で何回も出す](#burst-times) も見てください。
- **Emitter Context**：Emitter の現在と前回の変換・時刻。動く Emitter の軌跡に沿って出すときなどに使います。
- **Previous Value**：前回のシミュレーションステップの値を覚えます。
- **Group Input**：ここに置いた Group Input は、外側の **Particle** カードの入力ピンになります。Group Input Signal と **Burst** を使うと、親グラフからバーストを発火できます。

### 1 つの Signal で何回も出す {#burst-times}

**Burst** カードには、時間を決める数が 3 つあります。

| 数 | 意味 |
| --- | --- |
| **遅延（秒）** | Signal が来てから最初の Burst までの時間です。 |
| **回数** | Signal 1 つで出す Burst の数です。1 から 1000 まで。 |
| **間隔（秒）** | 次の Burst までの時間です。 |

3 連射の銃なら、Count を 1、回数を 3、間隔を 0.08 にします。次の Signal が来ると新しい列が始まり、前の列も最後まで続きます。

- 粒の数は、どのフレームレートでも、一時停止をはさんでも、固定ステップでも同じです。長いフレームの中の Burst は、エフェクトが次に計算する瞬間に生まれます。次の Burst の時刻か、フレームの終わりです。だから粒の年齢は、Burst の時刻から数えるより小さいことがあります。差は 1 フレームより短い時間です。
- 自動で終わるエフェクトは、最後の Burst と、連続放出 Emitter の続く時間が終わるのを待ちます。

<a id="births-along-the-way"></a>

### 動く Emitter の道に沿った発生

速い剣や弾は、1 フレームで大きく動きます。**Emitter Rate** のパーティクルは、その道に沿って 1 つずつ順に生まれます。だから軌跡は、どのフレームレートでも均等です。どのパーティクルも、生まれた瞬間の **Emitter 行列** の位置と向きを受け取り、そこからの時間だけ動いて年を取っています。

* Emitter が **止まっている** ときは、1 フレームに 2 つ以上生まれると、フレームの時間の中で発生をずらします。ずらさないと、長いフレームの粒が一度に現れて一度に消えます。生まれる場所は同じで、年齢だけが違います。
* **Burst** は 1 つの瞬間のものです。そのパーティクルはまとまったままです。
* 最初のステップ、止まったあと（**オフのとき：止める** または予算）の最初のステップ、持ち主がテレポートしたフレームでは、広げません。そのフレームで生まれたパーティクルは、**速度の継承** による速度も受け取りません。
* エフェクトが止まっている間（一時停止、時間の倍率 0、0 秒のフレーム）に持ち主が動いた道にも、広げません。<a id="births-after-an-engine-pause"></a>エンジン全体が一時停止して、エフェクトに 1 フレームも届かないときは、LIBERA FX から一時停止が見えません。その間にゲームが持ち主を動かすなら、エフェクトも一時停止して後で再開するか、動きを [Owner Discontinuity](game-io.md#owner-discontinuity-cuts-switches-teleports) として伝えてください。
* 発生は **Emitter 行列** のピンに従います。つながっていないとき、または Spawn が使っていないときは、止まっている Emitter として扱います。
* 位置はフレームからフレームへまっすぐ進み、回転は均等に回ります。グラフが行列を一度に大きく動かしたとき（はじめに戻るカーブなど）は、その間の道の上に生まれます。
* いちばん新しい粒は、Emitter より最大で 1 回の発生の間隔（1 / Rate 秒）だけ後ろにあります。粒をつなぐリボンは、そこで終わります。刃まで届かせるには、Rate を高くするか、サンプル **SwordTrail** のように 1 フレームに 1 粒にして、この設定を外します。
* Emitter が速く回ると、広げた粒をつなぐリボンには角ができます。フレームの間の道がまっすぐだからです。丸い軌跡にするには、この設定を外して 1 フレームに 1 粒にし、Topology Graph に **Interpolate** ノードを置きます。
* **パーティクル上限** がいっぱいのときは、そのフレームの最後のほうに生まれる粒が捨てられます。だから軌跡は Emitter の後ろで終わります。上限を上げてください。

止めるには、**Particle** カードを選び、Inspector の **発生をばらけさせる** を外します。すると 1 フレームに生まれる粒は、すべてフレームの終わりに Emitter がある場所に、同じ年齢で出ます。

<a id="continuous-or-burst"></a>

### 連続・一度だけ・Signal ごと

同梱サンプルの放出は、次の 3 通りのどれかで、どれも Emission グラフの中で決めています。

| したいこと | Emission での設定 | サンプル |
| --- | --- | --- |
| 途切れずに出し続ける | **連続放出 Emitter** を 0 より大きくし、**Initial Burst** の Count は 0 のままにします。 | `CpuFountain`（毎秒 300 個） |
| パーティクルの開始時に一度だけまとめて出す | **Emission Start → Then →** **Initial Burst** の **Emit** で、Count に出したい数を入れます。**連続放出 Emitter** は 0 です。 | `CpuRadial`（一度に 256 個） |
| 何かが起きるたびに出す | **Group Input（Signal）** と **Burst**（Count は別に設定）を足してつなぎます。パーティクルにピンができるので、親グラフの Signal（**開始時（On Start）**、**遅延**、**入力 Signal**、Event モードの **数値比較** など）をつなぎます。 | `CameraSnowFollow`（持ち主が遠くへ跳ぶと雪を補充） |

パーティクルの開始時に出す分は **Initial Burst** に入れます。Effect Graph の **開始時（On Start）** を Burst のピンにつなぐ形にはしません。Effect Graph の **開始時（On Start）→ Then** は、Spawnable Group などもっと大きな部分を始めたり順番を付けたりするのに使います（[花火サンプル](fireworks.md) を参照）。

Emission グラフが連続放出 Emitter と Initial Burst だけなら、パーティクルはもう出すものがないと分かります。**連続放出 Emitter** が 0 か、**続く時間** があれば、粒が消えたあとエフェクトは[自動で終われます](signals-and-lifecycle.md#how-an-effect-ends)。それ以外の Emission グラフ（Burst のピンがあるものなど）は、まだ出すかもしれないと扱われるので、それを持つエフェクトのルートは自動では終わりません。寿命を付けた Spawnable Group に入れるか、ゲームから終わらせます。

### 開始時からパーティクルがある状態にする（Warmup） {#warmup}

パーティクルは、何もない状態から始まります。毎秒 30 個で寿命 2 秒なら、60 個がそろうのは 2 秒後です。最初からそろえておくには、ルートの何もない所をクリックし、インスペクターで **Effect Warmup** を設定します。**Warmup time (s)** は、最初の絵を出す前に、エフェクトを何秒ぶん先に計算するかです。目安は、エフェクトの中でいちばん長い **寿命** です。一定の量を出し続けるなら、それより長くしても見た目は変わらず、始まるときの計算が増えるだけです。

Warmup はエフェクト全体の設定です。パーティクルごとの設定はなく、流体は対象になりません。プレイヤーの前で火をつける、投げるといったエフェクトには要りません。[Effect Warmup](time-and-determinism.md#effect-warmup) を見てください。

## 放出の形を作る

生成・更新ステージでは次のノードを使えます。

* **形状から放出**（Emit from Shape）：Attribute Graph の形状の内側・表面・縁のランダムな点。外向きの **Normal** も出るので、放射状の速度や向きにそのまま使えます。**新規: 球**・**新規: 箱**・**新規: 円** で形状も一度に作れます。新しい円は地面に寝ていて、**向き** で向きを変えられます。[形状から放出](point-sets.md#emit-from-shape) を参照してください。
* **単位球内の乱数**（Random In Sphere）：形状を使わないランダムな向きと長さ。四方に広がる速度に使います。速さを掛けてください。
* **Emitter 入力**（Emitter Input）：**Emitter 行列**・**Delta Matrix**・**エフェクト時間**（Effect Time）・**Seed**・**Rate**・**Capacity**。
* **Point Set Sample** と **Read Point Attributes**：Attribute Graph で名前を付けた **Procedural Model**（Procedural Model）上の点。[Procedural Mesh から放出する](#emit-from-a-procedural-mesh-point-sets)を参照。
* **標準モジュール**：**Normalize Age**・**Drag**・**Gravity Force**・**Vortex Force**・**Noise Force**・**Radial Velocity**・**Follow Emitter**。**移動積分** と組み合わせて使います。Spawn の開始位置には **Sphere / Box / Torus / Cone Location** と **Mesh Shell** を使います。よく使うモジュールの並び（Initialize Particle、Add Velocity、Size / Color over Life など）は [標準モジュール](#standard-modules) を参照してください。

パーティクルはそれぞれ、**Particle** カードの **シード** とパーティクル ID から作った自分の **シード** を持つので、同じグラフとシードなら再生のたびに同じ結果になります。Spawn や Update に置いた Random ノードはつなぐ必要がありません。つながっていない Seed はパーティクルのシードになり、Sample Index もノードごとに決まります（[シード付き乱数](quaternion-random.md#unconnected-seed)）。すべてのパーティクルで同じ値にしたいときは、Seed に定数をつなぎます。同じ Seed で同じ順番に生まれた GPU のパーティクルも、同じ乱数を引きます（[GPU の乱数](gpu-particles.md#random)）。エフェクトのインスタンスはそれぞれ自分のインスタンスシードもシードに混ぜるので、置いたものや生成されたものは見た目がばらつきます。インスタンスシードが同じなら、同じ結果になります（[同じ見た目をくり返す、毎回変える](time-and-determinism.md#seeds)）。Random ノードの **ノードシード** を変えると、そのノード専用の乱数列になります（[ノードシード](quaternion-random.md#node-seed) を見てください）。

動く Emitter にパーティクルを追従させるには、**Particle → Emitter 行列** に変換をつなぎ、更新ステージで **Follow Emitter** モジュールを使います（**Emitter 入力 → Delta Matrix** を自分でつないでも構いません）。最初のステップ、止まったあと（**オフのとき：止める** または予算）の最初のステップ、Emitter Matrix が未接続のときは動きません。エフェクトが止まっている（フリーズ）あいだに Emitter が離れた場所へ動いたときは、次の最初のステップで粒は追従しますが、新しい粒の **Inherit Velocity** にはその移動は入りません。固定ステップで、長いフレームの時間の一部が飛ばされたときは（**1 フレームの最大ステップ数**）、Emitter の実際の速度が入ります。新しい粒の最初の Update には、その粒が生まれてから Emitter が動いた分だけが届きます。**Burst** の粒では 0 です。

生成・更新ステージの中では：

* Position などの読み取りノードは、ステージ開始時の値を返します。同じステージで先に書いた値は返しません。
* **パーティクルステージ入力** の **Age** は粒自身の年齢（秒）です。**Time** はエフェクト（Spawnable の中ではそのインスタンス）の時間で、どの粒でも同じ値です。線のない F-Curve もこの時間に従います。[時間](signals-and-lifecycle.md#time) を参照してください。
* 同じカードの **Step Delta** はシミュレーションのステップ時間（生まれた瞬間は 0）です。**Frame Delta** はゲームのフレーム時間です。
* 年齢が寿命に達したパーティクルは消えます。ただし、[残す](#stay) こともできます。

<a id="stay"></a>

### 残るパーティクル

開いてからそのまま立っている光、文字、シールドなどには、**Particle** カードを選び、Inspector の **寿命が来たら** を **エフェクトの終わりまで残る** にします。粒の寿命には、開くまでの長さ（たとえば 2 秒）を入れ、いつものように年齢や over Life のモジュールで形を作ります。100 万秒のような寿命はいりません。

* **年齢が止まる所（× 寿命）** で、止まる場所を決めます。既定の 1 では、寿命の終わりの見た目のまま残ります。年齢はここで止まります。終わらない動きには Time を使います。
* 0.7 のように小さくすると、残りの寿命がお別れの部分になります。エフェクトが終わるとき、年齢はそこから進み、寿命の終わりで粒が消えます。1 では残りがないので、すぐに消えます。
* 「エフェクトの終わり」は、**Finish**、**寿命** ノード、または粒が入っている Spawnable インスタンスの終わりです。**Stop** はすべてをすぐに消します。Spawnable Group の中の GPU パーティクルは、インスタンスと一緒に消えます。
* 粒が残っている間、**アイドル時に自動終了** はエフェクトを終わらせません。

<a id="standard-modules"></a>

### 粒ごとの揺れと、みんな同じ風 {#sway-and-wind}

雪、花びら、ほこり、火の粉には、2 つの動きが要ります。粒はそれぞれの速さで揺れ、風はすべての粒に同じように吹きます。

**揺れ** は、**更新** に置く [コード](code-node.md) ノード 1 つです。

```text
Amount : input Scalar = 0.45
own   = particle.read()
aside = own.age * randomScalar(sampleIndex: 11, min: 1.1, max: 2.4) + randomScalar(sampleIndex: 12, max: 6.283)
front = own.age * randomScalar(sampleIndex: 13, min: 0.9, max: 2) + randomScalar(sampleIndex: 14, max: 6.283)
output Sway = vector3(sin(aside), 0, sin(front) * 0.7) * Amount
```

乱数ノードは、同じ粒に一生同じ数を返します。だから、揺れる速さも始まりも粒ごとに違います。**Amount** は、いちばん速いときの速さ（メートル毎秒）です。

**風** は、パーティクルの外、**エフェクトグラフ** に置くコードノード 1 つです。

```text
now = time()
output Wind = vector3(0.42 + 0.28 * sin(now * 0.8), 0, 0)
```

1. **更新** に **パーティクル Vector3 入力** を足し、名前を `Wind` にします。**パーティクル** カードに同じ名前のピンができます。
2. 風を当てたいすべてのパーティクルカードの、このピンに風をつなぎます。これで、風を変える場所は 1 か所です。
3. **更新** で **Velocity** ＋ **Sway** ＋ `Wind` を足し、**移動積分** の **Velocity** につなぎます。足した値を粒の Velocity に書き戻さないでください。風がステップごとに積み重なってしまいます。

サンプル `WeatherSnow` がこの作りです。渦を巻く風や、場所で違う風には、[Field](field.md) か **ノイズフォース** モジュールを使います。

### 同じ粒を、奥行きちがいの層で出す {#layers}

雨、雪、ほこりは、手前に大きな粒を少し、奥に小さな粒をたくさん出すと、奥行きが出ます。パーティクルカードを 3 つ作る必要はありません。粒が生まれるときに、自分の層を選ばせます。**生成** に置いた次のコードノードが、層の表になります。

```text
Place : input Vector3 = (0, 0, 0)
at    = breakVector3(Place)
pick  = randomScalar(sampleIndex: 21)
near  = pick < 0.04
mid   = pick < 0.32
//      near          middle       far
wide  = near ? 6    : mid ? 14   : 40
deep  = near ? -6   : mid ? 0    : 12
big   = near ? 0.16 : mid ? 0.09 : 0.06
clear = near ? 0.9  : mid ? 0.8  : 0.4
output Position = vector3(at.x * wide, at.y * 7, at.z * 5 + deep)
output Size     = vector2(big, big)
output Color    = vector4ToColor(vector4(0.9, 0.95, 1, clear))
```

1. **Place** に、−0.5 から 0.5 までのランダムな位置をつなぎます。**3D ベクトル乱数** でできます。
2. **Position** を粒に、**Size** と **Color** を **パーティクルの初期化** につなぎます。
3. Emission の **レート** は、全部の層を足した数にします。**pick** と比べる数が、層の割合です。ここでは手前が 4 %、中ほどが 28 %、奥が 68 % です。

速さなど、層ごとに変えたい値が増えたら、1 行足します。カードもマテリアルも更新グラフも 1 つなので、直すのも 1 か所です。

**層ごとにマテリアルや更新を変えたいときは、** エフェクトグラフを右クリックして空の Graph Group を作り、その中にパーティクルカードを置きます。違う所をグループのピンにして、[ライブラリに保存](groups.md#reuse-it-in-other-effects) します。それを層の数だけ置きます。ライブラリのグループを直したら、**競合のない Group をすべて更新** で全部に反映されます。

## 標準モジュール：よく使うモジュールの並び

たいていの層は、同じいくつかの手順でできています。それらは標準モジュール（ふつうのノードでできたロックされた Graph Group。[グループ](groups.md) を参照）として用意されています。ノード一覧から入れて、パーティクルの値（Position・Velocity・Life・Delta）をつなぎ、**設定** はインスペクターで変えます（Group のインスタンスの値なので、定数のノードはいりません）。**Alpha Curve** などのカーブも同じように編集します。

| ステージ | モジュール | すること |
| --- | --- | --- |
| Spawn | **パーティクルの初期化**（Initialize Particle） | Life（Min〜Max の乱数）、Size ×（1 ± Size Random）、Color、Rotation の乱数（度で入力、ラジアンで出力）、Inverse Mass をまとめて作り、パーティクルステージ出力 につなげます |
| Spawn | **速度を足す**（Add Velocity） | Direction のまわりのコーン（Cone Angle は度）の中のランダムな向きに、Speed Min〜Max の速さ |
| Spawn | **点から速度を足す**（Add Velocity from Point） | Point から離れる向きにランダムな速さ（負の速さで Point に向かいます） |
| Spawn | **速度の継承**（Inherit Velocity） | エミッターの速度 × Amount を足します（Delta Matrix と Delta Time から求めます） |
| Update | **寿命でサイズ**（Size over Life） | Size × Initialize Particle と同じばらつき × Lerp(Start Scale, End Scale) × Scale Curve。毎ステップ計算し直します |
| Update | **寿命で色**（Color over Life） | Start Color から End Color へ。間に 14 個まで **色のキー** を置けます（[色のグラデーション](scalar-math-nodes.md#color-ramp)）。アルファは Fade In / Fade Out（寿命の割合）と Alpha Curve |
| Update | **寿命でアルファ**（Alpha over Life） | RGB はそのまま、アルファ = Opacity × フェード × Alpha Curve |
| Update | **寿命で速度**（Velocity over Life） | Velocity には残らない追加の速度（Start → End）で Position を動かします |
| Update | **寿命で回転**（Rotation over Life） / **回転の速さ**（Rotation Rate） | Rotation を Start から End（度）へ、または毎秒 Rate ± Rate Random 度で回します |
| Update | **速さでサイズ**（Size by Speed） / **速さで色**（Color by Speed） | Speed Min から Speed Max の速さで、サイズの倍率や色を変えます |
| Update | **速度の制限**（Limit Velocity） | 速さを Max Speed 以下にします（Dampen 1 ですぐに抑えます） |
| Update | **点への引力**（Point Attraction Force） | Point の方へ Strength（m/s²）で引き寄せます。Radius が 0 より大きいと Radius で 0 になります |
| Update | **球の中で消す**（Kill in Sphere） / **箱の中で消す**（Kill in Box） | 範囲の中（Invert 1 なら外）で Life を 0 にして消します |
| Update | **水に入ったら消す**（End in Water） | Fluid 3D の水の中に入ると Life を 0 にして消します。水を読む World Field の **Density** をつなぎます。[水のしぶき](point-sets.md#spray-of-water) を参照 |
| Update | **水面に浮かべる**（Stay on Water） | パーティクルを水に浮かべます。Fluid 3D の水と一緒に流れ、水面へ上がるか下がるかします。水を読む World Field の **Velocity** と **Density** をつなぎます。[水の泡](point-sets.md#foam-of-water) を参照 |
| Emission | **距離で発生**（Spawn per Unit Distance） | エミッターが 1 m 動くごとに Per Metre 個（1 秒に最大 Max Rate 個）。Emitted Total を Spawn requests に足します |
| Render Graph | **カメラ方向へずらす**（Camera Offset） | 描く Position をカメラの方へずらします。[Render Graph](render-graph.md) を参照 |
| Update | **高さを保つ**（Keep Height） | 速度から上下の分を抜きます。低く広がる煙に使い、力のあとに置きます |
| Render Graph | **距離で消す**（Fade by Distance） | 点からの距離で薄くし、縮めます。Full At ではそのまま、Gone At で消えます |
| Render Graph | **またたき**（Twinkle） | アルファが下がって戻ります。時期は粒ごとにずれます |
| Render Graph | **地面に寝かせる**（Flat on Ground）、**速さで伸ばす**（Stretch by Speed）、**モデルを対象に向ける**（Model Look At） | スプライトやモデルの向き。[向き](render-graph.md#which-way-it-faces) を参照 |
| どこでも | **1 つずつ順番に**（One by One） | Number ごとに遅れて始まる 0〜1 の Amount。[1 つずつ順番に](one-by-one.md) を参照 |

パーティクルのシード・Age・Life を読むモジュール（Initialize Particle、Add Velocity、寿命で変えるモジュール）は、CPU と GPU のどちらでも Spawn や Update で使えます。乱数は Sample Index 1000 以上を使うので、自分で置いた Random ノードと同じ値にはなりません。速いほど長く伸びる筋には、スプライトの Render Graph のプリセット **速さで伸ばす** を使います。`Reference*` のサンプルはこれらのモジュールで作っていて、1 層が 15 ノードほどです。[Particles on the GPU](gpu-particles.md#gpu-standard-modules) も参照してください。

<a id="emit-from-a-procedural-mesh-point-sets"></a>

## Procedural Mesh から放出する（Point Set）

パーティクルは **Procedural Model** の表面から出せます。エンジンのメッシュを取り込まずに、Emitter の形をエディターの中だけで作れます。モデルは **Point Set** になります。Point Set は、モデルの点と、各点が持つ値（位置・法線・UV・色）の集まりです。Effect Graph は Point Set を名前で使います。

1. ドキュメントの最初の画面で、**Attribute Graph** カードの **グラフを編集** を選びます。
2. **Procedural Model** と **Point Set Output** を置きます。モデルの形（たとえば Sphere）を選び、**Point Set Output → ソース** につなぎます。Point Set に名前（たとえば `Sphere`）を付けます。
3. ルートに戻って **Effect Graph** を開き、**Particle → 生成** を開きます。
4. **Point Set Sample** を置き、設定の **Point Set** で `Sphere` を選びます。パーティクルごとに表面の場所を 1 つ選び、**Location** として出力します。
5. Location を **Read Point Attributes** につなぎます。**位置** をパーティクルの位置に、**法線** に速さを掛けたものを速度につなぎます。
6. エフェクトを再生します。新しいパーティクルが形の上に現れ、外へ進みます。

`CpuMeshSurface` サンプルにこの接続があります。

* **選び方:** 表面は三角形を面積に比例して選び、その上の点を一様に選びます。頂点は頂点を選びます。**番号** を 0 以上にすると、乱数ではなくその三角形か頂点を選びます。点と三角形の数は **Point Set Info** で分かります。
* **UV0 と色** は同じ場所で読みます。色はメッシュの頂点色で、テクスチャではありません。
* **空間:** 位置と法線はモデル自身の空間です。**Emitter 入力 → Matrix** で動かします（サンプルは Transform Point を使っています）。
* **あとで読み直す:** 生成ステージで Location を **パーティクルステージ出力 → Location**（詳細のピン）につなぎます。更新ステージでは **パーティクルステージ入力 → Location** で同じ Location が返るので、モデルが変わっても同じ表面上の点を追えます。
* **保存せずに同じ場所を使う:** **乱数の系列** が同じなら、生成と更新で同じ場所になります。

モデルが時間で変わると、Read Point Attributes は保存した場所にある、その時点の形の値を返します。GPU パーティクルも同じ方法で Point Set を読みます。**Engine Mesh** と **Skeletal Mesh** はエンジンのメッシュを使います。これらと Field・Topology のルートは、5 分でできる [Point Set のチュートリアル](point-sets.md)で説明しています。

## 値を出し入れする

生成・更新ステージの中に、名前を付けた **パーティクル入力**（Particle Input）と **パーティクル出力**（Particle Output）を置くと、**Particle** カードのピンになります。[型](groups.md#input-type)は最初につないだ線で決まります。自分で選ぶこともできます（Scalar・Bool・Vector 3・Vector 4・Signal）。

* **生成** の入力は各パーティクルが生まれたときに、**更新** の入力は毎ステップ読まれます。**動かす場所** が **GPU** のときは、エフェクトグラフから最大 22 個の数値を渡せます（[Particles on the GPU](gpu-particles.md)）。
* **パーティクル Signal 入力**（Particle Input Signal）と **パーティクル出力** は CPU 専用です。親グラフからの Signal は、次のステップですべてのパーティクルに届きます。
* **Particle Output** はパーティクルごとに値を送ります。多くのパーティクルが 1 つの出力に書く場合は、一番新しいパーティクルの値が残ります。

パーティクル 1 つずつの出来事をゲームで受け取ることもできます。**パーティクル Signal 出力** をグラフの出力 Signal につなぎます（CPU 専用）。[パーティクルから送る Signal](game-io.md#particle-signals) を参照してください。

## 近くのパーティクルに反応する

生成・更新ステージに **近傍のパーティクル** を置くと、同じ **Particle** カードのほかのパーティクルに反応できます。たとえば、群れから煙を押し出したり、固まった火花を薄くしたりできます。**Radius** を決めて、出力を使います。

* **Count** と **Found**：Radius より近いほかのパーティクルの数。
* **Nearest ID** と **Nearest Distance**：一番近いパーティクル。Nearest ID を **ID 指定でパーティクルを読み取る** につなぐと、その値を読めます。近くに誰もいなければ Nearest ID は 0、Nearest Distance は Radius です。
* **Center**：近くのパーティクルの平均位置。Position から引くと、群れから離れる向きになります。
* **Complete**：**Search Limit**（既定 256）に達すると false。上限を上げるか Radius を小さくします。

すべてのパーティクルがステップ開始時の位置を読むので、パーティクルの順番で結果は変わりません。CPU 専用です（**動かす場所** が **GPU** のときは使えません）。

## ほかのパーティクルやエフェクトに反応する（World Field）

流れの近くを漂う間だけ火花を光らせる、爆風で吹き飛ばす、ほかのエフェクトのリボンに塵を付いていかせる、といったことができます。**生成** か **更新** に **World Field** ノードを置き、Field を選びます。粒ごとに、どれだけ押されるか、どれだけ近いかが分かります。CPU でも GPU でも、**位置** ピンにつなぐとパーティクルの現在位置以外の場所でも Field を読めます。作れるものは [Field](field.md) に、最初の例は [流れの近くで光る火花](fields.md#glow-near-a-stream) にあります。

ほかのエフェクトからこのパーティクルが見えるのは、**Particle** カードのインスペクターで **World Field に書き込む** をオンにしたときだけです（既定はオフ）。オンにすると、エフェクトと自分のタグを付けて、Libera のパーティクルを集める World Field グラフに公開します。

<a id="collide-with-planes-spheres-and-boxes"></a>
## 平面・球・箱との衝突

Update に **平面に衝突**、**球に衝突**、**箱に衝突**、**Collide Shape**、**Field に衝突**（Collide Field）を置くと、パーティクルを地面・壁・球・箱や Field で跳ね返せます。パーティクルの **動いたあとの** 位置（たとえば **移動積分** の Position）と Velocity をつなぎ、ノードの **Position** と **Velocity** の出力を パーティクルステージ出力 へつなぎます。形が複数あるときはノードを続けてつなぎます。サンプル `CpuCollideSparks` と `CpuCollideRain` を開いてみてください。

* **Field に衝突**：CPU でも GPU でも動きます。名前で **SDF Field** か **Scene Depth** フィールドを選び、位置・速度・半径（または **サイズから半径** と **サイズの倍率**）・Bounce・Friction をつないで、位置・速度・Hit を受け取ります。

* **Radius**：パーティクルの半径（m）。面からこの距離で止まります。
* **サイズから半径**（はじめはオフ）：オンにすると、半径がパーティクルの **Size** に合わせて変わります。大きくなるときも小さくなるときも、スプライトの端がいつも面に触れます。Radius の代わりに **サイズの倍率** を使います。半径は、Size の小さいほうの辺の半分 × サイズの倍率です。[下の説明](#radius-from-the-size)を参照してください。
* **Bounce**（0〜1）：面に向かう速さがどれだけ戻るか。0 でその場に止まり、1 で減らずに跳ね返ります。
* **Friction**（0〜1）：当たるたびに面に沿う速さをどれだけ失うか。Bounce 0 と Friction 1 で、着いた場所に止まります。
* **平面**：**Point** と **Normal**。Normal の向く側が空いている側です。**球** と **箱**：**Center** と **Sphere Radius** または **Half Size**（軸にそろった箱。パーティクルの空間）。**Inside** を 1 にすると、球や箱の中に閉じ込めます（部屋や瓶）。
* **Hit** は、そのステップで形に触れていれば 1、ほかは 0 です。
  * 当たったら消す：Life に 1 − Hit を掛けるか、**数値比較** のあとに、**Life** だけをつないだ 2 つ目の **パーティクルステージ出力** を置きます（線のないピンは何も変えません）。
  * 当たった回数：Hit をカスタム属性に足します（**パーティクルカスタム属性** → 足す → **パーティクルカスタム属性を設定**）。
  * 当たった所から生む：**数値比較**（Hit > 0.5）→ **イベントを発行**（Emit Event）とし、[Event Points](point-sets.md#event-points) で当たりを読みます。`CpuCollideRain` のしぶきがこの例です。

衝突は 1 ステップに 1 回、動いたあとの位置で調べます。1 ステップで進む距離（速さ ÷ フレームレート）より薄い形は、すり抜けることがあります。床や屋根はそれより厚くしてください。中心が中身の詰まった箱の中に入ったパーティクルは、いちばん近い面から外へ出ます。**Collide Shape** も CPU と GPU で同じ結果になります。[Particles on the GPU](gpu-particles.md#bounce-off-planes-spheres-and-boxes) を参照してください。

<a id="radius-from-the-size"></a>
### サイズから半径を決める

**サイズから半径** をオンにすると、「平面に衝突」「球に衝突」「箱に衝突」「シーンの深度に衝突」は、半径をパーティクルから決めます。

`半径 = min(Size X, Size Y) ÷ 2 × サイズの倍率`

* Size はスプライトの幅と高さの全体（m）なので、中心から端まではその半分です。縦と横が違うときは小さいほうを使います。平たいスプライトや細長いスプライトが、地面から浮かずに寝るためです。立っているときは、長いほうの端が面に入ることがあります。長いほうに合わせたいときは、サイズの倍率を上げてください。
* 使うのは、このステージが同じステップでパーティクルに書く Size です。そのため、大きくなるパーティクルも沈まずに面の上に載り、持ち上げられても速度は変わりません。一部のパーティクルだけに Size を書くときや、Size がその衝突の Hit で決まるときは、ステップの前の Size を使います。
* Size が 0 なら点です。中心が面に触れます。
* オンの間は、**Radius** につないだ線は読みません。
* レンダラーの Draw scale、Draw Matrix、Render Graph でのサイズの変更は入りません。その分はサイズの倍率で合わせてください。Model のカードは、パーティクルの Size に関係なく、メッシュをもとの大きさで描きます。その場合はこの設定を使わず、**Radius** にメッシュの幅の半分を入れてください。Render Graph で Size を **スケール** につないだときだけ、メッシュは Size に合わせて大きくなります。そのときは、サイズの倍率にメッシュの幅（m）を入れます。
* 計算は、ステージの衝突ノード全体で 2 つ、ノードごとに 1 つ増えます。オフのノードの重さは変わりません。

<a id="collide-with-the-scene-depth"></a>
### カメラに映っている物との衝突

**シーンの深度に衝突** を使うと、形を置かなくても、レベルそのもの（カメラに映っている床・壁・小物）でパーティクルを跳ね返せます。つなぎ方は「平面に衝突」と同じです（動いたあとの Position、Velocity。Radius・Bounce・Friction。Hit の出力も同じ）。**Thickness**（m）は、面の後ろのどこまでを当たったとみなすかです。1 ステップでそれより長く動いたパーティクルも、1 ステップ前に面の手前にいれば当たります。サンプル `CpuCollideSparks` を開いてみてください。3 つ続けた最後がこのノードなので、火花はサンプルの地面と箱だけでなく、レベルに置いてある物でも跳ねます。

* Unreal・Unity・Godot では、エフェクトがこのノードを使うと、エンジンが自動で深度を渡します。メインカメラの深度の小さなコピー（1 辺 256 テクセルまで）で、1〜2 フレーム遅れます。Unity では[エフェクトのカメラ](render-graph.md#engine-support)の深度で、`MainCamera` のタグは要りません。カメラが違うエフェクトが並ぶときは、そのうち 1 台の深度をみんなで使います。ほかのエンジンでは C ABI（`libera_effect_world_set_scene_depth`）で渡します。[エンジン統合](engine-integration.md) を参照してください。
* 当たるのは画面に映っている物だけです。画面の外や、最初の深度が届く前は、何にも当たりません（Hit は 0）。
* 深度はエンジンのワールドのもので、その中のすべてのエフェクトが同じ画像を読みます。GPU では、**Field に衝突**（Collide Field）に Scene Depth の Field を選んで元の解像度の深度を読みます（[Particles on the GPU](gpu-particles.md)）。どちらも同じ跳ね返り方になります。

<a id="custom-attributes"></a>
## パーティクルに自分で決めた値を持たせる

**Particle** カード、またはそのステージの中の **パーティクルステージ入力** / **パーティクルステージ出力** を選び、Inspector の **＋ カスタム属性を追加** を押します。属性には名前と型（Scalar、Vector 2〜4、Color、Bool）があり、パーティクルごとに値を持ちます。

* **書く**：**パーティクルステージ出力** の、その属性のピンにつなぎます（毎ステップ書きます）。Signal が来たときだけ書くには **パーティクルカスタム属性を設定** を使います。
* **読む**：**パーティクルステージ入力** や **ID 指定でパーティクルを読み取る** のピンか、**パーティクルカスタム属性** で読みます。
* **描画に使う**：[Render Graph](render-graph.md) の **描画パーティクルのカスタム属性**（Render Particle Custom）か、**パーティクルの値 → マテリアル** で使います。スプライトとモデルのカードでは、リンクのないマテリアルのパラメーターは、名前と値の数が同じ属性を読みます。

何かが書くまで、属性は 0 です。数 1 つにつき、パーティクルごとに 4 バイトを使います。名前や型を変えると、使っているカードにも反映されます。Update の中だけで使う値には、**Variable**（変数）を使ってください。変数のカードや、Update にある属性のカードを右クリックすると、互いに変換できます。

## 目標へ向かわせる

散らばった粒を集めて、文字やロゴ、球の形にできます。形を崩してから、もとの場所へ戻すこともできます。

粒ごとに、行き先（**Target**）、着いたときの色（**Target Color**）、もとの場所（**Home**）を覚えさせます。ばねのように揺れながら寄せるなら **Spring**、決めた時間にぴたりと着かせるなら **Arrive** を使います。

詳しく：[Goal](particle-goals.md)

## Constraint

揺れるロープ、ボールにかぶさる布、ちぎれる鎖を、粒で作れます。粒どうしの間隔が保たれるので、1 つを引くと、となりもついてきます。

1. **Connect** で **+ 追加 ▸ Topology** を押し、粒を線でつなぎます。1 列につなげばロープ、縦横につなげば布になります。
2. その下で **+ 追加 ▸ Constraint** を押します。その線に沿って、Constraint が粒を直します。
3. 留めたい粒の **InvMass** を 0 にします。その粒は動かず、残りがぶら下がります。
4. 床やボールに当てるときは、Constraint Solver の上に **Constraint Shape** を置きます。

**伸びやすさ** を上げるとゴムのように伸び、下げると鎖のように張ります。**減衰** を上げると、揺れが早く収まります。

見た目の決め方は [Constraint](constraint.md)、組み立ての手順は [Constraint Solver](constraints.md) にあります。

<a id="draw-particles-as-a-ribbon"></a>

## パーティクルをリボンで描く

1. パーティクルの **Connect** で **+ 追加 ▸ Topology** を押し、カードの **グラフを編集** を選びます。パーティクルをトレイル・チェーン・放射でつなぎ、**Topology の出力**（Topology Output）で名前（たとえば `Wake`）を付けます。[Topology](particle-topology.md)を参照してください。
2. Flow に戻り、**+ Renderer を追加 → Ribbon Renderer** を選びます。新しいカードには、まだ Topology が選ばれていないと表示されます。
3. Ribbon のカードを選び、インスペクターの **Topology** で **◆ Wake** を選びます。幅と乗算色もここで設定します。
4. テクスチャを貼るには、**Particle** カードの *Ribbon Renderer: Material* ピンにマテリアルをつなぎます。中で Procedural Texture を使う Procedural Material か、Engine Material です。つながないと、パーティクルの色で塗った白いリボンになります（[リボンレンダラー](ribbon-renderer.md#material)）。

[![◆ Wake を描く Ribbon 描画。Topology はインスペクターで選ぶ](../images/editor/ribbon-renderer-ja.png)](../images/editor/ribbon-renderer-ja.png)

Topology を作る前に描画を追加しても構いません。Topology を選ぶまでは何も描きません。同じ Ribbon カードが CPU と GPU の両方で使えます。両端を固定した縄のように、パーティクルではない線を描くときは[Ribbon](ribbon-renderer.md)を参照してください。

<a id="spawnable-ownership"></a>

## Spawnable の中のパーティクル

**Particle** カードは CPU と GPU のどちらでも Spawnable Group の中に置けます（入れ子も可）。生成されたインスタンスはそれぞれ自分のパーティクルを持ち、Capture／Live の入力はそのインスタンスの親を読みます。Spawnable の寿命が終わると放出は止まり、残ったパーティクルが寿命を終えてから消えます。親を止めると、その親の子だけが消えます。

## テクスチャシートをアニメーションさせる

**Sprite Renderer** に、Sprite エディターで作ったアニメーションを適用します。セルの並び・フレームの順番・フレームごとの長さ・再生範囲・ループ・重ねたパーツを自由に作れます。

1. パーティクルの Flow で **Sprite Renderer** のカードを選びます。
2. **ウィンドウ → スプライトアニメーション** を開き、テクスチャを選んでセルとタイムラインを編集します。等間隔のシートなら **Grid (px)** にセルの大きさを入れ、**グリッドからトラックへ自動配置** を選びます。
3. **Particle** カードを選び、Sprite エディターの **選択ノードに適用** をクリックします。アニメーションはレンダラーに保存され、テクスチャはレンダラーのマテリアルに入ります（つないだ Engine Material の最初のテクスチャか、つないだ Procedural Material の **Engine Texture**。何もつないでいなければ、Engine Texture の付いた Procedural Material を新しく作ります）。
4. エフェクトを再生します。新しいパーティクルはそれぞれ自分のアニメーションを始め、エフェクトを一時停止・スローにするとアニメーションも止まる・遅くなります。ループしないクリップは最後のフレームで止まります。
5. もう一度編集するには、描画を選んで **選択ノードの設定を読み込む** を選びます。

詳しい手順は[Sprite Animation](sprite-animation.md)を参照してください。組み込みの Sprite マテリアルはそのままアニメーションを再生します。自作のマテリアルは、Procedural Material の **スプライトのフリップブック** 処理を使う（またはエンジン側のシェーダーでフリップブックの値を読む。[エンジンのマテリアル](engine-integration.md#engine-materials)参照）と再生し、読まなければテクスチャ全体を表示します。**フレームブレンド** をオンにすると、スローモーション時にコマ間をなめらかにつなぎます。

<a id="sort-particles"></a>

## 煙を奥から順に描く

通常合成（アルファ）の煙・雲・砂ぼこりは、手前の粒を奥の粒より先に描くと前後が崩れて見えます。**Sprite Renderer** か **Model Renderer** のカード（Direct のカードも同じ）を選び、**パーティクルの並べ替え** を設定します。

| 選択肢 | 先に描くもの |
| --- | --- |
| **しない（シミュレーションの順）** | シミュレーションが持っている順（既定。いちばん軽い） |
| **カメラからの奥行き（奥から手前）** | カメラの向きに沿って遠い粒。たいていの煙はこれ |
| **カメラからの距離（遠くから近く）** | カメラの位置から遠い粒。カメラがエフェクトの中に入るとき |
| **古い順** | 古い粒。新しい粒が上に重なる |
| **新しい順** | 新しい粒。古い粒が上に重なる |

並べ替えには、レンダラーの [Render Graph](render-graph.md) が描く位置（オフセットや Camera Wrap も含む）と、スコープの
Render View のカメラを使います。同じ奥行きの粒は決まった順になるので、どのエンジンでも同じ絵になり、GPU のレンダラーも
CPU と同じ順に描きます。CPU のスプライトの合成では、パーツごとに全部の粒をこの順で描いてから、次のパーツを描きます。
GPU のスプライトは、粒ごとにそのパーツをまとめて描きます。

<a id="sort-method"></a>

**並べ替えの方法**：**カメラからの奥行き** と **カメラからの距離** では、正確さを少し落として速くできます。

| 選択肢 | すること | 順番が逆になるのは |
| --- | --- | --- |
| **正確（粒ごと）** | すべての粒を順に並べます（既定） | ありません |
| **セル（セルの中心で。速い）** | 粒の箱を **軸ごとのセル数**（2〜8。2・4・8 は 1・2・3 段の八分木と同じ）で縦横奥に切り、セルの中心で奥から順に描きます。1 つのセルの中の粒はシミュレーションの順のまま | 2 つの粒の奥行き（または距離）の差がセル 1 つ分くらいより小さいとき |
| **バケット（距離の幅で。いちばん速い）** | 奥行き（または距離）の範囲を **バケット数**（16〜512）に切り、奥のバケットから描きます。1 つのバケットの中の粒はシミュレーションの順のまま | 2 つの粒の奥行き（または距離）の差がバケット 1 つ分より小さいとき |

箱は、**動かす場所** が **CPU** のときは粒そのものの箱（毎フレーム測ります）、**GPU** のときはレンダラーの **Fixed** の Bounds（[Draw Order](draw-order.md#bounds)）です。箱の外の粒は、いちばん近い端のセルやバケットに入ります。Fixed の箱がない GPU レンダラーは正確に並べます。同じフレームなら順番は決まっているので、どのエンジンでも同じ絵になり、GPU と CPU で同じ順に描きます。近くの粒どうしの順番が少し違っても見えない、大きくてやわらかい煙にはセルかバケットを、大きくて輪郭のはっきりした少ない粒には正確を選びます。古い順・新しい順はいつも正確です。

並べ替えは毎フレーム時間がかかります。正確では 1 万個で約 0.6 ms、10 万個で約 7 ms、セルやバケットではその 6〜15 分の 1 くらいです
（[制限と費用](limits-and-costs.md#sorting-cost)）。加算合成のスプライトはどの順でも同じ見た目なので、**しない** のままにします。レンダラーどうし・エフェクトどうしの順番は
[Draw Order](draw-order.md) で決めます。

**並べ替えでは直せないもの**：並べ替えは、粒の 1 点（レンダラーが描く位置）を使って粒ごとに順番を決めます。そのため、1 つの粒の中の
三角形の順番や、互いに突き抜けている粒どうしの順番は直せません。よくあるのは次の 2 つです。

* **クロスした板ポリ**：中心が同じ場所で 2〜3 枚の板が交差したモデル（安い「立体」の煙や草など）。すべての板が同じ奥行きになるので、
  どの角度から見ても、どれかの板の半分は必ず逆の順で描かれます
* **突き抜け合う粒**：中心が近い大きな板やモデルが重なっている場合。どちらを先に描いても、一部はもう一方の手前に出ます

これはどの並べ替えの設定でも直りません。代わりに、**加算** 合成のマテリアル（順番に関係ない）、深度を書くアルファテスト／カットアウト（合成しない）、
クロスした板ではなくカメラを向くスプライト、または切れ目を目立たなくするソフトパーティクルを使います。

<a id="speed"></a>
## CPU パーティクルを速く保つ

**動かす場所** が **CPU** のとき、各ステップでは Spawn と Update のグラフが次のどちらかで動きます。

* **まとめて実行する経路**：32 粒ずつまとめて計算します。通常はこちらで、何倍も速く動きます。
* **インタープリター**：1 粒ずつ計算します。まとめて実行する経路でまだ扱えないグラフに使います。Loop Clock、Signal Capture、粒自身の Signal が Reset に届く Previous Value、状態を持つカスタムノードです。段階に Input Signal が届いたステップも、そのステップだけこちらで動きます。近くの粒・World Field・シーン深度の読み取り、Spawn Index、Compare・Signal AND・Signal OR・Signal to Number・Quality Branch・Sequence とそれらが送る Signal、Emit Event、Constraint Solver、Current Phase、Phase Time、Enum Select、Branch Time、Previous Value、Game I/O の出力は、まとめて実行する経路で動きます。

どちらでも結果はビットまで同じです。粒を 1 つずつ計算している段階があると、**パーティクル**のカードと、原因のノードのカードのいちばん下の行に出ます。理由はインスペクターで読めます。エディターが編集のたびに調べます。数値は、エディターで測る（[エディターで測る](limits-and-costs.md#measure-in-the-editor)）か、AI クライアントに `libera_statistics` を実行してもらうと分かります。避けるべきノードの一覧や、速くするための特別な組み方はありません。上の少しの場合を除けば、どのグラフにも同じ高速化が効きます。コストは、計算の量と粒の数で決まります。測ってノードの名前が出たときだけ、そのノードを見直してください。それ以外は、読みやすいように組んでかまいません。

粒の多いシステム（約 2,000 粒以上）は、Update を複数のスレッド（既定で最大 8）に分けて動かします。スレッドの数が違っても結果は同じなので、どのマシンでも同じ見た目になります。スレッドはゲームのものを使います。Unreal ではタスク（`libera.Threads.Lanes`）、Godot では WorkerThreadPool（プロジェクト設定 > Libera Fx > Threads > Lanes）、Unity では `LiberaFxWorkerThreads.WorkerCount` です。LIBERA FX が自分でスレッドを作ることはありません。カスタムエンジンでのスレッドの渡し方は [スレッド](custom-engine.md#threads) を見てください。

## 制限

* **Particle** カードはルート・Graph Group・Spawnable Group に置けます。パーティクルのステージの中に、別のパーティクル・描画ノード・Delay や Life Time などの寿命ノードは置けません。
* 親グラフからの Signal はすべてのパーティクルに届きます。特定の 1 つだけには送れません。
* **パーティクル上限** とキューの容量は固定です。超えた粒とメッセージは捨てられて[数えられ](limits-and-costs.md#what-is-counted)、エンジンが警告を 1 度出し、エフェクトは続きます。数が 0 でなければ上限を上げてください。
* メモリーは上限ではなく、生きているパーティクルの数に合わせて増えます。放出が増えると 64 個単位で上限まで確保し、停止するまで解放しません。そのため、一定の数で再生している間は新しく確保しません。[準備済みの再生](engine-integration.md#prepared-playback)は最初から上限分を確保します。
* エフェクトを逆再生することはできません。時間を戻すには再生し直します。
* エディターとエンジン SDK は同じリリースのものを使います。

## 次に読む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)
- [プレビューが出ない・結果がおかしいとき](troubleshooting.md)
- [ノードを調べる](node-reference.md)
