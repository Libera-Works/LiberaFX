---
layout: bilingual
title: World Field
lang: ja
translation_url: /fields/
---

# World Field

> **対象：** エフェクトアーティスト・デザイナー向け — タグ付きの速度場・密度場・ノイズ場・カーブ場でエフェクト同士を連動させます。

**World Field** を使うと、エフェクトがほかのエフェクトやゲーム世界に反応できます。流れの近くで光る火花、エネルギーの粒が届くと光る水晶、煙や葉を吹き流す風、プラズマを押しのける手などです。エフェクト同士は配線ではなく **タグ** で見つけ合います。

フルイドの速度のように、エフェクトが自分で作って自分だけで読むフィールドは [Local Field](local-field.md) です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## しくみ

![World Field の仕組み：タグ付きエフェクト・Primitive Field・ゲーム物理が World Field グラフに集まり、名前で読み出される](../images/diagrams/world-fields-flow.png)

1. ほかのエフェクトに見つけてほしいものに **タグ** を付けます。パーティクル（またはエフェクト）を選び、**タグ** ボタンで `Libera.Trail` などを付けます。タグは `Ki.Goku` のように、親と子の名前をドットでつなぎます。パーティクル（CPU パーティクル・GPU パーティクル・Fluid 3D・Direct Draw）が集められるのは、その **World Field に書き込む** がオンのときだけです。既定はオフなので、エフェクトにタグを付けても、中のパーティクルが全部書き込まれることはありません。
2. ファイルの上部にある **World Field** カードで **グラフを編集** を選びます。タグの付いたものを集めるノードを置き、**Field name** を付けます。
3. Effect Graph のパーティクルの生成・更新ステージで、**World Field** ノードを使って名前で読みます。

どのエフェクトも、フレーム開始時の世界を読みます。そのため、エフェクトの更新順で結果は変わりません。

## 集める・公開する

| ノード（World Field グラフ） | すること |
|---|---|
| **Collect Libera Particles** | タグが合うすべてのエフェクトのパーティクルを毎フレーム集めます。**Radius** は影響が届く距離です。**Shape** を 1 にすると、システムごとのパーティクルをトレイルのようにリボンでつなぎます。**入ったものを覚える** をオンにすると、**中心（Offset）** から Radius 以内に入ったパーティクルを、いつ・何番目に入ったかとともに記録します。外に出て **忘れるまで** の秒数が過ぎたものは忘れます。 |
| **Primitive Field** | 近くのものを押す形（球・箱・カプセル）の Field を、選んだタグ付きで世界に置きます。[Field を公開する](#publish-a-field)を参照してください。 |
| **Collect Libera Fields** | ほかのエフェクトが公開した、タグが合う Field を集めます。**合成**で複数の Field の混ぜ方を選びます。**足す**は力を足し合わせ（Influence は最も強いもの）、**最も強いもの**・**最も弱いもの**はそれだけを使います。どのエフェクトが先に公開しても結果は同じです。 |
| **Collect External Shapes** | ゲーム側が **Libera Field Source** で登録した形（球、カプセル、箱。タグと速度つき）を集めます。[ゲーム側からの Field](#fields-from-the-game)を参照してください。 |
| **Collect Libera Fluids** | タグが合うすべてのエフェクトの Fluid 2D・Fluid 3D のシミュレーションを集めます。流れでほかのシステムのパーティクルを運べます。[流体を Field として読む](#fluids-as-fields)を参照してください。 |

**Match** では、タグのどれかが合えばよいか、すべて合う必要があるか、どれも合わないものを集めるかを選びます。**Exclude this effect**（自分を除く）は最初からオンです。プレビューのようにエフェクトを単体で再生すると自分しか見えないので、自分のパーティクルで試すときはオフにします。

<span id="publish-a-field"></span>

## Field を公開する

**Primitive Field** は、それを読むものを押します。Force を Velocity に足すパーティクル、ほかのエフェクト、そして（オンにすれば）ゲームの剛体です。

| 設定 | すること |
|---|---|
| **形** | **点**（半径の球）、**半分の大きさ**で決まる**箱**、**カプセル**（エフェクトの Y に沿った線分。半分の長さ = 半分の大きさの Y）です。箱とカプセルはエフェクトと一緒に回ります。 |
| **半径**・**強さ** | 押す強さは芯（点、または箱の内側）で**強さ**、芯の外へ**半径**離れると 0 になります。強さを負にすると逆向きに押します。 |
| **押し方** | **引き寄せ**は中心へ引き、**風**は **Direction** の向きに吹き、**渦**は Direction を軸に渦を巻きます。 |
| **時間** | **ずっと**、**一瞬**は **Duration** 秒だけ、**弱まる**は Duration 秒かけて強さから 0 へ弱まります。時間はエフェクトの開始から数えます。公開するだけのエフェクトは、Field が続いている間は終わりません。 |
| **エンジンの物理も押す** | 範囲内の剛体も押します。一瞬のものは 1 回の押し（速度の変化）、それ以外は毎フレームの加速度です。 |
| **Linger** | 通り過ぎた後も押す力が空気に残る秒数（0 でオフ）。下を参照してください。 |
| **Offset** | 芯をエフェクトの原点から動かします。 |
| **Shell** | メートル。届く範囲のいちばん外側の、この厚さの帯だけを押します。帯の真ん中がいちばん強く、衝撃波のようになります（0 で範囲全体）。 |
| **Growth** | 半径が 1 秒に広がるメートル数です（負なら縮み、0 になると Field は消えます）。 |
| **Delay** | Field が始まるまでの秒数です。時間・Growth・Duration はそこから数えます。 |

例: 爆発は、強さを負にした点で、時間は**一瞬**、エンジンの物理をオンにします。突風は、押し方が**風**、時間が**弱まる**の箱です。

**収縮してから爆発**（サンプル **FieldImplodeExplode**）: 1 つ目の点は時間**一瞬**で 0.6 秒引き寄せます。2 つ目の点は強さを負にして、**Delay** 0.6、**Growth** 12、**Shell** 1.5、時間**弱まる**にすると、その後に衝撃波が外へ広がります。

今の選択では効かない設定は灰色になります。半分の大きさは形が箱かカプセルのとき、Direction は押し方が「引き寄せ」以外のとき、Duration は時間が「ずっと」以外のときだけ使えます。

**残る風。** **Linger** を使うと、Field が吹いている間、押す力が世界で共有する風のグリッドにもたまります。Field が移動したり終わったりした後も、力は各セルに残り、Linger 秒かけて弱まりながら隣のセルへ広がります。Collect Libera Fields は、タグが合う残った力を **Force** に足します（CPU と GPU のどちらのパーティクルでも）。Libera Field Receiver もこの力を受けます。セルは 1 m なので、通り過ぎた車の後に残る風のような、大きくてゆるやかな動きに向いています。32,768 セルより広い Field は残りません。読む側が見られるのは、各軸 64 セル（64 m）までです。

<span id="fluids-as-fields"></span>

## 流体を Field として読む

Fluid 2D・Fluid 3D は、**World Field に書き込む** をオンにすると World Field に加わります。タグは流体ノードの **Tags** ボタンで選びます。タグが合う **Collect Libera Fluids** の Field は、その流体の流れを読みます。

| 出力 | Collect Libera Fluids のとき |
|---|---|
| **Velocity** | その場所の流体の速度（m/s、エフェクトの軸）。 |
| **Force** | Velocity × **強さ**。パーティクルの Velocity に足すと、流体に運ばれます。 |
| **Influence** | その場所の流体の密度（最大 1）。 |
| **Inside**・**Count** | 流体の箱の内側で 1。その点を含む流体の数。 |

重なった流体は速度を足し合わせます。**流体の上限**（1〜8、既定 4）は 1 つの Field が読む流体の数です。Fluid 2D は、平面のまわりに粗いセル 1 つ分の厚みを持ちます。

エンジンは集められた流体を GPU 上で粗いグリッド（各軸 64 セル、合計 32,768 セルまで）に縮め、待たずに読み戻します。そのため Field は流体より 2〜3 フレーム遅れます。64³ の煙は 32³ のグリッドになり、1 フレームあたり約 512 KB です。どの Field も集めていない流体は、縮めも読み戻しもしません。同じエフェクトの流体を読むときは **自分を除く**（既定でオン）をオフにします。エディターのプレビューは流体を World Field に渡さないので、そこでは Field が空になります。エンジンで再生してください。サンプルは **FieldFluidCarry** です。

## Field の種類: 合成・式・線・動く空気

集める・公開するだけでなく、World Field グラフの中で Field そのものを作れます。タグを持たず、そのエフェクトだけが同じ **World Field** の出力で読みます。

| ノード | はたらき |
|---|---|
| **Composite Field** | **A** と **B** につないだ 2 つの Field を合成します（Field ノードの出力をワイヤでつなぎます）。**Add** は力を足し、**Multiply** は A に B の影響度を掛けるマスク、**Blend** は **混ぜ具合**、または **重み** につないだ Field の影響度で A から B へ混ぜ、**Max** / **Min** は影響度が強い方 / 弱い方を選びます。もっと多くを合成するときは、Composite を次の Composite の A につなぎます（最大 8 段）。 |
| **Procedural Field** | 位置の式で作る、端の無い Field です。**Noise**: カール ノイズ（たまらずに渦を巻く流れ）で、**周波数**、**オクターブ**、**流れる速さ**、**シード** を持ち、影響度は 0〜1 のノイズです。**Gradient**: **Offset** で 0、Offset + **終点** で 1 になり、終点の向きに押します。**Radial**: Offset から外へ押し、**半径** で 0 になるまで **弱まり方** の累乗で弱まります。 |
| **Derived Field** | エフェクトがすでに持っている線から作る Field です。CPU パーティクル システムの粒を生まれた順につないだ線（**Ribbon**）、トポロジーの線（**Topology**）、または曲線の Point Set（**Curve**：Procedural Spline か Engine Spline）。**半径** の中で、いちばん近い線までの Distance、Direction、Along、Tangent と、そこへ引き寄せる **Force**（Direction × 強さ × 影響度）を返します。曲線では **流れ** が線に沿って押し（Tangent × 流れ）、**渦** が線のまわりを回します（(Tangent × Direction) × 渦）。 |
| **Simulation Field** | 自分で動く空気です。**Offset** のまわりの箱（**半分の大きさ**）を **セルの大きさ** で分けた格子を、**Source** につないだ Field が毎フレーム押します。空気は自分の流れに乗って運ばれ、**拡散** で広がり、**減衰** の秒数で弱まります。**Fluid** は空気がたまらないようにするので、押した空気が渦や渦の輪になります。読む側は **Velocity** と、**Force** = Velocity × 強さ を受け取ります。1 軸 64 セル、全部で 32,768 セルまで。 |

**Primitive Field** もエフェクトの Field として読めます。出力を Composite につなぐか、World Field ノードで読みます（タグ不要）。

よく使う形:

- **球の中だけの乱流**: Noise × Primitive の球（Multiply）に、同じ球を足して（Add）外へ出たものを戻す。サンプル **FieldNoiseSphere**。
- **空気のひと吹き**: Gradient の押し × 一瞬だけの Primitive の球（時間: 一瞬）を、Fluid の Simulation Field の Source にする。サンプル **FieldVortexPuff**。
- **線にまとわりつく粒**: トポロジーから作る Derived Field。サンプル **FieldWebLines**。
- **道すじに沿った風のトンネル**: 曲線から作る Derived Field と、流れ・渦。[曲線を使う](point-sets.md#use-a-curve)を参照してください。

Simulation Field の計算は CPU で行い、GPU パーティクルも同じ格子を読みます。ほかの種類は GPU でも同じ式で計算します。

**Simulation Field の焼き込み。** ノードを選び、ノードプロパティの **焼き込み** を押します。エディタはエフェクトを 0 秒から 1/60 秒刻みで **焼き込み秒数** だけ実行し、1 秒に **焼き込みフレームレート** 回（1〜60、60 の約数）格子を記録してノードに保存し、**焼き込みを再生** をオンにします。オンの間、Field はシミュレーションせずに記録を再生します（フレーム間は補間し、最後のフレームのあとはそれを保ちます。**焼き込みをループ** なら最初に戻ります）。シミュレーションのコストがかからず、どのエンジンでも同じ結果になります。焼き込み中は、エフェクトの何かがこの Field を読んでいる必要があります。焼き込み後にグラフや焼き込み設定が変わると、ノードプロパティに「古い」と表示されるので焼き直してください。**焼き込みを消去** はデータを消してライブに戻します。「焼き込みを再生」をオフにすると、データは残したままライブで動きます。コマンドラインでは `LiberaFxConverter bake <project> <out.lfxbake> --field <name>`、アシスタントでは `libera_field_bake` で同じことができます。[bake.md](https://github.com/Libera-Works/LiberaFX/blob/main/docs/design/bake.md) も参照してください。設計メモは [field-kinds.md](https://github.com/Libera-Works/LiberaFX/blob/main/docs/design/field-kinds.md) にあります。

## パーティクルでフィールドを読む

CPU Particle の生成・更新ステージに **World Field** を置き、フィールドを選びます。出力は次のとおりです。

| 出力 | 意味 |
|---|---|
| **Influence** | 一番近い元の上で 1、Radius で 0。色や大きさに掛けると光るように見せられます。 |
| **Inside** | Radius 以内なら 1、それ以外は 0。 |
| **Distance**・**Direction**・**Nearest Point** | 一番近い元の場所。 |
| **Count** | Radius 以内にある元の数。 |
| **Force** | 集めた Field（と残る風）の押す力を合わせたもの。Velocity に足すとパーティクルが押されます。 |
| **Velocity** | Collect External Shapes で、一番近い形の速度。手の動きでパーティクルを引きずるときなどに使います。Simulation Field では、その場所の空気の速度。Collect Libera Fluids では、その場所の流体の速度。 |
| **Along**・**Tangent** | リボン形のフィールドで、リボンに沿った 0〜1 の位置とその向き。 |
| **Captured**・**Time Since Captured**・**Capture Order** | 覚えるフィールドで、一番近いパーティクルが捕まったか、何秒前か、何番目か（0 が最初）。 |

**World Field (Scalar)** と **World Field (Vector3)** は、出力を 1 つだけ値として読みます。GPU パーティクルはカーネルの中で同じ出力を読めます。Fluid 2D と Fluid 3D では World の力として使えます。[GPU パーティクル](gpu-particles.md)・[Fluid 2D](fluid-2d.md#push-the-fluid-with-world-fields-wind)・[Fluid 3D](fluid-3d.md) を参照してください。

<span id="collide-with-the-scene-scene-depth"></span>

## 表面を使う：SDF Field

**SDF Field** は表面までの符号付き距離です。パーティクルを表面に吸着させる、表面に沿って流す、跳ね返す、内側かどうかを調べる、といったことに使えます。World Field グラフに追加し、**Field 名** を付けます。

- **ソース — 形状：** **SDF Shape** ノードを **Previous** でつなぎ、最後の 1 つを **Shapes** につなぎます。形状は **球**（サイズ X = 半径）、**箱**（サイズ = 半分の大きさ）、**カプセル**（X = 半径、Y = Y 方向の半分の長さ）、**トーラス**（X = 輪の半径、Y = 管の半径）、**平面**（+Y を向く XZ 平面）で、**中心** と **回転**（度）を持ちます。最初の形状が表面の始まりで、続く形状は **演算**（和・差・積と、**スムーズ** メートルでなめらかにつなぐスムーズ版）で合わさります。
- **ソース — 焼き込み：** ノードプロパティの **焼き込み** を押します。形状、または **焼き込むメッシュファイル**（保存済みプロジェクトからの相対パスの OBJ）を、最長辺に **焼き込み解像度** 個（最大 64）のセルの距離の格子に焼き込み、ソースを「焼き込み」にします。格子は形状に半径を足した範囲を覆い、その外でも距離は正しく伸びます。形状・メッシュ・設定が焼き込み後に変わると状態欄に表示されます。コマンドラインでは `LiberaFxConverter bake <project> <out.lfxbake> --sdf <Field 名>` で同じことができます。
- **力のモード：** **反発** は半径の内で表面から外へ押します。**吸着** は表面へ引き、表面の外 **浮かせる距離** の位置で止めます。**流れ** は表面に沿って動かします（**流れの向き** を表面に沿わせたもの）。**なし** は押さず、問い合わせだけに答えます。

読む側はどこでも次の値を得られます：**距離**（内側は負）、**内側**、**方向**（外向きの法線）、**最近点**（表面上の最も近い点）。**影響度** は内側で 1、外では半径で 0 まで下がります。**オフセット**、Draw Matrix、Owner Matrix で表面はエフェクトと一緒に動きます。

GPU Particle のカーネルでは、**Collide** も SDF Field に使えます：`collide("Surface:position", p, v, float3(半径, 反発, 摩擦))`。出力は **position**・**velocity**・**hit** で、下の Scene Depth と同じですが、画面外を含む表面全体に当たります。

## シーンに当てる（Scene Depth）

**Scene Depth**（World Field グラフ）は、カメラに映っているものの深度から作るフィールドです。GPU パーティクルを、画面に映っている床や壁、キャラクターに当てられます。**Field name** を付けます。**Thickness** は、表面の裏側のどこまでを内側とみなすかです。それより奥は、物の中ではなく物の後ろにあるものとして扱います。

GPU Particle のカーネルで次のように使います。

- **Collide** は、シーンに当たったパーティクルを表面に押し戻して跳ね返らせます。入力は位置、速度、設定（半径、反発、摩擦）です。出力 **position**、**velocity**、**hit**（触れたとき 1）から選び、2 つの Collide で位置と速度を書き戻します。テキスト表示では `collide("Scene:velocity", p, v, float3(0.05, 0.5, 0.1))` です。
- Scene Depth のフィールドを **World Field** で読むと、**Distance**（視線方向の、表面からの高さ）、**Inside**、**Direction**（表面の法線）、**Nearest Point**（表面の点）が得られます。

制限:

- 当たるのは画面に映っているものだけです。画面の外や、カメラに近い別の物の後ろにあるパーティクルは当たりません。
- 使う深度は 1 フレーム前のものです。各ステップは、前のフレームのベースパスの後に取り込んだ深度を読みます。
- Scene Depth を読めるのは GPU パーティクルだけです。

深度は各エンジンが取り込みます。

| エンジン | 深度 |
|---|---|
| Unreal Engine | ベースパスの後（ディファード描画）。 |
| Unity | メインカメラの深度テクスチャを、カメラの描画後に取り込みます（ビルトインのレンダーパイプライン）。別のカメラを使うときは `LiberaFxSceneDepth.Capture(camera)` を呼びます。URP では Depth Texture をオンにします。 |
| Godot | 現在のカメラの Compositor に `LiberaSceneDepthEffect` を足します（Forward+ と Mobile）。 |

<span id="fields-from-the-game"></span>

## ゲーム側からの Field

ゲームは、2 つのコンポーネント（Unreal、Unity）またはノード（Godot）で World Field とやり取りします。

| | Unreal Engine | Unity | Godot |
|---|---|---|---|
| 形を世界に置く | **Libera Field Source** コンポーネント | **Libera Field Source**（`LiberaFxFieldSource`） | `LiberaFieldSource` ノード |
| 公開された Field を読む | **Libera Field Receiver** コンポーネント | **Libera Field Receiver**（`LiberaFxFieldReceiver`） | `LiberaFieldReceiver` ノード |

- **Field Source** は、球・カプセル・箱を **Tags** 付きで毎フレーム登録し、トランスフォームについていきます。速度は Libera が求めます。エフェクトは **Collect External Shapes** で集めます。Distance は最も近い表面までの符号つき距離（内側は負）、Inside は内側で 1、Direction は表面の法線、Nearest Point は表面の点、Velocity は形の速度です。Force は **Push strength** で外へ押し、**Reach outside the surface** 離れると 0 になります。例: `Libera.Hand.Left` タグの手がプラズマの粒子を押しのけます。
- **Field Receiver** は、**Tags** が合う公開された Field を（**Match** と **Combine** に従って）自分の位置で読みます。読むのは最後の Libera のフレームが公開したものです。剛体があれば（Unreal: 物理シミュレーション中のオーナーのルート、Unity: `Rigidbody`、Godot: 親の `RigidBody3D`）、Force × **Force Scale** で押します。読むだけなら Force Scale を 0 にします。**Last Sample** に最後に読んだ値が入り、**Query At** で任意の位置を読めます（Influence、Inside、Distance、Count、Direction、Nearest、Force）。
- **Also push engine physics** をオンにした Field は、範囲内のすべての剛体を押します。Receiver は要りません。

## フィールドから線を作る

**World Topology** カードでは、World Field が集めたもの（たとえばフィールドが覚えたパーティクル）から点と線を作り、Ribbon Draw で描けます。[Topology・リボン](particle-topology.md)を参照してください。

## サンプル

- `CpuRibbonGlow.lfxproj`：`Libera.Trail` タグの付いた青い流れをリボンとして集め、火花はその近くにいる間だけ光ります。
- `FieldFluidCarry.lfxproj`：Fluid 3D の煙が `Libera.Smoke` として World Field に書き込みます。**Wind**（Collect Libera Fluids、自分も含む）がその流れを読み、CPU の砂ぼこりは Wind を力として受けるので、煙と一緒に昇って渦を巻きます。エンジンで再生してください。
- `FieldExplosion.lfxproj`：**Blast** が 0.15 秒だけ外へ押し（時間は**一瞬**）、ゲームの剛体を 1 回押し、押す力を 1.5 秒空気に残します。砂ぼこりは **Air** で `Libera.Wind` の Field をすべて読むので、爆発の後も流れ続けます。
- `FieldImplodeExplode.lfxproj`：**Gather** が半径 4 m の球の上の砂ぼこりを 0.6 秒引き寄せ、続いて **Shock**（Delay 0.6、Growth 12、Shell 1.5）が広がる衝撃波で外へ飛ばします。
- `FieldPlasmaBall.lfxproj`：ガラス玉の表面を火花が走り、World Topology グラフが中心から各火花へ放電の線を引きます。プレイヤーの手に `Libera.Hand` タグの **Libera Field Source** を付けると、押す強さを負にした **Collect External Shapes** が火花と線を手へ引き寄せます。プレビューには手がありません。
- `FieldNoiseSphere.lfxproj`：**Swirl** = (**Noise** × **Bounds**) + **Bounds**。半径 3.5 m の Primitive の球の中だけでカール ノイズが渦を巻き、外へ出た粒は引き戻されます。
- `FieldSdfCrawl.lfxproj`：**Surface** = **Stick** + **Crawl**。1 つの SDF Shape のトーラスに 2 つの SDF Field を作り、吸着で砂ぼこりを輪のすぐ外に保ち、流れで表面をはわせます。
- `FieldVortexPuff.lfxproj`：**Jet** × **Nozzle**（0.4 秒だけの球）が Fluid の Simulation Field **Air** を押し、煙が渦の輪になって +X へ進みます。
- `FieldWebLines.lfxproj`：CpuPointSetTopology のトポロジー **Web** から作る Derived Field **Pull** が、砂ぼこりをクモの巣の線に集めます。
- `FluidWind.lfxproj`：**Breeze** が +X 方向に風を吹かせます。煙は **Air** で `Libera.Wind` の Field をすべて World の力として読むので、右へなびきます。他のエフェクトが残した風（**Linger**）でも流れます。

エディターのパッケージの `Assets/Samples` から **ファイル → 開く** で開き、World Field カードを開いてください。
