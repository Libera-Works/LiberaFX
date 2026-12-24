---
title: LIBERA FX ドキュメント
---

# LIBERA FX マニュアル

**[LIBERA FX {{ site.data.latest_release.version }} をダウンロード]({{ site.data.latest_release.url }})**（最新版） · [変更点](release-notes.md) · [インストールと起動](getting-started.md)
{: .doc-download}

<div class="doc-film">
  <iframe src="https://www.youtube-nocookie.com/embed/2ZgtmED3XB4" title="粒で書いた LIBERA FX の文字" loading="lazy" referrerpolicy="strict-origin-when-cross-origin" allow="encrypted-media; picture-in-picture" allowfullscreen></iframe>
</div>

<div class="doc-hero" markdown="1">

**LIBERA FX とは？**  
LIBERA FX は、リアルタイム VFX のための、ゲームエンジンから独立した制作ツール（DCC）です。エフェクトはノードグラフで作り、特定のエンジンに縛られません。作ったエフェクトを再生するランタイムは、Unreal Engine・Unity・Godot 向けのプラグインを公式の **リファレンス実装** として提供しています。そのまま使うことも、同じランタイムの上に自分のプラグインを書くことも、ほかのエンジンに [組み込む](custom-engine.md) こともできます。どのエンジンでも同じ意味で動き、それぞれのエンジンのマテリアルとライティングで描かれます。作りながら、エンジンの中の見た目をそのまま確認できます。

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

## ほかのツールから移る

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Niagara から移る](moving-from-niagara.md)
{: .doc-card-title}

Niagara のモジュールとレンダラーが Effect Graph のどこにあるか、まだないものは何か。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Unity VFX Graph から移る](moving-from-vfx-graph.md)
{: .doc-card-title}

コンテキスト・ブロック・出力を、Emission・Spawn・Update・レンダラーのカードに対応づけます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Unity の Particle System から移る](moving-from-shuriken.md)
{: .doc-card-title}

Shuriken のモジュールごとの対応と、開いて見られる参考エフェクト。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Godot のパーティクルから移る](moving-from-godot.md)
{: .doc-card-title}

GPUParticles3D・CPUParticles3D・ParticleProcessMaterial の設定の対応。
{: .doc-card-desc}

</div>
</div>

## エフェクトを作る（アーティスト・デザイナー向け）

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[グラフ制作の基本](authoring.md)
{: .doc-card-title}

Signal・Spawnable・Group の基本と [花火サンプル](fireworks.md) の読み方。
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

[CPU パーティクル](cpu-particles.md)
{: .doc-card-title}

放出・生成・更新を組み、スプライト・モデル・メタボール・リボンで描画します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU パーティクル](gpu-particles.md)
{: .doc-card-title}

大量のパーティクルを GPU で動かし、スプライト・モデル・メタボール・リボンで描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Point Set](point-sets.md)
{: .doc-card-title}

メッシュ・スプライン・曲線・別パーティクルの点群。放出に使い、Field や Topology にも渡します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Goal](particle-goals.md)
{: .doc-card-title}

パーティクルごとに目標と帰る場所を持たせ、バネで戻したり、決めた時間ぴったりに到着させたりします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Constraint](constraints.md)
{: .doc-card-title}

Constraint Solver でつながった点を保ちます。固定したり、伸びすぎたら切ったりできます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Topology](particle-topology.md)
{: .doc-card-title}

パーティクルや点をトレイル・チェーン・網・経路でつなぎ、リボン・Constraint・Field が使う線に名前を付けます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[プロシージャル素材](procedural-resources.md)
{: .doc-card-title}

グラフ内でメッシュ・テクスチャ・マテリアルをプロシージャル生成します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ノードで炎を描く](flame-picture.md)
{: .doc-card-title}

手描きのテクスチャなしで炎を作り、ディスプレイスの働きを順に確かめます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ノイズの一覧](noises.md)
{: .doc-card-title}

ノイズカードの全種類を、絵と使い道つきで見比べます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-title}

1 枚の絵からたくさんの違う炎を、1 枚のスプライトから稲妻を作ります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[MCP クライアントを接続](mcp-guide.md)
{: .doc-card-title}

AI クライアントが MCP 経由でこのガイドを読み、グラフを編集し、プレビューを確かめる方法。
{: .doc-card-desc}

</div>
</div>

## 描画

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[描画](draw.md)
{: .doc-card-title}

スプライト・モデル・メタボール・リボン・デカールで、エフェクトをどう見せるかを選びます。マテリアル・描き先・順番もここから。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Direct Draw](direct-draw.md)
{: .doc-card-title}

パーティクルを使わず、スプライト・モデル・メタボール・リボン・デカールを 1 つ配置します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Sprite Animation](sprite-animation.md)
{: .doc-card-title}

アトラスをコマに切り分け、パーツを重ね、パーティクルごとに再生します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Ribbon](ribbon-renderer.md)
{: .doc-card-title}

点の並びに沿って帯を描きます。軌跡・ロープ・ビーム・剣の軌跡など。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Decal](decal-renderer.md)
{: .doc-card-title}

地面や壁にデカールを投影します。パーティクルごとにも、1 つだけでも。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[頂点アニメーション](vertex-animation.md)
{: .doc-card-title}

アニメーション付きの .glb から、自分で動くモデルを再生します。旗や、こわれる箱など。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Light](light-renderer.md)
{: .doc-card-title}

パーティクルで、まわりの地面や壁を照らします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Graph](render-graph.md)
{: .doc-card-title}

描画ごとに、各パーティクルの位置・向き・サイズ・半径・色をカメラ視点で決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Render Target](render-targets.md)
{: .doc-card-title}

歪みのように、ポストプロセスが読む画面バッファーへ描きます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[マテリアルパラメーター](material-parameters.md)
{: .doc-card-title}

パーティクルごとの値を、エンジンのマテリアルへ名前で渡します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[描画順](draw-order.md)
{: .doc-card-title}

エフェクトの中でどのレンダラーから描くかを決め、グループごとにほかのエフェクトと前後させます。
{: .doc-card-desc}

</div>
</div>

## Field とフルイド

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[World Field](fields.md)
{: .doc-card-title}

タグ付きの速度場・密度場・ノイズ・カーブ場を作り、エフェクト同士を連動させます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

1 つのエフェクトが自分で作って読むフルイド・フローマップ・Field。スコープごとに見える範囲が決まります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid](fluid.md)
{: .doc-card-title}

2D / 3D の格子で計算する煙・インク・炎・水。パーティクルやほかのエフェクトを運びます。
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

[回転・再現できる乱数](quaternion-random.md)
{: .doc-card-title}

クォータニオン回転演算と、シードで再現できる乱数ノード。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ひとつずつ順番に動かす](one-by-one.md)
{: .doc-card-title}

文字・光・ロゴが、同じ動きを少しずつ遅れて行います。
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

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[接続からゲームでの再生まで](production-workflow.md)
{: .doc-card-title}

SDK 導入・Live Preview 接続・パッケージ書き出しまでの全体フロー。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ゲーム I/O](game-io.md)
{: .doc-card-title}

ゲームとエフェクトの間で値と Signal をやり取りします。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ゲームタグと時間](game-tags.md)
{: .doc-card-title}

ゲーム独自のタグでエフェクトを隠す・止める・終了する・探す。ポーズ中も動かす。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[UI と 2D ゲームのエフェクト](view-place.md)
{: .doc-card-title}

ボタン、リザルト画面、2D のレベルにエフェクトを出します（Godot）。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[エフェクトを増やさずに出す](emit-without-new-effects.md)
{: .doc-card-title}

エフェクトは 1 度置き、ヒット・弾・技を Signal や点で出します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[SDK・ランタイムの詳細](engine-integration.md)
{: .doc-card-title}

ネイティブ ABI・座標系変換・リソースバインディング・ランタイム構成。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[独自エンジンへの組み込み](custom-engine.md)
{: .doc-card-title}

エンジンプログラマー向け。社内エンジンなどに Core を組み込む：ビルド、フレームの流れ、描画、シェーダー、GPU、エンジンのデータ。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Libera 中間シェーダー言語 (.lsl)](shader-language.md)
{: .doc-card-title}

ポータブルな .lsl 中間シェーダーの仕様、.shader.json スキーマ、LIBERA_* マクロ、検証規則、バックエンド。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[品質とプラットフォームの上限](scalability.md)
{: .doc-card-title}

品質ティアごとにエフェクトを調整し、プロファイルでプラットフォームの上限を決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[制限とコスト](limits-and-costs.md)
{: .doc-card-title}

既定のランタイム上限、制限 ID、プロファイルでの上書き、計測コストの項目一覧。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[エンジンごとの違い](engine-differences.md)
{: .doc-card-title}

Unreal Engine・Unity・Godot 間の機能対応表と制約一覧。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[時間と決定性](time-and-determinism.md)
{: .doc-card-title}

ビット単位で再現すること・しないことと、エフェクトへの時間の渡り方。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[広いワールドと長時間プレイ](large-worlds.md)
{: .doc-card-title}

ワールド原点から遠い場所や長時間プレイでのエフェクト：エフェクトの原点、World Position、正確な時間。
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

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[困ったときの確認](troubleshooting.md)
{: .doc-card-title}

表示されない、接続できないときに。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[リリースノート](release-notes.md)
{: .doc-card-title}

最新のダウンロードと、リリースごとの変更点。
{: .doc-card-desc}

</div>
</div>

[Preview をダウンロード](https://github.com/Libera-Works/LiberaFX/releases) ·
[ソースリポジトリ](https://github.com/Libera-Works/LiberaFX) ·
[MIT ライセンス](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
