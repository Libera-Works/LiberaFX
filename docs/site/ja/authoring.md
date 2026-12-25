---
title: グラフ制作ガイド
---

[トップ](index.md) · [画面リファレンス](editor-reference.md) · [標準ノード図鑑](node-reference.md)

# グラフ制作ガイド

> **対象：** エフェクトアーティスト・デザイナー向け — Effect Graph・Signal・Spawnable スコープ・ワールド配置の基本を学びます。

初めてグラフを作る方は、[ノード・ピン・Signal の意味](glossary.md#graphs)から確認できます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 値と Signal を接続する {#connect-values-and-signals}

**Parameter** ピンは Float、Vector3、Color、Matrix などの型付きデータを渡します。
**Signal** ピンは数値ではなく実行イベントを渡します。型の合うピンを接続し、
型が違っても、変換の方法が一つなら、つないだときに変換ノードが自動で入ります
（Float から Vector3、Vector4 から Color、Int32 から Float など）。これらの変換ノードは、
ノード一覧とノード検索には出ません。自分で置くときは、ワイヤーを空いている場所で離し、
候補から選びます。Vector3 から Float のように方法がいくつもあるときは、
**Break Vector3** などのノードを選びます。Signal を分岐したい
ときは **シーケンス**（Sequence）を挟み、一つの出力ピンにつき一つの送り先を接続します。
Signal の入力は独立した複数の到着を受け取れます。

[花火サンプル](fireworks.md) のコピーで試すなら、シーケンスと Launch の間の
**遅延**（Delay）の秒数を変え、同じ範囲を再生します。最初のロケットはそのままで、二つ目のロケットだけが移動します。

**リボン点リスト**（Ribbon Point List）のように可変数のピンを持つノードでは、ノード上と
インスペクター上の **+** / **-** ボタンでピン数を増減できます。ピンを減らすと、
削除されたピンの接続も解除されます。

## 時刻・カーブ・寿命を使い分ける

- **時間**（Time）は実行スコープの時刻です。Spawnable インスタンス内では生成後のローカルな
  時刻になり、**エフェクト経過時間**（Effect Age）はエフェクト全体の時刻を読み取ります。
- **F-Curve** は入力を数値に対応づけます。アニメーションに使い、寿命を延ばすためには
  使いません。インスペクターでカーブを選び、**F-Curve** パネルでキーを編集します。
- **寿命**（Life Time）は寿命の期限を決めます。期限に達した時点で、子や待機中の処理が必ず
  全部なくなるわけではありません。対象のスコープに合った自然終了・強制終了を使います。
- **タイムライン**（Timeline）の Signal キーは時刻付きの到着です。グラフに作成したキーと、
  エディター側のプレビュー再生範囲・速度・ループは区別してください。

![時間に応じてパラメーターのカーブを編集する F-Curve パネル](../images/editor/f-curve-ja.png)

## Group を選ぶ

| やりたいこと | 使うもの |
| --- | --- |
| グラフをまとめ、選んだピンを外部へ出す | **Graph Group** と Group Input / Group Output |
| 独自の時刻と寿命を持つ子インスタンスを生成する | **Spawnable Group** と Spawn の入出力 |
| 再利用する版を共有する | 現在のプロジェクトの Group ディレクトリに置いた Group アセット。更新内容を確認してから適用します。 |
| 同梱の移動・向きの機能を使う | ノード一覧の標準 Group を開き、公開ピンを確認してから接続します。 |

通常の Group はインスタンスの生成には使いません。共有アセットのロックは構造を
保護するもので、インスタンスごとに設定する公開値には影響しません。

<span id="world-placement"></span>
## エフェクトをワールドに置く

![Signal と Parameter の線の違い、および Owner Matrix によるワールド配置](../images/diagrams/authoring-world-placement.png)

一般的なツールの「親子階層ツリー（ヒエラルキー）」と異なり、LIBERA FX では
**計算（スコープ／寿命）と描画の位置変換（Transform）が完全に分離**しています。
**Spawnable Group** はインスタンスと寿命をまとめるスコープであり、位置の親子関係を
自動で引き継ぐものではありません。Spawnable Group の中にノードを入れても、親の位置や
回転は自動ではかかりません。

ゲーム側のオブジェクトの位置に暗黙に置かれることはありません。**Emitter 行列**
（Emitter Matrix）と **描画行列**（Draw Matrix）は、つながないとワールド原点です
（Spawnable Group の中でも、エフェクトをどこで再生しても同じです。[広いワールド](large-worlds.md#the-effect-origin)）。エフェクトを再生するアクター・ノード・GameObject
に追従させるには **親の行列**（Owner Matrix）をつなぎます。

- CPU / GPU パーティクル：**親の行列 → Emitter 行列**。パーティクルはワールド
  空間でシミュレーションされるので、World Field や Topology もワールド位置で扱えます。
  CPU パーティクルでは、この行列はステージに渡る値です。Spawn の **Emitter 入力** か、
  「形状から放出」の **エミッターに従う** で使ってください。どのステージも読まないと、粒は
  エフェクトの原点に出たままになり、**グラフの問題** に表示されます。
- Fluid 2D・Fluid 3D・Direct Draw：**親の行列 → 描画行列**。そのようなパーティクルか共有ポイントの
  ◆ Topology だけを描く Direct Draw は描画行列をつなぎません。点はすでにワールドにあり、
  点にかかる描画行列は描く側の 1 つだけだからです（[Ribbon](ribbon-renderer.md)）。

親の行列はどこにでも（エフェクトのグラフ、Graph Group、何段目の Spawnable
Group でも）、いくつでも置けます。どれも同じオーナーを読みます。エンジンは
オーナーから毎フレーム更新し、Spawnable Group の中でも常に現在の値を
読みます。World Field の読み書きは、それぞれのシステムの描画行列を使います。
◆ Topology は、それを描く側（システム自身の Ribbon レンダラー、または Direct Draw）の
描画行列で置かれます。同梱サンプルもこのようにつないであります。

ほかの行列を Spawnable Group に渡すには、中に **スポーン入力（Matrix）** を置きます。
Group に Matrix ピンが増え、入れ子の Spawnable Group にも渡せます。
**生成時に固定** は生成した時点の値を保ち、**随時更新** は毎回の更新前に親の値を
読みます。つながないと単位行列です。

## グラフをエンジンで再生する

ソースを `.lfxproj` として保存します。エディターの **ファイル → VFX を書き出す...** では
`.lfxp` パッケージが生成されます。[一括コンバーター](batch-conversion.md)も同じパッケージを
書き出し、単純なグラフと Spawnable で出力を選び分ける必要はありません。
取り込みにはエディターと同じリリースの SDK を使ってください。
`.lfxp` は通常再生とライブプレビューに使う唯一のコンパイル済みパッケージ形式です。
エンジンのメッシュ・マテリアル・テクスチャはエンジンのプロジェクトに置いたままにします。
パッケージはそれらの名前を持ち、再生時にエンジンが解決します。
[Procedural Resources](procedural-resources.md)はエフェクトが生成するので、
エンジンのアセットは要りません。
ルートやインスタンスの名前付き Game I/O は、グラフ内部の接続とは別です。
導入、出力の確認、スクリプトや独自 C++ ノードによる拡張は
[ゲームエンジンとの連携](engine-integration.md)を参照してください。
再生できない場合は [困ったときの確認](troubleshooting.md) を参照してください。

## 次に進む

- [Signal で処理を始める・並べる・終える](signals-and-lifecycle.md)。
- [Graph Group と Spawnable Group を作る](groups.md)。
- [パーティクルなしで 1 つだけ描く（Direct Draw）](direct-draw.md)。
- [ゲームと値・Signal をやり取りする（ゲーム I/O）](game-io.md)。
- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。
