---
title: Renderer
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md) · [Direct Draw](direct-draw.md)

# Renderer

> **対象：** エフェクトアーティスト・デザイナー向け — エフェクトを画面にどう出すかを選びます。スプライト・モデル・メタボール・リボン・デカールと、そのマテリアル・置き方・描き先・順番です。

エフェクトが見せるものは、すべて **描画（Renderer）のカード** が描きます。同じレンダラーが 3 つの場所にあります。

| 場所 | 描くもの | カード |
| --- | --- | --- |
| [CPU Particle](cpu-particles.md#5-renderers-choose-how-particles-look) | 生きているパーティクルごとに 1 つ | CPU Sprite / Model / Metaball / Ribbon / Decal Renderer |
| [GPU Particle](gpu-particles.md#gpu-renderers-and-materials) | GPU で計算するパーティクルごとに 1 つ | GPU Sprite / Model / Metaball / Ribbon / Decal Renderer |
| [Direct Draw](direct-draw.md) | パーティクルなしで 1 つ | Direct Sprite / Model / Metaball / Ribbon / Decal Renderer |

カードは、パーティクルの Flow や Direct Draw の **+ 描画 (Renderer) を追加** で足します。1 つのノードに複数のカードを持てます。たとえば同じ場所にモデルと光るスプライトを描けます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

<a id="renderers"></a>

## レンダラー

| レンダラー | 描くもの | 詳しく |
| --- | --- | --- |
| **Sprite** | 平らな四角形（既定ではカメラを向く） | [Sprite](#sprite)、[Sprite Animation](sprite-animation.md) |
| **Model** | モデル（Engine Model か Procedural Model） | [Model](#model) |
| **Metaball** | パーティクルや点を包んでつながる面 | [Metaball](#metaball) |
| **Ribbon** | 順番に並んだ点に沿う帯（軌跡・ロープ・ビーム） | [Ribbon](ribbon-renderer.md) |
| **Decal** | 箱の中の地面や壁に投影するデカール | [Decal](decal-renderer.md) |
| **Light** | パーティクルのまわりのシーンを照らす光 | [Light](light-renderer.md) |

<a id="sprite"></a>

### Sprite

パーティクルごとに四角形を 1 枚（Direct Draw では 1 枚）、Material ピンのマテリアルで描きます。マテリアルがなければ、パーティクルの色の無地の四角をアルファ合成で描きます。光らせるには、合成方式を **加算（Additive）** にした Procedural Material をつなぎます。インスペクターで **描画倍率**（Draw scale）、**フレームブレンド** を設定します。マテリアルをつないでいないときは、**ソフト距離** と **カメラフェード** で、シーンと交わる所やカメラに近づいた所をやわらかくできます（[ソフトパーティクル](procedural-resources.md#soft-particles)）。

パラパラアニメや Sprite エディターで作ったアニメーションは [Sprite Animation](sprite-animation.md) を参照してください。再生するのはマテリアルです。

<a id="model"></a>

### Model

パーティクルごとに（Direct Draw では 1 つ）モデルを描きます。カードの Model ピンに **Engine Model** か **プロシージャルモデル**（Procedural Model）をつなぎます。Material ピンのマテリアルは、モデル自身のマテリアルを置き換えます。Render Graph の色はインスタンスごとのカスタムデータとしてマテリアルに届くので、それを読むマテリアルならモデルごとに色を変えられます。

<a id="metaball"></a>

### Metaball

生きているパーティクルを、Marching Cubes で作る 1 つのつながったメッシュで包み、頂点カラーを混ぜて描きます。Direct Draw はメタボールを 1 つ描きます。インスペクターで **Iso Level**、**Voxel Size**、**Max Grid Resolution** を設定し、必要なら Material ピンにマテリアルをつなぎます。

<a id="ribbon-and-decal"></a>

### Ribbon と Decal

**Ribbon** は ◆ トポロジー、または Ribbon Point List や Ribbon Point History の点を描きます。[Ribbon](ribbon-renderer.md) を参照してください。どの点を線でつなぐかは [Topology](particle-topology.md) で決めます。

**Decal** は、パーティクルごとに（Direct Draw では 1 つ）デカールを箱の中の面に投影します。描けるのはフレームバッファーの下だけです。[Decal](decal-renderer.md) を参照してください。

**Light** は、パーティクルごとに（Direct Draw では 1 か所で）まわりの地面や壁を照らします。影は出ません。[Light](light-renderer.md) を参照してください。

<a id="materials-and-textures"></a>

## マテリアルとテクスチャ

どのカードも、マテリアル（Model のカードはモデルも）を、カード名の付いたピン（*カード名: Material*、*カード名: Model*）で受け取ります。

* Material ピンには **Engine Material** か **Procedural Material** をつなぎます。Decal のカードには、エンジンのデカール用に作った Engine Material だけをつなぎます。
* Model ピンには **Engine Model** か **プロシージャルモデル** をつなぎます。
* カードにはテクスチャのピンも設定もありません。テクスチャはマテリアルを通してだけ届きます。
* パーティクルのカードに Procedural Material をつなぐと、カードのインスペクターに **パーティクルの値 → マテリアル** が出て、パーティクルの属性をマテリアルの **ParticleParam** 入力に渡せます（Metaball のカードにはありません）。Model カードには、カスタムの値を 12 個まで渡せます（Float3 は 3 個分）。GPU パーティクルの属性は名前で選びます。GPU の Model カードには、Int と UInt の属性は渡せません。GPU の Ribbon カードに渡せる自分の属性は、`Custom0`・`Custom1`・`Custom2` だけです。

Material ピンに何もつながないカードは、エンジン組み込みの見た目（無地の四角、モデル自身のマテリアル、頂点カラーの面、既定のデカール、白いリボン）で描きます。

<a id="place-each-item-render-graph"></a>

## 1 つずつ置く：Render Graph

描画のカードの **グラフを編集** で、その [Render Graph](render-graph.md) が開きます。パーティクルごと（リボンは点ごと）に動き、どこに・どの大きさで・どの向きで・どの色で描くかを決めます。既定の Sprite のグラフはカメラを向き、既定の Model のグラフは Draw Matrix に従います。変わるのは描き方だけで、パーティクルの値は変わりません。

<a id="where-it-draws-targets"></a>

## 描き先：Target

描画のカードは **Target** のカードの下に並びます。**ターゲット: フレームバッファー** は画面に描きます。**Distortion** などの Render Texture のスロットは、そこに並んだレンダラーが描いたものをポストプロセス用に集めます（陽炎、衝撃波）。[Render Target](render-targets.md) を参照してください。

<a id="which-draws-first-draw-order"></a>

## 描く順番：描画順

エフェクトの中では **Draw Stack** の順に描き、エフェクトどうしは **Sort Group** で決まります。[描画順](draw-order.md) を参照してください。

## 次に進む

- [Direct Draw](direct-draw.md)：パーティクルなしで 1 つ描く。
- [Render Graph](render-graph.md)：1 つずつの位置・向き・大きさ・色。
- [標準ノード図鑑](node-reference.md)：すべての描画ノードとピン。
