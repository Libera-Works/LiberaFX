---
title: LIBERA FX ドキュメント
---

# LIBERA FX マニュアル

<div class="doc-hero" markdown="1">

**LIBERA FX とは？**  
LIBERA FX は、**Unity・Unreal Engine・Godot** 向けに設計されたエンジン非依存のノードベース VFX 制作ツールです。CPU・GPU パーティクル、2D・3D の流体、プロシージャルメッシュ／マテリアル、Point Set、World Field、リボン Topology をひとつのグラフエディターで組み、各エンジンのライブプレビューで確認して、エンジンで再生するパッケージへ書き出せます。

[![グラフ・インスペクター・アウトライナー・再生コントロールを表示した LIBERA FX の制作画面](../images/editor/workspace-ja.png)](../images/editor/workspace-ja.png)

[![LIBERA FX で開いた CpuFountain サンプルの Effect Graph](../images/editor/workspace-graph-ja.png)](../images/editor/workspace-graph-ja.png)

</div>

## はじめる（最初の 3 ステップ）

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[1. 導入と最初の起動](getting-started.md)
{: .doc-card-title}

エディターを導入し、ルートのカードからサンプルを開いて、エンジンでのプレビュー方法を選びます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[2. 画面の基本操作](workspace-tour.md)
{: .doc-card-title}

ノードの選択・数値入力・配線・サブグラフ間の移動を覚えます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[3. 最初の噴水を作る](first-fountain.md)
{: .doc-card-title}

ハンズオン：放出量・速度・重力・サイズ・寿命を調整して噴水を作ります。
{: .doc-card-desc}

</div>
</div>

## Point Set：どんな形からでも出す

**Point Set** は、形を名前付きの点の集まりにして、どのグラフからも使えるようにします。パーティクルを表面から生み、World Field で集め、Topology で線につなげます。**Attribute Graph** で、**Procedural Model**、エンジンの **スタティックメッシュ** や **スキンメッシュ**（ボーン・ボーングループ・モーフも）、CPU パーティクルの今の粒（**パーティクルの点**）、Topology の線（**Topology Points**）から作り、**Point Set Output** で名前を付けます。点は Position・Normal・Tangent・UV0・UV1・Color を持ち、メッシュは三角形も持つので、面積どおりに、または塗った **重み** どおりに均等に出せます。

[![Point Set の経路：Attribute Graph から Emission・World Field・Topology へ](../images/editor/point-set-route-topology-ja.png)](../images/editor/point-set-route-topology-ja.png)

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[5 分で形からパーティクルを出す](point-sets.md)
{: .doc-card-title}

CpuMeshSurface サンプルを開き、Point Set ビューアで点を確かめ、球の表面から法線の向きへパーティクルを飛ばします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[4 つの経路](point-sets.md)
{: .doc-card-title}

Attribute → Emission、→ Field、→ Topology、Field → Topology。同じ点で、生成・力・リボンを動かします。サンプルは CpuPointSetField・CpuPointSetTopology・CpuPointSetFieldTopology。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[エンジンのメッシュとスキンメッシュ](point-sets.md)
{: .doc-card-title}

ゲームのメッシュや、アニメーションするキャラクターのスキンメッシュから出します。ボーンやボーングループを選び、モーフに追従し、表面に重みを付けられます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[曲線とスプライン](point-sets.md#use-a-curve)
{: .doc-card-title}

導火線のように曲線に沿って出す、曲線に乗って回る、リボンとして描く、曲線に沿って風を吹かせる。曲線はエディターで編集するか、Unreal・Unity・Godot のスプラインを使います。サンプルは CpuCurveSweep・CpuCurveRibbon・CpuCurveOrbit。
{: .doc-card-desc}

</div>
</div>

## World Field の種類：合成・式・線・動く空気

World Field グラフの中で Field そのものを作れるようになりました。持っているエフェクトが、いつもの **World Field** の出力（影響度・力・方向など）で読みます。**Composite Field** は Field を足す・マスクする・混ぜる・強い方を選ぶ。**Procedural Field** は端のないカールノイズ・グラデーション・放射状の押し出し。**Derived Field** はエフェクト自身のパーティクルのリボンや Topology の線にまとわりつく Field。**Simulation Field** は自分で動く空気で、押すと渦や渦輪になります。CPU パーティクルと GPU パーティクルが、Unity・Unreal Engine・Godot で読めます。

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Field の種類](fields.md)
{: .doc-card-title}

それぞれの種類のはたらき、Composite のつなぎ方、Simulation の格子の上限。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[最初に開くサンプル](fields.md)
{: .doc-card-title}

FieldNoiseSphere（球の中の乱流）、FieldVortexPuff（渦輪になる空気のひと吹き）、FieldWebLines（線にまとわりつくパーティクル）、FieldFluidCarry（ほかのシステムの砂ぼこりを運ぶ煙）。
{: .doc-card-desc}

</div>
</div>

## エフェクトを作る（アーティスト・デザイナー向け）

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[CPU パーティクル](cpu-particles.md)
{: .doc-card-title}

Emission・生成・更新・Topology のグラフを組み、スプライト・モデル・リボンの描画でパーティクルを描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU パーティクル](gpu-particles.md)
{: .doc-card-title}

型付きカーネル・Noise・Ease・Emitter 形状で、大量のパーティクルを GPU で動かします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[パーティクルのアニメーション](sprite-animation.md)
{: .doc-card-title}

アトラスをコマに切り分け、パーツを重ね、パーティクルごとに再生します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Signal とライフサイクル](signals-and-lifecycle.md)
{: .doc-card-title}

Signal・タイムラインのキー・フェーズで、処理の開始・順番・終わり方を決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Graph Group と Spawnable Group](groups.md)
{: .doc-card-title}

グラフの一部を使い回し、バーストのような独立したインスタンスを生み出します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[1 つだけ描く（Direct Draw）](direct-draw.md)
{: .doc-card-title}

パーティクルなしで、スプライト・モデル・リボンを 1 つ描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ゲーム I/O](game-io.md)
{: .doc-card-title}

ゲームとエフェクトの間で値と Signal をやり取りします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[形から出す（Point Set）](point-sets.md)
{: .doc-card-title}

プロシージャル・エンジン・スケルタルのメッシュや、別のパーティクルの点からパーティクルを出します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[帯・軌跡を作る](ribbon-draw.md)
{: .doc-card-title}

Ribbon Draw でロープ・ビーム・剣の軌跡・トレイルを描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Topology・リボン](particle-topology.md)
{: .doc-card-title}

パーティクルをトレイル・チェーン・網・経路でつなぎ、リボンで描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Graph](render-graph.md)
{: .doc-card-title}

どの描画でも、パーティクルごと・ビューごとに位置・向き・大きさ・色を決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid 2D（煙・炎・水）](fluid-2d.md)
{: .doc-card-title}

2D 格子ベースの煙・燃焼・自由表面水・浅水シミュレーション。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid 3D（煙・炎・水）](fluid-3d.md)
{: .doc-card-title}

Field とつながる立体の煙・炎・格子の水。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

エフェクトが作り、自分の GPU パーティクルが読むフルイドと Flow Map テクスチャ。スコープごとに見える範囲が決まります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[World Field](fields.md)
{: .doc-card-title}

タグでエフェクト同士を反応させます。近くで光る、引き寄せる、パーティクルを捕まえる。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[プロシージャル素材](procedural-resources.md)
{: .doc-card-title}

グラフ内でメッシュ・テクスチャ・マテリアルをプロシージャル生成します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[グラフ制作の基本](authoring.md)
{: .doc-card-title}

Signal・Spawnable・Group の基本と [残像サンプル](afterimage-gate.md) の読み方。
{: .doc-card-desc}

</div>
</div>

## 操作・ノードを調べる

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[ウィンドウ・パネル一覧](editor-reference.md)
{: .doc-card-title}

インスペクター・アウトライナー・プロファイラー・ショートカット一覧。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[標準ノード図鑑](node-reference.md)
{: .doc-card-title}

組み込みの演算・ベクトル・乱数・イージング・パーティクルノード仕様。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[数値の加工・補間](scalar-math-nodes.md)
{: .doc-card-title}

補間・リマップ・CPU/GPU 共通の 31 種類イージングカーブ。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[用語集](glossary.md)
{: .doc-card-title}

グラフ・Topology・GPU・ランタイム用語の解説。
{: .doc-card-desc}

</div>
</div>

## プログラマー向け（SDK・エンジン統合）

ネイティブ C++ ランタイム、Unity / Unreal / Godot 用 SDK、CLI 自動変換、MCP ツールの技術資料はこちらに分離しています：

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[接続からゲームでの再生まで](production-workflow.md)
{: .doc-card-title}

SDK 導入・Live Preview 接続・パッケージ書き出しまでの全体フロー。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[SDK・ランタイムの詳細](engine-integration.md)
{: .doc-card-title}

ネイティブ ABI・座標系変換・リソースバインディング・エンジン別制約。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[一括変換・ビルド連携](batch-conversion.md)
{: .doc-card-title}

ヘッドレス CLI による一括パッケージ化と CI 連携。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[MCP クライアントを接続](mcp-guide.md)
{: .doc-card-title}

AI クライアントが MCP 経由でこのガイドを読み、グラフを編集し、プレビューを確かめる方法。
{: .doc-card-desc}

</div>
</div>

## 困ったとき・更新情報

- 表示されない、接続できない場合：[困ったときの確認](troubleshooting.md)
- 最新のダウンロードと変更履歴：[リリースノート](release-notes.md)

[Preview をダウンロード](https://github.com/Libera-Works/LiberaFX/releases) ·
[ソースリポジトリ](https://github.com/Libera-Works/LiberaFX) ·
[MIT ライセンス](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
