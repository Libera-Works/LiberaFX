---
title: ノイズの一覧
---

[トップ](index.md) · [Procedural Resources](procedural-resources.md) · [ノードで炎を描く](flame-picture.md)

# ノイズの一覧

> **対象：** 使うノイズを探しているエフェクトアーティスト。**ノイズ** カードの全種類を、絵、使い道、出てくる値と一緒に並べました。

ほかの場所からノイズのテクスチャを探してくる必要はありません。Procedural Texture かマテリアルに **ノイズ** を足し、絵の一覧から種類を選びます。設定のしかたは[ノイズを作る](procedural-resources.md#noise)にあります。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 絵の見方 {#read}

- 黒が 0、白が 1 です。**値** は、絵のほとんどがどの数の間にあるかを示します。**カーブ** や **色のグラデーション** のキーを決めるときに使います。
- どの絵も 1 枚のタイルです。左端は右端に、上端は下端につながるので、つなぎ目なくスクロールできます。
- 絵は、エフェクトと同じランタイムの計算で描きました。**スケール** は、ガボールと重ねる種類が 3、ホワイトが 9、ブルーが 64、ほかは 4 です。

## 場所ごとに 1 つの値 {#basic}

| 絵 | 種類と使い道 | 値 |
| --- | --- | --- |
| ![ホワイト](../images/editor/noise-kind-white.png){: width="192"} | <a id="white"></a>**ホワイト**<br>セルごとに別のランダムな値です。滑らかにしません。<br>使い道：ドット絵のブロック、乱れた画面、格子の 1 マスごとに違う値。 | 0～1。どの値も同じくらい出ます |
| ![バリュー](../images/editor/noise-kind-value.png){: width="192"} | <a id="value"></a>**バリュー**<br>セルの角のランダムな値を滑らかにつなぎます。柔らかく、少し四角く見えます。<br>使い道：軽くて柔らかいむら。明るさのばらつき、ゆっくりしたちらつき。 | 0～1、中央 0.5 |
| ![パーリン](../images/editor/noise-kind-perlin.png){: width="192"} | <a id="perlin"></a>**パーリン**<br>同じ大きさの滑らかな山と谷です。<br>使い道：**ディスプレイス** の **マップ**、柔らかい煙、揺れ。 | 0.2～0.8、中央 0.5 |
| ![シンプレックス](../images/editor/noise-kind-simplex.png){: width="192"} | <a id="simplex"></a>**シンプレックス**<br>パーリンに似ていますが、格子が目立ちません。<br>使い道：パーリンと同じ。まっすぐな並びが目につくときに使います。 | 0.1～0.9、中央 0.5 |
| ![ブルー](../images/editor/noise-kind-blue.png){: width="192"} | <a id="blue"></a>**ブルー**<br>かたまりのない均一な粒です。64 × 64 粒の画像を内蔵しています。<br>使い道：ディゾルブ、むらの見えない半透明。 | 0～1。どの値も同じくらい出ます |

## セル {#cells}

セルごとにランダムな点を 1 つ置き、そこから測ります。**セルの値**、**セルの中心**、**セルの UV** の出力もあるので、セルを丸ごと光らせたり回したりできます。

| 絵 | 種類と使い道 | 値 |
| --- | --- | --- |
| ![ウォーリー F1](../images/editor/noise-kind-worleyF1.png){: width="192"} | <a id="worleyF1"></a>**ウォーリー F1**<br>一番近い点までの距離です。暗い点が広がってセルになります。<br>使い道：泡、うろこ、炎のちぎれた縁。 | 点の上で 0、最大 0.85 ほど |
| ![ウォーリー F2](../images/editor/noise-kind-worleyF2.png){: width="192"} | <a id="worleyF2"></a>**ウォーリー F2**<br>2 番目に近い点までの距離です。<br>使い道：結晶、折り目のある布、硬い面。 | 0.25～0.8 |
| ![ウォーリー F2 − F1](../images/editor/noise-kind-worleyF2MinusF1.png){: width="192"} | <a id="worleyF2MinusF1"></a>**ウォーリー F2 − F1**<br>2 番目と 1 番目の距離の差です。明るいセルの間に暗い線ができます。<br>使い道：石畳、乾いた泥。反転すると光の網になります。 | セルの間で 0、最大 0.75 ほど |
| ![ボロノイ セル](../images/editor/noise-kind-voronoiCells.png){: width="192"} | <a id="voronoiCells"></a>**ボロノイ セル**<br>セル全体が 1 つのランダムな値になります。<br>使い道：破片、モザイク、1 枚ずつ消える面。 | 0～1。どの値も同じくらい出ます |
| ![ボロノイ 境界](../images/editor/noise-kind-voronoiBorders.png){: width="192"} | <a id="voronoiBorders"></a>**ボロノイ 境界**<br>セルの境界までの正確な距離です。線の太さがどこでもそろいます。<br>使い道：ひび、割れるガラス、岩の光る裂け目。 | 境界で 0、最大 0.9 ほど |

**距離** で、ウォーリーの測り方が変わります。

| ユークリッド | マンハッタン | チェビシェフ |
| --- | --- | --- |
| ![丸いセル](../images/editor/noise-kind-worleyF1.png){: width="192"} | ![ひし形のセル](../images/editor/noise-value-manhattan.png){: width="192"} | ![四角いセル](../images/editor/noise-value-chebyshev.png){: width="192"} |

## 重ねる種類 {#layers}

パーリンを何層も重ねます。後の層ほど細かく、弱くなります。

| 絵 | 種類と使い道 | 値 |
| --- | --- | --- |
| ![fBm](../images/editor/noise-kind-fbm.png){: width="192"} | <a id="fbm"></a>**fBm**<br>細かく弱くなるパーリンを何層も重ねます。<br>使い道：雲、煙、炎、汚れ。最初に試す種類です。 | 0.05～0.95、中央 0.5 |
| ![タービュランス](../images/editor/noise-kind-turbulence.png){: width="192"} | <a id="turbulence"></a>**タービュランス**<br>パーリンを中央で折り返して重ねます。暗い筋のある、もくもくした形です。<br>使い道：濃い煙、爆発、大理石。 | 0.1～0.8、筋で暗い |
| ![リッジ](../images/editor/noise-kind-ridged.png){: width="192"} | <a id="ridged"></a>**リッジ**<br>鋭く明るい尾根を重ねます。<br>使い道：エネルギー、稲妻、血管、山。 | 0.05～0.95、尾根で明るい |

**オクターブ数** は層の数です。1 つ増やすごとにパーリン 1 回分重くなります。1 ピクセルより細かい層は絵を変えません。そのときはカードが知らせます。**次の層の強さ** が小さいと柔らかく、大きいと荒くなります。

| 1 層 | 3 層 | 7 層 |
| --- | --- | --- |
| ![大きく滑らかな形だけ](../images/editor/noise-value-octaves-1.png){: width="192"} | ![大きな形に少し細かい模様](../images/editor/noise-value-octaves-3.png){: width="192"} | ![大きな形に細かい模様](../images/editor/noise-value-octaves-7.png){: width="192"} |

## 波 {#waves}

| 絵 | 種類と使い道 | 値 |
| --- | --- | --- |
| ![ガボール](../images/editor/noise-kind-gabor.png){: width="192"} | <a id="gabor"></a>**ガボール**<br>**角度（度）** で選んだ向きの波です。**ばらつき（度）** を 0 にすると平行になります。一番重い種類です。<br>使い道：布、金属の磨き跡、水面のさざ波、髪。 | 0.15～0.85、中央 0.5 |

## どの種類も引き伸ばせる {#stretch}

**引き伸ばし** をオンにすると、縦のセルの数を別に決められます。この絵は、横 2、縦 12 の fBm です。風、軌跡、落ちる水の筋に使えます。引き伸ばしても、つなぎ目は出ません。

![横に長い筋](../images/editor/noise-value-stretch.png){: width="192"}

## カールノイズ：向きを出す {#curl}

**カールノイズ** は別のカードです。明るさではなく向きを、赤と緑で出します。0.5 は「動かない」です。流れはどこにもたまらないので、動かしたものが固まりません。**ディスプレイス** の **地図** につなぎます。

![赤、緑、黄の柔らかい模様](../images/editor/noise-curl.png){: width="192"}

## プリセット {#presets}

カードの **プリセット…** は、使い道に合わせて値を決めます。ゆがんだ雲、すじ雲、石は、ノイズの前後にノードも足します。足されたノードは自由に変えられます。

| 絵 | プリセット |
| --- | --- |
| ![雲](../images/editor/noise-preset-clouds.png){: width="192"} | **雲**<br>6 層の fBm。ノードは足しません。 |
| ![ゆがんだ雲](../images/editor/noise-preset-warpedClouds.png){: width="192"} | **ゆがんだ雲**<br>流れで形を引き伸ばした雲。本物の煙や炎に一番近い形です。 |
| ![もくもく](../images/editor/noise-preset-billow.png){: width="192"} | **もくもく**<br>5 層のタービュランス。濃い煙の丸い頭です。 |
| ![すじ雲](../images/editor/noise-preset-wisps.png){: width="192"} | **すじ雲**<br>細く引き伸ばした尾根を流れで曲げます。煙や魔法の筋です。 |
| ![尾根](../images/editor/noise-preset-ridges.png){: width="192"} | **尾根**<br>6 層のリッジ。エネルギーや血管に。 |
| ![石](../images/editor/noise-preset-stone.png){: width="192"} | **石**<br>ボロノイ 境界を曲げて汚します。ひび割れた岩です。 |
| ![セル](../images/editor/noise-preset-cells.png){: width="192"} | **セル**<br>横に 5 セルのウォーリー F1 です。 |

## 重さ {#cost}

Procedural Material のノイズは、描くピクセルごとに計算します。ホワイト、バリュー、パーリン、シンプレックスは軽い種類です。セルの種類は 9 つ以上のセルを調べ、重ねる種類は 1 層ごとにパーリン 1 回分、ガボールは最大 36 個の波を足します。形が変わらないノイズは、[Procedural Texture に入れて](procedural-resources.md#bake-what-does-not-change)ください。計算は 1 回だけになり、マテリアルは読むだけです。

## 次に読む

- [ノードで炎を描く](flame-picture.md)：fBm、ウォーリー F1、ディスプレイスを組み合わせた例です。
- [Procedural Resources](procedural-resources.md#noise)：スクロール、シード、PNG での保存。
