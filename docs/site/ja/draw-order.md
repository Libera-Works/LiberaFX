---
title: 描画順
---

[ホーム](index.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md) · [Direct Draw](direct-draw.md) · [レンダーターゲット](render-targets.md)

# 描画順

> **対象：** エフェクトアーティスト・デザイナー向け — エフェクトの中でどのレンダラーから描くか（煙の手前に火花、その手前に閃光）と、ほかのエフェクトとの前後関係を決めます。

エフェクトには 2 種類の順番があります。

- **ローカルな順番：** 1 つのエフェクトの中で、どのレンダラーから描くか。
  半透明の描画は先に描かれたものを覆うので、先に描いたものが奥になります。
  見た目の一部として作り手が決めます。
- **グローバルな順番：** エフェクト同士、そしてゲーム側の半透明物体との
  前後関係。**Sort Group** の **Global Order** で決めます。

どちらもドキュメントの **Draw Order** カード 1 か所で編集します。

## Draw Order カード

ルートのカード画面の下端に、横長の **Draw Order** カードがあります。
描画はフローの最後の段階なので、Effect Graph カードから矢印がつながっています。
カードにはスコープごとの概要が出ます。Sort Group ごとのレンダラー数と、
Render Texture スロットごとの数です。

```
Effect: Front (4) · Water (1) | Distortion (2) | Debris: Default (1)
```

カードの **グラフを編集**（またはダブルクリック）で **Draw Stack** が開きます。
パンくずは `… › Draw Order` になり、ドキュメントのパンくずでカード画面に戻ります。

## Draw Stack

Draw Stack はドキュメント全体で 1 本のリストです。

```
Effect
  Framebuffer
    Sort Group [Front]   Global Order [0]
      ≡ Smoke    CPU Sprite Renderer
      ≡ Sparks   GPU Sprite Renderer
      ≡ Flash    Direct Sprite Renderer
    Sort Group [Water]   Global Order [10]
      ≡ Surface  CPU Sprite Renderer
    + Sort Group を追加
  スロット: Distortion
      ≡ Fade quad   Direct Sprite Renderer
Debris
  Framebuffer
    Sort Group [Default] Global Order [0]
      ≡ Chunks   CPU Model Renderer
```

- **スコープ。** エフェクト本体と各 Spawnable Group は別のスコープです。
  Spawnable のインスタンスはそれぞれ別の位置に置かれ、別々に並べ替えられる
  からです。レンダラーは自分のスコープの中でだけ動かせます。
- **項目はレンダラーカード**で、ノードではありません。Sprite と Ribbon の
  レンダラーを持つパーティクルは 2 項目になり、離れた位置にも置けます。
  項目には、それを持つノード（CPU パーティクル、GPU パーティクル、
  Direct Draw）の名前とカード名が出ます。
- **リストの上ほど先に描かれます**（奥になります）。
- 項目を**ドラッグ**すると順番が変わります。Framebuffer では別の Sort Group に
  ドロップするとそのグループへ移り、対応する別の Target セクションへドラッグして
  Target を切り替えることもできます。レンダラーの **Inspector** からも
  **Target**・**Sort Group**・**Sort Order** を直接確認・変更できます
  （[レンダーターゲット](render-targets.md) も参照）。
  ドラッグや Inspector での変更 1 回が元に戻す 1 回分です。
- 項目を**クリック**するとノードを開きます。GPU パーティクルは Flow を開き、
  ほかはそのグラフでノードを選択します。
- **新しいレンダラーは末尾に入ります**（Target の下の、自分の Sort Group
  または最初のグループの末尾）。順番に入っていないレンダラーはありません。
- **Target ごとのセクション。** Framebuffer は Sort Group に分かれ、
  Render Texture スロットはそれぞれ 1 本のリストです。スロットへは Libera が
  この順で描きます（順番が効くのは Alpha と Multiply のブレンドです）。
- 1 つのレンダラーの中のパーティクル同士の並べ替え（距離、年齢、なし）は、
  これまでどおりレンダラーの設定です。

## Sort Group と Global Order

スコープは最初、Global Order 0 の **Default** グループを 1 つ持っています。

- **+ Sort Group を追加** で、スコープの末尾に Group1、Group2…を追加します。
- グループの**名前**はその場で編集できます。英字で始まり、英数字と `_`
  だけ（64 文字まで）、スコープ内で重複しない名前です。グループに入っている
  レンダラーも新しい名前に追従します。
- **Global Order**（−128 ～ 127）は、グループ全体をほかのエフェクトや
  ゲームの半透明物体に対して、距離に関係なく前後させます。大きいほど手前です。
  グループの中は Draw Stack の順番に従います。
- **✕** でグループを削除します。中のレンダラーは最初のグループの末尾へ移ります。
  スコープには必ず 1 つグループが残ります。

## 保存される内容

順番はドキュメントの普通のデータなので、コピー・貼り付け・元に戻すは
ほかのパラメーターと同じように働きます。

- レンダラーカードにはそれぞれ 2 つの非表示パラメーターがあります。
  `sortGroup`（Sort Group の名前。空ならスコープの最初のグループ）と
  `sortOrder`（数値。スコープ・Target・グループの中で小さいほど先に描く）です。
  もう存在しないグループ名を持つレンダラーは、最初のグループで描かれます。
- エフェクトの Sort Group はドキュメントと一緒に保存され、Spawnable Group は
  自分の Sort Group を非表示パラメーターに持ちます。
- 書き出したパッケージには、レンダラーごとの位置が入ります。Framebuffer では
  Sort Group の番号とその中での順位（0, 1, 2…）、スロットではスロット内の順位です。
  各スコープは自分の Sort Group（名前と Global Order）を一覧にします。

AI クライアントは `libera_draw_order`、`libera_draw_order_move`、
`libera_draw_order_groups` で Draw Stack を読み書きできます
（[MCP ガイド](mcp-guide.md) を参照）。

## エンジンでの描き方

エディターは順番を保存し、パッケージに書き出します。エンジンでは、
スコープの中で Framebuffer に描くレンダラーがすべて、エフェクトの持ち主の
位置という 1 つの点から並び、Draw Stack の 1 段ごとにごくわずか（1 mm）
ずれます。

- 2 つのエフェクトは、持ち主のカメラからの距離で並びます。1 つのエフェクトの
  中は Draw Stack で決まります。
- Sort Group の Global Order は、エンジンの半透明描画の優先度になるので、
  距離より優先されます。
- カリングはこれまでどおり各レンダラーの実際の範囲（またはそれを含む、
  持ち主を中心にした箱）で行います。

この版での制限：

- Spawnable のインスタンスにはまだ自分の位置がないため、そのレンダラーも
  エフェクトの持ち主の位置から並べます。
- カメラからの距離がまったく同じ 2 つのエフェクトは、重なったところで
  前後が入れ替わることがあります。
- Global Order が 0 のときは、マテリアルの優先度をそのまま使います。
- 不透明な描画は順番を使いません。

CPU の Sprite / Model レンダラー 1 つの中の粒の順番は、そのレンダラーの **パーティクルの並べ替え** で決めます
（[煙を奥から順に描く](cpu-particles.md#sort-particles)）。

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

## バウンズ {#bounds}

エンジンは描画のバウンズ（描画が収まる箱）でカリングと並べ替えをします。
レンダラーカードはそれぞれ、この箱の決め方を Inspector の **Advanced**
（バウンズ、バウンズの余白、バウンズの中心、バウンズの半サイズ）に持ちます。

- **自動**（CPU と Direct Draw のレンダラーの既定）：エンジンが毎フレーム、
  描いたインスタンスを測り、**バウンズの余白**（各辺に足すメートル。既定 0.5）
  だけ広げます。スプライトの大きさ、Render Graph のオフセット、揺れの分です。
- **固定ボックス**：設定した **バウンズの中心** と **バウンズの半サイズ**
  （メートル。半サイズはどれも 0 より大きく）に余白を足した箱です。GPU の
  レンダラーは自動にできません（位置が CPU に届かないため）。オーナーの位置に
  半サイズ 5 m、余白 0 の固定で始まり、Inspector は固定とカメラの位置の
  ボックスを出します。GPU Ribbon Renderer と、GPU パーティクルを描く Direct Ribbon Renderer も
  自動にはできず、GPU Ribbon Renderer は最初から固定です。
- **カメラの位置のボックス**（GPU も含むどのレンダラーでも）：同じ箱を、描く
  カメラの位置にバウンズの中心を足した点に、ワールドの軸のまま毎フレーム
  置き直します。[Camera Wrap](render-graph.md#camera-wrap-rain-snow-dust) でカメラの
  まわりに描くレンダラーに使います。Camera Wrap があるのに固定ボックスに
  するとコンパイルエラーです。

箱はスコープのオーナー（エフェクト、または各 Spawnable インスタンス。描画順が
並べ替えに使う点と同じ）の空間にあり、Draw Matrix の空間ではありません。
Draw Matrix でオーナーから遠くへ動くレンダラーには、大きな箱か自動が必要です。
余白が負、半サイズが 0 以下、GPU レンダラーの自動はコンパイルエラーになり、
レンダラーの名前が示されます。パッケージは各レンダラーの `target` の隣に
`bounds` を書きます。

## 次のステップ

- [レンダーターゲット](render-targets.md)：Target、スロット、ブレンド。
- [Graph Group と Spawnable Group](groups.md)：スコープとインスタンス。
