# Field の種類 — Primitive / Composite / Procedural / Derived / Simulation

関連: [world-layers.md](world-layers.md)（§4 Field Graph、§4.6 書き込み）、[field-core.md](field-core.md)。

パーティクルを集めて作る Field だけでなく、形や式そのものを Field（力場）として置けるようにする。大きな爆発の「いったん収縮してから広がる」動きなどを、パーティクル無しで作るのが目的。

## 1. 決定事項（2026-12-09 合意）

1. 種類は 5 つ: **Primitive**（Sphere / Box / Capsule）、**Procedural**（Noise / Gradient / Radial）、**Simulation**（Fluid / Velocity）、**Derived**（Ribbon / Topology）、**Composite**（Add / Multiply / Blend）。
2. **Primitive は Publish Field を広げる。** ノード名を **Primitive Field** に変え、カプセル・Shell・Growth・Delay を足す（kind `WorldFieldPublishAttractor` はそのまま。プレリリースなので旧形式の読み込みは作らない）。
3. **Composite の入力は Field Graph の中のワイヤ。** Field ノードの出力を Composite ノードの入力につなぐ（名前の参照ではない）。
4. **順番:** Primitive → Composite → Procedural → Derived → Simulation。

## 2. 共通の考え方

- Field は「位置を渡すと値が返る関数」（world-layers.md §4.1）。どの種類も同じ出力（Force、Influence、Inside、Distance、Direction など）で読める。
- Primitive は公開タグを付ければ世界へ出て、Collect Libera Fields で読める（合成は順番に依存しないものだけ、world-layers.md §4.6）。Composite / Procedural / Derived / Simulation はエフェクトの中だけで読む（§8）。
- CPU と GPU の両方で同じ結果にする。GPU は WorldField.lsl の同じ処理で読む。

## 3. Primitive Field（完了 2026-12-09）

| 設定 | 内容 |
|---|---|
| 形 `coreShape` | 0 点（半径の球）、1 箱（`extent` = 半分の大きさ）、2 カプセル（エフェクトの Y に沿った線分。半分の長さ = `extent.y`）。箱とカプセルはエフェクトと一緒に回る。 |
| `shell` | 届く範囲のいちばん外側の、この厚さの帯だけを押す。帯の真ん中で 1、端で 0（衝撃波）。0 で範囲全体。 |
| `growth` | 半径が 1 秒に広がる m。負なら縮み、0 以下になると公開しない。 |
| `delay` | 開始までの秒数。時間の形（Burst / Fade）と Growth はそこから数える。 |

- パッケージ: CPU パッケージ（バージョン 1）。各 Field のフラグと §4.6 の公開ブロックの後ろに `shell, growth, delay`（f64）。World Field の表は（0 個でも）常にあり、Point Set 表も空でも続く。
- ネイティブ: `world_field::Definition::{shell, growth, delay}`、`PublishShape::Capsule`、`timeScale` が delay を引く、`reachAt()` が成長後の半径。GPU のアトラクター（24 語）は 19 語目が `shell`、半径は成長済みで詰める。
- 残る風（Linger）と物理イベントもカプセルの範囲を数える。
- サンプル `FieldImplodeExplode`: Gather（引き寄せ、一瞬 0.6 秒）と Shock（強さ -80、Delay 0.6、Growth 12、Shell 1.5、弱まる 0.6 秒、物理、Linger 1）。
- 検証: ネイティブ `WorldFieldWriteTests`（カプセル、Shell、Growth / Delay、GPU の詰め方）、.NET `--world-fields`（設定の読み取りと検証、サンプルで「吸い込まれてから外へ飛ぶ」）。エンジンでの確認は未実施。

## 4. Composite Field（完了 2026-12-09）

- ノード `WorldFieldComposite`。入力ピン **A** / **B** / **Weight**（どれも Field 型）に、Field ノードの出力 `field` をワイヤでつなぐ。すべての Field ノード（Primitive と Collect 系を含む）に出力 `field` がある。
- 演算 `operation`: 0 **Add**（力と Velocity を足す。Influence / Inside は大きい方、Count は和、Distance は小さい方。方向・最寄り点・Along・Tangent・色は近い方から）、1 **Multiply**（A の力・Velocity・Influence に B の Influence を掛ける。Inside は小さい方。ほかは A）、2 **Blend**（`blend`、または Weight につないだ Field の Influence を t として力・Velocity・Influence・Inside・Count・Distance・Along・色を補間。方向などは t < 0.5 なら A、以上なら B）、3 **Max** / 4 **Min**（Influence が強い / 弱い方のサンプルを丸ごと）。
- Weight は Blend のときだけ（ほかでつなぐとコンパイル エラー）。
- **連鎖は A を通す。** Composite を次の Composite の A につなぐと、コンパイラが「first + 折りたたみの列（最大 8 段）」に平らにする。B / Weight に Composite はつなげない（エラー）。循環もエラー。これで GPU は再帰なしで、累積用と一時用の 2 つのサンプルだけで計算できる。
- **Primitive は自分のエフェクトから読める。** Primitive の binding は、同じインスタンスがこのフレームに出した自分のアトラクター（`Attractor::definition` で見分ける）を持ち、Collect Libera Fields と同じ計算で読む。タグは要らない。World Field ノードで直接読んでも同じ。
- ネイティブ: `Kind::Composite = 5`、`Definition::{first, steps}`（`CompositeStep{op, b, weight, blend}`）、`detail::combine`。GPU パック: 4 語目 = 段数、5 = 段データ（1 段 4 語: op, b, weight か 0xffffffff, blend）、6 = first。シェーダーは `LiberaWorldFieldEvaluate`（1 つの Field の全出力をワールド空間で返す）と `LiberaWorldFieldCombine` に分けた。

## 5. Procedural Field（完了 2026-12-09）

- ノード `WorldFieldProcedural`、`mode`（パターン）: 0 **Noise**、1 **Gradient**、2 **Radial**。共通: Offset、Strength。
- **Noise**: q = (p − Offset) × 周波数 + 流れる速さ × 時間 ×(1,1,1)。Force = カール ノイズ(q, seed, オクターブ, gain 0.5) × 8 × Strength（カール ノイズは控えめに縮めてあるので 8 倍で Strength がおよその押す強さ）、Influence = (FBM(q, hash(seed ^ 0x5bd1e995)) + 1) / 2。Inside = 1、Distance = 0。
- **Gradient**: t = clamp(dot(p − Offset, End) / |End|², 0, 1)。Influence = Along = t、Force = End の向き × Strength × t、Tangent = End の向き、最寄り点 = Offset + End × t、Inside = 生の t が 0〜1 のとき 1。
- **Radial**: d = |p − Offset|、Influence = (1 − d / Radius)^Falloff（d < Radius）、Force = 外向き × Strength × Influence。
- ノイズは GpuSupport.lsl の勾配ノイズ / FBM / カール ノイズと同じ式。Fluid のシェーダーは WorldField.lsl だけを import するので、WorldField.lsl に `LiberaWorldField` 接頭辞で複製した。CPU は `Runtime/Core/LbFieldNoise.h`（float で同じ計算）。
- GPU パック: 1 語目 = パターン、3 = 半径、4〜6 = End、8〜10 = 原点、11 = 周波数、12 = オクターブ、13 = シード、14 = 速さ、15 = Falloff、17 = 時間、19 = 強さ。

## 6. Derived Field（完了 2026-12-09）

- ノード `WorldFieldDerived`、`source`（元）: 0 **Ribbon**（このエフェクトの CPU パーティクル システム `system` の粒を生まれた順につないだ線）、1 **Topology**（トポロジー `topology` の線）。Radius、Strength。
- **専用の kind は作らず、既存の Collect Libera Particles（Ribbon 形）に下ろす。** k 番目の Derived ノードは内部タグ `_libera.derived.d<k>` を読む行になり、`selfOnly`（同じインスタンスの source だけ）、Exclude this effect は切。
  - Ribbon: 指定したシステムがその内部タグを持つ（`WorldFieldTable.SystemTags`。Write to World Field が切でも付く）。
  - Topology: PointSetTable.Extract が隠し Point Set `_libera.derived.<Field 名>`（Topology Points、内部タグ付き）を足す。Topology Points の点は帯（strip）ごとに id を 1 つ飛ばすので、リボンが別の線とつながらない。
- `_libera` 以下のタグは作者が選べない（`LiberaTag.Error`）。ネイティブでも、内部タグしか持たない source は selfOnly でない読み手（Match: none を含む）から見えない。
- **Force**: Derived の行は「最寄りの点・線へ引く力 = Direction × Strength × Influence」を返す（パックのフラグ 4）。ほかの Collect Libera Particles の Force は今までどおり 0。
- 実データの確認: .NET `--world-fields`（自分の粒のリボンで Inside / Along、サンプル FieldWebLines で粒がクモの巣へ集まる）。

## 7. Simulation Field（完了 2026-12-09）

- ノード `WorldFieldSimulation`、`solver`: 0 **Velocity**、1 **Fluid**。Offset、Half size（`extent`）、Cell size（`cell`）、Decay（秒、0 で残る）、Diffusion（0〜1）、Strength。入力ピン **Source**（Field）。
- 格子はバインド空間で軸平行、セル数は 1 軸 64、合計 32768 まで（コンパイラとネイティブの両方で検査）。状態は消費者（CPU パーティクル ワールド）の `Memory::velocity` に残り、毎回の bind で 1 ステップ進む（dt は最大 0.1 秒。時間が戻るとやり直し）。
- 1 ステップ: (1) 各セル中心で Source の Force × dt を足す (2) セミラグランジュ移流 (3) 6 近傍の平均へ Diffusion だけ寄せる（壁の外は静止） (4) Fluid ならヤコビ法 20 回で圧力を解き、発散を取り除く (5) Decay。Simulation の Source に Simulation はつなげない。
- 読み: 三線形補間で Velocity、Force = Velocity × Strength、Influence = min(1, |Velocity|)、Inside = 箱の中。
- GPU: CPU が進めた格子を Linger と同じブロック（20 語目）で詰め、シェーダーは同じ補間（`LiberaWorldFieldGrid`）で読む。
- **Fluid 2D / 3D の速度を World Field として出すこと**（エンジンの GPU 格子の読み戻し）は、この Simulation Field（CPU の小さな流体）で代わりにした。エンジンの流体の公開は §7.1 の Fluid Field で行う。

## 7.1 Fluid Field（エンジンの Fluid 2D / 3D の速度、2026-12-09 決定）

- 決定: Fluid 2D / 3D の速度を、GPU で粗い格子に縮めて非同期で読み戻し、World Field の格子として読む（点に速度を足す案と両方案は採らない）。格子に密度も 1 チャンネル入れる。今の Fluid 3D の「密度の高いセルの点」（Collect Libera Particles 向け）はそのまま残す。
- 出す側: Fluid 2D / 3D ノードの **Write to World Field** とタグ（エフェクトのタグ ∪ ノードのタグ）。Fluid 2D にも Write to World Field を足す。
- 集める側: World Field グラフの新しいノード **Collect Libera Fluids**（`WorldFieldCollectFluids`、Kind 8）。タグの一致（Any / All / None）、Exclude this effect、Strength、流体の上限（Max fluids、1〜8、既定 4）。
- 読み: 各流体の箱の中で、セル中心のトリリニア補間。Velocity = 速度（m/s、ワールド）、Force = Velocity × Strength、Influence = min(1, 密度)、Inside = 箱の中、Direction = 速度の向き、Count = 中にいる流体の数。複数の流体が重なるときは速度を足し、Influence は最大（順序に依存しない）。
- 格子: コンパイラが整数の縮小率 f を決める（f×f×f の平均。2D は f×f）。1 軸 64 セル、合計 32768 セル以下になる最小の f。2D は平面に 1 セルの厚み（粗いセルの x / y の平均の大きさ）を持つ箱。
- 配信: `GpuFluidProgram` / `GpuFluid3DProgram` の `fieldGrid`（tags、factor、dims の 3 つ）。エンジンは設定から同じ f と dims を計算して照合する（`liberafx/gpu/LbFluidField.h`）。箱（ドメイン内の最小と大きさ、2D の厚み）もエンジンが設定から求める。
- シェーダー: Fluid 2D / 3D に カーネル `FieldGrid`（粗いセルごとに速度（ドメインの軸）と密度を平均）を足す。出力は新しいバッファではなく Divergence の作業領域（フレームのステップの後に書き、次のステップの Divergence パスが上書きする）に、x + cx·(y + cy·z) の順で float4 / セルとして書く。f はシェーダーが Grid から求める。
- エンジン: Collect されている間だけ（`libera_spawnable_host_fluid_field_source_collected`）、フレームのステップの後に 1 回 FieldGrid を回して非同期で読み戻す（3 本のリング、空きが無ければ飛ばす。2〜3 フレーム遅れ）。届いた格子を C ABI `libera_spawnable_host_set_fluid_field_source`（ドメイン→エフェクト（世界）の行列、ドメイン内の箱の最小と大きさ、dims、セルごとの float4）でホストへ渡す。
- Core: ホストが流体ソースを持ち、Frame がタグで照合して Collect Libera Fluids に結ぶ。速度はキャプチャのときにワールドの軸へ回す。GPU の読み手には、流体ごとに（ワールド→格子の行列 12 語、dims、セル 4 語）のブロックを詰める（WorldField.lsl の同じ補間）。
- 費用: 使われていなければゼロ。集めている間、1 流体あたり 1 フレーム最大 32768 × 16 バイト ≈ 512 KB（float）の読み戻し。エディターの収集ノードに「GPU 読み戻し · 2〜3 フレーム遅れ · 約 N KB/フレーム」を表示する（このエフェクトの一致する流体から計算）。
- 実装（2026-12-09）: Core `LbWorldFieldFluids.cpp`、C ABI、各エンジンの読み戻し（UE `FLiberaGpuFluidFieldReadback`、Godot `LiberaFxGodotFluidFieldReadback`、Unity `LiberaFluidFieldReadback`）。登録は最初に静止した格子（速度 0）で行い、次の進行で集められたかを知る。集められている間は新しい格子を渡し、集められなくなったら静止した格子に戻す。
- テスト: ネイティブ `liberafx_world_field_fluids_tests`、`--world-fields`（`WorldFieldTests.Fluids.cs`）、Unreal `Libera.Runtime.FluidField`（と `Fluid3DSamples` の FieldFluidCarry）、Godot `fluid_field_smoke.gd`、Unity `LiberaFluidFieldVerification`（フィクスチャは `--world-field-fixtures` の `fluid-field.txt`）。

## 8. 未決事項

- Composite に B 側の連鎖（木の形）を許すか。今は A を通す鎖だけ（最大 8 段）。
- Composite / Procedural / Simulation に公開タグを付けて世界へ出すか。今はエフェクトの中だけ（Primitive だけが公開する）。
- Procedural Noise は CPU と GPU で同じ式（float）だが、ビット単位の一致は保証しない（テストは許容誤差で比べる）。
- エンジン（UE / Unity / Godot）での確認は、すべての種類がそろってから一度に行う（2026-12-09 の方針）。

## 9. 検証

- ネイティブ: `WorldFieldKindsTests`（Primitive のローカル読み取り、Composite の 5 演算と連鎖、Noise の決定性・シード・発散ほぼ 0・時間で流れる、Gradient / Radial、Simulation の加速・保持・減衰・巻き戻し、Fluid で発散が減る、selfOnly と内部タグ、Derived の Force、GPU の詰め方）。
- .NET `--world-fields`: 表の読み取り（ワイヤ、連鎖の平坦化、エラー）、Derived の下ろし方と隠し Point Set、ネイティブで粒が読む値（Composite Add / Multiply、Primitive、Simulation、Derived Ribbon）、サンプル 3 つの動き。
- `--shader-sdk`: DXC ですべての HLSL 出力がコンパイルできる。
