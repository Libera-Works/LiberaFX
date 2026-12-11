---
title: ロープ・布（Constraint）
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md)

# Constraint：ロープ・鎖・布を作る

**Constraint Solver** はパーティクル同士をつなぎとめます。各粒を近くの粒とつなぎ、毎ステップ、つながった粒どうしを最初にそろったときの距離へ引き戻します。一列に並べた粒はロープや鎖に、面に並べた粒は布や旗になります。粒をその場に固定したり、伸びすぎたつながりを切ったりもできます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## サンプルを開く

![Constraint の例：CpuConstraintRope（先頭を InvMass=0 で固定）と CpuConstraintCloth（上端行を固定した 14×10 の布）](../images/diagrams/constraints-rope-cloth.png)

2 つのサンプルで全体の組み方がわかります。`Assets/Samples/CpuConstraintRope.lfxproj` か `Assets/Samples/CpuConstraintCloth.lfxproj` を開いてください（AI チャットや MCP クライアントに依頼して追加することもできます）。

- **CpuConstraintRope**：横一列に生まれる 24 個の粒。先頭が固定され、残りがロープのように振り下ろされます。
- **CpuConstraintCloth**：一番上の行を固定した 14 × 10 の布。Bend つきで、突風にはためきます。

パーティクルの **Spawn** と **Update** のグラフを開くと、次の 3 つの部分が見られます。

## 1. Spawn で粒を並べる

つながりは粒が生まれた順番で決まるので、その順番どおりに並べます。**Particle Stage Input → ID** はシステムで最初の粒を 1 として数えます。1 を引くと生まれた順番 `k`（0, 1, 2 …）になります。

- **ロープ**：粒 `k` を直線上の `k × 間隔` に置きます。
- **布**：1 行 `width` 個なら、列は `k mod width`（**Modulo**）、行は `(k − 列) / width` です。粒を `(列 × 間隔, −行 × 間隔, 0)` に置きます。

**Burst** を粒の数に（Rate は 0 に）して一度に生むと、最初のステップから形がそろいます。つながった 2 粒が最初に両方そろったステップの、Update 後の距離が「自然な長さ」になるので、並べた形がそのまま保たれる形になります。

## 2. InvMass で粒を固定する

Spawn の **Particle Stage Output** の詳細ピンを開き、**InvMass**（質量の逆数）をつなぎます。既定の 1 は自由に動き、0 は固定（ソルバーが動かさない）です。間の値は重い粒（動きにくい粒）になります。負の値や有限でない値（NaN、無限大）も固定として扱います。

- ロープの先頭を固定：`InvMass = min(k, 1)`（**Min**、B = 1）。
- 布の一番上の行を固定：`InvMass = min(行, 1)`。

固定した粒も自分の Update は実行するので、アニメーションさせることができます。止めておきたいときは、Update で力に InvMass を掛けます。**Particle Stage Input → InvMass** を **Scalar To Vector3** でベクトルにし、重力（や風）に掛けてから **Integrate Motion → Acceleration** へつなぎます。

## 3. Update に Constraint Solver を置く

Update に **Constraint Solver** を追加し、チェーンの最後のノード（ふつうは **Particle Stage Output**）の **Then** を **Solve** ピンへつなぎます。すべての粒の Update が終わったあとに動くので、力で動いた位置を見て補正し、そのステップで動いた距離から、つながっている各粒の速度を決め直します。補正と減衰を受けるのは、そのステップで生きたリンクを 1 本以上持つ粒だけです。リンクのない粒（相手がまだ生まれていない、死んだ、リンクがすべて切れた）は、Update で決まった位置と速度のままです。

| 設定 | 意味 |
| --- | --- |
| **パターン** | **Chain**：前後の粒とつなぎます。**Grid**：左右の粒と、上下の行の粒とつなぎます。 |
| **Strand**（Chain） | 1 本の紐の粒数。紐どうしはつながらないので、Strand 16 で 48 粒なら 3 本になります。 |
| **Width**（Grid） | 1 行の粒数。 |
| **Bend** | 2 つ先の粒（Grid では 2 行先も）と弱くつなぎ、折れ曲がりにくくします。 |
| **Iterations**（1〜32） | サブステップごとにつながりを補正する回数。多いほど Compliance で決めた硬さに近づき、重くなります。Compliance が 0 より大きいときは、回数を変えても柔らかさは変わりません。 |
| **Substeps**（1〜8） | ステップを細かく分けます。サブステップごとに粒を少しずつ進めてからつながりを補正し直すので、速い動きや長いロープが崩れにくくなります。ソルバーは Substeps × Iterations 回補正します。 |
| **Compliance** | 硬さを決めます。0 で長さを保ち、大きいほどゴムのように伸びます。柔らかいつながりの伸びは、Iterations、Substeps、フレームレートを変えても同じです。 |
| **Bend Compliance** | Bend のつながりの柔らかさ（既定 0.001、少し柔らかめ）。 |
| **Damping**（0〜1） | 毎ステップ動きを弱めます。少し（0.01）でぶれが落ち着き、大きいと水あめの中のような動きになります。 |
| **Break Stretch** | 0 なら切れません。1 より大きいと、自然な長さのその倍率より伸びたつながりが切れ、元に戻りません（1.5 で 50 % 伸びたら切れる）。 |

1 粒のつながりは最大 8 本です。消えた粒へのつながりは外れ、ほかの粒へつなぎ直すことはありません。まだ生まれていない粒へのつながりは、生まれるのを待ちます。

## 制限

- Constraint Solver は CPU パーティクルシステムに 1 つ、Update でのみ使えます。Spawn に置いた、2 つ置いた、チェーンにつないでいない、ソルバーなしで InvMass を使った、といった場合はコンパイラが理由を表示します。
- つながりは生まれた順番（Chain か Grid）からだけ作られます。Topology からのつながり、目標への固定、衝突は今後の対応です。
- 生まれ続ける粒（Rate）は、同じ紐や行の直前に生まれた粒と、両方がそろった時点の距離でつながります。
- 処理量は 粒数 × つながり × Iterations × Substeps で増えます。数百粒で 16 回なら軽い処理です。Compliance 0 のロープが伸びるときは Iterations を上げます。長いロープほど多く必要です。

## GPU パーティクル

GPU パーティクルでは、GPU パーティクルのプログラムにある **Constraints** セクションで同じ設定を使います。解くこと自体が Update の中の処理ではなく、全粒に対する独立したパスだからです。[GPU パーティクル](gpu-particles.md) を参照してください。

## 次のステップ

- Spawn と Update の基本は [CPU パーティクル](cpu-particles.md)。
- 目標へバネで戻すには [目標へ向かわせる（Goal）](particle-goals.md)。
- [ノードを調べる](node-reference.md)。
