---
title: SDK・ランタイムの詳細
---

[ドキュメントのトップ](index.md) · [はじめに](getting-started.md)

<span id="ゲームエンジンとの連携"></span>

# SDK・ランタイムの詳細

> **対象：** エンジンプログラマー・SDK 組み込み担当者向け — ネイティブ ABI、座標系変換、シェーダー／マテリアルヘルパー、ランタイム制約を解説します。

導入・起動・リソース取得・プレビュー・アセット化・通常再生までの流れは
[Unity／Unreal／Godot 別の制作フロー](production-workflow.md)を参照してください。
自動化は[一括コンバーター](batch-conversion.md)で説明します。

SDK、ランタイム、編集用プロジェクト、配布用バイナリーの意味は[エンジンとファイルの用語](glossary.md#engine)を参照してください。

### 対応プラットフォーム {#platforms}

いまエフェクトが動くのはデスクトップ環境です。スマートフォンと Web にはまだ対応していません。

| エンジン | デスクトップ（現在） | Android | iOS | Web |
| --- | --- | --- | --- | --- |
| Unreal Engine | Windows x64（Win64 ビルド済みプラグインまたはソースプラグイン。macOS と Linux の描画は未検証） | 未対応 | 未対応 | 未対応 |
| Unity | Windows x64・macOS arm64・Linux x64（パッケージにネイティブライブラリを同梱。macOS と Linux の描画は未検証） | 未対応 | 未対応 | 未対応 |
| Godot | Windows x64・macOS arm64・Linux x64（パッケージに GDExtension ライブラリを同梱。macOS と Linux の描画は未検証） | 未対応 | 未対応 | 未対応 |

Unreal は Core をゲームと一緒にビルドし、`.uplugin` にプラットフォームの制限も書いていませんが、スマートフォンではまだ誰も試していません。

[最新 Preview](https://github.com/Libera-Works/LiberaFX/releases)
から対応する SDK をダウンロードします。

**エディターから入れる場合:** エンジンでプロジェクトを閉じ、エディターの **ファイル → エンジンのプロジェクトにインストール…** でプロジェクトのフォルダーを選び、**ダウンロード** を押します。
エディターと同じバージョンのプラグインを取得し、書き込むファイルを一覧で見せます。**インストール** か **更新** を押すと書き込みます。自分で変更したファイルには印が付き、同意した時だけ置き換えます。
元のファイルは、プロジェクトの中のバックアップのフォルダーに残ります。終わると、エンジンですることを表示します。インターネットにつながらないコンピューターでは、下の表のファイルを別のコンピューターで
ダウンロードし、**ダウンロード済みのファイルを使う…** で選びます。ソースからビルドしたエディターは、自分のソースを使います（Unreal はリンク、Unity と Godot はコピー）。

**手で入れる場合:** エンジンを閉じて ZIP を展開し、
以下に示すインストール用フォルダーだけをプロジェクトにコピーします。
各フォルダーに `VERSION.json` が入っています。

エディター・コンバーター・SDK は同じリリースを使ってください。通常再生とライブプレビューでは、コンパイル済み `.lfxp` パッケージ形式を使います。編集元の `.lfxproj` を保持し、更新時は対応するコンバーターで再出力してください。ファイル名を変えても中身の形式は変換されません。Unity のインポート検証には対応するネイティブプラグインも必要です。

| SDK のダウンロード | プロジェクト内の配置先 | 同梱ランタイム |
| --- | --- | --- |
| `LiberaForUnity-<version>.zip` | `Packages/works.libera.liberafx` | Windows x64・Linux x64・macOS arm64 用ネイティブプラグイン |
| `LiberaForUnreal-<version>-UE5.8-win64.zip` | `Plugins/LiberaRuntimeForUnreal` | Unreal Engine 5.8 用のビルド済みプラグイン（Win64） |
| `LiberaForUnreal-<version>-UE5.9-win64.zip` | `Plugins/LiberaRuntimeForUnreal` | Unreal Engine 5.9 用のビルド済みプラグイン（Win64） |
| `LiberaForUnreal-<version>.zip` | `Plugins/LiberaRuntimeForUnreal` | ポータブル Core を含むソースプラグイン。プロジェクトと一緒にビルドします |
| `LiberaForGodot-<version>.zip` | `addons/liberafx` | Windows x64・Linux x64・macOS arm64 用 Godot 4.8 GDExtension と LIBERA FX エディタープラグイン |

更新前に既存のインストールをバックアップしてください。Unity では変更していない
アセットの `.meta` を残し、パッケージやネイティブプラグインの重複登録を解消します。
Godot では生成済みの `.gdextension.uid` を残し、**プロジェクト → プロジェクト設定 → プラグイン**
で **LIBERA FX** を有効にします。これで `.lfxp` がインポートされ、ライブプレビュー用の下部パネル **LIBERA FX** が表示されます。
Unreal では上書きで混ぜず、インストール用フォルダーごと入れ替えます。
開発用ジャンクションのリンク先は削除しないでください。

### 検証範囲 {#verification-boundaries}

| エンジン | リリースのビルド | リリース前に確認した環境 |
| --- | --- | --- |
| Unreal Engine | UE 5.8 と UE 5.9（バージョンごとの Win64 ビルド済みプラグイン、またはソースプラグイン） | Windows の UE 5.9 と UE 5.8、D3D12 |
| Unity | Unity 6.3 LTS と Unity 7.0（パッケージの最小バージョンは 6000.0） | Windows の Unity 6.3 と Unity 7.0 |
| Godot | Godot 4.8 | Windows の Godot 4.8、Forward+ と Mobile |

macOS と Linux での描画、
配布用のゲーム、その他の描画バックエンド、コンソール SDK は未検証です。
LIBERA FX は Unreal Engine の最新 2 バージョン（現在は UE 5.8 と UE 5.9）に対応します。
ソースプラグインには UE 5.7 など古いバージョン向けのコードが残っていることがありますが、
ビルドも確認もしておらず、コンパイルできる保証はありません。
GPU パーティクルと流体には GPU の描画バックエンドが必要です。Godot の Compatibility レンダラーと
[グラフィックスなしの実行](#no-graphics)では動かず、エフェクトの残りの部分だけを再生します。リリースごとの確認内容は[リリースノート](release-notes.md)を参照してください。
コンパイル・インポート成功だけを画面表示の証拠にしないでください。

### サポートと検証

- **対応していないもの: Unity の High Definition Render Pipeline（HDRP）。** Unity が新しいプロジェクトの標準にしている Universal Render Pipeline（URP）か、Unity 6.3 ではビルトインのパイプラインを使ってください。HDRP のプロジェクトでは、エフェクトは何も描かれず、Console に 1 回だけ知らせが出ます。エフェクトの再生と Signal の送信は続きます。
- **サポート:** Unreal Engine 5.8 と 5.9(最新 2 バージョン)、Unity 6.3 LTS と
  7.0、Godot 4.8 以降。
- **メンテナーが実 GPU で確認:** 開発中は UE 5.9(D3D12)、Unity 6.3、Godot 4.8
  (Forward+ と Mobile)。リリース前には同じテストを UE 5.8 と Unity 7.0 でも回し、
  サポートしているすべてのバージョンを確認します。いずれも Windows x64。
- **CI で確認:** ビルドと CPU・ランタイムのテスト。CI には GPU がないため、描画は
  確認しません。
- **未検証:** macOS と Linux の書き出し済みプレイヤー、コンソール SDK。
- **まだ対応していません:** Android、iOS、Web。

### エンジンごとの違い

[エンジンごとの違い](engine-differences.md)に載っている少数の項目を除き、
どの機能も Unreal Engine・Unity・Godot で同じように動きます。

### エンジン側の既知の不具合 {#known-engine-bugs}

LIBERA FX ではなく、エンジンそのものの不具合です。回避策はそれぞれのリンク先にあります。

- **Godot 4.7 と 4.8:** `.godot` フォルダーがまだないプロジェクトで、最初の
  `godot --headless --import` (または `--editor --quit`) が終了の途中でアクセス違反になります。
  import 自体は終わっています。4.7.2 と 4.8 で起き、Godot を古くしても避けられません。
  [Godot をコマンドラインで初めて import すると、アクセス違反で終わる](troubleshooting.md#godot-first-import) を参照してください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 座標系と単位 {#coordinates-and-units}

![SDK とランタイムの構成：共通の C++ Core と Shader SDK を Unreal・Unity・Godot の各アダプターが利用](../images/diagrams/engine-architecture-layers.png)

エフェクトは **メートル単位、X が右、Y が上、Z が前** として制作します。ランタイムの座標基底がホストとの境界で空間データを変換するため、エンジンごとにエフェクトのグラフを回転させる必要はありません。

| ホストの既定値 | 制作用 X / Y / Z の対応先 | 1メートルの単位数 |
| --- | --- | --- |
| Unity | +X / +Y / +Z | 1 |
| Unreal | +Y / +Z / +X | 100 |
| Godot | +X / +Y / −Z | 1 |

SDK は、位置・ベクトル・方向・法線・角速度ベクトル・変換行列という役割に応じて変換します。色や単なる数値のベクトルは、自動的に空間データとは扱いません。独自ホストでは、軸の対応と符号、単位をランタイムとの境界に設定し、外部から渡す空間入力にも同じ規約を使ってください。変換を二重に掛けないようにします。

この制作手順にはエディター側の Y-up／Z-up 切り替えはありません。グラフは共通の Y-up で作り、Z-up の独自ゲームなどでは SDK 側の座標基底を設定します。

表の値は、各エンジンの定義（`Assets/Engines/<engine>.json` の `coordinates`）にあります。エディターはそこから読み、アダプターの既定値が違えば `--engine-resources` が失敗します。独自の空間を持つゲームは、エフェクトを再生するところで座標基底を設定します（[単位](engine-differences.md#units)）。新しいエンジンは、その定義に空間を書きます（[自作のエンジンへの組み込み](custom-engine.md#engine-definition)）。

<span id="rendering"></span>


## 描画

### Unity の Sprite 描画順に関する制限

複数画像を重ねる Sprite も直接描画し、**MeshRenderer へ戻す代替経路は使いません**。
バッチ化前の独立した `LiberaFxRenderOrdering` に、描画キュー、作者が指定した `drawOrder`、
カメラからの深さ、登録中に変わらない ID を保持します。透明物や明示的な順序付きの
描画はインスタンシングしません。

これは Unity への**投入順で、画面全体の透明描画順を保証しません**。
確認した Built-in／URP の Graphics 経路では奥行きによる再ソートが入り、
従来の `Renderer.sortingOrder` や、外部 Renderer を挟む順序は再現できません。
Renderer 廃止を優先する意図的な変更です。将来、保持した情報を使ってソート・描画経路を
差し替えられる構造にしていますが、その追加バックエンドは未実装です。

### ローカルの検証範囲と負荷の数値

3 エンジンとも、通常描画のバッチ化、CPU のスプライト、リボン、複数画像を重ねた
スプライト、所有者の移動と表示切替、Stop と解放を実ピクセルで確認しています。
すべての透明シーン、エンジン版、描画バックエンド、配布用 Player の検証を意味しません。
確認した内容は各アダプターの `USAGE.txt` を参照してください。
NullRHI やヘッドレス実行の成功だけでは、画面に描けた証拠になりません。

統計は論理的な Draw／パーティクル数、バッチ数、native instance、送信・staging したデータを
区別します。項目名は各アダプターの `USAGE.txt` を参照してください。
容量4件の MultiMesh バッファーに生存パーティクルが3件ある場合も、転送するバッファーは4件です。
staging の byte 数は、GPU 転送完了量やフレーム時間の実測値ではありません。

### エンジンが描かなかった描画 {#unseen-draws}

LIBERA FX は、エンジンが 2 フレーム続けて描かなかった描画カードの、毎フレームの描画データ作りを省きます。シミュレーションは
続けます（規則は [スケーラビリティ](scalability.md#unseen-draws) を参照）。エンジンごとの「描かれた」の判定、スイッチ、
カードごとの状態の読み方は次のとおりです。

| エンジン | 「描かれた」の判定 | スイッチ | カードごとの状態と回数 |
|---|---|---|---|
| Unreal | 前のフレームで、どれかのビューがカードのプリミティブを描いた（視錐台と遮蔽のカリング後に、レンダラーが記録する最終描画時刻）。一時停止中のワールドでは省きません。 | Libera Effect コンポーネントの `bSkipUnseenDraws` | `GetNativePrimitiveSortInfo` の `Visibility`・`BuiltFrames`・`SkippedFrames` |
| Unity | 前のフレームで、カードのカリング用ボックス（描画が Unity に渡すボックス）がカメラの視錐台に入った。省いている GPU カードでも、それが見えるカメラでは評価します。 | `LiberaFxEffect` の **Skip Unseen Draws**（`SkipUnseenDraws`） | `LiberaFxEffect`（CPU カードと GPU カード）の `InspectDrawVisibility()` と `GetDrawVisibility` |
| Godot | カードのカリング用ボックスが、プレイヤーのビューポートか、同じワールドを映していて描画中のほかのビューポート（画面分割など）の、どれかのカメラの視錐台に入っている。 | エフェクトプレイヤーの `skip_unseen_draws` | `get_draw_visibility()`（種類、ノード ID、状態、作った回数、省いた回数）、`get_render_stats()` の `draw_builds`・`draw_skips`・`draws_skipping` と `gpu_draw_*` |

状態は `drawn`、`unseen`（猶予フレームの間に作った）、`skipped (not visible)`、`off (quality/LOD)`（今の品質ティア、またはすべてのカメラの LOD 帯でオフ。[Quality and LOD](quality-lod.md)。スイッチに関係なく作りません）のいずれかです。リボンも一覧に出ます（Unreal は種類 `ribbon`、Unity と Godot は `cpuRibbon` / `gpuRibbon`）。CPU のリボンは、省かれている間とオフの間、帯を作りません。Trail の履歴と Topology は動き続けます。GPU のリボンには、見えないときの省略はかかりません。どのカメラも描画しない間は `off (quality/LOD)` になります。エディタの **Mute** と
**Solo** はコンパイル時にカードを取り除きます。このスイッチは実行時の側で、毎フレームカードのデータを作るかどうかだけを決めます。

1つの CPU Particle や Direct Draw には、レンダラーをいくつでも入れられます。上の一覧には、レンダラーごとに1行ずつ、**レンダラーのカード**の ID で出ます。
CPU Particle や Direct Draw の ID で1つの描画を調べるもの（Unity の `TryGetRenderMatrix`、Unreal の `FLiberaNativeDrawInfo` の `DrawId`）は、これまでどおり
**システム**の ID を使います。レンダラーがいくつもあるときは、最初のレンダラーが答えます。

### グラフィックスのないサーバー {#no-graphics}

ゲームのサーバーは、画面なしで動かすことがよくあります(Unity は `-nographics`、Godot は `--headless`、Unreal Engine は専用サーバーか `-nullrhi`)。エフェクトはそこでも
再生できます。何も描きませんが、1 ステップずつ進み、Signal を送り、ゲームと同じように終わります。

* **描画の準備をしません。** 描画用のマテリアル、テクスチャ、メッシュは探さないので、サーバー用のビルドに入れなくても
  かまいません。サーバーでは、それらがないというエラーは出ません。描画するゲームでは、これまでどおりエラーが出ます。
* **GPU パーティクルと流体は動きません。** エフェクトの残りの部分は進みます。エフェクトは GPU の部分の終わりを時間で待つので、
  ゲームと同じステップで終わります。
* **GPU から戻ってくる値は空のままです。** GPU パーティクルや Fluid 3D から作る World Field、Fluid Field、GPU パーティクルの
  Particle Field、GPU パーティクルの Point Set、Scene Depth を CPU パーティクルが読むと、「何もない」になります。これらで
  決まる Signal や出力プロパティは、0 か「当たっていない」を送ります。ログには、エフェクトごとに 1 回だけ、空になる値と
  そのエフェクトの出力の名前が警告として出ます。
* **確認したもの:** これらのオプションを付けたエディターです。専用サーバーのビルドは、どのエンジンでもまだ確認していません。

ゲームの結果を決めるヒットには、サーバーでも計算するものを使ってください。コライダーを使う CPU パーティクルと、流体や
GPU パーティクルから作られていない Field です。

## 最初のエフェクトを再生する {#play-a-first-effect}

最初は、サンプルの **CpuFountain** や **GpuFireworks** のように、エンジンのメッシュ・マテリアル・
テクスチャを使わないエフェクトを使います。割り当てなしで再生できるので、読み込みだけを先に確認できます。
`.lfxproj` を保存し、`Converter` フォルダーに同梱された `LiberaFxConverter` で変換します。
Windows の例は次のとおりです。

```powershell
.\LiberaFxConverter.exe convert C:\Effects\input.lfxproj C:\Effects\effect.lfxp
```

エディターの **VFX を書き出す...** も同じ `.lfxp` パッケージを作ります。動作確認には、
名前付き Output Signal など、再生できたことが分かる出力をグラフに用意します。

### Unity

`.lfxp` を `Assets/` 以下に置くと、インポーターが `LiberaFxEffectAsset` を作り、
パッケージが `Assets/`・`Packages/` のパスや GUID で指す Unity のアセットを解決します。
それ以外のキーは、インポート設定の **Resource Overrides**・**Material Overrides** で指定できます。
`LiberaFxEffect` を追加し、**Package** にアセットを割り当てます。
インポーターが解決できないキーがあるときは、割り当てアセット
（**Assets → Create → LiberaFx → Unity Bindings**）を **Engine Bindings** に指定します。
GPU パーティクルに割り当ては要りません。
**Play On Enable** を有効にして Play Mode に入るか、
`Play()` を呼びます。開始に失敗した場合は `LastError` を確認し、出力は
`SignalReceived` と `PropertyChanged` で受け取ります。

ゲームから使うコンポーネントは `LiberaFxEffect` の 1 つです。

| 呼び出し | 動き |
| --- | --- |
| `Play()` | 0 から始めます。一時停止中なら続きから動かし、すでに再生中なら何もしません。 |
| `Restart()` | 再生中でも 0 からやり直します。 |
| `Pause()`、`Resume()` | エフェクトの時間を止めて、また進めます。 |
| `Finish()`、`Finish(秒数)`、`Stop()` | 終わらせます。[Finish と Stop](signals-and-lifecycle.md#finish) を参照してください。 |
| `Stop("Hit")` | Signal を送り、終わり方はグラフに任せます。[Signal でエフェクトを終わらせる](signals-and-lifecycle.md#end-with-a-signal) を参照してください。 |

`State` は `Idle`、`Loading`（ソフトライブラリがまだ結び付けられていない状態。`LastError` に名前が出て、
結び付けると始まります）、`Playing`、`Ending`、`Finished`、`Failed`（理由は `LastError`。`Error` イベントでも届きます）のどれかです。
Skeletal Mesh を読むエフェクトは、最初のフレームまで `Loading` です。**Soft Libraries** に設定したアセットが見つからないときは、
そのライブラリの点がないまま再生し、Console に名前が一度だけ出ます。アセットが AssetBundle の中にあるときは、`Play` の前にバンドルを読み込んでください。

プロジェクトのカラースペースはリニアにしてください（**Project Settings → Player → Other Settings → Color Space**）。
LIBERA FX はリニアの色で計算し、ほかのエンジンと色がそろうのはリニアのプロジェクトだけです。
ガンマのプロジェクトでは Unity がガンマで変換と合成をするので、色が変わります
（[エンジンごとの違い](engine-differences.md#notes)）。

LIBERA FX の GPU 用シェーダーをプロジェクトで初めてエディターで使うとき、Unity はそのシェーダーの
すべてのカーネルをコンパイルします。新しいプロジェクトでは、最初のエフェクトに約 1 分、最初の GPU パーティクルに
数分かかり、その間エディターは反応しません。終わるまで待ってください。結果はプロジェクトの `Library` フォルダーに残るので、次からの再生と
最初のプレイヤービルドは同じカーネルを待ちません。`Library` を消すと、次に使うときにもう一度コンパイルします。

### Unreal Engine

ソースプラグインの場合は、コピーした後にプロジェクトの Editor ターゲットをビルドします。
Content Browser でコンパイル済み `.lfxp` パッケージを `ULiberaSpawnableAsset` としてインポートします。
アセットをレベルへドラッグすると、それを再生する **Libera Effect** アクター（`ALiberaEffectActor`）が
置かれます。既存のアクターに **Libera Effect** コンポーネント（`ULiberaEffectComponent`）を追加し、
**Package** に割り当てることもできます。
既定ではコンポーネントが自動再生します。失敗時は `LastError` を確認し、出力は
`OnSignal` と `OnPropertyChanged` で受け取ります。
エフェクトの長さはメートルです。コンポーネントが Unreal の単位と軸に変換します（[単位](engine-differences.md#units)）。

**再生と停止。** `Play` は 0 秒から始めます。一時停止中なら続きから進め、再生中なら何もしません。
`Restart` はいつでも最初からやり直します。`SetPaused` は時間だけを止め、絵は残します
（エンジン全体の一時停止は[その後の発生](cpu-particles.md#births-after-an-engine-pause)）。`Finish` はエフェクトを
自然に終わらせ、`Stop` はすぐに消します（[Finish と Stop](signals-and-lifecycle.md#finish)）。`Stop` に入力 Signal の
名前を渡すと、その Signal を送り、終わり方はエフェクトに任せます。今の状態は `GetState` で分かります。

| 状態 | 意味 |
| --- | --- |
| Idle | まだ始めていないか、止めた後です。 |
| Loading | `Play` を呼びましたが、ソフト参照のライブラリがまだ割り当てられていないか、読み込み中です。Skeletal Mesh を読むエフェクトは、最初のフレームまでこの状態です。そろうと自動で始まります。どのライブラリを待っているかは `LastError` に出ます。割り当てたライブラリを読み込めないときは、その点がないまま再生し、ログに名前が一度だけ出ます。 |
| Playing | 動いています。一時停止中もこの状態です（`IsPaused`）。 |
| Ending | 終わるように言われ、まだ残っているものがあります。 |
| Finished | 自分で、または `Finish` の後に終わりました。 |
| Failed | 始められなかったか、途中で続けられなくなりました。理由は `LastError` と `OnError` に出ます。 |

`SendSignal` や `Finish` へのエフェクトの返事は、呼び出しの中ではなく次のフレームで `OnSignal` に届きます。再生が終わったことは `OnFinished` でわかります（[終わったことを知る](control-from-the-game.md#over)）。

### Godot

**LIBERA FX** プラグインを有効にすると、`res://` 以下の `.lfxp` は `LiberaFxPackage`
リソースとしてインポートされ、パッケージが指す `res://` のリソースもインポート時に解決されます。
`LiberaFxEffect` ノードを追加し、**Package** にパッケージを割り当て、**Autoplay** をオンのままにします。
それ以外のキーは **Mesh Bindings**・**Texture Bindings**・**Material Bindings** で Godot の
リソースに対応付けます。スクリプトからは、同じノードの `play()`、`restart()`、`finish()`（やわらかい終わり方。生きているものは自然に終わります）、
`stop()`（何も残りません）、`paused` を使います。`play()` の戻り値 `0` は読み込みと
[開始ステップ](time-and-determinism.md#start-step) の成功で、時刻 0 のバーストは Unreal や Unity と同じくもう生まれています。

- `get_state()` で今の状態がわかります：`STATE_IDLE`、`STATE_LOADING`、`STATE_PLAYING`、`STATE_ENDING`、
  `STATE_FINISHED`、`STATE_FAILED`。`STATE_FAILED` の理由は `get_gpu_error()` で読めます。
- パッケージのソフトな Point Set ライブラリーがまだ割り当てられていない間は `STATE_LOADING` で、割り当てられると再生が始まります。
- ノードかその親を隠すとエフェクトも隠れます。シミュレーションは進み続けます。
- `reparent()` や、`remove_child()` と `add_child()` で同じフレームのうちに別の親へ移すと、エフェクトはそのまま続きます。グラフは
  [Owner Discontinuity](game-io.md#owner-discontinuity-cuts-switches-teleports) でそれに反応できます。フレームの終わりにノードがツリーに戻っていなければ、エフェクトは止まります。
- エフェクトが送るものは `signal_received` と `property_changed` で受け取ります（[Game I/O](game-io.md)）。クラスの全体はエディターのヘルプ（F1）にあります。

#### 最初の GPU 再生 {#godot-first-gpu-play}

compute シェーダーを使う最初のエフェクトは、グラフィックスドライバーがそのシェーダーを使えるようになるまで待ちます。
Direct3D 12 では Godot がシェーダーを 1 つずつドライバー向けに変換し、待ち時間のほとんどがこの変換です。Vulkan ではわずかです。

- GPU を使うエフェクトの `prewarm()` を、ゲームの読み込み中に呼んでください。この compute シェーダーの待ち時間は、
  読み込み画面の中に収まります。描画用のシェーダーは含みません。
- プラグインは変換したシェーダーを `user://libera_fx/compute_shaders` に残します。次にゲームを起動したときは変換しません。
  プレイヤーの PC での最初の起動と、Godot・プラグインのシェーダー・グラフィックスドライバーを更新したあとの最初の起動では、変換します。
- 30 日間どの起動でも使わなかったファイルは消します。フォルダーに書き込めないときは、エラーを出さずに起動のたびに変換します。
- プロジェクト設定 `libera_fx/runtime/keep_compute_shaders`（最初はオン）をオフにすると、ファイルを使いません。

### エフェクトのテクスチャをアセットにする {#texture-assets}

インポートすると、エフェクトの **Procedural Texture** も、普通のテクスチャとしてエフェクトの隣に作られ、自動でつながります。
`Fire.lfxp` に *Flame* という名前のテクスチャノードがあれば、`Fire_Flame` ができます（Unity と Godot は `.exr` ファイル、Unreal はテクスチャアセット）。
名前を変える、別のフォルダーへ移す、編集する、のどれもできます。すでにプロジェクトにあるエフェクトは、次のインポートのときに作られます。
Unity は、プラグインを更新すると、すべての `.lfxp` をインポートし直します。

| したこと | 次のインポートの動作 |
| --- | --- |
| テクスチャを変えて、エフェクトを書き出し直した | 同じテクスチャに新しい絵を書きます。テクスチャの設定は変わりません |
| テクスチャを編集した | 編集した絵を残し、それを使います。エフェクトの新しい絵にするには、テクスチャを削除して **Make Again**（作り直す）を選びます |
| エンジンの中で移動した、名前を変えた | そのテクスチャを使い続けます。二つ目は作りません |
| LIBERA FX でノードの名前を変えた | テクスチャも、その名前も、そのままです |
| テクスチャを削除した | 作り直しません。エフェクトは中に持っている絵で再生します。**Make Again** か **Forget**（今後知らせない）を選ぶまで、インポートのたびに警告します |
| 自分のテクスチャを差し替えに設定した | いつもそれを使います |

| | Unity | Unreal | Godot |
| --- | --- | --- | --- |
| エフェクトと一緒にコミットするもの | `.lfxp` の `.meta` | エフェクトのアセット | `Fire.lfxp.assets.tres` |
| プロジェクトの設定 | **Project Settings → LIBERA FX Import** | **Project Settings → Plugins → LIBERA FX Import** | **Project Settings → Libera Fx → Import → Keep Textures And Materials Inside** |
| 一つのエフェクトの設定 | `.lfxp` のインポート設定の **Textures And Materials** | エフェクトのアセットの詳細の **Textures And Materials** | インポートドックの **Place** |
| 差し替え | インポート設定の **Texture Assets → Replacement** | 詳細の **Texture Assets → Replacement** | インポートドックの **Replace …** |
| Make Again、Forget | インポート設定のボタン | 詳細のボタン | インポートドックの **Missing Files** を *Make again* か *Leave out* にする |

**Godot が「Fire.lfxp を管理するファイルが壊れています。作り直しますか？」と聞くのは**、`.assets.tres` を読めないときです。
多くの場合、マージの衝突が原因です。バージョン管理に正しいファイルが残っているなら **あとで** を選び、元に戻してからエフェクトをインポートし直してください。
残っていなければ **作り直す** を選びます。エフェクトのライブラリとテクスチャを、移動したものも含めてプロジェクトの中から探し、そのまま使います。何も削除せず、編集したテクスチャもそのまま残します。
どちらが正しいか決められないファイルが 2 つあるときは、両方の名前を示して、何も変更しません。不要なほうを削除してから、エフェクトをインポートし直してください。

プロジェクトの設定は、これから作るテクスチャをエフェクトの中に残します。すでに作ったものは、つながったままです。
一つのエフェクトの設定は、そのエフェクトのテクスチャ全部に効きます。

今のところ、アセットになるのはテクスチャだけです。設定の名前にはマテリアルも入っていますが、Procedural Material はまだエフェクトの中に残ります。

次のテクスチャは、いつもエフェクトの中に残ります。

- 時間で変わるテクスチャと、値が配線されているテクスチャ。
- 一度も保存していないプロジェクトから書き出したエフェクトのテクスチャ。保存してから書き出し直してください。
- ビルドマシンなど、ウィンドウなしでインポートしたエフェクトの、新しいテクスチャ。
- Unity で、`.meta` がバージョン管理でロックされているエフェクトの、新しいテクスチャ。チェックアウトしてからインポートし直してください。

### エフェクトを所有者の位置に置く {#place-the-effect-at-its-owner}

どのエンジンも、更新の前にエフェクトの **親の行列**（Owner Matrix）を書き込みます。
Unreal は Libera Effect コンポーネント自身（アクターのルートか、コンポーネント・ソケット・ボーンに
付いているとき。実行時に作って付けていないときはアクターのルートコンポーネント）、Unity はコンポーネントの Transform、
Godot はプレイヤーに最も近い祖先の `Node3D` の変換を使います。それ以外に所有者の位置へ
置かれることはなく、Emitter 行列や描画行列をつながないとワールド原点です。
所有者に追従させるには、グラフで親の行列をつなぎます
（[エフェクトをワールドに置く](authoring.md#world-placement)を参照）。
`SetOwnerMatrix`（Unity・Unreal）と `set_owner_matrix`（Godot）で値を上書きできます。

キャラクターのボーンやソケットに追従させるには、そのボーンを所有者にします。Unreal の
Libera Effect は、エンジン標準のエフェクトのコンポーネントと同じシーンコンポーネントです。
ソケット名かボーン名を指定して、スケルタルメッシュに付けます（Blueprint のコンポーネント一覧で
メッシュの上にドラッグして Parent Socket を選ぶ、C++ の Setup Attachment、または実行時に
相対位置と回転も指定できる **Spawn Libera Effect Attached**）。Libera Effect を持つアクターごと
付ける（Attach Actor To Component）方法も使えます。Unity では、
エフェクトの GameObject をボーンの Transform の子にします。Godot では、プレイヤーを
`BoneAttachment3D` の下に置きます。親の行列を描画行列につなぐと、エフェクトは毎フレーム、
ボーンの位置と回転、キャラクターのスケールに追従します。Emitter 行列につなぐと、新しい
パーティクルはボーンの位置から出て、そのあとは自分の軌跡を保ちます。どのエンジンも、動いて
回り、スケールの変わるキャラクターでこれを確かめています（`Libera.Runtime.EngineContent.SocketAttach` と
`SocketAttachDirect`、
`LiberaEngineContentAttachVerification`、`engine_content_attach_smoke`）。

Unreal では、利用者が触る Libera Effect そのものをシーンコンポーネントにしました（#209）。
「付けられる版」を別に足すのではなく、覚えるコンポーネントは一つで、エンジン標準のエフェクトの
コンポーネントと同じ置き方ができます。実際の処理を行う内部の Spawnable コンポーネントは
アクターコンポーネントのままで、自分を再生する Libera Effect から所有者を受け取ります。
実行時に作って付けていない Libera Effect はこれまでどおりアクターのルートを使うので、
既存のレベルや Blueprint はそのまま動きます。

最初の親の行列はエフェクトの原点も決めます。エフェクト内の位置はすべて開始時の所有者の
位置からの相対値で、エンジンは描画するときに倍精度でその原点を足し戻します。ワールド原点
から遠いエフェクトも原点と同じ結果になります。原点を自分で選ぶには、再生前に
`SetEffectOrigin`（Unreal・Unity）または `set_effect_origin`（Godot）を呼びます。
[広いワールドと長時間プレイ](large-worlds.md) を見てください。

### Field・物理・エンジンのメッシュ

- **ゲーム内の World Field:** **Libera Field Source**・**Libera Field Receiver** の
  コンポーネント（Unity では `LiberaFxFieldSource` と `LiberaFxFieldReceiver`）とノード（Godot）で、ゲームの形を World Field に入れたり、
  Field を読み返したりできます。Field はエンジンの剛体（`Rigidbody` / `RigidBody3D`）を押すこともできます。
  [ゲーム側からの Field](fields.md#fields-from-the-game)を参照してください。
- **Actor Field:** Field Source はボーンごとに形を置き（Unreal `Bones`：付けた親のボーンかソケット。Unity `bones`：Transform。
  Godot `bones` と `skeleton`）、読む側の押す強さを掛け（`Strength`）、エフェクトが **Channels** として読む 4 つの値を送り（`Channels` / `channels`）、
  指定したエフェクトから見えなくし（`IgnoredEffects` / `ignoredEffects` / `ignored_effects`。Unreal の Blueprint からは `SetEffectIgnored`）、オフにできます（`bEnabled`、Unity はコンポーネントの有効チェック、
  Godot `enabled`）。まわりを回る（Around）は Transform の上向きの軸のまわりを回ります。
  [Actor Field](fields.md#actor-field-characters-that-push-effects)を参照してください。
- **シーン深度（Scene depth）:** Unity は `LiberaFxSceneDepth.Capture(camera)` で深度を渡し、Godot は現在のカメラの Compositor（Forward+ / Mobile）に `LiberaSceneDepthEffect` を追加し、Unreal はディファードレンダリングのベースパス後に深度を取得します。 CPU パーティクルが **シーンの深度に衝突** を使うと、各エンジンは小さなコピー（1 辺 256 テクセルまで。1〜2 フレーム遅れ）も読み戻し、共有のエフェクトワールドが進む前に渡します。独自エンジンでは `libera_effect_world_set_scene_depth` で自分の画像を渡します（視線方向のホスト単位のリニア深度。0 行目が上、0 は何も描かれていない所、1 辺 1024 まで。カメラは行優先の行列で、列が Right・Up・Forward・Position。`p00` と `p11` は投影行列の [0][0] と [1][1] で、Orthographic のカメラでは両方とも負にします）。`libera_spawnable_host_uses_scene_depth` で、それを必要とするエフェクトがあるかどうかがわかります。
- **エンジンのメッシュ・スプライン・点配列を Point Set に:**
  - **Engine Mesh**・**Skeletal Mesh** の Point Set は再生時にエンジンから渡されます。ビルド済みゲームで CPU からメッシュを読めない場合は、エディター側で事前にベイクします（Unreal はコンポーネントの **Bake Point Set Meshes**、Unity はバインディングアセットに保存）。
  - **Point Texture** のエンジンのテクスチャはメッシュと同じように割り当て（Godot は `set_texture_binding`）、再生時に RGBA8 で 1 回送ります。Unreal はコピーをコンポーネントに持ちます（**Point Set Texture Bakes**。エディターでの再生と **Bake Point Set Meshes** で埋まります）。Unity は読み取り可能なテクスチャを直接読み、それ以外はエディターでバインディングアセットに焼き込みます。
  - **スプライン:** Unity は `com.unity.splines` を、Godot は `Path3D` を `set_point_set_splines(slot, [path, …])` で渡します。
  - **動的な点群:** Unreal / Unity では `SetPointSetPoints(Slot, Positions, Colors)`、Godot では `set_point_set_points(slot, positions, colors)` を呼び出します。
  - <a id="bone-slots"></a>**ボーンとソケット**（[リストの意味](point-sets.md#bones-and-sockets)）: エフェクトは自分のリストを持てます。スロットに別のリストを使うときは、置いたエフェクトの上で、またはコードから指定します。再生中にも変えられます。点は同じフレームのポーズです。
    - **Unreal:** コンポーネントの **Bone Slots**、または `SetBoneSlot(Slot, Bones, Skeleton)`。名前はボーンとソケットです。Skeleton がなければ、エフェクトを付けたスケルタルメッシュ、それもなければアクターにただ 1 つあるものを使います。エフェクトはそのメッシュの後に Tick します。
    - **Unity:** `LiberaFxEffect` の **Bone Slots**、または `SetBoneSlot(slot, bones, skeleton)`。名前はキャラクターの Transform です。`skeleton` は Skinned Mesh Renderer か、ボーンの上の Transform です。なければ、エフェクトを置いたキャラクターを使います。*Optimize Game Objects* では、公開した Transform だけが見つかります。
    - **Godot:** `bone_slots`（例: `{"Bones": "hand_l, hand_r"}`）、または `set_bone_slot(slot, bones, skeleton)`。名前は `Skeleton3D` のボーンと、その下の `Node3D` です。同じ名前なら、ボーンになります。スケルトンがなければ、エフェクトの上にあるもの、それもなければ親の下にただ 1 つあるものを使います。
    - スケルトンがいくつもあって名前がないときは、スロットは空のままで、警告に一覧が出ます。
    - 独自のエンジンは、リストかスケルトンが変わったときに `libera_spawnable_host_set_point_set_bones` を、毎ステップの前に `libera_spawnable_host_set_point_set_bone_pose` を呼びます。エフェクトが持つスロットとリストは `libera_spawnable_host_point_set_bone_slots` で分かります。`libera_spawnable_host_point_set_bone_turns` が 1 を返すときは、エフェクトがボーンの回転量を読んでいます。そのときは、今のボーンの行列と基本ポーズの行列も、ポーズと一緒に渡します。点の速度のためにエンジンが渡すものは、フレーム入力に入れるオーナーの Transform だけです。
- **名前付きカメラと Godot の Direct Draw バインド:** 名前付きカメラの行列は `SetCameraView`（Unreal / Unity）または `set_camera_view`（Godot）で渡します。割り当てたカメラは、その[描画ビュー](render-graph.md#render-view)も描きます。Godot で Direct Draw のメッシュ・テクスチャを手動バインドする場合は `set_mesh_binding` / `set_texture_binding` を使用します（Godot の `USAGE.txt` 参照）。

<a id="shared-point-sources"></a>

### 共有の Point Set とパッケージの依存関係

- **共有名で点を出す**（[共有名](point-sets.md#shared-points)）：点を持つオブジェクトに **Libera Point Source** を付けます。
  - **Unreal** `ULiberaPointSourceComponent`：`SharedName`、`Sockets`（親のソケット）、`LocalPoints`、`bIncludeChildComponents`、`WorldPoints`、`Attributes`。Blueprint の関数は `SetWorldPoints`、`SetPointAttribute`、`Publish`、`Unpublish`、`GetPublishedPoints` と、static の `GetSharedPointStats`、`GetUnpublishedSharedPointNames` です。
  - **Unity** `LiberaFxPointSource`：`sharedName`、`points`（Transform）、`localPoints`、`includeChildren`、`attributes`。メソッドは `SetWorldPoints`、`SetPointAttribute`、`Publish`、`Unpublish`、`GetPublishedPoints` と、static の `GetSharedPointStats`、`GetUnpublishedSharedPointNames` です。
  - **Godot** の `LiberaPointSource` ノード：`shared_name`、`points`（NodePath）、`local_points`、`include_children`。メソッドは `set_world_points`、`set_point_attribute`、`publish`、`unpublish`、`get_published_points`、`get_shared_point_stats(name)`、`get_unpublished_shared_point_names()` です。
  - ソースはエンジンの単位と軸のまま毎フレーム出し、位置は Libera が 1 回だけ変換します。無効にしたり消したりすると名前から抜けます。1 つの名前に複数のソースがあれば、それぞれが別の出し手です。
  - 属性 Normal・Velocity・Rotation・Radius も、エンジンの軸と単位のまま渡してください。[この名前の属性](point-sets.md#shared-points)は LIBERA FX が変換し、ほかの名前は送られたまま届きます。回転は x, y, z, w の順のクォータニオンです。Godot の `set_point_attribute` は `Quaternion` も受け取ります。
  - 独自エンジンは、`libera_effect_world_set_shared_points`、`libera_effect_world_remove_shared_point_publisher`、`libera_effect_world_set_shared_point_schema`、`libera_effect_world_shared_point_stats` を、所有スレッドで進める合間に呼びます。今はない点の場所を残すには、予約済みの属性 `Alive` をその点だけ 0（ほかは 1）で送ります。
- **宙ぶらりんの読み取り**：エフェクトが読んでいるのに、誰も出していない共有名です。各エンジンは 1 秒に 2 回確かめ、1 秒続いた名前について警告を 1 回だけ出します。独自エンジンは `libera_effect_world_dangling_shared_reads` と `libera_effect_world_dangling_shared_read` で一覧を読みます。
- **読み込み時の依存の一覧**：どのパッケージにも、埋め込んだエフェクト、必要なリソース、読む・出すチャンネルの一覧が入っています。`libera_package_read_info`（`dependencyCount`）と `libera_package_read_dependency` で読みます。
- **ハードの依存**：各エンジンは一覧のハードの依存を確かめ、満たせないものごとに警告を出します。エンジン向けに書き出したパッケージは、各リソースをそのエンジンのアセット（オブジェクトパス、GUID:ローカル ID、`res://` パス）で名指しします。
  - プロジェクトになく、置き換えもないリソースを報告します。
  - 表示名でしか名指しされていないリソースも報告します。このエンジンのアセットがないので、エディターで結び付けてから、このエンジン向けに書き出し直してください。
  - 埋め込んだエフェクトはパッケージの中にあるので、いつもそろっています。
  - Unreal は、アセットを読み込んだときと新しいバイト列を受け取ったときに一覧をログに出し（`LogLiberaDependencies`）、問題ごとに警告します。`ULiberaSpawnableAsset::CheckDependencies(Problems)`（Blueprint からも）で問題の一覧を取れます。
  - Unity はインポート時に一覧をログに出して警告します。開発用ビルドのプレイヤーは、アセットを読み込んだときに両方を行います。プレイヤーは、インポートが解決した結び付け（Unity 自身の参照）を確かめます。`LiberaFxPackage.ReadDependencies(bytes)` で一覧を、`LiberaFxEffectAsset.CheckDependencies()` で問題を取れます。
  - Godot は、パッケージを最初に再生したときに一覧を出して警告します。`LiberaFxEffect.check_package_dependencies(bytes)`（static）で問題を取れます。
  - 依存を確かめるために何かを読み込むことはありません。読み込みはエンジンに任せます。
- **エフェクトをまたぐ順番**：どのエフェクトも、フレームの始めの共有ワールドを読みます。エフェクトを進める順番で読む内容が変わることはなく、2 つのフレームの間に出した点は、次のフレームですべての読み手に届きます。

<a id="prepared-playback"></a>

## 再生領域の事前確保と共有実行

SDK はロード中にエフェクトの再生領域を確保し、再利用できます。
独立した複数のエフェクトは、1 つの共有エフェクトワールドにまとめて、ゲームのスレッドで進めます（#251）。
LIBERA FX が自分でスレッドを作ることはありません。
描画やエンジンのコールバックは、それぞれのエンジンスレッドの境界で処理します。

| エンジン | LIBERA FX が使うスレッド |
| --- | --- |
| Unreal | `ParallelFor` 経由でタスクグラフを使います。コンソール変数 `libera.Threads.Lanes`：0 で自動（タスクグラフのワーカー数 + 1、最大 16）、1 で 1 スレッド。 |
| Unity | `LiberaFxWorkerThreads.WorkerCount` 本のマネージドスレッド（名前は「LiberaFX Worker n」）を使います。既定はプロセッサ数 - 1（最大 7）で、0 なら 1 スレッドです。最初のエフェクトを再生する前に設定してください。スレッドは終了時とドメインのリロード前に止まります。 |
| Godot | WorkerThreadPool を使います。プロジェクト設定 > Libera Fx > Threads > Lanes：0 で自動（プロセッサ数、最大 16）、1 で 1 スレッド。 |

**Unreal：描画への受け渡しと非同期の advance（#256）。** 共有の advance のあと、エンジンのオブジェクトを使わない描画データ（CPU スプライトの描画ごとの粒を GPU スプライトの処理向けに詰めたもの、その範囲、Procedural Material の値）を、同じスレッドですべてのエフェクトの分まとめて読みます。ゲームスレッドは、それを描画に渡すだけです。1 つの大きな描画（粒の多い 1 つのエフェクト。たとえば Point Source の点ごとに噴水を描くエフェクト）も、8,192 粒ずつに分けて同じスレッドで読んで詰めるので、1 つのスレッドに残りません（#266）。1 つの Spawnable Group のたくさんのインスタンス（ランチャーのヒット。それぞれが小さなパーティクルのシステムを持ちます）も、インスタンスを何個かずつまとめて同じスレッドで進めます（#264）。それぞれが自分の時間と速さを持つので、時間の速さが違うエフェクトもまとめから外れません。スレッドの数が違っても結果は同じビットです。`libera.Threads.PrepareRender 0` にすると、ゲームスレッドで 1 つずつ読みます。ゲームのワールドでは、advance そのものもタスクで動きます（`libera.Threads.AsyncAdvance`、既定 1）。`TG_PostUpdateWork` の初めに始まります。それより後にティックするエフェクトがあるときは、アクターのティックのあとに始まります。ゲームスレッドは、フレームを描画に渡す直前にだけその終わりを待つので、結果は同じフレームのうちにそろいます。その間に Libera のコンポーネント、Point Source、Field のコンポーネントを呼ぶと、先に advance の終わりを待ちます。そのため、再生中のエフェクトには `TG_PostUpdateWork` 以降で触らず、それより前のティックグループで触ってください。advance が始まったあとにゲームが設定した値は、次のフレームから効きます。コールバックをゲームスレッドで動かす必要のあるエフェクトがあるフレームは、ゲームスレッドで進めます。

**Unreal：描画のまとめ（#265）。** 同じワールドの別々のエフェクトが GPU スプライトの処理で描く CPU スプライトは、まとまりごとに 1 つのエンジンのプリミティブと 1 回の GPU の処理を共有します。生きているパーティクルが 1 個ずつなら、同じテンプレートのエフェクト 500 個の描画スレッドと GPU の時間は、1 個のときとほぼ変わりません。まとまるのは、同じカード（同じコンパイル済み Render Graph、並べ替え、スプライトのタイムライン）を、同じメッシュ、同じマテリアルとパラメーターの値、同じ座標の基準、同じ描画順で、互いに 1 km の中で描くエフェクトです。それ以外はまとまりの中でもエフェクトごとです：位置、Draw Matrix、Draw scale、ビュー、品質ティア、範囲、表示、時間の速さ（時間の伸び縮みが違うエフェクトもまとまります）。まとまりの中のエフェクトは遠いものから描き、Sort Mode のある粒はまとめて並べ替えます。現在まとまるのは GPU スプライトの経路で描く CPU スプライトのカードです。ほかのレンダラーやケースはまだそれぞれ自分のプリミティブで描き、順にまとまるように広げています。`libera.Render.BatchDraws 0` にすると、エフェクトごとに描きます。

| エンジン | ロード中の準備 | 準備前に設定する項目 |
| --- | --- | --- |
| Unity | シーンに設定済みのエフェクトは `Awake` で準備。動的に割り当てる場合は `Prewarm()` を呼びます。シェーダーは、読み込み画面で `LiberaFxPrewarm.Start` を使って先にコンパイルします（[方法](#first-show)）。 | `LiberaFxEffect` コンポーネントの `usePreparedHosts`、`preparedHostCapacity`、`preparationWorkers`。 |
| Unreal | ゲームの読み込み中に、Libera Effect コンポーネントの `Prewarm` を呼びます。呼ばない場合、再生に使うメモリの作成は、最初に再生するときに行います。シェーダーの準備はしません（[くわしく](#first-show)）。 | `Libera Runtime\|Performance` の **Use Prepared Hosts**、**Prepared Host Capacity**、**Preparation Workers**。 |
| Godot | シーンツリー内の `LiberaFxEffect` に **Package** を割り当てて `prewarm(capacity, workers)` を呼びます。 | `play()` より前に同時再生数を予約します。通常の処理は共有実行します。GPU パーティクルと、CPU のスプライト・モデルが使う compute シェーダーもここで作り、すべてのエフェクトで共有します。呼ばないと最初の `play()` で作るため、その間ゲームが待ちます。Direct3D 12 では、GPU を使うエフェクトについてゲームの読み込み中に呼んでください（[理由](#godot-first-gpu-play)）。 |

エフェクトの読み込みは、準備しなくてかまいません。ゲームでは、エンジンがアセットをロードした時に、別のスレッドが読み込みます。
エディターでは、最初に再生する時に読み込みます。

ここでの容量は、パーティクル数ではなく**エフェクトの同時再生数**です。

ゲームのすべてのエフェクトは、World Field とポイントを共有し、バジェットに数えられます。風を受けたくないエフェクトは、Field を読まないか、別のタグの Field を読みます。

- **開始時:** 同じパッケージ・設定のプールごとに、ロード中に **16 個**の再生領域を準備します
  (準備ワーカー数は 4)。旧既定値 256 で保存されたコンポーネントはその値のままなので、
  メモリを節約するには値を下げてください。
- **拡張:** プールの空きが少なくなると、同じ数の追加分をバックグラウンドのワーカーで準備し、
  所有スレッドが次の取得時に取り込みます。追加分の準備が終わる前にすべて使用中になった場合は、
  その取得で追加分を準備するため、そのフレームの時間がかかります
  (小さなスプライトのエフェクトで 1 個あたり約 10〜30 µs)。
  これを避けるには、想定する数をロード時に準備してください。
- **上限:** 1 つのプールは最大 **1024 個**まで拡張します(プラットフォームプロファイルの
  `preparedHostPool` で変更)。ゲーム内の全プールの合計は、プロファイルの
  `preparedPoolMemoryMiB` 以内に収めます([スケーラビリティ](scalability.md))。
- **エフェクトの種類:** プールは、同じ設定のエフェクト 1 種類につき 1 個です。個数に上限はなく、メモリの予算だけが上限です。
  予算に収まらないエフェクトは通常のホストで再生し、警告を 1 回出します。
- **プールの寿命:** プールは、ロードされたエフェクトのアセット(`ULiberaSpawnableAsset`、`LiberaFxEffectAsset`、Godot では
  パッケージのリソース)のものです。アセットが参照されている間は、レベルやシーンを切り替えても残ります。エンジンが
  アセットをアンロードしたとき、またはアセットのパッケージが別のものになったときに、なくなります。ゲームの間ずっと
  準備したままにするには、アセットへの参照を持ち続けてください。再生中のエフェクトは、終わるまで自分の再生領域を使い続けます。
  エディターで再生を終えると、すべてのプールがなくなります。次の再生は、プールが何もない状態から始まります。
  エフェクトから作られたモデル、画像、マテリアルは、ロード中のアセットに残り、次の再生の開始を速くします。
  そのため、エフェクトを初めて使うときの時間は、パッケージ化したゲームで測ってください。
- **複数のワールド:** 1 つのプロセスにあるワールド(1 つのエディターで動かすサーバーとクライアントなど)は、プールを共有します。
  統計は全ワールドの合計です。あるワールドで Trim を呼んでも、解放されるのは空いている再生領域だけで、別のワールドで再生中のものは解放されません。
- **枯渇時:** 上限または予算に達すると、プールはその再生を `exhausted` に数え、
  新しいホストは準備しません。コンポーネントは、何も準備していないときと同じように、
  通常の(準備なしの)ホストで再生します。
- 使用中の再生を終了してから、その容量を再利用してください。
  再利用時は時刻、入力、行列、パーティクルの識別情報、イベントがリセットされるため、
  新しい再生に必要な値を改めて設定します。返却したホストは準備済みのまま残り、
  次の再生で再利用します。
- **縮小:** プールは自動では縮小しません。ボス戦やカットシーンなどで一時的に増えたあとは、
  ロード画面やレベルの切り替えで **Trim** を呼んでください。待機中のホストを各プールの
  最初の数(または指定した数)まで解放します。再生中のエフェクトには触れず、メモリは
  バックグラウンドのスレッドで返します。必要になればプールはまた拡張します。
  自動で縮小するには、プロファイルの `preparedPoolIdleTrimSeconds` を設定します。
  使用中の数が最初の数以下のまま、その秒数が経つと、プールは増えた分を解放します。
  解放と再拡張はフレームの時間を使うため、既定では無効です。代わりにピークの統計
  (`peakHosts`、`peakActive`)を見て、最初の数を決めるのがおすすめです。
- **パーティクルのメモリ:** 準備済みホストは、エフェクト自身の CPU パーティクルの
  **パーティクル上限**分のメモリを最初から持つため、再生中のフレームでパーティクル用の
  確保をしません。通常のホストはパーティクルの発生に合わせて増やします。準備済みホストを
  小さくするには、システムのパーティクル上限を下げてください。

ワールドのプールは次の方法で確認・縮小できます。

| エンジン | プールの統計 | Trim |
| --- | --- | --- |
| Unreal | `GetPreparedPoolStatistics`(Blueprint。Libera Prepared Pool Library または Libera Effect コンポーネント)。`stat LiberaFX` に準備済みホスト数、待機中のホスト数、KiB、拒否した取得の数を表示します。 | `TrimPreparedPools(Keep)`(Blueprint、Libera Prepared Pool Library) |
| Unity | `LiberaFxPreparedPools.Statistics` | `LiberaFxPreparedPools.Trim(keep)` |
| Godot | `LiberaFxEffect` の `get_prepared_pool_statistics()`(Dictionary) | `LiberaFxEffect` の `trim_prepared_pools(keep)` |
| C ABI | `libera_prepared_cache_stats`、`libera_prepared_cache_set_limits`(`liberafx/Playback.h`)。単一のプールは `libera_spawnable_host_pool_stats`。 | `libera_prepared_cache_trim`。自動の縮小は `libera_prepared_cache_set_idle_trim` と、毎フレームの `libera_prepared_cache_update` |

統計には、解放したホストの数と、同時に準備した・使用したホストの最大数
(`trimmed`、`peakHosts`、`peakActive`)も含まれます。

バイト数は準備済みホストのランタイムによる推定値で、ホスト間で共有するパッケージのバイト数は含みません。

<a id="many-small-effects"></a>

#### その PC で初めて出すとき {#first-show}

グラフィックスドライバーは、シェーダーを初めて使うときにコンパイルし、結果をディスクに残します。そのため、ある PC でゲームを
初めて起動したときは、エフェクトが初めて出る瞬間にゲームが止まることがあります。ドライバーやゲームのシェーダーを更新したあとも同じです。
再生領域を先に準備しても、この停止はなくなりません。

- **Unity：** `LiberaFxPrewarm.Start` を使うと、読み込み画面の中で先にコンパイルできます（下記）。ビルドしたゲームを 1 台の PC で
  測りました（Direct3D 11 と 12）。使わない場合、初めて出すときのいちばん長いフレームは 1〜8.5 秒でした。使ったあとは、
  2 回目以降の起動と同じ滑らかさでした。
- **Godot：** `prewarm()` が compute シェーダーを先に作ります。そのあとに残る停止の長さは、ゲームを一度も起動していない PC では、まだ測っていません。
- **Unreal：** まだ測っていません。

Godot と Unreal では、読み込み画面の裏で、それぞれのエフェクトを一度再生してください。ゲームと同じ描画設定のカメラに映る場所に置きます。

Unity では、そのレベルで使うエフェクト全部と、それを映すカメラを読み込み画面で渡します。

```csharp
IEnumerator Load(LiberaFxEffect[] effects, Camera gameCamera)
{
    var prewarm = LiberaFxPrewarm.Start(effects, gameCamera);
    while (!prewarm.IsDone)
    {
        progressBar.value = prewarm.Progress; // エフェクト prewarm.All 個のうち prewarm.Done 個が完了
        yield return null;
    }
    if (prewarm.Error != null) Debug.LogWarning(prewarm.Error);
}
```

- エフェクトは、シーンの中のコンポーネントでも、プレハブのコンポーネントでもかまいません。アセットの割り当てが必要です。
- 1 フレームに 1 つずつ compute シェーダーをコンパイルし、そのあと、それぞれのエフェクトを見えない小さな画像に一瞬だけ再生します。
  この再生はゲームに何も伝えません。Signal、音、ゲームタグ、ライト、ポストプロセスの値、World Field のどれも外に出ません。
  Signal を待つものも含めて、すべてのシステムと Spawnable Group を一度表示します。
- 読み込み画面は、作業と作業の間で動き、ドライバーが 1 つのシェーダーをコンパイルしている間は止まります。
  いちばん大きいのは GPU パーティクルを計算するシェーダーで、測った PC では 1.4〜7 秒かかりました。
- ドライバーの仕事は、描き込む画像の形式（HDR、アンチエイリアス）でも変わります。設定の違うカメラを渡すと、初めて出すときに短い停止が残ることがあります。
  カメラを渡さないと、メインカメラを使います（無効にしてあっても使います）。
- シーンのフォグとライトでも変わります。フォグは、そのときのアクティブなシーンの設定を使います。ステージにフォグがある場合は、
  読み込み画面でも同じ `RenderSettings.fog` と `fogMode` を設定してください。影を落とすライトがシーンにない場合は、エフェクトが落とす影と受ける影のために、
  太陽のライトを付けた描画も 1 回行います。スポットライトとポイントライトの影は準備しません。
- この再生は、1 ステップごとにグラフィックスカードの処理を待ちます。そのため、ゲームが自分で頼んだ `AsyncGPUReadback` の結果が、
  いつもより早く届くことがあります。
- **進み具合を表示しない場合：** 読み込み画面のコルーチンに 1 行書くだけです。`yield return LiberaFxPrewarm.Start(effects, gameCamera);`
- **読み込み画面がない場合：** ゲームの開始時、最初のシーンにあるスクリプトの `Start()` で呼びます。`LiberaFxPrewarm.Start(effects, gameCamera);`
  そのゲームを初めて動かす PC では、起動のすぐあとに画面が数秒止まります。読み込み画面で呼ぶほうをおすすめします。
- コンポーネントの `Prewarm()` は再生の準備だけをします。シェーダーはコンパイルしません。
- **準備し忘れたエフェクト**も、そのまま再生されます。開発ビルドでは、そのアセットについて警告が1回だけ出ます。
- **含まないもの：** 遠くにあるときや別の品質段階でだけ描くものと、ポストプロセスのマテリアル。
- **確認した範囲：** 付属のサンプルすべてを、Direct3D 12・Mono でビルドしたゲームで、ビルトインパイプラインと URP の両方で再生しました。
  Unity が報告するシェーダーの処理を見るかぎり、初めて出すときに残るコンパイルはありませんでした。Direct3D 11 と IL2CPP では、まだ全サンプルを試していません。

### 小さなエフェクトを大量に出す(弾、ヒット、取得物)

弾 1 発ごとに 1 つのエフェクトを出す方法に対応しており、最も簡単なパターンです。

1. **弾ごとに 1 エフェクト。** 弾に小さなパッケージ(例: Direct Draw のスプライトカード 1 枚)を
   持つ Libera Effect コンポーネントを付けます。画面に出る想定数をロード時に準備します。
   Direct Draw スプライト 1 枚のエフェクトのランタイムでの実測値(Release、9950X、描画なし):
   再生 1 つあたり約 21 KB、1,000 個までは 1 フレームあたり 0.5〜1.3 µs、
   10,000 個では 2.7〜3.3 µs、取得と返却でのメモリ確保なし。
   現在は再生ごとにそのコンポーネントが描画するため([描画のまとめ](#draw-batching))、
   描画数は再生数に比例して増えます。
2. **弾を 1 つのエフェクトのパーティクルにする。** 1 つのエフェクトが武器やレベルの弾をすべて持ち、
   Game IO から弾ごとにパーティクルを出します。1 回の更新とカードごとに 1 回の描画で
   すべての弾を処理するため、数千発ではこちらが軽くなります。
   パーティクルはエフェクト内の別の部品へイベントを送れます（[Event Points](point-sets.md#event-points)）が、パーティクルからゲームへのイベントはないため、衝突判定はゲーム側に残します。

数が数百程度、または弾ごとに個別のエフェクトが必要なら 1、密な弾幕なら 2 を選びます。

<a id="draw-batching"></a>

### 描画のまとめ

1 つの共有エフェクトワールドの別々のエフェクトが GPU スプライトの処理で描く CPU スプライトのカードは、
3 つのエンジンともまとめて描きます（#265）。同じカード（同じコンパイル済み Render Graph、並べ替え、
スプライトのタイムライン）を、同じメッシュ、同じマテリアルとパラメーターの値、同じ座標の基準、
同じ描画順で、互いに 1 km の中で描くエフェクトは、1 つのエンジンの描画（Unreal はプリミティブ 1 つ、
Unity は間接描画 1 回、Godot は MultiMesh 1 つ）と 1 回の GPU の処理を共有します。
まとまりの中でも、位置、Draw Matrix、Draw scale、ビュー、品質ティア、範囲、表示は
エフェクトごとで、エフェクトは遠いものから描きます。絵は、エフェクトごとに描いたときと同じです。
始めた時刻や速さが違うエフェクトもまとまります。Procedural Material が Time を読むとき（スクロールするテクスチャなど）も
同じで、それぞれが自分の時間のまま描かれます（#300）。
Godot と Unity では、まとめる相手のいないエフェクトは自分で描きます（1 つだけのまとまりは、ふつうの描画より
コストがかかるため）。新しいエフェクトは最初のフレームだけ自分で描き、次のフレームからまとまりに入ります。
ワールドにエフェクトが 1 つしかないときは、まとめる処理は何もしません。
Unreal と Unity では、CPU パーティクルのモデルも、メッシュと各スロットのマテリアルが同じなら、まとめて描きます。
半透明で Sort を使うモデルと Procedural Model は、エフェクトごとに描きます。
ほかのレンダラー（CPU の経路、Godot のモデル、リボン、デカール、GPU パーティクル）は、まだエフェクトごとに送ります。
Unreal はコンポーネントごと・描画バッチごとにインスタンスメッシュ 1 つ、Unity はコンポーネントごと・
レンダラーごとに 1 回の送信、Godot はプレイヤーごと・レンダラーごとに MultiMesh 1 つです。
Godot の Compatibility レンダラーには GPU スプライトの処理がないので、まとめません。

エフェクトごとに描くには、Unreal は `libera.Render.BatchDraws 0`、Godot はプロジェクト設定
`libera_fx/render/batch_draws` を false、Unity は環境変数 `LIBERAFX_BATCH_DRAWS=0` にします。

Spawnable のネストと[Procedural Mesh の放出](cpu-particles.md)にも対応します。
親子の Signal と終了処理の順序は、同じホスト内で保ちます。
メモリは各テンプレートの子の最大数にも応じて増えます。
変形メッシュの更新や階層のルーティングでは、再生中にメモリを確保する場合があります。
事前確保は、すべてのフレームで確保がゼロになるという意味ではありません。
エンジンのメッシュ、テクスチャ、マテリアルの通常の準備も必要です。

<a id="preallocate-fluid-grids"></a>

### 流体の格子を事前に確保する

Fluid 2D と Fluid 3D の格子は、再生中の流体ごとに持ちます。準備しないと、
エフェクトを最初に再生したときに作られ、大きな格子ではそのフレームが止まることがあります。
流体を含むパッケージは、ロード中に事前確保してください。

| エンジン | 事前確保 | 待機中の格子を解放する・数値を読む |
| --- | --- | --- |
| Unreal | `ULiberaFluidPoolLibrary::PrewarmFluids(Package, Copies)`（Blueprint からも呼べます） | `TrimFluidPool()`、`GetFluidPoolStatistics()` |
| Unity | `LiberaFxFluidPool.Prewarm(asset, copies)` | `LiberaFxFluidPool.Trim()`、`LiberaFxFluidPool.Statistics` |
| Godot | `LiberaFxFluidPool.prewarm(package_bytes, copies)` | `LiberaFxFluidPool.trim()`、`LiberaFxFluidPool.statistics()` |

- 事前確保では、パッケージ内のすべての Fluid 2D・Fluid 3D（ルートと子のテンプレート）を読み、
  大きさごとに `copies` 組の格子を先に作ります（既定は 1）。流体のシェーダーも準備します。
- 格子は大きさが同じなら、パッケージをまたいで使い回します。再生すると同じ大きさの待機中の格子を使い
  （ゼロに戻すので、新しく作ったときと同じ状態から始まります）、停止すると戻します。
- 待機中の格子は Trim を呼ぶまで残ります（レベルを閉じるときなど）。待機中に残すのは最大 256 MiB で、
  古いものから解放します。
- 格子 1 組はセルあたり約 144 バイトです（64 × 64 × 64 のボリュームで 36 MiB、
  256 × 256 の Fluid 2D で 9 MiB）。
- プラットフォームプロファイルの `fluidMemoryMiB`（[スケーラビリティ](scalability.md)）は、
  再生中と待機中の格子の合計の上限です。ほかの大きさの待機中の格子を解放しても新しい流体が入らないときは、
  その流体は始まりません。ドロップとして数え、警告を 1 回出し、エフェクトのほかの部分は再生を続けます。
  事前確保も上限で止まります。キーがなければ上限はありません。Unreal では、キーのないプロファイルは
  ゲームが設定した容量（`LiberaSetFluidPoolCapacity`）をそのまま残します。
- Unreal は流体のコンピュートパイプラインを準備します。ボリュームと水面を描くパイプラインは、
  最初に描くときに作られます。

### 独自のネイティブノード

`CustomNodePolicy` で、`reusable`（再利用）、`workerSafe`（ワーカー実行）、
`parallelPreparation`（並列初期化）を別々に宣言できます。
Unity・Godot は `host::ProjectNodeRegistry`、Unreal は
`FLiberaNativeNodes::Register(descriptors, policies)` で渡します。
独自モジュールも対応する SDK で再ビルドしてください。descriptor はカスタムノード ABI v2 です。値は `float` で、
ポートごとに型（`inputTypes`、`outputTypes`：Float〜Float4、Int32、Matrix3x3/3x4/4x4）を宣言し、入力は最大 16、
出力は最大 8 です。コールバックは入力 `i` を `inputSlots[i].offset`、出力を `outputSlots` の位置で読み書きします。

指定がない独自コールバックは事前確保プールへ入れず、共有実行ではワーカーの完了後に
呼び出し元スレッドで動きます。「再利用できる」という指定だけでは、ワーカー実行や
初期化の並列化は許可されません。初期化・後始末・共有する外部の状態まで含めて、
その条件を満たす場合だけ、それぞれを有効にします。

### 確認した範囲

Windows 上で、新規生成と再利用・共有実行のパーティクル状態、子の寿命と Signal の順序、
独自コールバックの状態・後始末・実行スレッド、メモリ検査を確認しました。
実エンジンでは Unity 7000.0.0a16／D3D11 の検証用 unlit SRP、Godot 4.7.2／OpenGL、
Unreal 5.7(過去の確認で、UE 5.7 は現在サポート対象外)で、Procedural Mesh とネストした CPU エフェクトの事前確保・共有実行を確認しています。
Unity・Godot ではパーティクルの表示、Stop 後の消去、再再生も確認しました。
Unreal のこの経路はタスクとシーンへの反映の検証で、配布用 Player や描画画像の一致までを示すものではありません。

エディター・コンバーター・ネイティブ連携の版を揃えてください。
ドキュメントが更新されても、以前の Preview バイナリーの機能は変わりません。
更新時は[リリースノート](release-notes.md)も参照してください。

## エフェクトの統計

再生中のエフェクトは、CPU 時間、CPU パーティクル、メモリ、落とした・切り詰めた・省いた処理のカウンターを、原因の制限と一緒に報告します。Unreal は `Get Statistics` と `stat LiberaFX`、Unity は `Statistics` と **Window → LIBERA FX → Statistics**、Godot は `get_statistics()` と `liberafx_statistics_overlay.gd` です。独自ホストは `liberafx/Statistics.h` の C ABI を使います。[制限とコスト](limits-and-costs.md) を見てください。

Unreal エディターでは、シェーダーがまだできていないマテリアルの名前が `CompilingMaterials` に出ます。できるまで、そのマテリアルで描くものは見えません。LIBERA FX のアルファと加算のマテリアルは、エフェクトが初めて描くときにシェーダーを作ります。そのため、インストール後の最初の再生では、絵が出るまで時間がかかることがあります。パッケージしたゲームには、すべてのシェーダーが入っています。

同じテンプレートのエフェクトは、いくつ出してもマテリアル 1 つを共有します。共有できないレンダラーは、統計に理由付きで出ます（`Unmerged`、Godot は `unmerged`）。プロセス全体で共有しているマテリアルの数も出ます（`SharedMaterials`、Godot は `shared_materials`）。[まとめて描けないレンダラー](limits-and-costs.md#unmerged-draws) を見てください。

## エンジンのマテリアル {#engine-materials}

LIBERA FX はエンジンのマテリアル、または自分で生成したマテリアルで描きます。
マテリアルがない・合わない場合は、代わりのものを表示せずにエラーで描画を止めます。

**スプライト**（CPU・GPU パーティクルと Direct Draw のスプライトレンダラー）の見た目は
マテリアルだけで決まり、スプライトレンダラーはテクスチャを持ちません。スプライトは
単位四角形のインスタンスで、マテリアルはインスタンスごとのチャンネルを読みます。
0〜3 は Render Graph の色、4〜19 はフリップブックのセル・ブレンド・経過時間・乱数です。

| スプライトのマテリアル | Unity | Unreal | Godot |
|---|---|---|---|
| なし（マテリアルをつながないとき） | コンパイラーが足す無地の Procedural Material | 同じ | 同じ |
| Procedural Material | 自動生成 | 自動生成 | 自動生成 |
| エンジンのマテリアル | `#pragma multi_compile_instancing` と `#pragma instancing_options procedural:LiberaSpriteSetup` を書き、パイプラインの include の後で `LiberaSprite.hlsl` を include して `LiberaColor()`／`LiberaFlipbookSample(...)` を読むシェーダー。Properties に `[HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1` が必要です。ないと、色・フリップブック・マテリアルパラメーターのない、ただのスプライトになります | **Used with Instanced Static Meshes** を有効にし、プラグインの `MF_LiberaColor`・`MF_LiberaFlipbook` 関数でインスタンスの色とフリップブックを読むマテリアル | spatial シェーダーで `res://addons/liberafx/shaders/libera_sprite.gdshaderinc` を include し、`LIBERA_SPRITE_VERTEX` を呼んで `LiberaColor()`／`LiberaFlipbookSample(...)` を読む `ShaderMaterial` |

Unreal では、スプライトのマテリアルに *Used with Instanced Static Meshes* が必要です。
エディターでは、エフェクトがマテリアルを使うとき（インポート時とエディターのビューポート）に LIBERA FX がこれを付けます。
エンジン自身のパーティクルシステムが使用フラグを付けるのと同じです。変えたマテリアルは Output Log に出るので、保存してください。
マテリアルのほかの設定は変えません。クックしたゲーム、プレイインエディター、*Automatically Set Usage in Editor* を切ったマテリアルでは付けられません。
そこでは、付いていないマテリアルのスプライトは描かず、Output Log、エフェクトの統計（`NotDrawn`）、インポート時の確認が、
そのマテリアルを示します。クックの前にマテリアルを保存してください。LIBERA FX 自身のマテリアルには、はじめから付いています。

マテリアルが使うテクスチャは、ほかのリソースと同じようにエンジン側で割り当てます。
スプライトエディターで作るフリップブックは[Sprite Animation](sprite-animation.md)を参照してください。

**メタボール**は、Metaball カードの Material ピンのマテリアルで描きます。何もつながないときの見た目は、どのエンジンでも同じです。
Render Graph の色で描き、カメラを向いた所は明るく、縁に近いほど暗くなります。シーンのライトの影響は受けません。ライトを当てたいときは Engine Material をつないでください。
GPU パーティクルの Metaball Renderer は面を GPU で作ります。Engine Material をつないだ GPU パーティクルのリボンも同じです（下記）。
Godot でこれらに Engine Material を付けるときは、
spatial シェーダーで `res://addons/liberafx/shaders/libera_metaball.gdshaderinc` を include し、
`vertex()` の最初で `LIBERA_METABALL_VERTEX` を呼ぶ `ShaderMaterial` にしてください。
この呼び出しが面の位置・法線・色・UV を読み出します。それ以外の Godot のマテリアルでは面の色だけを描き、
Godot が 1 回警告を出します。CPU パーティクルと Direct Draw の Metaball Renderer は、どのマテリアルでも描けます。
Godot はメッシュの色を 0〜1 に収めるので、1 より大きい色が必要なシェーダーでは、ここでも `LIBERA_METABALL_VERTEX` を呼んでください。
同じシェーダーで CPU と GPU のメタボールを描けます。Unreal の **Vertex Color** ノードは、1 より大きい色もリニアの光のまま渡します。

**モデル**は、モデル自身のマテリアルスロットか、レンダラーにつないだマテリアルで描きます。
パーティクル 1 つごとに、Render Graph の色（4 つの値）がモデルに渡ります。
マテリアルが読む場所はエンジンごとに次のとおりです。
- **Unreal：** モデルはインスタンスで描き、4 つの値は `PerInstanceCustomData` 0〜3 に入ります。
  モデル（とスプライト）のマテリアルには、すべて *Used with Instanced Static Meshes* が必要です。
  エディターではスプライトと同じく（上記）自動で付き、Output Log にそのマテリアルが出るので保存します。
  付けられない場合（クックしたゲーム、プレイインエディター）、付いていないマテリアルのレンダラーは描きません。Output Log、エフェクトの統計（`NotDrawn`）、インポート時の確認が、
  そのマテリアルと直し方（マテリアルを開いてこの設定を有効にし、保存する）を示します。
- **Unity：** コンピュートが使える環境では、コピーを 1 つのメッシュに展開し、4 つの値を、モデルが使っていない
  一番大きい番号のテクスチャ座標（たいていのモデルでは TexCoord7。Vector4 の UV ノードで読みます）に入れます。
  メッシュは *Read/Write* を有効にしてください。無効なメッシュは CPU の描き方のまま `_LiberaCustomData` を使います。
- **Godot：** モデルは MultiMesh のインスタンスで描き、4 つの値は `INSTANCE_CUSTOM` に入ります。どのマテリアルでも描けます。

モデルのすべてのスロットにマテリアルを付けてください。マテリアルのないスロットは、仮の見た目で描きます。Unreal と Godot ではエンジンの既定のマテリアル、Unity ではパーティクルの色を掛けた白です（Unity には、ビルドしたゲームで使える既定のマテリアルがありません）。
エフェクトは再生され、モデルの名前とスロットの番号がログに 1 回出ます。

これらの値を読まないマテリアルでは、その色は反映されません。頂点カラーには書き込みません。
頂点カラーには、利用者が独自のデータを詰めていることが多いためです。
どの描き方になったかは、統計とレンダラーの検査で確認できます。
Procedural Model（CPU・GPU・Direct の Model Renderer）は、Material ピンの Engine Material か Procedural Material、なければ白で描きます。
Engine Model に Procedural Material をつなぐと、すべてのスロットをそれで描きます。このとき、モデル自身のマテリアルの割り当ては要りません。
Unreal の Nanite メッシュは、フォールバックメッシュで描きます。

**リボン**は、カードの Material ピンのマテリアルで白いテクスチャの上に描きます（Fluid 2D の出力でそのテクスチャを置き換えられます）。
ピンのエンジンマテリアルはほかのマテリアルと同じように割り当てます。テクスチャとパラメーターは名前で設定します。
Procedural Material は割り当て不要です。GPU パーティクルのリボンは、
エンジンマテリアル（ちょうど 1 つ）をつなぐと、毎フレームカメラに向いた面に展開して GPU メタボールの面と同じように描きます
（Godot については上記、詳しくは[リボンレンダラー](ribbon-renderer.md#ribbons-of-gpu-particles)）。
ピンに何もつながないとき、CPU エフェクトのリボンは、どのエンジンでも LIBERA FX の無地の Unlit マテリアルで描きます。割り当ては不要です。白×リボンの色で、両面に描き、白より明るい色も明るいままです。

リボンに自分のマテリアルを使うときは、**両面描画**にしてください。片面だけのマテリアルでは、何も見えないことがあります。帯のどちらが表になるかは、粒子のつなぎ方で変わるためです。

Unreal で自分の Engine Material を使うときは、白より明るい（HDR）色も含めたリボンの正確な色を **UV2**（`TexCoord[2]`：赤・緑）と **UV3**（`TexCoord[3]`：青・アルファ）から読めます。8 bit の頂点色には、同じ色を 0〜1 に切り詰めたものが入ります。

Godot で自分の `ShaderMaterial` を割り当てるときは、リボンの正確な色を `vertex()` の `CUSTOM0` から読めます。`COLOR` には同じ色を 0〜1 に切り詰めたものが入ります。

カメラを向くリボンは、描画するカメラごとに向きが決まります。画面分割では画面ごとに帯の形が作られ、軌跡のシミュレーションは 1 回だけです。Unity では、再生を始めるときに有効なカメラが 1 台以上必要ですが、メインカメラでなくてもかまいません。平行投影のカメラでは、カメラの位置ではなく視線の向きに向きます。

<span id="post-process"></span>
## ポストプロセス

エフェクトは、自分では画面を変えません。エフェクトは**値**を出すだけです。シーンに置いた **LIBERA Post Process Controller** が、その値をマテリアルに渡します。マテリアルは、エンジン本来のポストプロセスの中で動きます。だから、動かす場所・順番・強さはゲーム側で決められます。

![炎のあるシーン。左は Controller なし、右は炎に向かう放射ブラー、ビネット、色収差あり](../images/post-process-controller.png)

### エフェクト側 {#post-process-values}

Effect Graph の一番上に **Output Property** を足し、**名前** を一覧から選びます。**ノードを追加** でモジュールの名前を探しても足せます。カーブやシグナルをつなぐと、タイミングを合わせられます。0 なら何も変わりません。

| 名前 | 型 | 意味 |
| --- | --- | --- |
| `PostProcess.RadialBlur.Strength` | Float | 0 から 1 |
| `PostProcess.RadialBlur.Center` | World Position | ブラーの中心の位置。なければエフェクトの位置 |
| `PostProcess.RadialBlur.Reach` | Float | ブラーが届く距離。中心からのメートル。0 なら画面全体（0） |
| `PostProcess.RadialBlur.Falloff` | Float | 0.25 から 8。外側に向かう弱まり方。大きいほど中心の近くだけになる（1） |
| `PostProcess.RadialBlur.Length` | Float | −1 から 1。ぼかす長さ。中心までの距離に対する割合。負なら中心と反対の向き（0.25） |
| `PostProcess.RadialBlur.Spin` | Float | −45 から 45 度。中心のまわりに回るようにぼかす（0） |
| `PostProcess.RadialBlur.InnerRadius` | Float | 0 から 1。中心のまわりでぼかさない範囲。届く距離に対する割合。距離がなければ画面の高さに対する割合（0） |
| `PostProcess.RadialBlur.Softness` | Float | 0.05 から 1。内側の範囲のうち、境目をやわらかくする割合（0.5） |
| `PostProcess.RadialBlur.Opacity` | Float | 0 から 1。ぼかした絵を元の絵に重ねる割合（1） |
| `PostProcess.RadialBlur.DepthTest` | Bool | 中心より手前にあるものをぼかさない。届く距離があるときだけ（オン） |
| `PostProcess.RadialBlur.DepthMargin` | Float | 中心より手前のどこまでぼかすか。メートル（0）。破片のモデルなど、不透明なものがカメラのほうへ飛び、ぼけずに残るときに、爆発の大きさを入れます。半透明のパーティクルには要りません。その距離の中に立つ人もぼけます |
| `PostProcess.RadialBlur.AtScreenCenter` | Bool | 画面の中央からぼかす。エフェクトがカメラの後ろにあっても働く（オフ） |
| `PostProcess.ChromaticAberration.Strength` | Float | 画面の幅の 0 から 0.05 |
| `PostProcess.Negative.Strength` | Float | 0 から 1 |
| `PostProcess.Vignette.Strength` | Float | 0 から 1 |
| `PostProcess.Flash.Color` | Color | 足す光。RGB × A |
| `PostProcess.Weight` | Float | このエフェクトの値すべてに掛ける（1） |
| `PostProcess.FalloffStart`、`PostProcess.FalloffEnd` | Float | カメラからのメートル。開始までは全部、終わりから先は 0（オフ） |
| `PostProcess.FadeOffScreen` | Bool | エフェクトが画面の外にある間は何もしない（オフ） |
| `PostProcess.Priority` | Float | 整数。大きいほど優先（0） |
| `PostProcess.Override` | Bool | 優先度の低いエフェクトを置き換える（オフ） |

ゆがみの値は、ここにはありません。ゆがみは、パーティクルが[レンダーターゲット](render-targets.md)の **Distortion** に描きます。いくつかのエフェクトが同時に再生中なら、フラッシュは足し合わせ、ほかの値はいちばん強いものを使います。放射ブラーは、同時にいくつでも使えます。エフェクトごとに中心・距離・長さを保ち、重なる所では、近い中心と小さい爆発のほうが強く効きます。カメラの後ろにあるものは、ぼかしません。1 つのエフェクトの中でいくつも使うときは、[Radial Blur のレンダラー](draw.md#radial-blur)を使います。パーティクルの 1 つ 1 つが中心になります（サンプル **BlastField**）。サンプル **HitFlash**（`Assets/Samples/HitFlash.lfxproj`）では、一定の間隔の脈動で、フラッシュ、放射ブラー、色収差、ビネットが動きます。

露出、コントラスト、彩度、色合い、ブルームを変えたいときは、好きな名前の Output Property で値を出し、ゲームが自分のボリュームや環境に設定します。

手前にある物は、エンジンの深度で見分けます。半透明など、深度を書かない物は、後ろの物といっしょにぼけます。Unity の Built-in パイプラインでは、影を落とさないシェーダーの物も同じです。放射ブラーは、Godot の Compatibility レンダラーでは **LiberaScreenRect** が必要です。強いほうから 8 つまで出て、奥行きは見ません。

Unreal では、モジュールは被写界深度の前に動きます。自作の半透明マテリアルは、**Translucency Pass** を **Before DOF** にしないと被写界深度の後に描かれるので、モジュールの効果がかかりません。LIBERA FX が作るマテリアルは、はじめからこの設定です。Scene Capture では **Always Persist Rendering State** をオンにします。放射ブラーとゆがみに必要です。

### ゲーム側 {#post-process-controller}

- **Unreal**：アクター **LIBERA Post Process Controller** をレベルに置きます。一覧 **Materials** に、モジュールごとのマテリアルが入っています。場所や順番を変えるときは、マテリアルインスタンスをプロジェクトに複製し、**Blendable Location** と **Blendable Priority** を設定して、一覧に入れます。代わりに Post Process Volume に入れることもできます。
- **Unity、URP 17 以降**：レンダラーのアセットを選び、**Assets → LIBERA FX → Add Post Process** を実行します。次に、シーンのオブジェクトにコンポーネント **Libera Fx Post Process Controller** を足します。順番は、レンダラーの一覧でフィーチャーをドラッグして変えます。場所は、フィーチャーの **Injection Point** で変えます。
- **Unity、ビルトインのパイプライン**：Controller を足し、カメラに **Libera Fx Screen Material** を、`Runtime/PostProcess` のマテリアル 1 つにつき 1 つ足します。コンポーネントの順に動きます。
- **Godot**：ノード **LiberaPostProcessController** をシーンに足します。順番や場所を変えるときは、このノードの **Add LIBERA passes** を押します。Compositor に、モジュールごとの **LiberaScreenEffect** が並びます。それを動かすか、コールバックの種類を変えます。トーンマッピングの後で使うモジュールは、CanvasLayer に **LiberaScreenRect** を置きます。

Controller は、ワールドに 1 つ置きます。ないと、どのエフェクトも画面を変えません。そのときはログに 1 回だけ出ます。Controller には、全体の重みと、モジュールごとの重みがあります。ゲームのオプションに「画面のフラッシュを弱く」を作るときに使えます。

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| オンとオフ | `bPostProcessEnabled` | `enabled` | `enabled` |
| 全体 | `Weight` | `Weight` | `weight` |
| モジュール 1 つ | `SetModuleWeight` | `SetModuleWeight` | `set_module_weight` |
| 放射ブラーの細かさ（8 から 48、初期値 24） | `RadialBlurTaps` | `RadialBlurTaps` | `radial_blur_taps` |
| カメラがいま受け取る値 | `GetModuleValues` | `TryGetModuleValues` | `get_module_values` |

自分で作ったマテリアルからも、同じ値を読めます。Unreal はパラメーター `Libera<Module><Value>`、Unity はグローバル `_Libera<Module><Value>`、Godot は uniform `libera_<module>_<value>` です。たとえば `LiberaRadialBlurStrength` です。バッファーは `LiberaDistortion`、`_LiberaDistortion`、`libera_distortion` です。

### 自分のエンジンで使う {#post-process-own-engine}

```c
LiberaPostProcessModule entries[64], merged[16]; uint32_t used = 0, count = 0, on = 0;
再生中のエフェクトのホストごとに:
    libera_spawnable_host_post_process_modules(host, cameraToWorld, projection,
                                               entries + used, 64 - used, &count);
    used += count;
libera_post_process_merge_modules(entries, used, weights, 6, merged, 16, &on);  // オンのモジュールだけ
```

`cameraToWorld` は描画に使うカメラで、並びは `libera_render_graph_set_view` と同じです。`projection` はエンジンの単位での 4 つの値で、方式（0 透視、1 平行投影）、縦の画角（ラジアン）または平行投影の高さ、縦横比（幅÷高さ）、ニアです。`libera_render_graph_set_view(graph, cameraToWorld, projection)` は同じ 4 つの値をエフェクト空間（高さとニアはメートル）で受け取り、Render View の **Projection** 出力に渡します。変換には `LbRenderGraph.h` の `renderProjectionFromHost` を使います。
`weights` は、モジュールごとの数値です。1 なら変わりません。モジュールの番号と値は `Core/Shared/PostProcess/Modules.json` に、シェーダーは `Core/Shared/Shaders/PostModules` にあります。ブラーの位置は、このカメラの画面上の点になっています。

この 2 つの関数では、Output Property の放射ブラーが 1 つの強さと平均の中心になります。Radial Blur のレンダラーの中心は入りません。`libera_spawnable_host_radial_blur_points` と `libera_radial_blur_merge_points` は、すべての中心をそれぞれの値と一緒に返します。`Core/Shared/Shaders/RadialBlur` で小さいバッファーに 1 つずつ描き、`LiberaPostRadialBlurAlong` で画面を 1 回ぼかします。

ゲームは、[選んだカメラにだけエフェクトを見せる](render-graph.md#chosen-cameras)ことができます。スコープの描画ビュー
（`libera_render_description_render_view`）を読むときに、ゲームがこの再生に選んだビューを付けて
`libera_render_view_of_play(scopeView, scopeViewLength, playView, playViewLength, &ofPlay)` を呼んでください。`ofPlay` が 1 なら、スコープは自分のビューではなく、
選ばれたビューに描きます。そのあと、カメラごとに描くかどうかは `libera_render_view_camera_draws` で分かります。

[レンダーターゲットのスロット](render-targets.md)に描くには、スロットとビューごとにテクスチャが 1 枚いります。スロットの一覧は、プロジェクトの `project.lfxsettings` に入っています。`RenderTargets.json` やスロットの配列も使えます。ゲームは JSON を読みません。ツールで取り込む時や書き出す時に一覧を変換し、できたブロックをゲームに渡します。

```c
char message[256];
/* ツール。コマンドでも同じことができる: LiberaFxConverter slots --project project.lfxsettings --output slots.bytes */
uint8_t block[LIBERA_RENDER_TARGET_SLOT_BLOCK_BYTES]; uint32_t size = 0;
libera_render_target_slots_convert(json, byteCount, block, sizeof block, &size, message, sizeof message);
/* ゲーム。メモリーは確保しない */
LiberaRenderTargetSlot slots[LIBERA_RENDER_TARGET_SLOTS]; uint32_t count = 0;
slots[0].structSize = sizeof slots[0];
libera_render_target_slots_view(block, size, slots, LIBERA_RENDER_TARGET_SLOTS, &count, message, sizeof message);
```

1 件ごとに、名前、ブレンド、クリアの値と方法、深度テスト、足りるフォーマットが入ります。一覧のないファイルなら、既定のスロット Distortion が返ります。一覧に間違いがあれば `LIBERA_INVALID_ARGUMENT` が返り、`message` にスロットの名前と値が入ります。

ブロックは、どのアドレスにあってもかまいません。別の版の LIBERA FX で作ったブロックは断るので、一覧を変換し直してください。

### 以前の Post Process Screen ノードから {#post-process-screen-node}

プレビュー版には **ポストプロセス（画面）**（Post Process Screen）ノードがありました。Output Property に置き換えてください。

| 以前の入力 | 新しい名前 |
| --- | --- |
| 放射ブラー | `PostProcess.RadialBlur.Strength` |
| ブラーの中心 U・V、ブラーの中心をエフェクトに | `PostProcess.RadialBlur.Center`。なければエフェクトの位置 |
| 色収差 | `PostProcess.ChromaticAberration.Strength` |
| ビネット | `PostProcess.Vignette.Strength` |
| フラッシュ R・G・B | `PostProcess.Flash.Color` |
| 重み、減衰の開始、減衰の終わり、画面の外で消す、優先度 | `PostProcess.` の後に同じ名前 |
| モード：上書き | `PostProcess.Override` |
| ゆがみ | **Distortion** に描くマテリアルの強さ |
| 露出、彩度、コントラスト、色合い、ブルーム | 自分で決めた名前の Output Property。ゲームが設定する |

## Topology のバックエンド {#topology-backend}

CPU パーティクルの Topology をどこで作るかは、エフェクトの再生を始めるときに決まります（[CPU パーティクルの Topology を GPU で作る](particle-topology.md#topology-backend)）。既定は **Parent** です。**ComputeOnly** にすると GPU の compute shader で作り、同じ線を描きます。GPU パーティクルには影響しません。

| エンジン | プロジェクトの設定 | エフェクトごと |
| --- | --- | --- |
| Unreal | **Project Settings > Plugins > Libera Topology > Topology Backend** | Libera Effect コンポーネントの **Topology Backend**（`Libera Runtime\|Performance`。Project Default、Parent、ComputeOnly）。`GetTopologyBackendInUse()` で再生中のホストの値がわかります。 |
| Godot | `libera_fx/runtime/topology_backend`（Parent、ComputeOnly） | `LiberaFxEffect` の `topology_backend`（-1 でプロジェクトの設定に従う）。`get_topology_ribbons()` で各リボンレンダラーがどちらで作られたかがわかります。 |
| Unity | `LiberaFxTopology.DefaultBackend`。エフェクトが再生される前に、起動時のコードで設定します | `LiberaFxEffect` コンポーネントの **Topology Backend**（スクリプトからは `TopologyBackend`）。`TopologyBackendInUse` で再生中のホストの値がわかります。 |

変更は、そのあとで始めたエフェクトから効きます。ComputeOnly では、CPU パーティクルのリボンレンダラーごとに Topology のカーネルをディスパッチし、同じフレームのうちに結果を待ちます。リボンレンダラーと更新ごとに GPU との往復が 1 回かかります。GPU では同じ線にならないときは CPU で作り、エンジンが理由を一度だけログに出します（Godot の Compatibility レンダラーには compute がないので、常に CPU です）。独自ホストでは `LiberaSpawnableHostOptions` の `topologyBackend` を渡し、リボンのアダプターごとに実行役を渡します（[独自エンジン](custom-engine.md#topology-backend)）。

## 独自ホストでのリボンの頂点生成 {#ribbon-geometry-in-a-custom-host}

上の各エンジン向けレンダラーはリボンを自動で描きます。独自のホストでは、`Core/include/liberafx/Renderer.h` の C API で同じジオメトリを作れます。

* `libera_ribbon_generate` は、呼び出し側が持つ点・頂点・32 bit インデックスのバッファーを受け取ります。空のバッファーで呼ぶと必要な数を返すので、確保してからもう一度呼びます。異なる点ごとに頂点 2 つ、区間ごとにインデックス 6 つを書き、メモリーは確保しません。点は最大 4096 個で、バッファーは重ねられません。
* `liberafx_native` と、静的ライブラリの `liberafx_static` に入っています。どちらも、使う側で定義するものはありません。Core を中に持つ自分の共有モジュールでは、`LIBERA_INTEROP_API` をそのモジュールのエクスポート用マクロに定義します。
* 点の履歴は、エフェクトのインスタンスと点の入力ごと（Spawnable の各インスタンスを含む）に持ちます。更新ごとに、スコープの描画の前に `liberafx::ribbon_adapter::HistoryScope::beginUpdate()`（`liberafx/engine/Renderer/LbRibbonAdapter.h`）を一度呼びます。時間が戻ると履歴は消えます。先へシークするときは `reset()` で明示的に消してください。
* 幅と色には、保存した履歴ではなく、そのコピーに Draw の倍率を掛けます。
* `1e-6` より近い点は 1 つにまとまり、異なる点が 2 つ未満なら何も描きません。U はリボンレンダラーの UV モードに従います（引き伸ばしは長さ方向に 0〜1、タイルは長さ ÷ 繰り返し長、または 3 スライス。[UV モード](ribbon-renderer.md#uv-modes)を参照）。V は幅方向に 0〜1 です。

<span id="extend-an-effect"></span>

## エフェクトを拡張する

エフェクトの中にコードを書かずに、ゲームと値や Signal をやり取りする方法は[ゲーム I/O](game-io.md) を見てください。

- **C# または GDScript:** ルートグラフに `action.*` という名前の Output Signal を用意し、
  Unity の `BindScriptAction` または Godot の `bind_script_action` で関数を登録します。
  関数はエンジンのメインスレッドで呼ばれ、戻り値は名前付き Input Property に渡して
  次の評価から使えます。描画には Direct Draw やパーティクルのレンダラーを使えます。
- **プロジェクト独自の C++ ノード:** ノード JSON の UUID、ABI、ピンに対応する
  ディスクリプターを登録します。Unreal ではモジュールの起動時に登録し、
  Unity・Godot ではネイティブブリッジに組み込みます。`.lfxp` パッケージのルートと子に対応します。
  同じ評価中に計算結果が必要な場合はこちらを使います。

- **終了制御とドロップ数:** `Finish(秒数)`（Unreal / Unity）または `finish(秒数)`（Godot）は放出を止めてエフェクトを終わらせます。秒数を省くと、すべてが終わるまで待ちます。すぐに止めるのは `Stop` です。[Finish と Stop](signals-and-lifecycle.md#finish) を参照してください。Spawnable の CPU パーティクルドロップ数は `SpawnableHost::cpuParticleDrops` または `libera_spawnable_host_cpu_particle_drops` で取得できます。
- **独自エンジンの追加**（詳しくは [独自エンジンへの組み込み](custom-engine.md)）: 組み込みの Unreal・Unity・Godot に加え、エディターは `%LOCALAPPDATA%\LiberaFx\Engines\*.json`（または `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines`）を読み込みます。

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/",
  "preview": { "capability": "myenginePackagePreview", "framing": "package", "signalControl": "myengine_preview_signals" } }
```

`id` はプラグインが接続時に名乗るエンジン名、`fileSuffix` は出力パッケージ名（`Fire.myengine.lfxp`）、`binding` は `path` または `engine` です。省略できる `preview` は、ライブのパッケージプレビューをどう送るかをエディターに伝えます（[詳細](custom-engine.md#engine-definition)）。また、プロジェクト固有ノードの JSON 定義ではパラメーターに `"advanced": true` を設定すると Inspector の詳細欄へ分けられます。

登録手順、コード例、検証範囲は
[SDK 配布リファレンス（英語）](https://github.com/Libera-Works/LiberaFX/blob/main/docs/sdk-distribution.md#project-defined-nodes-in-spawnable-packages)
を参照してください。同梱の Windows 用バイナリは、ほかのプラットフォーム、描画バックエンド、
コンソール SDK の動作を保証するものではありません。
