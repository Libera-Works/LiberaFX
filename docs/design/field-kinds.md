# Field の種類 — Primitive / Composite / Procedural / Derived / Simulation

関連: [world-layers.md](world-layers.md)（§4 Field Graph、§4.6 書き込み）、[field-core.md](field-core.md)。

パーティクルを集めて作る Field だけでなく、形や式そのものを Field（力場）として置けるようにする。大きな爆発の「いったん収縮してから広がる」動きなどを、パーティクル無しで作るのが目的。

## 1. 決定事項（2026-12-09 合意）

1. 種類は 5 つ: **Primitive**（Sphere / Box / Capsule）、**Procedural**（Noise / Gradient / Radial）、**Simulation**（Fluid / Velocity）、**Derived**（Ribbon / Topology）、**Composite**（Add / Multiply / Blend）。
2. **Primitive は Publish Field を広げる。** ノード名を **Primitive Field** に変え、カプセル・Shell・Growth・Delay を足す（kind `WorldFieldPublishAttractor` はそのまま。プレリリースなので旧形式の読み込みは作らない）。
3. **Composite の入力は Field Graph の中のワイヤ。** Field ノードの出力を Composite ノードの入力につなぐ（名前の参照ではない）。
4. **順番:** Primitive → Composite → Procedural → Derived → Simulation。
5. **小さなノードを組み合わせる（2026-12-20、#350）。** できることを増やすときは、1 つのことだけを答える小さな Field ノードを作り、Composite Field で組み合わせる。Derived Field などに出力やモードを足して「何でもできるノード」にしない。理由: わかりにくくなるのを防ぎ、リボンにもロープにも布にも同じノードを使えるようにするため。
   - 例（リボンの速さで粒が流される）: 線の速度を答える **Line Velocity Field**（[line-velocity-field.md](line-velocity-field.md)）× Derived Field の近さ → Composite Field の **Multiply** → 粒が Velocity を読む。
   - 足す前に、今あるノードの組み合わせでできないかを先に確かめる。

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
- ネイティブ: `world_field::Definition::{shell, growth, delay}`、`PublishShape::Capsule`、`timeScale` が delay を引く、`reachAt()` が成長後の半径。GPU のアトラクター（24 語）は 19 語目が `shell`、半径は成長済みで詰める。帯で押すかどうか（`shell` < 半径）は CPU が倍精度で決め、帯でないときは 0 を詰める（#562: GPU の単精度で決めると、半径が帯の厚さと同じになるステップで中心の粒子だけ全力で押された）。中心や線の上にある点には向きがない（引く・回す力は 0）: 距離が、その座標での単精度の最後の 4 ビット分（1 m 以内で約 2.4e-7 m）以下なら中心とみなす。CPU と GPU で同じ式（`centreSize`、`LiberaWorldFieldCentre`）。粒子の位置は単精度なので、エミッターから 0.1 m ずらした Field の中心で生まれた粒子が、CPU でだけ丸めの向きに全力で押されていた（#562）。
- 残る風（Linger）と物理イベントもカプセルの範囲を数える。
- サンプル `FieldImplodeExplode`（#368 で `FieldExplosion` にまとめた）: Gather（引き寄せ、一瞬 0.6 秒）と Shock（強さ -80、Delay 0.6、Growth 12、Shell 1.5、弱まる 0.6 秒、物理、Linger 1）。
- 検証: ネイティブ `WorldFieldWriteTests`（カプセル、Shell、Growth / Delay、GPU の詰め方）、.NET `--world-fields`（設定の読み取りと検証、サンプルで「吸い込まれてから外へ飛ぶ」）。エンジンでの確認は未実施。

## 4. Composite Field（完了 2026-12-09）

- ノード `WorldFieldComposite`。入力ピン **A** / **B** / **Weight**（どれも Field 型）に、Field ノードの出力 `field` をワイヤでつなぐ。すべての Field ノード（Primitive と Collect 系を含む）に出力 `field` がある。
- 演算 `operation`: 0 **Add**（力と Velocity を足す。Influence / Inside は大きい方、Count は和、Distance は小さい方。方向・最寄り点・Along・Tangent・色は近い方から）、1 **Multiply**（A の力・Velocity・Influence に B の Influence を掛ける。Inside は小さい方。ほかは A）、2 **Blend**（`blend`、または Weight につないだ Field の Influence を t として力・Velocity・Influence・Inside・Count・Distance・Along・色を補間。方向などは t < 0.5 なら A、以上なら B）、3 **Max** / 4 **Min**（Influence が強い / 弱い方のサンプルを丸ごと）。
- Weight は Blend のときだけ（ほかでつなぐとコンパイル エラー）。
- **連鎖は A を通す。** Composite を次の Composite の A につなぐと、コンパイラが「first + 折りたたみの列（最大 8 段）」に平らにする。3 つ目からの Field をカードにドロップすると増えるピン（`more0`…、C・D…、#346）も、同じ演算の 1 段ずつになる（Blend は A と B だけ。Core は変わらない）。B / Weight に Composite はつなげない（エラー）。循環もエラー。これで GPU は再帰なしで、累積用と一時用の 2 つのサンプルだけで計算できる。
- **Primitive は自分のエフェクトから読める。** Primitive の binding は、同じインスタンスがこのフレームに出した自分のアトラクター（`Attractor::definition` で見分ける）を持ち、Collect Libera Fields と同じ計算で読む。タグは要らない。World Field ノードで直接読んでも同じ。
- **運ぶ（2026-12-24、#455）。** Carry Field（`WorldFieldCarry`、入力 **Field** / **Flow**、**Seconds**）は Composite の連鎖の 1 段になる（`CompositeOp::Carry = 5`、1 つの連鎖に 1 つまで）。それより前の段は、流れをさかのぼった 2 つの場所で読んで混ぜる。Multiply の B と Blend の Weight は **By** で影響度・密度・温度から選ぶ。[fluid-fields.md](fluid-fields.md) §4。
- ネイティブ: `Kind::Composite = 5`、`Definition::{first, steps}`（`CompositeStep{op, b, weight, blend, by, phase}`）、`detail::combine`。GPU パック: 4 語目 = 段数、5 = 段データ（1 段 4 語: op と by（8 ビット目から）, b, weight か 0xffffffff, blend。Carry は 5, b, phase, seconds）、6 = first、7 = Carry の段の番号（1 から、無ければ 0）。シェーダーは `LiberaWorldFieldEvaluate`（1 つの Field の全出力をワールド空間で返す）と `LiberaWorldFieldCombine` に分けた。

## 5. Procedural Field（完了 2026-12-09）

- ノード `WorldFieldProcedural`、`mode`（パターン）: 0 **Noise**、1 **Gradient**、2 **Radial**。共通: Offset、Strength。
- **Noise**: q = (p − Offset) × 周波数 + 流れる速さ × 時間 ×(1,1,1)。Force = カール ノイズ(q, seed, オクターブ, gain 0.5) × Strength（カール ノイズの RMS の大きさは約 0.5 なので、Strength はおよそ典型的な押す強さの 2 倍）、Influence = (FBM(q, hash(seed ^ 0x5bd1e995)) + 1) / 2。Inside = 1、Distance = 0。
- **Gradient**: t = clamp(dot(p − Offset, End) / |End|², 0, 1)。Influence = Along = t、Force = End の向き × Strength × t、Tangent = End の向き、最寄り点 = Offset + End × t、Inside = 生の t が 0〜1 のとき 1。
- **Radial**: d = |p − Offset|、Influence = (1 − d / Radius)^Falloff（d < Radius）、Force = 外向き × Strength × Influence。
- ノイズは `Core/Shared/Shaders/GpuShared/GradientNoise.lsl` の勾配ノイズ / FBM / カール ノイズ。GPU VM のノイズ命令と同じファイルを使う（#395）。CPU は `Core/Source/Fields/LbFieldNoise.h`（float で同じ計算）。
- GPU パック: 1 語目 = パターン、3 = 半径、4〜6 = End、8〜10 = 原点、11 = 周波数、12 = オクターブ、13 = シード、14 = 速さ、15 = Falloff、17 = 時間、19 = 強さ。

## 6. Derived Field（完了 2026-12-09）

- ノード `WorldFieldDerived`、`source`（元）: 0 **Ribbon**（このエフェクトの CPU パーティクル システム `system` の粒を生まれた順につないだ線）、1 **Topology**（トポロジー `topology` の線）。Radius、Strength。
- **専用の kind は作らず、既存の Collect Libera Particles（Ribbon 形）に下ろす。** k 番目の Derived ノードは内部タグ `_libera.derived.d<k>` を読む行になり、`selfOnly`（同じインスタンスの source だけ）、Exclude this effect は切。
  - Ribbon: 指定したシステムがその内部タグを持つ（`WorldFieldTable.SystemTags`。Write to World Field が切でも付く）。
  - Topology: PointSetTable.Extract が隠し Point Set `_libera.derived.<Field 名>`（Topology Points、内部タグ付き）を足す。Topology Points の点は帯（strip）ごとに id を 1 つ飛ばすので、リボンが別の線とつながらない。
- `_libera` 以下のタグは作者が選べない（`LiberaTag.Error`）。ネイティブでも、内部タグしか持たない source は selfOnly でない読み手（Match: none を含む）から見えない。
- **Force**: Derived の行は「最寄りの点・線へ引く力 = Direction × Strength × Influence」を返す（パックのフラグ 4）。ほかの Collect Libera Particles の Force は今までどおり 0。
- 実データの確認: .NET `--world-fields`（自分の粒のリボンで Inside / Along、サンプル CpuPointSetTopology で（#368 までは FieldWebLines）粒がクモの巣へ集まる）。

## 7. Simulation Field（完了 2026-12-09）

- ノード `WorldFieldSimulation`、`solver`: 0 **Velocity**、1 **Fluid**。Offset、Half size（`extent`）、Cell size（`cell`）、Decay（秒、0 で残る）、Diffusion（0〜1）、Strength。入力ピン **Source**（Field）。
- 格子はバインド空間で軸平行、セル数は 1 軸 64、合計 32768 まで（コンパイラとネイティブの両方で検査）。状態は消費者（CPU パーティクル ワールド）の `Memory::velocity` に残り、毎回の bind で 1 ステップ進む（dt は最大 0.1 秒。時間が戻るとやり直し）。
- 1 ステップ: (1) 各セル中心で Source の Force × dt を足す (2) セミラグランジュ移流 (3) 6 近傍の平均へ Diffusion だけ寄せる（壁の外は静止） (4) Fluid ならヤコビ法 20 回で圧力を解き、発散を取り除く (5) Decay。Simulation の Source に Simulation はつなげない。
  - 実装（#298）: `Core/Source/Fields/LbWorldFieldSimulation.cpp`。格子は外側に 1 セルの縁（静止）を持つので、隣を読むときに範囲を調べない。作業用の格子は Frame が持って使い回す。計算の順番は縁の無い式と同じで、結果のビットも同じ（`liberafx_world_field_grid_tests` が素朴な実装と比べる）。
- 読み: 三線形補間で Velocity、Force = Velocity × Strength、Influence = min(1, |Velocity|)、Inside = 箱の中。
- GPU: CPU が進めた格子を Linger と同じブロック（20 語目）で詰め、シェーダーは同じ補間（`LiberaWorldFieldGrid`）で読む。
- **Fluid 2D / 3D の速度を World Field として出すこと**（エンジンの GPU 格子の読み戻し）は、この Simulation Field（CPU の小さな流体）で代わりにした。エンジンの流体の公開は §7.1 の Fluid Field で行う。

## 7.1 Fluid Field（エンジンの Fluid 2D / 3D の速度、2026-12-09 決定）

- 決定: Fluid 2D / 3D の速度を、GPU で粗い格子に縮めて非同期で読み戻し、World Field の格子として読む（点に速度を足す案と両方案は採らない）。格子に密度も 1 チャンネル入れる。今の Fluid 3D の「密度の高いセルの点」（Collect Libera Particles 向け）はそのまま残す。
- 出す側: Fluid 2D / 3D ノードの **Write to World Field** とタグ（エフェクトのタグ ∪ ノードのタグ）。Fluid 2D にも Write to World Field を足す。
- 集める側: World Field グラフの新しいノード **Collect Libera Fluids**（`WorldFieldCollectFluids`、Kind 8）。タグの一致（Any / All / None）、Exclude this effect、Strength、流体の上限（Max fluids、1〜8、既定 4）。
- 読み: 各流体の箱の中で、セル中心のトリリニア補間。Velocity = 速度（m/s、ワールド）、Force = Velocity × Strength、Influence = min(1, 密度)、Inside = 箱の中、Direction = 速度の向き、Count = 中にいる流体の数。複数の流体が重なるときは速度を足し、Influence は最大（順序に依存しない）。
- 格子: コンパイラが整数の縮小率 f を決める（f×f×f の平均。2D は f×f）。1 軸 64 セル、合計 32768 セル以下になる最小の f。2D は平面のまわりの箱で、厚みは設定 `fieldDepth`（#455）。
- 配信: `GpuFluidProgram` / `GpuFluid3DProgram` の `fieldGrid`（tags、factor、dims の 3 つ）。エンジンは設定から同じ f と dims を計算して照合する（`liberafx/engine/Fields/LbFluidField.h`）。箱（ドメイン内の最小と大きさ、2D の厚み）もエンジンが設定から求める。
- シェーダー: Fluid 2D / 3D に カーネル `FieldGrid`（粗いセルごとに速度（ドメインの軸）と密度を平均）を足す。出力は新しいバッファではなく Divergence の作業領域（フレームのステップの後に書き、次のステップの Divergence パスが上書きする）に、x + cx·(y + cy·z) の順で float4 / セルとして書く。f はシェーダーが Grid から求める。
- エンジン: だれかが読んでいる間だけ（`libera_spawnable_host_fluid_field_source_readers`）、フレームのステップの後に 1 回 FieldGrid を回す。CPU の読み手がいるときだけ非同期で読み戻す（3 本のリング、空きが無ければ飛ばす。2〜3 フレーム遅れ）。届いた格子を C ABI `libera_spawnable_host_set_fluid_field_source`（ドメイン→エフェクト（世界）の行列、ドメイン内の箱の最小と大きさ、dims、セルごとの float4）でホストへ渡す。
- Core: ホストが流体ソースを持ち、Frame がタグで照合して Collect Libera Fluids に結ぶ。速度はキャプチャのときにワールドの軸へ回す。GPU の読み手には、流体ごとに見出し（28 語: ワールド→格子の行列、dims、セルの場所、速度をワールドへ回す行列）だけを詰める（WorldField.lsl の同じ補間）。
- GPU の読み手（#455、[fluid-fields.md](fluid-fields.md)）: 格子は CPU を通らない。ホストは流体の格子に番号を付け（`SpawnableHost::setFluidGrid`。Core の `GpuSource` が呼び、C では `LiberaGpuSourceState` の `grid`）、読み手のブロックの 31 語目が「要る格子の一覧」を指す。エンジンはその流体が進んだ後に、見出しを格子と同じフレームの行列で書き（`world_field_pack::placeFluidGrid`）、格子をブロックの後ろへ GPU で写す。同じエフェクトの粒はそのフレームの格子を読む。別のエフェクトの読み手と、流体が読み手のときは、順番が決まらないので 1 フレーム前の格子を読む（流体が「前の格子」を 1 枚持つ。間に合わない読み手が現れてから）。表は `gpu::FluidGridShare`（Unity は `LiberaFluidGrids`）。格子が無い流体と、つぶれた行列の流体は止まって見える。格子の大きさの上限は `LbFluidField.h` の 1 か所: CPU 用は各軸 64・全体 32768 セル、GPU 用は各軸 256・全体 262144 セル（Fluid 3D は 64³、Fluid 2D は 256²）。カーネルは `FieldGrid`（CPU）と `FieldGridGpu`（GPU）で、同じ作業バッファーに書くので、両方が読むときは CPU の読み戻しを先に積む。Fluid 2D の厚みは、どちらの格子でも設定 `fieldDepth`（0 = どれだけ離れていてもよい）。セルの 4 つ目の数は密度と温度を 15 ビットずつ詰めたもの（`gpu::packFluidCell`）。
- 費用: 使われていなければゼロ。CPU が読んでいる間、1 流体あたり 1 フレーム最大 32768 × 16 バイト ≈ 512 KB（float）の読み戻し。GPU の読み手は、GPU の中の写しを 1 回（最大 262144 × 16 バイト = 4 MB。置き場所も読み手ごとに同じだけ要る）。エディターの収集ノードに「GPU 読み戻し · 2〜3 フレーム遅れ · 約 N KB/フレーム」を表示する（このエフェクトの一致する流体から計算）。
- 実装（2026-12-09）: Core `LbWorldFieldFluids.cpp`、C ABI、各エンジンの読み戻し（UE `FLiberaGpuFluidField`、Godot `LiberaFxGodotFluidGrids`、Unity `LiberaFluidGrids.cs`。3 つとも Core の `LbGpuSource.h` が読み戻しを決めて解く、foundation-2.md §2.2）。登録は最初に静止した格子（速度 0）で行い、次の進行で集められたかを知る。集められている間は新しい格子を渡し、集められなくなったら静止した格子に戻す。
- テスト: ネイティブ `liberafx_world_field_fluids_tests`、`--world-fields`（`WorldFieldTests.Fluids.cs`）、`Tests/Engines/fluid_field.py`（フィクスチャは `--world-field-fixtures` の `fluid-field.txt`）。

## 8. 未決事項

- Composite に B 側の連鎖（木の形）を許すか。今は A を通す鎖だけ（最大 8 段）。
- Composite / Procedural / Simulation に公開タグを付けて世界へ出すか。今はエフェクトの中だけ（Primitive だけが公開する）。
- Procedural Noise は CPU と GPU で同じ式（float）だが、ビット単位の一致は保証しない（テストは許容誤差で比べる）。
- エンジン（UE / Unity / Godot）での確認は、すべての種類がそろってから一度に行う（2026-12-09 の方針）。

## 9. 検証

- ネイティブ: `WorldFieldKindsTests`（Primitive のローカル読み取り、Composite の 5 演算と連鎖、Noise の決定性・シード・発散ほぼ 0・時間で流れる、Gradient / Radial、Simulation の加速・保持・減衰・巻き戻し、Fluid で発散が減る、selfOnly と内部タグ、Derived の Force、GPU の詰め方）。
- .NET `--world-fields`: 表の読み取り（ワイヤ、連鎖の平坦化、エラー）、Derived の下ろし方と隠し Point Set、ネイティブで粒が読む値（Composite Add / Multiply、Primitive、Simulation、Derived Ribbon）、サンプル 3 つの動き。
- `--shader-sdk`: DXC ですべての HLSL 出力がコンパイルできる。

## 10. Local Field の種類（#120、2026-12-11）

Local Field（エフェクトの中だけで読む Field）に、World Field と同じ種類の Field を置けるようにした。エフェクトの中で閉じた力場（自分の粒を渦に巻く、親の爆発の形で子を押す）を、タグ無しで同じ部品から作る。第 1 段階は粒から作る Field 以外。第 2 段階（§10.6、2026-12-11）で粒から作る Particle Field を足した。

### 10.1 決定事項

1. **種類:** Primitive（Sphere / Box / Capsule、Shell / Growth / Delay）、Procedural（Noise / Gradient / Radial）、Composite（Add / Multiply / Blend / Max / Min）、SDF（形・Bake 済みの SDF）、Derived（同じスコープの CPU パーティクルの Ribbon、Topology の線、曲線 Point Set）。
   - 入れないもの: Collect 系（Libera Particles / Fields / External / Fluids）と Scene Depth はタグやエンジンで世界から集めるので World 専用。Simulation は消費者（CPU ワールド）ごとに格子を進めるので、子インスタンスが多いと格子も増える。issue の一覧にも無いので入れない（必要になったら上限と一緒に決める）。
   - 粒から作る Field（密度・速度・カスタム属性を格子に集める）は第 2 段階の **Particle Field**（§10.6）。World と Local の両方で使える。
2. **共有のしかた:** 同じノード定義を使う。node JSON の `places` に `localField` を足した（#121。新しい場所 `localField` = スコープの Local Field グラフ）。Local 専用の薄いノードは作らない。メニュー、貼り付けの赤枠、MCP の一覧はこの places から決まる。
   - Local Field グラフに置いた Field は公開タグを持たない。グラフの画面はタグのメニューを出さず、コンパイラは貼り付けで残ったタグを無視する。
   - Primitive の Physics と Linger は世界に書くので、Local ではコンパイル エラー（「World Field を使う」と案内）。
3. **読める範囲:** 今の Local Field と同じ。自分のスコープと上のスコープ（親から Root まで）の Field を読める。兄弟・子のスコープの Field は読めない（コンパイル エラー。読み手、Field、両方のスコープ名を出す）。
   - **CPU パーティクルも読める。** World Field ノード（`CpuParticleWorldField`）で名前を指定する。GPU パーティクルは同じ `worldField` 命令、Fluid の Pushed by と Collide も同じ名前で読める。
   - **名前で読む（id ではなく）理由:** すべての読み手（CPU の World Field ノード、GPU の `worldField` 命令と GPU プログラムの `WorldFields` 名前表、Fluid の Pushed by、Collide）が、Field 名で Field 表の行を引く。World と Local を同じ名前空間にすれば、読み手を一つも変えずに Local を読める。そのため **Field 名は World と Local を合わせてエフェクトの中で一意**（重複はコンパイル エラー）。issue の「id で参照」は、パッケージの Local Field 表が行ごとにノード id を持つことで満たす（エディターの読み手は名前、パッケージは行番号と id）。
4. **遅れ:** 目標は 1 フレーム以内。
   - Primitive / Procedural / Composite / SDF: 同じフレーム（読み手の bind で評価する）。ノードに「Local Field · 同じフレーム」。
   - Derived: World の Derived と同じく、フレーム開始時に取り込んだ粒（前のフレームの位置、field-core の `PreviousFrame`）を読む。自分の粒で作った Field を自分が読む循環もこれで切れる。ノードに「Local Field · フレーム開始時の粒を読む · 1 フレーム遅れ」。
   - GPU で作った Field を CPU が読む場合（§10.6 の GPU の粒から作る Field、Local の Fluid）: ノードに「GPU 読み戻し · 2〜3 フレーム遅れ · 約 N KB/フレーム」（Collect Libera Fluids と同じ文言と計算）。GPU の粒から作る Particle Field のノードと、その Local の読み手に出す。
   - **時間補間はしない。** 補間は届いていない未来の値を推し量ることになり、遅れを隠すうえ決定性も崩す。遅れはそのまま表示する。
5. **パッケージ:** World Field の Field 表の書式はそのまま（行の書き方も World と同じ。分岐しない）。
   - Local の行は World の行の後ろに並ぶ（スコープはルートから深さ優先、各グラフの中はノードの順）。Field 表はエフェクトで一つなので、行番号と GPU の名前表はどのスコープでも同じ。`GpuWorldFieldBinding` も Fluid の読み方も変えていない。
   - 各スコープの CPU パッケージの最後（Point Set 表の後）に **Local Field 表**: 個数 u32、Local の行ごとに（行番号 u32、ノード id 16 バイト、深さ u8）。深さ = そのパッケージのスコープから何段上のスコープの Field か（0 = 自分）。`0xFF` = このスコープからは読めない（作らない）。行はどのスコープも同じで、深さだけがスコープごとに違う（＝ issue の「スコープごとの localFields 表」）。
   - コンパイラ: `WorldFieldTable.Extract` が World のグラフの後に各スコープの Local Field グラフを読む（`WorldFieldTable.Local.cs`）。`ValidateLocalReads` がスコープの規則を検査し、Local Field グラフの入れ物は Field 表を作った後で取り除く（`GraphLayers.StripLocalFields`）。各スコープのパッケージには `VfxCompileOptions.FieldScopes`（自分、親、…、Root）を渡す。

### 10.2 ドキュメントの形

- Local Field グラフは、スコープのグラフ（Effect Graph のルート、または Spawnable Group のグラフ）の直下にある隠しの入れ物 `LocalFieldLayer`（1 スコープに 1 つ）の子グラフ。場所は `localField`。World Field グラフと同じく、キャンバスには出ない（`GraphLayers.IsHidden`）。
- `GraphLayer.LocalField` のグラフは、World Field と同じ上から下のカードの流れ（`LayerFlowView`）で開く。
- **フルイドと Flow Map Field も Local Field グラフに保存する（#183、2026-12-15）。** 以前は UI では Local Field なのに、Fluid 2D / Fluid 3D / Flow Map Field はスコープのグラフ（Effect Graph のルートか Spawnable Group の直下）に保存していた。今は places が `localField` だけで、置き場所を決める Owner Matrix・Transform・Matrix Compose・Matrix Multiply も `localField` に置ける。
  - 読み取り: `LocalFieldScopes` は各スコープの `Fields`（フルイドと Flow Map）も `Kinds`（Field の種類）も、同じ入れ物の子グラフから読む。`LocalFieldEntry.ParentPath` は［スコープの道、入れ物の id］。
  - コンパイル: 入れ物を分けるのは `LocalFieldLowering.Hoist` の 1 か所（`SpawnableGroupPackage` で、Reroute と変数を処理する前）。フルイドと Flow Map と、それに線をつないでいるノード（行列）を、ノード id のままスコープのグラフへ移す。Field の種類は入れ物に残り、今までどおり Field 表になってから `StripLocalFields` で消える。その後の GPU プログラム、Flow Map の lowering、Owner Matrix の経路は変えていない（パッケージの中身は前と同じ。フルイドの 8 つの過去資産は、ノード数のほかは同じ値）。
  - 古い形式は読まない: スコープのグラフに残ったフルイドは `NodeAvailability` で「Effect Graph では使えない」とノード名つきのビルド エラー。`GraphLayers.Validate` はコンパイル後のグラフのため、Effect の層のフルイドを構造のエラーにはしない（置き場所の判定は places の仕事）。
  - エディター: 追加は Local Field グラフの Add Node だけ（Local Field 画面の「+ Fluid」系の専用メニューは消した）。フルイドのカードは「グラフを編集」とダブルクリックで Fluid Flow を開く。Fluid Flow の描画の接続先は、入れ物を持つスコープのグラフから探す（`CreateFluidScopeSnapshot`）。サンプルの貼り付け（`PasteDocument`）は、Effect 側と Local Field 側で同じ新しい id を使い、パーティクル → フルイドの参照を保つ。

### 10.3 ランタイム（ネイティブ、CPU）

- `world_field::Definition::{local, localDepth, localId}`。`readLocalFields`（`LbCpuParticlePackage.cpp`）が Local Field 表を読み、行を検査する（Local の種類か、公開タグ・Physics・Linger が無いか、Composite が同じ側の行だけを使うか）。
- **世界に出ない:** Local の Primitive は `Attractor::local` を持ち、Collect Libera Fields（タグ無しを拾う Match: none も含む）とエンジンの問い合わせ（Receiver）は見ない。読むのは自分の消費者の bind だけ（今までの Primitive の自己読み取りと同じ、定義のポインタで照合）。`publishesFields` も Local を数えない（エフェクトを生かし続けない）。Local の Primitive だけでは CPU ワールドを作らない（`NeedsWorld`）。
- **時間:** Local の Primitive は持ち主のスコープの年齢で時間の形・Growth・Delay を数える。`SpawnableHost::captureWorldFields` が子インスタンスごとに、親インスタンスの鎖（子の `ownerTag` = 親の `scopeTag`）から［自分、親、…、Root］の年齢を作り、`CpuParticleWorld::captureWorldFields(…, scopeTimes)` に渡す。深さ `0xFF` の行は作らない。Procedural の流れる時間は World と同じくエフェクトの時間。
- **World の Primitive はルートだけが公開する**（#382）。Field の表は全スコープの CPU ワールドが同じものを持つので、公開を全部に任せるとインスタンスの数だけ重なる。グループの中の直接の読み取りは、定義のポインタか表の行番号で照合する。グループを生かし続けることもない。
- **場所:** World Field と同じ（エフェクトの空間で `offset`）。子スコープが親の Local Primitive を読むときも同じ位置。
- 評価は World Field と同じ関数（`Frame::bind` / `sample`）。同じグラフを World に置いても Local に置いても、CPU の読み手が読む値はビット単位で同じ（`--local-field-kinds` で確認）。

### 10.4 GPU

- Local の行は Field 表の行なので、CPU ワールドの GPU パック（`world_field::pack`、`LbWorldFieldPack.h`）にそのまま入り、`WorldField.lsl` の同じ評価で読む。GPU パーティクルが読む行には `Gpu` フラグが立つ（`GpuWorldFieldBinding.Bind`）。シェーダーは変えていない（再生成は不要）。
- エンジン: 追加のグルーは要らない。エンジンはスコープ（インスタンス）ごとに `worldFieldGpuData` を取って GPU に上げている（既存の World Field と同じ経路）ので、子スコープの GPU パーティクルは子インスタンスの CPU ワールドが詰めたデータを読む。エンジンでの確認はまだ（§10.7）。

### 10.5 エディター

- Local Field 画面: 各スコープの列に「Local Field グラフ」カード（◇ Field 名と種類の一覧、「グラフを編集」）。グラフが無ければ最初の「グラフを編集」で作る（Undo できる）。
- グラフの中: メニューは places で Local の種類だけ。Inspector は World と同じ。タイトル「Local Field · スコープ名」。
- 読み手: Add Node ▸ Field ▸ ◇ 名前 に、今のスコープから読める Local Field も並ぶ。GPU の `worldField` の Inspector の一覧（`ReadableFieldNames`）も同じ。GPU パーティクルの Local Field カードに「World Field で読める Local Field グラフの Field」を表示。
- CPU の World Field ノードが Local Field を読むと、ノードに遅れ（§10.1 の 4）を表示する。
- MCP: `libera_graph_enter` に `"localField"` を渡すと、今のスコープの Local Field グラフを開く（無ければ作る）。`libera_graph_list_node_types` は places でそのグラフの種類だけを返す。

### 10.6 第 2 段階: 粒から作る Field（Particle Field、2026-12-11 実装）

- **ノード:** Field の新しい種類 **Particle Field**（`WorldFieldGather`、Kind 10、`Editor/Assets/Nodes/WorldFieldGather.json`）。places `field` と `localField`。パラメーター: Field 名、Particle system（同じスコープの CPU / GPU パーティクル システムの名前。World Field グラフならルート）、Gather（Density / Velocity / Attribute、enum `WorldFieldGatherChannel`）、Attribute（GPU は属性の名前、CPU はカスタム スロットの番号）、Attribute lanes（CPU だけ、1〜3。GPU は属性の型から）、Offset、Half size、Cell size、Full density（1 セルの粒の数。影響度 = 粒の数 ÷ Full density、1 まで）、Strength。
  - 元のシステムは名前で、Field のスコープ（Local ならその Spawnable Group、World ならルート）の中から探す（グラフ グループの中も。入れ子の Spawnable Group とレイヤーは見ない）。無い・同名が 2 つ・CPU の Attribute が番号でない・GPU の属性が無いか float 系でない、はコンパイル エラー。
- **力:** Density は密度の勾配を下る向き（混み合ったセルから押しのける）。中心差分 / (2 × cell)、箱の外は 0。Velocity と Attribute は平均 × min(1, 密度 / Full density)（粒が少ないセルでは弱まる）。Force = xyz × Strength、影響度 = min(1, 密度 / Full density)。
- **格子:** 軸平行の箱（中心 = Offset、エフェクトの空間。bind の世界で軸平行）。dims = ceil(2 × Half size / cell)、1 軸 64、合計 32768 まで（コンパイラとネイティブで検査）。1 フィールドが集める粒は 65536 個まで。CPU は ID の小さい順に打ち切り（`truncated`）、GPU はスロットの先頭から 65536 個（どちらも超えたぶんは捨てる）。
- **CPU と GPU で同じ結果にする方法:** 各粒を周り 8 セルへ cloud-in-cell の重みで足すとき、**固定小数点の整数で足す**（`Core/include/liberafx/engine/Fields/LbParticleField.h` の `scatter`、`GpuFieldGather.lsl` は同じ式）。セル 1 つは 4 語（重み u32、値 i32 × 3）。
  - 設計時の 2^16 / 2^10 / ±512 では 65536 粒で int32 があふれるので、**重み = floor(w × 2^15 + 0.5)（u32）、値 = floor(clamp(v, ±511) × w × 2^6 + 0.5)（i32、u32 のビットで足す）** にした。65536 × 2^15 ≤ 2^31、65536 × 511 × 2^6 < 2^31。非有限の値は 0。
  - 整数の足し算は順番に依存しないので、CPU（どの順でも）と GPU（`InterlockedAdd`）でビット単位で同じ格子になる（ネイティブ `liberafx_world_field_gather_tests` で前後逆順・シェーダーの式の写しが一致、GPU の格子を渡すと CPU と同じ）。
  - 読み: 格子は 1 枚の Fluid Field（`world_field::Fluid`）に直して、`CollectFluids` と同じ `sampleFluids` で読む。GPU のパックも Kind 語 8（CollectFluids）・格子 1 枚として書くので `WorldField.lsl` は変えていない。
- **遅れ:**
  - CPU 粒 → 読み手（CPU / GPU / Fluid forces / Collide）: フレーム開始時に取り込んだ粒（1 フレーム）。自分の粒で作った Field を自分が読む循環もこれで切れる（ダブルバッファは要らない）。ノードに「Particle Field · フレーム開始時の CPU パーティクルを読む · 1 フレーム遅れ」。
  - GPU 粒 → 読み手: エンジンが GPU で集め（SDK モジュール `GpuFieldGather`、Clear と Gather）、非同期で読み戻して（リング 3 本、空きが無ければ飛ばす。待たない）`libera_spawnable_host_set_particle_field_source(host, source, field, dims, cells)` で渡す（2〜3 フレーム）。ノードに「GPU 読み戻し · 2〜3 フレーム遅れ · 約 N KB/フレーム」（N = セル数 × 16 / 1024）。
  - **決定: GPU 粒 → GPU 読みも読み戻しを通す（2〜3 フレーム）。** 設計の「同じフレームで先に集めるパス」は、読み手の GPU パック（CPU ワールドが詰める `worldFieldGpuData`）とは別の格子の受け渡しが要り、エンジン 3 つで別経路になる。まず 1 経路にそろえた（残り）。
  - 時間補間はしない（§10.1 の 4）。
- **GPU の受け渡し:** コンパイラ（`GpuParticleFieldBinding`）が GPU プログラムに `particleFields`（行、`boxMin`、`cell`、`dims`、`channel`、`customOffset`、`customWidth`）を付ける。エンジンは行ごとに source を登録（ゼロの格子）し、`libera_spawnable_host_particle_field_source_collected` が真のあいだだけ集める（読み手がいなければ GPU の仕事も読み戻しも無い）。格子の行は `particle_field::gridFromSimulation(fieldDraw, boxMin, cell)`。ホストは同じ（インスタンス、行）の格子を全部足す（dims が違うものは捨てる）。インスタンスが消えた source は外す。
- **CPU の元:** システムに内部タグ `_libera.gather.r<行>` を付け、Frame の取り込みで粒の位置（と Velocity / Attribute の値、`addGatherValues`）を持つ。bind で同じインスタンスの粒だけを散らし、（インスタンス、行）ごとにフレームの中でキャッシュする。
- **パッケージ:** Field 表の行の後ろに u8 source（0 CPU / 1 GPU）、u8 channel、u32 attribute（CPU のスロット）、u8 width（Attribute 以外は 0）、f64 cell、f64 fullDensity。CPU の元は内部タグ 1 つ、GPU の元は問い合わせタグ無し。公開タグは持たない。
- **エンジン:** UE（`LiberaGpuEffectRuntimeSources.cpp`）、Godot（`LiberaFxGodotGpuSources`）、Unity（`LiberaGpuParticleRuntime.Sources.cs`）。どれもコンパイルだけ確認（エンジンでの実行は未確認、§10.7）。
- **サンプル:** `FieldParticleVortex`（Spin が回す Swarm の速度の Particle Field を Dust が読み、Swarm の起こす風で回る）、`FieldParentExplosion`（ルートの Local Particle Field Wake を子の Spawnable Group の Debris が読み、親の爆発の火の粉に押し流される）。

### 10.7 検証と残り

- 検証: .NET `--local-field-kinds`（places とメニュー、Local Field グラフの編集・Undo・MCP、読める名前、Field 表と各スコープの CPU パッケージの Local Field 表の深さ、名前の重複・Physics・ほかのスコープの粒の Derived・Collect のエラー、兄弟と親からの読み取りの拒否、World と Local で CPU の値が同じ（Composite / Primitive / SDF）、Local Derived の Ribbon と 1 フレーム遅れの表示、GPU の読み手の `Gpu` フラグと兄弟からの拒否）、ネイティブ `WorldFieldKindsTests`（`localPrimitiveStaysInside`: Match: none の Collect と問い合わせに出ない）、`--node-availability`（`localField` の場所）、`--world-fields`。
- Particle Field（§10.6）の検証: ネイティブ `liberafx_world_field_gather_tests`（順番に依存しない・シェーダーの式と一致・上限と打ち切り・キャッシュ・GPU の格子と CPU が一致・Fluid としてのパック）、.NET `--local-field-kinds`（行とタグ、エラー、自分の粒の密度で押しのける、World と Local で同じ値、GPU の `particleFields`、遅れの表示）、`--world-fields`（2 つのサンプル）、`--past-assets`。
- 残り: 子インスタンスでの Local Primitive の時間（親の年齢）はエンジンと .NET の実行で未確認（ネイティブの鎖の作り方だけ）。エンジン（UE / Godot / Unity）での GPU の読み取りの確認。Particle Field の GPU の集めるパスと読み戻しのエンジンでの実行（3 エンジンともコンパイルだけ）。GPU 粒 → GPU 読みを同じフレームにする経路。密度でよけるサンプル。

## 11. One search for a World Field card (#520, #521, #523, 2027-01-02)

A card searched its Field again for every output that was wired. Now a card is one search, and it can be switched off.

**What the author sees.** The card World Field has two inputs: **Position** (#562: the place that is read, without a wire the particle's own) and **Enabled** (a Bool, on).
Off means that no search runs: every output is as with nothing near, so Influence, Force and the others are 0, Distance is the Field's radius and Nearest Point is the
place. A Composite has no radius of its own and gives the one of its first Field. It is the same in Spawn and Update, for World and Local Fields. Two cards are two searches, also with the same Field and place.

**CPU.** One output at the particle stays the small read it was (0x70, 0x72, 0x75), so the packages of such effects are the same bytes. Everything else is one instruction
**0x7A**, `CpuParticleWorldFieldValues`: the bits of the wanted outputs (bit 17: the graph gives the place), the Field, the place, Enabled. It gives four numbers, three Vector3 and one colour; a
card with more begins a second search. 0x77 to 0x79 (one output at a place) are gone and their numbers stay unused. `world_field::sample` gives the same bits for a part
whatever else is asked for (`NodeBodyBitsTests`), so no value changes. `world_field::nothingNear` has the values of a card that is off.

**GPU.** `WorldField` (54) has an optional Bool input **skip**, and `WorldFieldOutput` (91) takes a further output from the search right before it: the interpreter and a
written shader keep that one sample in a local variable. The operators of a card have its id (`GpuNode.Search`), and `GpuIr.Lower` writes them behind each other. The flag `follows` of
`Operations.json` says that an instruction needs the one before it, so `IrPasses.ShareEqual` takes a search away only together with all that follow it. Core refuses a packet in which an output does
not follow a search of its Field. Scene Depth has the same skip. Collide Field needs the distance, the normal and more of one place, and is one search too.

A new instruction and an input that may be missing do not change the contract of the packets: packages from before play as they are, and an engine without 91 names it.

**Not measured yet:** the time of the samples that read several outputs (FieldActorSwarm 9 reads to 3 searches, CpuDroneShowBreak 4 to 2, FieldPlasmaBall 2 to 1, on the GPU GpuRibbonDust 2 to 1 and Fluid3DWorldField 2 to 1), and of
the interpreter with the kept sample in it.

**Tests.** `--world-field-searches` (values and number of searches, CPU and GPU), `liberafx_node_body_bits_tests`, `liberafx_gpu_payload_tests`, `liberafx_gpu_particle_record_tests`, `--vela` and `Tests/Engines/field_reads.py`.
