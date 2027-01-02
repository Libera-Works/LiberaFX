---
title: 独自エンジンへの組み込み
---

[ドキュメントのトップ](index.md) · [エフェクトが動くしくみ](how-effects-run.md) · [SDK とランタイムのリファレンス](engine-integration.md) · [エンジンごとの違い](engine-differences.md)

# 独自エンジンへの組み込み

> **対象:** 用意されたプラグインがないエンジンで LIBERA FX のエフェクトを使いたい、エンジンプログラマー向けです。エンジンのレンダラー、アセットパイプライン、ジョブシステムを知っていることを前提にしています。

LIBERA FX は、どのエンジンにも属さない、単体で動くオーサリングツールです。Unreal Engine、Unity、Godot 向けのプラグインは、ランタイムプラグインの **リファレンス実装** です。3 つとも同じ移植可能なランタイム **Core** の上に乗っています。Core はエンジン・JSON・外部ライブラリに依存しない C++17 のライブラリです。

仕事のほとんどは Core が行います。シミュレーション、グラフの評価、描画記述と GPU ペイロードの検証を済ませ、1 フレーム分の GPU の仕事を 1 本のリストにまとめます。プラグイン側の原則は 1 つだけです。**Core に尋ね、返ってきたリストをエンジンのコマンドに変える**ことです。1 フレームのデータがどう流れるかは、先に[エフェクトが動くしくみ](how-effects-run.md)を読んでください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Core がやること、あなたが書くこと {#core-and-adapter}

エンジンに依存しない規則と計算はすべて Core が持ちます。アダプターは、Core とエンジンのファイル・入力・RHI・描画経路をつなぎます。

```text
+-------------------+      入力（時間、変換行列、カメラ、メッシュ、深度）
|  あなたのエンジン  | ------------------------------------------------------+
+-------------------+                                                       v
         ^                                                           +------------+
         |  描画コール、マテリアル、                                  |    Core    |
         |  ソーターとカラー                                          +------------+
         |                                                             |        |
+-------------------+   LiberaGpuWorkList（バッファ、ディスパッチ）    |        |
| GPU 実行部分       | <------------------------------------------------+        |
+-------------------+                                                           |
         ^                                 描画記述、描画順キー、               |
         +----------------------- CPU Particle、イベント、Game I/O -------------+
```

| Core（移植可能・共通） | あなたのアダプター（エンジンごと） |
| --- | --- |
| `.lfxp` パッケージの読み込み（`loadSpawnablePackage`、`Package.h`） | パッケージの読み出しと、エンジンアセットの解決 |
| 再生状態、Signal、ライフサイクル、Spawnable Group、Game I/O（`Player.h`、`GameIo.h`） | 毎フレームのステージまたは `advance` の呼び出し、ゲームの値と Signal の受け渡し |
| CPU Particle、Field、Topology、Point Set、Render Graph の評価 | Core から見えないエンジンデータの受け渡し（持ち主の行列、カメラ、シーン深度、メッシュ、スキン、スプライン） |
| バイナリの描画記述、描画順キー、ビューごとの規則、見えない描画の省略（`Renderer.h`、`LbRenderViews.h`、`LbDrawVisibility.h`） | 結果を頂点・インスタンスバッファやテクスチャへ写し、エンジンのマテリアルで描画を発行し、ソーターとカラーに渡す |
| 1 フレームの GPU の仕事を 1 本の `LiberaGpuWorkList` にまとめる（`GpuWork.h`） | バッファを作り、リソースをバインドし、RHI にディスパッチを記録する GPU 実行部分 1 つ |
| 移植可能なシェーダーモジュール（Vela、`.lsl`、Shader SDK） | 既存の HLSL / GLSL 出力の流用、またはエンジン向けシェーダーバックエンドの作成 |
| ライブプレビュー、Live Game、アセット上書きのプロトコル（`Live.h`、`LivePreview.h`） | TLS WebSocket のコールバックと開発ビルド用のフック（任意） |

目安として、アダプターに *ロジック*（計算式、どの粒を描くかの規則、評価やディスパッチの順番）を書きそうになったら、まず Core を探してください。エンジン側に残る仕事は[アダプターに残る部分](#known-gaps)にまとめています。

## 3 つの段階 {#stages}

組み込みは 3 つの段階に分けて進めます。段階 1 を終えると、GPU 実行部分を書かずに画面へ最初の Particle が出ます。段階 2 で実行部分を 1 つ書けば、GPU の機能を 1 つずつ有効にできます。段階 3 はオーサリング用のツールで、省いてもかまいません。

| 段階 | 終えたときに見えるもの | 書くもの | 必要なヘッダー |
| --- | --- | --- | --- |
| **段階 1：最初の Particle** | 読み込んだ `.lfxp` のエフェクトが再生され、CPU スプライトが描かれる。GPU の仕事リストは不要。 | Core のビルド、エンジンの登録、毎フレームの再生、CPU スプライトの描画、CPU 側のエンジンデータ。 | `Base.h`、`Package.h`、`Playback.h`、`Player.h`、`GameIo.h`、`GlobalGameIo.h`、`StateSignals.h`、`Particles.h`、`Renderer.h`、`Math.h`（または `LiberaFX.h`） |
| **段階 2：GPU** | GPU ソート、GPU Particle、Field、Constraint、メタボール、リボン、流体、Procedural の絵が機能ごとに動く。 | シェーダー出力またはバックエンド、`LiberaGpuWorkList` の実行部分 1 つ、有効にする機能ごとの接続。 | `Gpu.h`、`GpuWork.h`、`Fields.h`、`PointSets.h`、`Constraints.h`、`Collision.h`、`Statistics.h` を追加 |
| **段階 3：ツール** | エディターからのライブプレビュー、開発ビルドでの Live Game、アセットの上書き。省いてもよい。 | ライブプレビューの TLS WebSocket コールバック、Live Game の再生コールバック、ホスト作成前の上書き確認。 | `Live.h`、`LivePreview.h` を追加（開発ビルドのみ `liberafx_live_preview` をリンク） |

3 つのリファレンス実装で、実行部分のファイルは約 240〜950 行です。同じ実行部分のまま、段階 2 の機能を 1 つずつ取り入れられます。

## 段階 1：最初の Particle {#stage-1}

この段階を終えると、書き出した `.lfxp` パッケージを読み込み、ゲームのスレッドで進め、エンジンのマテリアルとソーターで CPU Particle を描けるようになります。

### API を選ぶ {#choose-api}

Core の公開面は 2 つあります。

- **C++**（`Core/include/liberafx/engine/`。機能別のフォルダーに分かれています）：`Host/LbSpawnableHost.h`、`Package/LbSpawnablePackage.h`、`Renderer/LbRenderGraph.h`、`Particles/LbCpuParticles.h`、`Renderer/LbRenderViews.h` と関連ヘルパー。Unreal Engine と Godot のリファレンス実装が使っています。エンジンが C++ で Core を一緒にビルドする場合に向きます。これらのヘッダーはバージョン間で変わることがあります。
- **C ABI**（`liberafx/LiberaFX.h` が下のすべてを含みます。使うヘッダーだけを含めてもかまいません）：共有ライブラリ `liberafx_native` が公開します。Unity のリファレンス実装はこれだけを使います。マネージドやスクリプトのホスト、安定したバイナリ境界が必要な場合に向きます。すべての呼び出しが `LiberaResult` を返し、ハンドルは不透明な 64 ビット値です。起動時に `libera_abi_version` を確認してください。`liberafx/` 以下の各ヘッダーは単独で C99 としてコンパイルできます。

<details markdown="1">
<summary><code>liberafx/</code> 以下のすべての C ABI ヘッダー</summary>

| エントリ | C ABI アダプターで使えるもの |
| --- | --- |
| `Base.h` | 公開と呼び出し規約のマクロ、ハンドル、結果コード（`LIBERA_OK` など）、値（`LiberaValue`）、`libera_abi_version` |
| `Package.h` | パッケージ・バンドル・ライブラリの読み込み（`libera_package_read_info` など）、アセットの上書き（`libera_asset_override_*`）、プラットフォームプロファイル（`.lfxprofile`、`libera_runtime_profile_*`） |
| `Playback.h` | スポーナブルホストとプール、Effect World、時間、品質、固定ステップ、終了、イベント、テンプレート、予算。準備済み再生キャッシュ（`libera_prepared_cache_*`、互換取得を含む）、ジョブシステム向けの Effect World オプション（`libera_effect_world_create_ex`、統計）、すべてのホストオプション（`LiberaSpawnableHostOptions`、`libera_spawnable_host_create_ex`）、プロファイル適用 |
| `Player.h` | 動いているゲームの再生管理：開始、停止、やり直し、終了、一時停止、エラー、全エフェクトのフレーム、通知順（[下記](#playback)） |
| `GameIo.h` | Game I/O のプロパティと Signal、フレーム入力（`libera_frame_inputs_*`）、ゲームタグ |
| `GlobalGameIo.h` | すべてのエフェクトで共有する値と Signal（[下記](#global-game-io)） |
| `StateSignals.h` | グラフにノードを置かずに受け取る状態通知（`LIBERA_STATE_GONE`、`_HIDDEN`、`_SHOWN`、`_PAUSED`、`_RESUMED`）（[下記](#state-signals)） |
| `Particles.h` | CPU Particle の数、読み出し、時間、イベント |
| `PointSets.h` | Point Set の入力（メッシュ、スキン、モーフ、カーブ、点、テクスチャ）、共有 Point Set、GPU Point Set |
| `Fields.h` | World Field、外部形状と Field 問い合わせ、GPU・Fluid・Particle Field ソース、Fluid 2D / 3D の設定・光・描画、Fluid Field のグリッドとグリッドプール（GPU ステップ自体は `GpuWork.h`） |
| `Constraints.h` | GPU プログラムの Constraint データ |
| `Collision.h` | CPU Particle が衝突するシーン深度 |
| `Renderer.h` | 描画：`liberafx/renderer/` 以下のすべてを含む（Renderer の種類ごとに 1 ファイル） |
| `renderer/RenderGraph.h` | Render Graph の評価とパーティクルの描画順（ソート） |
| `renderer/Draw.h` | 共通の描画情報：描画記述、LOD と Feature Level、可視性、Render View の規則（名前、カメラ一覧、ステレオ中心、同一ビュー判定）、描画バウンズ、ポストプロセスエントリ |
| `renderer/Sprite.h` | スプライト、スプライトアニメーションのサンプル（`libera_particle_sprite_animation_*`、マテリアルのフリップブックチャンネルを含む）、CPU スプライトを GPU スプライト経路で描く関数（`libera_render_description_draw_cpu_sprite_gpu`、`libera_cpu_sprite_gpu_pack`、Auto バウンズヘルパー） |
| `renderer/Procedural.h` | Procedural のモデルとピクセル、不変リソースの識別子（`libera_render_description_procedural*`、`libera_procedural_adapter_*`）、ジオメトリ計画、パーティクルのマテリアル値 |
| `renderer/Metaball.h` | メタボールのメッシュ |
| `renderer/VertexAnimation.h` | テクスチャで動くモデルのファイルとフレーム |
| `renderer/Ribbon.h` | リボン（`libera_ribbon_*`、`libera_ribbon_adapter_*` が描画記述とホストから帯を生成。`viewDependent` が 0 でないときは `libera_ribbon_adapter_build_view` で追加カメラ 15 台まで再生成。見えないリボンは `libera_ribbon_adapter_set_build_mesh` で省略し `libera_ribbon_adapter_build_pending` で必要時に生成。法線は `libera_ribbon_adapter_set_surface_normals` と `libera_ribbon_adapter_surface_normals`。`libera_ribbon_adapter_camera`、`libera_ribbon_adapter_decide_strip`、`libera_ribbon_adapter_write_strip` で自分のバッファへ直接出力）と Topology 沿いのリボン（`libera_ribbon_topology_*`、`LiberaTopologyComputeExecutor`） |
| `renderer/Decal.h` | CPU または GPU Particle の Render Graph 行から作るデカールの箱（`libera_decal_boxes`）。箱ごとにエンジンのデカールを配置。どれが上になるかは `libera_decal_sort_order` |
| `renderer/Project.h` | プロジェクト独自の Renderer：`LIBERA_DRAW_PROJECT` 描画の 1 フレーム分をエンジンの軸・単位の配列で受け取る（`libera_renderer_frame_*`）ほか、名前による登録（`libera_renderers_register`、`libera_renderers_find`） |
| `Gpu.h` | GPU ペイロード、バッチ、GPU Particle レイアウト（`libera_gpu_particle_storage_bytes`）、純粋な GPU 演算 |
| `GpuWork.h` | 1 フレーム分の GPU の仕事を 1 本のリストにする API：実行部分向けのリソース、ディスパッチ、定数、繰り返し、読み戻し（Render Graph、ソート、スプライトとモデルのインスタンス、マテリアルパラメーター、メタボール、固定ステップ補間、描画バウンズと到達範囲、Point Set ソース、Constraint、Field ソース、GPU および CPU-compute リボン Topology、Fluid 2D / 3D ステップとライトグリッド、フェイクライト、Procedural Texture の帯ベイク） |
| `Vm.h` | スポーナブルホストより下層のプログラム・インスタンス・ジェネレーター、ツール向け演算評価（`libera_vm_operation_info`、`libera_vm_evaluate`、`libera_builtin_node_evaluate`） |
| `Math.h` | 座標基底（`libera_coordinate_convert`）、F-Curve のサンプル（`libera_curve_sample`、`libera_curve_expand_weighted`）、共通乱数規則（`libera_random_*`）、決定性チェック（`libera_math_determinism_check`）。ビルドのテストで一度呼んでください。Core の CPU 結果は fast-math と融合積和（FMA）を無効にした場合だけ全プラットフォームでビット単位に一致します。不一致ならコンパイラフラグが `Core/CMakeLists.txt` と違っています |
| `CustomNodes.h` | 実行時のカスタムノード登録（`libera_custom_nodes_register`）。ABI v2：値は `float`、各ポートは `LiberaVmType`（Float〜Float4、Int32、行優先 Matrix3x3/3x4/4x4）を持ち、入力最大 16・出力最大 8 を `inputSlots` / `outputSlots` で指定。省略可能な `functionBatch` は SoA 列を受け取ります。`time` は Particle ステージ内も含め、エフェクトまたは Spawnable インスタンスの秒数です（粒の経過時間が必要なら **Particle Age** を入力につなぎます）。`lanes` + `parallelFor` + `parallelForUser` または `workerThreads` で、単独ホストにゲームのスレッドを渡せます（[スレッド](#threads)） |
| `Statistics.h` | カウンター、制限、コスト計測、プロファイラーマーカー |
| `Live.h` | Live Game、ライブプレビューのプロトコル（フレーム、連番カーソル、コールバック振り分け、プレビュー時計、招待、ライブ再起動判定：`libera_preview_*`）、実行デバッグフック |
| `LivePreview.h` | ライブプレビューのクライアント全体：検出、検証、接続、受信（`libera_live_preview_*`）。`LiberaFX.h` や `liberafx_native` には入らない別ライブラリ `liberafx_live_preview` で、エディターと開発ビルドのみにリンクします |

</details>

### Core をビルドする {#build-core}

ビルド方法は 3 つあります。どれを選んでもプリプロセッサ定義の設定は要りません。

| 方法 | 向いている場合 | リンクするもの |
| --- | --- | --- |
| [DLL](#build-dll) | C# やスクリプト言語から使う、またはエンジンを再ビルドせずに Core だけ差し替えたい | `liberafx_native` |
| [静的リンク（CMake）](#build-static) | エンジンを CMake でビルドしている | `liberafx_static` |
| [ソースを自分のプロジェクトに入れる](#build-sources) | Visual Studio ソリューションなど独自のビルドシステムを使っている | なし（自分のモジュールに組み込む） |

#### DLL {#build-dll}

```sh
cmake -S Core -B build
cmake --build build --config Release --target liberafx_native
```

インクルードパスに `Core/include` を追加します。Windows では `build/Release/liberafx_native.lib` をリンクし、`liberafx_native.dll` を実行ファイルの隣に置きます。DLL が公開するのは C ABI のみです。

#### C# から DLL を使う {#csharp}

`DllImport` を自分で書く必要はありません。`Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs` をプロジェクトにコピーしてください。C ABI の全関数・構造体・列挙型がヘッダーから生成されており、Unity への依存はありません。C# 9 と `AllowUnsafeBlocks` が必要です。このファイルとネイティブライブラリは同じリリースから揃えてください。

```csharp
fixed (byte* bytes = package)
    LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.Length, 0, 0, 128, 10000, out var host);
```

名前はヘッダーと同じで、型だけ先頭の `Libera` が `Native` に変わります。使い方はヘッダーのコメントがそのままリファレンスになります。呼び出し時のコピーやメモリ確保はありません。`Samples/OwnEngine.CSharp` に再生するコンソールサンプルがあります。ライブラリを実行ファイルへ静的リンクする場合は `LIBERA_NATIVE_INTERNAL` を定義してください。

#### 静的リンク（CMake） {#build-static}

```cmake
set(LIBERAFX_BUILD_INTEROP OFF)   # DLL を作らない
add_subdirectory(<path>/Core liberafx)
target_link_libraries(my_engine PRIVATE liberafx_static)
```

プロジェクトで C と CXX の両言語を有効にしてください。`liberafx_static` には C++ クラスと C ABI のすべてが入っています。

#### ソースを自分のプロジェクトに入れる {#build-sources}

`Core/Source` 以下の `.cpp` を、`Gpu/LbInteropGpuReference.cpp` を除いてすべて追加します（除く 1 ファイルは CMake が生成するファイルを必要とし、ツール向け関数 `libera_gpu_pure_operation` 1 つだけです）。そのうえで次を設定します。

| | Visual Studio | GCC、Clang |
| --- | --- | --- |
| インクルードパス | `Core/include` | `Core/include` |
| 言語 | `/std:c++17` 以上、`/EHsc`、`/utf-8` | `-std=c++17` 以上 |
| 浮動小数点 | `/fp:precise`（既定値） | `-ffp-contract=off -fno-fast-math` |
| リンク | `advapi32.lib` | スレッド |

高速浮動小数点を使うとマシンごとに結果が変わります。Visual Studio では `/fp:fast` を指定するとエラーでビルドが止まります。

Core を含む自分の **共有** モジュールから C 関数をエクスポートする場合は、モジュール全体で `LIBERA_INTEROP_API` を自分のエクスポート用マクロとして定義します（Unreal Engine のリファレンス実装もこの方法です）。`LIBERA_INTEROP_BUILD` は `liberafx_native` のビルド専用です。

#### ビルドを確かめる {#check-build}

```c
#include <liberafx/LiberaFX.h>
#include <stdio.h>
int main(void) { printf("%u\n", (unsigned)libera_abi_version()); return 0; }
```

これがリンクできて番号が出力されればビルドは通っています。新しいコンパイラやプラットフォームでは続けて Core のテストを動かしてください。エンジンは要りません。

```sh
cmake -S Core -B build -DLIBERAFX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

そのほかの CMake オプション：`LIBERAFX_PROJECT_NODE_SOURCES`（プロジェクト固有の C++ ノード）、`LIBERAFX_BUILD_BENCHMARKS`、`LIBERAFX_MATH_FORCE_SCALAR`（特殊なターゲット向けに SIMD を無効化）、`LIBERAFX_CXX_STANDARD`（`17`、または C++20 でビルドする `20`）。

### エディターにエンジンを登録する {#engine-definition}

エディターは JSON ファイルから対象エンジンを認識します。リファレンス用の定義は `Assets/Engines/unreal.json`、`unity.json`、`godot.json` です。自分のエンジン用ファイルは `%LOCALAPPDATA%\LiberaFx\Engines\`（または `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines\`）に置きます。

```json
{ "id": "MyEngine", "displayName": "My Engine", "fileSuffix": "myengine",
  "bindingFormat": "myengine.path.v1", "binding": "path", "pathPrefix": "content/",
  "coordinates": { "axes": [1, 3, -2], "unitsPerMetre": 100 },
  "renderers": [
    { "id": "deferred", "name": "Deferred", "engineName": "deferred", "featureLevel": 3, "features": {
      "cpuSprites": { "is": "yes", "from": "run" },
      "decals": { "is": "yes", "from": "code" } } },
    { "id": "forward", "name": "Forward", "engineName": "forward", "featureLevel": 3, "features": {
      "cpuSprites": { "is": "yes", "from": "run" },
      "decals": { "is": "no", "from": "code", "then": "leftOut" } } } ],
  "preview": { "capability": "myenginePackagePreview", "framing": "package", "signalControl": "myengine_preview_signals" } }
```

- `id`：アダプターが[ライブプレビュー](#live-preview)へ接続するときに名乗るエンジン名です。
- `fileSuffix`：書き出すパッケージ名に使われます（例：`Fire.myengine.lfxp`）。インポーターは、3 つのリファレンス実装と同じく他エンジン向けパッケージを拒否してください。メタデータは `libera_package_read_info`（`Package.h`：対象エンジン、バージョン、テンプレート数、Game I/O ポート数、`LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE` や `LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE` などのフラグ）か、C++ の `loadSpawnablePackage` の `targetEngine` で読みます。ヘッダーを自前で読まないでください。インポート時に `libera_package_read_needs`（C++ では `readPackageNeeds`）で深度テクスチャやデカールなどの要求を調べ、プロジェクト設定と合わなければ警告してください。
- `binding`：`path`（`pathPrefix` 付きのパス文字列で参照）または `engine`（エンジンが不透明な識別子を解決）。
- `coordinates`（必須）：エンジンの座標系です。`axes` はエフェクトの X（右）・Y（上）・Z（前）がエンジンのどの軸に対応するかを示します（`1`、`2`、`3` が X・Y・Z、マイナスで反転、各軸 1 回ずつ）。`unitsPerMetre` は 1 m が何単位か（`1e-9`〜`1e9`）です。上の例は Z アップ・左手系・センチメートル（上が `+Z`、前が `−Y`）です。エディターは不正な基底を拒否し、左右手系を割り出して（`libera_target_engines`）、アダプターが送る Engine Mesh をこの基準で変換します（そのため `asset_mesh` の応答では `axes` と `unitsPerMetre` を省略できます。異なる値を返した場合はそのメッシュだけ応答の値を使い、警告をログに出します）。実行時は同じ値を `setCoordinateBasis` で Core に渡してください（[単位](engine-differences.md#units)）。
- `renderers`（必須、1 つ以上）：エンジンのレンダラー一覧と対応機能です（[下記](#renderers)）。
- `preview`（任意）：[ライブプレビュー](#live-preview)の設定です。`capability` はパッケージプレビューを求める hello の機能名、`framing` は `package`（Program フレームがパッケージ本体）または `packageWithBindings`（`LFXU`、リソースバインディング JSON、パッケージの順）、`signalControl` は Editor Send の制御メッセージ名、`projectResources: false` はプロジェクト単位のリソース解決がないエンジン、`parameterDeltaCapability` はパラメーター差分を受け取る機能名です。`preview` がないとエディターはパッケージを送りません。

パッケージはエディターの書き出しかコンバーターで作ります（[一括変換](batch-conversion.md)）。エフェクトはマテリアル・メッシュ・テクスチャを不透明な **識別子文字列** として持ち、アダプターが解決します（リポジトリの `docs/design/engine-resources.md` と `docs/asset-references.md` を参照）。

#### レンダラー {#renderers}

ゲームで使えるレンダラーを列挙します（ふつうは Deferred と Forward。Forward+ は Forward に含めます）。1 種類だけならそれだけを書いてください。知らない項目や機能名があるファイルは、その名前を示して読み込みが拒否されます。

<details markdown="1">
<summary>レンダラーの項目と機能キー一覧</summary>

- `id`：プロジェクトとエフェクトに保存されるため固定します。`name` はエンジン名の横に表示され、`engineName` はエンジン内部での呼び名です。
- `featureLevel`（必須）：`3`（フル）、`2`（控えめ）、`1`（最小）のどれか。プロジェクトでレンダラーをまとめて扱うための LIBERA FX 独自の段階であり（プロジェクト側で変更可）、Direct3D の Feature Level や個別の描画可否とは別です。
- `usual: true`（任意）：新規プロジェクトで既定チェックが付きます。`note`（任意）：設定画面に添える 1 文です。
- `features`：機能ごとの対応状況を書きます。省略した機能は「不明」になるため、短いファイルでも誤った主張になりません。キーは `cpuSprites`、`cpuModels`、`cpuRibbons`、`cpuMetaballs`、`gpuParticles`、`gpuSurfaceMaterials`、`fluids`、`stillTextures`、`movingTextures`、`proceduralMaterials`、`openOpacity`、`depthFade`、`decals`、`decalFluidTextures`、`sceneDepth`、`postProcess`、`renderTargets`、`renderTargetModels`、`distortion` です（[各機能の意味](engine-differences.md#renderers)）。
- `is`：`yes`、`limited`、`no`、`unknown`。`from`：`run`（実機確認済み）または `code`（コード確認）。`run` には `check` でテスト名を添えられます。
- `then`（`is` が `no` のとき必須）：`leftOut`（残りは再生する）または `effectDoesNotStart`（開始しない）。
- `why`：制作者に見せる 1 文（制限・理由・必要な設定）。

</details>

### エフェクトを再生する {#play-effect}

`.lfxp` パッケージを読み込み、ホストを作って毎フレーム進めます。

**最小アダプターから始めてください。** `Core/examples/MinimalAdapter/MinimalAdapter.c` は、エンジンなしで C ABI だけを使ってパッケージを再生します。スコープごとの描画記述・Procedural リソース・GPU ペイロードを読み（`libera_render_describe`、`libera_render_description_procedural*`、`libera_gpu_payload_read`）、フレームループを回し、ライフサイクルイベントでスコープを開閉し、バッファを埋める箇所で粒の数をログに出します。ネイティブテストと一緒にビルドされ（`liberafx_minimal_adapter <package.lfxp> [frames] [fps]`）、ログ出力の各段を自分のエンジンコードへ置き換えていけます。

```cpp
#include <liberafx/engine/Package/LbSpawnablePackage.h>
#include <liberafx/engine/Host/LbSpawnableHost.h>

liberafx::SpawnablePackage package;
if (liberafx::loadSpawnablePackage(bytes, size, package) != liberafx::Result::Ok) { /* 報告 */ }
std::unique_ptr<liberafx::SpawnableHost> host;
liberafx::SpawnableHostOptions options; // テンプレートごとの同時数、メモリ予算、イベントと命令の予算
liberafx::SpawnableHost::create(std::move(package), options, host);
host->advance(0.0, 0.0);                 // 最初のフレームでルートが時刻 0 から始まる
```

C ABI では `libera_spawnable_host_create(bytes, size, maxActivePerTemplate, memoryBudgetBytes, eventCapacity, instructionBudget, &host)` と `libera_spawnable_host_advance(host, time, delta)` です。

メモリ上限は Spawnable テンプレートごと（既定 4 MiB）です。インスタンス枠は 1 つあたり通常 1〜3 KiB で、必要時に倍増する（1、2、4、8…）ため、使用量は再生中インスタンスの最大 2 倍になり得ますが、メモリ上限と `maxActivePerTemplate` は超えません。イベントキューは小さく始まり必要時に伸びます。`eventCapacity` は未読イベント数のしきい値で、達すると `advance` が取り出しを求めます。上限を超えた Spawn は作られず数えられ、エフェクト自体は続きます（`libera_spawnable_host_counters`、`libera_spawnable_host_instance_limit_report`、`libera_spawnable_host_copy_group_name`）。

#### たくさんのエフェクト：再生の管理を Core に任せる {#playback}

ゲーム内で多数のコンポーネントがエフェクトを再生する場合は、`liberafx/Player.h` の **ステージ** と **プレイヤー** を使います。開始・停止・やり直し・終了・一時停止・エラーの挙動を Core が決め、全エフェクトをまとめて進め、イベントをいつも同じ順番で届けます。3 つのリファレンス実装もこの構成です。

| | 数 | 役割 |
| --- | --- | --- |
| ステージ（`LiberaStageHandle`） | 動いているゲームに 1 つ | 全エフェクトのフレーム進行とイベント一覧 |
| プレイヤー（`LiberaPlayerHandle`） | コンポーネントに 1 つ | 再生状態（待機、読み込み中、再生中、終了中、終了、失敗） |

**開始。** `libera_player_play` が新しい再生にホストが要るかを返します。要るときはホストを作り、シード・品質・Input Property を設定して `libera_player_begin` に渡します（所有権はプレイヤーへ移るため、自分では解放しません）。読み込みに失敗したら `libera_player_fail` を呼びます。やり直すときは先に `libera_player_stop` を呼びます。

**フレーム。** 何も再生していないときや一時停止中も含め、毎フレーム次の順で呼びます。

| | 呼ぶ関数 | すること |
| ---: | --- | --- |
| 1 | `libera_stage_add` | コンポーネントごとに 1 回、経過秒数とタイムスケールを渡す。待機中・一時停止中は Core が省く |
| 2 | `libera_stage_begin_frame` | 返ってきたプレイヤーごとに持ち主の変換・カメラ・ポーズなどの入力を書く |
| 3 | `libera_stage_advance` | なし。別スレッドで呼んでもよい |
| 4 | `libera_stage_scopes` | Spawnable インスタンスの描画用データを作成・破棄し、描画する |
| 5 | `libera_stage_next_event`（空になるまで） | ゲームのハンドラーを呼ぶ。ハンドラー内で開始・停止・解放してもよい |
| 6 | `libera_stage_end_frame` | なし。ハンドラーが例外を投げた場合も必ず呼ぶ |

インスタンス・Signal・プロパティ・エラー・終了の通知は、`libera_player_set_heard` で指定したものだけが届きます。Gone・Hidden・Shown・Paused・Resumed を受け取るには[状態通知のストア](#state-signals)をステージへ渡します。`Core/examples/MinimalAdapter/PlaybackAdapter.c`（`liberafx_playback_adapter <package.lfxp>`）が 2 コンポーネントの完全な例です。ホストを自分で直接進めることもできますが、その場合はこれらの状態管理をアダプター側で行います。

#### フレームの流れ {#frame-loop}

リファレンス実装と同じ次の順番を毎フレーム守ってください。

1. 進める前に **入力を渡す**：
   - 持ち主の行列・カメラ・不連続は **`FrameInputs`**（`liberafx/engine/Host/LbFrameInputs.h`、C ABI `libera_frame_inputs_*`）で渡します。`beginFrame` を呼び、`cameraViews` が要求するカメラと持ち主の変換（親の識別子つき）を渡して `publish` します。`needsLight` が真のときは、シーンのメインのライト（自分の軸でのライトへの向きと、線形の色）も、その前に `setLight` で渡します。ライトがなければ、エフェクトは黒を読みます。カメラカット（エンジン通知または `cameraCutDistance` 超え）、テレポート、付け替え、ゲームからの不連続通知は Core が判定して `__LFX_CAMERA*` と `__LFX_DISCONTINUITY*` に書き込み、Owner Matrix もパッケージが読むときだけ書きます。エフェクトはメートル・X 右・Y 上・Z 前で作られているため、エンジンの符号付き軸と単位を一度 `setCoordinateBasis` で伝えます（[座標と単位](engine-integration.md#coordinates-and-units)）。
   - スキンのポーズ、モーフの重み、スプライン、ゲームの点（[エンジンのデータ](#engine-data)）。
   - 品質ティアとタイムスケール（`setHostQuality`、`setTimeScale`）。
   - 使用中のレンダラー：初回 advance の前に 1 回、切り替わったときにもう一度、`setRenderer(id)`（`libera_spawnable_host_set_renderer`）へエンジン定義の `id` を渡します。Core が Feature Level に変換してオフの機能を止めます。知らない `id` のときは何も止めず、`rendererWarning()`（`libera_spawnable_host_copy_renderer_warning`）をエフェクトごとに 1 回ログへ出します。ライブプレビューの hello でも同じ `id` を `renderer` として送ります。
   - 再生シード：初回 advance の前に 1 回渡します（`setSeed`、C ABI `libera_spawnable_host_set_seed`）。`libera_package_seed_source` で出所を確認します。`LIBERA_SEED_FIXED` は渡さず、`LIBERA_SEED_SHARED` は `libera_random_initial_game_seed()` から始まる `libera_random_play_seed(gameSeed, counter++)`、`LIBERA_SEED_TRULY_RANDOM` は `libera_random_truly_random_seed` を使います。配置したエフェクトにゲームが指定したシードが優先されます（[ゲームのシード](time-and-determinism.md#game-seed)）。ルートの GPU プログラムには `instanceSeed()`（`libera_spawnable_host_instance_seed`）を、生成されたインスタンスには Spawn イベントの `seed` を、それぞれ `systemSeed(nodeId, seed)`（`libera_spawnable_host_system_seed`）に通してから `EmitterSeed` として渡します。`takesShared` が立っていれば、その再生が共通の元から取った数を `setSharedSeed`（`libera_spawnable_host_set_shared_seed`）でも渡します。配置したエフェクトのシードや固定のシードを使うときも同じです。1 回の再生で取る数は 1 つだけです。`takesTrulyRandom` が立っている場合は `libera_random_truly_random_seed` を 1 つ引き、`setSeed` のあとで `setTrulyRandomSeed`（`libera_spawnable_host_set_truly_random_seed`）へ渡します（[GPU の乱数](gpu-particles.md#random)）。
2. 単調増加・スケール前の時間と経過時間で **進める**：`advance(time, delta)`。`QueueRejected` が返ったときは `eventCapacity` 以上のイベントが未読のため何も進んでいません。イベントを取り出して同じ時刻で再試行します（最大 16 回）。`host::advanceRetrying(host, time, delta, drain)` がこれを行い、`host::advanceFrame(host, inputs, time, delta, drain)`（C ABI `libera_frame_inputs_advance`）は 1〜3 を 1 回で済ませます（C ABI では `drain` はロック外で呼ばれます）。GPU Particle の発生量は `host::scopeEmissionWindow`（`libera_spawnable_host_emission_window`）から取ります。
3. **出力を取り出す**：`popEvent`（ライフサイクル、生成、終了）、`popGameIoEvent`（Output Signal とプロパティ）、CPU Particle イベント、統計。
4. **描く**：スコープごとに粒を読み、段階 2 では GPU の仕事リストを実行して各 Renderer を描き、必要ならポストプロセスエントリを読みます。
5. **終える**：自然に終わらせる `finish(seconds)`（`libera_spawnable_host_finish`）か、即座に止める `stop()` を使います（[Finish と Stop](signals-and-lifecycle.md#finish)）。ルートが終了したらホストを解放するかプールへ戻します。**Finish State** ノード用に毎フレーム `finishState()`（`libera_spawnable_host_finish_state`）を読み、`FinishTime`（終了中は時間 + 1、それ以外は 0）と `FinishProgress` を GPU パーティクルプログラムと `libera_render_graph_set_finish_state` に渡します。`requested`（C では先頭の値が 2）の後は、ルート GPU システムのイベントスポーンでイベント取り込みビットを立てないでください。

通常のホスト呼び出しは所有スレッド専用で並行には呼びません。複数コアでのシミュレーション共有は[スレッド](#threads)を参照してください。

#### ゲームからエフェクトを操作する {#game-api}

ポートの参照、プロパティの変更、Signal 送信、手動の進行は `GameIo.h` と `Playback.h` で行います。

<details markdown="1">
<summary>作成オプション、プロパティ、数値 ID、手動進行の詳細</summary>

- **作成オプション**：`LiberaInstanceOptions`（`size = sizeof`、ゲームタグ、およびシード・タイムスケール・予算優先度・非表示開始・凍結開始の `flags`）を埋め、`libera_spawnable_host_pool_acquire_with_options` を呼びます。
- **プロパティ**：`libera_spawnable_host_set_game_property` は初回 advance の前でも効くため時刻 0 のバーストから見えます。`libera_spawnable_host_get_game_property` は Input Property なら現在値、Output Property なら直前の完了ステップの値を返します。`libera_spawnable_host_clear_game_property` で始まりの値へ戻します。
- **始まりの値**：再生前に `libera_package_read_game_io_port` でポートの名前・種類・幅・初期値を読めます（インスペクター向け）。エンジンがアセットをロードする時に、スレッドを渡して `libera_effect_read_at_load` を呼んでください。最初の再生に要る物を、そのスレッドの 1 つが全部読み、ゲームは待ちません。アセットがパッケージの plan を自分で持つこともできます（`libera_effect_plan_hold`）。どちらの場合も、再生の開始でも、こうした問い合わせでも、パッケージを読み直さなくなります。インポーターがパッケージを確認済み（`libera_package_may_be_imported`）で、そのバイト列をそのまま保存している場合は、`libera_effect_plan_hold_imported` で持ってください。埋め込まれたライブラリとキーの照合を省くので、大きなパッケージの読み込みが大幅に短くなります。ライブプレビューやゲームが自分で読むファイルなど、それ以外のバイト列には `libera_effect_plan_hold` を使ってください。`LIBERA_GAME_IO_PORT_SETTABLE` のポートは初回 advance の前に `libera_spawnable_host_set_start_game_property` で個体別の初期値を設定できます。実行時にゲームが設定した値が両方に優先します。
- **名前を数値で扱う**：毎フレーム呼ぶ場合は `libera_name_id` で一度だけ番号を取り、`_by_id` 版（プロパティ設定・取得・クリア、Signal 送信、Signal による停止、およびインスタンス版）を使います。ホスト不要で全エフェクト共通ですが、ファイルへ保存しないでください（`0` は名前なし）。
  ```c
  uint64_t speed = libera_name_id("Speed", 5);                                        /* 一度だけ */
  libera_spawnable_host_set_game_property_by_id(host, speed, &value, 1);              /* 毎フレーム */
  ```
- **共有名を数値で扱う**：World Field のタグや Point Set の Shared Points・スロット・メッシュは `libera_shared_name` で番号を取り、`_by_id` 関数へ渡します（`libera_effect_world_set_external_shape_by_id`、`libera_effect_world_query_fields_by_id`、`libera_effect_world_set_shared_points_by_id`、`libera_spawnable_host_set_gpu_field_source_by_id`、`libera_spawnable_host_set_fluid_field_source_by_id`、`PointSets.h` の各関数）。ごくまれに衝突すると 2 つ目が `0` になり接続されず、`libera_spawnable_host_point_set_message` が両方の名前を知らせるので片方を改名してください。
- **初回 advance と状態**：初回 advance 前の Signal は `LIBERA_NOT_READY` を返します。`libera_spawnable_host_game_state` は非表示・凍結・停止/終了中/終了済みのビットを返します。すでに終わったエフェクトへの Stop と Finish は `LIBERA_OK` です。
- **手動で進める**：遠いエフェクトを間引くには、`libera_effect_world_advance` で省くフレームに `LIBERA_FRAME_HOLD`（Field はワールドに残ります）、N フレームごとに溜まった `delta` で `LIBERA_FRAME_ALL_STEPS` を渡します。ワールドなしでは `libera_spawnable_host_advance_by(host, seconds)` を使います（1 回最大 10 秒、`LIBERA_ADVANCE_BY_MAXIMUM_SECONDS`。さらに進めるには複数回呼びます）。
- **ワールドの経過時間**：`libera_effect_world_advance` の最後の引数はワールド全体の経過時間（通常はフレームの経過時間）で、残響する World Field はこの時間で古くなります。エフェクトがないフレームは `libera_effect_world_pass_time(world, delta, &left)` を呼び、`left` が `0` になったら止めてかまいません。
- **固定ステップ**：固定ステップのあるエフェクトは、入力の変化時刻が同じなら合計時間に対してどう分割しても同じ結果になります。ない場合は長い advance が 1 つの長いステップになります。

</details>

#### すべてのエフェクトに共通の値と Signal {#global-game-io}

`GlobalGameIo.h` が[グローバルゲーム I/O](game-io.md#global-game-io)のストアを持ちます。動いているゲームごとに 1 つ、プレビューごとに別の 1 つを作ります。

```c
LiberaGlobalIoHandle globals;
libera_global_io_create(&globals);
libera_global_io_load_list(globals, list, listByteCount, message, sizeof message); /* 名前と初期値。LiberaFxConverter globals-list で作る */
libera_effect_world_set_global_io(world, globals);                    /* 1 つのストアを複数のワールドで使える */
```

<details markdown="1">
<summary>グローバルゲーム I/O の到達タイミング、スレッド、不一致チェック</summary>

- **届く範囲**：ストアを設定したワールドのエフェクト（単独ホストは `libera_spawnable_host_set_global_io`）に届きます。ストアがないエフェクトはパッケージ内の値で動きます。
- **設定と送信**：`libera_global_io_set_property`、`_get_property`、`_clear_property`、`_fire_signal` は 16 バイト ID を受け取ります。ID と型付き C 関数はコンバーターの [`globals` コマンド](batch-conversion.md#globals)が生成します。
- **到達時点**：advance の開始時に値、続いて呼び出し順の Signal を取り込みます。advance 中の変更は次の advance に効きます。`LIBERA_FRAME_HOLD` はどちらも受け取りません。エフェクトを進めないフレームでは `libera_effect_world_skip_global_signals` を、単独ホストの一時停止解除時には `libera_spawnable_host_skip_global_signals` を呼んでください。進めないワールドは最新 1024 件の Signal を保持し、古いものは `libera_global_io_statistics` の `droppedSignals` に数えます。
- **スレッド**：設定・送信・受信はどのスレッドからいつでも呼べ、advance を待ちません。
- **受信**：各 advance のあと、`has` が `0` になるまで `libera_global_io_next_signal` を呼びます。順番はフレーム内のエフェクト順、その中では送信順です。`LiberaGlobalSignal` には ID、ホスト（解放済みなら `0`）、エフェクト時刻、値、`position[3]` が入ります。
- **終了時の取りこぼし防止**：ゲームの呼び出しで終了し二度と advance しないホストは、`libera_spawnable_host_hand_over_global_signals` で送信済み Signal を渡します。
- **要否と検査**：`libera_spawnable_host_uses_global_io` でストアの要否を、`libera_global_io_describe` で ID の情報を調べられます。型の不一致は `libera_global_io_statistics` と `libera_spawnable_host_global_io_mismatches` で確認できます（不一致のエフェクトは再書き出しまでパッケージの値を使います）。
- **Signal の位置**：`LiberaGameIoEvent` と `LiberaGlobalSignal` の `position[3]` はエフェクト空間の絶対位置です（[Signal の位置](game-io.md#signal-position)）。World Position と同じように変換してください。

</details>

#### どのエフェクトのものか、もう無いのか {#state-signals}

`LiberaGameIoEvent` と `LiberaGlobalSignal` には、プロセス内で一意の再生番号 `effectId`（`libera_spawnable_host_effect_id` でも取得可）と、送信した Spawnable Group インスタンスの番号 `instanceNumber`（エフェクト自身、またはグループ外で待機した後は `0`）が入ります。`StateSignals.h` を使うと、グラフにノードを置かずに終了・非表示・一時停止を検知できます。

```c
LiberaStateSignalsHandle states;
libera_state_signals_create(&states);
libera_state_signals_set_heard(states, 1); /* 聞く相手がいる間だけ。いなければ何も作られません */
libera_spawnable_host_set_state_signals(host, states);

/* 1 フレームに 1 回、advance の後に。ゲームの一時停止中も呼びます */
libera_state_signals_collect(states);
/* 1. libera_state_signals_next_state を、無くなるまで */
/* 2. エフェクトの Signal（エフェクト自身のものとグローバルのもの） */
/* 3. libera_state_signals_next_gone を、無くなるまで */
```

<details markdown="1">
<summary>状態通知の種類と規則</summary>

| 種類 | いつ届くか |
| --- | --- |
| `LIBERA_STATE_GONE` | Play または 1 つのインスタンスが終わったとき。1 回だけ届き、以降同じ ID は来ません。 |
| `LIBERA_STATE_HIDDEN`、`_SHOWN` | ゲームまたは予算によってエフェクト全体の描画が止まった・再開したとき。 |
| `LIBERA_STATE_PAUSED`、`_RESUMED` | エフェクト自身の時間が止まった・再開したとき。 |

- **知らない値は無視する**：将来の版で種類や理由が増えることがあります。
- **理由**：Gone には理由（自然終了、停止、持ち主の消失、失敗、インスタンスの無効化）が付きます。まだ動いているホストを解放する前に `libera_spawnable_host_end_play` で理由を伝えてください（省略時は持ち主の消失になります）。
- **インスタンス**：過去に Signal を送ったインスタンスだけが通知されます。エフェクト全体が終わるときは `instanceNumber == 0` の Gone 1 つですべてを表します。
- **エンジン側の状態と逆引き**：持ち主の非表示やゲームの一時停止は `libera_spawnable_host_set_owner_state` で伝えます。ID からホストを引くには `libera_state_signals_find` を使います（終了後は `0`）。

</details>

#### Signal と一緒に届く出力プロパティ {#signal-properties}

[Output Signal に添えられた Output Property](game-io.md#signal-properties) は、イベントから名前で直接読みます。

```c
double values[16];
uint32_t width;
libera_spawnable_host_game_io_event_property(host, &event, "Strength", values, &width);
libera_global_io_signal_property(globals, &signal, "Strength", values, &width); /* グローバルの Output Signal */
```

<details markdown="1">
<summary>有効期間、エラー、グラフィックスなしサーバーの警告</summary>

- `libera_spawnable_host_get_game_property`（advance の最終ステップの値）とは異なり、Signal が送られたステップとインスタンスの値が返ります。
- 値はイベントを受け取ってから最初の advance（グローバル Signal はそのワールドの最初の advance）まで残ります。停止後も読めますが、期限を過ぎると `LIBERA_NOT_READY` になります。
- `LIBERA_NODE_NOT_FOUND` は該当する Output Property がない場合、`LIBERA_QUEUE_REJECTED` は未読のプロパティ付き Signal が上限を超えた場合です（[上限](limits-and-costs.md)）。
- `libera_spawnable_host_copy_output_signal_names` はホストの Output Signal 名を 1 行 1 件で返します（Spawnable Group 内も含む）。
- `libera_spawnable_host_copy_no_graphics_warning` は、CPU 側が GPU 読み戻しに依存するときにサーバー向け警告を返します（依存がなければ空）。
- Output Property と Output Signal の両方を持たないエフェクトは何もコピーしません。持つものだけ、Signal を送ったステップと送り主ごとに 1 回コピーします。

</details>

#### パッケージが必要とするもの {#dependencies}

`libera_package_read_info` が `dependencyCount` を埋め、`libera_package_read_dependency(bytes, size, index, &entry)` が `LiberaPackageDependency`（先に `structSize` を設定）を 1 件ずつ返します。インポート時や読み込み時に不足アセットを検出できます。

<details markdown="1">
<summary>依存の種類と強さ</summary>

| `kind` | 意味 | `id` | `name` |
| --- | --- | --- | --- |
| `LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT` | このエフェクト内で再生するエフェクト。中身はパッケージ内にあり、元のエフェクトを示す。 | アセット ID | 名前 |
| `LIBERA_PACKAGE_DEPENDENCY_RESOURCE` | パッケージが使うエンジンアセットやリソース。 | リソース ID | 名前 |
| `LIBERA_PACKAGE_DEPENDENCY_READ` | 読むタグ（`category`：particles / fields / fluids / game）。弱い依存で、出し手がなければ空。 | 0 | タグ |
| `LIBERA_PACKAGE_DEPENDENCY_PUBLISH` | 出すタグ。 | 0 | タグ |

`strength` は `LIBERA_DEPENDENCY_HARD`（再生に必須）、`SOFT`（なくても再生可能）、`COPY`（作成時にコピー済み）です。互いに読み合うエフェクトは前フレームの値を参照するため、advance 順で結果は変わりません。表が壊れているとパッケージ全体が不正（`LIBERA_INVALID_BINARY`）になります。

</details>

### CPU Particle を描く {#draw-cpu}

Core は描画コールではなく、検証済みの記述・粒のデータ・規則を渡します。

- **描画記述**：スコープごとのレンダー設定は JSON ではなく **バイナリのブロック** です。自分で解析せず **`libera_render_describe`**（`Renderer.h`、C++ では `LbDrawDescription.h` の `describeRender`）に渡してください。Renderer ごとに、Target と Sort Group の Global Order、順位、検査済みバウンズ、ブレンド、メタボール設定、読み込み済み Render Graph（Renderer の種類に必要な出力位置つき）、マテリアルスロット・テクスチャ・入力、Material ピン合成済みのモデルが返ります。不正値や範囲外はメッセージ付きのエラーになり、黙って既定値に戻ることはありません。使用中の Feature Level（`setRenderer` 後の `libera_spawnable_host_feature_level`、ホスト作成前なら `featureLevelOf(package, id)`）を渡すとオフの描画とリソースが省かれます。レベルが変わったら、もう一度読み込んでください。`0` を渡すと、オフのものも含めて全部が返ります。
- **粒と 2 つの ID**：生きている粒は `libera_spawnable_host_scoped_cpu_particle_read`（C++ `cpuParticleRead`）で読みます。描画の `nodeId` は Renderer カード固有の ID、`systemNodeId` は粒を持つ CPU Particle または Direct Draw の ID です。粒の数や中身を読む呼び出しには `systemNodeId` を渡します。1 つのシステムに複数の Renderer があるときは、粒を 1 回だけ読み、Render Graph を Renderer ごとに評価します。
- **Render Graph**：Renderer ごとに評価器を作り（`LbRenderGraph.h`、`libera_render_graph_*`）、ビューとコンテキストを設定して粒ごとに評価すると、向き・サイズ・色と最大 32 個のカスタムチャンネルが得られます。
- **複数カメラ**（画面分割・鏡）：シミュレーションは 1 回だけ進め、`viewDependent`（`LiberaDrawInfo`、`LiberaGpuRendererInfo`、`LiberaGpuTopologyInfo`、`LIBERA_VIEW_DEPENDENT_*`）を確認します。`0` なら 1 回評価して共有し、そうでなければカメラごとに `libera_render_graph_set_view` と `libera_particle_sort` を実行します。リボンは追加カメラ分を `libera_ribbon_adapter_build_view` で作り、デカールは 1 カメラ分で評価します（`liberafx_minimal_adapter --two-cameras <package.lfxp>`）。

Renderer の種類ごとにエンジンの描画経路へ渡します。

| Renderer | 作るもの | 注意 |
| --- | --- | --- |
| Sprite | 単位四角形 1 枚のインスタンス描画 | チャンネル 0〜3 が色、続けてフリップブックデータ（`cur/next/blend`）。テクスチャは Renderer ではなく必ずマテリアルから渡します。 |
| Model | エンジンメッシュのインスタンス | Render Graph の色とカスタム値をインスタンス別カスタムデータとして渡します。 |
| Ribbon | 三角形ストリップ | `libera_ribbon_generate` が点から帯を作り、`ribbon_adapter::HistoryScope` がインスタンスごとの履歴を保持します（[独自ホストでのリボン形状](engine-integration.md#ribbon-geometry-in-a-custom-host)）。 |
| Metaball | 表面メッシュ | `libera_metaball_build`。Render Graph に出力 `shape` がなければすべて球なので、`shapes` は null です。あるときは玉ごとに、行のその出力から 14 個の float を渡します。`libera_metaball_memory_must_build` で変化のない玉を省き、`libera_metaball_memory_build` と `libera_metaball_memory_read` で `libera_metaball_memory_set_threads` 上の共有頂点・インデックス付きメッシュを受け取り、`libera_metaball_memory_same` で別 Renderer と共有できます。 |
| Fluid、ポストプロセス、レンダーターゲット | テクスチャと全画面パス | 任意です。最初はなしで始めてください。 |

- **順番とカリング**：Core の描画順キーとビューごとの規則（`LbRenderViews.h`、`LbDrawVisibility.h`、[Draw Order](draw-order.md)）をエンジンのソーターとカラーへ渡し、見えない描画は可視性 API で省きます。
- **インスタンスの基準位置**：ルートは持ち主の位置で、Spawnable インスタンスはグループの Instance Matrix の位置（[Group](groups.md)）でソート・LOD 距離・バウンズ中心を決めます。毎フレーム `libera_spawnable_host_instance_position(host, container, instanceId, out[3])`（ホスト座標、原点加算済み）または `libera_spawnable_host_instance_matrix(host, container, instanceId, out[16])`（エフェクト空間、未接続なら単位行列）で取得します。

#### 自分のプロジェクトの Renderer {#project-renderers}

プロジェクトは JSON ファイルで Renderer のカードを足せます。描くのは、あなたのエンジンのコードです。Core は 1 フレームに 1 回、生きている粒をすべて、エンジンの軸と単位に直した配列で渡します。

1. **カード**：`renderer`（`<owner>.renderers.<area>/<name>`。owner はプロジェクト設定のもの）、`typeId`、Render Graph の出力を書いたノードのファイルです。出力の `space` が `Position`・`Direction`・`Vector`・`Length` ならエンジンの軸と単位に直し、それ以外はグラフの値のまま渡します。出力 `position` は必須です。
2. **コード**：ゲームの開始時に 1 回、同じ名前と `typeId` で `libera_renderers_register` にコールバックを登録します。
3. **再生中のエフェクトごと**：種類が `LIBERA_DRAW_PROJECT` の描画がこれです。`libera_renderers_find` でコードを探し、`BEGIN` で呼び、毎フレーム `libera_renderer_frame_update` のあとに `DRAW` で、エフェクトの終わりに `END` で呼びます。

名前が登録されていないときは、その描画だけを省き、警告を 1 回出して `LIBERA_STATISTICS_RENDERER_MISSING` を数えてください。残りのエフェクトは再生されます。

`Core/examples/MinimalAdapter/ProjectRenderer.c` に C で全部の手順があり、テストで動かしています（`liberafx_project_renderer <package.lfxp>`）。

**できないこと**：使えるのは CPU Particle と Direct Draw のカードだけです。GPU パーティクル用のカードは変換時にエラーになります。Unreal・Unity・Godot のプラグインはまだこのカードを描かず、省きます。

### エンジンのデータ {#engine-data}

Core から見えないシーンのデータは、パッケージが求めたときにホストへ渡します。

- **エンジンのメッシュ（Point Set）**：`pointSetMeshIdentities` は、必要でまだ渡していないメッシュを返します。ゲームにないものは渡さなくてかまいません。その Point Set は空のままエフェクトが再生し、`nextPointSetMessage` が両方の名前を 1 回だけ知らせます。各ステップの前に `takePointSetAssetsTurn` を呼び、true のときは一覧をもう一度取って、用意できたものを渡します。テクスチャ（`pointSetTextureIdentities`、`setPointSetTexture`）も同じです。メッシュは `setPointSetMesh`（頂点 18 float：位置・法線・接線・UV0・UV1・色、32 ビットインデックス）、必要に応じて `setPointSetMeshSections`（先頭三角形とマテリアルスロット名）、`setPointSetMeshSkin`（頂点あたり 4 ボーンと重み、ボーン名）、`setPointSetMeshMorphs` を渡します。スキン付きメッシュには毎フレーム `setPointSetMeshPose` と `setPointSetMeshMorphWeights` を送ります。
- **スプラインとゲームの点**：スロットごとに `setPointSetCurve`、`setPointSetPoints`。
- **CPU 衝突用のシーン深度**：`libera_spawnable_host_uses_scene_depth` が 0 でないとき、縮小した線形深度画像を `libera_effect_world_set_scene_depth`（`Collision.h`）へ渡します。
- **描画用のマテリアル・テクスチャ・メッシュ**：描画記述の不透明な識別子文字列から解決します。

インポート時に焼き込むデータと毎フレーム送るデータの分け方は、3 つのリファレンス実装の `*PointSets*` ファイルが参考になります。

### スレッド {#threads}

LIBERA FX はシミュレーション用スレッドを自前では作りません。次のどちらかでエンジンのスレッドを渡します（`Playback.h`）。どちらも渡さなければ呼び出しスレッドで動きます。スレッド数や実行順が変わっても結果はビット単位で一致します。

- **parallel-for コールバック**：`LiberaEffectWorldOptions.lanes`（同時実行スレッド上限、呼び出し元を含む）と `parallelFor(user, count, task, context)` を渡し、`0 .. count - 1` の各 `i` について `task(context, i)` を 1 回ずつ実行し全完了後に戻ります（Unreal の `ParallelFor` や Godot の WorkerThreadPool と同じ形）。
- **タスクで advance する**：ゲーム処理と並列に動かすには、タスク側で `libera_effect_world_claim_owner_thread(world)`（C++ `EffectWorld::claimOwnerThread()`）を呼んでから `libera_effect_world_advance` を実行し、完了後にゲームスレッドでもう一度所有権を取り戻してからイベントや描画データを読みます。実行中のゲームスレッドからの呼び出しは `LIBERA_BUSY` を返します。ワーカー非対応のホスト（`libera_spawnable_host_worker_safe`）を含むフレームはゲームスレッドで進めます。
- **専用ワーカースレッド**：`libera_worker_threads_create(workers, &threads)` を呼び、各スレッドで `libera_worker_threads_main(threads, index)`（ブロック）を実行し、ハンドルを `LiberaEffectWorldOptions.workerThreads`、`libera_effect_world_create`、`LiberaSpawnableHostOptions.workerThreads` のどれかに渡します。終了時は `libera_worker_threads_stop` → join → `libera_worker_threads_release` の順です（Unity のリファレンス実装と同じ形）。
- **準備済みホストのプール**：`LiberaThreads`（`structSize`、`lanes` + `parallelFor` + `parallelForUser` または `workerThreads`）を `libera_prepared_cache_set_threads` か `libera_spawnable_host_pool_create_ex` に渡します。省略可能な `runInBackground(user, task, context)` は、`task(context, 0)` を後で別スレッド上で 1 回実行し `1`（実行しないなら `0`）を返すことで、プールの拡張や trim 後の解放でフレームを止めないようにします。ライブラリロック保持中に呼ばれる場合があるため、ジョブを投げるだけにしてください。`workerThreads` を使う場合は空きワーカーが担当するため未設定のままでかまいません。

Effect World は小さいエフェクトを 1 つずつタスクにして重い順に実行します（未計測のうちはパッケージ内のコスト重み、計測後は実測時間順。どちらも `LiberaEffectStatistics` の `scheduleWeight` と `scheduleCostNs` で読めます）。大きいエフェクトは単独で動き、スレッドを粒のレーンとして使います。両者が入れ子になることはありません。

## 段階 2：GPU {#stage-2}

段階 2 ではシェーダーと **`LiberaGpuWorkList` の実行部分 1 つ** を追加します。この実行部分が動けば、ソート、GPU Particle、Field、Constraint、メタボール、リボン、流体、フェイクライト、Procedural の絵まですべて同じ経路で動きます。機能は 1 つずつ足していけます。

### シェーダーとマテリアル {#shaders}

ランタイムのシェーダーはすべて移植可能なモジュール（`Core/Shared/Shaders/<Module>/<Module>.shader.json` と `.lsl`）です。コンバーターの `shaders` コマンドが **バックエンド**（`LiberaFx.Shaders.Backends`：Unreal USF、Unity HLSL/compute、Godot GLSL）を通して変換します。次のどちらかを選んでください。

- **既存の出力を流用する**：HLSL・GLSL 出力はバインディングマニフェスト `LiberaShaders.manifest.json` 付きの通常のシェーダーコードです（Godot の GLSL はカーネルごとの定数を宣言する C++ ヘッダーと本文を持つ `.cpp` の組で、`.cpp` がマニフェストの `sources` に載ります）。
- **シェーダーバックエンドを書く**：`IShaderBackend`（`LiberaFx.Shaders.Abstractions`）を実装し、`mycompany.myengine` のような ID を付けて `LiberaFxConverter shaders --plugins <dir>` で読み込みます（[LIBERA FX Vela](shader-language.md) と `docs/design/shader-sdk.md`）。

描画用マテリアルは生成されたヘルパーをインクルードします（[エンジンのマテリアル](engine-integration.md#engine-materials)）。

### GPU の仕事リストを実行する {#gpu-work}

1 フレームの GPU パスの計画はすべて `liberafx/GpuWork.h` の Core が作ります。エンジン側の実行部分は個別の機能を知りません。`LiberaGpuWorkList` を読み、バッファを作り、リソースをバインドし、ディスパッチを記録するだけです。

起動時に 1 回 `libera_gpu_work_create` でハンドルを作ります（終了時に `libera_gpu_work_release`）。ハンドルは作業用メモリを保持するため、同じ構成のフレームではメモリを確保しません。1 つのハンドルは同時に 1 スレッドから使います。毎フレーム `LiberaGpuWorkInputs` を 0 で初期化して `structSize` を入れ、使う機能の配列を埋めて `libera_gpu_work_make` を呼びます。

```c
/* 起動時に 1 回 */
LiberaGpuWorkHandle work;
libera_gpu_work_create(&work);

/* 毎フレーム */
LiberaGpuWorkInputs inputs;
memset(&inputs, 0, sizeof inputs);
inputs.structSize = sizeof inputs;
/* 実行する機能の配列を埋める（例：inputs.graphs、inputs.sorts、inputs.steps など） */

LiberaGpuWorkList list;
if (libera_gpu_work_make(work, &inputs, &list) == LIBERA_OK)
    executeGpuWorkList(&list);
```

返された `LiberaGpuWorkList` は同じハンドルへの次の呼び出しまで有効です。エラー時は空リストになります。`dispatchCount == 0` のリストでもクリアや読み戻しを含む場合があります。

リストの中身は次のとおりです。

- **リソース（`list.resources[0 .. resourceCount - 1]`、`LiberaGpuWorkResource`）**：
  - **外部か実行部分の作成か**：`external` がエンジン所有のバッファやテクスチャの番号ならそれを使い、`LIBERA_GPU_WORK_UNBOUND` なら実行部分が構造化バッファを作ります（1 要素 `stride` バイト、`count` 要素）。
  - **フレーム間の保持**：実行部分が作ったバッファの前回の中身は（`clear == 1` を除き）問われないため、`(owner, module, slot, number)` をキーに次フレームへ再利用できます（リスト内で一意。保持バッファは `count` より大きくてもかまいません）。
  - **初期データ**：`dataSize > 0` のときは、`list.data + dataOffset` から `dataSize` バイトを最初のディスパッチ前に書き込みます。`dataSize` が付いたリストでは毎回書き込みます。
  - **クリア**：`clear == 1` のときは最初のディスパッチ前に 0 で埋めます。外部リソースにも適用され、`stride * count` バイトをクリアします。
  - **種類（テクスチャ）**：`kind == 0` は構造化バッファ、`kind == 1` はテクスチャです。テクスチャは常に外部リソース・mip 0 で `stride` と `count` は `0` です。読み込みか書き込みかはシェーダーモジュールが定めます。
- **バインディング（`list.bindings[0 .. bindingCount - 1]`）**：`list.resources` への添字の配列です。各ディスパッチは `dispatch.bindings` から始まり、`dispatch.module` の全リソーススロット（`*.shader.json` とマニフェストの順）に 1 つずつ対応します。カーネルが使わないスロットは `LIBERA_GPU_WORK_UNBOUND` です。
- **ディスパッチ（`list.dispatches[0 .. dispatchCount - 1]`、`LiberaGpuWorkDispatch`）**：
  - リスト順に実行され、前のディスパッチが書いた内容を後ろが読むことがあります。
  - **stage と step**：同じ `(stage, step)` を持つディスパッチどうしは互いの書き込みを読まないため、`(stage, step)` が変わるときだけバリアを入れ、同じ step の複数オーナーを並べて実行できます。
  - **定数**：`list.data + dispatch.constants` から `dispatch.constantsSize` バイト。シェーダーモジュールの定義どおり、ベクトルと配列は 16 バイト境界に揃います。
  - **グループ数と間接ディスパッチ**：`groups[3]` が `(x, y, z)` のグループ数です。`indirect != LIBERA_GPU_WORK_UNBOUND` のときは、`list.resources[indirect]` の `indirectOffset` バイト目にある 3 つの `uint32_t` で間接ディスパッチします（`groups` は全量の上限値です）。間接ディスパッチに対応していない実行部分は、メッセージを出してリスト全体を拒否し、何も記録しないでください。
- **繰り返し（`list.repeats[0 .. repeatCount - 1]`、`LiberaGpuWorkRepeat`）**：`first` から `count` 個のディスパッチを `rounds` 周実行します。周 `r` の全 `count` 個が終わってから周 `r + 1` へ進みます。周 `r` では各ディスパッチの定数オフセットに `r * constantsStride` バイトを足します（16 の倍数、`0` なら全周同じ定数）。周と周の間には必ずバリアを入れます（`step` は 1 周の中だけの順序です）。繰り返しは昇順・重なりなしで、間接ディスパッチを含みません。
- **読み戻し（`list.readbacks[0 .. readbackCount - 1]`、`LiberaGpuWorkReadback`）**：`list.resources[resource]` の先頭から `bytes` バイト（`0` はバッファ全体）を CPU へ非同期コピーします（到着は数フレーム後でもかまいません）。先頭から `after` 個のディスパッチの結果だけが見え、その後ろの書き込みは見えません。昇順で並び、繰り返しの途中に置かれることはありません（繰り返しの末尾に置かれた場合は全周の終了後です）。`tag` とリソースの `owner` で依頼元を判別します。
- **知らないものは必ず拒否する**：コマンドを記録する前にリスト全体を検証してください。未対応の `kind`、知らない `module` や `kernel`、`repeat`、`readback`、`indirect`、外部リソースへの `clear` など、実行部分が知らない要素が 1 つでもあれば、**エラーメッセージを出してリスト全体を拒否し、何も記録しないでください**。黙って飛ばしてはいけません。

実行部分のループの擬似コードは次のとおりです。

```c
if (!validate(list)) return ERROR; /* 未対応の要素があればリスト全体を拒否する */
for (uint32_t i = 0; i < list.resourceCount; ++i) {
    LiberaGpuWorkResource r = list.resources[i];
    res[i] = (r.external != LIBERA_GPU_WORK_UNBOUND)
        ? externalResource(r.external, r.kind)
        : acquireBuffer(r.owner, r.module, r.slot, r.number, r.stride, r.count);
    if (r.clear)        clearToZero(res[i], r.stride * r.count);
    if (r.dataSize > 0) upload(res[i], list.data + r.dataOffset, r.dataSize);
}
barrier();
uint32_t d = 0, rep = 0, rb = 0;
while (d < list.dispatchCount) {
    while (rb < list.readbackCount && list.readbacks[rb].after == d)
        { LiberaGpuWorkReadback b = list.readbacks[rb++]; barrierAndReadback(res[b.resource], b); }
    uint32_t count = 1, rounds = 1, stride = 0;
    if (rep < list.repeatCount && list.repeats[rep].first == d) {
        LiberaGpuWorkRepeat p = list.repeats[rep++];
        count = p.count; rounds = p.rounds; stride = p.constantsStride;
    }
    for (uint32_t r = 0; r < rounds; ++r) {
        if (r > 0) barrier();
        for (uint32_t k = 0; k < count; ++k) {
            LiberaGpuWorkDispatch disp = list.dispatches[d + k];
            if (stageOrStepChanged(disp)) barrier();
            bind(disp.module, disp.kernel, list.bindings + disp.bindings, res);
            uploadConstants(list.data + disp.constants + r * stride, disp.constantsSize);
            if (disp.indirect != LIBERA_GPU_WORK_UNBOUND)
                dispatchIndirect(res[disp.indirect], disp.indirectOffset);
            else
                dispatch(disp.groups[0], disp.groups[1], disp.groups[2]);
        }
    }
    d += count;
}
while (rb < list.readbackCount)
    { LiberaGpuWorkReadback b = list.readbacks[rb++]; barrierAndReadback(res[b.resource], b); }
```

<details markdown="1">
<summary><code>LiberaGpuWorkInputs</code> のすべての入力配列</summary>

1 回の呼び出し内の順番は Core が自動で並べます。先に流体（同じ呼び出しの Point Set がしぶきの記録を読めるように）、次にパーティクルのステップ（Point Set、install、イベントクリア、ステップ、ステップバッチ、Topology、Topology Frame、Topology Render、Constraint、reduce、gather）、続いて描画準備（補間、Render Graph、ソート、インスタンス、マテリアルパラメーター、メタボール、Topology サーフェス、描画バウンズ、到達範囲）、その後にフェイクライト、最後に Fluid 3D のライトグリッドと Procedural Texture です。同じリストの Render Graph 出力を参照する箇所では `LIBERA_GPU_WORK_ROWS_OF | graphIndex` を渡します。

| 入力フィールド | レコード型 | 実行する処理 |
| --- | --- | --- |
| `fluid3Ds`、`fluid2Ds` | `LiberaGpuWorkFluid3D`、`LiberaGpuWorkFluid2D` | 流体の開始、サブステップ、しぶき、World Field・CPU・GPU グリッド、ボリュームまたは 2D テクスチャ、停止。動かない Flow Map は先に `libera_gpu_work_fluid2d_needs_step` で要否を確認。進める秒数は `libera_fluid2d_pace`・`libera_fluid3d_pace` が返した値を使う（1 フレームの全流体の処理量を上限内に収めるため） |
| `fluid3DLights` | `LiberaGpuWorkFluid3DLight` | 光を受ける Fluid 3D のライトグリッド。計画の `version` が前回と違うとき、または煙が動いたときに渡す |
| `pointSets`、`installs`、`eventsClears` | `LiberaGpuWorkPointSet`、`LiberaGpuWorkInstall`、`LiberaGpuWorkEventsClear` | 粒や Topology からの GPU Point Set 領域生成、読み手の World Field へのコピー、イベントのクリア |
| `steps`、`pooled` | `LiberaGpuWorkStep`、`LiberaGpuWorkPooled` | GPU Particle の Spawn と Update（Constraint が挟まる場合は `SPAWN` と `UPDATE` に分割）、またはプール内のシステムが溜めた仕事（ステップ、前ステップのコピー、ミックス）を起きた順にまとめて渡す形。どのシステムを一緒に進めるかは Core が決めます |
| `topologies`、`topologyRenders`、`topologySurfaces` | `LiberaGpuWorkTopology`、`LiberaGpuWorkTopologyRender`、`LiberaGpuWorkTopologySurface` | リボン Topology 構築（バッファ要素数は `libera_gpu_work_topology_sizes`）、その場でのリボン Render Graph 評価、カメラ向きの三角形ストリップ生成 |
| `topologyFrames` | `LiberaGpuWorkTopologyFrame` | `LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY` で作ったホストの CPU Particle 用リボン計算 |
| `constraints` | `LiberaGpuWorkConstraint` | Constraint ソルバーのパス（`BEGIN`、`LINKS`、`SOLVE`）を渡した順に実行 |
| `reduces`、`gathers` | `LiberaGpuWorkFieldReduce`、`LiberaGpuWorkFieldGather` | GPU Particle からの粗い World Field セルと Particle Field グリッド |
| `blends` | `LiberaGpuWorkBlend` | 固定ステップエフェクトの直前 2 ステップ間の補間 |
| `graphs`、`sorts`、`instances`、`parameters` | `LiberaGpuWorkGraph`、`LiberaGpuWorkSort`、`LiberaGpuWorkInstances`、`LiberaGpuWorkParameters` | カメラごとの Render Graph 行、描画順ソート、スプライト・モデルのインスタンス変換、マテリアルパラメーター |
| `metaballs` | `LiberaGpuWorkMetaballs` | 融合面の三角形リストと間接描画引数（`libera_metaball_tri_table`）。`shape` は Render Graph のスロット 4、-1 のときは 0 |
| `boxes`、`reaches` | `LiberaGpuWorkBox`、`LiberaGpuWorkReach` | 実測の描画バウンズ（`libera_drawn_box_add`）と到達範囲・最大 World Offset の読み戻し |
| `lights` | `LiberaGpuWorkLights` | CPU パーティクルのフェイクライト（`libera_fake_light_rows`）の後ろに続く GPU パーティクルの Light Renderer のフェイクライト |
| `procedurals` | `LiberaGpuWorkProcedural` | Procedural Texture の 1 帯（複数行）のベイク。長いベイクは `libera_procedural_pixel_bake_lines` で複数の帯に分け、1 帯ごとに 1 回の呼び出しと 1 回の送信で実行 |

</details>

<details markdown="1">
<summary>シェーダーモジュールの番号一覧</summary>

番号は末尾にのみ追加されます。カーネル・リソース・定数は各モジュールの `*.shader.json` と生成されたシェーダーマニフェストの並び順で指定します。

| 番号 | モジュール | 用途 |
| ---: | --- | --- |
| 0 | `LIBERA_GPU_WORK_MODULE_PARTICLE_SORT` | Particle 描画順ソート |
| 1 | `LIBERA_GPU_WORK_MODULE_INSTANCE_PARAMETERS` | インスタンス別マテリアルパラメーター |
| 2 | `LIBERA_GPU_WORK_MODULE_SPRITE_INSTANCES` | スプライトのインスタンス変換とアニメーション |
| 3 | `LIBERA_GPU_WORK_MODULE_MODEL_INSTANCES` | モデルのインスタンス変換 |
| 4 | `LIBERA_GPU_WORK_MODULE_RENDER_GRAPH` | カメラごとの Render Graph 評価 |
| 5 | `LIBERA_GPU_WORK_MODULE_RENDER_GRAPH_BATCH` | バッチ Render Graph 評価 |
| 6 | `LIBERA_GPU_WORK_MODULE_POINT_SET_PARTICLES` | GPU Particle からの Point Set |
| 7 | `LIBERA_GPU_WORK_MODULE_POINT_SET_TOPOLOGY` | Topology からの Point Set |
| 8 | `LIBERA_GPU_WORK_MODULE_POINT_SET_INSTALL` | Point Set 領域の World Field への配置 |
| 9 | `LIBERA_GPU_WORK_MODULE_DRAW_BOX` | インスタンス描画の境界ボックス |
| 10 | `LIBERA_GPU_WORK_MODULE_STRIP_BOX` | リボン帯の境界ボックス |
| 11 | `LIBERA_GPU_WORK_MODULE_CONSTRAINT` | Constraint ソルバー |
| 12 | `LIBERA_GPU_WORK_MODULE_FIELD_REDUCE` | GPU Particle の World Field セル |
| 13 | `LIBERA_GPU_WORK_MODULE_FIELD_GATHER` | GPU Particle の Particle Field グリッド |
| 14 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY` | リボン Topology 構築 |
| 15 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_CUSTOM` | カスタム Topology ルールグラフ |
| 16 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_INTERPOLATE` | Topology カーブの細分割 |
| 17 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_RENDER` | リボン Render Graph 評価 |
| 18 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_SURFACE` | カメラ向きリボン三角形生成 |
| 19 | `LIBERA_GPU_WORK_MODULE_METABALL` | GPU メタボール表面 |
| 20 | `LIBERA_GPU_WORK_MODULE_PARTICLE_BLEND` | 固定ステップの Particle 補間 |
| 21 | `LIBERA_GPU_WORK_MODULE_REACH` | インスタンス到達範囲と最大 World Offset |
| 22 | `LIBERA_GPU_WORK_MODULE_PARTICLES` | GPU Particle インタープリター（`GpuParticle`） |
| 24 | `LIBERA_GPU_WORK_MODULE_FAKE_LIGHT_ROWS` | GPU フェイクライト行 |
| 25 | `LIBERA_GPU_WORK_MODULE_TOPOLOGY_JOINED` | Min Distance か Join Group を使うリボンのトポロジーの接続。使うトポロジーだけが要求する |
| 32 | `LIBERA_GPU_WORK_MODULE_FLUID3D` | Fluid 3D シミュレーション |
| 33 | `LIBERA_GPU_WORK_MODULE_FLUID3D_SURFACE_EVENTS` | Fluid 3D のしぶきと表面イベント |
| 34 | `LIBERA_GPU_WORK_MODULE_FLUID3D_VOLUME_TEXTURE` | Fluid 3D ボリュームテクスチャ |
| 35 | `LIBERA_GPU_WORK_MODULE_FLUID2D` | Fluid 2D シミュレーションと Flow Map |
| 36 | `LIBERA_GPU_WORK_MODULE_FLUID3D_LIGHT` | Fluid 3D ライトグリッド |
| 37 | `LIBERA_GPU_WORK_MODULE_PROCEDURAL` | Procedural Texture の帯ベイク |

</details>

### GPU の機能をつなぐ {#gpu-features}

実行部分の上に、必要な GPU 機能を 1 つずつ載せていきます。

- **スコープの GPU ペイロードを読む。** スコープの GPU データは 1 つのペイロード `LIBERA_SPAWNABLE_GPU` にまとまっています。バイナリのレンダー設定と一緒に次へ渡します。
  ```c
  libera_gpu_payload_read(gpu, gpuBytes, render, renderBytes, level, &payload, message, sizeof message);
  ```
  （C++ は `readGpuPayload`）。Core が検査済みのカーネルパケット、Scene Depth を読むカーネル（`sceneDepthStages`）、Renderer（Render Graph パケット、Target、バウンズ）、Topology 描画、流体を返します。ここにも使用中の Feature Level を渡してください。オフの Renderer は、粒自体は生き続けるため「どのティアでも描かないスプライト」として残ります。パッケージは GPU 演算を完全名（`libera.nodes.gpu/Add`）で持ち、Core が読み込み時に 1 回だけ命令番号へ変換します。別の命令表で作られたパッケージはノードパック名を添えて拒否されます。シェーダーと Core は必ず同じリリースからビルドしてください。段階（Admit、Advance、Submit、Retire）・リソース寿命・基準テストは `docs/gpu-backends.md` に、最小の完全な実装例は Godot リファレンス実装の `PackageGpuRenderer::advance` にあります。
- **GPU Particle のバッファ。** GPU Particle はエフェクトごとにシェーダーをコンパイルせず、1 本のインタープリターシェーダー（`GpuParticle`、64 スレッド単位）で動きます。1 粒の大きさは **32〜512 バイト** で、カスタム属性もその中に入ります。どの 16 バイト行を持つかは `LiberaGpuProgramInfo.particleLayout` で分かり、確保するバッファサイズは `libera_gpu_particle_storage_bytes` が返します。イベントのコピーは常に **64 バイト** です。粒バッファのほかに、レジスタ、命令パケット、World Field データブロック（`worldFieldGpuData`、Point Set も含む）、Field マッピング、および Scene Depth を読むプログラム用の深度テクスチャを用意します。
- **Fluid 2D、Flow Map、Procedural Material。** Flow Map Field は動かない Fluid 2D（モデル 4）としてテクスチャパス付きで届きます。読み手ごとに 1 回だけグリッドを埋めてください。粒は流体も Flow Map もほかの Field と同じように World Field データブロックから読みます。Procedural Material は[流体を読めます](fluid.md#bend-a-picture)。`LiberaProceduralResource.textureOutputs` がスロットごとの供給元を示します（`0` は Procedural Texture、`LIBERA_GPU_OUTPUT_DYE` と `LIBERA_GPU_OUTPUT_FIELD` は `textureProducers` が指す Fluid 2D のテクスチャ）。そのフレームの流体ステップの後にそのままバインドし、FIELD は符号付き浮動小数形式を使います（向きはシェーダー側で合わせます）。流体がオフまたは未生成のあいだは黒く透明なテクスチャ（動かない空気）をバインドします。DYE を読む描画は省いてもかまいませんが、FIELD だけを読む描画は残してください。
- **光を受ける Fluid 3D。** Fluid 3D は[シーンの光を受けられます](fluid.md#light)。光を受ける流体ごとに毎フレーム 1 回、メインの平行光と流体の箱の行列を `libera_fluid3d_light`（C++ `updateFluid3DLight`）へ渡します。Core は定数すべて、ライトグリッドの大きさ、`version` を含む計画を返します。計画を流体と組にして保持し、`version` がグリッドを作ったときの番号と違うとき、または煙が動いたときに `inputs.fluid3DLights` へ `LiberaGpuWorkFluid3DLight` を入れて実行します（モジュール 36、`Fluid3DLight`）。
- **Procedural Texture。** `inputs.procedurals` へ `LiberaGpuWorkProcedural` を渡して、Procedural Texture の 1 帯（複数行）をベイクします（モジュール 37、`Procedural`）。長いベイクは `libera_procedural_pixel_bake_lines` で複数の帯に分け、1 帯ごとに 1 回の `libera_gpu_work_make` 呼び出しと 1 回の GPU 送信で実行します。

#### GPU の Field ソースと流体のグリッド {#gpu-fields}

GPU Particle や流体は、CPU が読む Field や Point Set の元になります。いつ必要かの判断、リストへの記録、バイト列の解読、エフェクトへの受け渡しは Core が行います。エンジンはバッファを写し、バイト列を返すだけです（`Readbacks.h`、C++ は `LbGpuSource.h`）。

<details markdown="1">
<summary>ソース、タグによる読み戻し、GPU 流体グリッド</summary>

- **作る**：システムや流体と一緒に `libera_gpu_source_create` を呼びます。パッケージに書かれたソース（Field ソース、Particle Field ごと、流体のグリッド、Point Set ごと）につき 1 回です。再生中のコンテナとインスタンスを渡すと、[Effect ノード](groups.md#effect-nodes)内の Field がだれのソースかを区別できます。システムと一緒に解放します。
- **毎フレーム**：進行の後に、シミュレーション空間（流体はドメイン）からエフェクトのワールドへの行列を `libera_gpu_source_place` で渡し、`libera_spawnable_host_publish_gpu_sources` を 1 回呼びます。その後、リストの項目（`LiberaGpuWorkFieldReduce`、`LiberaGpuWorkFieldGather`、`LiberaGpuWorkPointSet`、流体の `gridSource` とセル）にソースを入れます。だれも読まない間、リストは空です。
- **バイト列を返す**：`list.readbacks` の各項目には `tag` があります。写しが届いたら、どのスレッドからでも `libera_effect_world_give(world, tag, bytes, size)` を呼びます。写しが失われたとき、リストを実行しなかったときは `NULL` を渡します。エフェクトが終わった後でも安全です。
- **再開始**：システムが最初からやり直すときは `libera_gpu_source_forget` を呼びます。品質やゲームが止めたシステムでは Core が自分で行います。
- **GPU 流体グリッド**：GPU 読み手向けにはグリッドを GPU 上に保ちます。番号（`grid`）と読み手（`readers`）は `libera_gpu_source_state` で取得します。読み手のワード列（`libera_world_field_fluid_grids` / `world_field_pack::fluidGrid`）が要求する `blockWords` 分のバッファを用意します。フレームの流体ステップ後に `libera_world_field_place_fluid_grid`（`placeFluidGrid`）で配置し、ワード列を送ってグリッドを写します。`otherEffect` が立っているか読み手が流体の場合は、エフェクト順に依存しないよう 1 フレーム前のグリッドを写します（C++ では `LbFluidGridShare.h` の `gpu::FluidGridShare` がこの表を管理します）。
- **エンジン自身の読み戻し**：デカールやライトのように、行からエンジンのオブジェクトを作るときは `libera_readback_*` を使います。同時に最大 3 つまで写し、最新のものを 1 回だけ返します。

</details>

#### CPU Particle の Topology を compute で作る {#topology-backend}

`LiberaSpawnableHostOptions::topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY`（C++ `SpawnableHostOptions::topologyBackend`）で作ったホストは、CPU Particle の Topology を CPU ではなく GPU 実行部分で作ります。リボンアダプターごとに `libera_ribbon_adapter_set_topology_compute`（`Renderer.h`）で `LiberaTopologyComputeExecutor` を渡します。Core はアダプターの更新の中で、`LiberaTopologyComputeFrame` を付けてこれを呼びます。そのフレームを `LiberaGpuWorkInputs.topologyFrames`（`LiberaGpuWorkTopologyFrame`）で実行部分へ流し、結果を待って、Counters と使用分の Points を `LiberaTopologyComputeReadback` に入れてから戻ってください。Core がそこから帯を組み立てます。実行役がない場合や失敗時は CPU に戻り、どちらが動いたかと理由は `libera_ribbon_adapter_topology_status`（`libera_topology_fallback_name`）で確認できます。

## 段階 3：ツール {#stage-3}

段階 3 はすべて任意で、エディターおよび開発ビルド専用です。書き出した `.lfxp` を再生するだけのアダプターは、段階 1〜2 だけで完成しています。

### ライブプレビュー {#live-preview}

エディターは、ローカルの認証付き WebSocket 接続で動作中のエンジンへエフェクトをプレビューします（TLS フィンガープリント付き招待。Windows では名前付きパイプでエディターを検出）。エンジンは自分の `id`・使用中の `renderer`・機能一覧を hello で送り、コンパイル済みパッケージやシーンコマンドを受け取ります。

エディターと開発ビルドのみに独立ライブラリ `liberafx_live_preview`（`liberafx/LivePreview.h`）をリンクし、コールバック表を渡して毎フレーム 1 回 `libera_live_preview_tick` を呼びます（ブロックしません）。

1. **エンジンの TLS ソケットを渡す**：`open`、`send`、`close` を実装し、どのスレッドからでも `libera_live_preview_socket_opened`、`_socket_received`、`_socket_closed` を呼びます。TLS 1.2 以上を使い、リダイレクトには従わないでください。
2. **TLS ハンドシェイク中にエディターを検証する**：証明書を `libera_live_preview_check_certificate` へ渡します。招待されたエディターにだけアクセストークンが返るので、`X-LiberaFx-Preview-Token` ヘッダーに入れます。それ以外はハンドシェイクを打ち切ってください。ソケットから証明書を取得できないエンジンは `LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE` を立てると、`open` に検証済み証明書テキストが渡されるため、それだけを信頼します。
3. **接続する**：Windows では `libera_live_preview_discover` でローカルのエディターを見つけ、それ以外は貼り付けた招待で `libera_live_preview_connect_invitation` を呼びます。
4. **再生と応答**：`acceptPackage`、`setPlayback`、`applyParameters` を処理し（フレーム順の検証と再同期要求はライブラリが行います）、状態は `readValues`、`readStatistics`、`libera_live_preview_send` で返します。

切断された接続は 1・2・4・8・16 秒後に最大 5 回、同じエディターへ全検証をやり直して再試行します（`libera_live_preview_disconnect` の後は再試行しません）。ソケットを閉じずに固まったエディターは切断とは見なさず待機し、復帰後に続行します。

<details markdown="1">
<summary>プロトコルの詳細とプレビューの動き</summary>

生のメッセージを読むなら Godot のスクリプト `liberafx_live_preview.gd` が最小です。

- **連番と再同期**：パッケージフレームは 1 本の連番になり、Playback フレームは直前フレームの上に積みます。途切れは Core の連番カーソル（`libera_preview_*`）が再同期として報告するため、自前クライアントは `{"type":"resync"}` を 1 回送って新しい Program を待ちます。
- **コントロールフレーム**：Editor Send、`preview_motion`、`preview_quality`、`preview_reset` は連番 `0` でパッケージ連番の外にあり（最終フレームとして記録しません）、JSON は最大 32 KiB です。
- **`preview_quality`**：対象の Program より先に `tier`（`0` Low〜`4` Cinematic、`-1` エンジン既定）が届くため、保持して Program 開始時に当て、切断時に捨てます。
- **`preview_motion`**：1〜64 個のプレビュー用インスタンスを配置します（[プレビューの動き](editor-reference.md#preview-motion)）。`matrices` はインスタンスごとに 16 要素を並べた 1 次元配列で、エフェクト空間・メートル単位の行優先・列ベクトル行列（最終行 `0 0 0 1`、各成分 `±1000` 以内）です。Core の Transform 変換を通して各持ち主へ当てます。0 番がプレビュー対象で、追加分は同じパッケージを同時刻で再生します。World Field を共有するため、1 回の `libera_effect_world_advance` で同じ Effect World 内の全インスタンスをまとめて進めてください。個数が変わったら全インスタンスを先頭からやり直して追い付かせ、`preview_reset` で追加分を消します。

</details>

### Live Game {#live-game}

**Live Game** は、編集中のエフェクトを動いているゲームの開発ビルドへ直接送り、実際のライティングやポストプロセス、背景の中で調整する機能です。セッション管理（スロット、世代、上限付きキュー、完了通知、バイト予算、差し替え規則）と隔離されたローカル spool フォルダー（`endpoint.json`、`request.json`、`response.json`。ネットワークポートは使いません）はすべて Core が持ちます。エンジンは再生の生成とカウントだけを行います。

- **C++**（`liberafx/engine/Live/LbLiveGame.h`）：`host::LiveGameEngine`（パッケージバイト列から非表示で `create`、`commit` で表示）と `host::LiveGamePlayback`（`naturalEnd`、`finished`、`renderCount`、`clearDebugDraw`）を実装し、`LiveGameEndpoint::open(root, "<engine>", session, processId)` を 1 回、`pump(engine)` を毎フレーム呼びます。
- **C ABI**（`liberafx/Live.h`）：`LiberaLiveGameEngine` を埋め、`libera_live_game_create`、`libera_live_game_endpoint_open`、`libera_live_game_endpoint_pump` を呼びます。コールバックは `process`、`pump`、終了処理の中から所有スレッド上でロックを持たずに呼ばれます。

開発ビルドで明示的にオプトインしたときだけ、既存の専用絶対パスフォルダーで使ってください。信頼境界は `docs/design/live-game-sessions.md` に、最短のエンジン側実装は Godot リファレンス実装の `src/Live/LiberaFxGodotLiveGame.cpp` にあります。

#### アセットの上書き {#asset-overrides}

Live Game の受け口は **転送（Transfer）** も扱います。開いているアセットをそのまま送り、プロセス終了または取り消しまでそのアセットの上書きとして保持します。以降にそのアセットから作られるエフェクトは転送版を再生し、再生中のエフェクトやゲームコードは変えません。Core はプロセス全体でスレッドセーフな登録簿を持ち（最大 64 件、1 件 16 MiB、合計 256 MiB）、対象エンジンや参照アセットを含め `.lfxp` と同じ検証を行って `asset-override`、`asset-revoke`、`asset-revoke-all` に応答します。

開発ビルドのみに次の 3 箇所を入れます（出荷ビルドではすべて省きます）。

1. **ホスト作成・プリウォーム・プールの前に上書きを確認する**：C++ では `host::processAssetOverrides().find(bytes, count)`（読むあいだ `shared_ptr` を保持）、C ABI では `libera_asset_override_copy_for_package(bytes, count, destination, capacity, &size)`（`Package.h`、`LIBERA_NODE_NOT_FOUND` なら元のバイト列を再生）。
2. **不足アセットの確認に答える**：`LiveGameEngine::hasAsset(kind, identity)`（C ABI では `LiberaLiveGameEngine` 末尾の `hasAsset` コールバック。未設定の表はすべて許可）をレンダラーと同じ解決手順で実装します。false を返すとアセット名付きで転送が拒否されます（アセット本体は転送されません）。
3. **上書き中の目印を表示する**：`processAssetOverrides().size()`（C ABI `libera_asset_override_count`）が 0 でない間、画面に印を出します（`revision()` は転送・取り消しのたびに変わります）。

最小アダプターの `--asset-override` モード（期待ログ `AssetOverride.log`）が、転送前・転送後・取り消し後の 3 つのホストを確認する例です。

<details markdown="1">
<summary>Godot と Unity のリファレンス実装でのつなぎ方</summary>

- **Godot**（`src/Live/LiberaFxGodotAssetOverride.cpp`、エディターとデバッグ書き出し用のライブラリーにだけあります。リリース書き出し用では `LiberaFxGodotNoDevelopment.cpp` がアセット自身のバイト列を再生します）：`LiberaFxEffect.play`、`prewarm`、`LiberaFxFluidPool.prewarm` が上書きバイト列を読みます。`LiberaLiveGameEndpoint` は `resource_bindings`、シーン内 `LiberaFxEffect` のバインド、`res://` リソースの順で `hasAsset` に答えます。シーンルートノードが印とログを出し、`Tests/live_game_asset_override_smoke.gd` が実受け口で検証します。
- **Unity**（`Runtime/Live/LiberaFxAssetOverride.cs`、C ABI のみ。アセンブリ `LiberaFx.Unity.Live` はエディターと Development Build にだけあり、ランタイムの `LiberaFxDevelopment` に登録します）：`LiberaFxEffect.Play`、`Prewarm`、`LiberaFxFluidPool.Prewarm` が上書きバイト列を読みます。`hasAsset` は受け口バインディング、読み込み済みエフェクトの解決済みバインディングと上書き、バインディングアセット、（エディターでは）インポーターの解決の順で確認し、`Play` が未登録アセットを補います。画面ラベルはシーン遷移後も残り、`LiberaFxAssetOverrideVerification` が実受け口で検証します。

</details>

## アダプターを確かめる {#verify}

- **ネイティブテスト**：対象のコンパイラとプラットフォームで `ctest` を実行し、ビルドテストで `libera_math_determinism_check` を呼びます。
- **最小アダプターのログ**：`LIBERAFX_RUNTIME_FIXTURE_ROOT` を設定して `ctest` を実行すると、`liberafx_minimal_adapter` の出力と `Core/examples/MinimalAdapter/expected/*.log` を比較します。自分のアダプターでも同じ値をログに出して突き合わせられます。意図した変更後は `CompareLog.cmake -DUPDATE=1` で期待ログを更新します。
- **フィクスチャ**：`Tests/Program.cs` が機能ごとのパッケージを書き出します（`--spawnable-adapter-fixtures`、`--cpu-particle-fixture`、`--draw-order-fixtures`、`--bounds-fixtures`、`--point-set-fixtures`、`--render-target-fixtures` など）。3 つのリファレンス実装が同じフィクスチャと同じ期待値で検証しています。
- **GPU の基準テスト**：`Converter/Gpu.Tests` がインタープリターの期待出力を定義しています。
- **機能チェックリスト**：`Tools/test-features.json` が各機能とリファレンス実装のテストを対応づけています。

立ち上げ順の目安：Core のテスト → CPU スプライトのフィクスチャ再生 → 持ち主の行列と座標 → Game I/O とイベント → ソートとバウンズ → モデルとリボン → エンジンのメッシュ → シェーダー → GPU 実行部分 → GPU Particle・流体・Procedural Texture → ライブプレビューと Live Game。

## アダプターに残る部分 {#known-gaps}

バイナリの描画記述、Procedural リソース、GPU ペイロード、フレームの流れ、GPU 仕事リストの計画、リボン、流体、Render View 規則、スプライトタイムライン、ライブプレビュー、Live Game、デバッグフックなど、エンジンに依存しない規則はすべて Core にあり、C ABI だけで全機能へ届きます。

アダプターに残るのは、エンジン固有の仕事だけです。

- **アセットを探す**：不透明な識別子文字列から、エンジンのマテリアル・メッシュ・テクスチャを解決する。
- **シーン深度を読む**：GPU の Scene Depth 用に深度バッファを取得し、CPU 衝突用に縮小コピーを読み戻す。
- **結果をエンジンのバッファとテクスチャへ写す**：GPU 実行部分（および流体グリッドプールの確保・破棄コールバック）を動かし、GPU や CPU の結果を頂点バッファ・インスタンスバッファ・テクスチャへ配置する。
- **エンジンのマテリアルで描画を発行する**：描画コール、全画面パス、ポストプロセスパスをレンダラーへ渡す。
- **ソーターとカラー**：Core の描画順キー、ビューごとの規則、バウンズ（`FrameInputs`、`LbDrawPlacement.h`、`LbRenderViews.h`、`LbDrawVisibility.h`）をエンジンのソーターとカラーへ渡す。

Core を開発する人へ：Unreal Engine のビルドはファイルごとのラッパーで Core をコンパイルします。Core の `.cpp` を追加・改名・削除したら、ラッパーを書き出す `python Tools/Write-CoreWrappers.py` を実行し、`-DLIBERAFX_CXX_STANDARD=20` でビルドして C++20 固有の問題を早めに確認してください。
