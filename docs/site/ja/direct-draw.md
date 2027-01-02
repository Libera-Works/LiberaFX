---
title: Direct Draw
---

[トップ](index.md) · [Render Graph](render-graph.md) · [Procedural Resources](procedural-resources.md)

# Direct Draw

> **対象：** エフェクトアーティスト・デザイナー向け — パーティクル放出なしで、**描画行列**（Draw Matrix）の位置に 1 つだけ描きます。

エフェクトのすべてがパーティクルの群れではありません。衝撃波のリング、ビーム、斬撃のメッシュ、光るコア、惑星などは、どこかに置かれた **1 つ** のものです。**Direct Draw** はまさにそれを描きます。**描画行列** の位置に 1 つだけ描き、放出もシミュレーションもありません。このページでは、Direct Draw を置き、描くものを選び、行列で動かし、Render Graph でアニメーションさせるまでを説明します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Direct Draw とは

Direct Draw は **レンダラーカード** を持ちます。**Particle** カードと同じレンダラーです。

| カード | 描くもの | Direct Draw に増えるピン |
| --- | --- | --- |
| **Direct Sprite Renderer** | 平らな四角形（既定ではカメラの方を向く） | **Material** |
| **Direct Model Renderer** | モデル（**エンジンモデル (Engine Model)** または **Procedural Model**） | **Model**・**Material** |
| **Direct Metaball Renderer** | Marching Cubes による 3D メタボールメッシュ | **Material** |
| **Direct Decal Renderer** | 箱の中の地面や壁に投影するデカール（[デカールのレンダラー](decal-renderer.md)） | **Material** |
| **Direct Light Renderer** | まわりのシーンを照らす光。影は出ません（[Light のレンダラー](light-renderer.md)） | — |
| **Direct Radial Blur Renderer** | まわりの景色の放射ブラー（[Radial Blur](draw.md#radial-blur)） | — |
| **Direct Ribbon Renderer** | 点の列、または ◆ Topology に沿ったリボン（[リボンレンダラー](ribbon-renderer.md)） | **Points**・**Material** |

ピンの名前にはカード名が付きます（*カード名: Material*）。どの Material ピンにも **エンジンマテリアル** と **Procedural Material** のどちらもつなげ（Decal のカードだけはデカール用のエンジンマテリアルのみ）、Model ピンには **エンジンモデル** か **Procedural Model** をつなぎます。どちらのマテリアルも、どちらのモデルにも使えます。Procedural Material はエンジンモデルのすべてのスロットを描きます。Procedural Model のスロットは 0 の 1 つだけです。カードにはテクスチャのピンも設定もなく、テクスチャはマテリアルを通してだけレンダラーに届きます。Material ピンに何もつながないカードは、エンジン組み込みの見た目で描きます（無地の四角、モデル自身のマテリアル、頂点カラーの面、既定のデカール、白いリボン）。

カードごとに [Render Graph](render-graph.md) があり、どこに、どの大きさで、どの色で描くかを決めます。1 つの Direct Draw に複数のカードを入れられます。たとえば、同じ場所にモデルと光のスプライトを重ねられます。

Direct Draw には独自の寿命がなく、所属するスコープが動いている間だけ表示されます。パーティクルと同様に [World Field](fields.md) へ公開することもできます。

## 1. モデルを描く（5 分）

同梱の `ProceduralShockwave.lfxproj` が完成例です。**Procedural Model**・**Procedural Texture**・**Procedural Material** を 1 つの Direct Draw につなぎ、Draw Matrix には、輪を広げる **Transform (位置・回転・スケール)** をつないでいます。その親には **親の行列** をつないでいます。自分で作るには次のようにします。

1. Effect Graph を右クリックし、**Direct Draw を追加** を選びます。最初は **Direct Sprite Renderer** のカードが 1 つ入っています。
2. Direct Draw をダブルクリックしてカードを開きます。**＋ Renderer を追加** で **Direct Model Renderer** を追加し、スプライトが要らなければそのカードの **削除** を押します。
3. Effect Graph に戻ると、Direct Draw に **Model** と **Material** のピンがあります。モデルをつなぎます。
   * **Procedural Model**（エンジンのアセット不要。[Procedural Resources](procedural-resources.md) を参照）、または
   * **エンジンモデル (Engine Model)**：ノードを選び、**ウィンドウ → コンテンツ** の *接続エンジンのアセット* からモデルをドラッグするか、インスペクターで割り当てます。マテリアルスロットとそのパラメーターがインスペクターに表示されます。エンジンのアセット一覧にはエンジンの接続が必要です。
4. **Material** にマテリアルをつなぎます。**Procedural Material** か **エンジンマテリアル (Engine Material)**（割り当て方は同じ）です。レンダラーはテクスチャをマテリアル経由でしか受け取りません。
5. **親の行列** を **描画行列** につなぐと、エフェクトを再生しているオブジェクトにモデルが付いていきます。何もつながなければ Draw Matrix はワールドの原点です。
6. 接続したエンジンのビューアーでプレビューを再生します。

## 2. 置く・動かす

![Direct Draw の全体像：Draw Matrix・Direct Draw ノード・レンダラーカード・Parent × Local 行列の積](../images/diagrams/direct-draw-overview.png)

描かれるものは **描画行列** の原点にあります。行列ノード（**Transform (位置・回転・スケール)**・**行列の積 (Matrix Multiply)**・**親の行列** など）で行列を作り、**時間** などの値で動かします。

<a id="between-two-points"></a>**2 点の間に置く**（ビーム・レーザー・稲妻）：**2 点の間の変換**は **始点** と **終点** から Draw Matrix を作ります。位置は中点（または始点）で、**長さの軸**（既定は Y）を終点 − 始点の向きにして距離ぶん伸ばし、残りの 2 軸は **幅** ぶんにします。その軸に 1 m のメッシュ（中心ピボットの Procedural Cylinder など）なら、常に一方の点からもう一方の点まで届きます。光のビームには、(0, 0, 0) から (1, 0, 0) までのリボンにマテリアル [光る線](procedural-resources.md#glowing-line) を使い、長さの軸を X、ピボットを始点にします。長さの軸の次の軸（Y なら Z）は **上** の向きに寄せます。上がビームと平行なときは +Z（それも平行なら +X）を使います。始点と終点が同じ点なら回転なし、長さ 0 です。**長さ** と **方向** も出力します。`ReferenceBeam.lfxproj` は **Vector3 を合成** で作った動く 2 点の間にビームを描き、両端にパーティクルを置きます。

LIBERA FX は計算（スコープ）と描画を完全に分離しているため、親子のような追従はヒエラルキーの入れ子ではなく、行列をつないで明示的に組みます。いちばん簡単なのは **Transform** ノードをつなげる方法です。親の行列を Transform の **親 (Parent)** ピンにつなぎ、子の **位置**・**回転**（度）・**スケール** を入れると、結果は `親 × 子ローカル` になります。同梱の `SolarSystem.lfxproj` はこの方法で作ってあります。太陽 → 各惑星の公転（**時間** で回る回転）→ 惑星の位置（半径だけ外へ）→ 本体（自転と大きさ）とつなぎ、月の公転は地球の位置にぶら下げています。惑星の夜の側も同じ位置に付いています。この位置は公転で回るだけで自転しないので、暗い側はいつも太陽の反対を向きます。ノードの検索では **Make Transform**・**TRS**・**SRT** でも Transform が見つかります。

* **掛ける順番で結果が変わります：** `親 × 子ローカル` とつなぐと、親の座標系の中で子が動きます（動く惑星を回る衛星）。逆に **行列の積 (Matrix Multiply)** で `子ローカル × 親` と順番を入れ替えると、まったく違う動きになります。両方がすでに行列のとき（たとえば 2 つの Owner Matrix）は Matrix Multiply を使います。
* **Transform** ノードの **Order**（既定 `TRS = T * R * S`）も行列の積の順番を表し、右から左（スケール → 回転 → 移動）の順に適用されます。
* **行列を作成 (Compose Matrix)** は 4 つの行を全部手で入れるノードです。すでに行の形で来る値のためのもので、物を置くためのものではありません。

* **モデル** は Draw Matrix に合わせて回転・拡大縮小します。既定の Render Graph が、モデルの軸を Draw Matrix から取っているためです（**描画コンテキスト → Orient Axes → X/Y/Z Axis**。Orientation は単位クォータニオン）。スケールを 0 にすると消えるので、縮めて消すこともできます。
* **スプライト** はカメラの方を向き、既定で 1 × 1 m（**描画倍率**（Draw scale）倍）です。大きさや向きを変えるには、Render Graph の **サイズ**・**右方向**・**上方向** を変えます。Draw Matrix のスケールは、スプライトがどちらを向いていてもこの大きさに掛かります。X 軸が幅、Y 軸が高さで、Z は影響しません。スケールを 0 にすると消えます。
* **メタボール** の大きさは、Render Graph の **半径** に Draw Matrix の 3 軸のうち最も長いものを掛けたものです。半径は 1 つなので、3 軸とも 0 のときに消えます。[箱・カプセル・輪](render-graph.md#metaball-shapes)は、モデルと同じく **Size** に軸の長さが掛かり、**溶け合う幅** は半径と同じように変わります。**Voxel Size** より小さいメタボールは描かれないことがあります。
* スプライトとメタボールでは、マイナスのスケールはプラスと同じ大きさになり、絵は反転しません。**親の行列** を Draw Matrix につないだときは、持ち主のスケールも効きます。**Particle** カードの Draw Matrix は、パーティクルの間隔を変えるだけで、スプライトとメタボールの大きさは変えません（[単位](engine-differences.md#units)）。
* **リボン** は **Points** につないだ点（**リボン点リスト** または **リボン点履歴**）を通ります。[Ribbon](ribbon-renderer.md) を参照してください。各点の位置は Render Graph で決め（[Ribbon の契約](render-graph.md#ribbon-contract-direct-draw)）、Direct Draw の Draw Matrix が 1 回かかります。点にかかる Draw Matrix はこれだけです。パーティクルシステムの ◆ Topology は、そのシステムの Draw Matrix をかけずに届きます（[Ribbon](ribbon-renderer.md)）。

## 3. Render Graph でアニメーションさせる

カードの **グラフを編集** で Render Graph を開きます。**描画パーティクル → 経過時間** は、Direct Draw が始まってから（エフェクト、または所属する Spawnable インスタンスの開始から）の時間です。フェード、点滅、拡大などに使います。例：

`経過時間 → 除算（フェード時間で割る）→ Clamp → 1 − x → Color のアルファ`

ここでは **正規化経過時間** や **寿命** を使わないでください。描かれるものの寿命は事実上無限なので、正規化経過時間は 0 のままです。

Render Graph には Effect Graph からの入力がありません。グラフの値で動かしたいときは Draw Matrix（位置・回転・スケール）を動かし、Render Graph の中では **経過時間** か **時間** を使います。どちらも、エフェクト（Direct Draw が Spawnable の中にあるときは、その Spawnable インスタンス）が始まってからの秒数です。

## 設定と接続

* **ターゲット**：Direct Draw のカードも、パーティクルと同じく Target カードの下に並びます。**+ ターゲットを追加** で **Direct Sprite Renderer** を Render Texture スロットの下に置くと、マテリアルの RGBA をそこへ書きます。たとえば **ディストーションリング (組み込み)** のマテリアルで、衝撃波を 1 つ作れます。[Render Target](render-targets.md)を参照してください。
* **World Field に書き込む**：エフェクトにタグがあるとき、描かれるものを World Field へ公開します（既定はオフ）。[World Field](fields.md) を参照してください。
* **スプライトアニメーション**：**スプライトアニメーション** エディターで作ったセルアニメーションを Direct Draw に適用できます。何も選んでいなければ、エディターが新しい Direct Draw を追加します。[Sprite Animation](sprite-animation.md) を参照してください。
* **Point Set のリボン**：**Direct Ribbon Renderer** は、[Point Set](point-sets.md#rings-without-particles) から作った World Topology を、隣にパーティクルシステムを置かずに描けます。セットが変わらない間 Topology は一度だけ作られ、Draw Matrix が配置するので、複数の Direct Draw で同じ ◆ 名前を別の大きさ・速さで描けます（`DirectPointSetRings.lfxproj`）。
* **モデルの色**：Render Graph の Color は、インスタンスごとのカスタムデータとしてモデルのマテリアルに届きます。読まないマテリアルでは無視されます（[Model の契約](render-graph.md#model-contract)）。
* **ゲームでのエンジンアセット**：エフェクトが使う名前で、モデル・マテリアル・テクスチャをエンジン側に割り当てておく必要があります。マテリアルがない・合わないときは、代わりのものを出さずにエラーで描画を止めます。[エンジンのマテリアル](engine-integration.md#engine-materials) と [接続からゲームでの再生まで](production-workflow.md) を参照してください。

## 制限

* Direct Draw に入れられるのは、レンダラーカード、その Material/Model 入力、コメントだけです。Emission・Spawn・Update はありません。たくさん描くときは **Particle** カード（[CPU](cpu-particles.md)・[GPU](gpu-particles.md)）を使います。
* 描かれるものに寿命はなく、スコープが動いている間だけ描かれ、スコープの終わりに従います。Spawnable インスタンスは自分の **寿命** で終わり、その中の Direct Draw も一緒に消えます。ルートの Direct Draw はエフェクトを引き止めません。**アイドル時に自動終了** なら、パーティクルと Spawnable が終われば Direct Draw があってもエフェクトは終わります。Finish（ほかに何も残っていないとき）や Stop でも消えます（[エフェクトの終わり方](signals-and-lifecycle.md#how-an-effect-ends)）。ルートに Direct Draw だけがあるエフェクトには、自分で終わるものがないので、寿命がありません。**アイドル時に自動終了** がオンでも、ゲームが止めるまで残ります。早めに消したいときは、Render Graph でフェードアウトさせるか、寿命を付けた Spawnable Group に入れます。
* ルート、Graph Group、Spawnable Group に置けます。パーティクルのステージの中には置けません。
* ゲームコードからメッシュやテクスチャを割り当てる方法は [SDK・ランタイムの詳細](engine-integration.md) を参照してください。

## 次のステップ

* [Render Graph](render-graph.md)：コンテキストノードとレンダラーの契約の一覧。
* [Procedural Resources](procedural-resources.md)：モデル・テクスチャ・マテリアルをエディターで作る。
* [Graph Group と Spawnable Group](groups.md)：ヒットごとに Direct Draw を生成する。
