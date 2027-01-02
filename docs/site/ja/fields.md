---
layout: bilingual
title: World Field
lang: ja
translation_url: /fields/
---

# World Field

> **対象：** エフェクトアーティスト・デザイナー向け — タグ付きの速度場・密度場・ノイズ場・カーブ場でエフェクト同士を連動させます。

**World Field** を使うと、エフェクトがほかのエフェクトやゲーム世界に反応できます。流れの近くで光る火花、エネルギーの粒が届くと光る水晶、煙や葉を吹き流す風、プラズマを押しのける手などです。エフェクト同士は配線ではなく **タグ** で見つけ合います。

Fluid の速度や自分の粒を巻く渦のように、エフェクトが自分で作って自分だけで読む Field は [Local Field](local-field.md) です。スコープの Local Field グラフには、World Field のグラフと同じ Primitive・Procedural・Composite・SDF・Derived の Field ノードをタグ無しで置けます。エフェクト自身のタグ付きの Point Set とパーティクルだけを集める **Collect Libera Particles** も置けます（[このエフェクトの点を集める](local-field.md#local-collect)）。ひとつのエフェクトの中だけの点と線は [Local Topology](local-field.md#local-topology) です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## しくみ

![World Field の仕組み：タグ付きエフェクト・Primitive Field・ゲーム物理が World Field グラフに集まり、名前で読み出される](../images/diagrams/world-fields-flow.png)

1. ほかのエフェクトに見つけてほしいものに **タグ** を付けます。パーティクル（またはエフェクト）を選び、**タグ** ボタンで `Libera.Trail` などを付けます。タグは `Ki.Blue` のように、親と子の名前をドットでつなぎます。パーティクル（CPU／GPU で動く Particle カード・Fluid 3D・Direct Draw）が集められるのは、その **World Field に書き込む** がオンのときだけです。既定はオフなので、エフェクトにタグを付けても、中のパーティクルが全部書き込まれることはありません。
2. ファイルの上部にある **World Field** カードで **グラフを編集** を選びます。タグの付いたものを集めるノードを置き、**Field 名** を付けます。
3. Effect Graph のパーティクルの生成・更新ステージで、**World Field** ノードを使って名前で読みます。

どのエフェクトも、フレーム開始時の世界を読みます。そのため、エフェクトの更新順で結果は変わりません。

<span id="collect-and-publish"></span>

## 集める・公開する

| ノード（World Field グラフ） | すること |
|---|---|
| **Collect Libera Particles** | タグが合うすべてのエフェクトのパーティクルを毎フレーム集めます。**Radius** は影響が届く距離です。**形状**（Shape）を 1 にすると、システムごとのパーティクルをトレイルのようにリボンでつなぎます（[例](#glow-near-a-stream)）。**入ったものを覚える** をオンにすると、**中心（Offset）** から Radius 以内に入ったパーティクルを、いつ・何番目に入ったかとともに記録します。外に出て **忘れるまで** の秒数が過ぎたものは忘れます。 |
| **Primitive Field** | 近くのものを押す形（球・箱・カプセル）の Field を、選んだタグ付きで世界に置きます。[Field を公開する](#publish-a-field)を参照してください。 |
| **Collect Libera Fields** | ほかのエフェクトが公開した、タグが合う Field を集めます。**合成**で複数の Field の混ぜ方を選びます。**足す**は力を足し合わせ（Influence は最も強いもの）、**最も強いもの**・**最も弱いもの**はそれだけを使います。どのエフェクトが先に公開しても結果は同じです。 |
| **Collect External Shapes** | ゲーム側が **Libera Field Source** で登録した形（球、カプセル、箱。タグ、速度、強さ、4 つの Channels つき）を集めます。**Push** の **外へ** は一番近い形から外へ押し（Strength を負にすると引き寄せます）、**まわりを回る** は形の上向きの軸のまわりを回します。[ゲーム側からの Field](#fields-from-the-game)を参照してください。 |
| **Collect Libera Fluids** | タグが合うすべてのエフェクトの Fluid 2D・Fluid 3D のシミュレーションを集めます。流れでほかのシステムのパーティクルを運べます。[流体を Field として読む](#fluids-as-fields)を参照してください。 |

**タグの合わせ方** では、タグのどれかが合えばよいか、すべて合う必要があるか、どれも合わないものを集めるかを選びます。**自分を除く**は最初からオンです。プレビューのようにエフェクトを単体で再生すると自分しか見えないので、自分のパーティクルで試すときはオフにします。

### Field とオーナー {#fields-and-owner}

**Offset** で置いた Field は、[エフェクトの原点](large-worlds.md#the-effect-origin)から数えた場所にあります。衝突ノードの形も同じです。オーナーが回転や拡大縮小をしても、再生を始めたあとに動いても、付いていきません。同梱の Field サンプルでは、粒も付いていきません。粒だけがオーナーと一緒に回ると、Field から離れてしまうからです。

### Field と Effect ノード {#effect-nodes}

[Effect ノード](groups.md#effect-nodes)で置いたエフェクトは、Field にとっては、ゲームが再生したときと同じく別のエフェクトです。外側のエフェクト、同じファイルの 2 つのコピー、置いたエフェクトの中のエフェクトが、同じ名前の Field を持っていてもかまいません。それぞれが自分のものを読みます。

お互いを見つける方法は、ほかのエフェクト同士と同じくタグだけです。そのため **自分を除く** で除かれるのは、その Field を持つエフェクトだけです。外側のエフェクトの Field は、中に置いたエフェクトのタグ付きの粒と Field を集めます。逆も同じです。除きたいときはタグを使います。

* 集めたい粒に、置いたエフェクトが使っていないタグを付けて、そのタグを集める
* または **タグの合わせ方** を、置いたエフェクトのタグが合わないものだけを集める設定にする

<a id="dependencies"></a>
### だれが何を読むか：依存関係

タグはワイヤーなしでエフェクト同士をつなぐので、LIBERA FX はプロジェクト全体で、どのタグをだれが出し、だれが読むかを把握しています。対象は、開いているエフェクトのフォルダーとグループライブラリのフォルダーにあるすべてのエフェクトで、開いていないファイルも含みます。開いているエフェクトは、編集中の内容で数えます。

次のとき、**グラフの問題** ウィンドウが Collect ノードに警告を出します。

- 読んでいるタグを、プロジェクトのどのエフェクトも出していない（出すエフェクトが現れるまで空のままです）。
- タグは出ているが、別の種類としてだけ出ている（たとえば Field として出ているのに、ノードは流体を集めている）。
- 読んでいるタグと 1 文字違いのタグが出ている（**Embers のことですか？**）。

2 つのエフェクトが互いに読み合うのは問題ありません。どちらも相手の 1 フレーム前の値を読むので、実行の順番で結果は変わりません。検査でエクスポートが止まることはありません。エクスポートの状態表示に、そのエフェクトの警告が出ます。

**編集 > 依存関係…** は、アクティブなエフェクトが頼っているもの（再生するエフェクト、アセット、読むタグとそれを出すエフェクト）と、頼っているもの（それを再生するエフェクト、それが出すものを読むエフェクト）を一覧にします。読めないファイルがあったときは、一覧が不完全だと表示します。エクスポートしたパッケージにも同じ一覧が入るので、エンジン側で必要なエフェクトやタグがわかります（[カスタムエンジン](custom-engine.md#dependencies)を参照）。

<span id="publish-a-field"></span>

## Field を公開する

**Primitive Field** は、それを読むものを押します。Force を Velocity に足すパーティクル、ほかのエフェクト、そして（オンにすれば）ゲームの剛体です。

| 設定 | すること |
|---|---|
| **形状** | **点**（半径の球）、**半分の大きさ**で決まる**箱**、**カプセル**（エフェクトの Y に沿った線分。半分の長さ = 半分の大きさの Y）です。箱とカプセルはエフェクトの軸に沿い、オーナーが回っても回りません。 |
| **半径**・**強さ** | 押す強さは芯（点、または箱の内側）で**強さ**、芯の外へ**半径**離れると 0 になります。強さを負にすると逆向きに押します。 |
| **押し方** | **引き寄せ**は中心へ引き、**風**は **Direction** の向きに吹き、**渦**は Direction を軸に渦を巻きます。 |
| **時間** | **ずっと**、**一瞬**は **Duration** 秒だけ、**弱まる**は Duration 秒かけて強さから 0 へ弱まります。時間はエフェクトの開始から数えます。公開するだけのエフェクトは、Field が続いている間は終わりません。 |
| **エンジンの物理も押す** | 範囲内の剛体も押します。一瞬のものは 1 回の押し（速度の変化）、それ以外は加速度で、フレームレートが変わっても同じです。押す力は Field の中心から端へまっすぐ弱まり、剛体の重さには関係しません。 |
| **Linger** | Field が弱まったり終わったりした後も、押す力が空気に残る秒数（0 でオフ）。下を参照してください。 |
| **Offset** | 芯をエフェクトの原点から動かします。 |
| **Shell** | メートル。届く範囲のいちばん外側の、この厚さの帯だけを押します。帯の真ん中がいちばん強く、衝撃波のようになります（0 で範囲全体）。 |
| **Growth** | 半径が 1 秒に広がるメートル数です（負なら縮み、0 になると Field は消えます）。 |
| **遅延**（Delay） | Field が始まるまでの秒数です。時間・Growth・Duration はそこから数えます。まだ始まっていない Field があるあいだ、エフェクトは自動では終了しません。 |

例: 爆発は、強さを負にした点で、時間は**一瞬**、エンジンの物理をオンにします。突風は、押し方が**風**、時間が**弱まる**の箱です。

**収縮してから爆発**（サンプル **FieldExplosion**）: 1 つ目の点は時間**一瞬**で 0.6 秒引き寄せます。2 つ目の点は強さを負にして、**遅延** 0.6、**Growth** 12、**Shell** 1.5、時間**弱まる**にすると、その後に衝撃波が外へ広がります。

今の選択では効かない設定は灰色になります。半分の大きさは形が箱かカプセルのとき、Direction は押し方が「引き寄せ」以外のとき、Duration は時間が「ずっと」以外のときだけ使えます。

**残る風。** **Linger** を使うと、Field が吹いている間、押す力が世界で共有する風のグリッドにもたまります。Field が弱まったり終わったりした後も、力は各セルに残り、弱まりながら隣のセルへ広がります。Linger 秒で約 3 分の 1、その 3 倍の時間で約 20 分の 1 になります。エフェクトが 1 つも動いていない間も弱まり、ゲームの一時停止中は止まります。ゲームが別のシーンやレベルへ移ると、なくなります。残る風の中で始まったエフェクトは風に押されるので、同じシードでも動きが変わることがあります。Collect Libera Fields は、タグが合う残った力を **Force** に足します（CPU と GPU のどちらのパーティクルでも）。Libera Field Receiver もこの力を受けます。セルは 1 m なので、車の後に残る風のような、大きくてゆるやかな動きに向いています。Field はエフェクトが始まった場所に立ち、オーナーには付いて行きません。車の後の風を作るには、車が数メートルごとに短いエフェクトを始めます。どの向きにも 15 m までしか届かない Field なら、必ず残ります。点は**半径**、箱とカプセルは**半径**＋**半分の大きさ**です。それよりずっと大きい Field は風を残しません。正確な上限は 32,768 セルなので、細長い Field はもっと遠くまで届いてもかまいません。Linger に対して大きすぎる Field は、カードと **グラフの問題** が知らせ、どうすればよいかも書きます。再生中に **Growth** で大きくなりすぎたときは、エンジンのログに一度だけ出ます。エフェクトが感じるのは、自分のいる所のまわりに残った風です。どの向きにも少なくとも 20 m までで、同じタグの風が一辺 64 m、65,536 セルの箱に収まるときは全部です。

<span id="fluids-as-fields"></span>

## 流体を Field として読む

Fluid 2D・Fluid 3D は、**World Field に書き込む** をオンにすると World Field に加わります。タグは流体ノードの **タグ** ボタンで選びます。タグが合う **Collect Libera Fluids** の Field は、その流体の流れを読みます。

| 出力 | Collect Libera Fluids のとき |
|---|---|
| **Velocity** | その場所の流体の速度（m/s、エフェクトの軸）。 |
| **Force** | Velocity × **強さ**。パーティクルの Velocity に足すと、流体に運ばれます。 |
| **Influence** | その場所の流体の密度（最大 1）。 |
| **Density** | 同じ密度ですが、1 で切りません。ほかの種類の Field では Influence と同じです。 |
| **Temperature** | その場所の流体の温度（炎のとき。煙、水、ほかの種類の Field では 0）。 |
| **Inside**・**Count** | 流体の箱の内側で 1。その点を含む流体の数。 |

重なった流体は速度と温度を足し合わせます。**流体の上限**（1〜8、既定 4）は 1 つの Field が読む流体の数です。Fluid 2D が平面のまわりに持つ厚みは、流体の設定 **Field としての厚み** です。0 なら、どれだけ離れていても読めます。

GPU パーティクルは流体を GPU 上で読みます。同じエフェクトの流体ならそのフレームの流れ、別のエフェクトの流体なら 1 フレーム前の流れです。CPU パーティクルのためには、流体が 2〜3 フレーム遅れて読み戻されます（CPU のだれも読まない流体は読み戻されません）。同じエフェクトの流体を読むときは **自分を除く**（既定でオン）をオフにします。エディターのプレビューは流体を World Field に渡さないので、そこでは Field が空になります。エンジンで再生してください。サンプルは **FieldFluidCarry** です。

**同じエフェクトの流体には、タグは要りません。** Fluid 2D・Fluid 3D のカードは、それ自体が Field です。**Field** の出力を同じ Local Field グラフの Composite Field につなぐか、World Field ノードで流体の名前を選びます。出力は上の表と同じで、カードの **強さ** は Force に掛かります。読めるのは、流体のスコープと、その下のスコープのパーティクルです。Spawnable Group の中では、各インスタンスが自分のインスタンスの流体を読みます。だれも読まない流体については、計算もコピーも読み戻しもしません。CPU のだれかが読むときは、何フレーム遅れるかと 1 フレームに何バイトかかるかがカードに出ます。

## Field の種類: 合成・式・線・動く空気・粒 {#field-kinds-combine-formulas-lines-moving-air-and-particles}

集める・公開するだけでなく、World Field グラフの中で Field そのものを作れます。タグを持たず、そのエフェクトだけが同じ **World Field** の出力で読みます。

| ノード | はたらき |
|---|---|
| **Composite Field** | **A** と **B** につないだ 2 つの Field を合成します（Field ノードの出力をワイヤでつなぎます）。**Add** は力を足し、**Multiply** は A に B の影響度を掛けるマスク、**Blend** は **混ぜ具合**、または **重み** につないだ Field の影響度で A から B へ混ぜ（この 2 つは、**使う値** で影響度の代わりに密度か温度も選べます）、**Max** / **Min** は影響度が強い方 / 弱い方を選びます。もっと多くを合成するときは、Composite を次の Composite の A につなぎます（最大 8 段）。 |
| **Carry Field** | 流れに運ばれる Field です。[流体に運ばれる Field](#carry-field) を参照してください。 |
| **Procedural Field** | 位置の式で作る、端の無い Field です。**Noise**: カールノイズ（たまらずに渦を巻く流れ）で、**周波数**、**オクターブ数**、**流れる速さ**、**シード** を持ち、影響度は 0〜1 のノイズです。**Gradient**: **Offset** で 0、Offset + **終点** で 1 になり、終点の向きに押します。**Radial**: Offset から外へ押し、**半径** で 0 になるまで **弱まり方** の累乗で弱まります。 |
| **Derived Field** | エフェクトがすでに持っている線から作る Field です。CPU パーティクルシステムの粒を生まれた順につないだ線（**Ribbon**）、Topology の線（**Topology**）、または曲線の Point Set（**Curve**：Procedural Spline か Engine Spline）。**半径** の中で、いちばん近い線までの Distance、Direction、Along、Tangent と、そこへ引き寄せる **Force**（Direction × 強さ × 影響度）を返します。曲線では **流れ** が線に沿って押し（Tangent × 流れ）、**渦** が線のまわりを回します（(Tangent × Direction) × 渦）。 読むのは 4,096 点までです（Trail では、粒の数 × Trail の点の数 × [補間](particle-topology.md#interpolate) の **1 つなぎの分割数**）。超えた分は読まずに数えます（`fieldTruncations`）。 |
| **Line Velocity Field** | Topology の線が動く速さです。**半径** の中で、いちばん近い線のいちばん近い場所の **Velocity** と、**Force** = Velocity × 強さ を返します。Trail の点は、先頭がその点を置いたときの速度を覚えています。ほかの線の点は、いまの速度を返します。引き寄せる力はなく、離れても弱くなりません。同じ Topology の Derived Field と [合成します](#carried-by-a-ribbon)。 |
| **Simulation Field** | 自分で動く空気です。**Offset** のまわりの箱（**半分の大きさ**）を **セルの大きさ** で分けた格子を、**ソース** につないだ Field が毎フレーム押します。空気は自分の流れに乗って運ばれ、**拡散** で広がり、**減衰** の秒数で弱まります。**Fluid** は空気がたまらないようにするので、押した空気が渦や渦の輪になります。読む側は **Velocity** と、**Force** = Velocity × 強さ を受け取ります。 |
| **Particle Field** | 1 つのパーティクルシステムの粒から作る Field です。**パーティクルシステム** に、同じスコープ（World Field グラフならルート）の CPU か GPU のパーティクルシステムの名前を入れます。毎フレーム、粒を格子（**Offset** のまわりの箱の **半分の大きさ**、**セルの大きさ**。1 軸 64 セル、全部で 32768 セル、粒は 65536 個まで）に集めます。**集めるもの Density**: 力は混み合ったセルから押しのけます。**Velocity**: Velocity は粒の平均の速度で、力 = Velocity × 強さ。**Attribute**: カスタム属性の平均（**属性** にその名前を入れます。Vector 4 と Color は最初の 3 つの値）。影響度 = セルの粒の数 ÷ **満杯の密度**（1 まで）。CPU のシステムはフレーム開始時の粒を読みます（1 フレーム遅れ。自分の Field を自分が読むときも同じ）。GPU のシステムは GPU で集めて読み戻します（2〜3 フレーム遅れ。ノードに 1 フレームのバイト数と一緒に表示）。CPU と GPU はビット単位で同じ格子を作ります。 |

**Primitive Field** もエフェクトの Field として読めます。出力を Composite につなぐか、World Field ノードで読みます（タグ不要）。

よく使う形:

- **球の中だけの乱流**: Noise × Primitive の球（Multiply）に、同じ球を足して（Add）外へ出たものを戻す。サンプル **FieldNoiseSphere**。
- **空気のひと吹き**: Gradient の押し × 一瞬だけの Primitive の球（時間: 一瞬）を、Fluid の Simulation Field の Source にする。サンプル **FieldVortexPuff**。
- **穴へ渦を巻き、吹き払われる煙**: 単純な Field を 4 つ足し、そのうち 1 つを遅らせます。[作り方](#smoke-swirl)を参照してください。
- <span id="glow-near-a-stream"></span>**流れの近くで光る火花**：流れの **Particle** カードに `Libera.Trail` タグを付けます。World Field グラフに **Collect Libera Particles** を置き、同じタグ、**Shape** 1、**Radius** 0.8、**自分を除く** オフにします。火花の更新ステージで **World Field** ノードがそれを読み、明るさに **Influence** を掛けます。
- **線にまとわりつく粒**: Topology から作る Derived Field。サンプル **CpuPointSetTopology**（球のほう）。
- **リボンに反応する粒**: リボンの Trail から作る Derived Field を、ほかのパーティクルが読む。サンプル **GpuRibbonDust**。
- **リボンに運ばれる粒（速いほど遠くまで）**: Line Velocity Field × 同じ Trail の Derived Field。サンプル **GpuRibbonDust**。[作り方](#carried-by-a-ribbon) を参照してください。
- **道すじに沿った風のトンネル**: 曲線から作る Derived Field と、流れ・渦。[曲線を使う](point-sets.md#use-a-curve)を参照してください。
- **空気をかき混ぜる粒**: 1 つのシステムの速度の Particle Field を、別のシステムが読みます。サンプル **FieldParticleVortex**。
- **群れを離す**: システム自身の Density の Particle Field を、同じシステムが読みます。

### 流体に運ばれる Field {#carry-field}

Composite Field は、1 つの場所の値を足したりマスクしたりします。**Carry Field** は場所のほうを変えます。**流れ** がどこから来たかをたどり、その場所の **Field** を読みます。Noise を煙の流体に運ばせると、煙の中で止まっているのではなく、煙と一緒に渦を巻きます。

1. Local Field グラフに **Fluid 3D** と **Procedural Field**（Noise）を置きます。
2. **Carry Field** を追加し、**Field** に Noise を、**流れ** に流体の **Field** 出力をつなぎます。
3. World Field ノードで Carry Field を読むか、Composite Field の **A** につなぎます。煙の中だけを残すには、**B** に流体をつないで **掛ける（マスク）** にし、**使う値** を **密度** にします。

![同じ煙の絵が 3 枚：止まっている Noise、煙に運ばれた Noise、運ばれた Noise に煙の密度を掛けたもの](../images/carried-noise.png)

*左：Noise だけ。中：煙に運ばれた Noise。右：運ばれた Noise に煙の密度を掛けたもの。*

**秒数** は、流れを何秒さかのぼるかです（最初の値は 0.25）。そこまで行くと最初に戻ります。半周ずれた 2 つの読み取りを混ぜるので、戻るところは見えません。糸のようにちぎれて見えるときは、秒数を小さくします。

- 流れにつなぐのは、Velocity を持つ Field です。流体、Collect Libera Fluids、Simulation Field、Particle Field、Line Velocity Field、Collect External Shapes が使えます。
- **Noise** は、読み直すたびに別の部分を使います。そのため模様は先へ進み、元に戻りません。ほかの Field には決まった場所があります。球やグラデーションを運ばせると、流れに沿って引き伸ばされ、秒数の間に 2 回、やわらかく脈打ちます。
- 運ばれた Noise をよく見ると、明るさが少しだけ揺れます。秒数が最初の値なら、1 秒に 4 回です。とても均一に見せたいときは、右の絵のようにマスクを使うか、**強さ** を小さくします。
- Carry Field は何も記憶しません。ループしても時刻を飛ばしても、同じ絵になります。
- 8 段の連結のうちの 1 段と数え、1 つの連結に入れられるのは 1 つです。連結の中で Carry Field より前にあるものは 2 回読まれます。動かさなくてよい重い部分は、後ろに置いてください。

### Composite Field での Velocity {#composite-velocity}

| 演算 | 結果の Velocity |
|---|---|
| **足す** | A の Velocity + B の Velocity。 |
| **掛ける（マスク）** | A の Velocity × B の **影響度**。B の Velocity は使いません。 |
| **混ぜる** | A の Velocity から B の Velocity へ、**混ぜ具合** または **重み** につないだ Field の影響度で混ぜます。 |
| **強い方** / **弱い方** | 影響度が強い方 / 弱い方の Field の Velocity。 |

Force も同じ決まりです。Velocity を持つ Field は、Line Velocity、Simulation、Particle（集めるもの: **速度**）、Collect Libera Fluids、Collect External Shapes です。ほかの Field の Velocity は 0 なので、**足す** では Force だけが変わります。

<a id="carried-by-a-ribbon"></a>
### 作り方：リボンに運ばれる塵

1. リボンを描く粒の Topology グラフに **Trail** を置き、出力に名前を付けます（例: `Ribbons`）。この粒は CPU パーティクルにします。
2. World Field グラフに **Derived Field**（**元** は **Topology**、`Ribbons`）を追加し、`Near` と名付けます。影響度は線の上で 1、半径の端で 0 です。
3. 同じ Topology、同じ半径の **Line Velocity Field** を追加します。
4. **Composite Field** の **演算** を **掛ける（マスク）** にして、**A** に Line Velocity Field、**B** に `Near` をつなぎます。名前は `Carry` にします。
5. 塵の Update で `Carry` の **Velocity** を読み、Velocity × Step Delta × 好きな数 を粒の Velocity に足します。その後に **Drag** を置くと、リボンが通り過ぎたあと、塵はまた止まります。

これで、速いリボンほど塵を遠くまで運びます。先頭が通ったあと、どれだけ長く効くかは、Trail の **長さ（秒）** と **トレイルの点の数** で決まります。

エフェクト全体の動きは数えません。エフェクトの中で線の点が動いた分だけです。先頭が離れた場所へ飛んだとき（テレポート）、その動きは速度になりません。どちらの Field も前のフレームの線を見ます。GPU パーティクルが作る線は読めません。読む側は GPU パーティクルでもかまいません。

<a id="smoke-swirl"></a>
### 作り方：渦を巻いてから晴れる煙

![Godot での FieldSmokeSwirl（1.0、2.6、3.3 秒）：トゥーンの煙が暗い穴へ渦を巻き、力の輪が真ん中から広がって外へ押し出す](../images/field-smoke-swirl.png)

サンプル **FieldSmokeSwirl** の煙は、自分では動きません。4 つの Field が押していて、それぞれの仕事は 1 つだけです。

[![FieldSmokeSwirl の World Field グラフ：上に 4 つの Field、2 つずつ足して Flow になる](../images/editor/field-smoke-swirl-ja.png)](../images/editor/field-smoke-swirl-ja.png)

| Field | 仕事 | 大事な設定 |
|---|---|---|
| **Pull** | 2.5 秒まで、煙を穴へ引き込みます。 | Primitive Field。押し方 **引き寄せ**、時間 **一瞬**、Duration 2.5 |
| **Swirl** | 2.5 秒まで、穴のまわりを回します。 | 同じ設定で、押し方は Y 軸まわりの **渦**、強さは Pull より大きく |
| **Curl** | ずっと、きれいな円を腕とすき間にくずします。 | Procedural Field。**ノイズ** |
| **Push** | 2.5 秒に、真ん中から外へ煙を晴らします。 | Primitive Field。強さを負に、**遅延** 2.5、**Growth** と **Shell** で外へ走る輪に |

1. World Field グラフに 4 つの Field を追加し、それぞれに **Field 名** を付けます。
2. **Composite Field**（演算 **足す**）で 2 つずつ足します。最後の 1 つの名前を `Flow` にします。
3. 粒の Update に **World Field** を追加して `Flow` を選び、Force × Step Delta を速度に足します。その後の **Drag** で、煙が飛んでいかないようにします。

粒は `Flow` だけを読むので、力を足す・外す・時間をずらすときに、粒のグラフを開く必要はありません。Push の Delay を 1 にしたり、Swirl の Direction を (0, -1, 0) にしたりして試してください。

煙は CPU で動きます。粒は多いときで約 1,500 個です。

**Simulation Field の焼き込み。** ノードを選び、ノードプロパティの **焼き込み** を押します。エディタはエフェクトを 0 秒から 1/60 秒刻みで **焼き込み秒数** だけ実行し、1 秒に **焼き込みフレームレート** 回（1〜60、60 の約数）格子を記録してノードに保存し、**焼き込みを再生** をオンにします。オンの間、Field はシミュレーションせずに記録を再生します（フレーム間は補間し、最後のフレームのあとはそれを保ちます。**焼き込みをループ** なら最初に戻ります）。シミュレーションのコストがかからず、どのエンジンでも同じ結果になります。焼き込み中は、エフェクトの何かがこの Field を読んでいる必要があります。焼き込み後にグラフや焼き込み設定が変わると、ノードプロパティに「古い」と表示されるので焼き直してください。**焼き込みを消去** はデータを消してライブに戻します。「焼き込みを再生」をオフにすると、データは残したままライブで動きます。コマンドラインからも同じ焼き込みができます（[一括変換・ビルド連携](batch-conversion.md)）。

<span id="read-a-field-in-particles"></span>

## パーティクルで Field を読む

**Particle** カード（CPU でも GPU でも可）の生成・更新ステージに **World Field** を置き、Field を選びます（粒の現在位置以外で読むときは **位置** ピンをつなぎます）。出力は次のとおりです。

| 出力 | 意味 |
|---|---|
| **Influence** | 一番近い元の上で 1、Radius で 0。色や大きさに掛けると光るように見せられます。 |
| **Inside** | Radius 以内なら 1、それ以外は 0。 |
| **Distance**・**Direction**・**一番近い点**（Nearest Point） | 一番近い元の場所。 |
| **Count** | Radius 以内にある元の数。 |
| **Force** | 集めた Field（と残る風）の押す力を合わせたもの。Velocity に足すとパーティクルが押されます。 |
| **Velocity** | Collect External Shapes で、一番近い形の速度。手の動きでパーティクルを引きずるときなどに使います。Simulation Field では、その場所の空気の速度。Collect Libera Fluids では、その場所の流体の速度。Line Velocity Field では、いちばん近い線の場所の速度。 |
| **Channels** | Collect External Shapes で、ゲームが一番近い形に設定した 4 つの値（Vector4。溜め量やチームの色など）。 |
| **Along**・**Tangent** | リボン形の Field で、リボンに沿った 0〜1 の位置とその向き。 |
| **Captured**・**Time Since Captured**・**Capture Order** | 覚える Field で、一番近いパーティクルが捕まったか、何秒前か、何番目か（0 が最初）。 |

**World Field (Scalar)** と **World Field (Vector3)** は、出力を 1 つだけ値として読みます。GPU パーティクルも **World Field** ノードで同じ出力を読めます。Fluid 2D と Fluid 3D は、Field で押せます（**Pushed by**）。[Particles on the GPU](gpu-particles.md)・[Fluid](fluid.md#push-the-fluid-with-world-fields-wind) を参照してください。

<span id="surfaces-sdf-field"></span>

## 表面を使う：SDF Field

**SDF Field** は表面までの符号付き距離です。パーティクルを表面に吸着させる、表面に沿って流す、跳ね返す、内側かどうかを調べる、といったことに使えます。World Field グラフに追加し、**Field 名** を付けます。

- **ソース — 形状：** **SDF Shape** ノードを **Previous** でつなぎ、最後の 1 つを **Shapes** につなぎます。形状は **球**（サイズ X = 半径）、**箱**（サイズ = 半分の大きさ）、**カプセル**（X = 半径、Y = Y 方向の半分の長さ）、**トーラス**（X = 輪の半径、Y = 管の半径）、**平面**（+Y を向く XZ 平面）で、**中心** と **回転**（度）を持ちます。最初の形状が表面の始まりで、続く形状は **演算**（和・差・積と、**滑らか** メートルでなめらかにつなぐスムーズ版）で合わさります。
- **ソース — 焼き込み：** ノードプロパティの **焼き込み** を押します。形状、または **焼き込むメッシュファイル**（保存済みプロジェクトからの相対パスの OBJ・PLY・glTF・FBX）を、最長辺に **焼き込み解像度** 個（最大 64）のセルの距離の格子に焼き込み、ソースを「焼き込み」にします。格子は形状に半径を足した範囲を覆い、その外でも距離は正しく伸びます。形状・メッシュ・設定が焼き込み後に変わると状態欄に表示されます。**ファイルの上**・**ファイルの正面**・**1 単位のメートル**・**左右を反転** は、[Point File](point-sets.md#point-files) カードと同じ働きです。同じ設定にすると、表面がカードの点と重なります。FBX には軸と単位が書かれているので、ファイルを指定するとこれらの設定に入ります。コマンドラインからも同じ焼き込みができます（[一括変換・ビルド連携](batch-conversion.md)）。
- **力のモード：** **反発** は半径の内で表面から外へ押します。**吸着** は表面へ引き、表面の外 **浮かせる距離** の位置で止めます。**流れ** は表面に沿って動かします（**流れの向き** を表面に沿わせたもの）。**なし** は押さず、問い合わせだけに答えます。

読む側はどこでも次の値を得られます：**距離**（内側は負）、**内側**、**方向**（外向きの法線）、**最近点**（表面上の最も近い点）。**影響度** は内側で 1、外では半径で 0 まで下がります。**オフセット**、Draw Matrix、Owner Matrix で表面はエフェクトと一緒に動きます。

CPU でも GPU でも、生成・更新ステージで **Field に衝突**（Collide Field）を SDF Field に対して使えます。出力は **位置**・**速度**・**Hit** で、下の Scene Depth と同じですが、画面外を含む表面全体に当たります。

<span id="collide-with-the-scene-scene-depth"></span>

## シーンに当てる（Scene Depth）

**Scene Depth**（World Field グラフ）は、カメラに映っているものの深度から作る Field です。GPU パーティクルを、画面に映っている床や壁、キャラクターに当てられます。**Field 名** を付けます。**Thickness** は、表面の裏側のどこまでを内側とみなすかです。それより奥は、物の中ではなく物の後ろにあるものとして扱います。**Collide** は、1 ステップ前に面の手前にいたパーティクルにも当たるので、フレームが長くかかっても、速いパーティクルが床を抜けません。

生成・更新ステージで次のように使います。

- **Field に衝突**（CPU と GPU の両方で可。CPU では **シーンの深度に衝突** もあります）は、シーンに当たったパーティクルを表面に押し戻して跳ね返らせます。名前で Scene Depth フィールドを選び、動いたあとの位置・速度・設定（半径または **サイズから半径**、Bounce、Friction）をつないで、**位置**・**速度**・**Hit**（触れたとき `1`）を受け取ります。[サイズから半径を決める](cpu-particles.md#radius-from-the-size)を参照してください。
- Scene Depth の Field を **World Field** で読むと、**Distance**（視線方向の、表面からの高さ）、**Inside**、**Direction**（表面の法線）、**一番近い点**（表面の点）が得られます。

制限:

- 当たるのは画面に映っているものだけです。画面の外や、カメラに近い別の物の後ろにあるパーティクルは当たりません。
- 使う深度は 1 フレーム前のものです。各ステップは、前のフレームのベースパスの後に取り込んだ深度を読みます。
- **World Field** で Scene Depth を読めるのは GPU パーティクルだけです（衝突は CPU でも GPU でも **Field に衝突**／**シーンの深度に衝突** で行えます）。

メインカメラの深度は各エンジンが自動で取り込みます。別カメラやレンダーパスの詳細は [SDK・ランタイムの詳細](engine-integration.md) を参照してください。

<span id="fields-from-the-game"></span>

## ゲーム側からの Field

ゲームは **Libera Field Source**（球・カプセル・箱を **Tags** 付きで登録し、**Collect External Shapes** で集める）と **Libera Field Receiver**（一致する **Tags** の Field を読み、必要に応じて剛体を **Force Scale** で押す。読むだけなら 0 にする）の 2 つのコンポーネント／ノードで World Field とやり取りします。**エンジンの物理も押す** をオンにした Field は、Receiver なしで範囲内の剛体を押します。コンポーネントのクラス名やクエリ API などの詳細は [SDK・ランタイムの詳細](engine-integration.md) を参照してください。

### Actor Field：キャラクターがエフェクトを押す {#actor-field-characters-that-push-effects}

キャラクターに Field Source を付けると *Actor Field* になります。エフェクトは Field と同じようにキャラクターに反応します。

- **Bones**：ボーンを並べます（Unreal：付けたコンポーネントのボーンかソケット。Unity：Transform。Godot：Skeleton3D のボーン。既定は一番近い親の Skeleton3D）。毎フレーム、ボーンごとに 1 つの形を置きます（両手に 1 つずつなど）。ボーンがなければ自分の位置に置きます。
- **Strength** は、読む側の Collect External Shapes の Strength に掛かります。ゲームから手の力を強めたり弱めたりできます（0 でも Distance、Velocity、Channels は読めます）。
- **Channels** はゲームが設定する 4 つの数です。エフェクトは一番近い形の値を World Field の **Channels** 出力で読みます。
- **Ignored effects**：このソースを見ないエフェクト（プレイヤー自身のオーラなど）。ほかのエフェクトは見ます。
- **Enabled** をオフにすると（Unity はコンポーネントの有効チェック）、オンに戻すまで形を消します。
- エフェクト側では **Push** で **外へ**（形から外へ。Strength を負にすると引き寄せ）か **まわりを回る**（形の上向きの軸のまわりを渦のように回り、粒がキャラクターを取り巻く。Strength が正なら上から見て時計回り）を選びます。粒の Home への **Spring** と組み合わせると（[目標へ向かわせる](particle-goals.md#spring-back-home)）、キャラクターが離れたあと粒が元に戻ります。

CPU と GPU のパーティクルは同じ値を読みます。Local Field は外部の形を集めません。World Field グラフを使ってください。

## Field から線を作る

**World Topology** カードでは、World Field が集めたもの（たとえば Field が覚えたパーティクル）から点と線を作り、リボンレンダラーで描けます。Field が渡すのは、フレームの始まりのパーティクルです。そのため、速いパーティクルへの線は、1 フレーム前の場所で終わります。同じエフェクトの 1 つのシステムのパーティクルをつなぐときは、そのパーティクルの Topology Graph を使ってください。この線は遅れません。覚える Field から線を引く例は `AkiraField.lfxproj`、パーティクル自身から線を引く例は `FieldPlasmaBall.lfxproj` です。[Topology](particle-topology.md)を参照してください。

### 1 つのエフェクトで、たくさんの軌跡を描く {#shared-trail}

矢や火花や弾が別々のエフェクトから出ていても、1 つのエフェクトでまとめて軌跡を描けます。矢のエフェクトが先に消えても、軌跡は最後まで縮んで消えます。

飛ぶ側のエフェクト：

1. **Particle** カードを選び、**World Field に書き込む** をオンにして、タグを付けます（例：`Libera.Arrow`）。パーティクルは CPU で動かします。

描く側のエフェクト。レベルに 1 つ置いて、動かさずに使います：

1. **World Field** グラフに **Collect Libera Particles** を追加し、同じタグと **Field 名**（例：`Arrows`）を付けます。**入ったものを覚える** をオン、**忘れるまで（秒）** を 0 にし、**Radius** は矢が飛ぶ範囲の大きさにします。
2. **World Topology** グラフで、**ソース**（`Arrows`）→ **トレイル** → **Topology Output**（`Trails`）とつなぎます。軌跡の長さは、トレイルの **長さ（秒）** で決まります。
3. Effect Graph に、Rate と Burst が 0 の **Particle** カードを置きます（Field は CPU パーティクルと一緒に動くためです）。`Trails` を描く **Direct Ribbon Renderer** を入れた Direct Draw も置きます。
4. Effect Graph の何もない所をクリックし、**アイドル時に自動終了** をオフにします。

軌跡は、それぞれのパーティクルの色になります（0〜1 の範囲）。幅はリボンの設定で決まり、パーティクルの大きさは使いません。GPU で動くパーティクルも集められますが、数フレーム遅れ、色は白になります。だれも集めないエフェクトの負荷は増えません。

## サンプル

- `FieldFluidCarry.lfxproj`：Fluid 3D の煙が `Libera.Smoke` として World Field に書き込みます。**Wind**（Collect Libera Fluids、自分も含む）がその流れを読み、CPU の砂ぼこりは Wind を力として受けるので、煙と一緒に昇って渦を巻きます。エンジンで再生してください。
- `FieldExplosion.lfxproj`：**Gather** が 0.6 秒だけ火の粉を中心へ引き寄せます（時間は**一瞬**）。続いて **Blast**（Delay 0.6、Growth 12、Shell 1.5、時間は**弱まる**）が広がる殻になって火の粉を外へ飛ばし、通るときにゲームの剛体も押し、押す力を 1.5 秒空気に残します。火の粉は **Air** で `Libera.Wind` の Field をすべて読むので、爆発の後も流れ続けます。
- `FieldActorSwarm.lfxproj`：3 つの群れが `Libera.Player` タグの **Libera Field Source** に反応します。**Scatter**（外へ）は逃げ、**Gather**（外へ、Strength が負）は寄り、**Circle**（まわりを回る）はプレイヤーを取り巻きます。Home への Spring で、プレイヤーが離れると群れは元に戻ります。ソースの Channels の x で明るくなります。プレビューにはプレイヤーがいません。
- `CpuDriftHome.lfxproj`：群れはカールノイズで漂い続け、各粒の Home も同じ流れで動きます。2 秒で Blast が散らしても、群れは生まれた場所ではなく流れに戻ります（[Home を流れと一緒に動かす](particle-goals.md#moving-home)）。
- `FieldPlasmaBall.lfxproj`：ガラス玉の表面を火花が走り、火花の Topology Graph が中心から各火花へ放電の線を引きます（**Radial**）。**補間**が線の途中に点を足し、リボンの Render Graph がその点を **Curl Noise** で動かします。ノイズは両端で 0 なので、線は揺れても火花の所で終わります。プレイヤーの手に `Libera.Hand` タグの **Libera Field Source** を付けると、押す強さを負にした **Collect External Shapes** が火花と線を手へ引き寄せます。プレビューには手がありません。
- `FieldParticleVortex.lfxproj`：**Spin** が青い **Swarm** を +Y のまわりに回します。**Stream** は Swarm の速度の Particle Field で、オレンジの **Dust** は Stream だけを読むので、近くの火の粉といっしょに回り、火の粉が通らないところでは止まったままです。どちらも速いほど長く描くので、回っている粒は線に、止まっている粒は点に見えます。
- `FieldParentExplosion.lfxproj`：ルートの **Blast** の火の粉から作る Local の Particle Field **Wake** を、Spawnable Group の **Debris** が読みます。親の爆発の火の粉が通ったところだけ、この土ぼこりの輪が外へ押し流されます。
- `FieldNoiseSphere.lfxproj`：**Swirl** = (**Noise** × **Bounds**) + **Bounds**。半径 3.5 m の Primitive の球の中だけでカールノイズが渦を巻き、外へ出た粒は引き戻されます。
- `FieldVortexPuff.lfxproj`：**Jet** × **Nozzle**（0.4 秒だけの球）が Fluid の Simulation Field **Air** を押し、煙が渦の輪になって +X へ進みます。
- `FieldSmokeSwirl.lfxproj`：**Flow** = **Pull** + **Swirl** + **Curl** + **Push**。トゥーンの煙が穴へ渦を巻き、2.5 秒に、真ん中から広がる輪の Push が吹き払います（[作り方](#smoke-swirl)）。
- `CpuPointSetTopology.lfxproj`：Topology **Web** から作る Derived Field **Pull** が、ちりを球の線に集めます。Field **Seeds** は輪の点を覚えます（[Point Set](point-sets.md)）。
- `GpuRibbonDust.lfxproj`：リボンの束が 70,000 個の GPU の塵の中を飛びます。リボンの Trail から作る Derived Field **Near** が、粒ごとに「リボンの近さ」を教えます。**Influence** が粒の属性 *Heat* を上げて金色に光らせ、Heat はゆっくり冷めます。**Carry**（Line Velocity Field × Near）は塵をリボンと一緒に運びます。リボンが速いところほど、遠くまで運びます。Trail の点の数と、補間の **1 つなぎの分割数** を減らすと、Field が軽くなります。

  ![光るリボンが青い塵の中を飛び、近くの塵が金色に光る](../images/ribbon-dust.png)

- `GpuRibbonSleeve.lfxproj`：同じリボンと塵の、別の見せ方です。リボンは細く、そのまわりを光る塵が「そで」のように包みます。先頭の粒には 2 つめの Trail `Fresh` があります。長さは 0.5 秒ぶんで、描きません。Field の **Sleeve** と **Carry** はこちらだけを読むので、塵が光って動くのはリボンの先のほうだけです。引かれる強さは粒ごとに違うので、そでは後ろへほどけていきます。

  ![GpuRibbonSleeve の 4 つの場面。細く光るリボンが青い塵の中を飛び、光る塵のそでに包まれている](../images/ribbon-sleeve.jpg)

- `FluidSmoke.lfxproj`：**Breeze** が +X 方向に風を吹かせます。煙は **Air**（カードの **Pushed by**）で `Libera.Wind` の Field をすべて読むので、右へなびきます。他のエフェクトが残した風（**Linger**）でも流れます。

エディターのパッケージの `Assets/Samples` から **ファイル → 開く** で開き、World Field カードを開いてください。
