---
title: 独自エンジンへの組み込み
---

[ドキュメントのトップ](index.md) · [SDK とランタイムのリファレンス](engine-integration.md) · [エンジンごとの違い](engine-differences.md)

# 独自エンジンへの組み込み

> **対象:** 用意されたアダプターがない社内エンジンやほかのエンジンで LIBERA FX のエフェクトを使いたい、エンジンプログラマー向けです。エンジンのレンダラー、アセットパイプライン、ジョブシステムを知っていることを前提にしています。

LIBERA FX には Unreal Engine、Unity、Godot 向けのアダプターがありますが、どれも特別扱いはしていません。3 つとも同じ移植可能なランタイム **Core** の上に乗っています。Core はエンジン・JSON・外部ライブラリに依存しない C++17 のライブラリで、シミュレーション、すべてのグラフと Render Graph の評価、パッケージ形式を受け持ちます。アダプターは **つなぎ（グルー）** です。エンジンの入力（時間、持ち主の変換行列、カメラ、メッシュ）を Core に渡し、Core の出力を描画コールにし、アセットを結びつけます。このページは、4 つ目のエンジンのためにそのグルーを書くための地図です。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Core がやること、あなたが書くこと

| Core（移植可能・共通） | あなたのアダプター（エンジンごと） |
| --- | --- |
| `.lfxp` パッケージの読み込み（`loadSpawnablePackage`） | アセットシステムからのファイル読み出し |
| Signal、ライフサイクル、Spawnable Group、Game I/O | 毎フレームの `advance` 呼び出し、ゲームの値と Signal の受け渡し |
| CPU パーティクル、Field、Topology、Point Set、Fluid（CPU 側） | Core から見えないエンジンのデータの受け渡し：持ち主の行列、カメラ、メッシュ、スキン、スプライン |
| Render Graph の評価（レンダラー × ビュー × 粒） | 頂点・インスタンスバッファの作成と描画の発行 |
| 描画順のキー、ビューごとの規則、見えない描画の省略（`LbRenderViews.h`、`LbDrawVisibility.h`） | シーンのバウンズを使ったソートとカリング |
| 移植可能な言語（`.lsl`、Shader SDK）で書いたシェーダーモジュール | そのエンジンのシェーディング言語を出すシェーダーバックエンド、または既存の出力の流用 |
| GPU パーティクルのプログラムパケット（インタープリターシェーダー 1 本） | RHI 上の GPU バッファ、ディスパッチ、同期 |

目安：アダプターに *ロジック*（計算式、どの粒を描くかの規則、評価の順番）を書きそうになったら、まず Core を探してください。いま複数のアダプターに同じものがある規則は、[まだ共通化されていない部分](#known-gaps) にまとめています。

## ステップ 0：API を選ぶ

Core の公開面は 2 つです。

- **C++**（`Runtime/include/liberafx/`）：`LbSpawnableHost.h`、`LbSpawnablePackage.h`、`LbRenderGraph.h`、`LbCpuParticles.h`、`LbRenderViews.h` と `liberafx/host/` 以下のヘルパー。Unreal と Godot のアダプターはこちらを使います。エンジンが C++ ならこちらです。
- **C ABI**（`LbInterop.h` と、`LbInteropPackage.h`、`LbInteropSession.h`、`LbInteropStatistics.h`、`LbInteropDrawVisibility.h`、`LbRibbonDraw.h`、`LbPostProcess.h`）。共有ライブラリ `liberafx_native` が公開します。Unity のアダプターはこれだけを使います。マネージドやスクリプトのホスト、安定したバイナリ境界が必要なときはこちらです。どの呼び出しも `LiberaResult` を返し、ハンドルは不透明な 64 ビット値です。起動時に `libera_abi_version` を確認してください。

C ABI は、スポーナブルホスト、Game I/O、イベント、CPU パーティクルの読み出し、Point Set の入力、Field、Render Graph、スプライトとリボンのヘルパー、ポストプロセス、統計をカバーします。#139 からは、以前は C++ にしかなかった機能も、それぞれ専用のヘッダーで使えます。

| ヘッダー | C ABI のアダプターで使えるもの |
|---|---|
| `LbInteropCustomNodes.h` | 実行時のカスタムノード登録（`libera_custom_nodes_register`）と、ホストのすべてのオプション（`LiberaSpawnableHostOptions`、`libera_spawnable_host_create_ex`） |
| `LbInteropPlayback.h` | 準備済み再生のキャッシュ（`libera_prepared_cache_*`。互換のホストの取得も含む）と、エンジンのジョブシステムを使う Effect World のオプション（`libera_effect_world_create_ex`、統計） |
| `LbInteropAdapters.h` | 描画の記述とホストから作るリボンのジオメトリ（`libera_ribbon_adapter_*`）、プロシージャルのリソースと、変化しないリソースの識別子（`libera_render_description_procedural*`、`libera_procedural_adapter_*`） |
| `LbInteropPreview.h` | ライブプレビューのプロトコル。フレーム、シーケンス、コールバックへの振り分け、プレビューの時計、招待、ライブ再起動の判定（`libera_preview_*`） |
| `LbInteropParticleSprite.h` | スプライトアニメーションのサンプル。マテリアルのフリップブックのチャンネルも含む（`libera_particle_sprite_animation_*`） |
| `LbInteropRenderViews.h` | Render View の規則（名前、カメラの一覧、ステレオの中心、同じビューの判定）と、World Field を使う側の行列（`libera_world_field_set_consumer_matrix`） |
| `LbInteropFluid.h` | Fluid 2D / 3D のパスの計画、サブステップ、シェーダーの定数、Fluid Field の格子、Fluid のグリッドプール |
| `LbInteropGpuLayout.h` | GPU パーティクルのレイアウトの定数と、Particle Field の格子 |
| `LbInteropHooks.h` | どのプラットフォームでも使える実行デバッグのフックと、プロファイラーのマーカー |
| `LbInteropProfile.h` | プラットフォームのプロファイル。`_ex` の作成オプションにも適用できます |

## ステップ 1：Core をビルドする

```sh
cmake -S Runtime -B build -DLIBERAFX_BUILD_INTEROP=ON -DLIBERAFX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

- `liberafx_runtime`（別名 `LiberaRuntimeCore`）は **静的** ライブラリです。C++17、スレッド、位置独立コード、シンボル非公開。C++ API を使うなら、エンジンのモジュールにリンクします。
- `liberafx_native` は C ABI を持つ **共有** ライブラリです（`LIBERAFX_BUILD_INTEROP`、既定で ON）。Core のソースだけからビルドし、特定のエンジンのファイルは含みません。
- オプション：`LIBERAFX_PROJECT_NODE_SOURCES`（プロジェクトの C++ ノード）、`LIBERAFX_BUILD_TESTS`、`LIBERAFX_BUILD_BENCHMARKS`、`LIBERAFX_MATH_FORCE_SCALAR`（SIMD なし。特殊なターゲット向け）、`LIBERAFX_CXX_STANDARD`（下限の `17` か `20`。`20` は Unreal のプラグインと同じく Core とテストを C++20 でビルドします）。
- エンジンが CMake を使わないときは、CMake のリスト（`Runtime/CMakeLists.txt` と、そこから読み込む `*.cmake`）にあるソースを自分のビルドでコンパイルします。Unreal のプラグインは Core のファイル 1 つにつきラッパーの `.cpp` を 1 つ置いてこれをしています。C++17 以上でそれらのファイルをコンパイルできるビルドシステムなら何でもかまいません。
- 新しいコンパイラーやプラットフォームでは、まずネイティブテスト（`Runtime/tests`、約 80 本）を流してください。エンジンは要りません。

## ステップ 2：エディターにエンジンを登録する {#engine-definition}

エディターは JSON ファイルでエンジンを知ります。組み込みは `Assets/Engines/unreal.json`、`unity.json`、`godot.json` です。自分のエンジンは `%LOCALAPPDATA%\LiberaFx\Engines\`（または `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines\`）に置きます。

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/",
  "preview": { "capability": "myenginePackagePreview", "framing": "package", "signalControl": "myengine_preview_signals" } }
```

- `id` は、アダプターが接続するときに名乗るエンジン名です（[ライブプレビュー](#live-preview) を参照）。
- `fileSuffix` は書き出すパッケージの名前になります：`Fire.myengine.lfxp`。パッケージは対象エンジンを記録しているので、インポーターはほかのエンジン向けのパッケージを拒否してください。組み込みの 3 つのインポーターもそうしています。対象エンジンは `libera_package_read_info`（`LbInteropPackage.h`：対象エンジン、パッケージの版、テンプレートと Game I/O のポートの数、フラグ）か、C++ なら `loadSpawnablePackage` の `targetEngine` で読みます。ヘッダーを自分で読まないでください。
- `binding` は `path`（アセットをパス文字列で参照し、`pathPrefix` を付ける）か `engine`（エンジンが不透明な識別子を解決する）です。
- `preview`（任意）は、[ライブプレビュー](#live-preview) があなたのエンジンへどう届くかを決めます。
  - `capability`：パッケージプレビューを求める hello の機能名。
  - `framing`：`package` なら Program フレームの中身はパッケージ。`packageWithBindings` なら `LFXU`、リソースのバインディング JSON、パッケージの順。
  - `signalControl`：Editor Send を運ぶ制御メッセージの名前。
  - `projectResources: false`：プロジェクト単位のリソースを解決できないエンジン。
  - `parameterDeltaCapability`：パラメーターの差分を、この機能も名乗ったクライアントにだけ送る。
  - これがなければ、エディターはパッケージを送りません。

パッケージはエディターの書き出しかコンバーターで作ります（[一括変換](batch-conversion.md)）。エフェクトはエンジンのアセット（マテリアル、メッシュ、テクスチャ）を **識別子の文字列** で参照し、パッケージはその中身を解釈しません。解決するのはアダプターです。リポジトリの `docs/design/engine-resources.md` と `docs/asset-references.md` を参照してください。

## ステップ 3：エフェクトを再生する

最小限は、パッケージを読み、ホストを作り、毎フレーム進めることです。

**最小アダプターから始めてください。** `Runtime/examples/MinimalAdapter/MinimalAdapter.c` は、書き出したパッケージをエンジンなしで再生します。C 言語で、C ABI だけを使っています。スコープごとの描画、プロシージャルのリソース、GPU ペイロードを説明として読み（`libera_render_describe`、`libera_render_description_procedural*`、`libera_gpu_payload_read`）、下のフレームの流れを回し、ライフサイクルのイベントでスコープを開け閉めし、エンジンならバッファーを埋める場所でパーティクルの数をログに書きます。ネイティブテストと一緒にビルドされます（`liberafx_minimal_adapter <package.lfxp> [frames] [fps]`）。ログを書いている各段を、あなたのエンジンのコードに置き換えていきます。

```cpp
#include <liberafx/LbSpawnablePackage.h>
#include <liberafx/LbSpawnableHost.h>

liberafx::SpawnablePackage package;
if (liberafx::loadSpawnablePackage(bytes, size, package) != liberafx::Result::Ok) { /* 報告 */ }
std::unique_ptr<liberafx::SpawnableHost> host;
liberafx::SpawnableHostOptions options; // テンプレートごとの同時数、メモリ予算、イベントと命令の予算
liberafx::SpawnableHost::create(std::move(package), options, host);
host->advance(0.0, 0.0);                 // 最初のフレームで、ルートが時刻 0 から始まる
```

C ABI では `libera_spawnable_host_create(bytes, size, maxActivePerTemplate, memoryBudgetBytes, eventCapacity, instructionBudget, &host)` と `libera_spawnable_host_advance(host, time, delta)` です。

### フレームの流れ

3 つのアダプターは毎フレーム同じ順番で動きます。この順番を守ってください。

1. 進める前に **入力を渡す**。
   - 持ち主の行列、カメラのビュー、持ち主の不連続は **`FrameInputs`**（`liberafx/host/LbFrameInputs.h`、C ABI は `libera_frame_inputs_*`）で渡します。毎フレーム `beginFrame` を呼び、ビューごとのカメラ（パッケージが読むビューは `cameraViews` で分かります）と、持ち主の変換とその親の識別子を渡してから `publish` します。カメラカット（エンジン自身のカット通知か、`cameraCutDistance` を超える移動）、テレポート、付け替え、ゲームからの報告は Core が判定し、`__LFX_CAMERA*` と `__LFX_DISCONTINUITY*` を書き込みます。Owner Matrix はパッケージが読むときだけ書きます。同じフレームに 2 回 publish しても同じ値が書かれます。エフェクトはメートル単位、X 右・Y 上・Z 前で作られています。自分で変換せず、エンジンの符号付きの軸と単位を `setCoordinateBasis` で一度だけ Core に伝えます（[座標と単位](engine-integration.md#coordinates-and-units)）。
   - スキン付き Point Set のポーズとモーフの重み、スプライン、ゲームの点。
   - 品質レベルとタイムスケール（`setHostQuality`、`setTimeScale`）。
2. 単調増加でスケール前の時間とフレームの経過時間で **進める**：`advance(time, delta)`。`QueueRejected` が返ったら、イベントを取り出してから同じ時刻でもう一度進めます（最大 16 回）。`host::advanceRetrying(host, time, delta, drain)` がそのとおりに動きます。`host::advanceFrame(host, inputs, time, delta, drain)`（C ABI では `libera_frame_inputs_advance`）は 1〜3 を 1 回の呼び出しで行います。publish し、再試行つきで進め、最後に取り出します。C ABI では `drain` はライブラリのロックの外で呼ばれるので、その中から API を呼び戻してかまいません。GPU パーティクルの発生量は `host::scopeEmissionWindow`（`libera_spawnable_host_emission_window`）から取ります。スコープごとの発生終了がそこで適用されます。
3. **出力を取り出す**：`popEvent`（ライフサイクル、生成、終了）、`popGameIoEvent`（ゲームプレイのコード向けの Output Signal とプロパティ）、CPU パーティクルのイベント、統計。
4. **描く**：スコープごとに粒を読み、描画します（次のステップ）。エンジンにポストプロセスがあれば、ポストプロセスのエントリも読みます。
5. **終える**：ルートの終了が報告されたら、ホストを解放するかプールに戻します。

スレッド：ふつうの呼び出しは所有スレッドからだけで、並行には呼びません。入力と出力の区切りのあいだはホストをワーカーに渡せます（共有シミュレーション）。アダプターはこれで多くのエフェクトを複数コアに分けています。最初はシングルスレッドで始めてください。

## ステップ 4：CPU パーティクルを描く

Core は描画コールを渡しません。渡すのは **データと規則** です。

- スコープごとの **レンダー設定**（レンダラーごとの種類、ブレンド、マテリアルの識別子、テクスチャ、Render Graph、スプライトアニメーション、モデル、リボンの設定）は、パッケージから UTF-8 の JSON で取れます（C ABI では `copy_root_payload` / `copy_template_payload`、C++ では `renderConfiguration`）。自分でパースせず、**`describeRender`**（`LbDrawDescription.h`）か **`libera_render_describe`**（`LbInteropDrawDescription.h`）に渡してください。レンダラーごとの記述が、共通の規則を適用した状態で返ります。Target とその Sort Group の Global Order、順番、検査済みのバウンズ、ブレンド、メタボールの設定、Render Graph（読み込み済み。レンダラーの種類が必要とする出力の位置つき）、マテリアルのスロット・テクスチャ・入力、Model レンダラーでは Material ピンを合成したあとのモデル。壊れた値や範囲外の値は、JSON の場所を示すメッセージつきのエラーになり、黙って既定値に戻ることはありません。
- **粒**：`cpuParticleRead` / `libera_spawnable_host_scoped_cpu_particle_read` で、生きている粒（位置、色、サイズ、回転、カスタムデータ）をページ単位で読みます。
- **Render Graph**：レンダラーごとに評価器を作り（`LbRenderGraph.h`、`libera_render_graph_*`）、ビューとコンテキストを設定して、粒ごとに評価します。マテリアルが読むインスタンスごとの値（向き、サイズ、色、最大 32 のカスタムチャンネル）ができます。

あとはレンダラーの種類ごとに描きます。

| レンダラー | 作るもの | 注意 |
| --- | --- | --- |
| スプライト | 単位四角形 1 枚をインスタンス描画 | チャンネル 0〜3 が色、続いてフリップブックのデータ（`cur/next/blend`）。テクスチャはレンダラーではなく、必ずマテリアルから渡します。 |
| モデル | エンジンのメッシュのインスタンス | Render Graph の色とカスタム値を、インスタンスごとのカスタムデータとして送ります（3 つのアダプターは、それぞれのエンジンのインスタンス別カスタムデータの枠を使っています）。 |
| リボン | 三角形ストリップ | `libera_ribbon_generate` が点から作ります。`ribbon_adapter::HistoryScope` がインスタンスごとに点の履歴を持ちます。[独自ホストでのリボン形状](engine-integration.md#ribbon-geometry-in-a-custom-host) を参照。 |
| メタボール | 表面のメッシュ | `libera_metaball_build`。 |
| Fluid、ポストプロセス、レンダーターゲット | テクスチャと全画面パス | 任意です。最初はなしで始めてください。 |

**順番とカリング**：Core の描画順のキーとビューごとの規則（`LbRenderViews.h`、`LbDrawVisibility.h`、[描画順](draw-order.md)）を使います。見えない描画は、すべて描かずに表示判定の API で省けます。

## ステップ 5：シェーダーとマテリアル

ランタイムのシェーダーはすべて移植可能なモジュールです（`Runtime/Shared/Shaders/<Module>/<Module>.shader.json` と `.lsl`、約 30 個）。コンバーターの `shaders` コマンドが、**バックエンド**（`LiberaFx.Shaders.Backends`）を通して各エンジンの言語に変換します：Unreal の USF、Unity の HLSL/compute、Godot の GLSL。自分のエンジンでは、次のどちらかです。

- 合う出力をそのまま使う（HLSL と GLSL の出力は、バインディングのマニフェスト `LiberaShaders.manifest.json` 付きのふつうのシェーダーコードです）。
- バックエンドを書く：`IShaderBackend`（`LiberaFx.Shaders.Abstractions`）を実装し、`mycompany.myengine` のような id を付けて、`LiberaFxConverter shaders --plugins <dir>` で読み込みます。`docs/design/shader-sdk.md` を参照してください。

マテリアルは、生成されたヘルパーをインクルードします。Unity と Godot のスプライトマテリアルと同じやり方です（[エンジンのマテリアル](engine-integration.md#engine-materials)）。

## ステップ 6：GPU パーティクル（任意）

GPU パーティクルは、エフェクトごとにシェーダーをコンパイルしません。GPU のプログラムはすべて、プログラムパケットを読む **インタープリターシェーダー 1 本**（`GpuParticle` モジュール）で動きます。アダプターが持つものは次のとおりです。

- 読み書きのバッファ：粒（1 粒 80 バイト）、カスタムデータ、レジスタ、トレース。
- 読み取り専用のバッファ：命令パケット、ボリュームの Field、World Field のデータブロック（`worldFieldGpuData`。Point Set もここに入ります）、Field のマッピング、フローマップ。
- 64 スレッド単位のディスパッチ：Spawn（ステージ 0）、Update（ステージ 1）、Render Graph とインスタンスのカーネル、描画の順。
- GPU パーティクルが書く Field のための、必要に応じた読み戻し。

GPU プログラムの JSON は自分でパースしないでください。`readGpuPayload` / `libera_gpu_payload_read` が、プログラムごとのカーネルのパケット、リソース（フローマップ、Field とシーン深度のスロット）、レンダラー（Render Graph のパケット、Target、バウンズつき）、トポロジーの描画、流体を、検査済みの状態で返します。段階（Admit、Advance、Submit、Retire）、リソースの寿命、基準となるテストは `docs/gpu-backends.md` と `Runtime/Integrations/GPU-PARTICLE-RESOURCES.txt` にあります。いちばん短い完全な例は Godot のアダプター（`PackageGpuRenderer::advance`）です。まず CPU パーティクルを出してください。CPU パーティクルだけのエフェクトなら、ここは要りません。

## ステップ 7：エンジンのデータ

エフェクトは、エンジンだけが知っているものを読めます。どれも、Core が求めたときにホストに対して呼びます。

- **エンジンのメッシュ**（Point Set）：`pointSetMeshIdentities` がエフェクトに必要なものを列挙します。`setPointSetMesh`（頂点は 18 float：位置、法線、接線、UV0、UV1、色。インデックスは 32 ビット）で答え、必要なら `setPointSetMeshSections`（セクションごとの最初の三角形とマテリアルスロット名）、`setPointSetMeshSkin`（頂点ごとに 4 つのボーンと重み、ボーン名）、`setPointSetMeshMorphs` を続けます。スキン付きのメッシュには、毎フレーム `setPointSetMeshPose` と `setPointSetMeshMorphWeights` を送ります。
- **スプラインとゲームの点**：スロットごとに `setPointSetCurve`、`setPointSetPoints`。
- **Field**：GPU や Fluid の Field ソース、シーンの深度。
- **描画用のマテリアル、テクスチャ、メッシュ**：レンダー設定の識別子から解決します。

それぞれの Unreal・Unity・Godot のコードは、各アダプターの `*PointSets*` という名前のファイルにあります。インポート時に何を焼き込み、毎フレーム何を送るかの参考になります。

## ステップ 8：ライブプレビュー {#live-preview}

エディターは、ローカルの認証付き WebSocket 接続で、動いているエンジンにエフェクトをプレビューします（TLS フィンガープリント付きの招待。Windows では名前付きパイプでエディターを見つけます）。エンジンは接続し、エンジンの `id` と機能を名乗る hello を送ると、コンパイル済みのパッケージとシーンのコマンド（アセット一覧、サムネイル、パラメーターの差分）を受け取ります。読むなら、いちばん小さいクライアントは Godot のスクリプト `liberafx_live_preview.gd` です。

ライブプレビューは任意です。書き出した `.lfxp` を再生するだけのアダプターでも完成です。4 つ目のエンジンでまだ足りないところは [まだ共通化されていない部分](#known-gaps) にあります。

## ステップ 9：Live Game {#live-game}

ライブプレビューは、編集中のエフェクトをエンジンのエディター上で見せます。**Live Game** は、代わりに動いているゲームの開発ビルドへ送ります。実際のライティング、ポストプロセス、背景と合わせて調整できます。体験（いじる、送る、見る）は同じで、違うのは送り先だけです。

プロトコルはすべて Core が持ちます。セッション（スロット、世代、上限付きのリクエストキュー、完了通知、バイト数の上限、どの差し替えを許すか）と、隔離したローカルの spool の受け口（専用フォルダーの `endpoint.json`、`request.json`、`response.json`。ネットワークのポートは開きません）です。エンジンは再生を作って数えるだけです。

- C++：`host::LiveGameEngine`（パッケージのバイト列から再生を隠した状態で `create`、`commit` で表示）と `host::LiveGamePlayback`（`naturalEnd`、`finished`、`renderCount`、`clearDebugDraw`）を実装し、`LiveGameEndpoint::open(root, "<engine>", session, processId)` を一度、`pump(engine)` を毎フレーム呼びます（`liberafx/host/LbLiveGame.h`）。
- C ABI：コールバック表 `LiberaLiveGameEngine` を埋め、`libera_live_game_create`、`libera_live_game_endpoint_open`、`libera_live_game_endpoint_pump` を使います（`liberafx/LbInteropLiveGame.h`）。Core がコールバックを呼ぶのは `process`、`pump`、シャットダウンの中だけで、所有スレッドから、ロックを持たずに呼びます。

開発ビルドで、明示的にオプトインしたときだけ、既存の専用の絶対パスのフォルダーで動かしてください。信頼の境界と規則は `Runtime/LIVE-GAME-SESSIONS.txt` にあります。エンジン側でいちばん短いのは Godot のノード `LiberaLiveGameEndpoint`（`src/Player/LiberaFxGodotLiveGame.cpp`）です。

## アダプターを確かめる

- 自分のコンパイラーとプラットフォームでの **ネイティブテスト**（`ctest`）。
- **最小アダプターのログ**：`LIBERAFX_RUNTIME_FIXTURE_ROOT` を設定すると、`ctest` が最小アダプターでフィクスチャを再生し、ログを `Runtime/examples/MinimalAdapter/expected/*.log` と比べます（スコープごとの描画、プロシージャルのリソース、GPU のプログラム・レンダラー・リソース・流体、そしてフレームごとのイベント、スコープ、パーティクルの数）。あなたのアダプターから同じ値をログに書けば、これと比べられます。意図した変更のあとは、`CompareLog.cmake -DUPDATE=1` で期待するログを書き直します。
- **フィクスチャ**：テストプログラムが機能ごとにパッケージを書き出します（`--spawnable-adapter-fixtures`、`--cpu-particle-fixture`、`--draw-order-fixtures`、`--bounds-fixtures`、`--point-set-fixtures`、`--render-target-fixtures` など。`Tests/Program.cs`）。3 つのアダプターは同じフィクスチャを再生し、同じ期待値と比べています。あなたのアダプターも同じことができます。
- **GPU の基準テスト**（`Gpu/LiberaGpu.Core.Tests`）が、インタープリターの出すべき結果を決めています。
- `Tools/test-features.json` は、機能ごとに各エンジンのどのテストが確かめているかを対応づけています。チェックリストとして使ってください。

立ち上げの順番の目安：Core のテスト → CPU スプライトのフィクスチャを再生 → 持ち主の行列と座標 → Game I/O とイベント → ソートとバウンズ → モデルとリボン → エンジンのメッシュ → 自分のバックエンドでシェーダー → GPU パーティクル → ライブプレビュー。

## まだ共通化されていない部分 {#known-gaps}

次の部分はまだ Core で共通化されていないので、新しいアダプターでも書き直す必要があります。Core へ移す最初の候補です。

- **GPU プログラムの JSON**（スコープごとの GPU コンテナー、プログラムのマニフェスト、レンダー設定。カーネル、リソース、レンダラーの割り当て、トポロジーの描画、流体、生成テクスチャの割り当て）は Core が読み取って検査します。**`readGpuPayload`**（`liberafx/gpu/LbGpuPayload.h`）か **`libera_gpu_payload_read`**（`LbInteropGpuPayload.h`）を使ってください。テクスチャ、マテリアル、メッシュは識別子の文字列のままで、エンジン側で解決します。スコープの外にあるプログラムひとつ（プログラムひとつから作るエンジンのアセット）は **`readGpuProgram`** / **`libera_gpu_payload_read_program`** で読みます。組み込みの 3 つのアダプターはどれもこれらを使っています。レンダー設定は Core が記述します（`describeRender`、C ABI では `LbInteropDrawDescription.h` の `libera_render_describe`）。3 つのアダプターはこれだけで読みます（Godot は GPU ペイロードのスプライトのマテリアルとモデルの記述も、CPU のレンダラーと同じ解決処理に Core の型のまま渡します）。プロシージャルのリソースも同じ記述に含まれます。Core が定義ごとにデコードして、入力、テクスチャのスロット、描画からの参照を検査し、変化しないリソースの識別子と保持するバイト数を計算します（`RenderDescription::procedural`、C ABI では `libera_render_description_procedural*`）。3 つのアダプターは、これをもとにプロシージャルのアダプターでメッシュとテクスチャを作ります。
- **描画順とバウンズをエンジンの並べ替えとカリングに渡す部分** は、各アダプターのエンジン側のコードです。その元になる規則（並べるためのずらし、バウンズの箱）、カメラのビュー、持ち主の不連続、`QueueRejected` の再試行、発生の時間窓は Core にあり（`FrameInputs`、`LbDrawPlacement.h`）、組み込みの 3 つのアダプターもそれを使っています。
- Unreal のビルドは、ファイルごとのラッパーで Core をコンパイルします。Core に `.cpp` を足したらラッパーも足してください（CMake のビルドだけでは足りないことに気づけません）。`-DLIBERAFX_CXX_STANDARD=20` でビルドすると、C++20 でだけ壊れる箇所を Unreal のビルドより先に見つけられます。
