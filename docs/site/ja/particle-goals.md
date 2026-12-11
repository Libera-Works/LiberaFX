---
title: 目標へ向かわせる（Goal）
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md)

# 目標へ向かわせる（Goal）

パーティクルは、向かう先（**Target** と **Target Color**）と生まれた場所（**Home**）を 1 つずつ覚えられます。これを使う動きは 2 つです。**Spring** はゴムのように目標へ引き戻し、**Arrive** は決めた時間ぴったりに目標へ到着させます。散って戻る群れ、形に集まる火花、時間どおりに 1 点へ飛ぶパーティクルなどに使います。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## パーティクルごとに目標を持たせる

CPU パーティクルの **生成（Spawn）** グラフで、**Particle Stage Output** の詳細ピンを開き、**Target** に位置をつなぎます。固定の点、**Owner Matrix** の位置、**Game I/O** の値、ランダムな点、[Point Set](point-sets.md) から読んだ点など、どの値でもかまいません。あとで色を近づけるなら **Target Color** に色をつなぎます。

**Home** は配線不要です。Home を読むもの（Goal が Home の Spring、Start をつないでいない Arrive、**Particle Stage Input → Home**）があると、各パーティクルは生成時に与えられた Position を覚えます。別の点を覚えさせたいときは **Home** に自分でつなぎます。生成で Position を書いていないと Home を記録できず、コンパイル時にそう表示されます。

**更新（Update）** では **Particle Stage Input → Target / Target Color / Home** で覚えた値を読み出し、自由に計算に使えます。

## バネで Home に戻す

更新に **Spring** を置き、**Acceleration** を **Integrate Motion → Acceleration** につなぎます（重力や World Field・Local Field の力と合わせるなら、先に **Add** で足します）。**Target** に何もつながないと、**Goal** で選んだ覚えた目標（既定は Home、または Target）へ引きます。別の点へ引くなら **Target** につなぎます。

| 設定 | 意味 |
| --- | --- |
| **Stiffness** | 引く強さ。大きいほど速く戻ります。 |
| **Damping Ratio** | 1 で行き過ぎずに到着します。1 未満は行き過ぎて揺れ、1 より大きいとゆっくり近づきます。 |

Spring は強いバネや低いフレームレートでも安定します。ほかに力がないときは、**Velocity** 出力がそのまま次の速度です。Particle Stage Output の Velocity に直接つなげます。

## 時間どおりに到着させる

![Particle Goals の挙動カーブ：Spring の減衰比（0.3 揺れ／1.0 滑らか／2.2 ゆっくり）と Arrive の到達イージング](../images/diagrams/particle-goals-curves.png)

更新に **Arrive** を置き、**Position** を **Particle Stage Output → Position** につなぎます。パーティクルは **Start**（未接続なら Home）から **Target**（未接続なら覚えた Target）へ移動し、**Arrival Time** ちょうどに到着して、その後はそこに留まります。

- **Time** は Time ピンが未接続のときの時計です。**Age** は生成からの秒数、**Normalized Age** は誕生 0・寿命の終わり 1 で数えるので、Arrival Time 1 は「消えるとき」です。
- **Easing** で途中の動きを変えます（Ease ノードと同じ種類）。Back と Elastic は途中で目標を通り過ぎますが、最後は目標で止まります。
- **Progress** は同じイージングで 0 から 1 へ進みます。色はこれで混ぜます。Color と Target Color を **Color To Vector4** でベクトルにし、**Lerp Vector4**（T = Progress）で混ぜ、結果を **Vector4 To Color** で Particle Stage Output の Color へつなぎます。

Arrive は位置を直接決めるので、その Position を書いている間は力（重力・Field・Spring）が効きません。到着後に力へ戻すには、Arrive の Position を書くのをやめ（たとえば Progress で分岐）、Spring で保持します。

## GPU パーティクル {#gpu-particles}

GPU パーティクルでは目標をカスタム属性に持たせます。ステージ設定の **+ カスタム属性を追加** で `Target`（Float3）、`TargetColor`（Float4）、`Home`（Float3）を作ります。Target と TargetColor は Spawn カーネルで書きます。`Home` を宣言すると、Spawn の位置が自動で記録されます。

**Spring**・**Arrive**・**Arrive Progress** の演算は CPU のノードと同じ働きです。置くと、エディターがパーティクルの Position・Velocity・Age・Home・Target を自動で配線します。Spring は加速度を返すので、`DeltaTime` を掛けてほかの力と一緒に Velocity へ足し、色の補間には Arrive Progress を使って `TargetColor` へ近づけます。

## 形から形へモーフ {#morph-between-shapes}

[Point Set](point-sets.md) を使うと、粒ごとに生まれる点と目標の点の両方を決められます。サンプル `CpuPointSetMorph` を開くと、球の 325 点がトーラスの 833 点へ流れ込みます。

1. **Emission**：`MorphFrom` の **Point Set Count** を **Initial Burst** につないであるので、球の点 1 つにつき粒が 1 つ生まれます。
2. **Spawn**：**パーティクル ID** を 2 つの **Point Set Sample**（選び方 **頂点**）の **インデックス** につなぎます。1 つ目は `MorphFrom` を読んで Position にします。2 つ目は `MorphTo` を **番号の扱い** **別の集合に合わせる**・**合わせる集合** `MorphFrom` で読むので、粒 i はトーラスの点 ⌊i × 833 ÷ 325⌋ を取ります。その Position を **Target** に書きます。
3. **Update**：**Arrive**（Arrival Time 2.5 秒、In-Out Cubic）が Home から Target へ運び、**Progress** で青からオレンジへ色を移します。

Attribute Graph の形を変えると、別の形どうしのモーフになります。どちらかの集合に **Point Set Weight** をつけると、数と番号は選んだ部分（メッシュの 1 セクションなど）だけになります。エンジンのメッシュは、エンジンが送ってくるまで数が 0 です。

GPU パーティクル（`GpuPointSetMorph`）では、カーネルで同じことを書きます。4,096 個を一度に出し、`particleId` が `pointSetCount("MorphFrom:points")` 以上なら `@Lifetime` を 0 にし、`@Target` は `pointSetSample("MorphTo:vertex", floor(particleId * to / from))` から読みます。

## このページで扱わないこと

- 目標を覚えずに 1 点へ引き寄せるだけなら、World Field の **Attractor** を使います（[World Field](fields.md)）。

## 次に進む

- [CPU パーティクル](cpu-particles.md) と [GPU パーティクル](gpu-particles.md)
- [ノードを調べる](node-reference.md)
