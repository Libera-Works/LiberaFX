---
layout: bilingual
title: World Field
lang: ja
translation_url: /fields/
---

# World Field

**World Field** を使うと、エフェクトがゲーム世界のほかのエフェクトに反応できます。流れの近くで光る火花、エネルギーの粒が届くと光る水晶、別のエフェクトへ引き寄せられるパーティクルなどです。エフェクト同士は配線ではなく **タグ** で見つけ合います。

フルイドの速度のように、エフェクトが自分で作って自分だけで読むフィールドは [Local Field](local-field.md) です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## しくみ

1. ほかのエフェクトに見つけてほしいものに **タグ** を付けます。パーティクル（またはエフェクト）を選び、**タグ** ボタンで `Libera.Trail` などを付けます。タグは `Ki.Goku` のように、親と子の名前をドットでつなぎます。
2. ファイルの上部にある **World Field** カードで **グラフを編集** を選びます。タグの付いたものを集めるノードを置き、**Field name** を付けます。
3. Effect Graph のパーティクルの生成・更新ステージで、**World Field** ノードを使って名前で読みます。

どのエフェクトも、フレーム開始時の世界を読みます。そのため、エフェクトの更新順で結果は変わりません。

## 集める・公開する

| ノード（World Field グラフ） | すること |
|---|---|
| **Collect Libera Particles** | タグが合うすべてのエフェクトのパーティクルを毎フレーム集めます。**Radius** は影響が届く距離です。**Shape** を 1 にすると、システムごとのパーティクルをトレイルのようにリボンでつなぎます。**入ったものを覚える** をオンにすると、**中心（Offset）** から Radius 以内に入ったパーティクルを、いつ・何番目に入ったかとともに記録します。外に出て **忘れるまで** の秒数が過ぎたものは忘れます。 |
| **Publish Attractor** | 近くのものを引き寄せる点を、選んだタグ付きで世界に置きます。力は点の上で **Strength**、**Radius** で 0 になります。 |
| **Collect Libera Fields** | ほかのエフェクトが公開した、タグが合う Attractor を集めます。 |

**Match** では、タグのどれかが合えばよいか、すべて合う必要があるか、どれも合わないものを集めるかを選びます。**Exclude this effect**（自分を除く）は最初からオンです。プレビューのようにエフェクトを単体で再生すると自分しか見えないので、自分のパーティクルで試すときはオフにします。

## パーティクルでフィールドを読む

CPU Particle の生成・更新ステージに **World Field** を置き、フィールドを選びます。出力は次のとおりです。

| 出力 | 意味 |
|---|---|
| **Influence** | 一番近い元の上で 1、Radius で 0。色や大きさに掛けると光るように見せられます。 |
| **Inside** | Radius 以内なら 1、それ以外は 0。 |
| **Distance**・**Direction**・**Nearest Point** | 一番近い元の場所。 |
| **Count** | Radius 以内にある元の数。 |
| **Force** | 集めた Attractor の引く力の合計。Velocity に足すと引き寄せられます。 |
| **Along**・**Tangent** | リボン形のフィールドで、リボンに沿った 0〜1 の位置とその向き。 |
| **Captured**・**Time Since Captured**・**Capture Order** | 覚えるフィールドで、一番近いパーティクルが捕まったか、何秒前か、何番目か（0 が最初）。 |

**World Field (Scalar)** と **World Field (Vector3)** は、出力を 1 つだけ値として読みます。GPU パーティクルはカーネルの中で同じ出力を読めます。Fluid 3D では World の力として使えます。[GPU パーティクル](gpu-particles.md)と [Fluid 3D](fluid-3d.md) を参照してください。

## フィールドから線を作る

**World Topology** カードでは、World Field が集めたもの（たとえばフィールドが覚えたパーティクル）から点と線を作り、Ribbon Draw で描けます。[Topology ・リボン](particle-topology.md)を参照してください。

## サンプル

- `CpuRibbonGlow.lfxproj`：`Libera.Trail` タグの付いた青い流れをリボンとして集め、火花はその近くにいる間だけ光ります。

エディターのパッケージの `Assets/Samples` から **ファイル → 開く** で開き、World Field カードを開いてください。
