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
  Direct Draw。単独の Ribbon Draw は自分）の名前とカード名が出ます。
- **リストの上ほど先に描かれます**（奥になります）。
- 項目を**ドラッグ**すると順番が変わります。Framebuffer では別の Sort Group に
  ドロップするとそのグループへ移ります。ドラッグで Target は変わりません。
  Target は [Target カード](render-targets.md) で決まります。
  ドラッグ 1 回が元に戻す 1 回分です。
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
- カリングはこれまでどおり各レンダラーの実際の範囲で行います。

この版での制限：

- Spawnable のインスタンスにはまだ自分の位置がないため、そのレンダラーも
  エフェクトの持ち主の位置から並べます。
- カメラからの距離がまったく同じ 2 つのエフェクトは、重なったところで
  前後が入れ替わることがあります。
- Global Order が 0 のときは、マテリアルの優先度をそのまま使います。
- 不透明な描画は順番を使いません。

エンジンごとの違いは[エンジンごとの違い](engine-differences.md)を参照してください。

## 次のステップ

- [レンダーターゲット](render-targets.md)：Target、スロット、ブレンド。
- [Graph Group と Spawnable Group](groups.md)：スコープとインスタンス。
