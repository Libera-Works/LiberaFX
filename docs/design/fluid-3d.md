# Fluid 3D（3D の煙・炎・水）

2026-12-07 決定。Fluid 2D とほぼ同じことを 3D の格子でできるようにし、Field とつなぐ。Unreal を先に作り、Unity / Godot は W8 で SDK の生成とつなぎのコードを足す。

## 1. 決めたこと

- ノードは Fluid 2D と同じく Effect Graph に置く（`Fluid3D`）。Field Graph への移動（world-layers.md §13）は Fluid 2D と一緒に後で行う。
- モデルは 3 つ: 煙（Smoke / インク）、燃焼（Combustion: 燃料・温度・煙）、水（FreeSurface: 格子の水の割合）。上から見た浅い水は 2D の高さの格子で足りるので Fluid 2D に任せる。
- 水は 3D の格子の水の割合で表す（飛沫は格子の中の割合として運ばれる。離れた水滴や FLIP パーティクルは作らない）。
- Field とは 3 方向でつなぐ:
  1. GPU パーティクルが Fluid 3D の Field（Velocity / Density / Temperature）を 3D でサンプルする。
  2. 世界の Field（Attractor、集めた点、リボンなど）の力が流体を押す。
  3. 流体が世界の Field のソースになる（W6-3 と同じ GPU 上の集計と非同期の読み戻し）。
- シェーダーはすべてシェーダー SDK の `.lsl` で書く（モジュール `Fluid3D` と `Fluid3DVolume`）。

## 2. 空間と単位

- 正準の空間（メートル、X 右、Y 上、Z 前）。浮力は +Y、重力は −Y。
- 領域は箱 `[0, DomainX] × [0, DomainY] × [0, DomainZ]`。Draw Matrix をつなぐとエフェクト空間に置ける（つながなければ原点に置く）。スケールが 0 で体積がない間も計算は続く（#590）。描画、光、しぶき、World Field への点はなく、Field に押されることもない。非数と無限大はエラーのまま。
- 格子はセル中心の速度（コロケート）。Fluid 2D の自由表面の MAC 格子は 3D では使わない（水も同じ格子で、空気のセルの圧力を 0 にする）。
- 上限: 各辺 8〜256 セル、合計 1,864,135 セル（256 MiB の予算 ÷ 1 セル 144 バイト。128 × 128 × 112 なら入る）まで。既定は 64³。

## 3. データ

シミュレーションはすべて `float4` の構造化バッファで行う（Jacobi や移流は 1 セルずつの読み書きで、CPU の参照実装と同じ並びで比べられる）。描画だけは 3D テクスチャを使う（§5.1）。

| 名前 | 中身 |
|---|---|
| Velocity / VelocityScratch | xyz 速度、w 予備 |
| State / StateScratch | 煙: x 密度。燃焼: x 燃料、y 温度、z 煙、w 反応の速さ。水: w 水の割合 |
| Divergence | x 発散 |
| Pressure / PressureScratch | x 圧力 |
| Published（公開、セルあたり float4 × 2） | `[i]`: xyz 速度（m/s、**エフェクトの軸**。Output が DomainToEffect を掛ける）、w 密度（煙の密度、燃焼の煙、水の割合）。`[cells + i]`: x 温度（燃焼以外は 0）、y 煙、z 水の割合 |

所有メモリはセルあたり 7 × 16 + 32 = 144 バイト（64³ で 36 MiB、128³ で 288 MiB）。Published は Output パスだけが書き、GPU パーティクル、描画、Collect が読む。

## 4. 1 ステップ（Fluid 2D と同じ順）

1. AdvectVelocity（セミラグランジュ、トリリニア）
2. ApplyForces（浮力、ソース、渦の保持、セルの力のノード、世界の Field の力、水の重力）
3. Divergence
4. Clear（煙・燃焼）または前の圧力を使う（水）
5. Jacobi × 反復数（水は空気のセルの圧力を 0 に固定）
6. ProjectVelocity
7. AdvectState（燃焼は反応も）。水は代わりに WaterSides → MoveWater → WaterNormal → SharpenWater（`fluid-water.md`）。割合はセルの面を通る量としてだけ動くので、水の量は変わらない。
   水が水に注ぐ所（#474）: ソースの縁はセル 1 つ分ほどにする。広い縁は半分だけ水のセルを運び、注ぎ口の下の水に空気の溝を作った。水の中に残った空気は、水が下のまだ満ちていないセルへ沈むことで上へ抜ける（#484）。新しい水では埋めない。
8. Publish（次の刻みの Velocity / State に戻す）
9. Output（Published を書く。Play のときと最初の刻みの前にも 1 回）

最大の刻み、刻みの数、CFL（水）は Fluid 2D と同じ規則で、使い切れない時間は捨てて報告する。

水だけは、刻みの数が上限に届いたら、時間を捨てる前に 1 回の刻みを長くする（#477）。いちばん速い水が 1 回でセル 1 つ分進むところまで。運搬は流れを後ろへたどって読む方法なので、長くしても発散しない。計算の回数は増えない。32³ の水で、30 fps の絵が 60 fps と同じ速さになり、60 fps の絵は 1 画素も変わらない。刻みの数を増やす方法は、遅いフレームをさらに重くするので採らなかった。

## 5. 描画

SDK の raster パス `Fluid3DVolume`。領域の箱の 36 頂点を描き、ピクセルごとにカメラから箱の中を一定の歩幅でたどる（最大 256 歩）。

- 煙: 密度 × 色、ビア・ランベルトの吸収、前から順に重ねる（乗算済みアルファ）。エンジンのライトと自分に落とす影は設計中（`fluid-3d-light.md`、#349）。
- 燃焼: 温度を黒体に近い色の放射にし、煙の吸収と合わせる。
- 水（#474）: 光線は箱を 1 回だけ歩き、割合 0.5 の面を全部見つける。面ごとに、前後 2 歩の割合から 2 回の読み取りで位置を決め、割合の勾配（6 回の読み取り。面だけで行う）を法線にし、空の色（定数。エンジンのライトは読まない）と小さい太陽を映す。水の中では、通った長さだけ色ごとに光が減る（Color にない色ほど早く減り、不透明度が濃さ）。だから薄い水は透け、深い水は暗い。残った光は次の面へ進み、注ぐ水の向こうに池の面が見える。細い水のふちは光を大きく曲げるので、後ろではなく暗い周りの色を見せる。明るい床の前でも細い水が見えるのはこのため。泡は速さではなく、水どうしの速さの差（ずれ）に出る。箱の面で切られた水に泡はない。

カメラ: 透視投影では、どのピクセルの光線もカメラの位置から出る（定数 `Camera` は位置、w = 1）。平行投影では光線が平行なので、`Camera` は見る側への向き（w = 0）で、光線はピクセルごとに箱の外の真後ろから始まる（`GpuTopologyDraw` と同じ決まり）。平行投影の絵は、とても遠い透視投影のカメラの絵と同じになる。Fluid 2D の水面のフレネルと光沢も同じ決まりで、平行投影ではどのピクセルも同じ向きから見る（Unreal は `Fluid2DSurface` の `Camera`、Unity と Godot は表示シェーダーの中）。平行投影のカメラが箱の中に立つときは、カメラの後ろの部分も描かれる。

明るさ: 出す色は線形の光で、描く先のテクスチャが光をどう持つかはエンジン側が合わせる（§5.2）。

描画の定数（#574）: 設定とカメラと箱の置き場所から決まる 7 つ（`Camera`・`Grid`・`Domain`・`Color`・`Look`・`Light`・`Forward`）は、Core の `makeFluid3DDraw`（`LbFluid3DDraw.h`、C ABI は `libera_fluid3d_draw`）が作る。エンジンが足すのは、行列（`DomainToHost`・`ViewProjection`・`PreViewTranslation`）と深度の読み方（`Scene`・`SceneMap`）だけ。箱が平らなときは、どのエンジンも描かない。

深度と順番（#470）:

- 光線はシーンの深度で止まる（`LiberaFluid3DVolumeSolid`、定数 `Scene`・`SceneMap`・`Forward`）。3 つのモデルとも同じ。
- 水は不透明の後、半透明の前に描く。煙と燃焼は、これまでどおり半透明の後。
- 水は同時に、絵の半分の大きさの 2 チャンネルのテクスチャへ「最初の水のかたまりが始まる所と終わる所」を書く（モジュール `Fluid3DExtent`、視線の軸に沿った距離、水がなければ 65504）。2 つの水が重なる所では後に描いた方が残る。
- LIBERA の半透明のマテリアルは、手前の水の厚さで薄くなる（モジュール `WaterFade`、t = 厚さ m − 0.03 として `1 / (1 + 1.96t + 2.6t²)⁴`。`exp(-8t)` との差は 0.003 以内。共有シェーダーは `exp` を呼ばない）。エフェクトごとではなくビュー全体に効く。複数のエフェクトの描画が 1 つのマテリアルを共有するため（#300）。プロジェクトのマテリアルには手を入れない。
- 描き終えたら「水なし」に戻す。水のないカメラでは何も変わらない。
- 水のあるエフェクトが 1 つもないシーンは、この機能の分を払わない。追加のパスはなく、テクスチャは 1 テクセルで、マテリアルは大きさ（Unity は `_LiberaWaterReady`）を見てすぐに抜け、テクスチャを読まない。最後の水が止まるとこの状態に戻る。テクスチャの宣言はマテリアルに残る。
- 煙と燃焼のために深度のパスは増やさない。Unity では、カメラの深度テクスチャがもうあるときだけ使う（ソフトパーティクルと同じ見つけ方）。

| エンジン | 水を描く所 | テクスチャ |
|---|---|---|
| Godot | `CompositorEffect` の PRE_TRANSPARENT | グローバル uniform `libera_water_extent`。Mobile + MSAA では水を最後に描き、薄くしない |
| Unity | レンダーキュー 2990 | グローバルテクスチャ。HDRP は未対応 |
| Unreal | PostOpaque のデリゲート | 同梱の `RT_LiberaWaterExtent`。マスターマテリアルが直接読む。大きさはゲームスレッドが、ビューを描く直前に描画先の大きさから決める。新しいビューや大きくなったビューも最初のフレームから薄くなる。描画先より大きく描くとき（Screen Percentage が 100 より上）だけ、大きさが次のフレーム（遅くともその次）に合う |

確認は `visual-checks.md` の「Water and what stands in it」。

### 5.1 描画用の 3D テクスチャ（ボリュームの契約）

**決めたこと**: 毎フレームの最後に SDK の compute `Fluid3DVolumeTexture`（`Copy`、4×4×4）が Published を half4 の 3D テクスチャ 2 枚にコピーし、レイマーチはそれをハードウェアのトリリニアで読む。シミュレーションはバッファのまま。

**理由**: (1) レイマーチは 1 ピクセルで最大 256 歩 × 2 回読むので、手書きの 8 点補間よりハードウェアのフィルターの方が速く帯域も半分（half4）。(2) DCC から書き出したボリュームを、シェーダーとパッケージを変えずに「エンジンの 3D テクスチャのアセット」として差し替えられる。シミュレーションをテクスチャにしないのは、CPU の参照実装と同じ順の読み書きで比べるため。

**テクスチャの契約**（シミュレーションも、将来の取り込みアセットもこれに従う）:

| テクスチャ | 形式 | チャンネル |
|---|---|---|
| Fields | W × H × D、RGBA16F（half4） | rgb = 速度（m/s、エフェクトの軸。描画では長さだけを泡に使う）、a = 密度（煙の密度、燃焼の煙、水の割合） |
| Heat | 同じ大きさ、RGBA16F | r = 温度（燃焼以外は 0）、g = 煙、b = 水の割合、a = 0。無ければ黒（0）として読む |

- 軸: テクスチャの x、y、z = 領域の X、Y、Z（Y 上）。テクセル (x, y, z) は領域の箱の ((x, y, z) + 0.5) / (W, H, D) にあるセルの中心。
- 領域: 箱は領域の原点から Domain メートル（設定の DomainX/Y/Z）。格子の大きさはテクスチャの大きさから取るので、取り込んだアセットの解像度はシミュレーションの設定と違ってよい。
- 読み方: uvw は外側のセル中心にクランプする（`p = clamp(pos / Domain × grid − 0.5, 0, grid − 1)`、`uvw = (p + 0.5) / grid`）。サンプラーはリニア、クランプ。

**ボリュームの出どころ**（各エンジンの抽象）: 「シミュレーションが公開したもの」か「エンジンの 3D テクスチャのアセット」。

- Unreal: `FLiberaFluid3DVolumeSource`（`LiberaGpuFluid3D.h`、種類 Simulation / Asset。Asset は `FTextureRHIRef` 2 枚、Heat が無ければ黒のダミー）。
- Unity: `LiberaFluid3DVolumeSource`（`ForSimulation` / `FromAsset(Texture3D fields, Texture3D heat)`）。
- Godot: `VolumeSource`（`LiberaFxGodotFluid3DVolume.h`、RID 2 つと大きさ）。

取り込みのノードと UI はまだ作らない（別の課題で、この契約の上に作る）。

**パーティクルが読むとき**: GPU パーティクルのボリュームの読み（§6.1）はバッファの手書きトリリニアのまま（CPU パーティクルと結果を合わせるため）。取り込んだ 3D テクスチャをパーティクルが読む場合は、GPU パーティクルのテクスチャのスロット 4 つ（`gpu-texture-slots`）の 1 つを使う。

### 5.2 シーンカラーに直接描くパスの決まり

エンジンのマテリアルを使わずにシーンカラーへ描くパス、またはシーンカラーを読むパスは、流体に限らず次に従う。

- シェーダーは線形の光を出す。描く先が光 1.0 をいくつで持つか（倍率）は、エンジン側が書くときに掛け、読むときに割る。アルファには掛けない。
- 目標は、同じ色を出すエンジンの Unlit マテリアルと同じ明るさ。

| エンジン | 倍率 | 場所 |
|---|---|---|
| Godot | Mobile の 10 bit のテクスチャは 0.5、ほかは 1 | `LiberaFxGodotColourTarget.h`。Fluid 3D が書くとき、Render Target のスロットへ写すとき、Post Process が読み書きするとき |
| Unreal | そのフレームの Pre-Exposure（自動露出の途中の値） | `LiberaGpuSceneColour.h`。Fluid 3D、Fluid 2D の面、組み込みの見た目の GPU リボンが書くとき |
| Unity | 1 | Built-in と URP のシーンカラーは線形の光をそのまま持つ |

Unreal の 3 つのパスは、ビュー拡張の `MotionBlur` の後（ブルーム、露出、トーンマッピングの前）に描く。以前はトーンマッピングの後に描いていたので、できあがった絵の上に線形の値がそのまま乗り、露出で明るさが変わらず、中間の明るさが暗く見えていた。この段がないビューだけは、今もトーンマッピングの後に倍率 1 で描く（露出、ブルーム、トーンカーブはかからない）。ポストプロセスを切ったビューと、モバイルレンダラーが SM5 で動く場合がこれに当たる（どちらも未確認）。SM5 未満では GPU のエフェクトは始まらない。露出に左右されない明るさが要るときは「露出の打ち消し」（§5.3）で補う。マテリアルを付けた描画ではマテリアルの側で補う（#284 の決まり）。

Godot の Post Process は、Mobile ではコンピュートシェーダーでシーンカラーに書けないので、全画面の三角形で描く（倍率は読むときに割り、書くときに掛ける。`post-process.md`）。

### 5.3 露出の打ち消しの強さ（決定、ユーザー、2026-12-23）

§5.2 のとおり、流体と、マテリアルを付けない GPU リボンは露出に従う。#284 の決まりでは、魔法のエフェクトは露出によらず見えるようにもできなければならない。マテリアルを付けない描画のために、カードに設定を置く。

**設定**: 「露出の打ち消し」`exposureCompensation`、0〜1、最初の値 0。Fluid 3D、Fluid 2D の面、マテリアルなしの GPU リボンにある。0 は露出に従う（焚火）、1 はどの露出でも同じ明るさ（魔法の火）。マテリアルを付けた GPU リボンではマテリアルが決めるので、パッケージに書かない。GPU のトポロジーを描く Direct Ribbon Renderer（CPU のカード）には設定がなく、CPU の帯と同じく露出に従う。プロシージャルマテリアルのノード「露出の打ち消し」（#284）も、同じ名前・範囲・最初の値にする。

**式**: 色に `lerp(1, 1 / 露出, 強さ)` を掛ける。アルファには掛けない。

| エンジン | すること | 場所・理由 |
|---|---|---|
| Unreal | §5.2 の倍率に掛ける。1 なら倍率は 1 になる | `LiberaCompensatedLight`（`LiberaGpuSceneColour.h`）。露出は Pre-Exposure で代用する。自動露出では 1 フレーム前の値 |
| Godot | 値を受け取るだけ | これらの描画は Unlit のマテリアルと同じで、CameraAttributes の露出の倍率は 0 でも 1 でもかからない（実測: 倍率 0.25 で、発光するライティングありのマテリアルは 1/4、Unlit のマテリアルと流体はそのまま）。自動露出（Forward+ だけ）は全体にかかるが、値がエンジンの GPU バッファにしかなく、拡張の API から読めないので打ち消せない |
| Unity（URP） | シェーダーで Post Exposure を打ち消す | カメラの露出は描くときにしか分からないので、C# は強さ（`_ExposureCompensation`）だけを渡し、シェーダーが `_LiberaExposure`（下の表）を読む。`Core/Shared/Shaders/Exposure/UnityDrawExposure.lsl` を Unity の出力だけに入れる。Render Target に描く GPU リボンでは強さ 0。URP には自動露出がない |
| Unity（Built-in） | 何も変わらない | 露出がない（`_LiberaExposure` は 1） |

**マテリアルの側（#284）**: 式は `Core/Shared/Shaders/Exposure/Exposure.lsl` に 1 つだけ書く。プロシージャルマテリアルのノード（操作 1057）と、エンジンのマテリアル用の関数 `LiberaExposure(色, 強さ)` が同じものを使う。エンジンは露出の値を渡すだけで、値がないときは 1。Render Graph は露出を知らない。

| エンジン | 露出の値 | プロシージャルマテリアル | エンジンのマテリアル用の関数 |
|---|---|---|---|
| Unreal | `ResolvedView.PreExposure`（ビューごと。自動露出では 1 フレーム前） | 効く | `MF_LiberaExposure`、`LiberaParams/Exposure.ush` |
| Unity（URP） | カメラの Color Adjustments の Post Exposure を 2 のべき乗にして `_LiberaExposure` に入れる（`LiberaFxExposurePass`、カメラごと。ポストプロセスがオフなら 1） | 効く | `LiberaParams/Exposure.hlsl`、サブグラフ `Exposure` |
| Unity（Built-in） | 1 | 何も変わらない | 同じ |
| Godot | 組み込みの `EXPOSURE`（CameraAttributes の露出の倍率の逆数） | 何も変わらない。Unlit のマテリアルには倍率がかからない | `params/exposure.gdshaderinc`。ライティングありのマテリアルの EMISSION に使う。自動露出とトーンマッパーの露出は読めない |

**費用**: 描画は増えない（Unreal では定数 1 つの値が変わるだけ）。

**最初の値が 0 の理由**: 同じ色のスプライト、CPU リボン、流体が並んだときに明るさがそろう。欠点は、Unreal の明るい屋外で、置いたばかりの煙が暗く見えること（自発光のスプライトも同じ）。流体を自分で描く付属サンプルは、見え方を保つために 1 を書いてある。

## 6. Field との接続

### 6.1 GPU パーティクルが読む

- `FieldProviders.Fluid3D`: Velocity（Vector3、m/s、エフェクト空間）、Density、Temperature。
- 読み方は World Field の 1 つだけ：`worldField("名前:出力", 位置)`。格子は World Field のデータの中にある（[fluid-fields.md](fluid-fields.md) 3〜4 節、#455）。Fluid 3D の数に制限はない。
- 空間: DomainToHost = つないだ Draw Matrix（ホストの単位に直したもの）またはオーナー。DomainToEffect = オーナーの EffectToHost⁻¹ × DomainToHost。つながなければ単位行列で、箱はパーティクルと同じエフェクト空間の原点に置かれる。

### 6.2 世界の Field の力が流体を押す

- ピン **Pushed by**: Field 1 つの Force。線か、線がなければ名前（`FluidPushes`、[fluid-fields.md](fluid-fields.md) 6 節）。流体は押す側の後に動き、ループの中では前のフレームを読む。
- コンパイル時に Field 表の番号に下ろし、GPU の読み手として登録する（W6-1 と同じフラグ）。
- ApplyForces が `LiberaWorldField.ush` の `LiberaWorldFieldRead` をセルの中心（エフェクト空間）で呼ぶ。

### 6.3 流体を世界の Field に集める

- Fluid 3D ノードのタグ（エフェクトのタグ ∪ ノードのタグ）があれば、Field のソースになる。
- カーネル `Collect` が、密度（水は割合、燃焼は煙 + 温度）が閾値を超えるセルを粗いセル（Field readback cell）の表に足す。表の形は GpuFieldReduce と同じなので、読み戻しと CPU 側（`SpawnableHost::setGpuFieldSource`）はそのまま使う。
- タグが無ければ何もしない（コスト 0）。

## 7. 作る側

- ノード `Fluid 3D`（GPU グループ）。ワークスペースは Fluid 2D と同じ構成（モデル / プリセット、格子と領域、ソース、モデルの値、セルの力、描画、Field、世界の力、タグ）。
- セルの力のノードは Fluid 2D と同じ種類を 3D にする（位置、時間、ノイズ、カールノイズ、Density / Temperature、Add / Multiply / Sine / Smoothstep、加速度は xyz）。
- 配信: `GpuProgramDelivery` に `Fluid3DPrograms`。GPU の実行マニフェストは版 4 のまま、`fluid3DPrograms` を足す（知らない SDK は版 4 の未知のキーを断る）。
- MCP: Fluid 2D と同じく作成・設定・読み出し。
- サンプル: Fluid3DSmoke、Fluid3DFire、Fluid3DWater、Fluid3D と GPU パーティクル、Fluid3D と世界の Field（Attractor が煙を吸い込み、煙を CPU のパーティクルが数える）。

## 8. 確認

- C#: 設定の検証、プリセット、配信、Field の結び付け、世界の力の下ろし方、タグ。
- ネイティブ: 計画、刻み、定数の配置（`Fluid3DUniforms`）。
- SDK: 全カーネルとパスを DXC でコンパイル。
- Unreal（実 RHI）: 煙が上がる、水の量がほぼ保たれる、燃料が燃えて温度が上がる、GPU パーティクルが速度を読む、Attractor が煙を寄せる、読み戻しで点が集まる、描画の画素が出る。

## 8.5 格子の事前確保とプール（#123）

格子は最初の再生で確保せず、パッケージ単位で事前に確保して、大きさ別のプールで使い回す。上限はプロファイルの `fluidMemoryMiB`。詳しくは `fluid-prealloc.md`。

## 9. 進み具合

- [x] F1 設定とネイティブ（`LbFluid3D.h`、`Fluid3DSettings`、プリセット、C# とネイティブの契約テスト）
- [x] F2 SDK のシェーダー（`Fluid3D`、`Fluid3DVolume`、DXC で確認）
- [x] F3 エディター（ノード、ワークスペース、翻訳、MCP、配信）
- [x] F4 Unreal の実行と描画（`LiberaGpuFluid3D.h/.cpp`、パッケージの事前検証、描画状態）。UE 5.7 の D3D12 で、自動テスト `Libera.Runtime.Spawnable.Fluid3DSamples` が通った（2026-12-07）
- [x] F5 Field（パーティクルが読む、世界の力、世界への公開）。Unreal で、パーティクルが流れに乗ること、読み戻しで点が届くこと、その点を粒子が追うことを確認した
- [x] F6 サンプル、C# テスト、ドキュメント（docs/site/fluid-3d.md）、Unreal の自動テスト
- Unity / Godot は `fluid3DPrograms` を明示的に断る（W8 で対応）。
