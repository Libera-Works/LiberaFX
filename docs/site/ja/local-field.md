---
title: Local Field
---

# Local Field

> **対象：** エフェクトアーティスト・デザイナー向け — 同じエフェクト内でフルイドの速度、Flow Map、力場を共有します。

**Local Field** は、ひとつのエフェクトが自分で作って自分で読む空間データです。たとえば、フルイドの速度でそのエフェクト自身の GPU パーティクルを動かすときや、渦で自分の粒を巻くときに使います。[World Field](fields.md) と違い、ほかのエフェクトとは共有せず、タグもありません。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

- [Local Field 画面を開く](#local-field-画面を開く)
- [スコープ：どこから何を読めるか](#スコープどこから何を読めるか)
- [Field を追加する](#field-を追加する)
- [Local Field グラフ：力場](#local-field-graph-force-fields)
- [GPU パーティクルから読む](#gpu-パーティクルから読む)
- [Flow Map Field](#flow-map-field)
- [制限](#制限)

</details>

## Local Field 画面を開く

1. ファイルを開きます。最初は概要のカードが表示されます。
2. **Effect Graph** カードの中の **Local Field** カードで **グラフを編集** を押します。
3. 階層バーが「ファイル › Local Field」になります。ファイル名を押すと戻ります。

画面には **スコープ** ごとの列が横に並び、親から子へ線でつながります。各列には、そのスコープの Field がカードで並びます。

## スコープ：どこから何を読めるか

![Local Field のスコープ階層：親と自分のフィールドのみ参照でき、兄弟スコープとは分離される](../images/diagrams/local-field-scopes.png)

スコープは、エフェクトのルートと、その中のすべての **Spawnable Group** です。

- スコープは **自分の** Field と、**上にあるすべてのスコープ**（親、親の親、ルートまで）の Field を読めます。
- **兄弟**の Field と **子**の Field は読めません。

たとえば「Root › A › B」と「Root › C」の場合、B のパーティクルは B・A・Root の Field を読めます。C のパーティクルは C と Root の Field を読めますが、A や B の Field は読めません。入れ子のスコープの列の見出しには、ほかに見えるスコープ（「上位も参照: A, Root」）が出ます。

実行時、スポーンされた各インスタンスは自分をスポーンした親インスタンスを覚えています。そのため、親のテンプレートが同時に何個生きていても、子は必ず **自分の** 親インスタンスの Field を読みます。

## Field を追加する

スコープが自分のために作るものは、すべてそのスコープの **Local Field グラフ** に保存されます。フルイド、Flow Map Field、そして[次の節](#local-field-graph-force-fields)の Field です。列の **グラフを編集** で開き（最初に押したときに作られます）、空いている所を右クリックして **Add Node** から選びます。

| ノード | 追加するもの |
| --- | --- |
| **Fluid 2D** | [2D フルイド](fluid-2d.md)。Velocity・Density・Temperature を出します。 |
| **Fluid 3D** | [3D フルイド](fluid-3d.md)。Volume Velocity・Volume Density・Volume Temperature を出します。 |
| **Flow Map Field** | テクスチャから作る [Flow Map Field](#flow-map-field)。流れの速度（m/s）を出します。 |
| **Owner Matrix**・**Transform**・**Matrix Compose**・**Matrix Multiply** | フルイドの置き場所を決めます。フルイドの **Draw Matrix** につなぎます。つながないとフルイドはワールド原点に置かれます。Owner Matrix をつなぐと、エフェクトを再生するオブジェクトと一緒に動きます。 |

フルイドと Flow Map Field は Local Field グラフにだけ置けます。Effect Graph や Spawnable Group のグラフには置けません。そこに残っている文書はビルドできず、エラーにノードの名前が出ます。エフェクトをビルドすると、これまでどおりそのスコープの GPU の処理として動きます。

Local Field 画面の各列には、そのスコープのフルイドと Flow Map Field がカードで並びます。フルイドのカードを押すと **Fluid Flow** が開きます。Flow Map のカードを押すと、Local Field グラフでそのノードが選ばれ、インスペクターで設定できます。Local Field グラフの中では、フルイドをダブルクリックする（またはカードの **グラフを編集** を押す）と Fluid Flow が開きます。

<a id="local-field-graph-force-fields"></a>
## Local Field グラフ：力場

各列には **Local Field グラフ** のカードもあります。**グラフを編集** を押すと、そのスコープの Local Field グラフが開きます（最初に押したときに作られます）。見た目と使い方は [World Field](fields.md) のグラフと同じ（上から下）で、そのスコープのフルイドと Flow Map Field に並べて、同じ Field ノードを置けます。

| 種類 | 作るもの |
| --- | --- |
| **Primitive Field** | 引き寄せる・向きに押す・渦を巻く球、箱、カプセル。Shell・Growth・Delay で衝撃波も作れます。 |
| **Procedural Field** | ノイズ、グラデーション、放射状の押し出し。 |
| **Composite Field** | 2 つの Field をワイヤで合成（Add・Multiply・Blend・Max・Min）。 |
| **SDF Field** | 形、または Bake 済みの SDF までの符号付き距離。 |
| **Derived Field** | このスコープの線（CPU パーティクルのリボン、トポロジー、曲線の Point Set）。 |
| **Particle Field** | このスコープの CPU か GPU のパーティクル システム 1 つの密度・速度・カスタム属性を格子に集めたもの。子のスコープは親のものを読めます。親の爆発の火の粉で子のがれきを押せます（サンプル **FieldParentExplosion**）。 |

World Field のグラフとの違い:

- **タグがありません。** Local Field はほかのエフェクトには届きません。世界に書き込む Physics と Linger は使えません（ビルドが止まり、World Field を使うよう案内します）。
- **Field 名は、World と Local を合わせてエフェクトの中で一意**です。
- 収集ノード、Scene Depth、Simulation Field は World Field のグラフだけで使えます。

**Local Field を読む** には、World Field と同じく名前を指定します。

- **CPU パーティクル:** Spawn / Update ステージの **World Field** ノード（Add Node ▸ Field ▸ ◇ 名前 に、このスコープから読める Local Field、続いて World Field が並びます）。
- **GPU パーティクル:** `worldField("Vortex:force", @Position)` または World Field 命令。パーティクルの Local Field カードに、読める Local Field グラフの Field が出ます。

スコープの規則は同じです（自分と上のスコープ）。兄弟や子の Local Field を読むと、読み手と Field の名前を出してビルドが止まります。

**タイミング。** Primitive・Procedural・Composite・SDF は同じフレームで読みます。Derived はフレーム開始時（前のフレーム）の粒を読むので 1 フレーム遅れます。World Field ノードにそう表示されます。CPU のシステムの Particle Field も同じく 1 フレーム遅れ、GPU のシステムの Particle Field は GPU で集めて読み戻すので 2〜3 フレーム遅れます（ノードと読み手に 1 フレームのバイト数と一緒に表示）。Local の Primitive の時間（Delay・Growth・Burst・Fade）は、持ち主のスコープの開始から数えます。子が読んでも、親の爆発のタイミングは親のものです。

<a id="read-a-field-from-gpu-particles"></a>
## GPU パーティクルから読む

1. GPU パーティクルを開きます。Flow のいちばん上に **Local Field** カードがあります。
2. カードには、そのパーティクルのスコープから見える Field がすべて並びます（自分のスコープが先、上のスコープが後）。使う出力にチェックを入れます。
3. チェックした出力は名前付きの Field になります（例: `velocity`）。名前は矢印のあとに出ます。
4. カーネルでは `sampleField("velocity", @Position)` または **Sample Field** ノードで読みます。**Field Inside** は、点がフルイドの格子の中にあるかを返します。

Field の名前は、その GPU パーティクル自身のリソース名と重ならないようにします。

チェックを外すと Field は消えます。

## Flow Map Field

Flow Map Field は、テクスチャに描いた固定の速度場をパーティクルに与えます。テクスチャの RG が符号付き正規化の速度です（0.5 が 0）。

ノードを選んで、インスペクターで次を設定します。

| 設定 | 意味 |
| --- | --- |
| **テクスチャ** | エンジンのテクスチャアセット。必須で、ないとビルドが止まります。 |
| **U 軸 / V 軸** | テクスチャの U と V がエフェクトのどの軸に沿うか。0 = X、1 = Y、2 = Z。既定は X と Z（地面）。 |
| **ワールド最小 / 最大（U, V）** | テクスチャが覆うワールドの範囲。既定は (−1, −1)〜(1, 1)。 |
| **スケール（最大で m/s）** | RG が最大のときの速度。流れ = テクスチャの符号付き正規化 RG × スケール。既定は 1。 |
| **焼き込み元の World Field・焼き込む時刻・焼き込む平面の高さ・焼き込み解像度** | 下の **テクスチャを焼き込み** の設定です。 |

**World Field からテクスチャを焼き込む。** **焼き込み元の World Field** にこのエフェクトの World Field の名前（風・渦・Simulation Field など）を入れ、時刻と平面の高さ（U でも V でもない軸）を決めて、ノードプロパティの **テクスチャを焼き込み** を押します。エディタはエフェクトを 0 秒からその時刻まで動かし、保存済みプロジェクトの隣に `Baked/<ノード名>.png` を書き出して、見つかった最大の押す力を **スケール** に設定します。PNG はリニア（sRGB でない）テクスチャとしてエンジンにインポートし、**テクスチャ** にその資産を指定してください。コマンドラインからも同じ焼き込みができます（[一括変換・ビルド連携](batch-conversion.md)）。焼き込み中は、エフェクトの何かが Field を読んでいる必要があります。

Flow Map Field の再生にエンジン側の追加設定はいりません。

## 制限

- フルイドと Flow Map Field を読めるのは **GPU パーティクルだけ**です（CPU で読むには GPU → CPU の読み戻しが必要になるため）。Local Field グラフの Field は CPU・GPU のどちらのパーティクルも読めます。
- ひとつの GPU パーティクルが読める **Fluid 3D は 1 つまで**です。
- **Field Inside** は Flow Map Field を読めません。Flow Map は範囲全体を覆うためです。
