---
title: マテリアルパラメーター
---

[ホーム](index.md) · [Render Graph](render-graph.md) · [CPU パーティクル](cpu-particles.md) · [GPU パーティクル](gpu-particles.md) · [エンジン連携](engine-integration.md)

# マテリアルパラメーター

> **対象：** エフェクトアーティスト・テクニカルアーティスト向け — エンジンで作ったマテリアルから、光の色や溶ける量など、パーティクルごとの値を読みます。

Unreal、Unity、Godot のマテリアルは、**マテリアルパラメーター**を名前で読めます。
1 つのパラメーターは 4 つの数値（x、y、z、w）で、LIBERA FX がパーティクルごとに渡します。
使っているエフェクトも 1 つのマテリアルを共有するので、エンジンは描画をまとめられます。
グラフで動かす Engine Material のパラメーターでも同じことができますが、その場合は
エフェクトごとにマテリアルができ、描画はまとまりません。

一覧は 2 つあります。

- **LIBERA FX のもの**（`libera.params/…`）：パーティクルの色、スプライトアニメーション、
  パーティクルの経過時間・寿命・乱数です。
- **プロジェクトのもの**（`<owner>.params/…`）：自分で名前を付ける値です。最大 32 個です。

**設定 ▸ プロジェクト ▸ マテリアルパラメーター** に両方が出ます。名前のコピーボタン、意味、x・y・z・w の
中身が付いています。**Engine Material** ノードを選ぶと、Inspector にも同じ一覧が出ます。

## パラメーターに名前を付ける {#project-list}

1. **設定 ▸ プロジェクト ▸ マテリアルパラメーター** を開きます。
2. プロジェクトの **owner** を入力します（小文字。たとえば `studio`）。すべての名前の
   最初の部分になり、パラメーターが 1 つでもできると変えられません。
3. 名前（たとえば `Glow`）、意味、x・y・z・w の中身、既定値を入力して、**追加** を押します。

一覧は[プロジェクト設定ファイル](workspace-tour.md)に入るので、同じファイルを使う人には
同じ名前が見えます。一覧は増えるだけです。項目の場所は変わりません。**使用終了** にすると
使われなくなりますが、その場所がほかのパラメーターに渡ることはありません。

## エフェクトから渡す {#pass}

1. スプライトレンダラーかモデルレンダラーの Render Graph を開き、**Render Output** を選びます。
2. Inspector の **マテリアルパラメーター** で、**マテリアルに渡す** にチェックを付けます。
   パラメーターが入力ピンになります。
3. Float4 の値をつなぎます（たとえば **Render Particle Custom** から）。つながないピンは既定値です。

スプライトレンダラーは、LIBERA FX のパラメーターをいつも渡します。モデルレンダラーは色を
いつも渡し、`libera.params/ParticleTime` はチェックを付けると渡します。いつも渡すもののほかに、
1 つのレンダラーが渡せるのは 10 個までです。

| レンダラー（CPU と GPU） | マテリアルパラメーター |
|---|---|
| スプライト、モデル | 渡せます |
| メタボール、リボン、デカール | 渡せません。パーティクルごとの値を運ぶ場所がないためです。メタボールの面とリボンは、たくさんのパーティクルで 1 つの形を作ります。デカールは、エンジンがインスタンスのデータなしで描きます。マテリアルには既定値が出ます。 |

## エンジンで読む {#read}

エンジンには、プロジェクトの名前を書いたシェーダーファイルが要ります。一覧を変えるたびに、
コンバーターの [`parameters` コマンド](batch-conversion.md#material-parameters)で書き出します。

```powershell
.\LiberaFxConverter.exe parameters --project "C:\FX\project.lfxsettings" `
    --plugin unity --outdir "C:\Game\Assets\LiberaFxProject\Params"
```

プラグインがマテリアルを書き換えることはありません。名前や番号がファイルと合わない
パッケージは、エディターでは受け付けず、メッセージにその名前が出ます。

### Unreal {#unreal}

ファイルを `<Project>/LiberaFx/Shaders` に書き出します。マテリアルに **Libera Parameter**
ノード（カテゴリー *LIBERA FX*）を置き、一覧から名前を選びます。出力は、値の全体と x、y、z、w です。
マテリアルの **Used with Instanced Static Meshes** をオンにします。

**Custom** ノードでは、Libera Parameter ノードを入力につなぎます。インクルードファイル
`/LiberaProject/<owner>.ush` には、チャンネルの番号と既定値があります。

### Unity {#unity}

ファイルを、プロジェクトの中のフォルダーに書き出します（たとえば
`Assets/LiberaFxProject/Params`）。

**Shader Graph**（CPU モデル）：サブグラフ **`<owner>Parameter`** を置き、一覧から名前を選びます。
プロジェクトの一覧がないときは、**LiberaParameter**（*Create Node › LIBERA FX*）を使います。
一覧からなくなった名前は、マゼンタになります。スプライトと GPU モデルには、Shader Graph が
書き出せない procedural instancing のシェーダーが要るので、テキストのシェーダーを使います。

**テキストのシェーダー**（すべてのレンダラー）：

```hlsl
#pragma target 4.5
#include "UnityCG.cginc"
#include "Assets/LiberaFxProject/Params/studio.hlsl"
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; nointerpolation float4 glow : TEXCOORD0; };
v2f vert(appdata v)
{
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    o.glow = LIBERA_PARAMETER(studio, Glow, v.liberaRow);
    return o;
}
float4 frag(v2f i) : SV_Target { return float4(i.glow.rgb * i.glow.w, 1); }
```

スプライトと GPU モデルでは、その前に `LiberaSprite.hlsl` か `LiberaGpuModel.hlsl` を
インクルードします（[エンジン連携](engine-integration.md)）。LIBERA FX の名前を使うときは、
`Runtime/LiberaParams/Parameters.hlsl` をインクルードして
`LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow)` と書きます。CPU モデルは、このために
メッシュの UV チャンネル 6 を使います。ほかのパラメーターを渡さないエフェクトで、モデルの
`libera.params/Color` を読むには、シェーダーに `_LiberaReadsParameters` という隠した Float
プロパティを付けます。もともと UV チャンネル 6 を持つモデルは、パーティクルを
1 つずつ描き、統計にその理由が出ます。

### Godot {#godot}

ファイルを `res://liberafx/params` に書き出します。

**Visual Shader**：*Vertex* の段階に **Libera Parameter** ノード（分類 *LIBERA FX*）を置き、一覧から名前を選びます。
値は varying で *Fragment* の段階へ渡します。

**テキストのシェーダー**：

```glsl
shader_type spatial;
#include "res://liberafx/params/studio.gdshaderinc"
varying flat vec4 glow;
void vertex() { glow = LIBERA_PARAMETER(studio_Glow); }
void fragment() { ALBEDO = glow.rgb * glow.w; }
```

LIBERA FX の名前は、`LIBERA_PARAMETER(libera_ParticleTime)` と書きます。
プロジェクトの一覧がないときは、代わりに `res://addons/liberafx/shaders/params/parameters.gdshaderinc` をインクルードします。

## 向き・位置・長さ {#space}

マテリアルには、グラフが計算した数値がそのまま届きます。X が右、Y が上、Z が前、単位はメートルで、
位置はエフェクトの原点から数えた値です。色や量ならこのままで正しい値です。
場所や向きを表す値は、マテリアルの中で直します。

| 値 `p` の中身 | Unreal | Unity | Godot |
|---|---|---|---|
| 向き | `float3(p.z, p.x, p.y)` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| 速度のような、長さのある向き | `float3(p.z, p.x, p.y) * 100` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| 長さ | `p.x * 100` | `p.x` | `p.x` |

直した値は、エンジンのワールドの軸に沿っています。グラフで動かす Engine Material の
パラメーターも同じです。

- **位置は渡さないでください。** マテリアルはエフェクトの原点を知りません。代わりに、
  パーティクルからその場所までのベクトルを渡し、マテリアルでパーティクルの位置に足します。
- **Godot：** `fragment()` の `NORMAL` と `VERTEX` は、カメラから見た値です。先に向きを
  `(VIEW_MATRIX * vec4(direction, 0.0)).xyz` で合わせます。
- **Unity HDRP：** Position ノードの *World* は、カメラから数えた値です。エンジンのワールドは
  *Absolute World* です。

## 値がおかしいとき {#troubleshooting}

- **Unreal や Godot で向きが違う、Unreal で長さが 100 分の 1 になる：** マテリアルの中で値を
  直します。[向き・位置・長さ](#space)を見てください。

- **どのパーティクルも既定値になる：** レンダラーがそのパラメーターを渡していません。Render Output で
  チェックを付けて、エフェクトをもう一度書き出します。
- **エフェクトが受け付けられず、名前がファイルにないと出る：** シェーダーファイルを書き出したあとに、
  一覧が変わっています。`parameters` コマンドをもう一度実行します。
- **描画がまとまらない：** 統計の **Unmerged** の行に、まとまらないマテリアルとその理由が出ます。

## AI クライアント向け

`libera_material_parameters` は、両方の一覧（`parameters` と `libera`）を返し、追加と使用終了もします。
値を渡すには、レンダラーの Render Output の `materialParameters` に完全な名前をカンマ区切りで入れ、
ピン `param_<Name>` または `libera_<Name>` をつなぎます。
