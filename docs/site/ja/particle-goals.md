---
title: 目標へ向かわせる（Goal）
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md)

# 目標へ向かわせる（Goal）

パーティクルは、向かう先（**Target** と **Target Color**）と生まれた場所（**Home**）を 1 つずつ覚えられます。これを使う動きは 2 つです。**Spring** はゴムのように目標へ引き戻し、**Arrive** は決めた時間ぴったりに目標へ到着させます。散って戻る群れ、形に集まる火花、時間どおりに 1 点へ飛ぶパーティクルなどに使います。

![Particle Goals の挙動カーブ：Spring の減衰比（0.3 揺れ／1.0 滑らか／2.2 ゆっくり）と Arrive の到達イージング](../images/diagrams/particle-goals-curves.png)

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## パーティクルごとに目標を持たせる

CPU パーティクルの **生成（Spawn）** グラフで、**Particle Stage Output** の詳細ピンを開き、**Target** に位置をつなぎます。固定の点、**Owner Matrix** の位置、**Game I/O** の値、ランダムな点、[Point Set](point-sets.md) から読んだ点など、どの値でもかまいません。あとで色を近づけるなら **Target Color** に色をつなぎます。

**Home** は配線不要です。Home を読むもの（Goal が Home の Spring、Start をつないでいない Arrive、**Particle Stage Input → Home**）があると、各パーティクルは生成時に与えられた Position を覚えます。別の点を覚えさせたいときは **Home** に自分でつなぎます。生成で Position を書いていないと Home を記録できず、コンパイル時にそう表示されます。

**更新（Update）** では **Particle Stage Input → Target / Target Color / Home** で覚えた値を読み出し、自由に計算に使えます。

目標の値はカスタムチャンネルを使います（Target 3、Target Color 4、Home 3）。使うものの分だけで、パーティクルの形式は変わりません。

## バネで Home に戻す

更新に **Spring** を置き、**Acceleration** を **Integrate Motion → Acceleration** につなぎます（重力や World Field・Local Field の力と合わせるなら、先に **Add** で足します）。**Target** に何もつながないと、**Goal** で選んだ覚えた目標（既定は Home、または Target）へ引きます。別の点へ引くなら **Target** につなぎます。

| 設定 | 意味 |
| --- | --- |
| **Stiffness** | 引く強さ。大きいほど速く戻ります。 |
| **Damping Ratio** | 1 で行き過ぎずに到着します。1 未満は行き過ぎて揺れ、1 より大きいとゆっくり近づきます。 |

Spring は強いバネや低いフレームレートでも安定します。ほかに力がないときは、**Velocity** 出力がそのまま次の速度です。Particle Stage Output の Velocity に直接つなげます。

## 時間どおりに到着させる

更新に **Arrive** を置き、**Position** を **Particle Stage Output → Position** につなぎます。パーティクルは **Start**（未接続なら Home）から **Target**（未接続なら覚えた Target）へ移動し、**Arrival Time** ちょうどに到着して、その後はそこに留まります。

- **Time** は Time ピンが未接続のときの時計です。**Age** は生成からの秒数、**Normalized Age** は誕生 0・寿命の終わり 1 で数えるので、Arrival Time 1 は「消えるとき」です。
- **Easing** で途中の動きを変えます（Ease ノードと同じ種類）。Back と Elastic は途中で目標を通り過ぎますが、最後は目標で止まります。
- **Progress** は同じイージングで 0 から 1 へ進みます。色はこれで混ぜます。Color と Target Color を **Color To Vector4** でベクトルにし、**Lerp Vector4**（T = Progress）で混ぜ、結果を **Vector4 To Color** で Particle Stage Output の Color へつなぎます。

Arrive は位置を直接決めるので、その Position を書いている間は力（重力・Field・Spring）が効きません。到着後に力へ戻すには、Arrive の Position を書くのをやめ（たとえば Progress で分岐）、Spring で保持します。

## GPU パーティクル {#gpu-particles}

GPU パーティクルでは目標をカスタム属性に持たせます。ステージ設定の **+ カスタム属性を追加** で `Target`（Float3）、`TargetColor`（Float4）、`Home`（Float3）を作ります。Target と TargetColor は Spawn カーネルで書きます。`Home` を宣言すると、Spawn の位置が自動で記録されます。

**Spring**・**Arrive**・**Arrive Progress** の演算は CPU のノードと同じ働きです。置くと、エディターがパーティクルの Position・Velocity・Age・Home・Target を自動で配線します。Spring は加速度を返すので、`DeltaTime` を掛けてほかの力と一緒に Velocity へ足します。型付き DSL では次のとおりです。

```text
let a = spring(@Position, @Velocity, @Home, 30, 1);
@Velocity += a * dt;
@Position += @Velocity * dt;
@Color = lerp(@Color, @TargetColor, arriveProgress(@Age, 2, 9));
```

これらの演算はコンパイル時にふつうの計算に置き換わるので、エンジン側に追加の対応は要りません。

## このページで扱わないこと

- 目標を覚えずに 1 点へ引き寄せるだけなら、World Field の **Attractor** を使います（[World Field](fields.md)）。
- Point Set の点を目標にすることや、形から形への変形は今後の機能です。

## 次に進む

- [CPU パーティクル](cpu-particles.md) と [GPU パーティクル](gpu-particles.md)
- [ノードを調べる](node-reference.md)
