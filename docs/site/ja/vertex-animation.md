---
title: Vertex Animation
---

[ホーム](index.md) · [Render Graph](render-graph.md) · [CPU Particle](cpu-particles.md) · [Direct Draw](direct-draw.md)

# Vertex Animation

> **対象:** エフェクトアーティスト・デザイナー — なびく旗やこわれる箱のように、自分で動くモデルを使います。

**頂点アニメーション**は、モデルとその動きをひとまとめにしたものです。両方を 3D ツールで作り、アニメーション付きの `.glb` 1 つに保存します。エディタがファイルを 1 回読み、全フレームをプロジェクトに保存します。ゲームではフレームをテクスチャに入れ、GPU が読みます。シミュレーションはせず、ボーンもありません。100 個並べても、それぞれ違う瞬間を再生できます。

`Assets/Samples/CpuButterflies.lfxproj` を開いて再生してください。10 匹のチョウが 1 つのモデルを使います。羽と体の動きはファイルが持ち、空中の通り道は Update が作ります。時計は 1 匹ずつ別なので、動きはそろいません。Update の Clock ブロックにある **Speed** で、全体の速さが変わります。1 が本物のチョウの速さです。

## 描けるエンジン

Unreal は、エンジンのレンダラーが Deferred のときに描きます（Forward と Mobile はまだ試していません）。Unity は URP と Built-in の両方で（コンピュートシェーダーが使える機器）、Godot は 3 つあるエンジンのレンダラーすべてで描きます。一覧は[エンジンごとの違い](engine-differences.md)にあります。

## 作り方

1. **頂点アニメーション** ノードを追加します。
2. 選んで **ファイルを選ぶ…** を押し、アニメーション付きの `.glb` を選びます。カードに動きの途中の絵が出ます。
3. ノードを **CPU Model Renderer** か **GPU Model Renderer**、または Model Renderer を持つ **Direct Draw** の **Model** 入力につなぎます。
4. 色を付けるには、[Procedural Material](procedural-resources.md) を **Material** につなぎます。ファイルの UV・法線・頂点カラーを使えます。頂点カラーには、マテリアルの単色も入っています。つながなければ単色で描きます。

読み込むのは、ファイルのすべてのメッシュ、ノードの移動・回転・大きさ、ボーン（スキン）、シェイプキー（モーフターゲット）です。ボーンは、コマを作るときだけ使います。テクスチャには全頂点の位置が入るので、ゲームではスケルトンは要りません。マテリアルは単色だけを読み、頂点の色にします。テクスチャは読みません。`.glb` には軸と単位が決まっているので、設定は要りません。

## 設定

| 設定 | 内容 |
| --- | --- |
| **アニメーション** | ファイルに複数あるとき、どれを再生するか。 |
| **ループ** | *ファイルのとおり*：最後が最初と同じ形ならループします。*する*・*しない*：自分で決めます。 剣の一振りのように、1 回だけの動きでも最初と同じ形で終わることがあります。1 回だけ再生するには *しない* にします。 |
| **開始** | ループのとき。*そろえる*：全部が最初のフレームから始まります。*ばらばら*：粒子ごとに違う位置から始まります。 |
| **1 秒のフレーム数** | 1 秒に何フレーム保存するか。最初は 30 です。ゲームではフレームの間を補うので、ゆっくりした動きなら少なくできます。剣の一振りは約 0.1 秒で、30 では 3 フレームしかないので、60 にします。フレームが 2 倍になると、メモリーも 2 倍要ります。 |

別のツールで保存し直したら **読み直す** を押します。状態の行に、フレーム数、メートルでの大きさ、テクスチャのメモリーが出ます。一度読めばファイルは要りません。ゲームにも別の PC にも不要です。

## いつ動くか

そのままなら、ファイルの速さで再生します。粒子は自分の経過時間、Direct Draw はエフェクトの時間を使います。ループはくり返し、ループしないものは最後のフレームで止まります。

**自分で決めるには**、Model Renderer の **Render Graph** を開きます。Model が頂点アニメーションの間、**描画出力**（Render Output）に入力 **アニメーション** があります。0（最初のフレーム）から 1（最後のフレーム）の値をつなぐと、モデルはその値だけで動きます。たとえば次のように使います。

* 粒子の一生に合わせて箱がこわれる：**描画パーティクル**（Render Particle）の **正規化経過時間**。
* プレイヤーが近づくと花が開く：0〜1 の[入力プロパティ](game-io.md)。
* ゆっくり動き始める：経過時間をカーブに通す。

ループのときは、1 は最初のフレームと同じです。

## コスト

* **メモリー**：部品が移動・回転するだけのモデル（こわれる箱）は、部品ごと・フレームごとに少しの数だけです。形が曲がるモデル（旗、シェイプキー）は、頂点ごと・フレームごとに保存します。1,000 頂点・60 フレームで約 0.5 MB です。
* **描画**：動かないモデルと同じで、頂点ごとにテクスチャを数回読む分だけ増えます。たくさん出すときは **GPU Particle** を使うと、置き場所と動きの進み具合の計算もグラフィックカードが受け持ちます。
* 大きさの上限は[制限とコスト](limits-and-costs.md)にあります。

## ほかのツールが作ったテクスチャを読む {#textures}

3D ツールによっては、動きをモデルと**頂点アニメーションテクスチャ**（VAT）に書き出します。このノードはそれも読めます。**ファイルを選ぶ…** を押し、`.glb` と 1〜2 枚の `.exr` をまとめて選びます。エディターが自分のフレームに直すので、その先はアニメーション付きの `.glb` と同じです。3 つのエンジン、ループ、色、エディターの絵がそのまま使えます。

| 設定 | 内容 |
| --- | --- |
| **位置（.exr）** | フレームごとの各頂点の位置、または元の位置からの動き。 |
| **法線または回転（.exr）** | 2 枚目のテクスチャ。法線がなければ三角形から計算します。 |
| **テクスチャの動き方** | *全頂点*：旗やキャラクター。*動く部品*：壊れる箱など。2 枚目には回転が入ります。 |
| **テクスチャのフレーム数** | テクスチャの最後の行が空のとき、フレームの数。0 なら全部です。 |
| **最小の値**・**最大の値** | 値を 0〜1 に縮めて書き出すツールのときだけ。どちらもツールの画面か、テクスチャの横のファイルに出ています。 |
| **テクスチャの並び** | *auto* なら自動で見つけます。見つけた並びは状態の行に出ます。例：`offsets; above; -x,z,y; 0.01; xyzw; forward` |

**並びは試して見つけます。** 位置か動きか、メートルかセンチメートルか、軸の向きは、ツールごとに違います。間違った並びではモデルが裂けるので、裂け方を測れば分かります。法線のない平らな布のように**決めきれない**ときは、カードがそう伝えます。絵を見て、違っていたら正しい並びを**テクスチャの並び**に書いてください。

| 部分 | 値 |
| --- | --- |
| テクセルの中身 | `offsets`（元の位置からの動き）か `places`（位置） |
| 最初のフレームの場所 | `above`（上）か `below`（下）。逆再生になるときはここを変えます。 |
| 軸 | エフェクトの x、y、z にあたるテクスチャの軸：`x,y,z`、`-x,z,y` など |
| 単位（メートル） | `100`、`1`、`0.01`、`0.001` |
| 回転 | `xyzw` か `wxyz`、続けて `forward` か `back` |

**ファイルの条件**

* モデルは、動く前の形の `.glb`。**2 つ目の UV** が各頂点のテクセルを指します。UV がないときは、テクスチャの横幅が頂点の数と同じで、並びもファイルと同じなら読めます。ファイルに骨があっても、動きはテクスチャから取ります。
* テクスチャは、16 ビットか 32 ビットの小数の `.exr`。スキャンラインで、圧縮はなし、RLE、ZIPS、ZIP、PIZ のどれか。どれも値が変わりません。`.png` は段階が粗すぎます。
* 最小と最大の値は、横のファイルからは読みません。手で入れてください。
* 三角形がフレームごとに変わる液体は読めません。

*エンジンが書いた画像と、モデリングソフトの書き出し 2 つで試しました。壊れる物と、歩くキャラクターで、どちらも全頂点が動きます。2 枚目のテクスチャの法線と、回転する部品は、私たちのテストが作ったファイルでしか試していません。最初の 1 つは、元のツールの動きと見比べてください。*

## テクスチャを Engine Material で動かす {#engine-material}

頂点をエンジンのマテリアルで動かすこともできます。3D ツールがそのエンジン用に作ったマテリアルなどです。LIBERA FX は粒子ごとの時間を渡します。

| | **Vertex Animation** ノードを使う | テクスチャと **Engine Material** を使う |
| --- | --- | --- |
| 手元にあるもの | アニメーション付きの `.glb`、または `.glb` と `.exr` | モデル、テクスチャ、再生するマテリアル |
| 別のエンジン | 何もしなくてよい | 両方を読み込み直し、マテリアルも作り直す |
| 色 | [Procedural Material](procedural-resources.md) | 自分のマテリアル。エンジンのライトも使える |
| 三角形が変わる液体 | 使えない | マテリアルが対応していれば使える |
| エディタのプレビュー | 動く | 動かない。エンジンで確かめる |

**エフェクトの側**

1. **Engine Model** と **Engine Material** を、**CPU Model Renderer** か **GPU Model Renderer** につなぎます。
2. その **Render Graph** を開き、**Render Output** を選んで、**Material parameters** の `libera.params/ParticleTime` にチェックを入れます（[Material Parameters](material-parameters.md#pass)）。経過秒数、経過時間 ÷ 寿命、寿命、粒子ごとに変わらない乱数の 4 つが入っています。
3. マテリアルで、そこから動きの位置（0〜1）を作ります。

| 粒子の再生のしかた | 位置 |
| --- | --- |
| 一生に 1 回 | `経過時間 ÷ 寿命` |
| ループ。始まりは粒子ごとにばらばら | `（経過時間 ÷ 寿命 + 乱数）の小数部分` |
| ファイルの速さ | `（経過秒数 × 1 秒のフレーム数 ÷ フレーム数）の小数部分` |
| グラフで決める | [プロジェクトのパラメーター](material-parameters.md#project-list)に値をつなぐ |

**モデルとテクスチャ**

* 下の例は、横に頂点、縦にフレームが並ぶテクスチャを読みます。1 つのテクセルには、頂点が元の位置からどれだけ動くかが、モデル自身の軸とエンジンの単位で入っています。モデルの 2 つ目の UV には、その頂点の列の中央が入っています。並べ方はツールごとに違います。テクスチャを読む部分は手元のマテリアルのまま使い、時間の出どころだけを変えてください。
* テクスチャは、圧縮なし、sRGB なし、ミップなし、フィルターなしで読み込みます。どれか 1 つでも残っていると、モデルが裂けます。
* モデルを囲む箱は、動く前の形の大きさです。動いて箱から出ると、画面の端で消えることがあります。下の方法で箱を大きくしてください。

**Unreal。** **Custom** ノードに次を書きます。

```hlsl
// Inputs: Movement (Texture Object), Column (TexCoord 1), Time (Libera Parameter). Output: float3
const float frames = 8;
float place = frac(Time.y + Time.w);
float frame = place * frames, first = floor(frame);
float3 a = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (first + 0.5) / frames), 0).xyz;
float3 b = Texture2DSampleLevel(Movement, MovementSampler, float2(Column.x, (fmod(first + 1, frames) + 0.5) / frames), 0).xyz;
return lerp(a, b, frame - first);
```

それを **Transform Vector**（*Instance & Particle Space* から *World Space*）につなぎ、その先を **World Position Offset** につなぎます。これで、動きも粒子と一緒に回り、大きさも変わります。マテリアルの **Used with Instanced Static Meshes** をオンにします。メッシュでは **Use Full Precision UVs** をオンにし、**Positive Bounds Extension** と **Negative Bounds Extension** で箱を大きくします。

**Unity。** CPU Particle の場合です（Built-in パイプライン）。

```hlsl
#include "UnityCG.cginc"
#include "<LIBERA FX>/Runtime/LiberaParams/Parameters.hlsl"
#include "<LIBERA FX>/Runtime/LiberaParams/ModelSpace.hlsl"
sampler2D _Movement;
float _Frames;
struct appdata { float4 vertex : POSITION; float2 column : TEXCOORD1; float4 liberaRow : TEXCOORD6; };
struct v2f { float4 position : SV_POSITION; };
v2f vert(appdata v)
{
    v2f o;
    float4 time = LIBERA_PARAMETER(libera, ParticleTime, v.liberaRow);
    float place = frac(time.y + time.w);
    float frame = place * _Frames, first = floor(frame);
    float3 a = tex2Dlod(_Movement, float4(v.column.x, (first + 0.5) / _Frames, 0, 0)).xyz;
    float3 b = tex2Dlod(_Movement, float4(v.column.x, (fmod(first + 1, _Frames) + 0.5) / _Frames, 0, 0)).xyz;
    float3 position = LiberaModelPosition(v.vertex.xyz, v.liberaRow) + lerp(a, b, frame - first);
    o.position = UnityObjectToClipPos(float4(LiberaModelToObjectPosition(position, v.liberaRow), 1));
    return o;
}
```

GPU Particle では、[エンジンへの組み込み](engine-integration.md)のとおり `LiberaGpuModel.hlsl` もインクルードし、最初に `UNITY_SETUP_INSTANCE_ID(v)` を呼びます。Shader Graph では、[モデルの中の位置](material-parameters.md#model-space)のサブグラフで、CPU Particle に同じことができます。箱は、*Auto* の Bounds に余白を付けるか、*Fixed* を使います。

**Godot。**

```glsl
shader_type spatial;
#include "res://addons/liberafx/shaders/params/parameters.gdshaderinc"
uniform sampler2D movement : filter_nearest;
uniform float frames = 8.0;
void vertex() {
	vec4 time = LIBERA_PARAMETER(libera_ParticleTime);
	float place = fract(time.y + time.w);
	float frame = place * frames;
	float first = floor(frame);
	vec3 a = textureLod(movement, vec2(UV2.x, (first + 0.5) / frames), 0.0).xyz;
	vec3 b = textureLod(movement, vec2(UV2.x, (mod(first + 1.0, frames) + 0.5) / frames), 0.0).xyz;
	VERTEX += mix(a, b, frame - first);
}
```

箱は、メッシュの **Custom AABB** を設定するか、*Auto* の Bounds に余白を付けます。

*テストでは、小さな布をこの方法で 3 つのエンジンで再生しています。回して大きさを変えた CPU Particle と GPU Particle で、再生の位置は粒子ごとに別です。Unreal は Deferred、Unity は Built-in、Godot は 3 つのレンダラーで確かめました。Godot の Compatibility に GPU Particle はありません。2 枚目のテクスチャから読む法線と、回転する部品は試していません。*

## まだできないこと

* このノードのモデルは、**Engine Material** では動きません。動かす処理が LIBERA FX の作るシェーダーにあるからです。Procedural Material を使うか、[自分のテクスチャ](#engine-material)を使います。

AI アシスタントはツール `libera_vertex_animation` を使います（[MCP ガイド](mcp-guide.md)）。
