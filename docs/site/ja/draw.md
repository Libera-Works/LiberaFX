---
title: Renderer
---

[ホーム](index.md) · [Direct Draw](direct-draw.md) · [Render Graph](render-graph.md) · [Material Parameters](material-parameters.md) · [Draw Order](draw-order.md)

# Renderer

> **対象：** エフェクトアーティスト・デザイナー。同じ動きを、どの見せ方で画面に出すかを選びます。それぞれの使い方と設定は、リンク先のページにあります。

**Renderer** は、エフェクトの衣装です。同じ踊りでも、衣装を替えれば別の役に見えます。同じ粒の動きも、光る点で描けば火花に、羽のモデルで描けば鳥の群れに、帯で描けば流れ星になります。1 つの粒に、衣装を何枚も重ねられます。

![同じ粒の 3 つの見せ方。光る点だけ、尾を足したもの、さらに床を照らしたもの](../images/renderer-dots-tails-light.png)

どれも同じ粒の、同じ瞬間です。左は Sprite だけ、中央は Ribbon を足し、右はさらに Light を足しました（サンプル `CpuTrailLights`）。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

<a id="renderers"></a>

## どれを使えばいい？ {#which}

| やりたいこと | 使うもの | 詳しく |
| --- | --- | --- |
| 火花、煙、光、パラパラ漫画の炎 | [Sprite](#sprite) | [Sprite Animation](sprite-animation.md) |
| 破片、葉、鳥、魔法の剣 | [Model](#model) | [Vertex Animation](vertex-animation.md) |
| 粒どうしがくっつく水や粘液 | [Metaball](#metaball) | |
| 剣の軌跡、ロープ、ビーム、稲妻 | [Ribbon](#ribbon) | [Ribbon](ribbon-renderer.md) |
| 焦げ跡、足跡、地面の魔法陣 | [Decal](#decal) | [Decal](decal-renderer.md) |
| 火花で床や壁を照らす | [Light](#light) | [Light](light-renderer.md) |
| 爆発のまわりの景色を放射状にぼかす | [Radial Blur](#radial-blur) | [ポストプロセス](engine-integration.md#post-process) |
| 陽炎、衝撃波で景色をゆがませる | [Render Target](#where-it-draws-targets) | [Render Target](render-targets.md) |
| 粒を使わず、1 つだけ置く | [Direct Draw](#use) | [Direct Draw](direct-draw.md) |

## 作って使う {#use}

1. **置く場所を選びます。** 粒を描くなら **Particle** カード（[Particles](cpu-particles.md#5-renderers-choose-how-particles-look)・[Particles on the GPU](gpu-particles.md#gpu-renderers-and-materials)）を開きます。光る輪や盾のように 1 つだけ描くなら [Direct Draw](direct-draw.md) を置きます。
2. **カードを足します。** **+ Renderer を追加** を押し、下から選びます。
3. **見た目をつなぎます。** 外側のノードに、カードの名前が付いた **Material** ピンが出ます。そこへマテリアルをつなぎます。

**コツ：** カードは何枚でも重ねられます。火花なら、Sprite で光る点を、Ribbon で尾を、Light で床の明かりを描きます。

## レンダラーを選ぶ {#choose}

### Sprite

カメラを向く、平らな絵です。軽くて、いちばんよく使います。

**使いどころ：** 火花、煙、炎、雪、きらめき。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **描画倍率** | 粒が 1 つずつ離れて見える | 重なって、1 つの煙や光に見える |

**コツ：** 何もつながないと、ただの四角です。光らせるなら、合成を **加算** にした [Procedural Material](procedural.md#blend) をつなぎます。

詳しく：[Sprite Animation](sprite-animation.md) · [地面と交わる所をぼかす](procedural-resources.md#soft-particles)

### Model

立体のモデルです。どこから見ても厚みがあります。

**使いどころ：** 岩の破片、舞う葉、チョウの群れ、竜巻、シールド。

| 使うモデル | 向いているもの |
| --- | --- |
| **エンジンモデル** | 作り込んだ岩や武器 |
| **Procedural Model** | 再生中に形が変わる竜巻やつる。[作り方](procedural.md#models) |
| [Vertex Animation](vertex-animation.md) | 羽ばたく鳥、こわれる箱 |

**コツ：** 遠くの小さなものは、Model より Sprite のほうが軽く、違いもほとんど分かりません。

<a id="toon-smoke"></a>

#### 手描き風の爆発の煙

![Burning が 0、0.7、1 の CpuToonSmoke。軽い土ぼこり、燃える煙、重く黒い煙。上は出始め、下はちぎれる途中](../images/toon-smoke.jpg)

`CpuToonSmoke.lfxproj` を開いてください。粒子ごとにでこぼこの玉を 1 つ描き、すべての玉が前後に並んで同じ道を進みます。だから、煙は 1 つのまとまりに見えます。

* **燃え方：** ゲームが Input Property の **Burning** を変えます。0 は軽い土ぼこり、0.7 は燃える煙、1 は重く黒い煙です。
* **手描き風の動き：** **Drawings a second** が 12 なので、2 枚の絵の間、煙は止まります。なめらかに動かすなら 60 にします。
* **消え方：** 2.5 秒からは穴が開き、火に向いた側から先に消えます。切れ端は外へ流れます。数値は Update のグループ **Numbers of the end** にあります。
* **見た目：** マテリアル **Tones of the smoke** が、面の向き（[Surface Normal](procedural.md#surface-normal)）で 4 色を塗り分けます。シーンのライトには合わせて動きません。

### Metaball

近づいた粒がくっついて、1 つのなめらかなかたまりになります。

**使いどころ：** 水滴、スライム、溶岩、水銀。

**形状**（Shape）で、粒を箱・カプセル・リングに変えられます。同じように溶け合います（[Render Graph](render-graph.md#metaball-shapes)）。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **Iso Level** | 太って、離れた粒ともくっつく | 細くなり、ばらばらの玉に分かれる |
| **Voxel Size** | なめらかな面。重い | かくかくした面。軽い |

**コツ：** 作っている間は Voxel Size を大きめにし、最後に小さくします。

<a id="metaball-fill"></a>

#### 空間や形を埋める

器に入った水や、スライムの人形には、すき間のないかたまりが要ります。形に合わせて方法を選びます。

| 埋めるもの | 使うもの | 玉の数 |
| --- | --- | --- |
| 箱・カプセル・リング・球 | その **形状**（Shape）と **Size** を持つ粒を **1 つ**（[Render Graph](render-graph.md#metaball-shapes)） | 1 |
| それらをいくつか組み合わせた空間 | 部分ごとに 1 粒。互いに溶け合います | 数個 |
| モデル | **Point File** の[内側に均等に散らす](point-sets.md#point-files-fill)で点を作り、1 点に玉を 1 つ | 200 〜 2,000 |

かたまりに落ちてくるしずくは、**同じ**システムの粒にして、形を **Sphere** にします。

**モデルを玉で埋める手順：**

1. Attribute Graph に **Point File** を追加し、閉じたモデルを選びます。**点** を **内側に均等に散らす** に、**数** を 500 にします。
2. 粒のシステムで、**Point Set Count** を **Initial Burst** につなぎます。1 点に 1 粒が出ます。
3. Spawn で、**Particle ID** を **Point Set Sample → Index** につなぎ、**選び方** を **頂点** にします。Location を **Read Point Attributes** につなぎ、Position を **Transform Point** に通して、エミッターの行列を掛けます。
4. Metaball カードの Render Graph で、**Radius** を点の間隔の 1.6 倍にします。間隔は（体積 ÷ 数）の立方根です。10 リットル（0.01 m³）に 500 点なら、間隔は 0.027 m、Radius は 0.043 m です。
5. **Voxel Size** を間隔の半分くらいにします。

* **Iso Level** が 0.5、weight が 1 なら、この Radius ですき間ができません。表面は、モデルの外側に最大で間隔の半分ほど出ます。点を増やすとモデルに近づき、減らすと丸く、軽くなります。
* **少ない玉で埋める：** 点は、最初のほうだけでもモデル全体が埋まる順に並んでいます。Burst の数を減らし、その数で間隔を計算してください。
* **動く形：** 手順 3 を **Update** でも行います。エフェクトが動いても回っても、粒は形の中にとどまります。体をゆらすには、そこで Position にノイズを足します。
* **水位を上げる：** 水位より高い所にある玉の Radius を 0 にします。
* **エンジン**のモデルの内側は使えません。エディターで作った形は、**Emit from Shape** のランダムな場所だけが使えます。その形のファイルを使ってください。

<a id="water-magic"></a>

#### 水の魔法

![CpuWaterMagic の 4 つの場面。2 本の帯が輪を描き、1 つの玉にまとまり、玉がはじけて腕になり、腕がちぎれてしずくになる](../images/water-magic.jpg)

`CpuWaterMagic.lfxproj` を開いてください。この水は力で動かしていません。**Update** で、玉ごとに番号と時間から場所を決めています。

* **場所と大きさ：** 水は、エフェクトを置いた場所に、その大きさで出ます。何かに当てるときは、エフェクトを動かして拡大縮小します。**Middle of the spell** が玉を 1.55 m 持ち上げています。0 にすると、玉がエフェクトの位置に来ます。
* **当たる瞬間：** 玉は、始まってから 3.95 秒ではじけます。そのとき、ゲームにシグナル **WaterBurst** が届きます。
* **毎回ちがう見た目：** 再生の[シード](quaternion-random.md)から角度を 1 つ作ります。同じシードなら、同じ水になります。
* **ちぎれたしずく**は、メタボールではなく小さなモデルです。離れたメタボールがたくさんあると、大きな格子が必要になり、重くなります。
* **見た目**は 2 つのマテリアルにあります。**Bends the picture** は水の後ろの絵をずらします。**Water** は水の色、ふちに映る空、ハイライトを塗ります。ハイライトは絵なので、シーンのライトには合わせて動きません。

<a id="ribbon-and-decal"></a>

### Ribbon

点を順につないだ、1 本の帯です。どの点をつなぐかは [Topology](topology.md) で決めます。

**使いどころ：** 剣の軌跡、ロープ、ビーム、稲妻、流れ星の尾。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **幅の倍率** | 細い光の糸 | 太い帯。きつい曲がりでは、内側が細くなる |

**コツ：** 光る線には、ノード一覧の **光る線・リボン用** のマテリアルを使うと、白い芯と柔らかい縁がすぐに出ます。

詳しく：[Ribbon](ribbon-renderer.md)

### Decal

地面や壁に貼り付く絵です。でこぼこにも沿います。

**使いどころ：** 焦げ跡、足跡、地面の魔法陣、飛び散った絵の具。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **最大の角度** | 上を向いた面にだけ付き、壁には付かない | 箱の中の、すべての面に付く |

**コツ：** デカールには、エンジンのデカール用に作ったマテリアルが必要です。

詳しく：[Decal](decal-renderer.md)

### Light

粒のまわりの床や壁を照らします。光そのものは見えないので、Sprite と組み合わせます。

**使いどころ：** 火花、爆発の閃光、飛んでいく火の玉。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **明るさ** | ほのかに色が付く | 床や壁が白く照らされる |
| **半径** | 足もとだけが明るい | 部屋全体に広がる |

**コツ：** 影は出ず、壁の向こうにも光が届きます。薄い壁の近くでは、半径を小さくします。

詳しく：[Light](light-renderer.md)

### Radial Blur

粒のまわりの景色を、届く距離まで放射状にぼかします。大きい爆発と小さい爆発を、いくつでも並べられます。見え方はそれぞれ別に決められます。粒そのものは見えないので、Sprite と組み合わせます。

**使いどころ：** 爆発、重い一撃、魔法の渦（**回転**）。

| 設定 | 小さくすると | 大きくすると |
| --- | --- | --- |
| **強さ** | かすかに揺れる | はっきり筋になる |
| **届く距離** | 爆発のすぐそばだけ | 通り全体 |
| **長さ** | 短い筋 | 長い筋 |
| **弱まり方** | なだらかに弱まる | 中心の近くに集まる |

どれもカードの Render Graph にあります。強さを **Normalized Age** に合わせて弱めると、粒が消えるときにぼかしも終わります。

**コツ：** シーンに **LIBERA Post Process Controller** が必要です。爆発より手前の物はくっきり残り、カメラの後ろの爆発は何もぼかしません。サンプルは **BlastField** です。
同時に数百を超えるときは、粒を減らして届く距離を長くします。

詳しく：[ポストプロセス](engine-integration.md#post-process) · [Render Graph](render-graph.md#radial-blur-contract)

## 描いたあとを整える {#refine}

<a id="place-each-item-render-graph"></a>

### 1 つずつ向きや色を変える：Render Graph

粒の動きはそのままで、描くときの向き、大きさ、色だけを変えます。

**使いどころ：** 速いほど長く伸びる火花、進む方を向く矢、いつもカメラを向く煙。

**コツ：** よく使う向きは、ノード 1 つで作れます。**向き** ノードのモードを選ぶか、グループ **地面に寝かせる** か **速さで伸ばす** を置きます（[向き](render-graph.md#向き)）。

詳しく：[Render Graph](render-graph.md)

<a id="where-it-draws-targets"></a>

### 景色をゆがませる：Render Target

粒を画面に描く代わりに、うしろの景色をずらすために使います。粒そのものは見えません。

**使いどころ：** 陽炎、衝撃波、透明な敵。

**コツ：** サンプル `DistortionShockwave` を開き、床の模様の上で再生すると、ゆがみがよく分かります。

詳しく：[Render Target](render-targets.md)

<a id="which-draws-first-draw-order"></a>

### どちらを手前に見せるか：Draw Order

煙の前に火花が出るか、煙に隠れるかを決めます。

**使いどころ：** 火花が煙に隠れて見えないとき、重なりがちらつくとき。

詳しく：[Draw Order](draw-order.md)

### 遠くや性能の低い機種では減らす：Quality and LOD {#quality}

離れたときや、性能の低い機種で、どのカードを描かないかを決めます。

**使いどころ：** 遠くでは細かい塵を消し、炎だけを残す。

詳しく：[Quality and LOD](quality-lod.md)

<a id="materials-and-textures"></a>

## ピンにつなげるもの

| つなぐもの | 見え方 |
| --- | --- |
| 何もつながない | 色の付いた四角、モデルのもとの見た目、白いリボンなど、仮の見た目 |
| **Procedural Material** | ノードで作った見た目。粒の色や年齢を使える。[作り方](procedural.md#pictures) |
| **エンジンマテリアル** | ゲームエンジンで作ったマテリアルの見た目。粒ごとの値は [Material Parameters](material-parameters.md) で渡す |

テクスチャは、マテリアルの中で使います。カードに直接はつなげません。

粒の値を **Procedural Material** で使うには、カードのインスペクターの **パーティクルの値 → マテリアル** で選びます。渡せる数には限りがあります。Model のカードでは、数値を 12 個まで渡せます（向きのように 3 つの数でできた値は、3 個と数えます）。GPU で動かす Particle カードの Ribbon カードでは、Render Graph が読む分と合わせて数値 16 個までです。GPU の Model カードには、整数の値を渡せません。Metaball のカードには、この項目がありません。

## ほかのドメインと組み合わせる {#together}

| ドメイン | 例 |
| --- | --- |
| [Particle](particle.md) | 1 つの粒を、光る点・尾・床の明かりの 3 枚で描く。 |
| [Attribute](attribute.md) | 円の点を、粒なしで光る輪として描く。 |
| [Field](field.md) | Fluid 2D の煙の動画を、Ribbon に貼る。 |
| [Topology](topology.md) | 粒をつないだ線を、Ribbon で見せる。 |
| [Constraint](constraint.md) | 揺れるロープに、縄のテクスチャを貼る。 |
| [Procedural](procedural.md) | ノードで作ったモデルとマテリアルを使う。 |

## 次に進む

- サンプル `CpuTrailLights` を床の近くに置き、光る点・尾・明かりの 3 枚を、1 枚ずつ外して見比べます。
- [Direct Draw](direct-draw.md)：粒なしで 1 つ描く。
- [標準ノード図鑑](node-reference.md)：すべてのレンダラーとピン。
