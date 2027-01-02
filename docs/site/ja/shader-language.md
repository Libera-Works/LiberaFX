---
title: LIBERA FX Vela（.lsl）
---

[ドキュメントのトップ](index.md) · [独自エンジンへの組み込み](custom-engine.md) · [SDK・ランタイムの詳細](engine-integration.md)

# LIBERA FX Vela（`.lsl`）

> **対象：** ランタイムシェーダーの追加・変更を行うシェーダー／エンジンプログラマー、または独自の `IShaderBackend` を実装する開発者向け。

Vela（ヴェラ）は、船の帆という意味です。竜骨の [Carina](carina.md) はエフェクトを書き表す言語で、帆の Vela は、それを動かす側の言語です。GPU の VM、流体、描画のシェーダーと、CPU の VM が呼ぶ計算式のほとんどが、これで書かれています。エフェクトを作るだけなら、このページを知る必要はありません。

**LIBERA FX Vela** は、**Libera Shader SDK** で使うエンジン非依存のシェーダー言語です。ファイルの拡張子は `.lsl` です（以前の呼び名 Libera Shader Language の略）。Unreal Engine・Unity・Godot 向けに HLSL・Compute・GLSL・`.gdshader` を手書きで 3 回書く代わりに、`Core/Shared/Shaders/` 配下に `.shader.json`（宣言）と `.lsl`（ポータブルなソース）を 1 回だけ記述し、コンバーターから各エンジン用のシェーダーファイルとバインディング一覧（`LiberaShaders.manifest.json`）を生成します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## モジュール構成とインポート

各シェーダーモジュールは `Core/Shared/Shaders/<Module>/` 配下の独立したフォルダーに置きます。

- **`<Module>.shader.json`**：モジュールの宣言（リソース、定数、カーネルまたは描画パス、プロファイル、バックエンドごとの出力先）。JSON 内のコメント（`//`、`/* ... */`）や末尾のカンマも使用できます。
- **`<Module>.lsl`**：`source` で指定するポータブルなシェーダーソース。モジュールフォルダー内に配置します。
- **`snippets/`**：`inserts`・`before`・`after` で参照するスニペット群。モジュールフォルダー内に配置します。
- **共有 `.lsl` ファイル**（`Core/Shared/Shaders/GpuShared/GpuSupport.lsl`、`GpuInterpreterCore.lsl` など）：`imports`（または `profiles.<profile>.backends.<id>.imports`）で読み込みます。パスはモジュールフォルダーからの相対パスで、`Core/Shared/Shaders/` 内に収める必要があります。

### `imports` の差し込み規則

`ShaderModule.Compose` は `imports` に並んだファイルを次の規則で順番に差し込みます。

- インポートする `.lsl` ファイルに `LIBERA_KERNELS` は書けません。
- インポートファイル内の `LIBERA_DECLARATIONS` **より前**（`struct` 定義など）は、モジュール自身の宣言より前に置かれます。
- `LIBERA_DECLARATIONS` **より後**（補助関数など）は、モジュール側の `LIBERA_DECLARATIONS` の後ろに `imports` の順で入ります。
- バックエンド固有の `imports`（`profiles.<profile>.backends.<id>.imports`）も同じ規則で差し込まれ、ポータブル規則の検査対象になります。

## モジュール宣言（`<Module>.shader.json`）

```json
{
  "schemaVersion": 1,
  "id": "exampleCompute",
  "version": 1,
  "prefix": "LiberaExample",
  "source": "Example.lsl",
  "imports": [ "../GpuShared/GpuSupport.lsl" ],
  "resources": [
    { "name": "InputData", "kind": "buffer", "type": "float4" },
    { "name": "OutputTex", "kind": "rwTexture2D", "format": "rgba16f" },
    { "name": "ColorMap", "kind": "texture2D", "sampler": "LinearClamp" },
    { "name": "LinearClamp", "kind": "sampler" }
  ],
  "constants": [
    { "name": "ItemCount", "type": "uint" },
    { "name": "Time", "type": "float" }
  ],
  "kernels": [
    { "name": "Simulate", "threads": [ 64, 1, 1 ] }
  ],
  "profiles": {
    "compute": {
      "outputs": {
        "unreal": { "path": "Shaders/Private/LiberaExample.usf" },
        "unity": { "path": "Runtime/Resources/LiberaExample.compute" },
        "godot": {
          "path": "src/Shaders/LiberaExample.h",
          "cppNamespace": "liberafx::shaders",
          "cppSymbol": "example_compute"
        }
      }
    }
  }
}
```

### トップレベル項目

| 項目 | 必須 | 説明 |
| --- | --- | --- |
| `schemaVersion` | いいえ（既定 `1`） | `1` を指定します。 |
| `id` | はい | モジュール固有の識別子。`id.Replace('-', '_')` が `[A-Za-z_][A-Za-z0-9_]*` に一致する必要があります。 |
| `version` | いいえ（既定 `1`） | モジュール版数。バインディング配置を変えたときに上げます。 |
| `prefix` | はい | Unreal などのバックエンドが使う接頭辞（`[A-Za-z_][A-Za-z0-9_]*`）。 |
| `source` | はい | モジュールフォルダー内の `.lsl` ファイルへの相対パス。 |
| `imports` | いいえ | モジュールフォルダーからの相対パスで指定する共有 `.lsl` 一覧。 |
| `resources` | いいえ | リソース宣言（バッファー、テクスチャ、サンプラー）。 |
| `constants` | いいえ | 定数（ユニフォーム / プッシュ定数）宣言。 |
| `kernels` | `compute` 時必須 | コンピュートエントリー一覧（`name`、`threads: [x, y, z]`（各値 `> 0`）、`rwTexture2D`・`rwTexture3D` の形式をカーネルごとに変える任意の `formats`）。 |
| `passes` | `raster` 時必須 | ラスタライズ（頂点＋ピクセル）パス一覧（`name`、`varyings`、任意の `state`）。 |
| `fingerprint` | いいえ（既定 `false`） | `true` にすると、各出力の SHA-256 をシェーダーのマニフェスト（`textHash`）に書きます。プロジェクトが置き換えられるシェーダー用です。 |
| `profiles` | はい | `"compute"`・`"material"`・`"raster"` の各プロファイル設定。 |

`resources` と `constants` の名前は、両者を合わせて重複のない有効な識別子である必要があります。

### ラスタライズ `passes` と `state`

`raster` プロファイルでは、`passes` の各要素に次を定義します。

- `name`：パス名。
- `varyings`：1 つ以上の `{ "name": "<id>", "type": "<type>", "flat": false }`。`"position"` は予約済みで自動宣言されます。`type` が `"int"` または `"uint"` で始まる場合、`flat` は自動的に `true` になります。
- `state`（任意。Unity ShaderLab に出力され、Unreal と Godot はエンジン側コードでパイプライン状態を設定します）：
  - `blend`：`"alpha"`（既定）、`"additive"`、`"premultiplied"`、`"opaque"`、`"dynamic"`（描画ごとに `_LiberaBlendOp`・`_LiberaSrcBlend`・`_LiberaDstBlend`・`_LiberaSrcBlendAlpha`・`_LiberaDstBlendAlpha` で切替）。
  - `cull`：`"off"`（既定）、`"back"`、`"front"`。
  - `depthWrite`：`false`（既定）または `true`。
  - `depthTest`：`"always"`（既定）、`"lessEqual"`、`"less"`、または `"greaterEqual"`。
  - `depthOutput`：`false`（既定）または `true`（`depthWrite: true` が必要。ピクセル関数の `.x` を `SV_Depth` / `gl_FragDepth` として書き込み、Unity では `ColorMask 0` を出力）。

### `profiles` と `backends` の設定

各プロファイル（`"compute"`・`"material"`・`"raster"`）では次を設定できます。

- `inserts`：`LIBERA_INSERT(name)` を置き換えるスニペットへのパス一覧（ポータブル検査の対象）。
- `backends.<id>`：
  - `declareResources`（既定 `true`）：`false` にすると、リソース宣言を `before` スニペット側に任せます（`material` ライブラリでよく使います）。
  - `contextParams` / `contextArgs`：`material` ライブラリで `LIBERA_CONTEXT_PARAMS` / `LIBERA_CONTEXT_ARGS` を置き換える文字列。
  - `before` / `after`：宣言／varying の直後（prelude の前）または本体末尾に差し込むスニペットファイルパス。
  - `inserts`：バックエンド固有の `LIBERA_INSERT(name)` 上書き（エンジン固有言語で書けるため、ポータブル検査の対象外）。
  - `loads` / `samples`：非 compute プロファイルで `LIBERA_LOAD` / `LIBERA_SAMPLE_LEVEL` を `{0}`（`samples` は `{1}` も使用）のテンプレートで上書きします。
  - `gradients`：`LIBERA_SAMPLE_GRAD` の上書きです。`{1}` が UV、`{2}` と `{3}` がその差です。
  - `sizes`：`LIBERA_TEXTURE_SIZE` の代わりに書く式です。
  - `constants`：非 compute プロファイルで `LIBERA_CONST` と `LIBERA_TRANSFORM` の行列を置き換える式。
  - `imports`：特定バックエンドの出力にだけ差し込む `.lsl` ファイル。
- `outputs.<id>`：
  - `path`：バックエンドの `PluginRoot` からの相対出力パス。Godot 出力は `.h` で終わる必要があります。`material` だけは `.gdshaderinc` でも構いません。そのときは、プロジェクトのシェーダーから使うインクルードファイルそのものになります。GLSL にない HLSL の関数（`saturate`、`fmod`、`asuint`、`asint`、`asfloat`）の代わりは入りません。
  - `direct3D12Path`：任意。Unity の compute 出力用です。同じシェーダーに `#pragma use_dxc` を付けた 2 つ目のファイルを、Direct3D 12 用に書き出します。どちらを使うかは、シェーダーを読み込むコードがグラフィックス API で選びます。
  - `guard`：任意の `#ifndef <guard> / #define <guard> ... #endif` インクルードガード。
  - `cppNamespace` / `cppSymbol`：Godot で必須（`cppSymbol` の既定値は `"source"`、定数名は `kLb<PascalCaseSymbol>`）。
  - `shaderName`：Unity `raster` 出力で必須（`Shader "<shaderName>"`）。

## リソース種別とバインディング上限

| `kind` | 必須項目 | 任意項目 | HLSL | GLSL（compute / raster） | Godot material |
| --- | --- | --- | --- | --- | --- |
| `buffer` | `type` | `rows`、`layout`、`bindingName` | `StructuredBuffer<Type>` | `readonly buffer ...` | — |
| `rwBuffer` | `type` | `rows`、`layout`、`bindingName` | `RWStructuredBuffer<Type>` | `[writeonly ]buffer ...` | — |
| `texture2D` | — | `sampler`, `bindingName` | `Texture2D<float4>` | `uniform sampler2D` | `uniform sampler2D ... : filter_linear, repeat_enable` |
| `rwTexture2D` | `format` | `bindingName` | `RWTexture2D<float4>` | `uniform [writeonly ]image2D` | — |
| `texture3D` | — | `sampler`, `bindingName` | `Texture3D<float4>` | `uniform sampler3D` | `uniform sampler3D ... : filter_linear, repeat_disable` |
| `rwTexture3D` | `format` | `bindingName` | `RWTexture3D<float4>` | `uniform [writeonly ]image3D` | — |
| `sampler` | — | `bindingName` | `SamplerState` | `sampler2D`/`sampler3D` に統合 | 統合 |

`"repeat"` があり、名前に `#` が入ったリソースは、複数のリソースになります。`{ "name": "Texture_#", "kind": "texture2D", "repeat": "material-textures" }` は `Texture_0`、`Texture_1`… になります。`repeat` には、`Editor/Assets/Limits/Limits.json` の中で `count` を持つ上限の名前を書きます。数を書く場所は 1 か所だけです。

### 行のバッファー

`"rows": true` を付けると、エンジンのバッファーは 16 バイトの `uint4` の行を持ち、`type` の要素 1 つが何行かを使います。要素にどの行があるかは、レイアウトの語が決めます。そのため、大きさがエフェクトを読み込むまで決まらない構造体も読めます。`LIBERA_LOAD`・`LIBERA_STORE`・`LIBERA_COUNT` は、これまでどおり要素 1 つを単位に扱います。

- `rows` には `layout` が必ず要ります。レイアウトの語の場所を書きます。書けるのは、`uint` か `float` の定数の名前（`ParticleLayout`）、定数の配列か読み取り専用バッファーの要素（`Header[3]`）、その 1 成分（`Header[3].y`）、または `full` です。`full` は、すべての行があることを表す型のマクロ `<型>_FULL_LAYOUT` を使います。`float` に置くときも、値は整数です。
- `LIBERA_DECLARATIONS` より上に、マクロを 3 つ定義します。`<型>_ROWS(layout)`（行の数）、`<型>_LOAD(rows, index, layout)`（要素を返す関数の本体）、`<型>_STORE(rows, index, value, layout)` です。

`Core/Shared/Shaders/GpuShared/GpuLayout.generated.lsl` に、`LiberaParticle` のマクロの例があります。

- **読むだけのバッファーには `buffer` を使う**：書き込みをしないバッファーは必ず `buffer`（SRV / `readonly`）にします。GLSL では、`LIBERA_LOAD` や `LIBERA_ATOMIC_*` で読まれない `rwBuffer` に自動で `writeonly` が付きます。
- **エンジン側のバインディング上限**：
  - **Unreal SM5**：1 カーネルあたり **SRV 最大 64 本**・**UAV 最大 8 本**。
  - **Unity D3D11**：1 カーネルあたり **UAV 最大 8 本**・**SRV 最大 128 本**。
  - **GPU パーティクルのテクスチャスロット**：1 プログラムあたり **最大 4 枚**（`gpu-texture-slots`）。

## 定数・パッキング規則・128 バイト閾値

各定数は `{ "name": "<id>", "type": "<type>", "arrayLength": 0 }` で宣言します。

- **Godot std430 のサイズとアライメント**：
  - `float`・`int`・`uint`・`bool`：サイズ 4、アライメント 4。
  - `float2`・`int2`・`uint2`・`bool2`：サイズ 8、アライメント 8。
  - `float3`・`int3`・`uint3`・`bool3`：サイズ 12、アライメント 16。
  - `float4`・`int4`・`uint4`・`bool4`：サイズ 16、アライメント 16。
  - `float3x3`（`mat3`）：サイズ 48（`vec4` にパディングした 3 列）、アライメント 16。
  - `float4x4`（`mat4`）：サイズ 64、アライメント 16。
- **配列の型制限**：`arrayLength > 0` の配列に使えるのは、std140 と std430 でストライドが一致する「16 バイト境界かつ 16 バイトの倍数の型」（`float4`・`int4`・`uint4`・`bool4`・`float3x3`・`float4x4`）のみです。
- **Godot の 128 バイトプッシュ定数閾値**：
  - 合計サイズ `<= 128` バイト：`layout(push_constant, std430) uniform Parameters { ... } pc;` として出力。
  - 合計サイズ `> 128` バイト：`layout(set = 0, binding = <次の番号>, std140) uniform Parameters { ... } pc;` として出力し、`LiberaShaders.manifest.json` に `Parameters` バインディングを追加。
  - `material` プロファイルでは、`uniform` 宣言として出力されます。

## `.lsl` の構文と `LIBERA_*` ディレクティブ

`.lsl` は HLSL ベースの構文のうち GLSL / `.gdshader` と共通で扱える範囲で記述します。すべての `LIBERA_*` 展開は `//` および `/* ... */` コメントを無視します（コメント内の記述はそのまま残り、引数内のコメントは除去されます）。

### 構造マーカー

| ディレクティブ | 役割 |
| --- | --- |
| `LIBERA_DECLARATIONS` | 自動生成されるリソース／定数宣言、`Varyings` 構造体、`before` スニペット、GLSL プレリュードの挿入位置。これより前のコードは宣言の前に置かれます。 |
| `LIBERA_KERNELS` | この行より後ろは `compute` プロファイルでのみ出力されます。 |
| `LIBERA_INSERT(name)` | 単独行に置き、`profile.backends.<id>.inserts[name]` または `profile.inserts[name]` で置換されます。 |
| `LIBERA_EACH(Name_#){text}` | `repeat` で作ったリソース `Name_#` の 1 つごとに `text` を書きます。`#` は番号に置き換わります。`text` の中で波かっこは使えますが、`LIBERA_EACH` をもう一度使うことはできません。 |

### コンテキスト・ループ・リソース・演算マクロ

| マクロ / 組み込み | 展開内容・用途 |
| --- | --- |
| `LIBERA_CONTEXT_PARAMS` / `LIBERA_CONTEXT_ARGS` | `material` プロファイルでバックエンドの `contextParams` / `contextArgs` に置換、`compute` では空になります。 |
| `LIBERA_UNROLL` / `LIBERA_LOOP` | HLSL では `[unroll]` / `[loop]`、GLSL では空になります。 |
| `LIBERA_LOAD(Resource, index)` | `buffer`/`rwBuffer`（`[index]`）、`texture2D`/`texture3D`（GLSL は `texelFetch`）、`rwTexture2D`/`rwTexture3D`（GLSL は `imageLoad`）を読み出します。 |
| `LIBERA_STORE(Resource, coord, value)` | `rwBuffer`（`[coord] = value`）や `rwTexture2D`/`rwTexture3D`（GLSL は `imageStore`）へ書き込みます。 |
| `LIBERA_LOAD_ROW(Buffer, index, row)` | `rows` の付いたバッファーから、要素の 1 行を `uint4` で読みます。 |
| `LIBERA_STORE_ROW(RwBuffer, index, row, value)` | `rows` の付いた `rwBuffer` に、要素の 1 行を書きます。 |
| `LIBERA_LAYOUT(Buffer)` | `rows` の付いたバッファーのレイアウトの語（`uint`）です。 |
| `LIBERA_SAMPLE_LEVEL(Resource, uv, lod)` | HLSL は `Resource.SampleLevel(Sampler, uv, lod)`、GLSL は `textureLod(Resource, uv, float(lod))`。 |
| `LIBERA_SAMPLE_GRAD(Resource, uv, acrossX, acrossY)` | 隣のピクセルとの UV の差からミップマップを選んで読みます。HLSL は `Resource.SampleGrad(Sampler, uv, acrossX, acrossY)`、GLSL は `textureGrad(Resource, uv, acrossX, acrossY)`。 |
| `LIBERA_TEXTURE_SIZE(Resource)` | `texture2D` の一番大きいミップマップのテクセル数（`float2`）。HLSL は `GetDimensions` の補助関数、GLSL は `textureSize` です。 |
| `LIBERA_CONST(Name)` | 各バックエンドの定数参照（Unreal は `<Prefix><Name>`、Unity は `_<Name>`、Godot は `pc.<Name>` または `_<Name>`）に展開します。 |
| `LIBERA_COUNT(Buffer)` | バッファーの要素数（`uint`）。HLSL は `GetDimensions` 補助関数、GLSL は `uint(<buffer>.length())`。 |
| `LIBERA_SPLAT4(scalar)` | スカラーを 4 成分へ拡張（HLSL は `((float4)(scalar))`、GLSL は `vec4(scalar)`）。 |
| `LIBERA_TRANSFORM(Matrix, vec)` | `float4x4` 定数と列ベクトルの積（Unreal は `mul(vec, M)`、Unity は `mul(M, vec)`、GLSL は `(M * vec)`）。 |
| `LIBERA_DISCARD` | HLSL と GLSL フラグメントでは `discard`、GLSL 頂点ステージでは空になります。 |

### アトミック操作（`compute` プロファイルの `uint` 型 `rwBuffer` のみ）

- `LIBERA_ATOMIC_ADD(RwBuffer, index, value)`：加算前の元の値を返します。
- `LIBERA_ATOMIC_COMPARE_EXCHANGE(RwBuffer, index, compare, value)`：現在値が `compare` のときだけ `value` を書き込み、元の値を返します。
- `LIBERA_ATOMIC_OR(RwBuffer, index, value)`：ビット OR 前の元の値を返します。
- `LIBERA_ATOMIC_MIN(RwBuffer, index, value)`：符号なし最小値更新前の元の値を返します。
- `LIBERA_ATOMIC_MAX(RwBuffer, index, value)`：符号なし最大値更新前の元の値を返します。

### 型・数学関数・GLSL プレリュード

バックエンドは `float2..4`・`int2..4`・`uint2..4`・`bool2..4`・`float3x3`・`float4x4`・`lerp`・`frac`・`rsqrt`・`atan2`・`ddx`・`ddy`・`DeviceMemoryBarrier`（GLSL では `memoryBarrierBuffer`）を変換します。
GLSL の頂点シェーダーでは、`ddx`・`ddy`・`fwidth` は 0 になります。GLSL はこれらを、呼ばれない関数の中でも、フラグメントシェーダーでしか許さないためです。

さらに GLSL プレリュード（`#ifndef LIBERA_SDK_PRELUDE`）が、`saturate`（1〜4 成分）・`fmod`（float 1〜4 成分）・`asuint` / `asint` / `asfloat`（float / int / uint の 1〜4 成分）・`isfinite`（float 1〜4 成分）を HLSL と同じ意味で提供します。

### エントリーポイントのシグネチャ

- **Compute**：`void <KernelName>Main(uint3 id)`
- **Raster 頂点**：`<PassName>Varyings <PassName>VertexMain(uint vertexId)`（`o.position` と宣言した varying を設定）
- **Raster ピクセル**：`float4 <PassName>PixelMain(<PassName>Varyings varyings)`（`depthOutput: true` のときは `.x` が深度として書き込まれます）

### `.lsl` の記述例

```hlsl
struct ExampleItem
{
    float4 position;
};

LIBERA_DECLARATIONS

float4 ScaleColor(float4 c, float s)
{
    return c * LIBERA_SPLAT4(s);
}

LIBERA_KERNELS

void SimulateMain(uint3 id)
{
    uint count = LIBERA_CONST(ItemCount);
    if (id.x >= count)
    {
        return;
    }

    float4 v = LIBERA_LOAD(InputData, id.x).position;
    float2 uv = (float2(id.xy) + 0.5) / 64.0;
    float4 tex = LIBERA_SAMPLE_LEVEL(ColorMap, uv, 0.0);
    LIBERA_STORE(OutputTex, int2(id.xy), ScaleColor(tex + v, 0.5));
}
```

### ポータブル規則の検証（コンパイル前チェック）

`.lsl` 本体、プロファイルレベルの `inserts`、およびバックエンドの `imports` は生成前に検証され、違反があると生成を中断します。

1. **`[unroll]` / `[loop]` の直書き禁止**：`LIBERA_UNROLL` / `LIBERA_LOOP` を使います。
2. **テクスチャメソッドの直書き禁止**（`.SampleLevel(`・`.Sample(`・`.Load(`・`.GetDimensions(`）：`LIBERA_SAMPLE_LEVEL`・`LIBERA_SAMPLE_GRAD`・`LIBERA_LOAD`・`LIBERA_COUNT` を使います。
3. **`mul(` の直書き禁止**：行列変換は `LIBERA_TRANSFORM` を使います。
4. **`static const` 配列の禁止**：HLSL と GLSL 間で移植性がありません。
5. **`SV_*` セマンティクスおよび `gl_*` 組み込み変数の禁止**：バックエンドのエントリーポイント側で扱います。
6. **`#pragma` の禁止**：バックエンド出力側で扱います。
7. **`any(` / `all(` 内のベクトル比較禁止**：スカラー成分ごとに比較してください。
8. **符号なし `switch` の `case` に `u` を付ける**：Godot は `int` から `uint` へ暗黙変換しないため、`case 0u:` のように書きます。
9. **`clip(` / `discard` の直書き禁止**：`LIBERA_DISCARD` を使います。
10. **GLSL / Godot 予約語の禁止**：`input`, `output`, `sample`, `filter`, `common`, `partition`, `active`, `half`, `fixed`, `superp`, `union`, `enum`, `typedef`, `template`, `this`, `goto`, `inline`, `noinline`, `public`, `extern`, `external`, `interface`, `long`, `short`, `unsigned`, `cast`, `sizeof`, `namespace`, `using`, `precise`, `smooth`, `flat`, `varying`, `attribute`, `coherent`, `volatile`, `restrict`, `resource`, `buffer`, `shared`, `subroutine`, `patch`, `centroid`, `noperspective`, `invariant`, `lowp`, `mediump`, `highp`, `precision`, `uniform`, `layout`, `instance`, `global`, `hint_*`, `source_color`, `render_mode`, `shader_type`。
11. **HLSL 予約語の禁止**：`point`, `line`, `lineadj`, `triangle`, `triangleadj`, `vector`, `matrix`, `string`, `technique`, `pass`, `register`, `packoffset`, `groupshared`, `snorm`, `unorm`, `nointerpolation`, `linear`.
12. **`struct` メンバーの複数同時宣言禁止**：`float4 a, b;` ではなく 1 行に 1 メンバーずつ書きます（Godot シェーダー言語の制約）。

## バックエンド・マニフェスト・CLI・検証

- **生成出力とマニフェスト**：標準バックエンド（`unreal`・`unity`・`godot`）は、生成ファイルとともに `LiberaShaders.manifest.json`（`schemaVersion`・`sdkVersion`・`shaderAbi`・`backend`、および各シェーダーの `module`・`moduleVersion`・`profile`・`path`・`sources`・`bindings`）を書き出します。
- **Godot の 2 ファイル分割**：Godot 出力は、`extern const char* const kLb<Symbol>;` を宣言する `.h` と、本文の生文字列リテラルを持つ同名の `.cpp`（マニフェストの `sources` に列挙）の 2 ファイルに分かれます。
- **生成と鮮度チェック**：

```sh
dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders
dotnet run --project Converter/Cli/LiberaFx.Converter.csproj -c Release -- shaders --verify
```

- **コンパイラ検証**：
  - `--shader-sdk`：ポータブル規則、生成の決定性、マニフェストの鮮度、`SDK/compatibility.json` の `shaderAbi` 一致を検査し、Unreal / Unity の全 HLSL 出力を DXC（`cs_6_0`・`vs_6_0`・`ps_6_0`、HLSL 2018 / 2021）でコンパイルします。
  - `--shader-sdk-godot <godot.exe>`：Godot の Vulkan `RenderingDevice` と `Shader` コンパイラで全 GLSL / `.gdshader` 出力をコンパイルします。
