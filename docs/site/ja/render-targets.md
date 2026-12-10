---
title: レンダーターゲット
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md) · [Direct Draw](direct-draw.md) · [プロシージャル素材](procedural-resources.md)

# レンダーターゲット

> **対象：** エフェクトアーティスト・デザイナー向け — 陽炎や衝撃波の歪みのように、ポストプロセスが読む画面バッファへパーティクルを描きます。

レンダラーはどれも、いずれかの **Target** に描きます。**Framebuffer** は
目に見える画面そのもので、レンダラーは標準でここに描きます。**Render Texture**
ターゲットは、プロジェクトで名前を付けた画面バッファ（**スロット**）です。
Render Texture ターゲットの下のレンダラーは、マテリアルの 4 つの数値（R・G・B・A）を
スロットへ書き込み、ポストプロセスがそのスロットを読んで画面を変えます。
標準のプロジェクトにはスロットが 1 つあります。**Distortion** です。赤と緑が画面上のずれ量で、
ディストーション合成がパーティクルの奥の映像をそのぶんだけ歪めます。

どの Target の下でも、レンダラー自体は変わりません。Render Graph・形状・
Material ピンはそのままで、描く先とブレンドだけがターゲットのスロットで決まります。

## Flow の Target カード

CPU Particle・GPU Particle・Direct Draw の Flow では、レンダラーが Target カードの下に並びます。

```
ターゲット: フレームバッファー                   （新しいパーティクルはこれで始まります）
  1. CPU Sprite Renderer
ターゲット: レンダーテクスチャー「Distortion」
  2. CPU Sprite Renderer
```

- Target カードごとに **+ 描画 (Renderer) を追加** があります。そのターゲットに置けるレンダラーだけが
  出てきます。Sprite・Model・Ribbon はどのターゲットにも置けますが、Metaball は Framebuffer だけです。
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

## スロットを時間で薄くする

毎フレームクリアするスロットには、そのフレームに描いたものしか残りません。消えていく残像を残すには、
スロットの **クリア** を **InUse** にし、ビューを覆う四角形を **スロットのブレンド：Multiply** で最初に描きます。
そのマテリアルは係数 `exp(−rate × Δt)` を出します。係数は Effect Graph で Delta Time から計算し、
Material ピンから渡すので、薄くなる速さはフレームレートに左右されません。
乗算済みの色なら全チャンネルに、そうでなければアルファだけに係数を入れます。

## 衝撃波の歪みを作る

1. **Add Node** を開き、**ディストーションリング (組み込み)**
   （`builtin:distortion-ring`）を追加します。開いて編集できる、普通の Procedural Material です。
2. CPU Particle の Flow で **+ ターゲットを追加** ▸ **レンダーテクスチャー: Distortion** ▸
   **CPU Sprite Renderer** を選びます。
3. ディストーションリングのマテリアルを、そのレンダラーの Material ピンにつなぎます。
4. マテリアルの **半径（Radius）**・**幅（Width）**・**強度（Strength）** ピンに値をつないでリングを動かします。
   たとえばパーティクルの年齢に応じたカーブを半径につなぎます。パーティクルカラーのアルファを下げると、
   ずれも弱まります。

リングは各クアッドの中心から外側へ映像を押し広げます。**半径**（クアッドの半分の大きさに対して 0.65）の位置に、
半分の幅が **幅**（0.25）のなめらかな山ができます。**強度** は画面 UV 単位での最大のずれ量です（0.03 = 画面の 3%）。
マテリアルは、ずれ量にパーティクルカラーのアルファを掛けて R と G に書き、B と A は 0 にします。

GPU Particle（**GPU Sprite Renderer**）や Direct Draw（**Direct Sprite Renderer**）でも同じ手順です。
スプライト 1 枚とリングのマテリアルを持つ Direct Draw は、Draw Matrix の位置に置く 1 つの衝撃波になります。

## Render Texture の下でのマテリアル出力

ターゲットにかかわらず、レンダラーはマテリアルの RGBA を書きます。レンダラーのカードで強さを決めることはありません。

- **Procedural Material：** 開いて **結果** カードを選び、**R・G・B・A を個別に割り当てる (レンダーターゲット用)** を
  オンにして、各チャンネルのソースを選びます。オペレーションの X・Y・Z・W の値か、**定数** です。
  負の値も使えます。Distortion のような符号付きスロットには、そのままの値が入ります。オフのときは
  マテリアルの色を書きます（Framebuffer と同じ動き）。
  [プロシージャル素材](procedural-resources.md#map-the-rgba-output) を参照してください。
- **Engine Material：** マテリアルの出力そのものです。エンジンが Engine Material を
  Render Texture ターゲットへ描けるようになるのは、後の段階です（下記）。
- **既定のスプライトマテリアル：** パーティクルの色（RGBA）です。

## レンダーターゲットのスロット（プロジェクト設定）

**設定** ▸ **レンダーターゲット** を開きます。一覧はアクティブなチームプロジェクトのもので、
スロットは最大 8 つです。**既定に戻す** で Distortion スロットに戻り、**スロットを保存** で一覧を反映します。

| 設定 | 意味 |
| --- | --- |
| 名前 | Target カードと + ターゲットを追加 に表示されます。英字で始め、英数字と `_` だけを使います。 |
| R・G・B・A | チャンネルごとのラベルと、**符号付き**（オン）か 0〜1 か。マテリアルを作る人への目安です。 |
| ブレンド | **Add**・**Max**・**Alpha**・**Multiply**（描かれている値 × 描く値）。Add と Max は描画順に左右されませんが、Alpha と Multiply は左右されます。レンダラーごとに上書きできます（スロットのブレンド）。 |
| クリア値 RGBA | クリアするときの値（`r, g, b, a`）。 |
| クリア | **EveryFrame**（既定）：ビューごとに毎回クリアします。**InUse**：どれかのエフェクトが描いているあいだは前のフレームの内容を残し、だれも描かなくなったらクリアして読み手を止めます。 |
| 深度テスト | シーンより奥のピクセルを捨てるので、エフェクトがワールドの中に収まります。 |
| 読み手 | スロットを読むポストプロセス（例：`builtin:distortion-composite`）。なしも選べます。 |

テクスチャを持つのはエフェクトではなくゲームです。ゲームがスロット名ごとにテクスチャを 1 枚登録し、
形式と大きさ（RG8、RG16F、半分の解像度など）を決めます。テクスチャのないスロットは飛ばされ、
そのビューではスロットのレンダラーも読み手も何もしません。これはエラーではありません。

プロジェクトにないスロットをレンダラーが指していると（スロットの名前を変えたり削除したりしたあとなど）、
レンダラーを直すかスロットを戻すまで、エフェクトはコンパイルできません。

## パッケージでの表現

コンパイルしたパッケージでは、レンダラーの項目ごとにターゲットが入ります。
`{"kind": "framebuffer"}` または `{"kind": "renderTexture", "slot": "Distortion"}` です。
レンダラーがスロットのブレンドを上書きしているときは、`"blend"` も入ります
（CPU パーティクルの描画、Direct Draw の項目、GPU のレンダラーバインディング）。
パッケージには、レンダラーが使うスロット名の一覧（`renderTargetSlots`）も入ります。
[SDK・ランタイムの詳細](engine-integration.md#post-process) を参照してください。

## エンジンの対応

**Unreal** はスプライトをスロットへ描きます。対象は、Procedural Material か既定のスプライトマテリアルを
使う CPU・GPU・Direct の Sprite Renderer です。ビューごとにスロットをクリアし、半透明の描画のあとで
スロットのブレンド（レンダラーの上書きがあればそれ。Multiply も含む）と深度テストを使ってスプライトを描き、
続けてスロットの読み手を実行します
（Distortion の合成が映像をゆがめます）。Render Texture ターゲットの下のレンダラーが画面へ描くことは
ありません。Model・Ribbon・Metaball のレンダラーと、Engine Material を使うスプライトは、今のところ
Render Texture ターゲットの下では飛ばされます。何も描かず、レンダラーとスロットを 1 回ログに出します。
**InUse** のスロットも、今はまだ毎フレームクリアされます。内容を残す動きは #132 で入ります。

**Godot** も同じスプライト（CPU・GPU・Direct。Procedural Material か既定のスプライトマテリアル）を、半透明の
描画のあとでスロットへ描きます。スロットのブレンド（レンダラーの上書きがあればそれ）、深度テスト、スロット内の
レンダラーの順序を使います。**InUse** のスロットは、どれかのエフェクトが描いている間は内容を残し、描くものが
なくなると 1 回クリアします。ディストーション合成には Forward+ レンダラーが必要です。Mobile ではスロットは
描きますが、合成は警告を出して飛ばします。ほかのレンダラーは、Unreal と同じく Render Texture ターゲットの下では
飛ばします。

**Unity** は、ビルトインパイプラインと URP（URP のレンダラーに `LiberaFxPostProcessFeature` を追加します）で、
同じスプライトをスロットへ描きます。スロットのテクスチャはカメラごとに持ちます。スプライトは不透明・半透明の
描画のあとで `target.order` の順に、スロットのブレンド（レンダラーの上書きがあればそれ）で描き、カメラの深度
テクスチャで深度テストします。Distortion の合成は、そのカメラの Distortion スロットを読みます。**InUse** の
スロットは、描くものがある間は内容を残し、描くもののないフレームのあとはクリアされた状態から始めます。
Model・Ribbon・Metaball のレンダラーと Engine Material を使うスプライトは、Unreal と同じく飛ばします。

[エンジンごとの違い](engine-differences.md) を参照してください。

### Unity でのスロット {#slots-in-unity}

パッケージには既定のスロット一覧（`Runtime/Resources/LiberaRenderTargets.json`）が入っています。
実行時の API は `LiberaFxRenderTargetSlots` にあります。`SetSlotDefinitions(json)` はスロット一覧を置き換え、
`AutoCreateDefaultSlots`（既定でオン）はすべてのスロットをランタイムが持つテクスチャに結び付けます
（使うチャンネルが 2 つまでなら RG16F、それより多ければ RGBA16F）。`RegisterRenderTargetFormat(slot, format, scale)`
はフォーマットと解像度の倍率を選び、`RegisterRenderTarget(slot, texture)` は毎フレーム スロットをあなたの
テクスチャへコピーし、`UnregisterRenderTarget(slot)` はそのスロットへの描画を止めます。
`GetSlotTexture(camera, slot)` はカメラのスロットのテクスチャを返し、`GetUnboundSlotsInUse()` はレンダラーが
使っているのにどこにも結び付いていないスロットを並べます。

### Unreal でのスロット {#slots-in-unreal}

プラグインには既定のスロット一覧（`Resources/RenderTargets.json`。エディターと同じ Distortion スロット）が
入っています。**プロジェクト設定** ▸ **プラグイン** ▸ **Libera Render Targets** の設定は 2 つです。

- **Slot Definitions：** 既定と違うスロット一覧を使うときの、プロジェクトのスロット一覧です。
  `RenderTargets.json` か、エディターのチームプロジェクトが保存するスロットの配列を指定します。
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
- `IsRenderTargetBound`、`GetSlotNames`、`GetUnboundSlotsInUse`（再生中のエフェクトが描いているのに、
  何も割り当てられていないスロット）。

### Godot でのスロット {#slots-in-godot}

GDExtension には既定のスロット一覧（エディターと同じ Distortion スロット）が入っています。レンダラーがスロットへ
描くプレイヤーは、それを描くカメラのコンポジターへ Libera のポストプロセスエフェクトを自動で追加するので、
サンプルでは準備はいりません。スロットの割り当ては **LiberaRenderTargets** の static メソッドで行います
（GDScript では `ClassDB.class_call_static("LiberaRenderTargets", ...)`）。

- `set_slot_definitions(json)`：プロジェクトのスロット一覧（`RenderTargets.json` か、チームプロジェクトの
  スロットの配列）。
- `set_auto_create_default_slots(enabled)`（既定でオン）：すべてのスロットを、ビューごとにビューと同じ大きさの
  テクスチャに割り当てます（R と G だけを使うスロットは RG16F、それ以外は RGBA16F）。
- `register_render_target_format(slot, format, resolution_scale)`：ビューごとのテクスチャを使います
  （`FORMAT_RG16F`・`FORMAT_RGBA16F`・`FORMAT_RGBA8`。大きさはビューの 0.0625〜1 倍）。
- `register_render_target(slot, rid)`：自分の RenderingDevice テクスチャ（サンプリングとカラーアタッチメントの
  用途）を使います。そのテクスチャの大きさで描き、カメラが複数あるときは最後のビューの内容が残ります。
- `unregister_render_target(slot)`：スロットを飛ばします。
- `is_render_target_bound`、`get_slot_names`、`get_unbound_slots_in_use`。

## 次のステップ

- [プロシージャル素材](procedural-resources.md)：ディストーションリングのマテリアルを編集し、出力を割り当てます。
- [Render Graph](render-graph.md)：リングを描くクアッドの位置と大きさを決めます。
