---
title: Goal
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md)

# Goal

パーティクルは、向かう先（**Target** と **Target Color**）と生まれた場所（**Home**）を 1 つずつ覚えられます。これを使う動きは 2 つです。**Spring** はゴムのように目標へ引き戻し、**Arrive** は決めた時間ぴったりに目標へ到着させます。散って戻る群れ、形に集まる火花、時間どおりに 1 点へ飛ぶパーティクルなどに使います。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## パーティクルごとに目標を持たせる

CPU パーティクルの **生成（Spawn）** グラフで、**Particle Stage Output** の詳細ピンを開き、**Target** に位置をつなぎます。固定の点、**Owner Matrix** の位置、**Game I/O** の値、ランダムな点、[Point Set](point-sets.md) から読んだ点など、どの値でもかまいません。あとで色を近づけるなら **Target Color** に色をつなぎます。

**Home** は配線不要です。Home を読むもの（Goal が Home の Spring、Start をつないでいない Arrive、**Particle Stage Input → Home**）があると、各パーティクルは生成時に与えられた Position を覚えます。別の点を覚えさせたいときは **Home** に自分でつなぎます。生成で Position を書いていないと Home を記録できず、コンパイル時にそう表示されます。

**Source Color** も配線不要です。Source Color を読むもの（Arrive の **Color** 出力、**Particle Stage Input → Source Color**）があると、各パーティクルは生成を終えたときの Color を覚えます。生成で書いた色、何も書いていなければ白です。別の色を覚えさせたいときは **Source Color** に自分でつなぎます。

**更新（Update）** では **Particle Stage Input → Target / Target Color / Home / Source Color** で覚えた値を読み出し、自由に計算に使えます。

<a id="spring-back-home"></a>

## バネで Home に戻す

更新に **Spring** を置き、**Acceleration** を **Integrate Motion → Acceleration** につなぎます（重力や World Field・Local Field の力と合わせるなら、先に **Add** で足します）。**Target** に何もつながないと、**Goal** で選んだ覚えた目標（既定は Home、または Target）へ引きます。別の点へ引くなら **Target** につなぎます。

| 設定 | 意味 |
| --- | --- |
| **Stiffness** | 引く強さ。大きいほど速く戻ります。 |
| **Damping Ratio** | 1 で行き過ぎずに到着します。1 未満は行き過ぎて揺れ、1 より大きいとゆっくり近づきます。 |

Spring は強いバネや低いフレームレートでも安定します。ほかに力がないときは、**Velocity** 出力がそのまま次の速度です。Particle Stage Output の Velocity に直接つなげます。

Spring に World Field の力を足すと、キャラクターが粒を散らしたり集めたりし、離れると元の場所に戻ります。[Actor Field](fields.md#actor-field-characters-that-push-effects) と `FieldActorSwarm` サンプルを参照してください。

<a id="moving-home"></a>

## Home を流れと一緒に動かす

Home は生まれた場所に留めておく必要はありません。更新で **Particle Stage Output → Home** をほかの属性と同じように書けます。次のフレームの Spring、Arrive、**Particle Stage Input → Home** は新しい値を読みます。生成で Home を書いていなければ、最初の Home は今までどおり生成時の位置です。

乱されても流れを保ちたいときに使います。更新で、何も押されていないときの粒と同じ動き（たとえば **Curl Noise** の漂い：**Particle Stage Input → Home** ＋ 漂い × Step Delta → **Particle Stage Output → Home**）で Home を動かし、Home へ向かう **Spring** を粒の力に加えます。Home はその漂いだけで動かし、Field などの力は加えません。World Field や [Actor Field](fields.md#actor-field-characters-that-push-effects) が群れを散らしても、各粒は生まれた場所ではなく、本来流れていたはずの軌道へ戻ります。押されなかった粒は Home の上にいるので、同じシードなら押された粒も押されなかった粒も同じ軌道にそろいます。

GPU パーティクルでは Update カーネルで `@Home` を書きます。たとえば `spring(@Position, @Velocity, @Home, 6, 1)` と並べて `@Home += curlnoise(@Home, 7u, 2i, 0.5) * 0.6 * dt;` と書きます。

サンプル：`CpuDriftHome` と `GpuDriftHome`（カールノイズで漂い続ける群れ。2 秒で World Field の Blast が散らし、群れは流れに戻ります）。

## 時間どおりに到着させる

![Particle Goals の挙動カーブ：Spring の減衰比（0.3 揺れ／1.0 滑らか／2.2 ゆっくり）と Arrive の到達イージング](../images/diagrams/particle-goals-curves.png)

更新に **Arrive** を置き、**Position** を **Particle Stage Output → Position** につなぎます。パーティクルは **Start**（未接続なら Home）から **Target**（未接続なら覚えた Target）へ移動し、**Arrival Time** ちょうどに到着して、その後はそこに留まります。

- **Time** は Time ピンが未接続のときの時計です。**Age** は生成からの秒数、**Normalized Age** は誕生 0・寿命の終わり 1 で数えるので、Arrival Time 1 は「消えるとき」です。
- **Easing** で途中の動きを変えます（Ease ノードと同じ種類）。Back と Elastic は途中で目標を通り過ぎますが、最後は目標で止まります。
- **Color** は同じ進み具合で **Source Color** から **Target Color** へ色を移します。Particle Stage Output の Color へつなぎます。アルファも含めて各チャンネルをリニア空間で混ぜ、色に使う進み具合は 0〜1 に収めるので、Back や Elastic でも位置は行き過ぎますが、色が両端の外に出ることはありません。詳細入力の **Start Color** と **Target Color** をつなぐと、覚えた色の代わりにそれを使います。
- **Progress** は同じイージングで 0 から 1 へ進みます。移動に合わせてほかの値を動かすときに使います。

Arrive は位置を直接決めるので、その Position を書いている間は力（重力・Field・Spring）が効きません。到着後に力へ戻すには、Arrive の Position を書くのをやめ（たとえば Progress で分岐）、Spring で保持します。

## GPU パーティクル {#gpu-particles}

GPU パーティクルでは目標をカスタム属性に持たせます。ステージ設定の **+ カスタム属性を追加** で `Target`（Float3）、`TargetColor`（Float4）、`Home`（Float3）、`SourceColor`（Float4）を作ります。Target と TargetColor は Spawn カーネルで書きます。`Home` を宣言すると Spawn の位置が、`SourceColor` を宣言すると Spawn の色が自動で記録されます。

**Spring**・**Arrive**・**Arrive Progress**・**Arrive Color** の演算は CPU のノードと同じ働きです。置くと、エディターがパーティクルの Position・Velocity・Age・Home・Target・SourceColor・TargetColor を自動で配線します。Spring は加速度を返すので、`DeltaTime` を掛けてほかの力と一緒に Velocity へ足します。Arrive Color（カーネルのテキストでは `arriveColor(@SourceColor, @TargetColor, @Age, 時間, イージング)`）は混ぜた色を返すので、`@Color` に書きます。

## 形から形へモーフ {#morph-between-shapes}

[Point Set](point-sets.md) を使うと、粒ごとに生まれる点と目標の点の両方を決められます。サンプル `CpuPointSetMorph` を開くと、球の 325 点がトーラスの 833 点へ流れ込みます。

1. **Emission**：`MorphFrom` の **Point Set Count** を **Initial Burst** につないであるので、球の点 1 つにつき粒が 1 つ生まれます。
2. **Spawn**：**パーティクル ID** を 2 つの **Point Set Sample**（選び方 **頂点**）の **インデックス** につなぎます。1 つ目は `MorphFrom` を読んで Position にします。2 つ目は `MorphTo` を **番号の扱い** **別の集合に合わせる**・**合わせる集合** `MorphFrom` で読むので、粒 i はトーラスの点 ⌊i × 833 ÷ 325⌋ を取ります。その Position を **Target** に書きます。
3. **Update**：**Arrive**（Arrival Time 2.5 秒、In-Out Cubic）が Home から Target へ運び、**Progress** で青からオレンジへ色を移します。

Attribute Graph の形を変えると、別の形どうしのモーフになります。どちらかの集合に **Point Set Weight** をつけると、数と番号は選んだ部分（メッシュの 1 セクションなど）だけになります。エンジンのメッシュは、エンジンが送ってくるまで数が 0 です。

GPU パーティクル（`GpuPointSetMorph`）では、カーネルで同じことを書きます。4,096 個を一度に出し、`particleId` が `pointSetCount("MorphFrom:points")` 以上なら `@Lifetime` を 0 にし、`@Target` は `pointSetSample("MorphTo:vertex", floor(particleId * to / from))` から読みます。

## ロゴからロゴへモーフ {#morph-between-logos}

粒は絵から絵へ色を運べます。サンプル `CpuLogoMorph` を開くと、青いリングの上に生まれた粒が、オレンジとマゼンタの市松模様の円へ飛びながら色を変えます。

1. **Attribute Graph**：ロゴごとに平面 → **Point Attributes** → **Point Set Weight** → **Point Set Output**（`LogoA`・`LogoB`）。各 Point Attributes カードの中で **Point Texture** が **Procedural Texture**（ロゴ）を各点の UV で読み、その Color を **Color** につなぎます（[テクスチャを読む](point-sets.md#read-a-texture)）。Point Set Weight がアルファ 0.5 以上の点だけを残すので、ロゴの形の上だけで生まれ、ロゴの形の上だけに着きます。
2. **Spawn**：`LogoA` の **Point Set Sample** が Position を、**Read Point Attributes → Color** が粒の Color を決めます。`LogoB` の 2 つ目の Point Set Sample（Stream 1 なので別々に選ぶ）が **Target** と **Target Color** を決めます。
3. **Update**：**Arrive**（2.5 秒、In-Out Cubic）の **Position** を Position へ、**Color** を Color へつなぎます。Source Color は生成時の色なので、各粒はロゴ A の自分の場所の色からロゴ B の着く場所の色へ変わります。

どちらかの Procedural Texture を編集すると自分のロゴどうしのモーフになります。Point Texture の **Engine texture** でエンジンのテクスチャを選ぶと、エンジンの画像を読みます。`GpuLogoMorph` は同じものを GPU パーティクルで作ったものです。Spawn で `pointSetRead("Color", …)` から `@Color` と `@TargetColor` を書き、Update で `arrive` と `arriveColor` を使います。

## 形から形へ、終わらずに続ける：ドローンショー {#drone-show}

![地上に並んだ光が、地球、ハート、二重らせん、蝶の形になり、また着陸する](../images/drone-show.png)

Goal は、粒が生きている間に変えられます。サンプル `CpuDroneShow` では、420 個の光が一度だけ生まれて、消えません。離陸して、地球、ハート、二重らせん、羽ばたく蝶になり、着陸してまた始めます。

1. **Attribute Graph**：形はどれも **Procedural Spline** → **Point Set Output** です。
2. **Spawn**：粒は、離着陸の場所の自分の位置に立ちます。**Life** はとても大きな数なので、消えません。
3. **Update**：Particle ID から、すべての形の線の上での自分の場所を読みます（**Sample Curve**）。形ごとに 1 つある **Lerp** の列が、ショーの時刻の **Smoothstep** が開くと、Goal を次の形へ移します。**Spring → Target** が光をそこへ飛ばします。**Own delay** で、少しずつずれて飛び立ちます。

最後の Lerp は離着陸の場所に戻るので、つなぎ目なく繰り返します。形を変えるには、ノットを動かします。形を足すには、Point Set を 1 つと、Update に 1 行を足します。

### 避けて、壊れる光 {#drone-show-break}

![明るい光がハートの中を飛ぶ。当たった光は白く点滅して落ち、ハートに切れ目ができる](../images/drone-show-break.png)

`CpuDroneShowBreak` は、同じショーの中を、明るい光（Visitor）が飛ぶサンプルです。

- **避ける**：World Field の `Visitor` がその光を、`Player` がゲームの中の `Libera.Player` タグの [Field Source](fields.md) を集めます。Update では、その押す力を Spring に足すので、光はよけて、また戻ります。
- **壊れる**：1.4 m より近づかれた光は壊れます。それからの秒数を **Custom 0** が覚えます。その瞬間から Spring は効かず、重力と地面の **Collide Plane** だけになり、白く点滅して、やがて消えます。
- **壊れたまま**：壊れた光の場所は、次の形でも空いたままです。ショーが最初に戻ると直ります。

ゲームでは、Visitor を消して、プレイヤーや弾に Field Source を付けてください。

## このページで扱わないこと

- 目標を覚えずに 1 点へ引き寄せるだけなら、World Field の **Attractor** を使います（[World Field](fields.md)）。

## 次に進む

- [CPU パーティクル](cpu-particles.md) と [GPU パーティクル](gpu-particles.md)
- [ノードを調べる](node-reference.md)
