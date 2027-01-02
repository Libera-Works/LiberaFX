# シェーダー SDK（Libera Shader SDK）

シェーダーを書く言語の名前は **Vela**（ヴェラ、2026-12-30 ユーザー決定）。拡張子は `.lsl` のまま。

状態: 設計（2026-12-06）。順番は「シェーダー SDK の土台 → W3（world-layers.md）→ Field 以外のシェーダーの移行」とユーザーが決めた。

## 1. 目的

今は同じシェーダーを UE / Unity / Godot 用に手で 3 回書いている（約 11,500 行）。作り方も場所ごとにばらばら。

| 今のやり方 | 例 |
|---|---|
| 手書きで 3 エンジン分 | GPU リボン、トポロジー、ビルボード、レシート、インタープリター |
| C# の文字列で HLSL と GLSL の両方を組み立てる | `Fluid2DShaders`（`#define float4 vec4` などで共通部分を共有） |
| PowerShell の正規表現で HLSL を GLSL / gdshader に書き換える | `Core/tools/Generate-ProceduralShaders.ps1` |
| `ShaderEmitter` の中で出力形式を決め打ちする | `ShaderFormat { HlslInclude, Usf, UnityCompute }` |
| 同じファイルをコピーする | `LiberaGpuSupport.hlsl`（3 か所） |

これを 1 つの SDK にまとめる。

- シェーダーは「ポータブルなソース」で 1 回だけ書く。
- エンジンごとの違い（宣言、バインド、入口、命名、言語の差）は **バックエンド** が受け持つ。
- UE / Unity / Godot のバックエンドも、外部のバックエンドと同じ SDK の契約で作り、LiberaFX に最初から同梱する（Inspector SDK と同じ考え方）。
- 生成したコードは各エンジンの `LiberaRuntimeForXXX` に入れる。手で直さない。

## 2. 構成

| 部品 | 場所 | 役目 |
|---|---|---|
| 契約 | `LiberaFx.Shaders.Abstractions`（新規、UI 非依存） | `ShaderSdk`（版と ABI）、`ShaderModule`（モジュールの形）、`IShaderBackend`、`ShaderOutput` |
| 共通処理 | 同上 | モジュールの読み込み、ポータブル規則の検査、生成ファイルのヘッダーと一覧 |
| 標準バックエンド | `LiberaFx.Shaders.Backends`（新規） | `unreal`（.usf / .ush）、`unity`（.compute / .hlsl）、`godot`（RenderingDevice の GLSL、gdshader） |
| モジュール | `Core/Shared/Shaders/<Module>/` | `<Module>.shader.json`（宣言）、`<Module>.lsl`（ポータブルなソース）、`snippets/`（エンジンの断片） |
| 生成 | コンバーター `LiberaFxConverter shaders` | すべてのモジュールを、すべての標準バックエンドで生成する。`--verify` は差分があれば失敗 |
| 外部バックエンド | プラグインフォルダー＋ `liberafx-shader-backend.json` | Inspector プラグインと同じ読み込み方（マニフェストを先に読み、契約の ApiVersion を確かめる） |

## 3. モジュール

### 3.1 宣言（`<Module>.shader.json`）

実物は `Core/Shared/Shaders/Procedural/Procedural.shader.json`。要点だけ抜くと:

```json
{
  "schemaVersion": 1,
  "id": "procedural",
  "version": 1,
  "prefix": "LiberaProcedural",
  "source": "Procedural.lsl",
  "resources": [
    { "name": "Rows", "kind": "buffer", "type": "float4" },
    { "name": "Output", "kind": "rwTexture2D", "format": "rgba16f" },
    { "name": "Texture0", "kind": "texture2D", "sampler": "LinearRepeat" },
    { "name": "LinearRepeat", "kind": "sampler", "bindingName": "sampler_linear_repeat" }
  ],
  "constants": [ { "name": "StepCount", "type": "uint" }, { "name": "LocalTime", "type": "float" } ],
  "kernels": [ { "name": "Generate", "threads": [8, 8, 1] } ],
  "profiles": {
    "compute": {
      "inserts": { "customRead": "snippets/custom-read.lsl" },
      "outputs": { "unreal": { "path": "Shaders/Private/LiberaProcedural.usf" } }
    },
    "material": {
      "backends": {
        "unreal": {
          "declareResources": false,
          "contextParams": ", PixelProgramContext context, Texture2D program, ...",
          "contextArgs": ",context,program,...",
          "before": "snippets/unreal-material-before.ush",
          "loads": { "Rows": "ReadPixelRow(program,{0})" },
          "constants": { "LocalTime": "context.time" }
        }
      },
      "outputs": { "unreal": { "path": "Shaders/Private/LiberaPixelMaterial.ush", "guard": "LIBERA_PIXEL_MATERIAL_INCLUDED" } }
    }
  }
}
```

- **resources**: `buffer` / `rwBuffer`（`type` が要素型）、`texture2D`（`sampler` で使うサンプラー）、`rwTexture2D`（`format`）、`texture3D`（`sampler` を付けるとフィルター付きで読める）、`rwTexture3D`（`format`）、`sampler`。3D テクスチャは Fluid 専用ではない一般の種類で、HLSL は `Texture3D<float4>` / `RWTexture3D<float4>`、GLSL は `sampler3D` / `image3D`（`imageLoad` / `imageStore` は `ivec3`）、Godot のマテリアルは `sampler3D`。読むだけのバッファは `buffer`（SRV、GLSL は `readonly`）、書くものだけを `rwBuffer` にする（UAV の上限が Unity の D3D11 で 8 本のため）。`bindingName` はエンジン側の名前を固定したいとき（Unity のインラインサンプラーなど）。
- **constants**: 並び順が Godot の定数ブロックの配置になる。std430 で 128 バイト（Vulkan が保証する push constant の大きさ）以内なら push constant、超えたらリソースの次の番号の std140 の uniform buffer `Parameters`（一覧に番号を書く）。大きさは `bool` が 4 バイト（`bool2` は 8 バイト境界、`bool3` / `bool4` は 16 バイト境界）、`float3x3` は vec4 に詰めた 3 列で 48 バイト（16 バイト境界）。配列は 16 バイトの倍数の型だけ（`float4` / `int4` / `uint4` / `bool4` / `float3x3` / `float4x4`。std140 と std430 で配置が同じになるため）。`material` では `uniform` の配列として長さ付きで宣言する。
- **kernels**: ソースの `void <Name>Main(uint3 id)` を呼ぶ入口（`[numthreads]` / `local_size` / `#pragma kernel`）をバックエンドが作る。`formats` で、そのカーネルだけイメージ（`rwTexture2D` / `rwTexture3D`）の形式を変えられる（GLSL のイメージは形式を宣言するため。例: Fluid 2D の RenderFields は rgba32f）。
- **profiles**: プロファイルごとに、出力先（`outputs`、バックエンドのプラグインルートからの相対パス）と、バックエンドごとの使い方（`backends`）を書く。
  - `compute`: 計算カーネル。リソースは全部宣言する。
  - `material`: 関数だけを、エンジンのマテリアル / シェーダーから使うライブラリとして出す。書き込みリソースは宣言しない。
  - `backends.<id>`: `declareResources`（false ならリソース宣言をバックエンドの断片に任せる）、`contextParams` / `contextArgs`、`before` / `after`（エンジンのコードの断片。宣言の直後 / ファイルの最後）、`inserts`（`LIBERA_INSERT(name)` の差し替え）、`loads` / `samples` / `constants`（組み込みの展開を、`{0}`, `{1}` を引数にしたテンプレートで置き換える。`material` だけ）。
  - 断片（snippets）はエンジンの言語で書く。ポータブル規則の検査は、ソース、全バックエンド共通の `inserts`、バックエンドごとの `imports`（`.lsl`）にかける。
- **imports**: 共有する `.lsl` を差し込む（シェーダーのルート `Core/Shared/Shaders/` からの相対パスでもよい。例 `"../GpuShared/GpuSupport.lsl"`）。差し込む側のモジュールのリソースと定数を使って書く。各ファイルの `LIBERA_DECLARATIONS` より前（構造体など）は宣言の前に、後ろは宣言の後に、`imports` の順で入る。差し込むファイルに `LIBERA_KERNELS` は書けない。バックエンドごとの `backends.<id>.imports` も同じ規則で、そのバックエンドの出力にだけ入る（例：`RenderTargetSprite` の godot 出力は `Procedural/PixelInterpreter.lsl` を差し込み、そのリソースと定数をバックエンドの `loads` / `constants` テンプレートで自分のものに読み替える。#131）。
- **Unity の上下**: Unity はカメラがテクスチャに描くとき（HDR、MSAA、ポストプロセスがあれば、ターゲットテクスチャがなくても）Direct3D などで絵を上下逆に描く。どちらになるかは、描画を準備する時点ではわからない。だから描画のモジュールは、Unity の出力でだけ `ViewProjection` を `LiberaDrawViewProjection()`（`GpuShared/UnityDrawView.lsl`）に読み替える。`_PreViewTranslation.w` が 1 なら行列は画面用で、シェーダーが `_ProjectionParams.x` を見て上下を直す。0 ならそのまま使う（自分のテクスチャに描くとき）。
- **passes**（`raster` プロファイル）: 頂点 + ピクセルのパス。例は `Tests/Fixtures/ShaderSdk/Raster/`。
  ```json
  "passes": [ { "name": "Ribbon",
    "varyings": [ { "name": "color", "type": "float4" }, { "name": "valid", "type": "uint" } ],
    "state": { "blend": "alpha", "cull": "off", "depthWrite": false, "depthTest": "always" } } ]
  ```
  - ソースは `RibbonVaryings RibbonVertexMain(uint vertexId)` と `float4 RibbonPixelMain(RibbonVaryings varyings)` を書く。`RibbonVaryings`（先頭に `float4 position`、続いて varyings）はバックエンドが宣言する。整数の varying は必ず flat。
  - Unreal: `.usf` に `RibbonVS` / `RibbonPS`。Unity: `.shader`（パスごとの ShaderLab Pass。`state` から Cull / ZWrite / ZTest / Blend、出力に `shaderName`）。Godot: 段ごとの GLSL（`<symbol>RibbonVertex` / `<symbol>RibbonFragment`、varyings は `layout(location=n)`）。
  - `state` を使うのは、シェーダーファイルに状態を書くエンジン（Unity）だけ。Unreal と Godot は、つなぎのコードがパイプラインの状態を作る。
  - `blend` は `opaque` / `alpha` / `additive` / `premultiplied` / `dynamic`。`dynamic` は描画ごとにブレンドを選ぶ（レンダーターゲットのスロットのブレンドとレンダラーの上書き）。Unity ではマテリアルのプロパティ `_LiberaBlendOp`・`_LiberaSrcBlend`・`_LiberaDstBlend`・`_LiberaSrcBlendAlpha`・`_LiberaDstBlendAlpha` になる。
  - `depthOutput: true`（`depthWrite: true` が必要）のパスは色を書かず、ピクセル関数の結果の x を深度として書く（HLSL は `SV_Depth`、GLSL は `gl_FragDepth`、Unity は `ColorMask 0`）。例：`RenderTargetDepth`（Unity のスロット用深度バッファをカメラの深度で埋める。#132）。
  - `depthCompare: true` のパスは色を書き、深度テストには `float RibbonPixelDepth(RibbonVaryings varyings)` の値を使う（`depthOutput` とは併用できない）。`depthTest` は `always` / `lessEqual` / `less` / `greaterEqual` で、Unity の ZTest と同じく「greater は奥」を意味する（深度が逆向きのエンジンでも同じ）。例：`FakeLight` の `ResolveNear` と `ResolveFar`（#150。MSAA のサンプルごとに手前か奥の光を選ぶ）。
  - パスの `backends`（例：`[ "unity" ]`）は、そのパスを書き出すエンジンを限る。省くと全エンジン。

### 3.2 ポータブルなソース（`.lsl`）

HLSL の書き方を基本に、GLSL / gdshader と共通に書ける範囲に限る。名前の付け替えはバックエンドの前置き（prelude）が行う。

| 書き方 | HLSL | GLSL / gdshader |
|---|---|---|
| `float2..4`、`int2..4`、`uint2..4` | そのまま | `vec*`、`ivec*`、`uvec*` |
| `lerp`、`frac`、`asuint`、`asfloat`、`saturate` | そのまま | `mix`、`fract`、`floatBitsToUint`、`uintBitsToFloat`、関数で定義 |
| リソースの読み書き | `LIBERA_LOAD(Name, i)`、`LIBERA_STORE(Name, c, v)`、`LIBERA_SAMPLE_LEVEL(Name, uv, lod)`、`LIBERA_SAMPLE_GRAD(Name, uv, dx, dy)`、`LIBERA_TEXTURE_SIZE(Name)` | プロファイルとバックエンドが展開する |
| 定数 | `LIBERA_CONST(Name)` | Unreal は接頭辞付き、Unity は `_Name`、Godot は `pc.Name`（material では uniform） |
| スカラーを 4 成分に | `LIBERA_SPLAT4(x)` | HLSL は暗黙に広げるが GLSL は広げないため |
| リソースを使う関数 | 引数の最後に `LIBERA_CONTEXT_PARAMS`、呼び出しに `LIBERA_CONTEXT_ARGS` | `compute` では空、`material` では引数の並びになる |
| ループの指示 | `LIBERA_UNROLL`、`LIBERA_LOOP` | GLSL では空 |
| 行列 | `LIBERA_TRANSFORM(Matrix, v)`（`float4x4` の定数を列ベクトルに掛ける） | Unreal は `mul(v, M)`、Unity は `mul(M, v)`、GLSL は `M * v`（エンジンの行列の渡し方の違いを吸収する） |
| バッファの要素数 | `LIBERA_COUNT(Buffer)` | HLSL は `GetDimensions` の補助関数、GLSL は `.length()` |
| 不可分な操作（compute、`uint` の `rwBuffer`） | `LIBERA_ATOMIC_ADD(Name, i, v)`（足す前の値を返す）、`LIBERA_ATOMIC_COMPARE_EXCHANGE(Name, i, compare, v)`（元の値を返し、それが compare のときだけ v を書く）、`LIBERA_ATOMIC_OR`、`LIBERA_ATOMIC_MIN` / `LIBERA_ATOMIC_MAX(Name, i, v)`（`uint` の最小・最大。元の値を返す） | HLSL は `InterlockedAdd` / `InterlockedCompareExchange` / `InterlockedMin` / `InterlockedMax` を式にする補助関数、GLSL は `atomicAdd` / `atomicCompSwap` / `atomicMin` / `atomicMax` |
| 捨てる | `LIBERA_DISCARD;`（ピクセルのコード） | GLSL の頂点の段では空（使われないピクセル関数もコンパイルされるため）。同じ理由で、画面の微分 `ddx`・`ddy`・`fwidth` は頂点の段では 0 になる |
| 置き場所 | `LIBERA_DECLARATIONS`（ここにリソース宣言）、`LIBERA_INSERT(name)`（断片の差し込み）、`LIBERA_KERNELS`（以降は compute だけ） | — |
| 同じリソースの繰り返し | リソース宣言の `"repeat": "<Limits.json の id>"` と名前の `#`、本文の `LIBERA_EACH(Name_#){…}`（#356） | 番号付きのリソースと、番号ごとの同じ文になる。数は `Limits.json` の `count` だけにある |
| 行のバッファ | リソース宣言の `"rows": true` と `"layout"`（#394、#225） | 16 バイトの行でできた構造体のバッファ。エンジンのバッファの要素は `uint4` になる。本文の `LIBERA_LOAD` / `LIBERA_STORE` / `LIBERA_COUNT` は構造体のまま。どの行があるかはレイアウトの語が決め、読み書きの両方に使える。型の側が `LIBERA_DECLARATIONS` より前に `<型>_ROWS(layout)`（行の数）、`<型>_LOAD(rows, index, layout)`（要素を返す関数の本体）、`<型>_STORE(rows, index, value, layout)` を定義する |
| 行のバッファの 1 行 | `LIBERA_LOAD_ROW(Name, i, row)`、`LIBERA_STORE_ROW(Name, i, row, v)`、`LIBERA_LAYOUT(Name)`（#225） | 要素 i の `uint4` の行 1 つを読み書きする。`LIBERA_LAYOUT` はそのリソースのレイアウトの語。パーティクルの名前つき属性は、固定の行の後ろの行にある（`LiberaParticle_FIXED_ROWS(layout)` から）。`LIBERA_STORE` は固定の行だけを書く |
| レイアウトの語の場所 | `"layout": "<場所>"` | uint か float の定数の名前（`ParticleLayout`）、定数の配列か読み取り専用バッファの要素（`Header[3]`）、その 1 成分（`Header[3].y`）、または `full`（型の `<型>_FULL_LAYOUT`。すべての行がある）。float なら値が整数。`"rows": true` には必ず要る |

GLSL 系に無い HLSL の関数（`saturate`、`fmod`、`asuint`、`asint`、`asfloat`、`isfinite`）は、バックエンドの前置きが HLSL と同じ意味で定義する。`fmod` は float の 1〜4 成分、`asuint` / `asint` / `asfloat` は float / int / uint の 1〜4 成分のどれからでも使える。

`LIBERA_*` の展開は、`MapCode` と同じくコメントを飛ばす。コメントの中に書いた呼び出しはそのまま残り、呼び出しの引数の中のコメントは消える。

検査（生成のたびに実行し、違反があれば生成しない）:

- 禁止: `[unroll]` / `[loop]` の直書き、テクスチャのメソッド（`.SampleLevel(` / `.Load(` など）、`mul(`（行列の約束を決めるまで）、`static const` の配列、`SV_*`、`#pragma`、`any(` / `all(` の中のベクトル比較、構造体メンバーの複数宣言（`float4 p, q;`）、`u` の無い `case` ラベル、`clip(` / `discard`（`LIBERA_DISCARD` を使う）、`gl_*`、GLSL / Godot の予約語（`input`、`output`、`sample`、`filter`、`buffer`、`uniform` など）、HLSL の予約語（`point`、`line`、`triangle`、`vector`、`matrix`、`linear` など）。
- 符号なしの値に対するシフトと `switch` の `case` には、`u` の付いたリテラルを使う。gdshader は int と uint を自動で変換しないため。

### 3.3 名前とバインド

モジュールでは名前を 1 回だけ決める。エンジンでの名前とバインド番号はバックエンドが決め、生成する一覧（`LiberaShaders.manifest.json`）に書く。エンジン側のつなぎのコードは、この一覧の名前と番号を使う。

| バックエンド | 例: `Operations` | 理由 |
|---|---|---|
| unreal | `LiberaProceduralOperations` | UE の定数バッファの解析は、先頭が英字の名前を求める |
| unity | `_Operations` | Unity の慣習 |
| godot | `binding = 0`（GLSL の名前は `_Operations`） | RenderingDevice は番号でつなぐ |

1 つの出力が複数のパスやカーネルを持つとき（Unity の ShaderLab、Godot のカーネルごと・段ごとの GLSL）、一覧はその全部をまとめたもの。同じ名前が別のパスやカーネルで違う名前や番号になるモジュールは生成しない（エンジンは名前を 1 ファイルに 1 回だけつなぐため）。

## 4. バックエンドの契約

```csharp
public interface IShaderBackend
{
    string Id { get; }                 // "unreal", "unity", "godot", 外部は "vendor.engine"
    string Name { get; }
    int ApiVersion { get; }            // ShaderSdk.ApiVersion と一致しなければ登録しない
    IReadOnlySet<string> Profiles { get; }
    string PluginRoot { get; }         // 出力先の基準（リポジトリからの相対）
    string ManifestPath => ShaderSdk.ManifestFileName;
    ShaderOutput Emit(ShaderModule module, string profile, ShaderEmitContext context);
}
/// ShaderOutput: 生成ファイル（相対パスと中身）と、リソースごとのエンジン名・番号（ShaderBinding）。
//   Sources: 同じ出力に属し、エンジンのビルドがコンパイルするファイル（ShaderSourceFile。無ければ空）。
// ShaderEmitContext: SDK の版とシェーダー ABI。Banner() が生成ファイルの先頭行を作る。
```

- 標準の 3 つは `BuiltInShaderBackends.CreateRegistry()` に入る。外部のものは `ShaderBackendRegistry.LoadPlugins(folder)` が `liberafx-shader-backend.json`（`assembly` と `type`）から同じ契約で読み込む（契約のアセンブリはホストと共有）。
- `ShaderGenerator.Generate` → `Write(root, shaders, verify)` で出力と `LiberaShaders.manifest.json`（バックエンドごと。Unity は `.meta` を置ける `Runtime/Resources/`）を書く。
- Godot の出力は 2 つのファイルになる（#143）。`path` のヘッダー（`.h`）は定数を `extern const char* const kLb<Symbol>;` と宣言するだけで、シェーダーの本文は隣に生成する同じ名前の `.cpp`（生の文字列リテラル）が持つ。ヘッダーを読むファイルが数 MB の文字列を毎回解析しないため。`.cpp` は一覧の `sources` に載り、GDExtension の CMake は一覧から読んでコンパイルする（新しいモジュールも CMake を書き換えずに入る）。`sources` は出力に `Sources` があるときだけ書く。
- 生成ファイルの先頭には必ず次の 1 行を入れる: `AUTO-GENERATED by Libera Shader SDK <版> from <モジュール>@<モジュール版>, shader ABI <n>. DO NOT EDIT.`
- 使い方: `LiberaFxConverter shaders [--verify] [--root <repo>] [--plugins <dir>]`。

## 5. 版の約束

- `SDK/compatibility.json` に `shaderAbi` を足す。上げるのは、エンジンとのつなぎ（リソースの並び、定数の配置、入口の名前）が変わったときだけ。
- **固定のシェーダー**（スプライト、リボン、プロシージャル、インタープリターなど）: インストーラーとプラグインのビルドで生成し、プラグインに入れる。インストーラーは Core と一緒にこれも入れるので、エディターとプラグインの版は自然にそろう。
- **エフェクトごとに生成するシェーダー**: 無い。GPU パーティクルは 3 エンジンとも共通のインタープリター（固定のシェーダー）でレジスターのパケットを実行するので、パッケージにはパケットとメタデータだけが入る。
- つまり、版の完全一致が必要になるのはシェーダー ABI が変わったときだけ。

## 6. 検証

- .NET テスト `--shader-sdk`:
  - 規則の検査
  - 生成が毎回同じになること
  - 生成済みファイルが最新であること（`--verify`）
  - HLSL の出力（unreal / unity）を DXC（Windows SDK の `dxc.exe`。いちばん新しい Windows Kit のもの、または `LIBERAFX_DXC`）でコンパイルすること。手元で DXC が無ければ省略と表示する。CI は `LIBERAFX_REQUIRE_DXC=1` を付けて動かし、DXC が無い（または HLSL 2021 を知らない）と失敗にする。HLSL 2018 と、Unreal の SM6 が使う HLSL 2021 の両方で通す（2021 を知らない古い DXC なら 2018 だけ）。2021 では `?:` の条件にベクトルを使えない
- GLSL / gdshader の出力: `--shader-sdk-godot <Godot の実行ファイル>`。Godot（Vulkan）を起動し、GLSL は `RenderingDevice.shader_compile_spirv_from_source`、gdshader は `Shader.code` でコンパイルする。わざと壊した canary がエラーになることも確かめる。手元ではエンジンの起動なので、実行は許可を取ってから。CI は別のジョブ（`shader-sdk-godot`、ubuntu-24.04）で Godot 4.8 の Linux 版を取ってきてキャッシュし、GPU の無いランナーでは Mesa のソフトウェア Vulkan（lavapipe）と仮想ディスプレイ（xvfb）で動かす。
  - 試験用モジュール `Tests/Fixtures/ShaderSdk/Dialect/`（Godot だけ）: コメントの中の呼び出し、material の定数配列、`float3x3` と `bool3` の定数、2 / 3 成分の `fmod` と型の読み替え、2 つのカーネルで 1 つにまとまるバインドを、`--shader-sdk` で生成結果を、`--shader-sdk-godot` で実際のコンパイルを確かめる。
  - Godot は、動的なベクトルの添字（`v[c]` など）を含むマテリアルで `OpVectorExtractDynamic is not supported yet.` を出す。SDK 以前の手書きの版でも同じ数だけ出るもので、エラーではない。
- エンジンのテスト: 移したモジュールは、そのモジュールを使う既存の自動テストで確かめる（Unreal を先に）。

## 6.1 コンパイル時間（#195）

シェーダーのコンパイラー（特に D3D11 の FXC）は関数をすべてインライン展開する。大きな関数を何か所からも呼ぶと、呼んだ数だけ本体が複製され、コンパイル時間はその数より速く伸びる。2026-12-14 に Unity 6000.3（D3D11）の空の Library で測ると、パッケージのシェーダーの初回コンパイルに約 45 分かかっていた。原因はすべてこれだった。

- `Libera/Sprite` 1 バリアント約 100 秒：フラグメントがピクセルインタープリター（`EvaluatePixel`）を 3 か所で呼び、そのインタープリターが中で高さの評価（インタープリター本体と同じ大きさ）を 4 か所で呼んでいた（15 個の複製）。
- Fluid 2D `ApplyForces` / `ShallowWater` 約 6 分：力のグラフのノードのループ（8）とオクターブのループ（8）が展開され、World Field の読み取り（`LiberaWorldFieldRead`）が 3 か所 × 4 回展開されていた。`LiberaWorldFieldRead` の中でも `LiberaWorldFieldEvaluate` が 4 か所、その中で SDF の距離が 7 か所、curl の FBM が 3 か所。
- GPU パーティクル `Simulate` 約 3.5 分：同じ World Field の読み取りと、curl ノイズの 3 か所。

決まり:

- **大きな関数は 1 か所から呼ぶ。** 同じ関数を値を変えて何回も呼ぶときは、`LIBERA_LOOP` のループの中の 1 か所にまとめ、結果を select で受ける（D3D11 は `[loop]` の中でベクトルの成分に動的に書けない）。順番と式を変えないので、結果は変わらない。
- **重い中身を持つループは `LIBERA_LOOP`。** 何も付けないループは FXC が展開する。
- **定数バッファーの配列を `LIBERA_LOOP` の中で動的な添字で読まない**（Unreal D3D12 で壊れる）。ループの前に定数の添字でローカルの配列へ写す（Fluid 2D の `ForceNodes`、`Placement`）。
- **ブランチの片側だけで使う値をサンプル関数で選ばない。** 例：Unity のスプライトのフリップブックは、ピクセルプログラムを使わない側なので、テクスチャを直接読む（インタープリターを通さない）。
- HLSL / GLSL の三項演算子は両側を評価するので、片側だけが正しい添字のバッファー読み取りは `if` に分ける。

測り方：生成された Unity の `.compute` / シェーダーを Windows SDK の `fxc.exe /T cs_5_0 /O3`（ピクセルは `ps_5_0`）で単体でコンパイルし、時間と命令数を見る。エンジンでの数字は `run-unity-verifications.py` のウォームアップのログ（`LIBERA-WARMUP` の行）。

**FXC と DXC。** Unity は `#pragma use_dxc` がないシェーダーを D3D11 / D3D12 とも FXC でコンパイルする（Unreal は SM6 で DXC）。同じ生成コードを Windows SDK の `dxc.exe -O3`（`cs_6_0` / `ps_6_0`）で測ると、直す前のコードでも数秒だった（Sprite 1.7 秒、Fluid 2D `ApplyForces` 5.5 秒、`Simulate` 3.5 秒）。遅かったのは FXC で、上の決まりはその FXC で数秒にするためのもの。同梱のシェーダーでは `#pragma use_dxc` を使わない（2026-12-15 に Unity 6.3 で確認）。例外は GPU パーティクルのインタープリターの Direct3D 12 用のファイルだけ：プロジェクトが自分で書き出すもの（#327）と、同梱のもの（#577、`GpuParticle.shader.json` の Unity の出力の `"direct3D12Path"` が同じ本文を `#pragma use_dxc` 付きでもう 1 つ書く）。数字は `shared-contracts.md` §8.7（`shared-contracts.md` §8.7）:

- `Libera/Sprite` がコンパイルできない（プロシージャルインスタンシングで `unity_ObjectToWorld` に書く。DXC では const）。
- 直した後のコードでは、速くなるのは `Simulate`（31.5 → 2.5 秒）だけで、Fluid のカーネルは遅くなる（2.4 → 5 秒）。合計は D3D11 で 86.5 → 57.5 秒、D3D12 では 104.5 秒と遅い。
- コンパイラーが変わるので、エンジン間の結果の一致を確かめ直す必要がある。

## 7. 進め方

- [x] **S1 土台:**
  - 契約、共通処理、標準 3 バックエンド（compute / material）、コンバーターの `shaders` コマンド、`--shader-sdk`、`shaderAbi`。
  - 試しに移すモジュールはプロシージャル。今の `Generate-ProceduralShaders.ps1` の 6 つの出力を SDK で作り直し、正規表現の書き換えを無くす。
- [x] **S2 描画パス:** 頂点 / ピクセルの入口（W3 のリボンの描画で使う）。今ある GPU リボンの描画パスは、エンジンごとに名前や上限が違うので S3 で移す。
- [ ] **W3:** world-layers.md の W3 を、この SDK の上で行う。
- [ ] **S3 移行:** Field 以外のシェーダーを SDK に移す。
  - 対象: GPU リボン、トポロジー、ビルボード / スプライト、レシート、インタープリター、`LiberaGpuSupport`、`ShaderEmitter`（削除済み）。
  - パッケージに ABI を記録する。
- [ ] **S4 外部バックエンド:** プラグインの読み込みとサンプル。

## 8. 進み具合

- **S1（実装済み）:**
  - `LiberaFx.Shaders.Abstractions`（契約、モジュール読み込み、ポータブル規則、生成と一覧）と `LiberaFx.Shaders.Backends`（unreal / unity / godot、compute / material）を追加。
  - プロシージャルを `Core/Shared/Shaders/Procedural/` のモジュールに移し、6 つの出力を SDK で生成。`Generate-ProceduralShaders.ps1` と元の `LiberaProcedural.compute` は削除。CI は `LiberaFxConverter shaders --verify` と `--shader-sdk`。
  - `--shader-sdk`: HLSL の全出力（Unity compute / material、Unreal compute / material の 2 種）を DXC でコンパイルして通る。
  - GLSL / gdshader の出力は `--shader-sdk-godot` で Godot 4.7.2 に通した（プロシージャルの compute / material、描画パスの試験用モジュール）。
  - Unreal を実 RHI で起動したところ、`LiberaGpuInterpreter.usf` の trace 版の `RWStructuredBuffer.GetDimensions` が SPIR-V 経由の SM5 変換で壊れることが分かった（今回の変更より前からある問題。NullRHI ではシェーダーをコンパイルしないので見えていなかった）。要素数を C++ から `LiberaGpuTraceCount` で渡す形に直した。ポータブル規則でも `.GetDimensions(` を禁止しているので、S3 で移すときに残りも無くなる。
- **S2（実装済み）:**
  - `passes` と `raster` プロファイル、`LIBERA_TRANSFORM`、`LIBERA_COUNT`、`LIBERA_DISCARD`、GLSL の `isfinite`、予約語の検査。
  - 試験用モジュール `Tests/Fixtures/ShaderSdk/Raster/` を Unreal / Unity は DXC（vs_6_0 / ps_6_0）、Godot は実機でコンパイルして確かめた。Godot で、`input` が GLSL の予約語であることが見つかり、検査に足した。
- **W6（world-layers.md §14.1）で足したもの:**
  - `LIBERA_ATOMIC_ADD` と `LIBERA_ATOMIC_COMPARE_EXCHANGE`（compute だけ）。HLSL の予約語の検査（`point` を名前に使ったモジュールが DXC で通らなかったため）。
  - Unreal の compute / raster の出力は `/Engine/Public/Platform.ush` を含める。`--shader-sdk` は compute の全カーネルを DXC でコンパイルする（以前は最初のエントリだけ）。
  - モジュール: `GpuTopology`（Trail / Build / Args、W6-2）、`GpuTopologyDraw`（raster、インダイレクト描画、W6-2）、`GpuFieldReduce`（Reduce、W6-3）。いずれも Unreal の出力だけ（Unity / Godot は W8）。
- **S3 / W8（2026-12-07、全ランタイムシェーダーの移行を開始）:** ユーザーの決定で、残りの手書きのシェーダーをすべて .lsl に移し、GPU パーティクルは 3 エンジン共通のインタープリターにする（Unity もエフェクトごとの生成をやめる）。そのあと Field とトポロジーを Unity / Godot で動かす。
  - Fluid 2D: モジュール `Fluid2D`（13 カーネル、3 エンジン）、`Fluid2DShading`（見た目の関数ライブラリ、3 エンジン）、`Fluid2DSurface`（Unreal の頂点 ID の描画パス）。C# の `Fluid2DShaders`（HLSL / GLSL を文字列で組み立てていたもの）と手書きの `LiberaFluid2DDisplay.usf` は削除。Unity と Godot の表示シェーダーは、頂点の扱い（エンジンのメッシュ）だけを持ち、見た目は `LiberaFluid2DShade` を呼ぶ。
  - 確認: `--shader-sdk`（DXC）、`--shader-sdk-godot`（Godot 4.7.2 で全 18 ソース）、Unreal の `Libera.GPU.Fluid2D.*` と `Libera.Runtime.Spawnable.Fluid2DCompilerFixtures`、Godot の `fluid_2d_vorticity_smoke` / `fluid_2d_draw_consumers_smoke`。Godot の `fluid_2d_gpu_smoke` / `fluid_2d_models_smoke` は平面がほとんど描かれず失敗するが、変更前のコードでも同じ（別に直す）。
  - Particle sprite: モジュール `ParticleSprite`（material、3 エンジン）。スプライトのタイムライン参照（`LiberaSpriteSample`、読み出しの `LiberaSpriteRead` はエンジン側が用意）、Billboard の角の位置（`LiberaParticleCorner`）、セル内の UV（`LiberaParticleSpriteUv`）。3 エンジンの GPU Billboard シェーダーはこれを呼び、粒子の取り出し方とカメラ行列だけを持つ。Godot の GPU Billboard は大きさが 2 倍になっていた（[-1, 1] の四角形に大きさをそのまま掛けていた）のが、CPU / Unreal / Unity と同じ半分の大きさにそろった。
  - GLSL の補助関数（prelude）は `LIBERA_SDK_PRELUDE` で囲む。Godot の 1 つのマテリアルに生成ライブラリを複数入れられる（GPU Billboard は Procedural のマテリアルと Particle sprite を両方入れる）。
  - 確認: `--shader-sdk`（DXC）、`--shader-sdk-godot`（19 ソース）、Unreal の `Libera.GPU.*`（19 件、BillboardFramebuffer と ParticleSpriteAnimation を含む）と `Libera.Runtime.ParticleSpriteAnimation`、Unity の built-in 用 Billboard のコンパイル、Godot で組み立てた GPU Billboard マテリアル 2 種のコンパイル。Unity と Godot の GPU Billboard の描画は、両エンジンの GPU パーティクルが今のパッケージ（RenderSprite、renderer bindings）を再生できないため、共通インタープリターに移ってから確かめる。
  - Recorded receipt（#574 で削除。記録したフレームの検証ごと、2026-12-26）: モジュール `GpuRecordedReceipt`（compute、カーネル `Seal`、3 エンジン）。3 つあった手書きのコピー（Unreal の usf、Unity の compute、Godot の GLSL）を置き換えた。違いだった点は、バッファの大きさを下限で確かめる（Unreal のバッファプールは切り上げる）、容量の上限を 1,000,000 にそろえる（エンジンごとの上限はホストが確かめる）、の 2 つにまとめた。SDK に `LIBERA_ATOMIC_OR` を追加し、`DeviceMemoryBarrier` を GLSL の `memoryBarrierBuffer` に読み替える。
  - 確認: DXC、Godot のコンパイル（20 ソース）、Unreal の `Libera.GPU.*`（`InactiveRecording` が受け取り確認と frame selector を読み戻して確かめる）、Unity の compute のコンパイル。Godot の実行（`gpu_scope_smoke`）は、Godot の GPU パーティクルが Render Graph のスプライトを再生できるようになってから。
  - GPU パーティクルのインタープリター: モジュール `GpuParticle`（シミュレーション、カーネル `Simulate`）と `GpuRenderGraph`（Render Graph、カーネル `Render`）、3 エンジン。どちらも `imports` で `GpuShared/GpuSupport.lsl`（数学とノイズ。手書きの `LiberaGpuSupport.ush` / `.hlsl` の置き換え）と `GpuShared/GpuLayout.generated.lsl`（粒子の構造体。`Editor/Assets/Gpu/Layout.json` から生成、#291）と `GpuShared/GpuInterpreterCore.lsl`（レジスターの読み出し、粒子の外を読まない命令）を共有し、`GpuParticle` は World Field（`WorldField/WorldField.lsl`。リソースと定数は `WorldFieldData` / `WorldFieldWordCount` に改名）も差し込む。テクスチャは Scene Depth の 1 枚だけ（使われなくなったフローマップ用の 3 枚は #535 で削除）。記録したフレームの trace は `uint` 2 語ずつ（通った回数、生まれた回数）に変え、permutation をやめて `TraceCount = 0` で切る（使わないときは小さな代わりのバッファを渡す。trace は #574 で削除）。受け取り確認（`GpuRecordedReceipt`）と Unity の trace も同じ並びにした。
  - Unreal は生成された `LiberaGpuInterpreter.usf` / `LiberaGpuRenderGraph.usf` を使う。手書きの `LiberaGpuSupport.ush`、`LiberaGpuExecutionTrace.ush`、テスト `Libera.GPU.Assets.CanonicalSharedShaderSupport` は削除。
  - 確認: DXC、Godot のコンパイル（22 ソース）、Unreal の `Libera.GPU.*`（18 件。数学 / ノイズの正解値、FlowMap、InactiveRecording、Billboard を含む）、`Libera.Runtime.WorldField` / `GpuFieldReadback` / `FieldTethers` / `GpuTopology` / `TopologyRibbon`。Unity のつなぎ（共通インタープリターへの切り替え）はこのあと。
  - Godot のつなぎ: 手書きの `LgpkCompute.glsl.inc` を削除し、生成された `LiberaGpuParticle.h` / `LiberaGpuRenderGraph.h` を使う。シミュレーションは 128 バイトの push constant（Godot の RD は compute list を開いている間に buffer_update できないため）、Render Graph は別の compute list と 144 バイトの uniform buffer。フローマップはスロットごとの RGBA32F テクスチャ（候補の凍結はテクスチャのコピー）。Godot 独自のフローの符号化 1 / 2 と生成平面の座標は削除。renderer bindings（バージョン 1。`RenderSprite`、`builtin:sprite`、`renderGraph`）だけを受け付け、Billboard は Render Graph の出力（位置、右、上、大きさ、色）を `render_state` テクスチャから読む（publish のパスが出力の行をテクスチャに写す）。ビューの行は今のビューポートのカメラを `renderViewFromHost` でエフェクトの空間に直したもの。
  - 確認: Godot の `RunGpuCanonical.py`（数学 / ノイズ 393 比較、失敗 0）、`gpu_scope_smoke`（Mobile / Forward+）、`fluid_2d_field_consumers_smoke`（Field の命令は「Fields」のメッセージで拒否）、`fluid_2d_draw_consumers_smoke` / `fluid_2d_vorticity_smoke`。`gpu_scope_smoke` は Godot 4.7.2 に合わせて直した（`Texture2DRD` は空の RID を入れても値が残るので、テクスチャが解放されたかで確かめる。0.2 m のスプライトに合わせたカメラ。選んだシーンの版の確認を 4.7.x に）。`fluid_2d_generated_smoke` / `fluid_2d_gpu_smoke` / `fluid_2d_models_smoke` の「描かれない」失敗は、新しいレンダラーの大きさの既定がメートル（1）になり（afe65c5e）、1 m の面がカメラ幅 160 m の中で 2 ピクセルになっていたため。2026-12-08 に Fluid 2D の fixture を sizeScale 100 にし、1 m のスプライトはカメラを合わせて解決（16 本すべて通る）。
  - エフェクトごとのシェーダー生成の削除: `LiberaFx.Converter.Gpu` の `ShaderEmitter`、`GpuShaderSupport`、`Shaders/LiberaGpuSupport.hlsl`、`ShaderFormat` / `ShaderBindings` を削除。`CompiledGpuProgram` はパケットとメタデータだけを持ち、メタデータから `sourceHash`、`format`、`uniformBufferBytes`、`particleBuffer` / `uniformBuffer`、`uniforms`、`generatedFieldMappings`、カーネルの `entryPoint`、リソースの `shaderName` を外した。配信（`GpuProgramDelivery`）から `shaderSource` を、パッケージの GPU プログラムから `unityMetadataJson` / `unityShaderSource` を外し、エンジン共通の配信のキーを `"unreal"` から `"delivery"` に改名（`{"nodeId":"...","delivery":{...}}`）。エディターと MCP の書き出し形式は `json` / `packets` / `resources`。`LiberaGpu.UnrealExport` のバンドルから `usf` を外した。`ValidateShaders.ps1`（エフェクトごとのシェーダーの DXC 検査）は削除。
  - 確認: `LiberaFx.Converter.Gpu.Tests`（44 件）、.NET の全テスト（既知の 3 件以外は通る: GroupBoundary、PreviewProtocol、Timeline。いずれも今回の変更の前から）と `--gpu-editor` / `--fluid-2d` / `--topology` / `--world-fields` / `--engine-parity` など、Unreal の `Libera.GPU.*` 18 件と `Libera.Runtime.Spawnable` / `Gpu` / `GpuTopology` / `GpuFieldReadback` / `WorldField` / `TopologyRibbon` / `FieldTethers`（`Spawnable.GpuFixture` と `RootGpuFixture` は、テストの進め方と兄弟ファイルの古さで以前から失敗）、ネイティブの `liberafx_spawnable_package_tests`、Godot の `gpu_scope_smoke` と `RunGpuCanonical.py`（393 比較、失敗 0）。
  - Unity のつなぎ: エフェクトごとの compute とメタデータをやめ、共通インタープリターの `Resources/LiberaGpuParticle.compute`（`Simulate`）と `LiberaGpuRenderGraph.compute`（`Render`）をランタイムごとに複製して使う。プログラムは配信の JSON（`LiberaGpuProgram.Parse`）。Unity の HLSL ダイアレクトはインラインのサンプラー（`_linear_clamp` 付きの名前）を使う。`Tools/GpuFixtureGenerator` は削除し、低レベルの確認の配信は `Tests -- --unity-gpu-fixtures`、数学 / ノイズ / FlowMap は `LiberaGpuInterpreterProbe` で `.lgpk` を実行する。前から壊れていた点も直した: 受け取り確認のカーネル名（`Seal`）、選んだフレームの描画の登録、D3D12 で `_Operations` が空だと描画が飛ばされる件、古いフィクスチャ。
  - CPU パーティクル: Unity（C ABI の `libera_render_graph_*`）と Godot（Core の `RenderGraphEvaluator`）とも、ペイロードの `renderGraph` を評価して四角形の角（中心、右、上、大きさ、色）を作る。`billboard` フラグは廃止。Godot は MultiMesh の各インスタンスの変換に角を入れ、エンジンの Billboard とシェーダーの owner 行列をやめた。
  - 確認: Unity 7000.0.0a16 の `LiberaGpuVerification`（D3D11 / D3D12）、Scoped、PlayMode（選んだフレームの確認は D3D12）、MathNoise、ParticleSprite カメラ 5 件、Fluid2D 全部、ParticleMaterial（CPU / GPU）。Godot の `particle_material_smoke`（Forward+ / Mobile）、`cpu_render_submission_smoke`（停止後の確認を、常に入る `simulation_*` キーに合わせて直した）、`sprite_smoke`。未実行: Unity の `LiberaFxSpawnableGpuIntegrationVerification` と Godot の `nested_cpu_render_smoke`（フィクスチャを作る手段が今はない）。
- **#143（2026-12-11、レビューの指摘の修正）:** `ExpandCalls` がコメントを飛ばす。GLSL の material の定数配列、`float3x3` と `bool2..4` の定数ブロックの大きさ、前置きの `fmod`（2 / 3 成分）と `asuint` / `asint` / `asfloat`（全成分数）。Unity の ShaderLab と Godot の出力で、パス・カーネルごとのバインドを上書きせずにまとめる（食い違えば失敗）。バックエンドの `imports` もポータブル規則で検査する。CI は DXC を必須にし、`--shader-sdk-godot` を別ジョブで動かす。`--shader-sdk-godot` は Distortion と Sprite material の gdshader を呼ぶ段の関数が無く失敗していたので、HLSL の検査と同じ呼び出しを足した。
