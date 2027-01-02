---
title: Decal
---

[ホーム](index.md) · [エディタリファレンス](editor-reference.md)

# Decal

> **対象:** エフェクトアーティスト・デザイナー — 焦げ跡・足跡・魔法陣・飛び散りを地面や壁に描きます。

**デカールのレンダラー**（Decal renderer）は、箱の中にある面へマテリアルを投影します。地面・壁・小物など、形を問わず貼り付きます。Sprite や Model と同じレンダラーカードで、置ける場所は 2 つです。

* **Particle** カード（CPU・GPU）の **Decal Renderer**：生きているパーティクルごとに 1 枚のデカールを描きます。たとえば火花が落ちた場所ごとの焦げ跡です。[Particles](cpu-particles.md) と下の [GPU パーティクル](#gpu-particles)を見てください。
* [Direct Draw](direct-draw.md) の **Direct Decal Renderer**：1 枚のデカールを描きます。たとえば爆発の下の焦げ跡や、魔法陣の下の光です。

描くのはエンジン自身のデカールです。Unreal Engine は Deferred Decal、Unity は URP の Decal Projector、Godot は Decal を使います。

今は各エンジン標準のデカールで描きます。LIBERA FX 自前のスクリーンスペースデカール（Unity のビルトインのレンダーパイプラインでも描ける）とメッシュデカールは、今後方式として足します（#173）。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 地面にデカールを置く

1. **Direct Draw** を置き、**Direct Decal Renderer** のカードを付けます（+ Add Renderer）。
2. カードの Render Graph で **Size**（メートル）を決めます。箱の幅・奥行き（投影の深さ）・長さです。地面の跡なら、覆う凹凸より少しだけ深い箱にします。たとえば `[4, 1, 4]` です。
3. 置く場所は **描画行列**（Draw Matrix）をつないで決めます。つながないとエフェクトの原点に描きます。
4. Direct Draw のそのカードの Material ピンに **Engine Material** をつなぎます。つながないとエンジンの既定の見た目になります（下記）。
5. 消していくには Render Graph の **Color** のアルファを下げます。たとえばパーティクルの年齢で下げます。

Engine Material の無いデカールは、ただの四角です。Engine Material を使わずに、やわらかい縁やちぎれた縁の跡を付けるときは、デカールの代わりに、平らな Procedural Model と Procedural Material を平らな地面の少し上に置きます。参照サンプルの **ReferenceExplosion** の焦げ跡と **ReferenceMagicCircle** の光は、この作り方です。デカールと違って、地面のでこぼこには沿いません。本物のデカールを使う同梱サンプルは **GpuDecalLights** です。

## 箱

Render Graph（[Decal の契約](render-graph.md#decal-contract)）が、パーティクルごとに箱を 1 つ置きます。

| 出力 | 型 | 既定 | 意味 |
| --- | --- | --- | --- |
| Position | 位置 | パーティクルの位置 | 箱の中心。 |
| X Axis・Y Axis・Z Axis | 方向 | X・Y・Z | 箱の軸。デカールは **−Y Axis** の向きに投影します。Y Axis が貼り付く面の法線なので、既定の箱は地面に寝ています。 |
| Size | Vector3 | `[1, 0.5, 1]` | 幅（X）・投影の深さ（Y）・長さ（Z）。単位はメートル。 |
| Color | 色 | パーティクルの色 | デカールの色を掛けます。マテリアルがないときは面の色なので、1 より大きい値は 1 として扱います。マテリアルには値がそのまま届くので、エミッシブのマテリアルは明るく光らせられます。アルファで薄くなります。Unity の Engine Material に色が届くのは、`_LiberaDecalColor` という名前の Color のプロパティを持つときだけです（[エンジンの違い](engine-differences.md#notes)）。 |

マテリアルの絵の向きは、どのエンジンでも同じです。絵の**右は X Axis の向き**、**上は Z Axis の向き**です。軸が既定のままなら、真上から見て右が +X、上が +Z になります。持ち主や Draw Matrix のスケールがマイナスなら、モデルと同じように絵も鏡に映ります。向きを変えるには、X Axis と Z Axis をいっしょに回します。Direct Draw なら Draw Matrix でも回せます。つま先が絵の上にある足あとは、Z Axis の向きに歩きます。正方形でない箱では、絵の幅が Size の X に、高さが Size の Z に合います。

X Axis・Y Axis・Z Axis は**ワールド**の向きです。エフェクトを再生しているオブジェクトの向きではありません。固定の値を入れた軸は、そのオブジェクトが回っても変わりません。カードの既定の Render Graph では、軸は**描画行列**（Draw Matrix）から来ます。そこに回転の入った行列をつなぐと、箱が回ります。

<span id="one-camera"></span>

デカールはシーンの中の 1 つのオブジェクトで、どのカメラにも同じものが映ります。Render Graph がカメラを読む場合（**Render View** や、カメラを向く **Facing**）、デカールは **1 つのカメラ**に従います。どのカメラかは [Render View](render-graph.md#engine-support) のデカールの欄のとおりです。画面のカメラが 1 つなら、気にすることはありません。画面分割や、エフェクトを描く 2 つ目のカメラがあるときは、どのカメラにも、その 1 つのカメラに合わせて置いたデカールが映ります。カードにはその注意書きが出ます。2 つ以上のカメラがそのようなデカールを描くと、ゲームは警告を 1 回だけ出します。

エフェクトの [Render View](render-graph.md#render-view) でデカールの出るカメラが決まるのは、Godot だけです。Unity と Unreal Engine のデカールはシーンのもので、カメラごとに外すことはできません。

デカールは箱の中のすべての面に貼り付きます。下の階の床や上の天井まで届かないよう、箱は必要な深さだけにしてください。

## 設定

| 設定 | 既定 | 意味 |
| --- | --- | --- |
| 最大の角度（Max angle） | 180 | 面の法線が箱の Y Axis からこの角度（度）より離れていると、そこには貼りません。180 なら箱の中のすべてに貼ります。60 くらいにすると、地面のデカールが壁に貼り付きません。0 より大きく 180 以下にします。効くのは、Godot では 90 未満のとき、Unity では、Engine Material を使うならそのグラフの **Angle Fade** がオンのときです。Unreal Engine にはありません（[エンジンの違い](engine-differences.md#notes)）。 |

## マテリアル {#material}

Material ピンには、エンジンのデカール用に作った **Engine Material** をつなぎます。Unreal Engine は Deferred Decal のマテリアル、Unity は URP の Decal シェーダー（たとえば **Shader Graphs/Decal**）のマテリアル、Godot は StandardMaterial3D です（Godot のデカールはその albedo・normal・emission のテクスチャを使います）。**Procedural Material** ではデカールを描けません。コンパイラーが拒否します。パーティクルのマテリアルリンクも同じです。

マテリアルのテクスチャには [Fluid 2D](fluid.md) の出力も使えます。たとえば、地面で燃える水たまりを作れます。表示できないエンジンもあります。[エンジンの違い](engine-differences.md#renderers)を見てください。

マテリアルがないとき、デカールの箱全体を Color で塗り、そのアルファで薄くします。Unity で書き出したゲームでも、準備はいりません。シェーダーは LIBERA FX のパッケージに入っています。

デカールの濃さは、箱の中のどの高さでも同じです。マテリアルを付けたときも変わりません。Godot の Decal が上下の端へ向けて薄くなる設定は、オフにしてあります。

デカールはシーンにだけ描きます。[Render Texture のターゲット](render-targets.md)には描けません。

## デカールが重なったとき {#order}

2 枚のデカールが同じ面に重なると、**Global Order** の大きいほうが上になります。Global Order が同じなら、[Draw Stack](draw-order.md) で後ろにあるほうが上です。ほかのレンダラーと違って、カメラからの距離は関係しません。2 つのエフェクトの間でも同じです。1 枚のカードが出すデカールどうしの順番は決まっていません。

* エンジン自身のデカールの順番は 0 です。Global Order 0 の Draw Stack の先頭と同じです。Global Order を負にすると、その下に入ります。
* Unity では、LIBERA FX の順番をマテリアルの **Draw Order** に足します。シェーダーにこのプロパティーがないマテリアルは、順番が変わりません。デカールが初めて映る 1 枚目の画面では、Unity はまだ順番を知りません。
* Godot の **Mobile** と **Compatibility** のレンダラーには、デカールの順番がありません。メッシュに届いた順に描きます。

## エンジン

エンジンによってはない設定があります。[エンジンの違い](engine-differences.md#notes)を見てください。Unity のビルトインのレンダーパイプラインにはデカールがありません。そこでは Decal のレンダラーは何も描かず、警告を 1 回だけ出します。

### Godot：Mobile と Compatibility では、1 つのメッシュに 8 枚まで {#eight-decals}

Godot の **Mobile** と **Compatibility** のレンダラーは、**1 つのメッシュに 8 枚まで**しかデカールを描きません。残りは出ません。そのとき LIBERA FX は、最初に見つけたメッシュの名前を入れた警告を、ログに 1 回出します。調べるのは 1 秒に 1 回で、エフェクトのデカールが触れているメッシュだけです。Forward+ には、メッシュごとのこの上限はありません。これは [Godot の決まり](https://docs.godotengine.org/en/stable/tutorials/3d/using_decals.html#limitations)で、すべてのエフェクトとシーンのデカールを合わせて数えます。

次のようにすると出せます。

* **大きな床を分ける：** いくつかのメッシュに分けると、1 つごとに 8 枚まで出ます。2 つの床にまたがるデカールは、両方で 1 枚と数えます。1 つの大きさは、デカール 4〜6 枚分くらいにしてください。
* **デカールの数を減らす：** 大きなデカールを少しだけ使うか、地面の少し上に平らな Procedural Model を置きます。
* Compatibility では、1 つの画面に出るのは 64 枚までです。プロジェクト設定の **Rendering → Limits → OpenGL → Max Decals** で変えられます。

例として、**GpuDecalLights** の 40 枚を Mobile レンダラーで出すと、次のようになります。

| 10 m 四方の床 | 出るデカール |
| --- | --- |
| 1 つのメッシュ | 8 枚 |
| 2 × 2 のメッシュ | 32 枚 |
| 4 × 4 のメッシュ | 39 枚。メッシュの境目で欠けるものがあります |
| 8 × 8 のメッシュ | 40 枚 |

## GPU パーティクル {#gpu-particles}

**動かす場所** が **GPU** のときも、**Decal Renderer** のカードは CPU のときと同じように働きます。箱・Max angle・Material の決まりも同じです。Render Graph は GPU で動き、エンジンはその箱を CPU に読み戻して、そこにデカールを置きます。エンジンのデカールは CPU 側のオブジェクトだからです。そのため：

* デカールはパーティクルから**数フレーム遅れて**ついていきます（ふつうは 2〜3 フレーム）。読み戻しは待ちません。GPU が混んでいるときは、デカールは前のフレームの場所にもう 1 フレームとどまります。
* 読み戻しは毎フレーム、パーティクルのスロットごとに 1 行の数値をコピーします。Particle capacity は必要な分だけにしてください。
* サンプル **GpuDecalLights** は、40 個の光る床です。GPU パーティクル 1 つが地面の四角 1 枚になり、光の輪が外へ広がります。Godot の Mobile レンダラーでは、床が 1 つのメッシュだと 8 枚しか出ません（[エンジンの説明](#eight-decals)）。

## コスト

デカール 1 枚がエンジンのデカール 1 つです。パーティクルの Decal Renderer は 65,536 パーティクルまでで、数百枚くらいが目安です。Godot の Mobile と Compatibility では、[1 つのメッシュに 8 枚まで](#eight-decals)です。画面の多くを覆う大きな箱がいちばん重くなります。
