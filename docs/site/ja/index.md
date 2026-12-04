---
title: LIBERA FX ドキュメント
---

# LIBERA FX マニュアル

<div class="doc-hero" markdown="1">

**LIBERA FX とは？**  
LIBERA FX は、**Unity・Unreal Engine・Godot** 向けに設計されたエンジン非依存のノードベース VFX 制作ツールです。パーティクル、2D 流体、プロシージャルメッシュ／マテリアル、マルチパス・リボントポロジーをひとつのグラフエディターで組み、各エンジンのライブプレビューで確認してゲーム用パッケージへ書き出せます。

[![グラフ・インスペクター・アウトライナー・再生コントロールを表示した LIBERA FX の制作画面](../images/editor/workspace.png)](../images/editor/workspace.png)

[![最新エディターで撮影した SolarSystem サンプルグラフ](../images/editor/workspace-graph.png)](../images/editor/workspace-graph.png)

</div>

## はじめる（最初の 3 ステップ）

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[1. 導入と最初の起動](getting-started.md)</span>
    <span class="doc-card-desc">エディターを起動し、テーマや Live Preview / Live Game の接続方法を選びます。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[2. 画面の基本操作](workspace-tour.md)</span>
    <span class="doc-card-desc">ノードの選択・数値入力・配線・サブグラフ間の移動を覚えます。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[3. 最初の噴水を作る](first-fountain.md)</span>
    <span class="doc-card-desc">ハンズオン：放出量・速度・重力・サイズ・寿命を調整して噴水を作ります。</span>
  </div>
</div>

## エフェクトを作る（アーティスト・デザイナー向け）

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[CPU パーティクル](cpu-particles.md)</span>
    <span class="doc-card-desc">Emission・Spawn・Update・Topology・Draw を使い、シグナル制御込みで粒子を作ります。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[GPU パーティクル](gpu-particles.md)</span>
    <span class="doc-card-desc">Ease・Noise・Emitter 形状ノード・HLSL 出力に対応した大規模 GPU パーティクル。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[Fluid2D（煙・水・炎）](fluid-2d.md)</span>
    <span class="doc-card-desc">2D 格子ベースの煙・燃焼・自由表面水・浅水シミュレーション。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[トポロジー・リボン](particle-topology.md)</span>
    <span class="doc-card-desc">Chain・Trail・Spatial・Shortest Path・Neighbor Propagation を DAG で組みます。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[フィールド（Fields）](fields.md) <span class="doc-badge doc-badge-dev">Now in Development</span></span>
    <span class="doc-card-desc">CPU / GPU / Fluid2D で横断利用できる空間フォース・ターゲット追従・減衰マスク。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[プロシージャル素材](procedural-resources.md)</span>
    <span class="doc-card-desc">グラフ内でメッシュ・テクスチャー・マテリアルをプロシージャル生成します。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[パーティクルのアニメーション](sprite-animation.md)</span>
    <span class="doc-card-desc">連番スプライト・パーツ合成・F-Curve タイムラインで粒子を動かします。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[グラフ制作の基本](authoring.md)</span>
    <span class="doc-card-desc">Signal・Spawnable・Group の基本と [残像サンプル](afterimage-gate.md) の読み方。</span>
  </div>
</div>

## 操作・ノードを調べる

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[ウィンドウ・パネル一覧](editor-reference.md)</span>
    <span class="doc-card-desc">インスペクター・アウトライナー・プロファイラー・ショートカット一覧。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[標準ノード図鑑](node-reference.md)</span>
    <span class="doc-card-desc">組み込みの演算・ベクトル・乱数・イージング・パーティクルノード仕様。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[数値の加工・補間](scalar-math-nodes.md)</span>
    <span class="doc-card-desc">補間・リマップ・CPU/GPU 共通の 31 種類イージングカーブ。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[用語集](glossary.md)</span>
    <span class="doc-card-desc">グラフ・トポロジー・GPU・ランタイム用語の解説。</span>
  </div>
</div>

## プログラマー向け（SDK・エンジン統合）

ネイティブ C++ ランタイム、Unity / Unreal / Godot 用 SDK、CLI 自動変換、MCP ツールの技術資料はこちらに分離しています：

<div class="doc-card-grid">
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[接続からゲームでの再生まで](production-workflow.md)</span>
    <span class="doc-card-desc">SDK 導入・Live Preview 接続・パッケージ書き出しまでの全体フロー。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[SDK・ランタイムの詳細](engine-integration.md)</span>
    <span class="doc-card-desc">ネイティブ ABI・座標系変換・リソースバインディング・エンジン別制約。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[一括変換・ビルド連携](batch-conversion.md)</span>
    <span class="doc-card-desc">ヘッドレス CLI による一括パッケージ化と CI 連携。</span>
  </div>
  <div class="doc-card" markdown="1">
    <span class="doc-card-title">[MCP クライアントを接続](mcp-guide.md)</span>
    <span class="doc-card-desc">MCP 経由のグラフ自動生成・検証・診断ガイド。</span>
  </div>
</div>

## 困ったとき・更新情報

- 表示されない、接続できない場合：[困ったときの確認](troubleshooting.md)
- 最新のダウンロードと変更履歴：[リリースノート](release-notes.md)

[Preview をダウンロード](https://github.com/Libra-Works/LibraFX/releases) ·
[ソースリポジトリ](https://github.com/Libra-Works/LibraFX) ·
[MIT ライセンス](https://github.com/Libra-Works/LibraFX/blob/main/LICENSE)
