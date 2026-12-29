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

## サンプル {#samples}

100 個以上のエフェクトがエディターに付いてきます。近い物を開いて、変えてみてください。**[すべてのサンプルを絵で見る](samples.md)**

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[![ReferenceFire](../images/samples/ReferenceFire.jpg){: loading="lazy"}](samples.md#fire)

[炎と煙](samples.md#fire)
{: .doc-card-title}

炎、煙、火の粉を 3 つの層で重ねます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[![LightningStrike](../images/samples/LightningStrike.jpg){: loading="lazy"}](samples.md#beams)

[ビームと軌跡](samples.md#beams)
{: .doc-card-title}

雷が 1 回落ちて、ひとりでに終わります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[![HitShield](../images/samples/HitShield.jpg){: loading="lazy"}](samples.md#hits)

[ヒット](samples.md#hits)
{: .doc-card-title}

当たった所から、光の波が広がります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[![SparkPortal](../images/samples/SparkPortal.jpg){: loading="lazy"}](samples.md#magic)

[火花と魔法](samples.md#magic)
{: .doc-card-title}

火の輪が開き、向こうに別の場所が見えます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[![CpuWaterMagic](../images/samples/CpuWaterMagic.jpg){: loading="lazy"}](samples.md#magic)

[水の魔法](samples.md#magic)
{: .doc-card-title}

水が集まって回り、はじけてしずくになります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[![ReferenceMagicCircle](../images/samples/ReferenceMagicCircle.jpg){: loading="lazy"}](samples.md#magic)

[魔法陣](samples.md#magic)
{: .doc-card-title}

回る輪と、上がる光の粒。
{: .doc-card-desc}

</div>
</div>

## ドメイン

エフェクトは、この 7 つの部品をつないで作ります。

<div class="doc-card-grid" markdown="1">
<div class="doc-card" markdown="1">

[Particle](particle.md)
{: .doc-card-title}

粒を出して動かす。CPU は細かい制御、GPU は大量の粒に。
{: .doc-card-desc}

[CPU Particle](cpu-particles.md) ·
[GPU Particle](gpu-particles.md) ·
[Goal](particle-goals.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Attribute](attribute.md)
{: .doc-card-title}

点とその値。メッシュ・スプライン・文字から点を取り、ほかのドメインへ渡す。
{: .doc-card-desc}

[Point Set](point-sets.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Field](field.md)
{: .doc-card-title}

空間に広がる力・流れ・濃さ。流体も Field の 1 つ。
{: .doc-card-desc}

[World Field](fields.md) ·
[Local Field](local-field.md) ·
[Fluid](fluid.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Topology](topology.md)
{: .doc-card-title}

点と点をつないで線にする。軌跡・鎖・網・道筋。
{: .doc-card-desc}

[Topology Graph](particle-topology.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Constraint](constraint.md)
{: .doc-card-title}

つないだ点の距離を保つ。ロープ・布・ちぎれる鎖。
{: .doc-card-desc}

[Constraint Solver](constraints.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Procedural](procedural.md)
{: .doc-card-title}

メッシュ・テクスチャ・マテリアルをノードで作る。
{: .doc-card-desc}

[Procedural Resources](procedural-resources.md) ·
[ノイズの一覧](noises.md) ·
[光の玉から炎を作る](simple-flame.md) · [ノードで炎を描く](flame-picture.md)
{: .doc-card-links}

</div>
<div class="doc-card" markdown="1">

[Renderer](draw.md)
{: .doc-card-title}

スプライト・モデル・リボン・デカール・ライトで見せる。
{: .doc-card-desc}

[Direct Draw](direct-draw.md) ·
[Sprite Animation](sprite-animation.md) ·
[Ribbon](ribbon-renderer.md) ·
[Decal](decal-renderer.md) ·
[Light](light-renderer.md) ·
[Vertex Animation](vertex-animation.md) ·
[Render Graph](render-graph.md) ·
[Render Target](render-targets.md) ·
[Material Parameters](material-parameters.md) ·
[Draw Order](draw-order.md) ·
[Quality and LOD](quality-lod.md)
{: .doc-card-links}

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

[ひとつずつ順番に動かす](one-by-one.md)
{: .doc-card-title}

文字・光・ロゴが、同じ動きを少しずつ遅れて行います。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Quality and LOD](quality-lod.md)
{: .doc-card-title}

性能の低い機器や、カメラから遠いときに、何を描かないかを決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[Draw Order](draw-order.md)
{: .doc-card-title}

煙・火花・閃光のどれを手前に描くか、どのエフェクトを手前に描くかを決めます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[アニメーションとカットシーンのエフェクト](animations-and-cutscenes.md)
{: .doc-card-title}

剣を振る間だけ軌跡を、足が着いた瞬間に砂ぼこりを出します。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[ノードで炎を描く](flame-picture.md)
{: .doc-card-title}

手描きのテクスチャなしで炎を作り、ディスプレイスの働きを順に確かめます。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[炎のブレスと落雷を作る](breath-and-lightning.md)
{: .doc-card-title}

1 枚の絵からたくさんの違う炎を、1 枚のスプライトから稲妻を作ります。
{: .doc-card-desc}

</div>
<div class="doc-card" markdown="1">

[自分のノードを作る](node-packs.md)
{: .doc-card-title}

テクニカルアーティスト向け。LIBERA FX にないノードを足して、プロジェクトのみんなで使います。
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
