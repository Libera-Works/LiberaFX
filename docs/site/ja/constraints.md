---
title: Constraint Solver
---

[ホーム](index.md) · [Constraint](constraint.md) · [Topology Graph](particle-topology.md) · [CPU Particle](cpu-particles.md)

# Constraint Solver

> **対象：** ロープ・布・鎖を作るエフェクトアーティスト・デザイナー。サンプルの中身、組み立て方、すべての設定、数の上限を説明します。何が作れるかは、先に [Constraint](constraint.md) を見てください。

**Constraint Solver** は、つながった点どうしを、つながりが最初に現れたときの距離へ引き戻します。つなぐ相手は、◆ Topology から読みます。パーティクルにも、Point Set にも使えます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## サンプルを開く

![Constraint の例：CpuConstraintRope（先頭を InvMass=0 で固定）と CpuConstraintCloth（上端行を固定した 14×10 の布）](../images/diagrams/constraints-rope-cloth.png)

`Assets/Samples/CpuConstraintRope.lfxproj`、`CpuConstraintCloth.lfxproj`、`CpuConstraintClothOnBall.lfxproj`、`DirectRubberBand.lfxproj` を開いてください（AI チャットや MCP クライアントに依頼して追加することもできます）。

- **CpuConstraintRope**：横一列に生まれる 24 個の粒。パーティクルの Topology Graph が **Chain** で ◆ Rope links につなぎます。先頭が固定され、残りがロープのように振り下ろされます。Ribbon レンダラーが ◆ Rope links をより糸の模様で描き、スプライトが見えるのは最後の粒、先端の玉だけです。
- **CpuConstraintCloth**：一番上の行を固定した 14 × 10 の布。◆ Cloth links が各粒を右と下の粒に（2 つの Custom Topology の Merge）、◆ Cloth bend が 2 つ先の粒につなぎ、突風にはためきます。
- **CpuConstraintClothOnBall**：固定していない 28 × 28 の布が、球と床の上に落ちます。Constraint Solver の上に置いた 2 枚の **[Constraint Shape](#constraint-shapes)** がどの点も両方の形の外に保つので、布は球にかぶさってひだを作ります。
- **DirectRubberBand**：パーティクルを使いません。Disk の縁を Point Set にし、**Constrain Points** で点の位置を Constraint に持たせ、Point Order で閉じた輪 ◆ Band にして Direct Ribbon で描きます。輪は 2 点で吊ったゴムひものように垂れ下がります。
- **DirectSharedChains**：これもパーティクルを使いません。1 つのエフェクトがレベルにあるすべてのシャンデリアの鎖を垂らし、Field が揺らします（[共有ポイント](#shared-chains)）。ゲームが点を渡すまでは何も表示しません。

## パーティクル

### 1. Spawn で粒を並べる

**Burst** を粒の数（Rate 0）にして一度に生むと、最初のステップから形全体がそろいます。**パーティクルステージ入力 → ID** は最初の粒が 1 なので、1 を引くと生まれた順番 `k` になります。

- **ロープ：** 粒 `k` を直線上の `k × 間隔` に置きます。
- **布：** 1 行 `width` 粒なら、列は `k mod width`（**剰余**（Modulo））、行は `(k − 列) / width`。粒を `(列 × 間隔, −行 × 間隔, 0)` に置きます。

### 2. Topology でつなぐ {#link}

パーティクルの **Topology Graph**（または World Topology）で粒の ◆ Topology を作ります。ロープなら **Chain**、格子なら **カスタム Topology**（Custom Topology）（Link To）、近くの粒どうしなら **Spatial** などです。2 点をつなぐルールはすべてつながりになります：Chain、Point Order、Spatial、Propagation、Shortest Path、Sequential、Custom。**Trail** と **Radial** は粒の組を作らないので使えません。**Merge** は複数のルールのつながりをすべて合わせます。

Constraint は Topology が前のステップの終わりに作ったつながりを読むので、新しいつながりは現れた 1 ステップ後に効きます。休止長は、そのつながりを初めて使うステップ（その Update の後）での 2 粒の距離です。並べた形がそのまま保たれる形になります。

### 3. InvMass で粒を固定する {#pin}

Spawn の **パーティクルステージ出力**（Particle Stage Output）の詳細ピンを開き、**InvMass**（質量の逆数）をつなぎます。1 が既定で自由に動き、0 で固定されてソルバーは動かしません。間の値は重い粒になります。負の値や有限でない値も固定です。

- ロープの先頭を固定：`InvMass = min(k, 1)`（**Min** の B = 1）。
- 布の一番上の行を固定：`InvMass = min(行, 1)`。

固定した粒も自分の Update は実行されるので、アニメーションさせられます。止めておくには Update で力に InvMass を掛けます。**パーティクルステージ入力 → InvMass** を **Scalar To Vector3** でベクトルにし、重力（と風）に掛けてから **移動積分 → Acceleration** へつなぎます。

隣の詳細ピン **RestScale** は、粒のつながりの静止長の倍率です。つながりは両端の平均を使います。既定は 1 で、すべての粒を 0.5 にすると長さが半分になり、負の値は 0 と同じです。Update で書くと、ロープを時間とともに縮めたりゆるめたりできます。

### 4. Constraint Solver を置く {#solver}

パーティクルの Flow で、**更新** と **Topology** の間にある **Constraint** カードの **グラフを編集** を押し、**Constraint Solver** を追加します。**伸びのつながり** で ◆ Topology を選びます。

![Constraint カードのある CPU パーティクルの Flow と、開いた Constraint。3 枚の Constraint Shape の下に Constraint Solver がある](../images/diagrams/constraint-cards-ja.png)

中のカードは上から下へ並びます。上に [Constraint Shape](#constraint-shapes)、いちばん下に Constraint Solver を 1 つ置きます。Update からつなぐ線はなく、数学のノードも入りません（[動く形](#moving-shapes)の行列だけは置けます）。`InvMass` と `RestScale` は Spawn か Update で書きます。Constraint Solver のない Constraint は何もしません。

Constraint は、全粒の Update が終わった後に、ステップごとに必ず 1 回動きます。位置を補正し、そのステップで動いた量から速度を決めます。生きたつながりのない粒は Update で決まった位置と速度のままです。

| 設定 | 意味 |
| --- | --- |
| **伸びのつながり**（Stretch links） | 長さを保つつながりの ◆ Topology。このシステムの粒をつなぐものです。 |
| **曲げのつながり**（Bend links） | 任意の 2 つ目の ◆ Topology。曲げの柔らかさで解きます（例：2 つ先とのつながり）。形が折れ曲がりにくくなります。 |
| **反復回数**（Iterations、1〜32） | サブステップごとにつながりを補正する回数。多いほど伸びやすさどおりの硬さに近づきます。 |
| **サブステップ**（Substeps、1〜8） | ステップを細かく分けます。速い動きや長いロープが保ちやすくなります。サブステップ × 反復回数の分だけ解きます。 |
| **伸びやすさ**（Compliance） | 硬さ。0 で長さを保ち、大きいほどゴムのように伸びます。反復回数・サブステップ・フレームレートによらず同じだけ伸びます。 |
| **曲げの柔らかさ**（Bend Compliance） | 曲げのつながりの同じ設定（既定 0.001）。 |
| **減衰**（Damping、0〜1） | 毎ステップ動きを弱めます。少し（0.01）でぶるつきが収まります。 |
| **切れる伸び率**（Break Stretch） | 0 で切れません。1 より大きいと、休止長のその倍率を超えて伸びたつながりが切れます（1.5 = 50 % 伸び）。切れたつながりは両方の粒が生きている間切れたままです。同じ ◆ の Ribbon は[そこで切れます](#torn-ribbon)。切れた場所は [Event Points](point-sets.md#broken-links) で読めます。 |
| **衝突の半径**（Collide radius） | すべての [Constraint Shape](#constraint-shapes) から点を離しておく距離（メートル）。ロープの太さの半分です。既定 0。 |
| **衝突の摩擦**（Collide friction、0〜1） | 形に触れている点が、1 ステップで失う滑りの割合。反復回数とサブステップによらず同じです。0 で自由に滑り、1 で止まります。 |

**パーティクルステージ入力 → Tension** は、次の Update でその粒のつながりがどれだけ伸びていたか（`|長さ / 休止長 − 1|` の最大、休止で 0）を返します。伸びたロープの色付けなどに使えます。

## Point Set：Constrain Points {#point-sets-constrain-points}

Attribute Graph で、Point Set のソースと **Point Set Output** の間に **Constrain Points** を置きます。すると点の位置を Constraint が持ちます。毎フレーム **Gravity** と **Field** の Force で動かし、◆ Topology のつながりに沿って補正し、Constraint が直した後の点を Point Set の名前で公開します。Topology、Direct Draw、パーティクルなどすべての読み手は Constraint が直した後の点を見ます。

- **伸びのつながり** / **曲げのつながり** には **Source** がこの Point Set の ◆ Topology を選びます。例：Topology Source（その Point Set）→ **点の順**（閉じる）→ Topology Output。
- Point Attributes カードで Float として宣言されていれば、次の列を読み書きします：**InvMass**（0 でソースが置く位置に固定、既定 1）、**RestScale**（その点のつながりの休止長の倍率、既定 1。負の値は 0 と同じ）、**Tension**（Constraint が書き込む）。
- **Field** には、エフェクトの ◇ Field（風など）を選びます。フレームの始めに各点がある位置で Force を読み、**Field の強さ**（既定 1）を掛けて Gravity に足します。固定した点は動きません。エフェクトの流体も名前で選べます。流れが風のように点を押します。Constraint は CPU で動くので、流体を読むのは 2〜3 フレーム遅れます。
- そのほかの設定は Constraint Solver と同じです。[Constraint Shape](#constraint-shapes) も同じチェーンに置きます。
- Procedural Model・Engine Mesh・External Points・共有ポイント・固定した点で使えます。スプライン・Skeletal Mesh・Topology Points には、まだ Constraint を付けられません。パーティクルは Constraint Solver を使います。

### レベルのすべての鎖を 1 つのエフェクトで {#shared-chains}

Constrain Points は[共有ポイント](point-sets.md)でも使えます。1 つのエフェクトで、レベルにあるすべてのシャンデリアの鎖を垂らして揺らせます。`Assets/Samples/DirectSharedChains.lfxproj` を開いてください。

- Libera Point Source 1 つが **1 本の鎖**で、順番は点の順です。点の ID の上位 32 ビットを変えると、1 つの Point Source から何本も作れます。
- 共有の名前に **InvMass** を Float 属性として登録し、フックの点に 0 を渡します。その点は自分のオブジェクトに付いて動きます。
- 無効にした、または破棄した Point Source の鎖は、そのフレームで消えます。点は 120 フレームのあいだ最後に垂れていた場所に残り、**Alive** が 0 になるので、別のものをそこで消していくこともできます。
- 点は、ある間ずっと位置と速度を保ちます。ほかの Point Source が増えても減っても変わりません。Point Source が点の順番を変えると、つながりは新しい順番になります。
- エフェクトが動いても、鎖はワールドの同じ場所に残ります。
- Point Source ごとに分かれるのは **点の順** だけです。**Spatial** は別の Point Source の近い点どうしもつなぎます。Constraint がないとき、Point Order はすべての Point Source の共有ポイントを 1 本の線でつなぎます。

## 解きながら衝突する：Constraint Shape {#constraint-shapes}

Update の床や球は、つながりを解く前に働きます。そのため、つながりが点を中へ引き戻すことがあります。**Constraint Shape** は、つながった点を毎反復の中で押さえるので、つながりと形が食い違いません。1 枚のカードが 1 つの形です。1 つの Constraint に 8 枚まで置けます。

![CpuConstraintClothOnBall：球の上にある布、球に落ちていく布、球と床で止まった布](../images/diagrams/constraint-cloth-on-ball.png)

| 場所 | 置き方 |
| --- | --- |
| CPU パーティクル | パーティクルの **Constraint** を開き、**Constraint Solver** の上に **Constraint Shape** を置きます。カードの下の点から下のカードへドラッグしてつなぎます。 |
| Point Set | Point Set のチェーンで、**Constrain Points** の前か後ろに **Constraint Shape** を置きます。 |
| GPU パーティクル | [Constraints セクション](gpu-particles.md#gpu-constraints)の **形を追加** を押します。 |

| 設定 | 意味 |
| --- | --- |
| **形状** | **平面**、**球**、**箱**。 |
| **法線**、**オフセット** | 平面：点は法線の側、法線の向きに **オフセット** メートルの位置より先に留まります。 |
| **中心**、**半径** | 球。点の空間で指定します。 |
| **中心**、**半分の大きさ** | 箱。点の空間の軸にそろいます。 |
| **内側** | 球と箱：点は外ではなく中に留まります。 |
| **行列**（ピン） | 任意：形の置き場所です。[動く形](#moving-shapes)を参照してください。CPU パーティクルと Point Set で使えます。 |

* **衝突の半径** と **衝突の摩擦** は Constraint 側にあり、すべての形に効きます。
* 形はカードの順に押します。2 つが食い違うところでは、最後の形が勝ちます。
* 固定した点（`InvMass` 0）は動きません。生きたつながりのない点は押さえません。そうした点には Update の [Collide ノード](cpu-particles.md)を使います。
* 跳ね返りはありません。形は位置を補正するだけです。
* ほかの設定はエフェクトの定数です。形を動かすのは行列だけです。

### 動く形 {#moving-shapes}

形と同じグラフの中に **親の行列**、**位置・回転・スケール**、**行列を作成**、**行列の積** のどれかを置き、形の **行列** ピンへつなぎます。**親の行列** をつなぐと、形はエフェクトの持ち主に付いていきます。たとえばマントの下の体です。

* 行列の位置と回転で、形が動いて回ります。拡大縮小で大きさが変わります。球は 3 つのうちいちばん大きい値を使います。
* 形は自分の速さで押します。当たった点は形と一緒に進みます。**衝突の摩擦** が 0 より大きいと、上に乗ったものも一緒に運びます。
* 最初のステップでは、形に速さはありません。持ち主が離れた場所へ飛ぶと、形はその道のりを 1 ステップで進みます。
* 行列は点の空間で働きます。このエフェクトの Point Set の点はエフェクト自身の空間にあるので、そこで親の行列を使うのは、ワールドにある共有の点のときだけにします。
* GPU パーティクルの形はまだ動きません。

## 切れるリボン {#torn-ribbon}

**切れる伸び率** が 1 より大きいと、**Stretch** か **Bend** の ◆ Topology を描く Ribbon は、切れたつながりのところで帯を終え、その先から新しい帯を始めます。切れたのと同じフレームで反映されます。設定は要りません。同じ ◆ の **Topology Points** の線もそこで終わります。

* 閉じた線（輪）は、最初に切れたつながりのところで開きます。切れた線は、レンダラーの **Loop** でも閉じません。
* 両側のつながりが切れた点は何も描きません。帯には 2 点が要るためです。
* **タイル (ワールド)**（Tile (World)）の UV は切れ目の先へ続くので、残りの線のテクスチャは飛びません。
* 同じパーティクルでも別の ◆ を描く Ribbon は、同じ 2 点を結んでいても切れません。
* CPU パーティクルと **Constrain Points** で働きます。GPU パーティクルの Ribbon はまだ切れません。

## 制限

- Constraint Solver は CPU パーティクルシステムに 1 つ、その Constraint の中に置きます。Constrain Points は Point Set に 1 つ。その CPU パーティクルはエフェクトの直下に置きます。Spawnable Group の中では使えません。Constraint Solver のあるエフェクトは、Effect ノードで置けます。
- 1 つの Constraint に置ける Constraint Shape は 8 つまで。どの形も、つながった点ごとに毎反復で調べます。
- 1 点のつながりは最大 16 本。それを超えるつながり（全体で 262144 本を超えるもの）は無視されます。
- 処理量は 点数 × つながり × 反復回数 × サブステップで増えます。数百点で 16 回なら軽い処理です。伸びやすさが 0 のロープが伸びるときは反復回数かサブステップを上げます。

## GPU パーティクル

GPU パーティクルでは、GPU パーティクルのプログラムにある **Constraints** セクションを使います。解くこと自体が全粒に対する独立したパスだからです。つながりは同じようにパーティクルの ◆ Topology から来ます（Stretch と Bend のつながり、切れる伸び率、Constraint Shape、`RestScale`、`Tension`）。GPU パーティクルのリンクは 1 粒あたり最大 8 本です。切れたつながりは [イベントの点](point-sets.md#broken-links) でも読めます。[GPU パーティクル](gpu-particles.md#gpu-constraints) を参照してください。

## 次のステップ

- 点をつなぐルールは [Topology](topology.md)。
- Spawn と Update の基本は [CPU Particle](cpu-particles.md)。
- 目標へバネで戻すには [Goal](particle-goals.md)。
- [ノードを調べる](node-reference.md)。
