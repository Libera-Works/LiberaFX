---
title: Material Parameters
---

[ホーム](index.md) · [Render Graph](render-graph.md) · [Particles](cpu-particles.md) · [Particles on the GPU](gpu-particles.md) · [エンジン連携](engine-integration.md)

# Material Parameters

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

1. スプライトレンダラーかモデルレンダラーの Render Graph を開き、**描画出力**（Render Output）を選びます。
2. Inspector の **マテリアルパラメーター** で、**マテリアルに渡す** にチェックを付けます。
   パラメーターが入力ピンになります。
3. Float4 の値をつなぎます（たとえば **描画パーティクルのカスタム属性**（Render Particle Custom）から）。つながないピンは既定値です。

動きをテクスチャから再生するマテリアルに要るのは、`libera.params/ParticleTime` だけです。
[すでにあるテクスチャを使う](vertex-animation.md#engine-material)を見てください。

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
インクルードします（[エンジン連携](engine-integration.md)）。

**スプライトのシェーダーには、Properties にもう 1 行必要です。** ないと、スプライトに色・フリップブック・
パラメーターが付かず、ログにシェーダーの名前が出ます。

```hlsl
Properties { [HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1 }
```

LIBERA FX の名前を使うときは、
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

## World Offset と World Direction {#world}

LIBERA FX の一覧にある次の 2 つは、エンジンのワールドに合わせた値で届きます。Engine Material を使う
すべての Sprite Renderer と Model Renderer で使えます。

| 名前 | Render Graph で渡す値 | マテリアルに届く値 |
|---|---|---|
| `libera.params/WorldOffset` | 移動量。メートル、X が右、Y が上、Z が前 | エンジンの軸と単位 |
| `libera.params/WorldDirection` | 同じ軸での向き | エンジンの軸。長さはそのまま |

ほかのパラメーターと同じように **描画出力** でチェックを入れ、ピンに接続します。World Offset は
形を曲げるための値です。高さやノイズなど、頂点ごとの重みを掛けてから頂点に足します。重みがないと
パーティクル全体が動くだけで、それは Position でできます。

| | 読む方法 | 足す場所 |
|---|---|---|
| Unreal | **Libera Parameter** ノード | **World Position Offset** |
| Unity（Shader Graph） | サブグラフ **LiberaParameter** | *Absolute World* の位置に足し、**Transform** で *Object* に戻して頂点の **Position** へ |
| Unity（テキストのシェーダー） | `LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz` | 頂点ステージのワールド位置 |
| Godot | `LIBERA_PARAMETER(libera_WorldOffset).xyz` | `vertex()` で `VERTEX += inverse(mat3(MODEL_MATRIX)) * offset;` |

- **パーティクルからある場所までの移動量**は、その場所からパーティクルの Position を引いた値です。
  マテリアルでは、パーティクル自身の位置に足します。
- **エフェクト自身の回転と拡大は加わりません。** 必要なら、グラフで Owner Matrix か Draw Matrix を使います。
- **範囲（Bounds）：** *Auto* の範囲は、いちばん長い World Offset の分だけ広がります。重みは 1 以下に
  してください。*Fixed* の範囲（すべての GPU レンダラー）では、収まる大きさの箱を自分で指定します。
- **Unreal で、パーティクルが遠くまで散らばるとき：** Unreal はふつう、画面の外のパーティクルを 1 つずつ
  省きます。World Offset で頂点が動く描画ではそれができず、レンダラーの全部を描くか、全部を省くかになります。
  全体を囲む箱が少しでも画面に入っていると、すべてのパーティクルの頂点を処理します。
  近くに集まったパーティクルは、もともと一緒に画面に入るので変わりません。広い範囲に多くのパーティクルを散らすときは、
  小さいエフェクトに分けてそれぞれの箱を持たせるか、World Offset を使わないレンダラーにしてください。
- **Unity の GPU モデルの影**は、使っているシェーダーの `ShadowCaster` パスが描きます。そこでも同じように
  足してください。足さないと、影だけが元の場所に残ります。

```hlsl
// 通常のパスと ShadowCaster パスの両方で、UNITY_SETUP_INSTANCE_ID(v) の後に書きます。
float3 world = mul(unity_ObjectToWorld, float4(v.vertex.xyz, 1)).xyz;
world += LIBERA_PARAMETER(libera, WorldOffset, v.liberaRow).xyz * weight;
float4 position = UnityWorldToClipPos(world); // ShadowCaster では UnityApplyLinearShadowBias(position)
```

## モデルの中の位置（Unity） {#model-space}

モデルの下から上へのグラデーション、溶ける表現、曲げる表現には、**モデルの中での位置**が要ります。
Unreal、Godot と、Unity の GPU パーティクルでは、マテリアルがいつもの方法で読めます。CPU パーティクルと
Direct Draw では、Unity には、すべてのコピーをまとめた 1 つのメッシュが、ワールドに置かれた形で渡ります。
そこでは Unity の *Object* 空間がワールドになり、パーティクルの回転・大きさ・位置が分かりません。
原点にあって、回転も拡大もしていないパーティクル 1 つでは、正しく見えます。

LIBERA FX がマテリアルを書き換えることはないので、マテリアルの側で読みます。モデルがどの方法で
描かれても、同じ答えになります。

1. シェーダーに `_LiberaReadsParameters` という隠した Float プロパティを付けます。テキストのシェーダーでは
   `[HideInInspector] _LiberaReadsParameters("", Float) = 1`、Shader Graph では *Reference* をこの名前にした
   Float プロパティです。マテリアルパラメーターを渡すエフェクトでは、なくても動きます。
   足りないときは、エディターの Console に出ます。
2. サブグラフか関数を使います。

| Shader Graph（*Create Node › LIBERA FX*） | テキストのシェーダー | 得られる値 |
|---|---|---|
| **LiberaModelSpace** | `LiberaModelPosition`、`LiberaModelNormal` | モデルの中での位置と法線 |
| **LiberaModelToObject** | `LiberaModelToObjectPosition`、`LiberaModelToObjectNormal` | 逆向き。頂点の **Position** と **Normal** に渡す値 |
| | `LiberaModelToWorld(v.liberaRow)` | パーティクルの変換（`float4x4`） |

```hlsl
#include "UnityCG.cginc"
#include "<LIBERA FX>/Runtime/LiberaParams/ModelSpace.hlsl"
struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; float height : TEXCOORD0; };
v2f vert(appdata v)
{
    v2f o;
    float3 place = LiberaModelPosition(v.vertex.xyz, v.liberaRow);
    o.height = place.y;     // モデルの下から上へ
    place.x += 0.3;         // モデル自身の X 軸の向きへ
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(place, v.liberaRow), 1));
    return o;
}
```

GPU モデルでは、その前に `LiberaGpuModel.hlsl` をインクルードし、関数は `UNITY_SETUP_INSTANCE_ID(v)` の
あとに呼びます。動かした頂点は、描画の範囲からはみ出すことがあります。*Auto* の範囲に余白を足すか、
*Fixed* の範囲を使います。

## UV：どのエンジンでも同じこと {#uv}

UV、流れ、速さはただの数値で、変換されません。LIBERA FX のマテリアル、テクスチャ、形状、リボンは、
どのエンジンでも次の決まりに従います。

| | 決まり |
|---|---|
| 絵の U と V | (0, 0) が絵の左上。U は右へ、V は**下**へ増える |
| スプライト | 絵は正しい向き。V は下へ増える |
| LIBERA FX で作った形状（Plane、Box など） | V は**下**が 0 で、上へ増える。絵は上下が逆になる |
| こちらを向いたリボン | V は進む向きの**左**へ増える。右へ進むリボンでは上へ増える |
| (0, 1) の流れやオフセット | どの場所でも V が増えるので、絵は V = 0 の側へ動く。スプライトでは**上**、形状では**下** |
| UV の正の回転 | スプライトでは読む場所が**時計回り**に回るので、絵は逆に回る |
| 速さ 1 | 1 秒に UV で 1。板の大きさには関係しない |
| Procedural Texture | 同じ UV には同じピクセル |
| Normal Map | 赤が U = 1 の側、緑が V = 1 の側（**Flip Y** = 0） |

自分の Engine Material では、UV と画像はエンジンの決まりになります。直すのは次の場合です。

| 自分のマテリアルで使うもの | Unreal | Unity | Godot |
|---|---|---|---|
| LIBERA FX の流れ・オフセット・回転を、スプライトや読み込んだモデルに使う | そのまま | `float2(uv.x, 1 - uv.y)` を使う | そのまま |
| エンジンの画像を、スプライトや読み込んだモデルに貼る | そのまま | そのまま | そのまま |
| エンジンの画像を、右へ進むリボンに貼る | `1 - V` を使う（使わないと上下が逆） | そのまま | `1.0 - UV.y` を使う（使わないと上下が逆） |

Procedural Material で見せる流体の絵は、LIBERA FX の絵と同じ決まりに従います。どのエンジンでも、スプライトでは
正しい向き、右へ進むリボンでは上下が逆になります。リボンでは `1 - V` の位置を読んでください。

*2 つ目の表は、テストが画像で確かめています。Unity はスプライト、モデル、リボン、Unreal と Godot は
スプライトとリボンです。Unreal と Godot のインポートしたモデルの行は、コードを読んで書いたものです。*

Procedural Texture とその Normal Map は Procedural Material に接続するもので、Engine Material には
接続できません。そのため、直すことはありません。

## そのほかの向き・位置・長さ {#space}

ワールドの向きや移動量には、まず [World Offset か World Direction](#world) を使ってください。それ以外の
パラメーターは、グラフが計算した数値がそのまま届きます。X が右、Y が上、Z が前、単位はメートルで、
位置はエフェクトの原点から数えた値です。色や量ならこのままで正しい値です。
3 つ目のワールドの値を自分のパラメーターで渡すときは、マテリアルの中で直します。

| 値 `p` の中身 | Unreal | Unity | Godot |
|---|---|---|---|
| 向き | `float3(p.z, p.x, p.y)` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| 速度のような、長さのある向き | `float3(p.z, p.x, p.y) * 100` | `p.xyz` | `vec3(p.x, p.y, -p.z)` |
| 長さ | `p.x * 100` | `p.x` | `p.x` |

直した値は、エンジンのワールドの軸に沿っています。グラフで動かす Engine Material の
パラメーターも同じです。

- **位置は渡さないでください。** マテリアルはエフェクトの原点を知りません。代わりに、
  パーティクルからその場所までの移動量を World Offset で渡します。
- **Godot：** `fragment()` の `NORMAL` と `VERTEX` は、カメラから見た値です。先に向きを
  `(VIEW_MATRIX * vec4(direction, 0.0)).xyz` で合わせます。

## 値がおかしいとき {#troubleshooting}

- **Unreal や Godot で向きが違う、Unreal で長さが 100 分の 1 になる：** [World Offset か
  World Direction](#world) で渡すか、[マテリアルの中で直します](#space)。
- **Unity で絵の上下が逆、または流れる向きが逆：** [UV](#uv) を見てください。
- **Unity でグラデーションや曲げが、パーティクルの回転と大きさに合わない：** [モデルの中の位置](#model-space) を
  見てください。

- **どのパーティクルも既定値になる：** レンダラーがそのパラメーターを渡していません。Render Output で
  チェックを付けて、エフェクトをもう一度書き出します。
- **エフェクトが受け付けられず、名前がファイルにないと出る：** シェーダーファイルを書き出したあとに、
  一覧が変わっています。`parameters` コマンドをもう一度実行します。
- **描画がまとまらない：** 統計の **Unmerged** の行に、まとまらないマテリアルとその理由が出ます。

## AI クライアント向け

`libera_material_parameters` は、両方の一覧（`parameters` と `libera`）を返し、追加と使用終了もします。
値を渡すには、レンダラーの Render Output の `materialParameters` に完全な名前をカンマ区切りで入れ、
ピン `param_<Name>` または `libera_<Name>` をつなぎます。
