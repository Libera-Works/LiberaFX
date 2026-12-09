---
title: Local Field
---

# Local Field

**Local Field** は、ひとつのエフェクトが自分で作って自分で読む空間データです。たとえば、フルイドの速度でそのエフェクト自身の GPU パーティクルを動かすときに使います。[World Field](fields.md) と違い、ほかのエフェクトとは共有しません。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

- [Local Field 画面を開く](#local-field-画面を開く)
- [スコープ：どこから何を読めるか](#スコープどこから何を読めるか)
- [Field を追加する](#field-を追加する)
- [GPU パーティクルから読む](#gpu-パーティクルから読む)
- [Flow Map Field](#flow-map-field)
- [制限](#制限)

</details>

## Local Field 画面を開く

1. ファイルを開きます。最初は概要のカードが表示されます。
2. **Effect Graph** カードの中の **Local Field** カードで **グラフを編集** を押します。
3. パンくずが「ファイル › Local Field」になります。ファイル名を押すと戻ります。

画面には **スコープ** ごとの列が横に並び、親から子へ線でつながります。各列には、そのスコープの Field がカードで並びます。

## スコープ：どこから何を読めるか

スコープは、エフェクトのルートと、その中のすべての **Spawnable Group** です。

- スコープは **自分の** Field と、**上にあるすべてのスコープ**（親、親の親、ルートまで）の Field を読めます。
- **兄弟**の Field と **子**の Field は読めません。

たとえば「Root › A › B」と「Root › C」の場合、B のパーティクルは B・A・Root の Field を読めます。C のパーティクルは C と Root の Field を読めますが、A や B の Field は読めません。入れ子のスコープの列の見出しには、ほかに見えるスコープ（「上位も参照: A, Root」）が出ます。

実行時、スポーンされた各インスタンスは自分をスポーンした親インスタンスを覚えています。そのため、親のテンプレートが同時に何個生きていても、子は必ず **自分の** 親インスタンスの Field を読みます。

## Field を追加する

各列の下のボタンで追加します。

| ボタン | 追加するもの |
| --- | --- |
| **+ Fluid 2D** | [2D フルイド](fluid-2d.md)。Velocity・Density・Temperature を出します。 |
| **+ Fluid 3D** | [3D フルイド](fluid-3d.md)。Volume Velocity・Volume Density・Volume Temperature を出します。 |
| **+ Flow Map** | テクスチャから作る [Flow Map Field](#flow-map-field)。流れの速度（m/s）を出します。 |

新しいノードは、そのスコープのグラフ（ルートの Effect Graph または Spawnable Group）に入ります。追加は 1 回の取り消しで戻せます。フルイドのカードを押すと **Fluid Flow** が開きます。Flow Map のカードを押すとそのノードが選ばれ、インスペクターで設定できます。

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

エフェクトをビルドすると、Flow Map Field を読むパーティクルごとに、そのテクスチャが Field と同じ名前の Flow Map リソースとして入ります。ランタイムからはふつうの Flow Map に見えるので、エンジン側の追加作業はいりません。

## 制限

- Local Field を読めるのは **GPU パーティクルだけ**です。CPU パーティクルは読めません（GPU → CPU の読み戻しが必要になるため）。
- ひとつの GPU パーティクルが読める **Fluid 3D は 1 つまで**です。
- **Field Inside** は Flow Map Field を読めません。Flow Map は範囲全体を覆うためです。
