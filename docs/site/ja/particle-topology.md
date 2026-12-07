---
title: パーティクル Topology ・リボン
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [帯・軌跡を作る](ribbon-draw.md)

# パーティクル Topology ・リボン

**Topology** は点をつないで線にする決まりです。CPU / GPU パーティクルにはそれぞれ **Topology Graph** があり、そのパーティクルの点をトレイル・チェーン・放射でつないで、結果に名前を付けます。パーティクルの横に置いた [Ribbon Draw](ribbon-draw.md) が、その名前で描きます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Topology Graph を開く

1. パーティクルを開きます（CPU Particle をダブルクリック、GPU Particle なら Flow を開く）。
2. **Topology** カードの **グラフを編集** をクリックします。パンくずは `ドキュメント › Effect Graph › CPU Particle › Topology Graph` になります。
3. グラフは上から下へ流れます。最初に **ソース** があり、これがこのパーティクルです（ここではソース名は使いません）。
4. **+ ノードを追加**（または右クリック）で **トレイル**・**チェーン**・**放射** のどれかを足し、続けて **Topology の出力** を足します。ノードの下の点から次のノードへドラッグしてつなぎます：`ソース → トレイル → Topology の出力`。
5. Topology の出力に名前を付けます（例：`Wake`）。ノードを選ぶと Inspector で設定を編集できます。
6. Effect Graph に戻り、**ノード追加 ▸ Topology ▸ ◆ Wake** で **Ribbon Draw** を足します。Topology カードに ◆ Wake が出ます。

1 つのパーティクルに Topology の出力をいくつも置けます。1 つが 1 つの ◆ 名前です。

## つなぎ方

| つなぎ方 | 描くもの | 使いどころ |
| --- | --- | --- |
| **トレイル** | パーティクルごとに最近通った位置で線を作ります。尾に向かって細く、薄くなります。 | 剣の軌跡、火花、ミサイルの煙 |
| **チェーン** | 生きているパーティクルを生まれた順につなぎます。「これより離れたら切る」で、隣が遠いところを分けます。 | 数珠、つなぎ紐、生んだ点を結ぶ稲妻 |
| **放射** | 中心から各パーティクルへ線を引きます。 | コアからの接続線 |

## World Topology

ファイルの最上位のカードにある **World Topology** グラフは、[World Field](fields.md) が世界から集めた点（Field が捕まえたものなど）から Topology を作ります。パーティクル自身の線は、そのパーティクルの Topology Graph に置きます。

## 古い下書き

初期のプレビュー版のファイルには、パーティクルに Trail / Chain の「下書き」が残っていることがあります。下書きはコンパイルできません。**Trail / Chain の下書きを削除**（Inspector または GPU Flow）で消し、Topology Graph で作り直してください。
