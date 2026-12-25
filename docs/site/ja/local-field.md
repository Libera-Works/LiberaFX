---
title: Local Field
---

[ホーム](index.md) · [World Field](fields.md) · [Fluid](fluid.md) · [GPU Particle](gpu-particles.md)

# Local Field

> **対象：** エフェクトアーティスト・デザイナー向け — このエフェクトだけが使う Fluid ・フローマップ・力場を作り、自分のパーティクルから読みます。

**Local Field** は、ひとつのエフェクトが自分で作って自分で読む空間データです。たとえば、Fluid の速度でそのエフェクト自身の GPU パーティクルを動かすときや、渦で自分の粒を巻くときに使います。[World Field](fields.md) と違い、ほかのエフェクトとは共有せず、タグもありません。

スコープが自分のために作るものは、すべてそのスコープの **Local Field グラフ** にあります。Fluid、Flow Map Field、Field のノード（Primitive・Procedural・Composite・SDF・Derived・Line Velocity・Particle）です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

<a id="the-local-field-screen"></a><a id="open-the-local-field-screen"></a>

## Local Field 画面

1. ファイルを開きます。最初はルートのカードが表示されます。
2. **Local Graph** カードは **Effect Graph** カードの右にあります。三角形にエフェクトの Local Field・◆ Local Topology・Constraint が並び、マスごとに数が出ます。矢印は、エフェクトがそのつながりを使うと濃くなります。**Field** のマスの **編集** を押す（カードのダブルクリックでも開きます）か、**Topology** のマスの **編集** を押します。
3. エフェクトに Spawnable Group がなければ、ルートの [Local Field グラフ](#open-the-local-field-graph) か [Local Topology グラフ](#local-topology) が直接開きます。Spawnable Group があれば、スコープごとの列が並ぶ **Local 画面** が開きます。
4. 階層バーが「ファイル › Local Field」になります。ファイル名を押すとルートのカードに戻ります。

[![Local Field 画面：ルートと Spawnable Group の列が線でつながり、それぞれに Local Field グラフのカードがある](../images/editor/local-field-ja.png)](../images/editor/local-field-ja.png)

各列には上から次が並びます。

* スコープの名前と種類（ルートか Spawnable Group）。入れ子のスコープには、ほかに見えるスコープ（「上位も参照: …」）も出ます。
* **Local Field グラフ** のカード。そのスコープの Field のノードが「◇ 名前 · 種類」で並び、**グラフを編集** があります。
* **Local Topology** のカード。そのスコープの ◆ 名前と **グラフを編集** があります。
* そのスコープの Fluid と Flow Map Field のカード（出す出力つき）。Fluid のカードを押すと **Fluid Flow** が開きます。Flow Map のカードを押すと、Local Field グラフでそのノードが選ばれ、インスペクターで設定できます。

<a id="scopes-who-can-read-what"></a>

## スコープ：どこから何を読めるか

![Local Field のスコープ階層：親と自分の Field のみ参照でき、兄弟スコープとは分離される](../images/diagrams/local-field-scopes.png)

スコープは、エフェクトのルートと、その中のすべての **Spawnable Group** です。Local Field 画面では、親から子へ線でつながります。

- スコープは **自分の** Field と、**上にあるすべてのスコープ**（親、親の親、ルートまで）の Field を読めます。
- **兄弟**の Field と **子**の Field は読めません。

たとえば「Root › A › B」と「Root › C」の場合、B のパーティクルは B・A・Root の Field を読めます。C のパーティクルは C と Root の Field を読めますが、A や B の Field は読めません。兄弟や子の Field を読むと、読み手と Field の名前を出してビルドが止まります。

実行時、スポーンされた各インスタンスは自分をスポーンした親インスタンスを覚えています。そのため、親のテンプレートが同時に何個生きていても、子は必ず **自分の** 親インスタンスの Field を読みます。

<a id="open-the-local-field-graph"></a><a id="add-a-field"></a>

## Local Field グラフを開く

列の **Local Field グラフ** カードで **グラフを編集** を押します（Spawnable Group がなければ、ルートのカードの Local Field カードで押します）。グラフは最初に押したときに作られます。[World Field](fields.md) のグラフと同じく上から下へ流れます。空いている所を右クリックして **Add Node** から選びます。

| ノード | 追加するもの |
| --- | --- |
| **Fluid 2D**・**Fluid 3D** | [Fluid](fluid.md)。Fluid 2D は速度・密度・温度を、Fluid 3D はボリュームの速度・密度・温度を出します。ダブルクリックで Fluid Flow が開きます。 |
| **Flow Map Field** | テクスチャから作る [Flow Map Field](#flow-map-field)。流れの速度（m/s）を出します。 |
| Field のノード | 下の [Field の種類](#local-field-graph-force-fields)。 |
| **親の行列**（Owner Matrix）・**Transform (位置・回転・スケール)**・**行列を作成 (Compose Matrix)**・**行列の積 (Matrix Multiply)** | Fluid の置き場所を決めます。Fluid の **描画行列**（Draw Matrix）につなぎます。つながないと Fluid はワールド原点に置かれます。Owner Matrix をつなぐと、エフェクトを再生するオブジェクトと一緒に動きます。 |

Fluid と Flow Map Field は Local Field グラフにだけ置けます。Effect Graph や Spawnable Group のグラフには置けません。そこに残っている文書はビルドできず、エラーにノードの名前が出ます。エフェクトをビルドすると、そのスコープの GPU の処理として動きます。

<a id="local-field-graph-force-fields"></a><a id="field-kinds"></a>

## Field の種類

Local Field グラフには、World Field のグラフと同じ Field のノードを置けます。

| 種類 | 作るもの |
| --- | --- |
| **Primitive Field** | 引き寄せる・向きに押す・渦を巻く球、箱、カプセル。Shell・Growth・Delay で衝撃波も作れます。 |
| **Procedural Field** | ノイズ、グラデーション、放射状の押し出し。 |
| **Composite Field** | 2 つの Field をワイヤで合成（Add・Multiply・Blend・Max・Min）。 |
| **Carry Field** | 流体など、別の Field の流れに運ばれる Field。 |
| **SDF Field** | 形、または Bake 済みの SDF までの符号付き距離。 |
| **Derived Field** | このスコープの線（CPU パーティクルのリボン、Topology、曲線の Point Set）。 |
| **Line Velocity Field** | このスコープの Topology の線が動く速さ（[例](fields.md#carried-by-a-ribbon)）。 |
| **Particle Field** | このスコープの CPU か GPU のパーティクルシステム 1 つの密度・速度・カスタム属性を格子に集めたもの。子のスコープは親のものを読めます。親の爆発の火の粉で子のがれきを押せます（サンプル **FieldParentExplosion**）。 |

World Field のグラフとの違い:

- **タグがありません。** Local Field はほかのエフェクトには届きません。世界に書き込む Physics と Linger は使えません（ビルドが止まり、World Field を使うよう案内します）。
- **Field 名は、World と Local を合わせてエフェクトの中で一意**です。
- **Collect Libera Particles** は、このエフェクト自身のタグ付きの Point Set とパーティクルだけを集めます（[このエフェクトの点を集める](#local-collect)）。ほかの収集ノード、Scene Depth、Simulation Field は World Field のグラフだけで使えます。

**タイミング。** Primitive・Procedural・Composite・SDF は同じフレームで読みます。Derived と Line Velocity はフレーム開始時（前のフレーム）の粒を読むので 1 フレーム遅れます。World Field ノードにそう表示されます。CPU のシステムの Particle Field も同じく 1 フレーム遅れ、GPU のシステムの Particle Field は GPU で集めて読み戻すので 2〜3 フレーム遅れます（ノードと読み手に 1 フレームのバイト数と一緒に表示）。Local の Primitive の時間（Delay・Growth・Burst・Fade）は、持ち主のスコープの開始から数えます。子が読んでも、親の爆発のタイミングは親のものです。

<a id="read-a-local-field"></a><a id="read-a-field-from-gpu-particles"></a>

## Local Field を読む

読み手には、自分のスコープと上のスコープの Local Field が見えます。

**Field のノードは名前で読みます。** World Field と同じです。

- **CPU パーティクル:** Spawn / Update ステージの **World Field** ノード。**ノードを追加 ▸ Field ▸ ◇ 名前** に、このスコープから読める Local Field、続いて World Field が並びます。
- **GPU パーティクル:** `worldField("Vortex:force", @Position)` または World Field 命令。パーティクルの **Local Field** カードに、読める Field のノードが出ます。

**Fluid と Flow Map Field は Slot で読みます。** 読めるのは GPU パーティクルです。

1. GPU パーティクルを開きます。Flow のいちばん上に **Local Field** カードがあり、使っている Slot の数（例：*1 / 4*）が出ます。
2. カードを押すと、インスペクターに **Slot** が 4 つ並びます。Slot で、このスコープから見える Fluid か Flow Map Field の出力（「ノード · 出力（スコープ）」）を選びます。
3. Slot は `velocity` などの名前の Field になります。名前は **名前** で変えられます。必要なら **サンプリング**・**範囲外**・**時間** を設定します。
4. カーネルでは `sampleField("velocity", @Position)` または **Sample Field** ノードで読みます。**Field Inside** は、点が Fluid の格子の中にあるかを返します。

Field の名前は、その GPU パーティクル自身のリソース名と重ならないようにします。Slot を **(None)** に戻すと Field は消えます。例は [別の GPU パーティクルを動かす](fluid.md#drive-another-gpu-particle-system) を参照してください。

<a id="local-collect"></a>

## このエフェクトの点を集める

Local Field グラフの **Collect Libera Particles** は、このエフェクトの点のうち、そのタグのどれかを持つものを集めます。Attribute Graph のタグ付きの **Point Set Output** と、エフェクトのタグ付きのパーティクルです。同じタグでも、ほかのエフェクトの点は集めません。このエフェクトの点がほかのエフェクトに届くこともありません。

1. Attribute Graph で Point Set Output を選び、**タグ…** でタグを付けます（例：`Libera.Body`）。
2. Local Field グラフに **Collect Libera Particles** を追加して選び、右クリック ▸ **タグ…** で同じタグを付けます。
3. ほかの Field と同じく名前で読みます。**Remember** をオンにすると集めた点を覚えます。[Local Topology](#local-topology) のソースがその名前を指定すると、点を線でつなげます。

<a id="local-topology"></a>

## Local Topology

スコープごとに **Local Topology グラフ** も持てます。[World Topology](particle-topology.md) と同じカード（**ソース**、Spatial・Trail・Chain などの規則、◆ 名前の **Topology の出力**（Topology Output））を、このエフェクトの中だけで使います。

* ルートの Local Graph カードの Topology のマスの **編集**、または列の Local Topology カードの **グラフを編集** で開きます。最初に開いたときに作られます。
* **ソース** には Point Set、このスコープが読める覚える Field（Local か World）、エフェクトのパーティクルを指定します。
* このスコープとその下のスコープの **Ribbon のレンダラー** が ◆ 名前を描けます。Topology のメニューには、そのスコープから見える名前だけが出ます。兄弟や親が描こうとすると、両方の名前を出してビルドが止まります。両方が共有するスコープに移すか、World Topology を使ってください。
* Attribute Graph の **Topology Points** は、**ルート**の Local Topology の ◆ 名前を Point Set に戻せます。パーティクルをその線に沿って生めます（Attribute → Local Field → Local Topology → 放出）。
* ◆ 名前は World と Local を合わせてエフェクト内で一意です。Local Topology のコストは同じ World Topology と同じで、なければゼロです。

**フレーム内の順番。** フレームの最初に Field を作り、エフェクトが進み、そのあと Topology を作ります。Topology を読む Field（Derived Field、Line Velocity Field）は前のフレームの線を見ます。

## Flow Map Field

Flow Map Field は、テクスチャに描いた固定の速度場をパーティクルに与えます。テクスチャの RG が符号付き正規化の速度です（0.5 が 0）。

ノードを選んで（または Local Field 画面のカードを押して）、インスペクターで次を設定します。

| 設定 | 意味 |
| --- | --- |
| **テクスチャ** | エンジンのテクスチャアセット。必須で、ないとビルドが止まります。 |
| **U 軸 / V 軸** | テクスチャの U と V がエフェクトのどの軸に沿うか。0 = X、1 = Y、2 = Z。既定は X と Z（地面）。 |
| **ワールド最小 / 最大（U, V）** | テクスチャが覆うワールドの範囲。既定は (−1, −1)〜(1, 1)。 |
| **スケール（最大で m/s）** | RG が最大のときの速度。流れ = テクスチャの符号付き正規化 RG × スケール。既定は 1。 |
| **焼き込み元の World Field・焼き込む時刻・焼き込む平面の高さ・焼き込み解像度** | 下の **テクスチャを焼き込み** の設定です。 |

**World Field からテクスチャを焼き込む。** **焼き込み元の World Field** にこのエフェクトの World Field の名前（風・渦・Simulation Field など）を入れ、時刻と平面の高さ（U でも V でもない軸）を決めて、ノードプロパティの **テクスチャを焼き込み** を押します。エディタはエフェクトを 0 秒からその時刻まで動かし、保存済みプロジェクトの隣に `Baked/<ノード名>.png` を書き出して、見つかった最大の押す力を **スケール** に設定します。PNG はリニア（sRGB でない）テクスチャとしてエンジンにインポートし、**テクスチャ** にその資産を指定してください。コマンドラインからも同じ焼き込みができます（[一括変換・ビルド連携](batch-conversion.md)）。焼き込み中は、エフェクトの何かが Field を読んでいる必要があります。

Flow Map Field の再生にエンジン側の追加設定はいりません。

<a id="limits"></a>

## 制限

- Fluid と Flow Map Field を読めるのは **GPU パーティクルだけ**です（CPU で読むには GPU → CPU の読み戻しが必要になるため）。Field のノードは CPU・GPU のどちらのパーティクルも読めます。
- ひとつの GPU パーティクルの Slot は **4 つまで**、読める **Fluid 3D は 1 つまで**です。
- **Field Inside** は Flow Map Field を読めません。Flow Map は範囲全体を覆うためです。
