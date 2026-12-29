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

目安：アダプターに *ロジック*（計算式、どの粒を描くかの規則、評価の順番）を書きそうになったら、まず Core を探してください。エンジン側に残る仕事は [アダプターに残る部分](#known-gaps) にまとめています。

## ステップ 0：API を選ぶ

Core の公開面は 2 つです。

- **C++**（`Core/include/liberafx/engine/`。Core のソースと同じ機能フォルダーに分かれています）：`Host/LbSpawnableHost.h`、`Package/LbSpawnablePackage.h`、`Renderer/LbRenderGraph.h`、`Particles/LbCpuParticles.h`、`Renderer/LbRenderViews.h` とそこにあるほかのヘルパー。Unreal と Godot のアダプターはこちらを使います。エンジンが C++ で Core を一緒にビルドするならこちらです。これらのヘッダーはバージョンの間で変わることがあります。
- **C ABI**（`liberafx/LiberaFX.h`。下のエントリをすべて含みます。使うエントリだけを含めてもかまいません）。共有ライブラリ `liberafx_native` が公開します。Unity のアダプターはこれだけを使います。マネージドやスクリプトのホスト、安定したバイナリ境界が必要なときはこちらです。どの呼び出しも `LiberaResult` を返し、ハンドルは不透明な 64 ビット値です。起動時に `libera_abi_version` を確認してください。

C ABI は、スポーナブルホスト、Game I/O、イベント、CPU パーティクルの読み出し、Point Set の入力、Field、Render Graph、スプライトとリボンのヘルパー、ポストプロセス、統計をカバーします。#139 からは、以前は C++ にしかなかった機能も使えます。宣言は機能ごとに `liberafx/` の下のエントリに分かれています。どのエントリも単独で C99 としてコンパイルでき、必要なエントリを自分で含みます。

| エントリ | C ABI のアダプターで使えるもの |
|---|---|
| `Base.h` | 公開と呼び出し規約のマクロ、ハンドル、結果コード（`LIBERA_OK` など）、値（`LiberaValue`）、`libera_abi_version` |
| `Package.h` | パッケージ、バンドル、ライブラリの読み込み（`libera_package_read_info` など）、アセットの差し替え（`libera_asset_override_*`）、プラットフォームのプロファイル（`.lfxprofile`、`libera_runtime_profile_*`） |
| `Playback.h` | スポーナブルホストとそのプール、Effect World、時間、品質、固定ステップ、終了、イベント、テンプレート、予算。準備済み再生のキャッシュ（`libera_prepared_cache_*`。互換のホストの取得も含む）、エンジンのジョブシステムを使う Effect World のオプション（`libera_effect_world_create_ex`、統計）、ホストのすべてのオプション（`LiberaSpawnableHostOptions`、`libera_spawnable_host_create_ex`）。プラットフォームのプロファイルをホストや World に適用する関数 |
| `Player.h` | 動いているゲームの再生：開始、停止、やり直し、終了、一時停止、エラー、全エフェクトのフレーム、知らせの順番（[下記](#playback)） |
| `GameIo.h` | Game I/O のプロパティとシグナル、フレームの入力（`libera_frame_inputs_*`）、ゲームタグ |
| `GlobalGameIo.h` | すべてのエフェクトに共通の値と Signal（[下の節](#global-game-io)） |
| `Particles.h` | CPU パーティクルの数、読み出し、時間、イベント |
| `PointSets.h` | Point Set の入力（メッシュ、スキン、モーフ、カーブ、点、テクスチャ）、共有の Point Set、GPU の Point Set |
| `Fields.h` | World Field、外部の形状と Field の問い合わせ、GPU・Fluid・パーティクルの Field のソース、Fluid 2D / 3D の設定、光、描画、Fluid Field の格子、Fluid のグリッドプール（ステップそのものは `GpuWork.h`） |
| `Constraints.h` | GPU プログラムの Constraint のデータ |
| `Collision.h` | CPU パーティクルが衝突するシーンの深度 |
| `Renderer.h` | 描画。下のすべてを含みます（レンダラーごとに `liberafx/renderer/` の下の 1 ファイル。新しいレンダラーはそこに 1 ファイル足します） |
| `renderer/RenderGraph.h` | Render Graph と、パーティクルの描く順（並べ替え） |
| `renderer/Draw.h` | どのレンダラーにも共通のもの。描画の記述、LOD とレベル、可視性、Render View の規則（名前、カメラの一覧、ステレオの中心、同じビューの判定）、描画のバウンズ、ポストプロセスのエントリ |
| `renderer/Sprite.h` | スプライト、スプライトアニメーションのサンプル（`libera_particle_sprite_animation_*`。マテリアルのフリップブックのチャンネルも含む）、CPU スプライトをエンジンの GPU スプライトの経路で描く関数（#151：`libera_render_description_draw_cpu_sprite_gpu`、`libera_cpu_sprite_gpu_pack`、Auto バウンズのヘルパー） |
| `renderer/Procedural.h` | Procedural のモデルとピクセル、変化しないリソースの識別子（`libera_render_description_procedural*`、`libera_procedural_adapter_*`）、ジオメトリの計画、パーティクルのマテリアルの値 |
| `renderer/Metaball.h` | メタボールのメッシュ |
| `renderer/VertexAnimation.h` | テクスチャで動くモデルのファイルとフレーム |
| `renderer/Ribbon.h` | リボン（`libera_ribbon_*`。`libera_ribbon_adapter_*` は描画の記述とホストからリボンのジオメトリを作ります。描画の `viewDependent` が 0 でないときは、更新のあとに `libera_ribbon_adapter_build_view` で、2 台目からのカメラごとに帯を作り直します。15 台まで。どのカメラにも見えないリボンは、`libera_ribbon_adapter_set_build_mesh` で帯を作らずに更新でき、同じフレームで必要になったら `libera_ribbon_adapter_build_pending` で作れます。法線を読むマテリアルには、`libera_ribbon_adapter_set_surface_normals` と `libera_ribbon_adapter_surface_normals` で頂点ごとの法線を渡せます。`libera_ribbon_adapter_camera` はカメラをリボンの空間に置き、`libera_ribbon_adapter_decide_strip` は更新で帯を作り直すかどうかを決め、`libera_ribbon_adapter_write_strip` は仕上がった頂点・インデックス・境界ボックスを自分のバッファに直接書き込みます）と、Topology に沿ったリボン（`libera_ribbon_topology_*`、`LiberaTopologyComputeExecutor`） |
| `renderer/Decal.h` | CPU または GPU パーティクルの Render Graph の行から作るデカールの箱（`libera_decal_boxes`）。箱ごとにエンジンのデカールを 1 つ置きます |
| `renderer/Project.h` | プロジェクト独自のレンダラー。種類が `LIBERA_DRAW_PROJECT` の描画の 1 フレーム分を、エンジンの軸と単位の配列で受け取ります（`libera_renderer_frame_*`）。ゲームのコードが名前で登録するレンダラーも、ここで扱います（`libera_renderers_register`、`libera_renderers_find`） |
| `Gpu.h` | GPU のペイロード、バッチ、GPU パーティクルのレイアウト、GPU の純粋な演算 |
| `GpuWork.h` | 1フレームの GPU の仕事を1つのリストにしたもの。バッファー、ディスパッチ、定数が入り、エンジン側の実行部分が記録する（今は Render Graph、パーティクルの並べ替え、スプライトとモデルのインスタンス、マテリアルのパラメーター、メタボール、2つのステップの間のパーティクル、描画の範囲の計測、ポイントセットのソース、拘束、フィールドのソース、リボンの帯、Fluid 2D / 3D のステップ全体：開始、サブステップ、しぶき、読み手のための格子、停止） |
| `Vm.h` | スポーナブルホストより下のプログラム、インスタンス、ジェネレーター。ツール向けの Core 自身の値として、番号で選んだ VM の演算 1 つ（`libera_vm_operation_info`、`libera_vm_evaluate`）と、状態を持たない組み込みノード（`libera_builtin_node_evaluate`） |
| `Math.h` | 座標の基底（`libera_coordinate_convert`）、作ったままの F-Curve の指定した時刻での値（`libera_curve_sample`）と、重み付きの区間をパッケージと同じ形に分けたキー（`libera_curve_expand_weighted`）、共通の乱数の規則（`libera_random_*`）、決定性の確認（`libera_math_determinism_check`）。ビルドのテストで一度呼んでください。Core の CPU の結果は、fast-math も融合積和（FMA）も使わないときだけ全プラットフォームでビット単位で一致します。一致しないときは、コンパイラのフラグが `Core/CMakeLists.txt` と違っています |
| `CustomNodes.h` | 実行時のカスタムノード登録（`libera_custom_nodes_register`）。カスタムノード ABI v2：値は `float` で、ポートごとに型を持ちます（`LiberaVmType`：Float〜Float4、Int32、Matrix3x3/3x4/4x4。行列は行優先の 1 つの値）。入力は最大 16、出力は最大 8 で、`inputSlots` / `outputSlots` で位置を示します。省略可能な `functionBatch` は SoA の列を受け取ります。`time` は、そのカスタムノードを置いた場所で **時間** ノードが返す値です。パーティクルのステージの中でも、エフェクトまたは Spawnable インスタンスの秒数です（2026.12.583 まではパーティクルの年齢でした。年齢が要るときは **パーティクルの経過時間**（Particle Age）を入力につなぎます）。`lanes` と `parallelFor` と `parallelForUser`、または `workerThreads` で、単独で進めるホストにゲームのスレッドを渡します。粒の多い CPU パーティクルのシステムが Update に使います（[スレッド](#threads) を参照） |
| `Statistics.h` | カウンター、制限、コストの計測、プロファイラーのマーカー |
| `Live.h` | Live Game、ライブプレビューのプロトコル（フレーム、シーケンス、コールバックへの振り分け、プレビューの時計、招待、ライブ再起動の判定：`libera_preview_*`）、どのプラットフォームでも使える実行デバッグのフック |
| `LivePreview.h` | ライブプレビューのすべて：エディターを見つけ、確かめ、接続し、受け取る（`libera_live_preview_*`）。`LiberaFX.h` にも `liberafx_native` にも入りません。エディターと開発ビルドのための独立したライブラリ `liberafx_live_preview` です。出荷するゲームにはリンクしません |

## ステップ 1：Core をビルドする

方法は 3 つあります。どれを選んでも、定義（define）の設定は要りません。

| 方法 | 向いている場合 | リンクするもの |
| --- | --- | --- |
| [DLL](#build-dll) | C# やスクリプト言語から使う。または、エンジンをビルドし直さずに Core だけを入れ替えたい | `liberafx_native` |
| [静的リンク（CMake）](#build-static) | エンジンを CMake でビルドしている | `liberafx_static` |
| [ソースを自分のプロジェクトに入れる](#build-sources) | Visual Studio のソリューションなど、独自のビルドを使っている | なし。Core が自分のモジュールの一部になります |

### DLL {#build-dll}

```sh
cmake -S Core -B build
cmake --build build --config Release --target liberafx_native
```

インクルードパスは `Core/include` です。Windows では `build/Release/liberafx_native.lib` をリンクし、`liberafx_native.dll` をプログラムの隣に置きます。DLL から使えるのは C のインターフェースだけです。

### C# から DLL を使う {#csharp}

C# のエンジンでは、`DllImport` を自分で書く必要はありません。`Plugins/Unity/Runtime/Interop/LiberaNative.generated.cs` を 1 つ、プロジェクトにコピーします。
C ABI のすべての関数・構造体・列挙型がヘッダーから生成されていて、Unity のものは何も使いません。C# 9 と `AllowUnsafeBlocks` が必要です。
このファイルとライブラリは、同じバージョンのものを使ってください。

```csharp
fixed (byte* bytes = package)
    LiberaNative.libera_spawnable_host_create(bytes, (ulong)package.Length, 0, 0, 128, 10000, out var host);
```

名前はヘッダーと同じで、型だけは先頭の `Libera` が `Native` になります。そのため、使い方はヘッダーのコメントで分かります。呼び出しは、コピーもメモリの確保もしません。
`Samples/OwnEngine.CSharp` は、これでエフェクトを再生するコンソールプログラムです。ライブラリをプログラムに直接リンクする場合（iOS など）は、`LIBERA_NATIVE_INTERNAL` を定義します。

### 静的リンク（CMake） {#build-static}

```cmake
set(LIBERAFX_BUILD_INTEROP OFF)   # DLL を作らない
add_subdirectory(<path>/Core liberafx)
target_link_libraries(my_engine PRIVATE liberafx_static)
```

プロジェクトの言語には C と CXX の両方が必要です。`liberafx_static` には、C++ のクラスと C のインターフェースを含む Core のすべてが入っています。

### ソースを自分のプロジェクトに入れる {#build-sources}

`Core/Source` 以下の `.cpp` を、`Gpu/LbInteropGpuReference.cpp` を除いてすべて追加します。除く 1 つは、CMake が作るファイルを必要とし、中身はツール向けの関数 1 つ（`libera_gpu_pure_operation`）だけです。そのうえで、次のように設定します。

| | Visual Studio | GCC、Clang |
| --- | --- | --- |
| インクルードパス | `Core/include` | `Core/include` |
| 言語 | `/std:c++17` 以上、`/EHsc`、`/utf-8` | `-std=c++17` 以上 |
| 浮動小数点 | `/fp:precise`（既定値） | `-ffp-contract=off -fno-fast-math` |
| リンク | `advapi32.lib` | スレッド |

浮動小数点を高速モードにすると、コンピューターによってエフェクトの見た目が変わってしまいます。Visual Studio で `/fp:fast` にすると、メッセージを出してビルドが止まります。

Core を含む自分の **共有** モジュールから C の関数を公開したいときは、モジュール全体で `LIBERA_INTEROP_API` を自分のエクスポート用マクロとして定義します。Unreal のプラグインもこの方法です。`LIBERA_INTEROP_BUILD` は `liberafx_native` をビルドするときだけに使います。

### ビルドを確かめる

```c
#include <liberafx/LiberaFX.h>
#include <stdio.h>
int main(void) { printf("%u\n", (unsigned)libera_abi_version()); return 0; }
```

これがリンクできて数字が出れば、選んだ方法で使えています。新しいコンパイラーやプラットフォームでは、続けて Core のテストも動かしてください。エンジンは要りません。

```sh
cmake -S Core -B build -DLIBERAFX_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

CMake のそのほかのオプション：`LIBERAFX_PROJECT_NODE_SOURCES`（プロジェクトの C++ ノード）、`LIBERAFX_BUILD_BENCHMARKS`、`LIBERAFX_MATH_FORCE_SCALAR`（SIMD を使わない。特殊なターゲット向け）、`LIBERAFX_CXX_STANDARD`（`17`、または Core を C++20 でビルドする `20`）。

## ステップ 2：エディターにエンジンを登録する {#engine-definition}

エディターは JSON ファイルでエンジンを知ります。組み込みは `Assets/Engines/unreal.json`、`unity.json`、`godot.json` です。自分のエンジンは `%LOCALAPPDATA%\LiberaFx\Engines\`（または `<LIBERAFX_DATA_ROOT>\LiberaFx\Engines\`）に置きます。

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

- `id` は、アダプターが接続するときに名乗るエンジン名です（[ライブプレビュー](#live-preview) を参照）。
- `fileSuffix` は書き出すパッケージの名前になります：`Fire.myengine.lfxp`。パッケージは対象エンジンを記録しているので、インポーターはほかのエンジン向けのパッケージを拒否してください。組み込みの 3 つのインポーターもそうしています。対象エンジンは `libera_package_read_info`（`Package.h`：対象エンジン、パッケージの版、テンプレートと Game I/O のポートの数、フラグ。フラグには `LIBERA_PACKAGE_AUTO_DESTROY_WHEN_IDLE` や、放出が続けられる間ルートが生き続けることを示す `LIBERA_PACKAGE_ROOT_EMISSION_KEEP_ALIVE` があります）か、C++ なら `loadSpawnablePackage` の `targetEngine` で読みます。ヘッダーを自分で読まないでください。`libera_package_read_needs`（C++ では `readPackageNeeds`）は、深度テクスチャやデカールなど、パッケージがレンダラーに求めるものを返します。インポートのときにプロジェクトの設定と比べて、足りなければ警告してください。
- `binding` は `path`（アセットをパス文字列で参照し、`pathPrefix` を付ける）か `engine`（エンジンが不透明な識別子を解決する）です。
- `coordinates`（必須）は、あなたのエンジンの空間です。ここが唯一の置き場所です。`axes` は、エフェクトの X（右）、Y（上）、Z（前）がエンジンのどの軸になるかです。1、2、3 があなたの X、Y、Z で、マイナスで向きが逆になり、どれも 1 回ずつ使います。`unitsPerMetre` は 1 m があなたの単位でいくつかです（1e-9〜1e9）。例は Z アップ・左手系・センチメートルのエンジンで、エフェクトの上は +Z、前は −Y になります。エディターは壊れた基準を受け付けず、右手系か左手系かを割り出して表示し（`libera_target_engines`）、アダプターが送るエンジンのメッシュをこの基準で変換します。そのため `asset_mesh` の返事では `axes` と `unitsPerMetre` を省けます。返事にそれらがあって定義と違うときは、そのメッシュには返事の値を使い、エディターのログに警告を出します。実行時は同じ値を `setCoordinateBasis`（ステップ 3）で Core に渡します。独自の空間を持つゲームは、そこで別の値を設定できます（[単位](engine-differences.md#units)）。
- `renderers`（必須、1 つ以上）は、エンジンのレンダラーと、それぞれが描けるものです。[下の説明](#renderers)を見てください。
- `preview`（任意）は、[ライブプレビュー](#live-preview) があなたのエンジンへどう届くかを決めます。
  - `capability`：パッケージプレビューを求める hello の機能名。
  - `framing`：`package` なら Program フレームの中身はパッケージ。`packageWithBindings` なら `LFXU`、リソースのバインディング JSON、パッケージの順。
  - `signalControl`：Editor Send を運ぶ制御メッセージの名前。
  - `projectResources: false`：プロジェクト単位のリソースを解決できないエンジン。
  - `parameterDeltaCapability`：パラメーターの差分を、この機能も名乗ったクライアントにだけ送る。
  - これがなければ、エディターはパッケージを送りません。

### レンダラー {#renderers}

ゲームで使えるレンダラーを書きます。たいていは Deferred と Forward の 2 つで足ります。Forward+ は Forward に含めます。レンダラーが 1 つだけのエンジンや、別の名前のエンジンでは、それだけを書いてください。

- `id` はプロジェクトとエフェクトに保存されるので、後から変えないでください。`name` はエンジン名の後ろに表示します。`engineName` はエンジンでの名前です。
- `featureLevel` は必須です。3（フル）、2（控えめ）、1（最小）のどれかを書きます。この Feature Level は LIBERA FX 独自の段階で、エンジンや Direct3D の Feature Level とは別のものです。プロジェクトがレンダラーをまとめて扱うための分け方で、プロジェクトごとに変えられます。何が描けるかは表しません。
- 1 つのレンダラーに `usual: true` を付けると、新しいプロジェクトで最初からチェックが付きます。`note` は、設定画面でそのレンダラーの横に出す文です。どちらも省略できます。
- `features` には、そのレンダラーで各機能がどうなるかを書きます。書かなかった機能は「不明」になるので、短いファイルでも間違ったことは言いません。機能は `cpuSprites`、`cpuModels`、`cpuRibbons`、`cpuMetaballs`、`gpuParticles`、`gpuSurfaceMaterials`、`fluids`、`stillTextures`、`movingTextures`、`proceduralMaterials`、`openOpacity`、`depthFade`、`decals`、`decalFluidTextures`、`sceneDepth`、`postProcess`、`renderTargets`、`renderTargetModels`、`distortion` です。意味は[エンジンごとの違い](engine-differences.md#renderers)の表を見てください。
- `is` は `yes`、`limited`（制限付き）、`no`、`unknown` のどれかです。`from` は、エンジンで見たなら `run`、コードで確認しただけなら `code` です。`run` には `check` でテストの名前を書けます。
- `no` には `then` が必要です。エフェクトの残りが再生されるなら `leftOut`、全体が始まらないなら `effectDoesNotStart` です。
- `why` は、エフェクトを作る人に見せる文です。制限、理由、必要な設定を書きます。

知らない機能や項目があるファイルは、その名前を示して読み込みを断ります。

パッケージはエディターの書き出しかコンバーターで作ります（[一括変換](batch-conversion.md)）。エフェクトはエンジンのアセット（マテリアル、メッシュ、テクスチャ）を **識別子の文字列** で参照し、パッケージはその中身を解釈しません。解決するのはアダプターです。リポジトリの `docs/design/engine-resources.md` と `docs/asset-references.md` を参照してください。

## ステップ 3：エフェクトを再生する

最小限は、パッケージを読み、ホストを作り、毎フレーム進めることです。

**最小アダプターから始めてください。** `Core/examples/MinimalAdapter/MinimalAdapter.c` は、書き出したパッケージをエンジンなしで再生します。C 言語で、C ABI だけを使っています。スコープごとの描画、Procedural のリソース、GPU ペイロードを説明として読み（`libera_render_describe`、`libera_render_description_procedural*`、`libera_gpu_payload_read`）、下のフレームの流れを回し、ライフサイクルのイベントでスコープを開け閉めし、エンジンならバッファーを埋める場所でパーティクルの数をログに書きます。ネイティブテストと一緒にビルドされます（`liberafx_minimal_adapter <package.lfxp> [frames] [fps]`）。ログを書いている各段を、あなたのエンジンのコードに置き換えていきます。

```cpp
#include <liberafx/engine/Package/LbSpawnablePackage.h>
#include <liberafx/engine/Host/LbSpawnableHost.h>

liberafx::SpawnablePackage package;
if (liberafx::loadSpawnablePackage(bytes, size, package) != liberafx::Result::Ok) { /* 報告 */ }
std::unique_ptr<liberafx::SpawnableHost> host;
liberafx::SpawnableHostOptions options; // テンプレートごとの同時数、メモリ予算、イベントと命令の予算
liberafx::SpawnableHost::create(std::move(package), options, host);
host->advance(0.0, 0.0);                 // 最初のフレームで、ルートが時刻 0 から始まる
```

C ABI では `libera_spawnable_host_create(bytes, size, maxActivePerTemplate, memoryBudgetBytes, eventCapacity, instructionBudget, &host)` と `libera_spawnable_host_advance(host, time, delta)` です。

メモリの上限は Spawnable のテンプレートごとです（既定 4 MiB）。この上限はインスタンスの枠に使います。枠 1 つはふつう 1〜3 KiB です（エフェクトの値と入力の分）。枠は必要になったときに今ある数と同じだけ増えます（1、2、4、8…）。そのため、使うメモリは再生中のインスタンスに必要な量の最大 2 倍になることがありますが、メモリの上限と `maxActivePerTemplate` は超えません。イベントキューは小さく始まり、必要に応じて増えます。`eventCapacity` 自体はメモリを使いません。読まれていないイベントがこの数になると、`advance` がゲームに読むよう求めます。どちらの上限でも、超えた Spawn は作られずに数えられ、エフェクトは続きます。数は `libera_spawnable_host_counters`、いちばん多く作られなかったグループは `libera_spawnable_host_instance_limit_report`、その名前（持ち主も含めて "Rocket / Burst"）は `libera_spawnable_host_copy_group_name` で読めます。

### たくさんのエフェクト：再生の管理を Core に任せる {#playback}

ゲームには、エフェクトを再生するコンポーネントがたくさんあります。そのときは `liberafx/Player.h` の **ステージ** と **プレイヤー** を使います。開始、停止、やり直し、終了、一時停止、エラーのときに何が起きるかは Core が決めます。すべてのエフェクトをまとめて進め、起きたことをいつも同じ順番でゲームに知らせます。Unreal、Unity、Godot のプラグインもこの方法で動いています。

| | 数 | 役割 |
| --- | --- | --- |
| ステージ（`LiberaStageHandle`） | 動いているゲームに 1 つ | 全エフェクトのフレームと、できごとの一覧 |
| プレイヤー（`LiberaPlayerHandle`） | コンポーネントに 1 つ | 再生の状態。待機、読み込み中、再生中、終了中、終了、失敗 |

**開始。** `libera_player_play` が、新しい再生にホストが要るかどうかを返します。要るときは、ホストを作り、シード、品質、Input Property を設定して、`libera_player_begin` に渡します。渡したホストはプレイヤーのものになるので、自分では解放しません。パッケージを読み込めないときは `libera_player_fail` を呼びます。やり直すときは、先に `libera_player_stop` を呼びます。

**フレーム。** 何も再生していないときも、ゲームが一時停止しているときも、毎フレーム次の順に呼びます。

| | 呼ぶもの | すること |
| ---: | --- | --- |
| 1 | `libera_stage_add` | コンポーネントごとに 1 回、進める秒数と速さを渡す。再生していないものと一時停止中のものは Core が外す |
| 2 | `libera_stage_begin_frame` | 返ってきたプレイヤーごとに、持ち主の位置、カメラ、ポーズなどの入力を書く |
| 3 | `libera_stage_advance` | なし。別のスレッドで呼んでもよい |
| 4 | `libera_stage_scopes` | Spawnable のインスタンスのために描くものを作ったり消したりしてから、描く |
| 5 | `libera_stage_next_event` を、なくなるまで | ゲームのハンドラーを呼ぶ。ハンドラーの中でエフェクトを開始、停止、解放してもよい |
| 6 | `libera_stage_end_frame` | なし。ハンドラーが例外を投げたときも呼ぶ |

インスタンス、Signal、プロパティ、エラー、終了の知らせは、`libera_player_set_heard` で指定したものだけが届きます。Gone、Hidden、Shown、Paused、Resumed を受け取るには、[専用のストア](#state-signals)をステージに渡します。

`Core/examples/MinimalAdapter/PlaybackAdapter.c` は、この形で書いた小さなゲームです。2 つのコンポーネントが、開始、一時停止、やり直し、終了をします。テストと一緒に `liberafx_playback_adapter <package.lfxp>` としてビルドされます。

次に説明するように、ホストを自分で進めることもできます。その場合、ここに書いたことはすべてアダプター側で決めます。

### フレームの流れ

3 つのアダプターは毎フレーム同じ順番で動きます。この順番を守ってください。

1. 進める前に **入力を渡す**。
   - 持ち主の行列、カメラのビュー、持ち主の不連続は **`FrameInputs`**（`liberafx/engine/Host/LbFrameInputs.h`、C ABI は `libera_frame_inputs_*`）で渡します。毎フレーム `beginFrame` を呼び、ビューごとのカメラ（パッケージが読むビューは `cameraViews` で分かります）と、持ち主の変換とその親の識別子を渡してから `publish` します。カメラカット（エンジン自身のカット通知か、`cameraCutDistance` を超える移動）、テレポート、付け替え、ゲームからの報告は Core が判定し、`__LFX_CAMERA*` と `__LFX_DISCONTINUITY*` を書き込みます。Owner Matrix はパッケージが読むときだけ書きます。同じフレームに 2 回 publish しても同じ値が書かれます。エフェクトはメートル単位、X 右・Y 上・Z 前で作られています。自分で変換せず、エンジンの符号付きの軸と単位を `setCoordinateBasis` で一度だけ Core に伝えます（[座標と単位](engine-integration.md#coordinates-and-units)）。
   - スキン付き Point Set のポーズとモーフの重み、スプライン、ゲームの点。
   - 品質レベルとタイムスケール（`setHostQuality`、`setTimeScale`）。
   - 使用中のレンダラー：最初の advance の前に 1 回、変わったらもう一度、`setRenderer(id)`（`libera_spawnable_host_set_renderer`）を呼びます。渡すのはエンジン定義の `id` で、エンジン側の呼び名ではありません。Core がこれを Feature Level に直し、そこでオフのものを止めます。エフェクトがその id を知らないときは、何もオフになりません。`rendererWarning()`（`libera_spawnable_host_copy_renderer_warning`）の文を、エフェクトごとに 1 回ログに出してください。ライブプレビューの hello でも、同じ id を `renderer` として送ります。
   - 再生のシード。最初の advance の前に 1 回渡します（`setSeed`、C ABI は `libera_spawnable_host_set_seed`）。どこからもらうかは、Play が呼ばれたときに `libera_package_seed_source` で調べます。`LIBERA_SEED_FIXED` なら、エフェクトが自分のシードを持っているので渡しません。`LIBERA_SEED_SHARED` なら、ゲームの次の `libera_random_play_seed(gameSeed, counter++)` を渡します。`gameSeed` は `libera_random_initial_game_seed()` から始めます。`LIBERA_SEED_TRULY_RANDOM` なら `libera_random_truly_random_seed` を渡します。置いたエフェクトにゲームがシードを決めたときは、それを優先します（[ゲームのシード](time-and-determinism.md#game-seed)）。使われているシードは `instanceSeed()`（`libera_spawnable_host_instance_seed`）で読めます。ルートの GPU プログラムにはこの値を `EmitterSeed` として渡し、生成されたインスタンスの GPU プログラムにはその Spawn イベントの `seed` を渡します。こうすると GPU のパーティクルは CPU のパーティクルと同じ乱数を引きます（[GPU の乱数](gpu-particles.md#random)）。パーティクルのシステムは自分の設定を持てるので、渡す前に、それぞれのシードを `systemSeed(nodeId, seed)`（`libera_spawnable_host_system_seed`）に通してください。`nodeId` はそのプログラムのノードの id です。`libera_package_seed_source` の `takesTrulyRandom` が 1 のときは、その再生のために `libera_random_truly_random_seed` を 1 つ引き、`setSeed` の後で `setTrulyRandomSeed`（`libera_spawnable_host_set_truly_random_seed`）に渡します。
2. 単調増加でスケール前の時間とフレームの経過時間で **進める**：`advance(time, delta)`。`QueueRejected` が返ったら、`eventCapacity` 以上のイベントが読まれずに残っているため、何も進んでいません。イベントを取り出してから同じ時刻でもう一度進めます（最大 16 回）。`host::advanceRetrying(host, time, delta, drain)` がそのとおりに動きます。`host::advanceFrame(host, inputs, time, delta, drain)`（C ABI では `libera_frame_inputs_advance`）は 1〜3 を 1 回の呼び出しで行います。publish し、再試行つきで進め、最後に取り出します。C ABI では `drain` はライブラリのロックの外で呼ばれるので、その中から API を呼び戻してかまいません。GPU パーティクルの発生量は `host::scopeEmissionWindow`（`libera_spawnable_host_emission_window`）から取ります。スコープごとの発生終了がそこで適用されます。
3. **出力を取り出す**：`popEvent`（ライフサイクル、生成、終了）、`popGameIoEvent`（ゲームプレイのコード向けの Output Signal とプロパティ）、CPU パーティクルのイベント、統計。
4. **描く**：スコープごとに粒を読み、描画します（次のステップ）。エンジンにポストプロセスがあれば、ポストプロセスのエントリも読みます。
5. **終える**：ゲームから終わらせるときは、後を任せる `finish(seconds)`（`libera_spawnable_host_finish`）か、すぐ止める `stop()` を使います（[Finish と Stop](signals-and-lifecycle.md#finish)）。ルートの終了が報告されたら、ホストを解放するかプールに戻します。**Finish の状態** ノードの値は `finishState()`（`libera_spawnable_host_finish_state`）で読めます。毎フレーム、GPU カーネルの `FinishTime`（終了中は時間 + 1、それ以外は 0）と `FinishProgress`、`libera_render_graph_set_finish_state` に渡します。`requested`（C では 1 つ目の値が 2）はゲームが Finish を呼んだという意味です。それ以降は、ルートの GPU システムのイベントスポーンに、イベントを取り込むビットを立てないでください。

スレッド：ふつうの呼び出しは所有スレッドからだけで、並行には呼びません。入力と出力の区切りのあいだはホストをワーカーに渡せます（共有シミュレーション）。アダプターはこれで多くのエフェクトを複数コアに分けています。最初はシングルスレッドで始めてください。

### ゲームからエフェクトを操作する {#game-api}

どれも `GameIo.h` と `Playback.h` にあります。

- **作成時のオプション。** `LiberaInstanceOptions` に `size = sizeof`、ゲームタグ、そしてシード、タイムスケール、予算の優先度、非表示で開始、凍結して開始のうち指定するものの `flags` を入れ、`libera_spawnable_host_pool_acquire_with_options` を呼びます。
- **プロパティ。** `libera_spawnable_host_set_game_property` は最初の advance の前でも使えるので、時刻 0 のバーストからその値が見えます。`libera_spawnable_host_get_game_property` は、Input Property なら今の値、Output Property なら最後に終わったステップの値を返します。`libera_spawnable_host_clear_game_property` は始まりの値に戻します。パッケージの初期値か、自分で渡した値です。
- **始まりの値。** `libera_package_read_game_io_port` は、再生する前にパッケージのポートを読みます。名前、種類、個数、初期値がわかるので、インスペクターの一覧を作れます。`LIBERA_GAME_IO_PORT_SETTABLE` の付いたポートには、`libera_spawnable_host_set_start_game_property` で、置いたエフェクト 1 つだけの始まりの値を渡せます。最初の advance の前に呼んでください。ゲームが入れた値は、どちらよりも優先されます。
- **名前を番号で。** 毎フレーム呼ぶときは、`libera_name_id` で名前の番号を一度だけ取り、名前が `_by_id` で終わる関数を使います。プロパティの設定・読み取り・クリア、Signal の送信、Signal での停止と、生成された 1 つのインスタンスへの同じ呼び出しにあります。番号を取るのにエフェクトは要らず、どのエフェクトでも同じ番号です。ファイルには保存しないでください。0 は「名前なし」です。
  ```c
  uint64_t speed = libera_name_id("Speed", 5);                                        /* 一度だけ */
  libera_spawnable_host_set_game_property_by_id(host, speed, &value, 1);              /* 毎フレーム */
  ```
- **共有する名前を番号で。** World Field のタグは、エフェクトとゲームが共有する名前です。`libera_shared_name` でタグの番号を一度だけ取り、`libera_effect_world_set_external_shape_by_id`、`libera_effect_world_query_fields_by_id`、`libera_spawnable_host_set_gpu_field_source_by_id`、`libera_spawnable_host_set_fluid_field_source_by_id` に渡します。同じ番号は Point Set の Shared Points、スロット、メッシュにも使えます。`libera_effect_world_set_shared_points_by_id` と、`PointSets.h` にある `_by_id` の関数です。2 つの名前が同じ番号になったときは、後の名前の番号が 0 になり、何にもつながりません。どの 2 つかは `libera_spawnable_host_point_set_message` でわかります。ごくまれなことです。片方の名前を変えてください。
- **最初の advance。**最初の advance の前の Signal は `LIBERA_NOT_READY` です。
- **状態。** `libera_spawnable_host_game_state` はビットを返します。非表示、凍結と、停止・終了中・終了済みのどれか 1 つです。すでに終わったエフェクトへの Stop と Finish は `LIBERA_OK` を返します。
- **手動で進める。** 遠いエフェクトを間引くには、`libera_effect_world_advance` のほとんどのフレームで `LIBERA_FRAME_HOLD` を渡します。シミュレーションは動かず、Field はワールドに残ります。N フレームごとに `LIBERA_FRAME_ALL_STEPS` を渡し、たまった時間を `delta` に入れます。すべてのステップが動き、時間は捨てられません。ワールドなしなら `libera_spawnable_host_advance_by(host, seconds)` が同じことをします。1 回に渡せるのは 10 秒まで（`LIBERA_ADVANCE_BY_MAXIMUM_SECONDS`）です。25 秒前に始まったように再生するには、最初の advance の後に 3 回に分けて呼びます。
- **ワールドの経過時間。** `libera_effect_world_advance` の最後の引数は、ワールドで過ぎた時間です。ふつうはフレームの経過時間を渡します。空間に残る World Field はこの時間で古くなり、1 つのエフェクトがまとめて進んだ時間には影響されません。エフェクトがないフレームでは、代わりに `libera_effect_world_pass_time(world, delta, &left)` を呼びます。`left` が 0 になったら、次の advance まで呼ばなくてかまいません。

**固定ステップ** のエフェクトは、入力が同じ時刻に変わるなら、合計時間が同じであればどう分けて進めても同じパーティクルになります。固定ステップがなければ、長い advance は 1 つの長いステップになり、結果は変わります。

### すべてのエフェクトに共通の値と Signal {#global-game-io}

`GlobalGameIo.h` に、[グローバルゲーム I/O](game-io.md#global-game-io) の値を持つストアがあります。動いているゲームごとに 1 つ、プレビューごとに別のものを 1 つ作ります。

```c
LiberaGlobalIoHandle globals;
libera_global_io_create(&globals);
libera_global_io_load_list(globals, settingsJson, settingsByteCount); /* project.lfxsettings。名前と初期値に使う */
libera_effect_world_set_global_io(world, globals);                    /* 1 つのストアを複数のワールドで使える */
```

- **届く相手。** ストアを持つワールドが進めるエフェクトに届きます。単独で進めるホストには `libera_spawnable_host_set_global_io` で渡します。ストアのないエフェクトは、パッケージに入っている値で再生されます。
- **決める、送る。** `libera_global_io_set_property`、`_get_property`、`_clear_property`、`_fire_signal` は 16 バイトの ID を受け取ります。ID と型付きの関数は、コンバーターの [`globals` コマンド](batch-conversion.md#globals)が C のヘッダーに書き出します。
- **届く時点。** advance は、始まるときに値と Signal を受け取ります。先に値、次に呼び出した順の Signal です。advance の途中で決めたものは次の advance に入り、1 回の advance の中では全エフェクトが同じ値を見ます。`LIBERA_FRAME_HOLD` のフレームはどちらも受け取りません。どのエフェクトも進めないフレームでは `libera_effect_world_skip_global_signals` を呼びます。呼ばないと、その間の Signal が後から始まるエフェクトに届きます。単独で進めるホストの一時停止を解くときは `libera_spawnable_host_skip_global_signals` を呼びます。呼ばないと、停止中の Signal が再開後に届きます。進めないワールドには新しい Signal が 1024 個まで残り、古いものは捨てられます。その数は `libera_global_io_statistics` の `droppedSignals` で分かります。
- **スレッド。** 決める、送る、受け取る操作は、いつでもどのスレッドからでも呼べます。advance の終わりを待つことはありません。
- **受け取る。** advance のたびに、`has` が 0 になるまで `libera_global_io_next_signal` を呼びます。順番は、フレームに並べたエフェクトの順、その中ではエフェクトが送った順です。`LiberaGlobalSignal` には、ID、ホスト（すでに解放されていれば 0）、エフェクトの時刻、値、位置が入っています。
- **最後の advance のあとの Signal。** Signal は advance のときにストアへ移ります。ゲームの呼び出しでエフェクトが終わり、もう進めないときは、`libera_spawnable_host_hand_over_global_signals` で送ったものを渡します。
- **必要なときだけ作る。** エフェクトがグローバルを使うかどうかは `libera_spawnable_host_uses_global_io` で分かります。使わないゲームにストアは要りません。ID の種類、型、名前は `libera_global_io_describe` で調べられます。
- **間違いに早く気づく。** `libera_global_io_statistics` は、型が一覧と違うポートを数えます。ホストごとの数は `libera_spawnable_host_global_io_mismatches` で調べられます。そのエフェクトは、書き出し直すまでパッケージの値のままです。

`LiberaGameIoEvent` と `LiberaGlobalSignal` の `position[3]` は、[Signal が送られた位置](game-io.md#signal-position)です。エフェクトの座標での絶対位置で、インスタンスの原点も含みます。World Position と同じように、エンジンの座標に変換してください。

### どのエフェクトのものか、もう無いのか {#state-signals}

`LiberaGameIoEvent` と `LiberaGlobalSignal` には、送り主を示す番号が 2 つあります。

- `effectId` は、エフェクトの 1 回の Play を表します。プログラムが動いている間、同じ番号は二度と使われません。準備済みのホストをもう一度再生したときも、新しい番号になります。ホストの番号は `libera_spawnable_host_effect_id` で分かります。
- `instanceNumber` は、Signal を送った Spawnable Group のインスタンスを表します。エフェクトのすべてのグループを通した番号です。`0` はエフェクト自身です。グループの外に出た Signal がそのまま Output Signal に届くときは、番号も付いてきます。グループの外で待つと（Delay など）、`0` になります。

`StateSignals.h` は、これらのエフェクトに何が起きたかをゲームに知らせます。グラフにノードは要りません。動いているゲームごとにストアを 1 つ作り、Play が始まるときに各ホストへ渡します。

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

| 種類 | いつ |
| --- | --- |
| `LIBERA_STATE_GONE` | Play が終わったとき、またはその中のインスタンスが 1 つ終わったとき。1 回だけ届き、その後に同じ ID のものは届きません。 |
| `LIBERA_STATE_HIDDEN`、`_SHOWN` | エフェクト全体が、ゲームか予算によって描かれなくなったとき、また描かれるようになったとき。 |
| `LIBERA_STATE_PAUSED`、`_RESUMED` | エフェクト自身の時間が止まったとき、また進み始めたとき。 |

- **知らないものは無視する。** 後のバージョンで、種類や理由が増えることがあります。
- **理由。** Gone には理由が付きます。自然に終わった、止められた、置かれていたオブジェクトが無くなった、続けられなくなった、切られた（インスタンスだけ）のどれかです。まだ動いているホストを解放するときは、その前に `libera_spawnable_host_end_play` で理由を伝えます。呼ばなければ、オブジェクトが無くなったことになります。すでに止まった、終わった、または続けられなくなったホストの理由は変わりません。
- **インスタンス。** Signal を送ったことのあるインスタンスだけが知らされます。エフェクト全体が無くなるときは、インスタンス番号 `0` の Gone が 1 つだけ届き、中のものすべてを表します。
- **エンジンだけが知っていること。** エフェクトを置いたオブジェクトが隠れていること、ゲームが一時停止したので advance していないことは、`libera_spawnable_host_set_owner_state` で伝えます。
- **ID からエフェクトへ。** `libera_state_signals_find` はホストを返します。Play が終わった後は 0 です。

### Signal と一緒に届く出力プロパティ {#signal-properties}

[出力Signal と一緒に届いた出力プロパティ](game-io.md#signal-properties)は、イベントから名前で読みます。

```c
double values[16];
uint32_t width;
libera_spawnable_host_game_io_event_property(host, &event, "Strength", values, &width);
libera_global_io_signal_property(globals, &signal, "Strength", values, &width); /* グローバルの出力Signal */
```

- `libera_spawnable_host_get_game_property` が返すのは、その advance の最後のステップの値です。イベントから読むと、Signal が送られたステップの、送ったインスタンスの値になります。
- 値が残るのは、イベントを受け取ってから最初の advance までです。グローバルの Signal では、そのエフェクトのワールドの最初の advance までです。先にイベントを全部受け取り、あとから読んでもかまいません。停止したあとでも読めます。期限を過ぎると結果は `LIBERA_NOT_READY` です。
- `LIBERA_NODE_NOT_FOUND` は、その名前の出力プロパティがないときの結果です。`LIBERA_QUEUE_REJECTED` は、受け取っていないプロパティ付きの Signal が多すぎたときの結果です（[上限](limits-and-costs.md)）。イベントは毎フレーム全部受け取ってください。
- `libera_spawnable_host_copy_output_signal_names` は、ホストの出力Signal の名前を 1 行に 1 つずつ返します。Spawnable Group の中のものも入ります。ゲームが Signal を名前で選ぶときに、間違った名前を断るために使えます。
- `libera_spawnable_host_copy_no_graphics_warning` は、グラフィックスのないサーバーのためのものです。エフェクトの CPU の部分が GPU から戻る値を読むときに、ログに出す警告の文を返します。読まないときは何も返しません。
- 出力プロパティか出力Signal のどちらかがないエフェクトは、何もコピーしません。それ以外は、Signal を送ったステップと送り主ごとに、出力プロパティを 1 回コピーします。

### パッケージが必要とするもの {#dependencies}

パッケージは、自分が頼っているものを一覧で持っています。`libera_package_read_info` が `dependencyCount` を埋め（ほとんどのパッケージは 0）、`libera_package_read_dependency(bytes, size, index, &entry)` が 1 件を読みます（`LiberaPackageDependency`。C ABI のほかの構造体と同じく、先に `structSize` を入れます）。

| `kind` | 意味 | `id` | `name` |
|---|---|---|---|
| `LIBERA_PACKAGE_DEPENDENCY_EMBEDDED_EFFECT` | このエフェクトの中で再生するエフェクト。中身はすでにパッケージに入っていて、どのエフェクトだったかを示します。 | その asset id | その名前 |
| `LIBERA_PACKAGE_DEPENDENCY_RESOURCE` | パッケージが使うエンジンのアセットやリソース。 | リソースの id | その名前 |
| `LIBERA_PACKAGE_DEPENDENCY_READ` | エフェクトが読むタグ（`category` は particles・fields・fluids・game）。弱い依存で、出すものがなければ空のままです。 | 0 | タグ |
| `LIBERA_PACKAGE_DEPENDENCY_PUBLISH` | エフェクトが出すタグ。 | 0 | タグ |

`strength` は `LIBERA_DEPENDENCY_HARD`（再生に必要）、`SOFT`（なくても再生できる）、`COPY`（作るときにコピー済み）のどれかです。互いに読み合うエフェクトは相手の 1 フレーム前の値を読むので、ホストを進める順番で結果は変わりません。表が壊れていると、パッケージ全体が不正になります（`LIBERA_INVALID_BINARY`）。

## ステップ 4：CPU パーティクルを描く

Core は描画コールを渡しません。渡すのは **データと規則** です。

- スコープごとの **レンダー設定**（レンダラーごとの種類、ブレンド、マテリアルの識別子、テクスチャ、Render Graph、スプライトアニメーション、モデル、リボンの設定）は、パッケージからバイナリの `LFDR` ブロック1つとして取れます（C ABI では `copy_root_payload` / `copy_template_payload`、C++ では `renderConfiguration`）。自分では読まず、**`describeRender`**（`LbDrawDescription.h`）か **`libera_render_describe`**（`Renderer.h`）に渡してください。レンダラーごとの記述が、共通の規則を適用した状態で返ります。Target とその Sort Group の Global Order、順番、検査済みのバウンズ、ブレンド、メタボールの設定、Render Graph（読み込み済み。レンダラーの種類が必要とする出力の位置つき）、マテリアルのスロット・テクスチャ・入力、Model レンダラーでは Material ピンを合成したあとのモデル。壊れた値や範囲外の値は、場所を示すメッセージつきのエラーになり、黙って既定値に戻ることはありません。使っているレンダラーの Feature Level も渡してください。`setRenderer` のあとの `featureLevel()`（`libera_spawnable_host_feature_level`）か、ホストを作る前なら `featureLevelOf(package, id)` です。その段階でオフの描画とリソースは、記述に入りません。0 を渡すとすべて入ります。エフェクトの再生中にレンダラーが変わるエンジンは 0 で読み、`libera_render_description_level_off_at` で調べます。
- **粒**：`cpuParticleRead` / `libera_spawnable_host_scoped_cpu_particle_read` で、生きている粒（位置、色、サイズ、回転、カスタムデータ）をページ単位で読みます。
- **2つの ID**：描画の `nodeId` はレンダラーのカードの ID で、描画ごとに違います。`systemNodeId` は、その粒を持つ CPU Particle か Direct Draw の ID です。粒の数や中身を読む呼び出しには `systemNodeId` を渡します。1つのシステムにレンダラーがいくつもあると、同じ `systemNodeId` になります。粒は1回だけ読み、Render Graph はレンダラーごとに評価します。
- **Render Graph**：レンダラーごとに評価器を作り（`LbRenderGraph.h`、`libera_render_graph_*`）、ビューとコンテキストを設定して、粒ごとに評価します。マテリアルが読むインスタンスごとの値（向き、サイズ、色、最大 32 のカスタムチャンネル）ができます。
- **複数のカメラ**（画面分割、鏡など）：シミュレーションは 1 回だけ進め、描画ごとの `viewDependent` を見ます（`LiberaDrawInfo`、`LiberaGpuRendererInfo`、`LiberaGpuTopologyInfo`。値は `LIBERA_VIEW_DEPENDENT_*`）。0 なら、その描画はカメラで変わりません。1 回だけ評価して共有します。0 でなければ、描くカメラごとに評価します。そのカメラで `libera_render_graph_set_view` を呼んでから評価し、`libera_particle_sort` にも同じカメラを渡します。リボンは、2 つ目からのカメラの帯を `libera_ribbon_adapter_build_view` で作ります。デカールはふつうエンジンの 1 つのオブジェクトなので、1 つのカメラで評価します。呼び出しの例は `liberafx_minimal_adapter --two-cameras <package.lfxp>` にあります。

あとはレンダラーの種類ごとに描きます。

| レンダラー | 作るもの | 注意 |
| --- | --- | --- |
| スプライト | 単位四角形 1 枚をインスタンス描画 | チャンネル 0〜3 が色、続いてフリップブックのデータ（`cur/next/blend`）。テクスチャはレンダラーではなく、必ずマテリアルから渡します。 |
| モデル | エンジンのメッシュのインスタンス | Render Graph の色とカスタム値を、インスタンスごとのカスタムデータとして送ります（3 つのアダプターは、それぞれのエンジンのインスタンス別カスタムデータの枠を使っています）。 |
| リボン | 三角形ストリップ | `libera_ribbon_generate` が点から作ります。`ribbon_adapter::HistoryScope` がインスタンスごとに点の履歴を持ちます。[独自ホストでのリボン形状](engine-integration.md#ribbon-geometry-in-a-custom-host) を参照。 |
| メタボール | 表面のメッシュ | `libera_metaball_build`。前のメッシュから何か変わったかは `libera_metaball_memory_must_build` で分かります。止まっている玉は、作り直さずにすみます。 続けて `libera_metaball_memory_build` と `libera_metaball_memory_read` を呼ぶと、同じ面を、頂点を共有したインデックス付きの形で受け取れます。大きな面は `libera_metaball_memory_set_threads` で渡したスレッドで作ります。2 つ目のレンダラーが 1 つ目のメッシュをそのまま描けるかは `libera_metaball_memory_same` で分かります。 |
| Fluid、ポストプロセス、レンダーターゲット | テクスチャと全画面パス | 任意です。最初はなしで始めてください。 |

**順番とカリング**：Core の描画順のキーとビューごとの規則（`LbRenderViews.h`、`LbDrawVisibility.h`、[Draw Order](draw-order.md)）を使います。見えない描画は、すべて描かずに表示判定の API で省けます。

**各インスタンスの位置**：エフェクトのルートは持ち主の位置で並べ替え・LOD の距離・バウンズの中心を決めます。Spawnable のインスタンスは、それぞれグループのインスタンスの行列（Instance Matrix、[Group](groups.md)）の位置を使います。毎フレーム `SpawnableHost::instancePosition` / `libera_spawnable_host_instance_position(host, container, instanceId, out[3])`（ホスト座標、O を加えた値）で受け取るか、エフェクト空間の行列全体を `instanceMatrix` / `libera_spawnable_host_instance_matrix(host, container, instanceId, out[16])` で受け取ります。つないでいないピンは単位行列、つまりエフェクトのワールド原点を返します。

## ステップ 5：シェーダーとマテリアル

ランタイムのシェーダーはすべて移植可能なモジュールです（`Core/Shared/Shaders/<Module>/<Module>.shader.json` と `.lsl`）。コンバーターの `shaders` コマンドが、**バックエンド**（`LiberaFx.Shaders.Backends`）を通して各エンジンの言語に変換します：Unreal の USF、Unity の HLSL/compute、Godot の GLSL。自分のエンジンでは、次のどちらかです。

- 合う出力をそのまま使う（HLSL と GLSL の出力は、バインディングのマニフェスト `LiberaShaders.manifest.json` 付きのふつうのシェーダーコードです。Godot の GLSL は、カーネルごとの定数を宣言する C++ のヘッダーと、本文を持つ隣の `.cpp` の組で、`.cpp` はマニフェストの `sources` に載ります）。
- バックエンドを書く：`IShaderBackend`（`LiberaFx.Shaders.Abstractions`）を実装し、`mycompany.myengine` のような id を付けて、`LiberaFxConverter shaders --plugins <dir>` で読み込みます。[Libera 中間シェーダー言語 (.lsl)](shader-language.md) と `docs/design/shader-sdk.md` を参照してください。

マテリアルは、生成されたヘルパーをインクルードします。Unity と Godot のスプライトマテリアルと同じやり方です（[エンジンのマテリアル](engine-integration.md#engine-materials)）。

## ステップ 6：GPU パーティクル（任意）

GPU パーティクルは、エフェクトごとにシェーダーをコンパイルしません。GPU のプログラムはすべて、プログラムパケットを読む **インタープリターシェーダー 1 本**（`GpuParticle` モジュール）で動きます。アダプターが持つものは次のとおりです。

- 読み書きのバッファ：粒、レジスタ、トレース。1 粒は 32〜512 バイトで、カスタム属性もその中にあります。`LiberaGpuProgramInfo.particleLayout` が、16 バイトの行のうちどれがあるかを示し、`libera_gpu_particle_storage_bytes` がバッファの大きさを返します。`ParticleLayout` という定数を持つカーネルには、同じ値を渡してください。イベントの控えは、いつも 64 バイトです。
- 読み取り専用のバッファ：命令パケット、World Field のデータブロック（`worldFieldGpuData`。Point Set もここに入ります）、Field のマッピング、Scene Depth を読むプログラムの深度の画像。
- 64 スレッド単位のディスパッチ：Spawn（ステージ 0）、Update（ステージ 1）、Render Graph とインスタンスのカーネル、描画の順。
- GPU パーティクルが書く Field のための、必要に応じた読み戻し。

GPU のブロックは自分で読まないでください。`readGpuPayload` / `libera_gpu_payload_read` が、プログラムごとのカーネルのパケット、リソース（Scene Depth のスロット）、レンダラー（Render Graph のパケット、Target、バウンズつき）、Topology の描画、流体を、検査済みの状態で返します。Flow Map の Field は、動かない Fluid 2D（モデル 4）として、テクスチャのパスつきで届きます。読む相手ごとに 1 回だけ、そのグリッドを埋めてください。粒は、流体も Flow Map も、ほかの Field と同じように World Field のデータブロックから読みます。ここにも同じ Feature Level を渡してください。その段階でオフのレンダラーは、どのティアでも描画しないスプライトとして残ります。パーティクルは生き続けるからです。パッケージは GPU の演算を完全な名前（`libera.nodes.gpu/Add`）で持ちます。Core は読み込むときに一度だけ、その名前をインタープリターシェーダーの番号に直します。別の命令表で作ったパッケージは拒否し、メッセージにノードパックの名前を出します。シェーダーと Core は同じリリースからビルドしてください。段階（Admit、Advance、Submit、Retire）、リソースの寿命、基準となるテストは `docs/gpu-backends.md` にあります。いちばん短い完全な例は Godot のアダプター（`PackageGpuRenderer::advance`）です。まず CPU パーティクルを出してください。CPU パーティクルだけのエフェクトなら、ここは要りません。

Procedural Material は[流体を読めます](fluid.md#bend-a-picture)。`LiberaProceduralResource.textureOutputs` が、テクスチャのスロットごとに中身を示します。0 は Procedural Texture、`LIBERA_GPU_OUTPUT_DYE` と `LIBERA_GPU_OUTPUT_FIELD` は、`textureProducers` が指す Fluid 2D の今の絵です。流体が作ったテクスチャを、そのフレームのステップの後に、そのまま渡してください。FIELD には符号があるので、浮動小数の形式が必要です。向きはプログラムが自分で合わせます。流体がオフのときや、まだテクスチャがないときは、黒くて透明なテクスチャを渡します。これが「動かない空気」です。DYE を読むマテリアルの描画は、そのとき省いてかまいません。FIELD だけを読む描画は残してください。

Fluid 3D は[シーンの光を受けられます](fluid.md#light)。メインの平行光を探し、流体の箱の行列といっしょに `updateFluid3DLight` / `libera_fluid3d_light` へ渡します。光を受ける流体ごとに、1 フレームに 1 回です。Core は、シェーダーの定数すべて、光の格子の大きさ、`version` を返します。この結果は流体ごとに持っておいてください。`version` が、格子を作ったときの番号と違うとき、または流体が 1 ステップ進んだときに、`Light` のパスをもう一度実行します。光を受けない流体には、どれも要りません。

### CPU パーティクルの Topology を compute で作る（任意） {#topology-backend}

`LiberaSpawnableHostOptions::topologyBackend = LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY`（C++ では `SpawnableHostOptions::topologyBackend`）で作ったホストは、リボンのアダプターごとに実行役を渡すと、CPU パーティクルの Topology を GPU パーティクルと同じ compute カーネル（`GpuTopology` モジュール）で作ります。渡し方は `libera_ribbon_adapter_set_topology_compute` に `LiberaTopologyComputeExecutor`（`Renderer.h`）を渡します。Core はアダプターの更新の中でそれを呼び、`LiberaTopologyComputeFrame` を渡します。中身は、アップロードする粒、バッファの大きさ、128 バイトの定数ブロック、ディスパッチの並び（カーネル、ルールのワード、回数。それぞれ `ceil(capacity / 64)` グループ）です。粒のバッファは `Particles` と `Drawn` の両方にバインドします。`keepState` が 1 なら History と Meta を前回から残し、先に Counters を 0 にしてから並びを実行し、戻る前に Counters と使われた Points を `LiberaTopologyComputeReadback` に入れて返します。Core はそこから、CPU と同じ帯を作ります。実行役がないときや失敗したときは CPU で作ります。どちらで作ったかと理由は `libera_ribbon_adapter_topology_status`（`libera_topology_fallback_name`）でわかります。

## ステップ 7：エンジンのデータ

エフェクトは、エンジンだけが知っているものを読めます。どれも、Core が求めたときにホストに対して呼びます。

- **エンジンのメッシュ**（Point Set）：`pointSetMeshIdentities` がエフェクトに必要なものを列挙します。`setPointSetMesh`（頂点は 18 float：位置、法線、接線、UV0、UV1、色。インデックスは 32 ビット）で答え、必要なら `setPointSetMeshSections`（セクションごとの最初の三角形とマテリアルスロット名）、`setPointSetMeshSkin`（頂点ごとに 4 つのボーンと重み、ボーン名）、`setPointSetMeshMorphs` を続けます。スキン付きのメッシュには、毎フレーム `setPointSetMeshPose` と `setPointSetMeshMorphWeights` を送ります。
- **スプラインとゲームの点**：スロットごとに `setPointSetCurve`、`setPointSetPoints`。
- **Field**：GPU や Fluid の Field ソース、シーンの深度。
  - ソースは `setGpuFieldSource`・`setFluidFieldSource`・`setParticleFieldSource` で登録します。そのあと `setFieldSourceScope` / `libera_spawnable_host_set_field_source_scope` を**1 回だけ**呼び、粒や流体を再生しているコンテナとインスタンスを渡します。[Effect ノード](groups.md#effect-nodes)で置いたエフェクトは自分の Field を持つので、Core はこの呼び出しで、ソースがどのエフェクトのものかを知ります。呼ばなくてもエラーにはなりません。ソースは外側のエフェクトのものとして数えられ、置いたエフェクトの **自分を除く**（Exclude this effect）で除かれず、Particle Field は空のままになります。そうなりうるときは、Core が stderr に 1 行出します。
  - **流体**は、最後の進行でだれが読んだか（CPU、GPU、だれも読まない）を `fluidFieldSourceReaders` / `libera_spawnable_host_fluid_field_source_readers` で聞けます。読み手がいる間だけグリッドに縮め、CPU が読むときだけ読み戻してください。読み戻しの順番は Core が管理します（`gpu::FluidReadback`（`LbFluidReadback.h`）/ `libera_fluid_readback_*`）。流体を進めたあとにスロットをもらい、グリッドを写し、データが届いたら知らせます。Core は最新のグリッドを行列と一緒に 1 回だけ返し、最初からやり直した流体の古い読み戻しは捨てます。
  - **流体を GPU で読むとき**は、グリッドを GPU に置いたままにします。ソースを登録したあとに一度、`setFluidGrid` / `libera_spawnable_host_set_fluid_grid` を呼ぶと、グリッドの番号が決まります。読み手のワード列には、必要なグリッドの番号が入ります（`world_field_pack::fluidGrid` / `libera_world_field_fluid_grids`）。ワード列のバッファーは `blockWords` の大きさにしてください。このグリッドは CPU 用より細かく、大きさは `libera_fluid2d_field_grid` / `libera_fluid3d_field_grid` が返し、`FIELD_GRID_GPU` パスが作ります。両方が読むときは、先に CPU 用を作って読み戻しを記録し、その上に GPU 用を作ります。そのフレームの流体を進めたあと、写すグリッドの行列で `placeFluidGrid` / `libera_world_field_place_fluid_grid` を呼び、ワード列を送り、グリッドをバッファーの決まった場所へ写します。`otherEffect` が立っているとき、または読み手が流体のときは、1 フレーム前のグリッドを写します（エフェクトには順番がないためです）。C++ では `gpu::FluidGridShare`（`LbFluidGridShare.h`）がこの表を持ちます。これを省くと、GPU パーティクルから見た流体は止まったままです。
  - **Particle Field** では、同じスコープで `fieldOrigin` / `libera_spawnable_host_field_origin` を呼び、返った位置をシステムの Draw Matrix の移動成分から引いてから、集めるパスの行（`liberafx::particle_field::gridFromSimulation`）を作ります。置いたエフェクトの中でなければ 0, 0, 0 です。
  - インスタンスがなくなったら、ソースを消します（タグなし、またはセルを null にする）。スコープも一緒に消えます。そのインスタンスの読み戻しが残っていたら捨ててください。別のインスタンスが使う id で渡してはいけません。
- **描画用のマテリアル、テクスチャ、メッシュ**：レンダー設定の識別子から解決します。

それぞれの Unreal・Unity・Godot のコードは、各アダプターの `*PointSets*` という名前のファイルにあります。インポート時に何を焼き込み、毎フレーム何を送るかの参考になります。

## ステップ 8：ライブプレビュー {#live-preview}

エディターは、ローカルの認証付き WebSocket 接続で、動いているエンジンにエフェクトをプレビューします（TLS フィンガープリント付きの招待。Windows では名前付きパイプでエディターを見つけます）。エンジンは接続し、エンジンの `id` と機能を名乗る hello を送ると、コンパイル済みのパッケージとシーンのコマンド（アセット一覧、サムネイル、パラメーターの差分）を受け取ります。
これはすべてライブラリ `liberafx_live_preview` が行います（`liberafx/LivePreview.h`）。エンジンはコールバックの表を渡し、`libera_live_preview_tick` を毎フレーム 1 回呼びます。待たされることはありません。

1. **ソケットはエンジンのものです。** TLS 付きのソケットをすでに持っているからです。ライブラリには `open`、`send`、`close` を渡し、エンジンからは `libera_live_preview_socket_opened`、`_socket_received`、`_socket_closed` を呼びます（どのスレッドからでも可）。TLS 1.2 以上を使い、リダイレクトには従わないでください。
2. **TLS のハンドシェイク中に、エディターの証明書を `libera_live_preview_check_certificate` に渡します。** 招待されたエディターのときだけアクセストークンが返るので、ヘッダー `X-LiberaFx-Preview-Token` に入れます。それ以外ならハンドシェイクを終わらせてください。ソケットから証明書を見られないエンジンは `LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE` を指定します。`open` が確認済みの証明書をテキストで受け取るので、それだけを信頼してください。
3. `libera_live_preview_discover` はこの PC のエディターを見つけます（Windows）。`libera_live_preview_connect_invitation` はユーザーが貼り付けた招待を受け取ります。
4. `acceptPackage`、`setPlayback`、`applyParameters` でエフェクトを再生します。フレームの順番はライブラリが確認済みで、足りないときは新しいパッケージを自分で求めます。値、統計、返事は `readValues`、`readStatistics`、`libera_live_preview_send` で戻します。

切れた接続は 1、2、4、8、16 秒後に 5 回まで試します。相手は同じエディターだけで、確認は毎回すべてやり直します。`libera_live_preview_disconnect` のあとは試しません。エディターがソケットを閉じずに固まっている間は、切れた接続とは見なしません。プレビューは待ち、エディターが動き出すと続きます。

このステップの残りは、コールバックが受け取る内容と、ライブラリを使わないクライアントがすることの説明です。読むなら、いちばん小さいクライアントは Godot のスクリプト `liberafx_live_preview.gd` です。

パッケージのフレームは 1 本の連番です。Playback フレームは直前のフレームの上に積みます。それ以外は Core の連番カーソル（`libera_preview_*`）が再同期として返すので、クライアントは `{"type":"resync"}` を 1 回送り、新しい Program を待ちます。コントロールフレーム（Editor Send、`preview_motion`、`preview_quality`、`preview_reset`）は連番 0 で、この連番の外にあります。最後のフレームとして記録しないでください。`preview_quality`（`tier` は 0 Low … 4 Cinematic、-1 はエンジン自身の設定）は、それを使う Program より前に届きます。保持しておき、その Program を始めるときにプレビュー中のエフェクトに当て、接続が切れたら捨ててください。`preview_motion` はプレビューするオーナーを置きます（[プレビューの動き](editor-reference.md#preview-motion)）。`matrices` はインスタンスごとに 16 個の数を並べた 1 本の配列で、インスタンスは 1〜64 個です。それぞれ行優先・列ベクトルのオーナー行列で、エフェクト空間のメートル単位です（最後の行は 0 0 0 1、どの数も ±1000 以内）。Core の座標変換（Transform 種別）でそれぞれ変換し、オーナー自身の座標系で当ててください。インスタンス 0 はプレビュー中のエフェクトです。それ以降のインスタンスは、同じパッケージを同じ時刻で再生する別のインスタンスです。ゲームのインスタンスと同じように進めてください。プレビューの 1 ステップごとに、同じエフェクトワールドの `libera_effect_world_advance` 1 回ですべてを進めると、ワールドの Field へいっしょに書き込み、いっしょに読みます（ホストを 1 つずつ進めると、それぞれ自分の Field しか見えません）。数が変わったら、すべてのインスタンスをパッケージの最初からやり直し、そろって追いつかせてください。`preview_reset` でコピーは消えます。コントロールフレームの JSON は 32 KiB までです。

ライブプレビューは任意です。書き出した `.lfxp` を再生するだけのアダプターでも完成です。4 つ目のエンジンで自分で書く部分は [アダプターに残る部分](#known-gaps) にあります。

## ステップ 9：Live Game {#live-game}

ライブプレビューは、編集中のエフェクトをエンジンのエディター上で見せます。**Live Game** は、代わりに動いているゲームの開発ビルドへ送ります。実際のライティング、ポストプロセス、背景と合わせて調整できます。体験（いじる、送る、見る）は同じで、違うのは送り先だけです。

プロトコルはすべて Core が持ちます。セッション（スロット、世代、上限付きのリクエストキュー、完了通知、バイト数の上限、どの差し替えを許すか）と、隔離したローカルの spool の受け口（専用フォルダーの `endpoint.json`、`request.json`、`response.json`。ネットワークのポートは開きません）です。エンジンは再生を作って数えるだけです。

- C++：`host::LiveGameEngine`（パッケージのバイト列から再生を隠した状態で `create`、`commit` で表示）と `host::LiveGamePlayback`（`naturalEnd`、`finished`、`renderCount`、`clearDebugDraw`）を実装し、`LiveGameEndpoint::open(root, "<engine>", session, processId)` を一度、`pump(engine)` を毎フレーム呼びます（`liberafx/engine/Live/LbLiveGame.h`）。
- C ABI：コールバック表 `LiberaLiveGameEngine` を埋め、`libera_live_game_create`、`libera_live_game_endpoint_open`、`libera_live_game_endpoint_pump` を使います（`liberafx/Live.h`）。Core がコールバックを呼ぶのは `process`、`pump`、シャットダウンの中だけで、所有スレッドから、ロックを持たずに呼びます。

開発ビルドで、明示的にオプトインしたときだけ、既存の専用の絶対パスのフォルダーで動かしてください。信頼の境界と規則は `docs/design/live-game-sessions.md` にあります。エンジン側でいちばん短いのは Godot のノード `LiberaLiveGameEndpoint`（`src/Live/LiberaFxGodotLiveGame.cpp`）です。

### アセットの上書き（遊びながら調整） {#asset-overrides}

同じつながりで、2 つ目の操作もできます。**転送** は開いているアセット全体を送ります。ゲームはそれを、そのアセットの上書きとして、プロセスが終わるまで（またはエディターが取り消すまで）持ちます。そのあとにゲームがそのアセットから作るエフェクトは、転送されたパッケージを再生します。再生中のエフェクトには触れず、ゲームのコードも変えません。書き出したパッケージにはどれもアセットの識別子（最初の保存で付きます）が入っているので、Core はエンジンがすでに読み込んでいるバイト列から上書きを見つけます。上書きの登録簿は Core が持ちます（プロセス全体で 1 つ、スレッドセーフ、最大 64 件、1 件 16 MiB、合計 256 MiB）。転送はどれも `.lfxp` と同じように検査します。さらに、対象エンジンが合っていること、パッケージが参照するエンジンのアセットがゲームのプロジェクトにすべてあることも確かめます。受け口は `asset-override`、`asset-revoke`、`asset-revoke-all` に答えます。エンジン側のつなぎ（開発ビルドだけ）：

1. **アセットからホストを作る前に**、上書きを問い合わせ、あればそのバイト列を再生します。C++：`host::processAssetOverrides().find(bytes, count)` が上書きのパッケージを返します（読むあいだは `shared_ptr` を持っておきます）。C ABI：`libera_asset_override_copy_for_package(bytes, count, destination, capacity, &size)`（`LIBERA_NODE_NOT_FOUND` なら自分のバイト列を再生。`liberafx/Package.h`）。アセットのためにプリウォームやプールをしている箇所でも同じようにして、温めたパッケージが次のエフェクトの再生するものと同じになるようにします。
2. **足りないアセットの確認に答えます**：`LiveGameEngine::hasAsset(kind, identity)` を実装します（C ABI では `LiberaLiveGameEngine` の末尾の `hasAsset` コールバック。これがない表はすべて受け入れます）。識別子はレンダラーと同じ方法で解決します。false を返すと、そのアセットの名前を添えて転送を断ります。アセットそのものは転送しません。
3. **上書きが有効なことを見せます**：`processAssetOverrides().size()`（C ABI では `libera_asset_override_count`）が 0 でないあいだ、開発ビルドでは画面に印を出します。`revision()` は転送や取り消しのたびに変わります。

出荷ビルドでは 3 つとも行いません。最小アダプターの `--asset-override` モード（期待するログは `AssetOverride.log`）が、転送の前、転送のあと、取り消しのあとの 3 つのホストを見せます。

Godot の拡張機能が、完全な例です（`src/Live/LiberaFxGodotAssetOverride.cpp`）。`OS.is_debug_build()` が true のとき（エディターとデバッグ用のエクスポートテンプレート）だけ動きます。`LiberaFxEffect.play`、`prewarm`、`LiberaFxFluidPool.prewarm` は上書きのバイト列を再生します。`LiberaLiveGameEndpoint` はアセットの確認に、自分の `resource_bindings`、シーン内のいずれかの `LiberaFxEffect` のバインド、種類の合う `res://` リソースの順で答えます。シーンのルートに置くノードが印を出し、変わるたびにログに出力します。スモークテスト `Tests/live_game_asset_override_smoke.gd` が、本物の受け口を通してこれらをすべて確かめます。

Unity のアダプターは、同じことを C ABI だけで行います（`Runtime/Live/LiberaFxAssetOverride.cs`）。エディターと Development Build で動きます。`LiberaFxEffect.Play`、`Prewarm`、`LiberaFxFluidPool.Prewarm` は上書きのバイト列を再生します。セッションのエンジン表の末尾に足した `hasAsset` コールバックは、レンダラーと同じ方法で識別子を解決します。受け口のバインディング、読み込み済みのエフェクトアセットすべての解決済みバインディングとリソース上書き、読み込み済みのバインディングアセットすべて、そして（エディターでは）インポーターと同じ読み方の識別子、の順です。転送されたパッケージが、そのエフェクト自身のインポートで解決されなかったアセットを使っている場合は、Play がそのアセットをバインディングに足します。印は画面のラベルと、変わるたびのログ 1 行で、シーンを読み込み直しても残ります。`LiberaFxAssetOverrideVerification` が、本物の受け口を通してこれを確かめます。

## スレッド {#threads}

LIBERA FX はシミュレーション用のスレッドを自分では作りません。エンジンが次のどちらかの形で渡します（`Playback.h`）。

- **parallel-for 関数を 1 つ渡す。** `LiberaEffectWorldOptions.lanes`（同時に動いてよいスレッド数。呼び出し元も含む）と `parallelFor(user, count, task, context)` を渡します。この関数は、0 から `count - 1` までのすべての `i` について `task(context, i)` を 1 回ずつ、どのスレッドで実行してもかまいません。すべて終わってから戻ります。Unreal の `ParallelFor` や Godot の WorkerThreadPool のグループタスクがこの形です。
- **タスクで advance する（#256）。** advance をゲームの処理と並べて動かすには、タスクで `libera_effect_world_claim_owner_thread(world)` を呼び、そのタスクで `libera_effect_world_advance` を呼びます。ホストはゲームスレッドのもののままです。タスクを待ってから、そのフレームのワールドやホストに触る前に、ゲームスレッドでもう一度 `libera_effect_world_claim_owner_thread(world)` を呼び、そこでエフェクトを完了させます（イベント、描画データ）。その間、ゲームスレッドからそのワールドを呼ぶと `LIBERA_BUSY` が返ります。ワーカーで動かせないホスト（`libera_spawnable_host_worker_safe`）はコールバックをオーナーのスレッドで動かすので、それを含むフレームはゲームスレッドで進めてください。C++ では `EffectWorld::claimOwnerThread()` です。
- **エンジンのスレッドを渡す。** `libera_worker_threads_create(workers, &threads)` を呼び、`workers` 本のスレッドを起動します。各スレッドは `libera_worker_threads_main(threads, index)` を呼びます。この呼び出しはブロックし、LIBERA FX の処理を実行します。ハンドルは `LiberaEffectWorldOptions.workerThreads`、`libera_effect_world_create(maximum, threads, &world)`、`LiberaSpawnableHostOptions.workerThreads` のどれかで渡します。終了するときは `libera_worker_threads_stop` を呼び、スレッドを join してから `libera_worker_threads_release` を呼びます。Unity のアダプターはマネージドスレッドでこれを行います。

- **準備済みホストのプール（#259）。** プールも同じスレッドでホストを準備します。`LiberaThreads`（`structSize`、`lanes` + `parallelFor` + `parallelForUser`、または `workerThreads`）を `libera_prepared_cache_set_threads(cache, &threads)` か `libera_spawnable_host_pool_create_ex` に渡します。省略できる `runInBackground(user, task, context)` は、`task(context, 0)` をあとで別のスレッドでちょうど 1 回実行し、1 を返します（実行しないときは 0 を返し、そのタスクは実行されません）。プールはここで大きくなり、trim で外したホストもここで解放するので、どちらもフレームを止めません。ライブラリのロックを持ったまま呼ばれることがあるので、仕事を渡すだけにしてください。エンジンのスレッド（`workerThreads`）を渡すときは、空いているワーカーがこの仕事を実行するので、`runInBackground` は渡しません。渡さなければ、プールは空きのホストがない acquire の中で大きくなり、trim の呼び出しの中で解放します。どちらもあなたのスレッドです。

どちらも渡さなければ、すべて呼び出したスレッドで動きます。結果はスレッド数や実行順に関係なくビット単位で同じです。エフェクトワールドは、小さいエフェクトを 1 つずつタスクにして、重い順に実行します。まだ計測していないエフェクトは、コンパイラーがパッケージに書いたコストの重みで並べ、計測した後はその実測時間で並べます。`structSize` がそこまで含めば、`LiberaEffectStatistics` で両方（`scheduleWeight`、`scheduleCostNs`）を読めます。大きなエフェクトは単独で動き、そのパーティクルシステムがスレッドをレーンとして使います。この 2 つが入れ子になることはありません。

## アダプターを確かめる

- 自分のコンパイラーとプラットフォームでの **ネイティブテスト**（`ctest`）。
- **最小アダプターのログ**：`LIBERAFX_RUNTIME_FIXTURE_ROOT` を設定すると、`ctest` が最小アダプターでフィクスチャを再生し、ログを `Core/examples/MinimalAdapter/expected/*.log` と比べます（スコープごとの描画、Procedural のリソース、GPU のプログラム・レンダラー・リソース・流体、そしてフレームごとのイベント、スコープ、パーティクルの数）。あなたのアダプターから同じ値をログに書けば、これと比べられます。意図した変更のあとは、`CompareLog.cmake -DUPDATE=1` で期待するログを書き直します。
- **フィクスチャ**：テストプログラムが機能ごとにパッケージを書き出します（`--spawnable-adapter-fixtures`、`--cpu-particle-fixture`、`--draw-order-fixtures`、`--bounds-fixtures`、`--point-set-fixtures`、`--render-target-fixtures` など。`Tests/Program.cs`）。3 つのアダプターは同じフィクスチャを再生し、同じ期待値と比べています。あなたのアダプターも同じことができます。
- **GPU の基準テスト**（`Converter/Gpu.Tests`）が、インタープリターの出すべき結果を決めています。
- `Tools/test-features.json` は、機能ごとに各エンジンのどのテストが確かめているかを対応づけています。チェックリストとして使ってください。

立ち上げの順番の目安：Core のテスト → CPU スプライトのフィクスチャを再生 → 持ち主の行列と座標 → Game I/O とイベント → ソートとバウンズ → モデルとリボン → エンジンのメッシュ → 自分のバックエンドでシェーダー → GPU パーティクル → ライブプレビュー。

## アダプターに残る部分 {#known-gaps}

組み込みのアダプターどうしで、エンジンに依存しない規則を重複して持っている部分はもうありません。レンダー設定、Procedural のリソース、GPU プログラムは Core が記述して検査します（`describeRender`、`readGpuPayload` / `readGpuProgram`。C ABI では `libera_render_describe`、`libera_gpu_payload_read`）。フレームの流れ、ライブプレビュー、Live Game、リボン、流体、Render View の規則、スプライトのタイムライン、デバッグのフックも Core の呼び出しです。Unity はこれをすべて C ABI だけで使っているので、4 つ目のエンジンでも同じことができます。

アダプターに残るのは、エンジン側の仕事だけです。

- **識別子をエンジンのアセットに解決する。** テクスチャ、マテリアル、メッシュは識別子の文字列で届きます。アセットを探したり作ったりするのはエンジン側です。
- **描画順とバウンズを、エンジンの並べ替えとカリングに渡す。** その元になる規則（並べるためのずらし、バウンズの箱）、カメラのビュー、持ち主の不連続、`QueueRejected` の再試行、発生の時間窓は Core にあります（`FrameInputs`、`LbDrawPlacement.h`）。アダプターは結果を渡すだけです。
- **GPU のリソースとディスパッチ。** バッファーやテクスチャを作り、Core が計画したディスパッチを発行します（流体のグリッドプールの確保・破棄のコールバックも含みます）。

Core を開発する人へ：Unreal のビルドは、ファイルごとのラッパーで Core をコンパイルします。Core に `.cpp` を足したらラッパーも足してください（CMake のビルドだけでは足りないことに気づけません）。`-DLIBERAFX_CXX_STANDARD=20` でビルドすると、C++20 でだけ壊れる箇所を Unreal のビルドより先に見つけられます。

