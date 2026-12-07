---
title: LIBERA FX ドキュメント
---

# LIBERA FX マニュアル

<div class="doc-hero" markdown="1">

**LIBERA FX とは？**  
LIBERA FX は、**Unity・Unreal Engine・Godot** 向けに設計されたエンジン非依存のノードベース VFX 制作ツールです。パーティクル、2D 流体、プロシージャルメッシュ／マテリアル、マルチパス・リボン Topology をひとつのグラフエディターで組み、各エンジンのライブプレビューで確認してゲーム用パッケージへ書き出せます。

[![グラフ・インスペクター・アウトライナー・再生コントロールを表示した LIBERA FX の制作画面](../images/editor/workspace.png)](../images/editor/workspace.png)

[![最新エディターで撮影した SolarSystem サンプルグラフ](../images/editor/workspace-graph.png)](../images/editor/workspace-graph.png)

</div>

## はじめる（最初の 3 ステップ）

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[1. 導入と最初の起動](getting-started.md)
{: .doc-card-title}

エディターを起動し、テーマや Live Preview / Live Game の接続方法を選びます。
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

## エフェクトを作る（アーティスト・デザイナー向け）

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[CPU パーティクル](cpu-particles.md)
{: .doc-card-title}

Emission・Spawn・Update・Topology・Draw を使い、Signal 制御込みでパーティクルを作ります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[GPU パーティクル](gpu-particles.md)
{: .doc-card-title}

Ease・Noise・Emitter 形状ノード・HLSL 出力に対応した大規模 GPU パーティクル。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid2D（煙・水・炎）](fluid-2d.md)
{: .doc-card-title}

2D 格子ベースの煙・燃焼・自由表面水・浅水シミュレーション。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Local Field](local-field.md)
{: .doc-card-title}

エフェクトが作り、自分の GPU パーティクルが読むフルイドと Flow Map テクスチャ。スコープごとに見える範囲が決まります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Fluid3D（煙・炎・水）](fluid-3d.md)
{: .doc-card-title}

Field とつながる立体の煙・炎・格子の水（Unreal）。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Topology ・リボン](particle-topology.md)
{: .doc-card-title}

Chain・Trail・Spatial・Shortest Path・Neighbor Propagation を DAG で組みます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[フィールド（Fields）](fields.md) <span class="doc-badge doc-badge-dev">Now in Development</span>
{: .doc-card-title}

CPU / GPU / Fluid2D で横断利用できる空間フォース・ターゲット追従・減衰マスク。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[プロシージャル素材](procedural-resources.md)
{: .doc-card-title}

グラフ内でメッシュ・テクスチャ・マテリアルをプロシージャル生成します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[パーティクルのアニメーション](sprite-animation.md)
{: .doc-card-title}

連番スプライト・パーツ合成・F-Curve タイムラインでパーティクルを動かします。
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

グラフ・ Topology ・GPU・ランタイム用語の解説。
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

MCP 経由のグラフ自動生成・検証・診断ガイド。
{: .doc-card-desc}

</div>
</div>

## 困ったとき・更新情報

- 表示されない、接続できない場合：[困ったときの確認](troubleshooting.md)
- 最新のダウンロードと変更履歴：[リリースノート](release-notes.md)

[Preview をダウンロード](https://github.com/Libera-Works/LiberaFX/releases) ·
[ソースリポジトリ](https://github.com/Libera-Works/LiberaFX) ·
[MIT ライセンス](https://github.com/Libera-Works/LiberaFX/blob/main/LICENSE)
