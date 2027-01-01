---
title: 制作からゲーム組み込みまで：Unity・Unreal・Godot
---

# 制作からゲーム組み込みまで：Unity・Unreal・Godot

> **対象：** プログラマー・テクニカルアーティスト向け — SDK 導入、ライブプレビュー接続、エンジンアセット割り当て、`.lfxp` 書き出しと再生を解説します。

使うエンジンを選び、導入からゲーム内での再生まで順番に進めます。

**SDK 導入 → LIBERA FX 起動 → エンジンリソースの取得・割り当て →
制作とプレビュー転送 → 書き出し → エンジン用アセット化 →
LIBERA FX なしで再生 → 一括変換・ゲームビルド**の順に進めます。

[Unreal](#unreal)・[Unity](#unity)・[Godot](#godot) の手順を選んでください。
[一括コンバーター](batch-conversion.md)、[SDK 導入の詳細](engine-integration.md)、
[リリースノート](release-notes.md)も参照できます。

![制作からゲーム組み込みまでの流れ：SDK 導入 → 起動・接続 → リソース割り当て → .lfxp 書き出し → 単独再生](../images/diagrams/production-workflow-pipeline.png)

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## ツール間で何を受け渡すのか

![LIBERA FX のエンジン接続パネル](../images/editor/engine-connection-ja.png)

| データ | 役割 |
| --- | --- |
| `.lfxproj` | 編集用ソースと履歴。バージョン管理しますが、ゲーム用の再生データではありません。 |
| エンジンの Mesh・Material・Texture | エンジンのプロジェクト内に保持します。リソース取得は参照・メタデータの取得であり、エンジンの実体アセットを LIBERA FX に複製することではありません。 |
| ライブプレビュー | 制作中だけ使う、認証付きの一時接続。保存済みのゲーム用アセットではありません。 |
| `.lfxp` | 通常再生用のコンパイル済みエフェクト。対応する CPU／GPU データを含みますが、エンジンリソースファイルそのものをすべて内包するわけではありません。 |
| エンジン用アセット・割り当て | Unity のインポート済みアセットと参照、Unreal の `.uasset` と cook 対象の参照、Godot のリソースと明示的バインド。 |

### 現在のエンジン間の違い

| 操作 | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| 「コンテンツ」からエンジンリソースを一覧検索 | 対応（`/Game/`・`/Engine/`） | 対応（`Assets/`・`Packages/`） | 対応（`res://`） |
| Resource Identity 経由の厳密なリソース・プロパティ照会 | 対応 | 対応 | 対応 |
| デスクトップからのプレビュー | **LIBERA FX Preview** ウィンドウ（**Connect to Libera**） | **LIBERA FX Preview** ウィンドウ（**Connect to LIBERA FX**、描画は既定でオン） | Godot エディターの 3D ビューポート（下部パネル **LIBERA FX** の **Connect to LIBERA FX**）、または実行中シーンでのスクリプト接続 |
| ゲーム内での通常再生 | `.lfxp` を `ULiberaSpawnableAsset` としてインポートし、**Libera Effect** のアクターかコンポーネントで再生 | `.lfxp` を `LiberaFxEffectAsset` としてインポートし、`LiberaFxEffect` を追加 | `.lfxp` を `LiberaFxPackage` としてインポートし、`LiberaFxEffect` ノードを追加 |

<span id="engine-resources"></span>

### エンジンごとのリソース

プロジェクトは **対象エンジン** を持ちます（インスペクターのルートのエフェクト設定 → **対象エンジン**。既定はすべてのエンジン）。
エンジンアセットの枠（モデル、マテリアルスロット、テクスチャパラメーター、**Engine Texture**、Point Set のメッシュ）は、
対象エンジンごとに 1 つずつアセットを持ちます。

- **接続中のエンジンから選ぶ。** インスペクターでは、アセットのパラメーターの下に対象エンジンごとの行が並び、
  各エンジンで設定済みのアセットと選択ボタン（開くアイコン）が表示されます。ボタンはそのエンジンが接続しているときだけ押せます。
  押すとそのエンジンの **ウィンドウ → コンテンツ** が開き、そこで選んだアセット（**選択した対象へ割り当て** でも同じ）が
  そのエンジン用に設定されます。3 つ接続していれば 3 つ、1 つなら 1 つだけ設定でき、
  接続がなければ設定できません。設定済みのものはそのまま残ります。
- 保存されるのは各エンジン自身の参照です。Unreal のオブジェクトパス、Unity の GUID とローカルファイル ID、
  Godot の `res://` パスです。エンジンのプロジェクトは最初に選んだときに登録されます。
- **Engine Texture** ノードを **Engine Material**（または Renderer のマテリアル）のテクスチャパラメーターのピンへつなぐと、
  そのパラメーターのテクスチャになります。これもエンジンごとです。**Procedural Material** のテクスチャのピンへつなぐと、
  マテリアルがそこで読む絵になります。

**ファイル → VFX を書き出す...** は **対象エンジンごとにパッケージを書き出します**。`Fire.lfxp` を選ぶと
`Fire.unreal.lfxp`・`Fire.unity.lfxp`・`Fire.godot.lfxp`（対象エンジンの分だけ）ができます。中身はアセット参照だけが違い、
各エンジン用に設定したアセットが入ります。書き出しにエンジンの接続は要りません。
エフェクトが使うアセットが対象エンジンのどれかで未設定なら、エンジン名とノード名を示して書き出しを止めます。
アセットを選ぶか、そのエンジンを対象から外してください。インポートするのは自分のエンジン用のファイルです。
別のエンジン用のパッケージは、エンジン側が読み込みを拒否します。ライブプレビューと Live Game は接続中のエンジン用に設定したアセットを使い、
そのエンジン用にまだ設定していない枠は最後に選んだアセットで表示します。[一括コンバーター](batch-conversion.md)も同じファイルを書き出します。
独自エンジンの追加については [SDK・ランタイムの詳細](engine-integration.md) を参照してください。

<span id="unreal"></span>

## Unreal Engine

### 1. エンジンへインストール

Unreal を終了し、同じビルド番号の `LiberaRuntimeForUnreal` フォルダーを
`<Project>\Plugins\LiberaRuntimeForUnreal` にコピーします。

- **UE 5.8 または UE 5.9（Win64）** では、エンジンのバージョンに合うビルド済みの zip
  （`LiberaForUnreal-<version>-UE5.8-win64.zip` または `LiberaForUnreal-<version>-UE5.9-win64.zip`）を使い、
  そのままプロジェクトを開きます。プラグインのビルドは不要です。
- それ以外では `LiberaForUnreal-<version>.zip` のソースプラグインを使い、
  プロジェクトの **Editor target** を再ビルドして起動します。対応しているのは UE 5.8 と UE 5.9 です。
  UE 5.7 など古いバージョン向けのコードがソースに残っていることがありますが、ビルドも確認もしておらず、
  コンパイルできない場合があります。
- どちらも Python は不要です。LIBERA FX のリポジトリや SDK の `Source` フォルダーから導入する場合だけ、
  Python 3.11 以降が必要です（どの OS でも同じ）。`Plugins/Unreal` で次を実行します:
  `python Install-LiberaRuntimeForUnreal.py --project-path "C:/YourProject/YourProject.uproject"`
- ビルド済みのプラグインは、有効にするまで動きません。**Edit → Plugins** を開き、
  **Libera Runtime for Unreal** を探してチェックを入れ、Unreal を再起動します。プロジェクトごとに 1 回だけです。
- ゲームをパッケージするには、ブループリントだけのプロジェクトでも、Visual Studio の C++ のツールが必要です。
  Unreal が、プラグインの入ったゲームをビルドするためです。
- プラグインは、プロジェクトの `Plugins` フォルダーに入れてください。エンジンの `Plugins` フォルダーに
  入れる方法は、試していません。

[導入・検証環境の詳細](engine-integration.md)も確認してください。

### 2. LIBERA FX を起動して接続

`LiberaFx.exe` を起動し、**ファイル → 新規 / 開く** で文書を作成・読込します。
チームの制作フォルダーへ `.lfxproj` を保存します。
Unreal で **Window → LIBERA FX Preview** を開き、ヘッダーの **Connect to Libera** を押します。

Windows では有効なローカル接続先が1つなら接続し、複数なら **Select Libera** で明示的に選びます。
手動接続は LIBERA FX の **ウィンドウ → プレビュー接続** から
**手動接続用の情報をコピー** を実行し、Unreal の **Paste Connection** へ渡します。
一時招待情報は公開・保存しないでください。LIBERA FX を再起動したら再接続が必要です。

<span id="other-computer"></span>
**別の PC のエンジンでプレビューする。** 許可するまで、プレビューに接続できるのはこの PC のエンジンだけです。

1. LIBERA FX の **編集 → 設定 → サーバー** で **ほかの PC からのプレビューを許可する** をオンにします。すぐに反映されます。
   Windows が LIBERA FX にネットワークの使用を許可するか確認したら、2 台の PC がつながっているネットワークを許可します。
2. 上と同じ手順で手動接続用の情報をコピーし、エンジンに貼り付けます。接続先は `127.0.0.1` になっているので、
   LIBERA FX を動かしている PC のアドレスに書き換えます。

以前は接続できたエンジンが、接続を拒否された、または時間切れになったと表示するときは、まずこの設定を確認し、
次にアドレスとファイアウォールを確認してください。

<span id="platform-scope"></span>
**対応プラットフォーム。** ボタン1つの接続（Unreal・Unity・Godot）は、Windows のローカル名前付きパイプで
LIBERA FX を見つけます。応答するのは同じ Windows ユーザーの `LiberaFx.exe` だけです。
ほかのプラットフォームでは接続ボタンが「検出は Windows のみ」と表示するので、
手動接続（招待情報の貼り付け。Godot では証明書も）を使ってください。

### 3. エンジンからリソースを取得

LIBERA FX の **ウィンドウ → コンテンツ → 接続エンジンのアセット**を開きます。
対象の Unreal 接続を選び、名前・種類で検索し、アセットを選択してサムネイルと
マテリアル情報を取得します。**モデルを追加** はエンジンモデルと、それを描く Direct Draw を追加します。
**スプライトを追加** は、Procedural Material につないだ **Engine Texture** でテクスチャを描く Direct Draw を追加します。
既存のノードに使う場合は、そのノードを選び、**割り当て先** を選んで **選択した対象へ割り当て** を実行します。
詳細取得を待ち、候補が複数なら正しいスロット・Texture リソースを選んでください。

`/Game`・`/Engine` の参照は Unreal 側で解決します。
別プロジェクトの同名ファイルを自動的に同じリソースとは扱いません。
ローカル PNG／JPEG のプレビューも、エンジンにインポート済みの Texture ではありません。
リソース ID の登録は別の任意の対応付けです。書き出しの条件は前述のとおりです。

### 4. 制作してプレビュー転送

ノード・接続・値・タイムラインを編集します。
接続中の Unreal 専用シーンへコンパイル済みデータが転送され、実エンジンで描画されます。
ゲーム用レベルを直接書き換える操作ではありません。
**プレビュー接続** と **ウィンドウ → ログ** でコンパイル・リソース解決・シェーダーのエラーを確認し、
接続表示だけでなく Unreal 側の動きと実画面を確認します。

**Libera Editor Connection** コンポーネントを使うと、ゲームの中でもプレビューを表示できます。
開発用ビルドで動き、パッケージしたものでも同じです。Shipping ビルドにはライブプレビューが入りません。
コンポーネントのあるレベルはそのまま読み込めますが、接続はせず、**Status** にライブプレビューがないことが表示されます。

GPU は [GPU で動かすパーティクル](gpu-particles.md)／[2D の煙・インク](fluid.md)も参照してください。
Unreal の GPU プレビューは前方シーク未対応で、後方シークは任意時刻の復元ではなく
シミュレーションをゼロへリセットします。コンパイル失敗は転送成功ではありません。

### 5. エンジン用アセットを作成しゲームで再生

文書を保存し、**ファイル → VFX を書き出す...** でパッケージを書き出し、`Name.unreal.lfxp` を使います。
Unreal の **Content Browser** で `ULiberaSpawnableAsset` としてインポートします。
レベルへドラッグすると **Libera Effect** アクターが置かれます。自分のアクターに
**Libera Effect** コンポーネントを追加し、**Package** に割り当てることもできます。既定で自動再生します。
Blueprint／C++ では `OnSignal` と `OnPropertyChanged` からグラフの通知を受け取れます。
アクターに追従させるには、グラフで[親の行列（Owner Matrix）](authoring.md#world-placement)をつなぎます。

インポート済みアセットの **LIBERA FX Resource Overrides** では、配信されたキーに対して
プロジェクト内の Static Mesh・Texture2D・Material を選べます。
`.uasset` を保存すると cook 対象の参照として保持されます。
ソースグラフの変更ではありません。コンポーネントの **Asset Bindings** があればそちらが優先で、
どちらにもないキーはオブジェクトパスとして読み込みます。

編集元を開く導線には、アセットのエディター専用 **Source Project Path** に `.lfxproj` を設定し、
**Open LIBERA FX** を使います。`.lfxp` の再インポート元とは別です。
Windows は `.lfxproj` の関連付け、または Unreal 起動前の
`LIBERAFX_EDITOR_EXECUTABLE` の設定が必要です。
LIBERA FX が起動済みの場合は既存画面からソースを開いてください。起動引数は転送されません。

### 6. 更新と配布

同じ `.lfxp` を再出力し、Unreal で再インポートして再生し直します。
リソースキーを変更した場合は割り当ても確認してください。新しいキーへの推測移行は行いません。
LIBERA FX を切断した状態でも Play・自然終了・Stop・再生し直しを確認します。
インポート済みエフェクトと参照リソースを cook し、配布先に元の `.lfxproj` や制作 PC のパスを要求しません。
書き出しは[一括コンバーター](batch-conversion.md)で自動化し、
その後はプロジェクトの通常の Unreal インポート・cook 手順を実行します。

<span id="unity"></span>

## Unity

### 1. エンジンへインストール

Unity を終了し、`LiberaForUnity` の `works.libera.liberafx` を
`<Project>\Packages\works.libera.liberafx` へコピーします。
配布用フォルダーには Windows x64・Linux x64・macOS arm64 用のネイティブプラグインが同梱されています。
`Assets` に同じプラグインを重複導入しないでください。
Unity を開き直し、パッケージ・native 読込エラーを先に解消します。
[対応プラットフォームと導入の詳細](engine-integration.md#platforms)も参照してください（Android・iOS・Web にはまだ対応していません）。

### 2. LIBERA FX を起動して接続

LIBERA FX を起動して `.lfxproj` を保存します。
Unity の **Tools → LiberaFx → Preview → Connect to LIBERA FX** を開きます。
描画する場合は **Play the desktop preview in the Scene view** をオン（既定）のままにします。接続中は変更できません。
描画をオフにした接続はリソースの照会だけを行います。

ウィンドウの **Connect to LIBERA FX** を押します。Windows ではこの PC で動いている LIBERA FX を見つけて接続します。
LIBERA FX を複数開いているときは **Select LIBERA FX** で選びます。
**Connect on startup** をオンにすると、Unity エディターの起動時に接続し直します。
接続が切れると、1 秒から 16 秒まで間隔を延ばしながら、最大 5 回つなぎ直します。相手は同じエディターだけで、確認も毎回すべて行います。
**Disconnect** を押した後は、勝手に接続しません。
手動接続（ほかのプラットフォームでも。[対応プラットフォーム](#platform-scope)を参照）は、
**Advanced: Paste Connection** を開き、LIBERA FX の **ウィンドウ → プレビュー接続 → 手動接続用の情報をコピー** を実行してから、
**Paste Connection**、**Connect** の順に押します。

エフェクトは Scene ビューで、編集中のシーンと一緒に再生されます。Play モードに入る必要はなく、
Scene ビューのカメラで見ます。そのカメラがエフェクトのカメラ入力です。Scene ビューを複数開いているときは、
どれもそれぞれの LOD 帯でエフェクトを描き、最後に使った Scene ビューがカメラ入力になります。
シーンには追加されず、保存もされません（Play モードでないあいだは Game ビューにも映ります）。
ウィンドウの **Place at** で、ワールドの原点か、**Selected GameObject** を選んだときに選択していた
GameObject に置きます（GameObject を動かすとついて行きます）。**Frame** で Scene ビューをエフェクトに向けます。

これは Preview 用で、MCP・デバッガーの認証情報とは別です。
招待情報をアセット・スクリプト・ログ・リポジトリに保存しないでください。

### 3. Unity のリソース情報を取得して明示的に割り当て

Unity でも **ウィンドウ → コンテンツ** から `Assets/`・`Packages/` の一覧検索・詳細・
サムネイル取得が利用できます。ID 対応付けを使うライブ制作は次の手順です。

1. Unity で **Tools → LiberaFx → Resources → Initialize or Resolve Project Identity**。
   複製プロジェクトの場合は共有 ID の維持／別 ID への分岐を意図的に選びます。
2. 保存済み Mesh・Texture2D・Material を選び、同メニューの **Copy Selected Asset Binding**。
3. LIBERA FX の **ウィンドウ → コンテンツ → リソースID** で Unity 接続を選び、
   **プロジェクトIDを照会**。対象ノード・リソース位置を選び、GUID／local-file-ID を貼り付け、
   **このbindingを正確に照会** で照会します。
4. 成功後に **登録して選択位置に割り当て**。
   マテリアルは実スキーマを読み、パラメーターと名前が違うプロパティを対応付けます。同じ名前なら不要です。似た名前から推測はしません。

この Unity エディターから選んだアセットは Unity の GUID 参照で記録され、**VFX を書き出す...** が
`Name.unity.lfxp` に書き込みます。このプロジェクトでのインポート時に解決されます
（[エンジンごとのリソース](#engine-resources)）。もう一つの方法は、通常の参照キーのまま、
手順5で Unity のオブジェクトを明示的に割り当てることです。

### 4. 制作してプレビュー転送

接続前に描画を有効化した場合、コンパイル済みパッケージと確認済みの対応付けが
Scene ビューのプレビューへ送られます。
タイムライン変更も反映されますが、後方シークは再生成・再実行で、範囲は0～120秒です。
エディターからの Send、品質ティア、LOD 距離もほかのエンジンと同じように反映されます。
ゲーム用シーンの一部にはなりません。ウィンドウの診断と Scene ビューの描画を確認します。

保存する Unity ランタイム割り当てが必要なら、リソースID の
**Unity runtime bindingを配信** を明示的に実行します。
`Assets\LiberaFx\LiberaFxBindings.asset` を作成・更新します。
プレビュー用割り当ては一時的で、この配信だけでエフェクトが書き出されるわけではありません。
スケルタルメッシュ入力や本番同等の挙動を確認したい場合は、Live Game 接続を使用してください。

### 5. エンジン用アセットを作成しゲームで再生

**ファイル → VFX を書き出す...** でパッケージを書き出し、`Name.unity.lfxp` を使います。
Unity の `Assets` 以下へ置くと `LiberaFxEffectAsset` としてインポートされます。
新しいパッケージを `.bytes` に改名しないでください。インポーターは `Assets/`・`Packages/` の
パスや Unity の GUID の参照を解決します。インポート設定の **Resource Overrides**・**Material Overrides**
でほかの参照を置き換えたり追加したりできます。

それ以外のキーには、**Assets → Create → LiberaFx → Unity Bindings** で割り当てアセットを作ります。
**Render Assets** の正確な `assetIdentity` に Mesh／Texture と必要な既定 Material を割り当て、
必要に応じて **Materials** を設定します。パラメーターとシェーダープロパティの名前が違うときは、対応付けも設定します（同じ名前なら不要です）。
キーは単なる参照識別子であり、Unity のパスを名前から推測する仕組みではありません。
割り当てアセットの値はインポーターの値より優先されます。GPU パーティクル専用の割り当ては要りません。

GameObject に `LiberaFxEffect` を追加し、**Package**（使う場合は **Engine Bindings** も）を指定します。
**Play On Enable** を有効にして Play Mode、またはコードから `Play()` を呼びます。
`LastError` と `SignalReceived` で失敗やグラフ通知を確認できます。

### 6. 更新と配布

`.lfxp` を再出力し、Unity の再インポート完了後に再生し直します。
変更していない `.meta` とシリアライズ済み参照を保持してください。
デスクトップ接続なしで読込・Play・自然終了・Stop・再生し直しを確認します。
ゲームの通常ビルドにインポート済みアセット・参照リソース・ターゲットに合う native plugin を含めます。
[一括コンバーター](batch-conversion.md)は実行用エフェクトパッケージを生成しますが、
Unity シーン・割り当てアセット・Player ビルドは生成しません。

<span id="godot"></span>

## Godot

### 1. エンジンへインストール

Godot を終了し、`LiberaForGodot` の `liberafx` を `<Project>\addons\liberafx` へコピーします。
`.gdextension` と `bin` をセットで維持してください。
同梱版は **Godot 4.8** 向け（Windows x64 / Linux x64 / macOS ARM64 対応。[対応プラットフォーム](engine-integration.md#platforms)を参照。Android・iOS・Web にはまだ対応していません）です。Godot を開き直し、
**プロジェクト → プロジェクト設定 → プラグイン** で **LIBERA FX** を有効にして、
`LiberaFxEffect` ノードが使えることを確認します。
このプラグインが `.lfxp` をインポートし、ライブプレビュー用の下部パネル **LIBERA FX** を追加します。
GPU パーティクルと流体には Forward+ か Mobile のレンダラーが必要です。

### 2. LIBERA FX を起動してエディターのビューポートでプレビュー

LIBERA FX でエフェクトの `.lfxproj` を開いて保存します。Godot の下部パネル **LIBERA FX** を開き、
**Connect to LIBERA FX** を押します。Windows ではこの PC で動いている LIBERA FX を見つけて接続します。
LIBERA FX を複数開いているときは、表示される一覧から選びます。
**Connect on startup** をオンにすると、プロジェクトを開いたときに接続し直します。

エフェクトはゲームを実行せずに、Godot エディターの 3D ビューポートで編集中のシーンと一緒に再生され、
エディターのカメラで確認できます。シーンには追加されず、保存もされません。
**Place at** でワールド原点か、選択中の Node3D の位置を選べます（ノードを動かすと追従します）。
パッケージが指す `res://` のメッシュ・テクスチャ・マテリアルは、ゲームと同じように割り当てられます。
LIBERA FX を再起動したら再接続が必要です。

手動接続（ほかのプラットフォームでも。[対応プラットフォーム](#platform-scope)を参照）は、
**Advanced** を押し、LIBERA FX の **ウィンドウ → プレビュー接続** で **手動接続用の情報をコピー** と
**Godot 用の公開 TLS 証明書をコピー** を実行して、**Paste Invitation** と **Paste Certificate** で貼り付け、
**Connect** を押します。招待情報は公開しないでください。

実行中のシーンでプレビューしたいときは、手順4のスクリプト接続を使ってください。

### 3. Godot リソースを明示的にバインド

`LiberaFxPackage` としてインポートした `.lfxp` は、パッケージが指す `res://` のリソースを解決します
（**ウィンドウ → コンテンツ** で選んだアセットや、このプロジェクト向けに書き出したリソース ID の対応付け）。
それ以外のキーは、`LiberaFxEffect` ノードの **Mesh Bindings**・**Texture Bindings**・
**Material Bindings**、または停止中にスクリプトから対応付けます。

```gdscript
$LiberaFxEffect.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new())
$LiberaFxEffect.set_texture_binding("/Game/FX/T_Atlas.T_Atlas", preload("res://atlas.png"))
```

文字列は**グラフ側の参照キーの例**であり、Godot のファイルパスでも
Unreal から自動読込する指定でもありません。エフェクト内の正確な識別子に合わせます。
Material は `set_material_binding(identity, material)` を使います。
未登録のリソースは代用品に置換せず、再生を拒否します。
接続している間は（下部パネル **LIBERA FX** でも、下のスクリプト接続でも）、**ウィンドウ → コンテンツ** での `res://` ブラウズと、**ウィンドウ → コンテンツ → リソースID** での対応付けも利用できます。

### 4. 実行中のシーンでプレビューする（スクリプト接続）

停止中の専用 `LiberaFxEffect`（**Autoplay** はオフ）、Camera3D、必要な照明・環境を持つ検証シーンを用意します。
ゲーム再生中の Player と兼用しないでください。Player と接続用 Node の両方をシーンツリーへ入れてから接続します。
上と同じく **手動接続用の情報をコピー** と **Godot 用の公開 TLS 証明書をコピー** を使い、
同梱スクリプトを追加します。

```gdscript
var desktop_preview: Node

func _ready() -> void:
    desktop_preview = preload("res://addons/liberafx/liberafx_live_preview.gd").new()
    add_child(desktop_preview)
    # 接続する前に、このエフェクトが使うリソースを登録します。

func connect_desktop(invitation_json: String, public_pem: String) -> Error:
    return desktop_preview.connect_package_local(
        $LiberaFxEffect, invitation_json, public_pem)
```

引数は一時的なローカル接続 UI などからメモリー上で渡します。
招待をコードやシーンへ固定保存しないでください。
戻り値と `preview_error`／`frame_rejected` を確認します。
他の `liberafx_*.gd` は接続スクリプトの隣に置きます。同梱フォルダーはこの配置です。

接続が切れると、1 秒から 16 秒まで間隔を延ばしながら、最大 5 回つなぎ直します。相手は同じエディターだけで、確認も毎回すべて行います。
それでもつながらないときに `connection_closed` が出ます。自分で切断した後は、勝手に接続しません。

エディターとデバッグ用の書き出しで使えます。リリース用の書き出しでは別のライブラリ `bin/liberafx_godot.release.*` が使われ、ライブプレビューは入りません。
接続スクリプトのあるシーンはそのまま読み込めますが、接続すると `ERR_UNAVAILABLE` が返ります。

接続後は LIBERA FX で編集・再生して Godot の画面を確認します。
接続中の専用 Player を別途 Play／Stop／advance しないでください。
後方シークは再生成・再実行、上限120秒です。追い付き処理には上限があり、
GPU を任意フレームへ完全復元する保証ではありません。

### 5. ゲームで再生する

**ファイル → VFX を書き出す...** で書き出した `Name.godot.lfxp` を Godot プロジェクトへ配置します。
エフェクトを置きたい場所に `LiberaFxEffect` ノードを追加し、インポートしたパッケージを **Package** に
割り当てて **Autoplay** をオンのままにするか、`play()` を呼びます。
スクリプトで再生を制御する場合は、**Autoplay** をオフにします。

```gdscript
var result = $LiberaFxEffect.play()
if result != 0:
    push_error("LIBERA FX could not play: %s" % $LiberaFxEffect.get_gpu_error())
```

`0` はパッケージ読込成功であり、画素が出た証明ではありません。
グラフの出力通知は `signal_received` と `property_changed` で受け取ります。
プレビュー用のノードを使い直す場合は先にライブ接続を解除します。
ノード自身のトランスフォームが親の行列になります。追従させるには、
グラフで[親の行列（Owner Matrix）](authoring.md#world-placement)をつなぎます。

### 6. 更新と配布

再出力したパッケージを置き換えて再生し直します。
リソースのバインドは引き続き Godot プロジェクト側の責任です。
`FileAccess` で読む `.lfxp` は Export Preset の
**リソース以外のファイルを含めるフィルター**へ `*.lfxp` を追加します。
インポート済みの `LiberaFxPackage` は、ほかのリソースと同じようにエクスポートされます。
対応する GDExtension と参照リソースもゲームへ含め、制作元 PC のパスに依存させません。
[一括コンバーター](batch-conversion.md)で書き出しを自動化した後、通常の Godot export を実行します。

## ゲーム側へ渡す前の確認

対象プロジェクトと割り当て、実画面、自然終了、Stop／再生し直し、
**LIBERA FX を切断した通常再生**を確認します。
プレビュー転送成功と配布用アセット作成は別です。
ゲームからの将来の Signal を待つ launcher や root の継続 GPU は、
**アイドル時に自動終了** を確認してください。タイムラインのループはランタイム寿命ではありません。

編集ソース・Group／Node ライブラリ・エンジンの割り当てをバージョン管理し、
Preview／debugger の招待やトークンはコミットしません。
コンソール SDK・全描画 API・配布 Player の受入保証ではないため、
[リリースノート](release-notes.md)も確認してください。
