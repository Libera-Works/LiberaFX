---
title: 導入と最初の起動
---

# 導入と最初の起動

ダウンロードから、編集できるサンプルを開くまでを進めます。
グラフを見るだけなら、エンジンの準備は後でも構いません。
パーティクルの描画も確認する場合は、使うエンジンのプレビューを用意します。

![LIBERA FX のワークフロー：導入 → .lfxproj を開く → ライブプレビュー → .lfxp 書き出し](../images/diagrams/getting-started-workflow.png)

<span id="エディターを導入する"></span>

## 1. エディターを導入する

[GitHub Releases](https://github.com/Libera-Works/LiberaFX/releases)から、使うOS向けの配布物を選びます。
エディターとSDKは**同じリリース**のものを使ってください。
既存の環境を更新する場合は、先に[リリースノート](release-notes.md)を確認します。

| 環境 | 起動方法 |
| --- | --- |
| Windows x64 | MSIで導入してスタートメニューから **LIBERA FX** を開くか、ポータブルZIPをすべて展開して直下の `LiberaFx.exe` を開きます。`Editor` と `Converter` は同じ場所に置きます。MSI で導入すると `.lfxproj` が専用アイコンで関連付けられ、ダブルクリックで LIBERA FX が開きます（アンインストールで解除されます）。ポータブル ZIP では関連付けは登録されません。 |
| macOS・Apple Silicon | ZIPを展開し、`.app` を開きます。Previewのアプリは未署名・未公証です。macOS がアプリを一度認識すると、`.lfxproj` が専用アイコンで表示され、ダブルクリックで開きます。 |
| Linux x64 | tarballを展開し、デスクトップ環境で `Editor/LiberaFx` を起動します。 |

対応プラットフォーム（スマートフォンと Web にはまだ対応していません）とエンジンへの SDK 導入については [SDKの導入](engine-integration.md#platforms) を参照してください。

## 2. サンプルを開き、自分用のコピーを保存する

1. **ウィンドウ → ローカルプロジェクト** を開きます。エディターに付いているサンプルが全部並びます。検索欄に `CpuFountain` と入力し、サンプルをダブルクリックします。
   （**ファイル → 開く** で開く場合、サンプルはエディターと同じ場所の `Assets/Samples` にあります。）
2. **ファイル → 名前を付けて保存** で、自分の作業フォルダーへコピーを保存します。
3. ドキュメントはルートのカード（**Attribute Graph**・**World Graph**・**Effect Graph**・
   **Local Graph**・**Draw**）で開きます。**Effect Graph** のカードで **グラフを編集** を選びます。
4. ノードを選ぶと、インスペクターに値が表示されます。画面の場所や子グラフからの戻り方は、
   [画面の基本操作](workspace-tour.md)で順に試せます。

`.lfxproj` は編集元のプロジェクトです。後で書き出す `.lfxp` はゲームで読み込むデータなので、
編集元も残してください。

サンプルは、[サンプル一覧](samples.md) のページに絵つきで並んでいます。

![LIBERA FX の新規ドキュメント。ルートのカード（Attribute Graph・World Graph・Effect Graph・Local Graph）で開く](../images/editor/new-document-ja.png)

### 新規プロジェクトの最初のノード

**ファイル → 新規** を選ぶと、新しいドキュメントがルートのカードで開きます。**Effect Graph** のカードで
**グラフを編集** を選ぶと、**開始時（On Start）** ノードが1個置かれています。
エフェクト開始時に `Then` から一度 Signal を送る入口です。
削除した直後なら **Ctrl＋Z**、またはノード一覧で「開始時」「On Start」を検索して追加し直せます。
再作成した場合は `Then` の配線をつなぎ直してください。同じスコープに置ける On Start は1個です。
詳しくは[開始時ノード](node-reference.md#node-onstart)を参照してください。

## 3. プレビューの方法を選ぶ

[接続からゲームでの再生まで](production-workflow.md)を開き、使うエンジンの手順を進めます。

| エンジン | 最初に使うもの |
| --- | --- |
| Unreal Engine | 専用の **LIBERA FX Preview** ウィンドウと **Connect to Libera**。 |
| Unity | **LIBERA FX Preview** ウィンドウと **Connect to LIBERA FX**。 |
| Godot | 下部パネル **LIBERA FX** と **Connect to LIBERA FX**。エディターの 3D ビューポートで再生されます。 |

接続表示だけでなく、エンジン側の画面にエフェクトが表示され、動くことを確認してください。
テクスチャ・メッシュ・マテリアルには、エンジン側での割り当ても必要です。

エフェクトは、グラフで指定しない限り再生しているアクターに付いていきません。
**Emitter 行列**（Emitter Matrix）や **描画行列**（Draw Matrix）が未接続なら、ワールドの原点に出ます。
同梱サンプルの多くは **親の行列（Owner Matrix）** ノードを配線済みです。自分のグラフでは、
**親の行列** をパーティクルの **Emitter 行列**（Fluid や Direct Draw なら **描画行列**）へつないでください。

<span id="サンプルのグラフを読む"></span>
<span id="unreal-で描画を確認する"></span>

## 4. 最初の変更を試す

[最初の噴水を作る](first-fountain.md)へ進みます。
放出量・初速度・重力・大きさ・寿命を、どこで変更し、何を見比べるかを説明しています。
慣れたら、[花火サンプル](fireworks.md)でSignalの遅延と子インスタンスの寿命を読んでみましょう。
表示されないときは、設定を一度に変える前に[困ったときの確認](troubleshooting.md)を使ってください。
