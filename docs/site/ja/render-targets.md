---
title: Render Target
---

[ホーム](index.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [Direct Draw](direct-draw.md) · [Procedural Resources](procedural-resources.md)

# Render Target

> **対象：** エフェクトアーティスト・デザイナー向け — 陽炎や衝撃波の歪みのように、ポストプロセスが読む画面バッファへパーティクルを描きます。

エフェクトのうしろの景色をゆがませます。炎の上でゆらめく空気や、爆発のあとに画面を走る輪などです。粒そのものは見えず、背景のずれ方だけが見えます。

レンダラーの上にある **Target** で選びます。ふだんの **フレームバッファー** の下では、画面に描きます。**Distortion** の下では、景色をずらします。マテリアルの赤が左右、緑が上下のずれです。レンダラーの動き・形・Material ピンは、どちらでも同じです。

景色がずれるのは、シーンに [Post Process Controller](engine-integration.md#post-process-controller) があるときだけです。

**Distortion** は、プロジェクトにはじめからある **スロット** です。スロットは、画面全体に掛ける効果のために、マテリアルの 4 つの数値（R・G・B・A）をためておく場所です。[自分のスロット](#render-target-slots-project-settings) も作れます。

## Flow の Target カード

**Particle** カード（CPU・GPU）と **Direct Draw** の Flow では、レンダラーが Target カードの下に並びます。
新しいパーティクルは **ターゲット: フレームバッファー** で始まります。サンプル `DistortionShockwave` の
*Shock wave* パーティクルには **ターゲット: レンダーテクスチャー「Distortion」** だけがあるので、
スプライトは画面ではなくスロットに描かれます。

[![Shock wave の Particle の Flow：Emission・生成・更新・Connect の後に、ターゲット: レンダーテクスチャー「Distortion」と Sprite Renderer、+ Renderer を追加、+ ターゲットを追加](../images/editor/render-targets-flow-ja.png)](../images/editor/render-targets-flow-ja.png)

- Target カードごとに **+ Renderer を追加** があります。そのターゲットに置けるレンダラーだけが
  出てきます。Sprite・Model・Metaball・Ribbon のカードは、どのターゲットにも置けます。
- 一番下の **+ ターゲットを追加** でターゲットを追加します。**フレームバッファー** か
  Render Texture のスロットを選び、続けて最初のレンダラーを選びます。1 つのパーティクル（または Direct Draw）に
  置けるのは、フレームバッファーが 1 つ、スロットごとに 1 つまでなので、メニューにはまだないターゲットだけが並びます。
- **ターゲットを削除** で、ターゲットをそのレンダラーごと削除します。フレームバッファーも削除できるので、
  Distortion ターゲットだけを持つ衝撃波のパーティクルも作れます。最後のレンダラーを削除しても、ターゲットは消えます。
- ターゲットのない（レンダラーのない）パーティクルや Direct Draw は、何も描きません。
  これはエラーではありません。Field に書き込むためだけのパーティクルなどに使えます。
- カードにはスロットのブレンドと各チャンネルのラベルが表示されるので、
  R・G・B・A がそこで何を意味するかがわかります。
- Render Texture ターゲットの下のレンダラーは、スロットのブレンドを上書きできます。インスペクター（詳細）の
  **スロットのブレンド** は、既定では **スロットの設定** で、Add・Max・Alpha・Multiply も選べます。
  フレームバッファーの下では無効になり、レンダラー自身のブレンドが使われます。

## スロットを時間で薄くする {#fade-a-slot-over-time}

毎フレームクリアするスロットには、そのフレームに描いたものしか残りません。消えていく残像を残すには、
スロットの **クリア** を **InUse** にし、ビューを覆う四角形を **スロットのブレンド：Multiply** で最初に描きます。
そのマテリアルは係数 `exp(−rate × Δt)` を出します。係数は Effect Graph で Delta Time から計算し、
Material ピンから渡すので、薄くなる速さはフレームレートに左右されません。
乗算済みの色なら全チャンネルに、そうでなければアルファだけに係数を入れます。

[DistortionTrailFade サンプル](#samples)は、この手順を Distortion スロットで組んだものです。
フェード用の四角形は Direct Draw で、Render Graph でスプライトをカメラのニアプレーンのすぐ先
（Render View の Forward × ニア距離の 2 倍）に置き、ビューを覆う大きさにしています。
また、残像の強さをフレームレートに左右されないようにする方法も示しています。毎フレームスロットに描くものは、
値に `1 − 係数` を掛けて足します。

**クリア** はエフェクトではなくスロットの設定です。スロットが InUse の間は、そこに描くすべてのエフェクトの
古い中身も残ります。フェード用の四角形がないと、Add で描いたものがフレームごとに積み重なります。
薄くしたいエフェクトには専用のスロットを使うか、スロットを使う間は必ずフェード用の四角形を描いてください。

## 衝撃波の歪みを作る

1. **Add Node** を開き、**ディストーションリング (組み込み)**
   （`builtin:distortion-ring`）を追加します。開いて編集できる、普通の Procedural Material です。
2. **Particle** カードの Flow で **+ ターゲットを追加** ▸ **レンダーテクスチャー: Distortion** ▸
   **Sprite Renderer** を選びます。
3. ディストーションリングのマテリアルを、そのレンダラーの Material ピンにつなぎます。
4. マテリアルの **半径（Radius）**・**幅（Width）**・**強さ（Strength）** ピンに値をつないでリングを動かします。
   たとえばパーティクルの年齢に応じたカーブを半径につなぎます。パーティクルの色のアルファを下げると、
   ずれも弱まります。

リングは各クアッドの中心から外側へ映像を押し広げます。**半径**（クアッドの半分の大きさに対して 0.65）の位置に、
半分の幅が **幅**（0.25）のなめらかな山ができます。**強さ** は画面 UV 単位での最大のずれ量です（0.03 = 画面の 3%）。
マテリアルは、ずれ量にパーティクルの色のアルファを掛けて R と G に書き、B と A は 0 にします。

自分で作ったマテリアルでも、ずれを書けます。**R** は後ろの絵を右へ、**G** は下へ動かします。どのエンジンでも同じです。
マイナスの値なら左と上です。ブレンドが **Add** のスロットは、R と G をそのまま足し、アルファを掛けません。
薄くしたいときは、マテリアルの中で R と G に掛けてください。

**動かす場所** が **CPU** でも **GPU** でも、Direct Draw（**Direct Sprite Renderer**）でも同じ手順です。
スプライト 1 枚とリングのマテリアルを持つ Direct Draw は、Draw Matrix の位置に置く 1 つの衝撃波になります。

### 手前にあるものを歪ませない {#in-front}

スロットは、全部を描き終えてから読まれます。だから、歪みの手前にある文字や火花も一緒に曲がります。曲げたくないものには、
スロットの **B** に「手前」と書かせます。

1. **設定** ▸ **プロジェクト** ▸ **レンダーターゲット** で、Distortion スロットの **B** にラベル（たとえば `手前`）を付けて保存します。
   バッファーは、2 チャンネルではなく 4 チャンネルを持つようになります。エンジンにも[同じ一覧](#engine-support)を渡してください。
2. 手前のパーティクルは、**フレームバッファー** の下のレンダラーをそのまま残し、同じレンダラーを **レンダーテクスチャー: Distortion** の下にも足します。
3. そこに、**R・G・B・A を個別に割り当てる** をオンにした Procedural Material をつなぎます。**R** と **G** は定数の 0、**B** はもう一方の
   レンダラーが見せるもののアルファ、**A** は 0 です。

B が 1 の所では、絵はそのままです。0.5 なら半分だけ曲がります。手前のものが、となりの曲がった絵に引き込まれることもありません。
B は画面の中のすべての歪みを止めるので、どの歪みよりも手前にあるものにだけ描いてください。B にラベルがなければ何も変わらず、
バッファーも小さいままです。

歪みを隠しているシーンの不透明なものには、この設定は要りません。**深度テスト** がオンなら、その上に歪みは描かれません。
ただし、となりの曲がった絵に、細いふちが映ることはあります。

## サンプル {#samples}

`Assets/Samples` の 2 つのサンプルが、既定の Distortion スロットに描きます。**ファイル → 開く** で開くか、
AI クライアントにスタイル名を指定して `libera_create_particle_sample` を頼んでください。

| サンプル | 内容 |
| --- | --- |
| `DistortionShockwave.lfxproj` | **Particle** カードが 2 秒ごとに四角形を 1 つ出し、**レンダーテクスチャー: Distortion** の下でディストーションリングのマテリアルで描きます。Render Graph で、1.2 秒の寿命の間に四角形を 0.5 m から 6.5 m に広げ、色のアルファを 1 から 0 に下げるので、リングは広がりながら消えます。 |
| `DistortionTrailFade.lfxproj` | Direct Draw の四角形がオーナーの前で縦の円を描いて動き（Draw Matrix）、毎フレームリングをスロットに描きます。もう 1 つの Direct Draw **Fade quad** はビューを覆い、**スロットのブレンド：Multiply** でスロットの最初に描きます。その Procedural Material は、Delta Time からマテリアルのピンに渡した `exp(−1.5 × Δt)` を R・G・B・A に出します。残像のリングの強さ（Strength）ピンには `0.16 × (1 − 係数)` を渡します。 |

残像を残すには、Distortion スロットの **クリア** を **InUse** にする必要があります。サンプルはプロジェクトの
スロットを変えられないので、自分で設定してください。エディターでは **設定** ▸ **プロジェクト** ▸ **レンダーターゲット**、
エンジンではそのエンジンが読むスロット一覧（Unreal の **Project Asset**、Unity の `Resources` にある `project.lfxsettings`、
Godot の **Project Settings File** で指定した同じファイル）で、Distortion スロットに `"clearMode": "InUse"` を指定します。
既定の **EveryFrame** のままだと毎フレームクリアされるので、四角形のあとには薄いゆらぎしか残りません。
InUse の注意は[上の節](#fade-a-slot-over-time)を見てください。

## Render Texture の下でのマテリアル出力

ターゲットにかかわらず、レンダラーはマテリアルの RGBA を書きます。レンダラーのカードで強さを決めることはありません。

- **Procedural Material：** 開いて **結果** カードを選び、**R・G・B・A を個別に割り当てる (レンダーターゲット用)** を
  オンにして、各チャンネルのソースを選びます。オペレーションの X・Y・Z・W の値か、**定数** です。
  負の値も使えます。Distortion のような符号付きスロットには、そのままの値が入ります。オフのときは
  マテリアルの色を書きます（Framebuffer と同じ動き）。
  [Procedural Resources](procedural-resources.md#map-the-rgba-output) を参照してください。
- **Engine Material：** マテリアルの出力そのものです。スロットでの扱いは [エンジンごとの違い](engine-differences.md) を参照してください。
- **既定のスプライトマテリアル：** パーティクルの色（RGBA）です。

## レンダーターゲットのスロット（プロジェクト設定） {#render-target-slots-project-settings}

**設定** ▸ **プロジェクト** ▸ **レンダーターゲット** を開きます。一覧はアクティブなチームプロジェクトのもので、
スロットは最大 8 つです。**既定に戻す** で Distortion スロットに戻り、**スロットを保存** で一覧を反映します。

一覧は、プロジェクトの **プロジェクト設定ファイル**（**設定** ▸ **プロジェクト** ▸ **プロジェクトとフォルダー**）に保存されます。
ファイルのフルパスを指定する設定で、ファイル名はふつう `project.lfxsettings` です。
チームの共有フォルダーやリポジトリの中など、チームが届く場所に置いてください。エディターが必要とするのはパスだけです。
同じファイルを指定した人はみな同じスロットを見ます。エディターは、ドキュメントを開いたとき・保存したとき・アクティブにしたとき、
そしてパスを変えたときにファイルを読み直します。
設定が空のあいだは、エディターのローカル設定フォルダーにある既定のファイル 1 つを使います。
**共有のパスを指定するまで、そのスロットはほかの人には見えません。**
同じファイルに[共有名](point-sets.md#shared-points)も入ります。プロジェクトのアーカイブには、使っているファイルが入ります。

| 設定 | 意味 |
| --- | --- |
| 名前 | Target カードと + ターゲットを追加 に表示されます。英字で始め、英数字と `_` だけを使います。 |
| R・G・B・A | チャンネルごとのラベルと、**符号付き**（オン）か 0〜1 か。マテリアルを作る人への目安です。 |
| ブレンド | **加算**（Add）・**最大**（Max）・**アルファ**（Alpha）・**乗算**（Multiply）（描かれている値 × 描く値）。Add と Max は描画順に左右されませんが、Alpha と Multiply は左右されます。レンダラーごとに上書きできます（スロットのブレンド）。 |
| クリア値 RGBA | クリアするときの値（`r, g, b, a`）。 |
| クリア | **EveryFrame**（既定）：ビューごとに毎回クリアします。**InUse**：どれかのエフェクトが描いているあいだは前のフレームの内容を残し、だれも描かなくなったらクリアします。 |
| 深度テスト | シーンより奥のピクセルを捨てるので、エフェクトがワールドの中に収まります。 |

テクスチャを持つのはエフェクトではなくゲームです。ゲームがスロット名ごとにテクスチャを 1 枚登録し、
形式と大きさ（RG8、RG16F、半分の解像度など）を決めます。テクスチャのないスロットは飛ばされ、
そのビューではスロットのレンダラーは何もしません。これはエラーではありません。

プロジェクトにないスロットをレンダラーが指していると（スロットの名前を変えたり削除したりしたあとなど）、
レンダラーを直すかスロットを戻すまで、エフェクトはコンパイルできません。

## パッケージでの表現

コンパイルしたパッケージでは、レンダラーの項目ごとにターゲットが入ります。
`{"kind": "framebuffer"}` または `{"kind": "renderTexture", "slot": "Distortion"}` です。
レンダラーがスロットのブレンドを上書きしているときは、`"blend"` も入ります
（CPU パーティクルの描画、Direct Draw の項目、GPU のレンダラーバインディング）。
パッケージには、レンダラーが使うスロット名の一覧（`renderTargetSlots`）も入ります。
[SDK・ランタイムの詳細](engine-integration.md#post-process) を参照してください。

## エンジンごとの設定 {#engine-support}

エンジンごとの違いは [エンジンごとの違い](engine-differences.md) を参照してください。

どのエンジンも、エディターと同じスロット **Distortion** から始まります。自分のスロットを持つプロジェクトは、下のとおりに一覧をエンジンへ渡します。
スロットを一度も変えていないファイルには一覧がありません。そのときエンジンは Distortion を使います。一覧に間違いがあれば、エンジンのログにスロットの名前と間違った値が出ます。

### Unity でのスロット {#slots-in-unity}

エディターの `project.lfxsettings` を、グローバルと同じように `Resources` という名前のフォルダーに置いてください。
ビルドしたゲームでも、呼び出しなしでそのスロットが使われます。インポートのときに小さなバイナリの一覧を作るので、ゲームは JSON を読みません。

実行時の API は `LiberaFxRenderTargetSlots` にあります。`SetSlotDefinitions` は別の方法で渡す一覧を受け取ります。
渡せるのは、インポートした `project.lfxsettings`（AssetBundle から読んだものなど）か、エディター側の `LiberaFxRenderTargetSlotList.Convert(json)` または `LiberaFxConverter slots` が作ったバイト列です。
`ResetSlotDefinitions()` はプロジェクトの一覧に戻します。
`AutoCreateDefaultSlots`（既定でオン）はすべてのスロットをランタイムが持つテクスチャに結び付けます
（使うチャンネルが 2 つまでなら RG16F、それより多ければ RGBA16F）。`RegisterRenderTargetFormat(slot, format, scale)`
はフォーマットと解像度の倍率を選び、`RegisterRenderTarget(slot, texture)` は毎フレーム スロットをあなたの
テクスチャへコピーし、`UnregisterRenderTarget(slot)` はそのスロットへの描画を止めます。
`GetSlotTexture(camera, slot)` はカメラのスロットのテクスチャを返し、`GetUnboundSlotsInUse()` はレンダラーが
使っているのにどこにも結び付いていないスロットを並べます。

### Unreal でのスロット {#slots-in-unreal}

**プロジェクト設定** ▸ **プラグイン** ▸ **Libera Render Targets** の設定は 2 つです。

- **Project Asset：** 既定と違うスロット一覧を使うときの、プロジェクトのスロット一覧です。[グローバル](game-io.md#globals-in-the-game)の一覧も、ここから読みます。
  エディターの `project.lfxsettings` をコンテンツブラウザーにインポートし、できたアセットをここで選びます。
  変更したら、アセットを再インポートしてください。パッケージしたゲームにはプラグインがこのアセットを入れ、
  ゲームの開始時に読み込みます。ゲームは JSON を読みません。
- **Auto Create Default Slots**（既定でオン）：ワールドごとに、すべてのスロットをビューと同じ大きさの
  テクスチャに割り当てます（R と G だけを使うスロットは RG16F、それ以外は RGBA16F）。サンプルや試作向けです。
  スロットを自分で割り当てるときはオフにします。

スロットの割り当ては、ワールドサブシステム **Libera Render Target Subsystem** で行います（Blueprint または C++）。

- `RegisterRenderTargetFormat(Slot, Format, ResolutionScale)`：レンダーターゲットプールから、ビューごとに
  テクスチャを用意します（RG16F・RGBA16F・RGBA8。大きさはビューの 0.0625〜1 倍）。
- `RegisterRenderTarget(Slot, Texture)`：自分の `TextureRenderTarget2D` を使います。ビューごとにビューの大きさで
  スロットを描き、そのテクスチャへコピーするので、ゲームのマテリアルから読めます。ビューが複数あるときは、
  最後のビューの内容が残ります。
- `UnregisterRenderTarget(Slot)`：スロットを飛ばします。
- C++ では、`SetLiberaRenderTargetSlots` が別の方法で渡す一覧を受け取ります。`LiberaFxConverter slots` が作るバイト列は、
  `ReadLiberaRenderTargetSlots` で読みます。
- `IsRenderTargetBound`、`GetSlotNames`、`GetUnboundSlotsInUse`（再生中のエフェクトが描いているのに、
  何も割り当てられていないスロット）。

### Godot でのスロット {#slots-in-godot}

エディターの `project.lfxsettings` を、**プロジェクト設定** ▸ **Libera Fx** ▸ **Runtime** ▸ **Project Settings File** で指定してください。
呼び出しなしでそのスロットが使われます。書き出したゲームには、エクスポートプラグインが小さなバイナリの一覧を入れるので、ゲームは JSON を読みません。

レンダラーがスロットへ
描くプレイヤーは、それを描くカメラのコンポジターへ Libera のポストプロセスエフェクトを自動で追加するので、
サンプルでは準備はいりません。スロットの割り当ては **LiberaRenderTargets** の static メソッドで行います
（GDScript では `ClassDB.class_call_static("LiberaRenderTargets", ...)`）。

- `set_slot_definitions(block)`：プロジェクトのファイルとは別の方法で渡すスロット一覧です。`convert_slot_definitions(json)` か
  `LiberaFxConverter slots` が、`project.lfxsettings`、`RenderTargets.json`、スロットの配列のどれかから作ります。
  変換はゲームをビルドするときに、同じバージョンの LIBERA FX で行ってください。
- `reset_slot_definitions()`：プロジェクトのファイルの一覧に戻します。
- `set_auto_create_default_slots(enabled)`（既定でオン）：すべてのスロットを、ビューごとにビューと同じ大きさの
  テクスチャに割り当てます（R と G だけを使うスロットは RG16F、それ以外は RGBA16F）。
- `register_render_target_format(slot, format, resolution_scale)`：ビューごとのテクスチャを使います
  （`FORMAT_RG16F`・`FORMAT_RGBA16F`・`FORMAT_RGBA8`。大きさはビューの 0.0625〜1 倍）。
- `register_render_target(slot, rid)`：自分の RenderingDevice テクスチャ（サンプリングとカラーアタッチメントの
  用途）を使います。そのテクスチャの大きさで描き、カメラが複数あるときは最後のビューの内容が残ります。
- `unregister_render_target(slot)`：スロットを飛ばします。
- `is_render_target_bound`、`get_slot_names`、`get_unbound_slots_in_use`。

## 次のステップ

- [Procedural Resources](procedural-resources.md)：ディストーションリングのマテリアルを編集し、出力を割り当てます。
- [Render Graph](render-graph.md)：リングを描くクアッドの位置と大きさを決めます。
