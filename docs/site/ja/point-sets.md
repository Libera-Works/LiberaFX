---
title: Point Set
---

[ホーム](index.md) · [エディターリファレンス](editor-reference.md)

# Point Set

> **対象：** エフェクトアーティスト・デザイナー向け — メッシュ・スプライン・曲線・他パーティクルの点群から放出し、Field や Topology に流用します。

球の表面で生まれ、法線の方向へ飛ぶパーティクルを作ります。Point Set ビューアーで球の点を確かめ、同じ点が World Field と Topology にも使えることを見ます。すべて同梱サンプルで進められ、アセットのインポートは不要です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Point Set とは

**Point Set** は、名前の付いた点の集まりと、各点が持つ値（**位置**・**法線**・**接線**・**UV0**・**UV1**・**色**）です。メッシュの Point Set は三角形も持つので、表面に均等にパーティクルを散らせます。

点は、Point Set Output の **ソース** につないだノードから来ます。

| ソース | 点 |
| --- | --- |
| **Procedural Model** | エディターで作る形（球・トーラス・ノットなど）。 |
| **Procedural Spline** | エディターで作る曲線。[曲線を使う](#use-a-curve)を参照してください。 |
| **Engine Mesh** / **Skeletal Mesh** | ゲームエンジンのスタティックメッシュ / スキンメッシュ。[エンジンのメッシュを使う](#use-engine-meshes)を参照してください。 |
| **Engine Spline** | ゲームエンジンのスプライン（スロットで受け取る）。[エンジンの曲線](#curves-from-the-engine)を参照してください。 |
| **External Points** | ゲームが送る任意の点のリスト（敵・着弾点・経由地など）。スロットで受け取り、三角形はありません。[ゲームからの点](#points-from-the-game)を参照してください。 |
| **パーティクルの点**（Particle Points） | このエフェクト内の CPU または GPU パーティクルシステムの生きているパーティクル。三角形はありません。読む側には 1 フレーム前の値が見えます。[GPU パーティクルを元にする](#gpu-particles-as-a-source) も参照。 |
| **Topology Points** | ◆ トポロジー（CPU / GPU パーティクル、Field、Point Set から作ったもの）の線。線上の各点が点に、各線分がプリミティブになるので、表面で選ぶと線に沿って均等にパーティクルが散らばります。読む側には 1 フレーム前の値が見えます。 |

Point Set は新規ドキュメントのカードの 1 つ、**Attribute Graph** に置きます。World Field や World Topology と同じく、上から下へ流れるカードの画面です。上に元、間に必要なら **Point Attributes**（点ごとの色）と **Point Set Weight**、下に **Point Set Output** を置きます。Output が Point Set に名前（ファイル内で重複不可）を付け、ほかのグラフはその名前で参照します。

| ルート | Point Set を読むもの |
| --- | --- |
| Attribute → 放出 | パーティクルの Spawn ステージの **Point Set Sample** |
| Attribute → Field → 放出 | 点を集める World Field（Point Set Output にタグを付ける） |
| Attribute → Topology → 放出 | Point Set の名前を指定した Topology グラフの **ソース** と **Topology Points** |
| Attribute → Field → Topology → 放出 | 覚える World Field を指定した Topology のソース |
| Attribute → Local Field → 放出 | Local Field グラフの **Collect Libera Particles**（Point Set Output にタグを付ける）。このエフェクト自身の Point Set とパーティクルだけを集めます |
| Attribute → Local Topology → 放出 | Point Set の名前を指定した Local Topology の **ソース** と **Topology Points**（ルートの Local Topology だけ） |
| Attribute → Local Field → Local Topology → 放出 | 覚える Local Field を指定した Local Topology のソースと **Topology Points** |

Local の行はエフェクトの中だけで完結し、ほかのエフェクトからは見えません。[Local Field](local-field.md#local-topology) を見てください。

## 1. サンプルを開く（1 分）

1. `Assets/Samples/CpuMeshSurface.lfxproj` を開き、**ファイル → 名前を付けて保存** で自分用のコピーを作ります。
2. **Attribute Graph** カードを開きます。**Procedural Model**（球）のカードには点と三角形の数が出ていて、その下の **Point Set Output**「**Sphere**」のカードに流れます。Output カードには点のサムネイルとタグが出ます。カードをつなぐには、カード下の点から別のカードへドラッグします（下のカードの上の点から、上のカードへドラッグしてもつながります）。空いているところを右クリックするとカードを追加できます。

[![Attribute Graph：プロシージャルの球を Point Set Output「Sphere」へつないだ例](../images/editor/point-set-attribute-graph-ja.png)](../images/editor/point-set-attribute-graph-ja.png)

どの Procedural Model でも使えます。カードで球をトーラスやノットに変えると、パーティクルもそれに従います。

### 1 枚のカードで形状を作る

Attribute Graph で右クリックし、**ノードを追加 ▸ 形状** から 球・箱・円・円柱・円すい・トーラス・平面、または **その他** の形状を選びます。できたカードが*そのまま* Point Set です。名前はカードの一番上にあるので、単純な形状に Point Set Output は要りません。

[![4 枚の形状カード：球、円、モディファイアが 2 つ付いた動く角、葉](../images/editor/point-set-shape-cards-ja.png)](../images/editor/point-set-shape-cards-ja.png)

* **名前：** パーティクル・フィールド・トポロジーが読む名前です。同じ名前の Point Set は 2 つ作れません。つないだカードの元にするだけの形状なら、名前を空にします。
* **形状・分割数・サイズ：** 球と円は**半径**、ほかの形状は軸ごとのサイズです。球は 32 × 16 分割から始まります。円には**向き**もあります。**上向き**は地面に寝て、**前向き**は立ちます（X と Y）。
* **+ モディファイア：** 「ねじる」「曲げる」などを加えます。モディファイアを押すと、オフにする・削除する・値を変えることができます。
* **グラフで開く：** 形状のすべての設定です。今までと同じ Procedural Model のグラフです。
* **しるし** は、その形状でできることを表します。**立体**（閉じていて内側がある）、**面**（面だけ）、**線**、**点** です。ワイヤーの形も同じことを表します。太い線・細い線・破線・点線です。
* **「動く形状: CPU パーティクルには 1 フレーム遅れて見えます。」** は、モディファイアが形状を動かすときに出ます。GPU パーティクルには同じフレームで見えます。

形状の後に Point Attributes・Point Set Weight・Sort Points などのカードを続けるときは、**Point Set Output** を使います。

## 2. 点を確かめる（1 分）

**Point Set Output** のカードをダブルクリックします。Point Set ビューアーは、左に点の 3D 表示、右に全点の値の表を出します。**表示** で **点** と **三角形** を切り替え、**時刻 (秒)** でアニメーションする Procedural Model のその時刻の形を表示します。上の行には点と三角形の数、表面積が出ます。表の行を選ぶと、その点が 3D 表示で強調されます。

ビューアーが開くのは、Procedural Model・Engine Mesh・Skeletal Mesh（基本ポーズ）のときです。パーティクルの点と Topology Points はエフェクトの実行中にしか存在しないので、ビューアーはありません。

[![Point Set ビューアー：球の点・法線・UV チェッカーとアトリビュートの表](../images/editor/point-set-viewer-ja.png)](../images/editor/point-set-viewer-ja.png)

## 3. 表面から出す（2 分）

1. **Effect Graph** に戻り、パーティクルシステム **Radial burst** を開いて、**Spawn** ステージを開きます。
2. **Place on the surface** は **Point Set Sample** です。**Point Set** は **Sphere**、**選び方** は **表面（面積で選ぶ）** です。新しいパーティクルごとに表面の場所を 1 つ選び、大きな三角形ほど多く選ばれます。
3. **Surface attributes**（**Read Point Attributes**）が、その場所を **位置**・**法線**・**UV0**・**色** にします。
4. **Move with the emitter**（**Transform Point**）が位置を Emitter 行列で動かし、法線が外向きの速度を決めます。

[![パーティクルの Spawn ステージ：Point Set Sample → Read Point Attributes → Transform Point → Spawn 出力](../images/editor/point-set-emitter-ja.png)](../images/editor/point-set-emitter-ja.png)

プレビューを再生すると、パーティクルが球の表面から飛び出します。**選び方** を **頂点** にすると点そのものから出ます。**インデックス**（0 以上）を指定すると、ランダムではなくその三角形や頂点を選びます。−1 でランダムです。**番号の扱い** は、番号が数を超えたときの動きです。**折り返す** は 0 に戻り、**最後で止める** は最後の要素のまま、**別の集合に合わせる** は 2 つの集合の数の比で番号を伸ばします（[点 1 つに粒 1 つ](#one-particle-per-point) を参照）。**乱数の系列** が同じなら、Spawn と Update で同じパーティクルに同じ場所が選ばれます。

### 形状から放出：単純なエミッターならノード 1 つ {#emit-from-shape}

**形状から放出** は、上の 3 つの手順を 1 つのノードで行います。場所を選び、その **位置** と **法線** を読み、どちらもエミッターと一緒に動かします。

[![形状から放出：球の内側から出す例](../images/editor/emit-from-shape-ja.png)](../images/editor/emit-from-shape-ja.png)

* **形状：** Attribute Graph の Point Set です。リストの最後の **新規: 球**・**新規: 箱**・**新規: 円** を選ぶと、Attribute Graph に形状を作り、すぐに使います。
* **サイズ：** その形状を読むすべての場所で変わります。読む場所が 2 つ以上あると、その数が出ます。**コピーを作る** で、このエミッター専用の形状になります。
* **選び方：** **内側**・**表面**（面積に合わせて均等）・**縁**（円の縁、または線の上）・**点** です。
* **オフセット** は、形状自身の空間で場所をずらします。**エミッターに従う** は、場所をエフェクトと一緒に動かし、回します。
* **Location** は **Read Point Attributes** に使います（UV0・色・自分のアトリビュート）。形状の内側や円の縁の場所にはありません。
* **法線** は外向きです。**内側** では、どの立体でも真ん中からの向きになります。表面の法線が要るときは **表面** を選びます。
* **内側** は、どの立体も体積に合わせて均等に埋めます。Twist や Taper、少しの Bend を足しても使えます。ただし、真ん中から表面全体が見える形に限ります。ドーナツ形や、大きく曲げた形は埋められません。再生中に変わる形状と、**Point Set Weight** を付けた形状も埋められません。
* 縦と横の大きさが違う円は、円を引き伸ばしたものです。**縁** の場所は細い側に集まります。

形状にできないことは、グレーのまま理由と一緒に残ります。

[![葉の形状：内側と縁がグレーになり、下に理由が出ている](../images/editor/emit-from-shape-reason-ja.png)](../images/editor/emit-from-shape-reason-ja.png)

形状を変えて、使っている選び方が合わなくなると、書き出しは同じ文を出して止まります。

GPU パーティクルの Spawn ステップでも同じように選べます。[GPU パーティクル](gpu-particles.md)を参照してください。

### 形の一部から出す

ソースと **Point Set Output** の間に **Point Set Weight** を入れます（ソース → Point Set Weight → Point Set Output。1 つの Point Set に 1 つまで）。点ごとの選ばれやすさが変わります。

* **アトリビュート** と **チャンネル** で値を選びます。たとえば **色**・**X / R / U** で頂点カラーの赤、**位置**・**Y / G / V** で高さです。
* **Low（重み 0）** と **High（重み 1）** で、その値を 0〜1 の重みにします（High は Low 以上）。三角形の重みは、面積 × 3 つの角の重みの平均です。
* **Low** と **High** を同じ値にするとマスクになり、その値以上の点だけから出ます。位置 Y で Low = High = 0.01 にすると上半分だけから出ます。

* **Skeletal Mesh** の場合だけ、**ボーン（スキンウェイト）** を選び、`Hand_L*, Forearm_L` のようにボーンを並べます（`*` は任意の文字を表します）。各点の重みはそのボーンへのスキンウェイトなので、キャラクターの一部分から出て、動きにも追従します。
* **Engine Mesh**・**Skeletal Mesh**・**Procedural Model** では、**セクション（マテリアルスロット）** を選び、`Visor` や `Body*`、2 番目のセクションなら `#1` のように並べます。そのセクションの三角形は重み 1、ほかは 0 なので、ヘルメットのバイザーだけ、のようにその部分だけから出ます。エンジンのメッシュでは、セクション名はマテリアルスロット名（Unreal）、レンダラーのマテリアル名（Unity）、サーフェス名（Godot）です。Procedural Model はセクション 1 つ（`#0`）です。

Point Set ビューアーには **Weight** 列が出ます（エンジンのメッシュが必要なボーングループとセクションを除く）。すべての重みが 0 のときは重みなしと同じに選ぶので、エフェクトは出続けます。Skeletal Mesh は基本ポーズの値で重みを決めます。

重みをつけた集合では、**インデックス** と **Point Set Count** も選ばれた部分だけを対象にします。インデックス 0 は選ばれた最初の点、1 は次の点、と進むので、選んだ部分だけを順にたどれます。

Skeletal Mesh では、**Read Point Attributes** の詳細ピンに **ボーン番号** と **ボーンの重み** もあります。点に効いている上位 4 本のボーンと、そのスキンウェイトです（三角形上では、いちばん近い角の値）。ほかの集合では 0 になります。

### 点 1 つに粒 1 つ {#one-particle-per-point}

**Point Set Count**（Emission グラフ）は Point Set の点の数を出します。**数える要素** を **三角形 / 線分** にすると三角形の数です。**Initial Burst** の値につなぐと、点 1 つにつき粒がちょうど 1 つ生まれます。重みをつけた集合は選んだ部分だけを数えます。エンジンのメッシュは、エンジンが送ってくるまで 0 です。

Spawn では **パーティクル ID** を **Point Set Sample → インデックス** につなぎ、**選び方** を **頂点** にします。粒 i が点 i の上に生まれます。数の違う 2 つの集合を対応させるには、2 つ目の集合を同じインデックスで、**番号の扱い** を **別の集合に合わせる**、**合わせる集合** を 1 つ目の集合にして選びます。番号 i が ⌊i × この集合の点の数 ÷ もう一方の点の数⌋ になるので、粒が 2 つ目の形の上に均等に広がります。[形から形へモーフ](particle-goals.md#morph-between-shapes) では、これで球をトーラスに変えます。

### 点に色を付ける

**Point Attributes** は、小さなグラフで各点に色を付けます。計算は Point Set を作るときに 1 回だけです。`Assets/Samples/CpuPointAttributes.lfxproj` を開きます。

1. Attribute Graph は、球 → **Point Attributes** → **Point Set Weight** → **Point Set Output**「**Patches**」と流れます。
2. Point Attributes カードの **グラフを編集** を押します。**Point Noise**（点の位置から作るなめらかなノイズ、0〜1）を赤と緑に、青とアルファは 1 にして、**Color** につないでいます。
3. Point Set Weight が赤が 0.55 以上の点だけを残すので（色・X / R / U・Low = High = 0.55）、火花は明るいまだらの上だけに生まれます。Spawn ステージは点の **色** をパーティクルの色につないでいます。
4. ノイズの **Seed** や **Frequency** を変えて再生すると、模様が動きます。Output カードをダブルクリックすると、色の付いた点をビューアーで確認できます。

[![カードの流れになった Attribute Graph：球、Point Attributes、Point Set Weight、サムネイル付きの Output「Patches」](../images/editor/point-set-attributes-ja.png)](../images/editor/point-set-attributes-ja.png)

Point Attributes のグラフの中では、**Point Set Point** で点の **Position**・**Normal**・**Color**・**U** と **V**（UV0）・**Index**・点の数 **Count**・**Fraction**（Index ÷ (Count − 1)）が取れます。ふつうの計算ノードもそのまま使えます。Point Attributes は 1 つの Point Set に 1 つまでで、Point Set Weight の前でも後ろでもかまいません。重みは常に新しい色を読みます。Skeletal Mesh では基本ポーズで色を決め、CPU パーティクルのパーティクルの点と Topology Points では毎フレーム計算し直します。

### 自分のアトリビュート

点が持てる値は色だけではありません。自分のアトリビュートを足せます。Point Attributes カードの **グラフを編集** を押し、**描画出力** を選んで **Point attributes** に、たとえば `Glow:Float, Drift:Float3` と入れます。名前ごとに描画出力の入力が増えるので、各点に持たせたい値をつなぎます（たとえば Point Noise を Glow に）。

パーティクルで読むときは、Point Set Sample（または保存しておいた Location）の後ろに **Read Point Attribute** を置き、**Attribute** に同じ名前を入れて **Type** を選びます。三角形の上では、組み込みのアトリビュートと同じく角の値を混ぜます。GPU パーティクルでも同じように読めます（Read Point Attributes の選択肢で組み込みの後ろに並びます）。

- 名前は英字か `_` で始め、組み込みの名前（Position、Normal、Tangent、UV0、UV1、Color、Binormal、Scale）は使えません。1 枚のカードに 16 個までです。
- 同じ名前はエフェクトの中のどの Point Set でも同じアトリビュートなので、型をそろえます。宣言していない Point Set では 0 を読むので、1 つのパーティクルのグラフで複数のセットを読めます。

### テクスチャを読む {#read-a-texture}

絵で点に色を付けることもできます。Point Attributes のグラフに **Point Texture** を置き、その **Color** を **Color**（または自分のアトリビュート）につなぎます。点の UV の位置のテクスチャの色を、Point Set を作るときに 1 回だけ読みます。

- ピンに **Procedural Texture** をつなぐと、LIBERA FX で作ったテクスチャを読みます。エディターのプレビューでも使え、どのエンジンでも同じに読みます。
- または **Engine texture** でエンジンのテクスチャを選びます（Engine Mesh と同じように割り当てます）。エフェクトの再生時に、エンジンが画素を 1 回送ります（1 辺 2048 まで）。届くまでの色は (0, 0, 0, 0) で、届くと集合を作り直します。エディターのプレビューでは (0, 0, 0, 0) です。
- **UV** で UV0 か UV1 を選びます。**0〜1 の外** は、**繰り返す（Wrap）** で絵を繰り返し、**端の色（Clamp）** で端の色を使います。

色はリニアで、テクセルのあいだは混ざります。細かさは点の細かさで決まります。三角形の上では角の色を混ぜるので、細かい絵には細かく分けた形を使います。Point Texture はシミュレーションの入力で、何も描きません。パーティクルにテクスチャを描くにはマテリアルを使います（[プロシージャルモデル・テクスチャ・マテリアル](procedural-resources.md)）。`CpuLogoMorph` は 2 つの Point Texture で[ロゴからロゴへモーフ](particle-goals.md#morph-between-logos)します。エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

## 4. さらに：Field と Topology（1 分）

`Assets/Samples/CpuPointSetFieldTopology.lfxproj` を開きます。4 つのグラフを順につないだサンプルです。

1. **Attribute Graph**：トーラスを Point Set「**Torus**」にし、`Libera.Seeds` タグを付けます（Point Set Output カードの **タグ…** ボタン）。**Topology Points** がトポロジー「**Lattice**」を Point Set「**Lattice Lines**」に戻します。
2. **World Field**：**Seeds**（**Collect Libera Particles**）がエフェクトから 3 以内の `Libera.Seeds` の点を集め、**入ったものを覚える** で保持します。
3. **World Topology**：ソース「**Seeds**」を **Nearest neighbours**（Spatial）に通し、**◆ Lattice** として出力します。ルートの Direct Draw の **Direct Ribbon Renderer** がそれを描きます。
4. **Effect Graph**：火花の Point Set Sample が **Lattice Lines** を読み、格子に沿って生まれます。

[![ルートサンプルの Attribute Graph：トーラスの Point Set と Lattice の Topology Points](../images/editor/point-set-route-attribute-ja.png)](../images/editor/point-set-route-attribute-ja.png)

[![ルートサンプルの World Field：Seeds が Libera.Seeds の点を集めて覚える](../images/editor/point-set-route-field-ja.png)](../images/editor/point-set-route-field-ja.png)

[![ルートサンプルの World Topology：ソース Seeds → Nearest neighbours → 出力 Lattice](../images/editor/point-set-route-topology-ja.png)](../images/editor/point-set-route-topology-ja.png)

短いルートにもそれぞれサンプルがあります。

* `CpuPointSetField.lfxproj`：Attribute → Field。火花が球の殻を通る間だけ光ります。
* `CpuPointSetTopology.lfxproj`：Attribute → Topology。球の点を近い点とつなぎ、その線に沿って火花が生まれます。
* `GpuPointSetBand.lfxproj`：Attribute → GPU パーティクル。Point Set は動く Procedural Model（Twist・Wave・Noise を付けた Plane）です。粒は面の上のランダムな場所を 1 つ選んで Location を覚え、Update でその場所が今ある位置を読むので、波打つ帯に乗って動きます。

  ![ねじれて波打つ帯に散らばった色とりどりの点](../images/point-set-band.png)

* `CpuParticlePoints.lfxproj`：**パーティクルの点**（Particle Points）。あるシステムの生きているパーティクルを、別のシステムの Point Set にします。
* `DirectPointSetRings.lfxproj`：Attribute → Topology → Direct Ribbon、パーティクルなし（[パーティクルなしで輪を描く](#rings-without-particles)）。
* `CpuPointSetFireworks.lfxproj`、`CpuEventRainSplash.lfxproj`：**イベントの点**（Event Points）。消えたりイベントを発行したりしたパーティクルから、別のパーティクルを出します（[イベントを点にする](#event-points)）。

## パーティクルなしで輪を描く {#rings-without-particles}

Point Set はそのまま描けます。**Attribute Graph → Topology → Direct Ribbon** で、パーティクルシステムは要りません。Topology は **World Topology** でも [Local Topology](local-field.md#local-topology) でもかまいません。置くカードも、描かれる輪も、コストも同じです。このサンプルでは World Topology に置いています。`Assets/Samples/DirectPointSetRings.lfxproj` を開きます。

1. **Attribute Graph：** プロシージャルの **Disk** → **Sort Points**（Y 軸まわりの角度で並べ、UV0.y で輪ごとにストリップを分ける）→ Point Set **Disk**。
2. **World Topology（または Local Topology）：** ソース名 **Disk** の **ソース** → **閉じる** をオンにした **点の順** → **◆ Rim**。
3. **Effect Graph：** 4 つの Direct Draw。それぞれの **Direct Ribbon Renderer** が **◆ Rim** を描きます。各 Draw Matrix が輪の大きさ・傾き・回転（Effect Time × 毎秒の角度）を決めます。

Local Topology に置くときは、ルートの **Local Graph** カードで、Topology のマスの **編集** を開き、手順 2 と同じカードを並べます。◆ 名前はエフェクト内で一意なので、同じ名前を World と Local の両方には置けません。

Point Set が変わらない間、輪は一度だけ作られ、動くのは行列だけです。Disk の中心は 1 点にまとまり、何も描きません。ルートに Direct Draw だけがあるエフェクトには寿命がないので、ゲームが止めるまで輪は回り続けます。

### 形の点の順番

プロシージャルの形は、決まった順番で行ごとに点を出します。**Disk** と **Ring** では 1 行が 1 つの半径の円で、角度 0（+X）から +Z の向きに進み、行の最後の点は最初の点と同じ位置です（継ぎ目）。行は内側から外側へ並び、UV0.y はその行の位置（内側 0、外側 1）です。スプラインは曲線に沿って点を出します。点の順はこの順番どおりにつなぐので、行を別々の線にしたいときは Sort Points で分けます。

### Sort Points {#sort-points}

**Sort Points**（Attribute Graph）は Point Set の点の順番を変え、ストリップに分けることもできます。形（またはアトリビュートのカード）の後、Point Set Output の前に置きます。Point Set 1 つにつき 1 枚です。

| 設定 | すること |
| --- | --- |
| **並べ方** | **元の順のまま**、**軸に沿って**（X・Y・Z に沿った位置）、**中心** を通る **軸のまわりの角度**（軸の先から見て反時計回り。次の軸から始まり、Y 軸まわりなら +Z から）、**中心からの距離**、**アトリビュートの値**（1 チャンネル）。 |
| **軸**、**中心** | 軸に沿って・角度で使う軸、角度・距離で使う中心。 |
| **降順** | 大きい順。同じ値の点は元の順番のままです。 |
| **ストリップ分け** | **1 本**、**等分**（**分割数**、並べた点を 2〜65,536 等分）、**アトリビュートの値ごと**（**ストリップのアトリビュート** / **ストリップのチャンネル** を **ストリップの刻み** で丸めた値ごとに 1 本）。点は各ストリップの中で並べられます。 |

点の順は、ストリップごとに 1 本の線を描きます。Sort Points はセットを作るときに一度だけ行う CPU の処理です。曲線（点がもう曲線に沿って並んでいる）と GPU パーティクルのソースには使えません。

### Constrain Points {#constrain-points}

**Constrain Points**（Attribute Graph、Point Set Output の前）を置くと、点の位置を Constraint が持ちます。毎フレーム点は Gravity で落ち、セットの ◆ トポロジー（例：閉じた Point Order）のつながりの長さに保たれ、すべての読み手は拘束後の点を見ます。Point Attributes の Float 列 **InvMass** を 0 にした点は固定されます。サンプル **DirectRubberBand** は Disk の縁をゴムひものように吊ります。[Constraint](constraints.md#point-sets-constrain-points) を参照してください。

## イベントを点にする：死亡とイベントの発行 {#event-points}

**イベントの点**（Event Points、Attribute Graph）はパーティクルの点に似ていますが、CPU または GPU のシステムのうち **直前のフレームでイベントが起きたパーティクル** だけを持ちます。ロケットが消えた場所から花火を開かせる、雨粒が地面に当たった場所でしぶきを出す、といった使い方をします。

* **イベント**：**死亡**（Life が尽きた、またはグラフが Life を 0 にした）、**イベントを発行**（システムの Spawn または Update グラフの **イベントを発行** ノードが、その時点のパーティクルを記録）、またはその両方です。**切れたつながり** は、代わりに Constraint が切ったつながりを持ちます（[下](#broken-links)）。**水のしぶき** は、Fluid 3D の水が飛ばすしずくを持ちます（[下](#spray-of-water)）。
* 各イベントは 1 つの点になり、属性はパーティクルの点と同じ（Position、Normal = 進む向き、Color、UV0、UV1）で、値はイベントの瞬間のものです。
* 読み手には **1 フレーム前** のイベントが、起きた順（決定的）に見えます。1 システムまたは Constrain Points のある 1 つの Point Set につき 1 フレーム最大 4096 件です（[上限とコスト](limits-and-costs.md) の `event-points-per-frame`）。それを超えた分は捨てて数えます。
* 元は同じスコープのパーティクルシステムで、CPU でも GPU でもかまいません（[GPU パーティクルを元にする](#gpu-event-points)）。

**1 イベントにつき K 個。** 読む側の **Emission** カードで **Point Set Count** の Count を **これまでのイベント数（Event Points）** にし、K を掛けて Requested total に足します。この数は増えるだけなので、イベント 1 つにつき 1 フレーム後に K 個生まれます。**Spawn** では **Point Set Sample**（Pick を **Vertex**、Index = Floor(**生成インデックス** ÷ K)）で、K 個ずつをそれぞれのイベントから始めます。**生成インデックス** は、このステップで生まれたパーティクルの中での順番です。Read Point Attributes でイベントの Position、向き、Color が読めます。

サンプル：

![2 種類の花火：星、柳](../images/firework-samples.png)

* `CpuPointSetFireworks.lfxproj`：消えたロケット 1 つが、その場所で 140 個の火花になります（死亡）。生成インデックス ÷ 140 の余りが組の中での火花の番号で、火花ごとの向きを決めます。ロケットの尾と火花のきらめきは、**イベントを発行** から始まります。中央から丸く開き、飛びながら Point Set の形になる花火です。140 個のうち n 番目の火花は、星の輪郭の n ÷ 140 の位置を読み（Point Set の **Sample Curve**）、そこを **Target** にします。全員が同じ速さで飛び出し、**Spring** がそれぞれを Target へ引きます（[ゴール](particle-goals.md)）。
* `CpuEventRainSplash.lfxproj`：Update で地面より下に来た雨粒が Compare → **イベントを発行** → Life を 0 に設定 を通り、当たり 1 回が 6 個のしぶきになります。
* `GpuFireworks.lfxproj`：すべて GPU で動く柳の花火です。消えた GPU のロケット 1 つが、CPU を通さずに 96 個の GPU の星になり、長い尾を引いて落ちます（[下記](#gpu-event-points)）。

### 切れたつながり {#broken-links}

イベントを **切れたつながり** にすると、直前のフレームで [Constraint](constraints.md) が切ったつながり 1 本が 1 点になります。ロープがちぎれた場所から火花や繊維を飛ばす、といった使い方です。**パーティクルシステム** には、Constraint Solver のある CPU パーティクルシステム、Constraints セクションのある GPU パーティクルシステム、Constrain Points のある Point Set のどれかを選びます。**Break Stretch** は 1 より大きくしておきます。

| 属性 | 値 |
| --- | --- |
| **Position** | 切れたときの、つながりの中央。 |
| **Normal** | つながりの向き。 |
| **Color** | 両端の平均。 |
| **UV0** | 伸びた割合（0.5 = 休止長より 50 % 長い）と、0〜1 の乱数。 |
| **UV1.x** | 休止長（メートル）。 |
| **PointA**、**PointB** | つながりの両端。パーティクルは生成番号（ID）、Point Set は点の Index（Point Set Sample と同じ数え方）。16,777,216 まで正確です。 |

つながりは一度だけ切れるので、イベントも 1 回です。1 フレームの中の順番は両端の番号順で、ソルバーの計算順には左右されません。GPU パーティクルシステムではスロット順で、次の節のイベントと同じように GPU 上で記録します（1 フレーム最大 4096 件）。

### 水のしぶき {#spray-of-water}

イベントを **水のしぶき** にすると、水の [Fluid 3D](fluid.md) の水面のうち、速く、水の外へ向かって動いている場所が点になります。噴流が水たまりに当たる場所や、波が砕ける場所です。**パーティクルシステム** にはその Fluid 3D を選びます。静かな水は点を出しません。

これは **実験的な機能の第 1 段階** です。今は、しずくの多くが水の出どころと落ちる噴流の先端から出て、噴流が水たまりに当たる場所からはあまり出ません。これから変わります。

| パラメーター | 意味 |
| --- | --- |
| **量** | 激しい水面 1 平方メートルが 1 秒に飛ばすしずくの数（5000）。格子を細かくしても大きくは変わりません。 |
| **速さの下限** | これより遅い水は何も飛ばしません。単位は m/s（1）。この 2 倍の速さで、量のとおりに飛ばします。 |

| 属性 | 値 |
| --- | --- |
| **Position** | 水面の上。 |
| **Normal** | そこで水が動く向き。 |
| **Color** | 水の色。 |
| **UV0** | 0〜1 の乱数が 2 つ。 |
| **UV1** | 速さ（m/s）と、「速さの下限」をどれだけ超えたか（0〜1）。 |

* **読めるのは GPU パーティクルだけです。** 生み方は[上](#event-points)と同じです。**これまでのイベント数** × K を Emission の Requested total に足し、Point Set Sample の Index を Floor(**生成インデックス** ÷ K) にします。Velocity は Normal × UV1.x から始めます。しずくは同じフレームで生まれます。
* 流体の格子の 4 × 4 × 4 セルのかたまり 1 つが、1 フレームに最大 1 点を出します。64 × 64 × 64 の格子なら最大 4096 点です。
* 今は Godot（Forward+ と Mobile）で動きます。Unity と Unreal では水がしぶきなしで再生され、ログがその水の名前を 1 回知らせます。こちらは後から対応します。

### GPU パーティクルを元にする {#gpu-event-points}

**System** に GPU パーティクルシステムの名前を入れると、そのイベントを GPU 上で記録します。

* **死亡** はそのまま記録されます。**イベントを発行** には、GPU プログラムの Spawn または Update グラフに **Emit Event** ノード（DSL では `emitEvent(condition)`）を置きます。入力が 0.5 より大きいと、そのステップの始め（年齢を進めたあと）の状態のパーティクルがイベントになります。CPU と同じです。
* パーティクルのスロットごとに、1 フレームで Emit Event と死亡を 1 つずつまで持てます。1 つのセットはシステムの容量（最大 65536）までの点を持ち、Emit Event が先、死亡が後で、それぞれスロットの順です。
* **GPU の読み手**（GPU の Point Set Sample / Read Point Attributes / Point Set Info）には、CPU が元のときと同じく 1 フレーム前のイベントが見えます。
* **CPU の読み手** には GPU の読み戻しで 2〜3 フレーム遅れて届きます。読み戻しが空いていないフレームは飛ばすので、CPU の読み手は一部のフレームのイベントを見逃すことがあります。すべてのイベントを CPU に届けたいときは、CPU パーティクルを元にしてください。
* **GPU のイベント 1 つにつき K 個を GPU で生む。** 読む側が **GPU** パーティクルシステムなら、その Emission で **これまでのイベント数** × K を Requested total に足すと、CPU を通さずにイベント 1 つにつき K 個生まれます。数、生成の範囲、子のパーティクルはすべて GPU で決まり、CPU が元のときと同じくイベントの 1 フレーム後に生まれます。使い方は上と同じです（Point Set Sample の Index = Floor(**生成インデックス** ÷ K)）。K は 1〜1024 の整数です。1 ステップでは、イベントの子がイベントの順に先に生まれ、そのあとにシステム自身のレートとバーストの分が続きます。1 ステップで生まれるのはシステムの容量までで、残りは捨てます。GPU の Constraints とは一緒に使えません。サンプル：`GpuFireworks.lfxproj`。
* 読む側が **CPU** のときは、GPU が元なら Point Set Count の **これまでのイベント数** は使えません。CPU で数えることになり、飛ばしたフレームを数え損ねるためです。代わりに **Points**（このフレームのイベント数）を数えます。

イベントの点は、ほかの Point Set と同じように使えます。GPU パーティクルからサンプルでき、Point Set Output のタグで World Field に出せ、トポロジーの元にもできます。

## GPU パーティクルを元にする {#gpu-particles-as-a-source}

**パーティクルの点**（Particle Points）には GPU パーティクルシステムも、**Topology Points** には GPU パーティクルが作るトポロジーも指定できます。Point Set は毎フレーム GPU が自分で書くので、CPU 側で必要にならない限り CPU へのコピーは起きません。

| 読む側 | 見えるもの |
| --- | --- |
| GPU パーティクル（GPU グラフの Point Set Sample、Read Point Attributes） | **1 フレーム前**のパーティクルや線。CPU の元と同じです。 |
| CPU パーティクル、Emission グラフの Point Set Count、Point Set を集める Field（タグ）、Point Set から作るトポロジー | GPU から読み戻したコピーで、**2〜3 フレーム遅れ**ます。コピーはこうした読み手があるときだけ作ります。 |

元のカードにどちらかが表示されます：**GPU · 読む側には 1 フレーム前が見えます**、または **GPU · CPU の読み手は 2〜3 フレーム遅れの読み戻し · 約 N KB/フレーム**（毎フレーム読み戻す量）。

* 点は生きているパーティクルのスロット順（パーティクルの点）、または作られた点のバッファ順（Topology Points）で、1 つの Point Set に最大 65536 個です（[上限とコスト](limits-and-costs.md) の `gpu-point-set-points`）。それより後は含まれません。各点は Position、Normal（進む向き。トポロジーの点では上）、Color、UV0（年齢 0〜1 とパーティクルの乱数。線ではストリップ上の位置とストリップ番号）、UV1（大きさ。線では幅とストリップ番号）を持ちます。
* GPU トポロジーの点はリボンが描かれる位置（エフェクトのワールド）にあります。CPU トポロジーの点はシミュレーションの空間です。
* **Point Set Weight** と **Point Attributes** は CPU で動くので、GPU の元には付けられません（コンパイル時にエラーになります）。重み付けや色付けは読む側で行ってください。
* 元と読み手は同じ実行スコープ（同じエフェクト、または同じ Spawnable Group）に置きます。
* GPU の元にはビューアーがなく、固定（Bake）もできません。GPU パーティクルはエンジンの中でだけ動くためです。

<a id="use-a-curve"></a>
## 曲線を使う

**Procedural Spline** は、エンジンなしで曲線を作ります。点は曲線の knot、プリミティブは knot の間のセグメントです。

<a id="try-it-sparks-along-a-loop"></a>
### やってみる：ループに沿った火花（3 分）

1. `Assets/Samples/CpuCurveSweep.lfxproj` を開き、プレビューを再生します。2 秒でループを 1 周する点から火花が生まれます。
2. **Attribute Graph** カードを開きます。**Loop curve**（Procedural Spline、閉じる）が、名前 `Loop` の **Point Set Output** につながっています。
3. Point Set Output をダブルクリックします。3D ビューで knot をドラッグすると、火花が新しい形に沿って出ます。
4. パーティクルの Spawn ステージに戻り、**Place on the surface**（Point Set Sample）を選びます。**選び方** は **曲線スイープ（時間で進む）**、**スイープの秒数** は 2 です。**曲線に等間隔（発生ごと）** や **表面（面積で選ぶ）** も試してください。

このようなループを使うサンプルがあと 2 つあります。

* `CpuRibbonFaceCamera.lfxproj`：96 個のパーティクルを小さめのループに等間隔に置き（**曲線に等間隔**）、Chain トポロジーで生まれた順につないで、**ループ** をオンにした **CPU Ribbon Renderer** で描きます。曲線が閉じたリボンとして見えます（[輪にする](ribbon-renderer.md#loop)）。
* `CpuGlowTrails.lfxproj`：6 個のパーティクルが Location を覚え、Update の **Follow Curve** がループに沿って進めながら、そのまわりを回します。それぞれが、ループのまわりを巻く軌跡を残します。

* **曲線**：**Catmull-Rom** はすべての knot を通ります。**Bezier** は、knot のハンドル（knot からのずれ `arrive` と `leave`）でセグメントの形を決めます。
* **閉じる**：最後の knot から最初の knot へ戻るセグメントを足します。

セグメントは長さで選ばれます。そのため **Point Set Sample** の **表面** で、曲線全体に均等にパーティクルが散らばります。位置（Location）で読むと、次の値が得られます。

| 値 | 中身 |
| --- | --- |
| **位置** | 曲線上の点 |
| **接線** | 曲線に沿った向き |
| **法線** | 曲線を横切る向き（ねじれません） |
| **UV0** | x：曲線全体のどこか（0〜1）、y：セグメント内のどこか |
| **UV1** | x：始点からの長さ、y：ロール |
| **従法線**（詳細） | フレームの 3 本目の軸：接線 × 法線 |
| **スケール**（詳細） | knot のスケールを、セグメントに沿って混ぜたもの |

CPU パーティクルでも GPU パーティクルでも、曲線は同じように読めます。曲線以外の Point Set では、**従法線** は 法線 × 接線、**スケール** は 1 です。

### 曲線に沿って出す

**Point Set Sample** の **選び方** には、曲線用の選び方が 3 つあります。

| 選び方 | パーティクルが出る場所 |
| --- | --- |
| **曲線（u の位置）** | **インデックス** で渡した全体の u。長さで 0 が始点、1 が終点です（閉じた曲線では回り込みます） |
| **曲線スイープ（時間で進む）** | u = エフェクト時間 ÷ **スイープの秒数**。導火線のように、出す場所が曲線を進みます |
| **曲線に等間隔（発生ごと）** | 1 ステップで発生したパーティクルを、曲線に均等に並べます。閉じた曲線に 64 個のバーストなら u = 0、1/64、2/64 … |

**表面（面積で選ぶ）** は、これまでどおり長さに比例してランダムに選びます。Location を **Particle Stage Output ▸ Location** に保存すると、パーティクルの u をあとのステージで使えます。

### 曲線に沿って動かす

* **Sample Curve** は、好きな **U** で曲線を読みます。**位置**・**接線**・**法線**・**従法線** と **曲線の Matrix** を出します。Matrix の X・Y・Z 軸は法線・従法線・接線に knot のスケールを掛けたもので、原点は位置です。そのため **Transform Point** に使うと、点を曲線のフレームの中に置けます。**長さ**・**ロール**・**スケール**・**Location** は詳細の中です。
* **Follow Curve** は、パーティクルを毎ステップ曲線に沿って動かし、位置を設定します。Update ステージのシグナルの流れに入れ、**Attributes Output** では位置を書かないでください。u = **開始 U**（**開始 Location** をつなぐと、その全体の u を足します）+ **速さ** × 経過時間 です。**半径** を入れると、パーティクルは法線と従法線の面の中で、**位相** から **角速度**（度/秒）で曲線のまわりを回ります。**終点では**：**ループ** は u を回り込ませ、**止まる** は終点で止め、**消す** は u が 0〜1 を出たらパーティクルを終わらせます。**Matrix** は曲線を置く場所で、つながないと Emitter Input の行列です。Ribbon renderer とつなぐと、らせんを描きます。

GPU パーティクルでも、GPU グラフで同じ選び方と値が使えます。Follow Curve も同じようにパーティクルの経過時間と組み合わせて使えます。

### 再生中に形を選ぶ

**Point Set Sample**・**Point Set Info**・**Sample Curve**・**Follow Curve** の **Point Set** 入力には、形を線でつなげます。CPU パーティクルのステージでは、次のようにします。

1. 形ごとに **Point Set** カードを置き、名前を選びます。
2. カードを 1 つの **選ぶ（Select）** の入力につなぎます。**選ぶ値** に番号か Bool をつなぎます。
3. Select を **Point Set** 入力につなぎます。つながないときは、これまでどおりカードで選んだ名前を使います。

Select につないだ形は、すべてパッケージに入ります。**Location** を覚えているパーティクルは、もう一度サンプルするまで前の形の上にいます。

切り替えずに 2 つの形を混ぜるときは、両方をサンプルし、それぞれの **位置** を読んで **Lerp** で混ぜます。

GPU パーティクルのグラフでは、形ごとにサンプルし、その Location を **Select** につないで、選んだものを読みます。

### Knot を編集する

**Point Set Output** をダブルクリックするとビューアーが開きます。Procedural Spline では **表示** で **Knot** と **セグメント** を切り替えられ、knot を編集できます。

* **表で：** Position、Up、Roll、Scale のセル（Bezier の曲線では Arrive と Leave も）をダブルクリックし、値を入力して Enter を押します。Esc で取り消します。
* **3D ビューで：** knot や Bezier のハンドルをドラッグすると、画面に平行な面の中で動きます。何もないところをドラッグすると視点が回り、ホイールで拡大・縮小します。knot やセグメントをクリックすると、その行が選ばれます。
* **Knot を追加** は、選んだ knot のセグメントの中間に knot を足します（選んでいなければ最後の knot の後ろ）。**Knot を削除** は選んだ knot を削除します。曲線には knot が 2 個以上残ります。

編集はすべてノードの Knots に書き込まれます。選んだ knot には、そこでのフレーム（法線が赤、従法線が緑、接線が青）が表示されます。曲線に沿った小さな赤い線は、法線の向きの変化を示します。

[![Procedural Spline の Point Set ビューアー：曲線と knot、選んだ knot のフレーム、knot の表](../images/editor/point-set-curve-viewer-ja.png)](../images/editor/point-set-curve-viewer-ja.png)

<a id="a-field-along-a-curve"></a>
### 曲線に沿った Field

**Derived Field** の **元** を **Curve** にすると、曲線の Point Set を Field として読めます。**半径** の中のパーティクルを、線へ引き寄せ（**強さ**）、線に沿って押し（**流れ**）、線のまわりで回します（**渦**）。ほかの Field と同じように **Force** をパーティクルの速度に足すと、道すじに沿った風のトンネルになります。[Field](fields.md) を参照してください。

<a id="curves-from-the-engine"></a>
### エンジンの曲線

**Engine Spline** はゲームエンジンのスプラインを読みます。エフェクトが決めるのは **スロット** の名前（たとえば `Rail`）だけで、どのスプラインを入れるかはゲーム側が決めます。1 つのエフェクトをどのコースにも使えます。Procedural Spline と同じ曲線なので、[曲線を使う](#use-a-curve)の内容はすべてそのまま使えます。

* **スプラインの最大数** の分だけ、スロットに曲線を確保します。1 本目は Point Set の名前のまま、2 本目からは `名前#1`、`名前#2` … です（Point Set Sample で名前で選ぶか、それぞれから放出します）。
* 各エンジンでは、エフェクトを置いたオブジェクトのコンポーネント／ノード（Unreal / Unity の **Spline Slots**、Godot の `Path3D`）やゲームコードからスプラインを渡せます（詳細は [SDK・ランタイムの詳細](engine-integration.md) を参照）。
* スプラインが変わるたびにエンジンが送り直すので、再生中に動いたり編集されたりするスプラインにも対応します。届くまでは Point Set は空で、そこからは何も放出されません。

<a id="points-from-the-game"></a>
## ゲームからの点

**External Points** は、ゲームが **スロット** に送る任意の点のリスト（敵の位置、着弾点、経由地など）を受け取ります。点が変わるたびにゲームのコードから更新 API を呼びます（[SDK・ランタイムの詳細](engine-integration.md) を参照）。

位置はワールド座標で、色は省略できます（点ごとに 1 つ）。三角形はないので、Point Set Sample では **頂点** で選びます。ゲームが点を送るまでは Point Set は空です。

<a id="bones-and-sockets"></a>
### キャラクターのボーンとソケット

スロットの点をボーンにできます。エフェクトが決めるのはスロットの名前だけです。どのボーンが入るかは、置いたエフェクトの **Bone Slots**（Unreal / Unity）または `bone_slots`（Godot）で決めます。1 つのエフェクトで、あるキャラクターでは両手を、別のキャラクターでは両足をつなげます。

```
hand_l, hand_r          点 0 が左手、点 1 が右手
foot_l, foot_r          同じエフェクトを足に
finger_*                finger_ で始まる名前すべて。名前順（finger_2 は finger_10 より前）
```

* **点の番号は、リストの中の順番** です。スケルトンの中のボーン番号ではありません。どのエンジンでも同じです。同じ名前を 2 回書けるので、線を最初の点に戻せます。
* `*` は任意の文字を表し、どこにでも書けます。リストにすでにある名前は、パターンからは除かれます。1 つのスロットの点は 256 個までです。
* ぴったり合う名前がないときは、大文字と小文字を区別しません。
* **見つからない名前** も番号を保つので、ほかの点はずれません。その点は最後にいた場所（一度も場所がなければエフェクトの位置）に残り、線はその点を飛ばします。警告が一度だけ、似た名前と一緒に出ます。60 fps なら 1 秒に 2 回ほど、もう一度探します。粒子にはボーンがないことが分からないので、その点は選ばないでください。
* **エフェクトにないスロット名** を書くと、警告が一度だけ出ます。警告には、そのエフェクトにあるスロットの名前が並びます。
* 点は Engine Spline と同じく、エフェクトの空間にあります。ワールドに置くには、**Emitter Input** と **Transform Point** を使います。
* **ボーンに付いて動かす** には、Point Set Sample の **Location** を保存し、Update で点を読み直します。最初に放出するだけだと、粒子はその場に残ります。
* 点が持つのは位置だけです。向きと速さはありません。

各エンジンがスケルトンと名前を探す方法は [SDK・ランタイムの詳細](engine-integration.md#bone-slots) を参照してください。

<a id="shared-points"></a>
### 共有名：1 つのエフェクトで、すべての出し手の点を使う

**受け取り元** を **共有名** にすると、このエフェクトのスロットではなく、たくさんの出し手が 1 つの **共有名** で出した点を受け取ります。同じ点が多くのオブジェクトから来るときに使います。たとえば、城にあるすべてのシャンデリアのろうそくを、1 つのエフェクトで灯せます。

* **名前はアセットに属します。** 共有名は、点を持つアセットの名前から始めます（`SM_Chandelier_A/Candles`、`SM_Hemisphere/Bottom`）。2 つのアセットがどちらも `Candles` を持っていてもぶつかりません。複数をまとめて読むときは、それらを並べた **グループ**（例：`Castle/Candles`）を登録します。
* **名前はプロジェクトに登録します。** プロジェクトは、共有名とその属性（Float〜Float4、最大 15 個）の一覧を持ちます。カードは名前の ID を覚えるので、一覧で名前を変えても読み手はつながったままです。一覧はアシスタントに管理を頼めます（`libera_shared_point_names`）。まだ読まれている名前は、確認しないと消せません。一覧は[レンダーターゲットのスロット](render-targets.md#render-target-slots-project-settings)と一緒に、プロジェクトのプロジェクト設定ファイルに保存されます。みなが同じファイル（チームの共有フォルダーやリポジトリの中のファイル）を指定すれば、みな同じ名前を読みます。設定するまでは、ほかの人には見えないローカルの既定のファイルに入ります。
* **エフェクトが受け取るもの。** すべての出し手の点を、このエフェクトから見た位置で受け取ります。名前の属性と **Alive** が Point Attributes として付きます（Read Point Attribute で読みます）。Alive は点が出ている間は 1 です。出し手が点を消したりいなくなったりすると、その点は最後の位置に Alive 0 のまま 120 フレーム残り、その後で枠が再利用されます。消えたろうそくの炎を、ぱっと消さずにフェードできます。
* **出し手がいないとき。** Point Set は空で、エフェクトは動き続けます。登録と違う属性で出した出し手はまとめられず、ランタイムの統計に数えられます。
* **確認。** 登録されていない名前を読むカードには問題が表示され、属性がわからないのでコンパイルは止まります。依存関係のグラフで、どのエフェクトがどの名前を読んでいるかがわかります。

* **読んでも空のままのとき。** エフェクトが読む名前を 1 秒ほど誰も出さないと、エンジンがその名前を挙げた警告を 1 回だけログに出します。付け忘れたコンポーネントをすぐ見つけられます。

**ゲームから出す。** 点を持つオブジェクト（たとえばシャンデリア）に **Libera Point Source** を付け、共有名を設定します。Unreal（`ULiberaPointSourceComponent`）と Unity（`LiberaFxPointSource`）ではコンポーネント、Godot（`LiberaPointSource`）ではノードです。点は次のものから取ります。

* ソケットやボーン（Unreal）、または選んだトランスフォームやノード（Unity、Godot）
* オブジェクトから見た位置の点（オブジェクトと一緒に動きます）
* 子オブジェクト（1 つにつき 1 点）
* スクリプトがワールド座標で設定する一覧（Set World Points）

**決まった名前の属性は変換されます。** 次の属性は、位置と同じように、ゲームの軸と単位からエフェクトの軸と単位へ LIBERA FX が変換します。ほかの名前は送られたまま届きます。

| 属性 | 型 | LIBERA FX がすること | 読むノード |
| --- | --- | --- | --- |
| **Normal** | Float3 | 軸を変換する（向きなら何でも） | Read Point Attributes |
| **Velocity** | Float3 | 軸と単位を変換する | Read Point Attribute |
| **Rotation** | Float4 | クォータニオン（x, y, z, w）を変換する | Read Point Attribute |
| **Radius** | Float | 単位を変換する | Read Point Attribute |
| ほかの名前 | どれでも | 何もしない（色、重み、番号） | Read Point Attribute |

ゲームは自分の軸と単位のまま送ります。呼び出し方は Unreal、Unity、Godot で同じです。エフェクトには、メートル、X が右、Y が上、Z が前の値で届きます。値は点と同じくワールドの軸に沿っているので、エフェクトを置いたオブジェクトを回したり拡大したりしても変わりません。ゲームがすでに別の内容や、自分で変換した値を Velocity という名前で送っているときは、別の名前にしてください。属性を変えたら、その名前を読むエフェクトをもう一度書き出してください。

点ごとの属性も同じ順に並べます。一覧のソケット、ボーン、トランスフォーム、ノードが見つからないときは、その場所が Alive 0 のまま残るので、後ろの点の番号は変わりません。見つからないものの名前は、エンジンが警告として 1 回だけログに出します。コンポーネントは毎フレーム出すので、点はオブジェクトについていきます。無効にしたり消したりしたとき、またはレベルを閉じたときに名前から抜け、点は Alive 0 になってフェードします。オブジェクトをいつ読み込むかはゲームが決めます。LIBERA FX が共有名のために何かを読み込むことはありません。どのシャンデリアも同じ名前で出し、1 つずつが別の出し手になります。サンプル **CpuSharedChandelier** を試してください。1 つのエフェクトで、レベルのすべてのシャンデリアのろうそくを灯します。エンジンごとの関数名は [SDK・ランタイムの詳細](engine-integration.md#shared-point-sources) にあります。

<a id="use-engine-meshes"></a>
## エンジンのメッシュを使う

* **Engine Mesh** はエンジンのスタティックメッシュを指定します。ほかのエンジンアセットと同じようにバインドし、再生時にエンジンがメッシュを渡します。エディターでは、エンジン接続でエンジンがつながっている間、Point Set ビューアーに表示されます。
* **Skeletal Mesh** はスキンメッシュを指定します。エフェクトを置いたオブジェクトのスキンメッシュのポーズとモーフターゲット／ブレンドシェイプに追従します。面積による選び方と重みは基本ポーズで決まります。ビルド後のゲームで CPU アクセスできないメッシュの設定は [SDK・ランタイムの詳細](engine-integration.md) を参照してください。
* **軸・単位・配置**：エンジンは頂点位置・法線・接線・ボーンポーズ・モーフ差分をそれぞれの座標系（Unreal：Z アップ・cm・左手系、Unity：Y アップ・m・左手系、Godot：Y アップ・m・右手系）で渡し、LIBERA FX が effect space（メートル、X 右・Y 上・Z 前）へ変換します。点は **メッシュ自身のローカル空間 → effect space** であり、レベル上に置かれたアクターのワールド位置・回転・スケールは入りません（エフェクトをそのアクターに付けるか、**Owner Matrix** ノードをつないでください）。
* **ピボットと高さウェイト**：点はメッシュ自身の原点（ピボット）からの位置で、ピボットはアセットごとに違います（根元・中心など）。アセットの上端や先端からだけ出したいときは、**Point Set Weight** で **Position** の **Y / G / V** を使います。これは変換後の effect space での、ピボットからの高さ（メートル）です。Low と High は高さで、割合ではありません。根元にピボットがある 2 m の木なら Low = High = 1.8 で上の 20 cm、中心にピボットがあるなら 0.8 にします。先端をはっきり狙うときは、Point Set Sample で **Vertex**（点）を選んでください。面（Surface）で選ぶと、先端に触れている三角形の全体（ほかの角まで）からも出ます。
* **Binormal** はどのエンジンでも向きが変わりません。Godot の右手系のメッシュは effect space（左手系）へ鏡映されるので、接線の符号も一緒に反転し、**Binormal**（法線 × 接線）がメッシュ上と同じ向きを指します。

## 点をエフェクト間で共有する {#point-set-libraries}

多くのエフェクトが同じ形から出す場合（剣の刃、ロゴ、スキャンした岩など）、その形を一度 **Point Set ライブラリ** として保存し、すべてのエフェクトから読めます。ライブラリを直すと、読んでいるエフェクトは次のビルドでそれに従います。

* Procedural または Engine Mesh のソースにつながった **Point Set Output** を選び、名前を入力して Node Properties の **Point Set ライブラリとして保存** を押します。出力より前のノードがライブラリファイル（`.lfxpoints`）として **Group ライブラリのディレクトリ**（**設定 → プロジェクト → プロジェクトとフォルダー**）に保存され、出力は **From = Point Set ライブラリ** の **External Points** カード経由でそれを読むようになります。カードには **ライブラリ：名前（リビジョン n、ハード / ソフト）** と表示されます。
* 別のエフェクトでは、一覧からライブラリの Point Set を選んで **ライブラリを使う** を押します。エフェクト内での名前は `<ライブラリ>/<出力>` です。
* **読み込み** で、点がゲームに届くタイミングを選びます。
  * **ハード (エフェクトと一緒)**：点はエフェクトのパッケージに入り、再生した時点で揃っています。
  * **ソフト (エンジンが読み込む)**：パッケージにはライブラリの名前だけが入ります。読むライブラリの出力ごとに *スロット* が 1 つあります。書き出しダイアログのファイルの種類で **エフェクトバンドル**（`.lfxbundle`）を選んで書き出してください。バンドルには、エフェクトと、出力ごとのライブラリファイル（`.lfxpts`）が入ります。そのバンドルをエンジンにドロップします。エフェクトはドロップした場所に入ります。ライブラリはプロジェクトの **ライブラリフォルダー** に入り、すべてのエフェクトで共有されます。フォルダーの場所は次のとおりです。Unreal は **Project Settings → Plugins → LIBERA FX Libraries**、Unity は **Project Settings → LIBERA FX Libraries**、Godot は **Project Settings → Libera Fx → Import → Library Folder** です。フォルダーを設定していないときは、エフェクトの隣に入ります。同じライブラリファイルがすでにあれば、それを使います。バンドルのリビジョンのほうが新しいときは、そのファイルを更新します。同じバンドルを取り込み直すと、前に書いたファイルを、移動したあとでもその場所で更新します。2 つ目のコピーは作りません。Godot では、書いたファイルの場所を、バンドルの隣の `<バンドル>.lfxbundle.assets.tres` が覚えています。バンドルと一緒にバージョン管理に入れてください。読めなくなったときは、[どうするかを Godot が聞きます](engine-integration.md#texture-assets)。スロットへの割り当ては自動で行われます。ライブラリが読み込まれるまでエフェクトは始まらないため、点のないフレームは描かれません。割り当てのないスロットがあると、取り込み時と再生時に、ライブラリの名前・ID・出力を示して知らせます。
  * **エンジンでライブラリを差し替える**：出力名と点の種類（点か曲線か）が同じ別の `.lfxpts` をスロットに割り当てます。割り当てる場所は、Unreal では Spawnable アセットの **Soft Libraries**、Unity では `.lfxp` のインポート設定の **Soft Libraries**、Godot では `.lfxp` のインポートオプション `soft_libraries/slot_N` です。エフェクトがそのライブラリから読む組み込みの列も、すべて持っている必要があります（たとえば固定した点には Tangent と UV1 がありません）。余分な列はあってもかまいません。合わないライブラリは断られ、理由が表示されます。列が足りないときは、その列の名前も表示されます。
* **ローカルにする** は、カードの代わりにライブラリのノードをエフェクトに入れ、このエフェクトだけで変えられるようにします。
* ライブラリに入れられるのはソースだけです：Procedural・Procedural Spline・Engine Mesh の点と、ソースと出力の間の **Sort Points** と **Point Set Weight** です。Point Attributes、Use Frozen、Constrain Points、パーティクル、イベント、Skeletal Mesh、Engine Spline、ゲームからの点は入れられません。Sort Points と Point Set Weight は、ライブラリを読むエフェクトそれぞれに組み込まれます。ユーザー属性の列はエフェクト自身の Point Attributes から作られます。そのため、エンジンで `.lfxpts` を差し替えて変わるのは、点と組み込みの列だけです。
* パッケージには、いくつのカードが読んでいても同じライブラリの点は 1 回だけ入り、ゲームでは使っているエフェクトがある間 1 回だけ作られます。ロックしたライブラリは変更できません。どのエフェクトがライブラリを読んでいるかは **依存関係** で確かめられます。

## Point Set を固定する

作るのに手間のかかる Point Set は固定できます（細かい Procedural Model や、たくさんの点にかける Point Attributes など）。**Point Set Output** を選び、ノードのプロパティで **焼き込み** を押してください。エディタは 0 秒の時点の点を作り、その結果をノードに保存します。保存するのは、位置、法線、Point Attributes のあとの色、uv0、三角形または線です。**固定した点を使う** がオンになり、パッケージはソースの代わりにその点を持ちます。ゲームの中で点を作る手間がなくなり、どのエンジンでも同じに再生されます。

* Point Set のグラフをあとから変えると、状態の行に「古くなっています」と出ます。もう一度 **焼き込み** を押してください。
* **焼き込みを消す** を押すと「固定した点を使う」がオフになり、ライブのソースに戻ります。固定したデータは、次に焼き込むまでノードに残ります。
* カーブはもともと軽いので、固定しません。エンジンから来る点（Engine Mesh、Skeletal Mesh、Engine Spline、External Points）は、エディタでは固定できません。
* 色のほかに自分で作った Point Attributes は固定されません。それが要る Point Set はライブのままにしてください。
* コマンドラインから Point Set をベイクすることもできます（[一括変換・ビルド連携](batch-conversion.md) を参照）。

## うまくいかないとき

* **ダブルクリックするとステータスバーに「…Procedural Model か Engine Mesh をつないでください」と出る**：Point Set Output の **ソース** に Procedural Model・Engine Mesh・Skeletal Mesh がつながっていません（パーティクルの点と Topology Points にはビューアーがありません）。
* **「…names both a Field and a Point Set」**：Topology のソースは両方から名前を探します。どちらかの名前を変えてください。
* **Engine Mesh からパーティクルが出ない**：エンジン側でアセットがバインドされているか確認します。Skeletal Mesh の場合は、そのアセットのスキンメッシュが、エンジンが探す場所（上記）にあるか確認します。
* **Topology Points のエラー**：Topology Points が読めるのは、CPU / GPU パーティクル・覚える Field・メッシュの Point Set から作ったトポロジーです。リボン点リスト / 点履歴のトポロジー、合成を含むトポロジー、別の Topology Points から作ったトポロジーは読めません。
* **「…comes from GPU particles: Point Set Weight runs on the CPU…」（または Point Attributes）**：GPU の元からそのカードを外してください。[GPU パーティクルを元にする](#gpu-particles-as-a-source) を参照。
* **GPU の元を読む CPU パーティクルが遅れて見える**：仕様です。CPU の読み手には 2〜3 フレーム前の読み戻しが見えます。ぴったり追従させたいときは GPU パーティクルで読んでください。
