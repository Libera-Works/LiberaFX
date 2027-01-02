# Ribbon-Driven Spatial Particle Interaction
## Ribbon を介した空間的 Particle 相互作用 — 構想・設計課題・ロードマップ

- Status: 2027-01-02: 一部は実装済み。CPU の粒のリボンは Field（Derived Field、Line Velocity）になり、CPU と GPU の粒が読める。サンプルは CpuRibbonGlow と GpuRibbonDust。動くリボンに Field がついていくことは `WorldFieldTests.MovingRibbon` が確かめる。まだないもの: GPU の粒のリボンを元にすること、航跡の減衰、影響範囲の表示
- Category: Particle / Topology / Spatial Query / Field / CPU-GPU Interoperation
- Related: #81, #82, #83, #68
- Created: 2026-12-03

---

## 1. 目的

本ドキュメントは、LIBERA FX で実現したい高度なリアルタイム VFX 表現のひとつとして、**大量の Particle 群の中を Ribbon が移動し、その Ribbon に近接する Particle が反応する表現**を記録する。

代表的なイメージは次のとおり。

- 大量の Particle が空間内に存在し、GPU Particle などで高密度にシミュレーション・描画されている。
- 別の Particle 群、または別の生成・シミュレーション過程から作られた Ribbon が、その Particle 群の中を流れるように移動する。
- Ribbon の近くを通過した Particle が発光する、色を変える、速度を変える、Ribbon に引き寄せられる、Ribbon の流れに沿って動く、あるいは一定時間反応を保持する。
- Ribbon と Particle 群の相互作用が、単なる描画上の演出ではなく、シミュレーションや後続の表現にも利用できる。

これは単一の Renderer の追加ではない。異なる Particle System、Topology、空間検索、Field、CPU/GPU Simulation が連携して、ひとつの空間的な表現を成立させるための機能群である。

本件は将来の制作能力として記録するものであり、現行実装がすでにこの一連の機能を提供しているという意味ではない。

## 2. 目指す表現

### 2.1 基本シナリオ

1. GPU Particle が大量に存在する。
2. Ribbon がその空間を横切るように移動する。
3. Ribbon の中心線または表面と、各 Particle の位置との距離を評価する。
4. 影響範囲に入った Particle を特定する。
5. 近接度・通過速度・方向・経過時間などに応じて反応量を決める。
6. Particle の Emission、Color、Velocity、Force、Size、Custom Attribute などへ反映する。
7. 必要に応じて反応を時間的に減衰させ、Ribbon が通過した後にも余韻を残す。

### 2.2 表現のバリエーション

- **Glow Response**: Ribbon の近くの Particle が発光する。
- **Color Response**: Ribbon の種類や属性に応じて Particle の色が変化する。
- **Velocity Response**: Ribbon の進行方向へ Particle が流される。
- **Attraction / Repulsion**: Ribbon へ引き寄せられる、または押し出される。
- **Wake / Trail**: Ribbon が通過した場所に反応の軌跡が残る。
- **Propagation**: 反応した Particle から、その近傍 Particle へ反応が伝播する。
- **Wave Front**: Ribbon の進行に応じて波状の反応が広がる。
- **Localized Distortion**: Ribbon 周辺の Particle 群の密度や配置が変化する。
- **Multi-Ribbon Interaction**: 複数 Ribbon が同じ Particle 群に異なる影響を与える。
- **Cross-System Interaction**: Ribbon と反応対象 Particle が異なる Particle System に属する。

重要なのは Ribbon が Particle を描画するためだけの線ではなく、**空間内を移動し、周囲に影響を与える構造体・影響源として扱われること**である。この考え方は Ribbon に限らず、将来的には Particle、Mesh、Fluid、Geometry、Gameplay が提供する空間的な構造や状態にも拡張できる。

## 3. 必要となる機能領域

| 領域 | 役割 | 主な問い |
|---|---|---|
| Topology | Ribbon の接続・順序・分岐を表現する | どの点がどの点につながるか |
| Geometry / Spatial Representation | Ribbon を空間上の線分・曲線・表面として扱う | どこにどのような形状があるか |
| Spatial Query | Ribbon と Particle の近接関係を検索する | どの Particle がどれだけ近いか |
| Field | 空間的な影響を表現・配布する | その場所にどのような影響が存在するか |
| Particle Simulation | 影響を受けて状態を更新する | Particle がどう反応するか |
| CPU/GPU Interoperation | 異なる実行領域間で情報を受け渡す | 転送と同期をどう扱うか |
| Scheduling / Lifetime | 更新順序とデータ寿命を保証する | どの時点の情報を読むか |
| Authoring / Debugging | アーティストが構成・確認できるようにする | 何が影響しているかをどう理解するか |

これらをひとつの「Topology 機能」に押し込めない。Topology と Spatial Query と Field は関連するが、意味と責務が異なる。

## 4. Topology の役割と境界

### 4.1 Ribbon の構造情報

Ribbon は単なる Particle の配列ではない。少なくとも以下の情報を必要とする場合がある。

- 安定した Particle Identity / Handle
- 接続される Particle の組み合わせ
- 接続方向または順序
- 分岐・合流
- Trail / Chain などの関係種別
- Edge ごとの属性や重み
- Ribbon のグループ・スコープ
- Particle の生成・死亡・再利用に対する安全性

Ribbon の中心線を生成するために必要な順序と、周囲の Particle を検索するために必要な空間構造は別物である。

### 4.2 Topology と空間距離を混同しない

Topology が「A と B が接続されている」ことを示していても、それだけでは「Particle X が Ribbon に近い」ことは分からない。逆に、空間的に近い Particle が必ずしも Ribbon の構成要素であるとは限らない。

したがって次の関係は別々に扱う。

- Particle の親子関係・生成由来
- Topology 内の Node / Edge 関係
- Topology 同士の依存関係
- Particle Scope（Topology が対象とする Particle 集合）
- 空間的な近接関係
- Ribbon の幾何形状と空間的な影響範囲

### 4.3 複数 Topology と DAG との関係

同じ Particle System から複数の Topology を作り、異なる用途に利用できることが望ましい。

例:

- Trail Topology: Ribbon の順序と接続を構築する。
- Spatial Neighbor Topology: Particle 同士の近傍関係を構築する。
- Filtered Topology: 特定条件を満たす Edge / Node のみを抽出する。
- Propagation Topology: 反応伝播の対象関係を表現する。

Topology の生成・加工・合成を複数入力の DAG として構成する構想は #83 と関連する。ただし、**Topology DAG は処理・依存関係のグラフであり、Particle 間の近接関係そのものとは別のグラフ**である。

## 5. Spatial Query の役割

### 5.1 必要性

大量の Particle に対して、各 Particle と Ribbon 上のすべての Segment の距離を毎フレーム総当たりで計算する方法は、Particle 数と Ribbon Segment 数が増えるほど高コストになる。単純な全探索は概念上 O(ParticleCount × RibbonSegmentCount) となる。この方式を大規模なリアルタイム VFX の基本実装にしない。

### 5.2 Query の候補

- Point-to-Segment Distance
- Point-to-Polyline Distance
- Nearest Point on Ribbon
- Nearest Segment
- Radius / Range Query
- K-Nearest Query
- Closest Ribbon / Closest Branch
- Distance Along Ribbon
- Tangent / Direction at Closest Point
- Signed Distance（定義可能な場合）
- Overlap / Intersection
- Query Result Limit / Budget

Query 結果には単なる距離だけでなく、必要に応じて対象 Ribbon / Segment の Identity、最近接点、最近接点の方向・接線、Ribbon 上の正規化位置または距離位置、Query 対象の世代・Revision、結果の有効性を含める。

### 5.3 Spatial Acceleration

候補となる空間加速構造:

- Uniform Grid / Spatial Hash
- BVH / AABB Tree
- Segment BVH
- Grid / Voxel
- GPU 向け Spatial Hash / Grid
- Engine-provided spatial acceleration（portable な契約にできる場合）

どれかひとつを全用途に強制しない。Particle 分布、Ribbon の長さ、更新頻度、GPU 実行環境に応じて適切な方式を選べる余地を残す。

### 5.4 更新戦略

Ribbon が毎フレーム変形・移動する場合、Spatial Acceleration の再構築コストも問題になる。

- 毎フレーム全再構築
- 部分更新
- 移動量や形状差分に基づく更新
- 固定 Segment と動的 Segment の分離
- Query と構築の更新頻度を分ける
- 直前フレームの構造を再利用する条件
- 古い構造を読んだ場合の Revision / Stale 判定

正確性を損なう暗黙の古いデータ利用は避ける。許容誤差・遅延を使う場合は、明示的なモードとして扱う。

## 6. Field の役割

### 6.1 Ribbon から Field を生成する

Ribbon の影響を、Particle ごとの直接参照だけでなく、空間上の Field として表現することを検討する。

例:

- Ribbon Influence Field
- Ribbon Distance Field
- Ribbon Direction / Tangent Field
- Ribbon Velocity Field
- Ribbon Glow / Emission Field
- Ribbon Mask / Weight Field
- Ribbon Wake / Decay Field

Field は単なる Texture や Buffer ではない。意味・型・単位・座標系・空間領域・時間・所有権・更新方針を持つ空間データとして扱う。詳細な Field 全体構想は #82 を参照する。

### 6.2 Field の利点と限界

- GPU Particle が GPU 上で直接サンプリングできる。
- 複数の Particle System が同じ影響情報を利用できる。
- Ribbon 以外の Consumer も利用できる。
- 影響源と反応側の実装を疎結合にできる。
- 複数の影響源を Blend / Max / Add / Multiply などで合成できる可能性がある。
- 影響の時間的な減衰や蓄積を表現できる。
- 将来的に Gameplay / Fluid / World Provider と連携できる。

ただし Field 化は常に最適とは限らない。高精度の最近接 Segment 情報や Ribbon 上の位置が必要な場合、直接 Spatial Query の方が適切なこともある。Query と Field のどちらを使うかは、必要な情報・精度・更新頻度・共有範囲・性能から判断する。

### 6.3 Field Representation の選択

候補は 2D Texture、3D Texture / Volume、Sparse Grid / Sparse Volume、GPU Buffer、Structured Buffer、Analytic / Procedural Field、Engine-provided Field、Hybrid Representation。

表現形式は意味論から分離する。たとえば「Ribbon からの距離」という Semantic を、常に 3D Texture で保持するとは限らない。

### 6.4 Field の更新と時間

検討する契約:

- Current Frame / Previous Frame
- Simulation Time / Effect Time / World Time
- Producer 完了と Consumer 読み取りの順序
- GPU Barrier / Resource Transition
- Persistent / Transient Lifetime
- Revision / Version
- Stale / Invalid / Out-of-Bounds
- Resource Recreation / Device Loss
- Field Resolution と Sampling Error

毎フレーム CPU Readback を要求しない。GPU Particle が Field を読む場合は、可能な限り GPU 上で Producer から Consumer へつなぐ。

## 7. CPU / GPU の責務と相互運用

### 7.1 必須なのは意味論の共通化

CPU と GPU が同一のメモリレイアウトやデータ構造を使うことを必須条件にしない。

共通化すべきもの:

- Node / Edge の意味
- Particle Identity と Generation の意味
- Ribbon の順序・方向・分岐の意味
- Spatial Query の結果と境界条件
- Field Semantic / Type / Unit / Coordinate
- 更新タイミングと Revision の意味
- 無効値・範囲外・容量超過の扱い
- Capability と未対応時の診断

Backend ごとに異なってよいもの:

- メモリレイアウト
- Spatial Acceleration の実装
- Topology 構築アルゴリズム
- GPU Buffer / Texture の配置
- 同期・Barrier
- Shader / Kernel 実装
- 一時バッファと寿命管理

### 7.2 代表的な構成

#### Case A: CPU Ribbon → GPU Particle

Ribbon は CPU で構築・更新し、影響情報を GPU が利用可能な形に変換する。

候補:

- Ribbon Segment Buffer を GPU に Upload
- Ribbon を GPU Field に Rasterize / Voxelize
- CPU 側で影響 Field を生成して GPU に転送（コストと解像度に注意）
- GPU 側で Segment Buffer から Spatial Query

大量の GPU Particle の Position を CPU に読み戻す設計は避ける。

#### Case B: GPU Ribbon → GPU Particle

同じ GPU 実行領域で Ribbon と Particle を扱える場合、GPU Buffer / Field を直接共有する。ただし Producer / Consumer の順序、Resource Hazard、Buffer Lifetime、Particle 世代の整合を明示する。

#### Case C: GPU Ribbon → CPU Particle

CPU が GPU 上の全 Ribbon データを毎フレーム読み戻す設計は高コストになり得る。必要な情報だけを縮約して取得する、低頻度に更新する、または CPU 側に別の近似表現を保持するなどを検討する。どの方式でも遅延と精度を明示する。

#### Case D: CPU Ribbon → CPU Particle

CPU 上で直接 Spatial Query を行う。CPU 用 Spatial Acceleration を利用し、全探索を避ける。

### 7.3 Cross-Backend Topology は別の判断

CPU / GPU で同じ Topology の意味を理解できることと、CPU Particle と GPU Particle がひとつの Topology に混在して Edge を持つことは別の要件である。

初期段階では、Backend ごとの Topology / Particle Scope を維持しつつ、Field や明示的なデータ契約を介して空間情報を共有する構成が現実的である可能性が高い。

Cross-Backend Edge を許すかどうかは、必要なユースケース、データ転送、更新頻度、同期コストを評価して別途決定する。

## 8. 影響値と Particle Response

### 8.1 基本的な距離減衰

Ribbon からの距離を d、影響半径を r とした場合の単純な影響量の例:

- influence = saturate(1 - d / r)
- influence = pow(saturate(1 - d / r), falloff)

これは設計例であり、最終的な関数やパラメータ構成を固定するものではない。

### 8.2 Response の例

- Emission = BaseEmission + Influence × EmissionStrength
- Color = Blend(BaseColor, ResponseColor, Influence)
- Velocity += RibbonDirection × Influence × FlowStrength
- Force += AttractionDirection × Influence × ForceStrength
- CustomAttribute = Blend(Current, Target, Influence)
- ResponseState = max(CurrentResponse, Influence)

### 8.3 時間的な反応

Ribbon が通過した瞬間だけ反応させるのか、通過後に余韻を残すのかを選べる必要がある。

- Instant: 現在の距離のみで反応。
- Decay: 反応量を時間経過で減衰。
- Accumulate: 通過した影響を蓄積。
- Pulse: 時間的な波形を適用。
- Hysteresis: 進入と退出で異なる閾値を使う。

時間基準は Effect Time / Simulation Time / World Time のどれを使うか明示する。

### 8.4 複数影響源の合成

複数 Ribbon や別の Field が同じ Particle に影響する場合の合成規則を定義する。

候補: Add、Max、Min、Multiply、Average、Priority / Override、Weighted Blend、Per-Source Accumulation。

単純な加算では値が発散したり、影響源の数で結果が変わりすぎたりする。用途別に明示的な合成方式を提供する。

## 9. Authoring / UI の構想

アーティストが実際に使えるように、単なる技術的な Buffer Binding ではなく、意味の分かる制作体験にする。

### 9.1 Authoring 概念

- Influence Source: Ribbon など影響を与えるもの
- Influence Profile: 半径・Falloff・強度・方向など
- Spatial Query: 対象と検索方式
- Field Output: 空間影響の出力
- Particle Response: 受け手側の反応
- Blend / Combine: 複数影響源の合成
- Debug View: 影響範囲と Query 結果の可視化

これらの名称・UI 構成は設計段階で再検討する。

### 9.2 UI に必要な情報

- 影響源と対象 Particle System の参照関係
- 対象 Scope / Backend
- 影響半径・Falloff
- Query の最大件数・予算
- Update Frequency
- Field Resolution / Bounds
- Field Semantic / Type / Unit
- Producer / Consumer の更新依存
- CPU / GPU の転送が発生する箇所
- Capability / Unsupported / Degraded 状態

### 9.3 Schematic View / Graph 表示

Topology の処理依存、Field の Producer / Consumer、Particle Response の接続を視覚的に理解できることが望ましい。ただし、これらの意味をひとつの無差別なグラフに混ぜない。

- Operator / Processing Graph
- Topology Dependency Graph
- Particle Relationship Graph
- Field Resource Dependency Graph

それぞれの意味論を保ち、共通の Schematic 表示基盤を再利用する可能性を検討する。

### 9.4 Debug Visualization

最低限、次を確認できるようにする。

- Ribbon 中心線 / Segment
- Ribbon の影響範囲
- 最近接点と距離
- 対象 Particle と非対象 Particle
- Influence Value のヒートマップ
- Field Bounds / Resolution
- CPU / GPU の Producer / Consumer 関係
- Stale / Invalid / Overflow / Budget Exceeded
- Query / Field の更新タイミング

## 10. 性能・スケーラビリティ

### 10.1 避けるべき設計

- Particle × Ribbon Segment の無制限な全探索
- GPU Particle の全 Position を毎フレーム CPU Readback
- GPU / CPU 間の暗黙の同期
- Particle ごとの Engine Component / Scene Node の生成
- 毎フレームの不要な Buffer 再生成
- 古い Query 結果を有効な結果として黙って利用
- 無制限の Query 結果・Edge・Field 解像度
- Backend によって意味が変わる暗黙の近似

### 10.2 必要な予算

- Max Query Count
- Max Candidate Count
- Max Ribbon Segment Count
- Max Field Resolution / Voxel Count
- Max Active Influence Sources
- Max Topology Nodes / Edges
- Update Budget / Frequency
- Memory Budget
- Upload / Readback Budget
- GPU Dispatch Budget

予算超過時は、結果の切り捨て・近似・失敗のどれを選んだか診断可能にする。

### 10.3 精度と性能のトレードオフ

- Exact Nearest Segment
- Approximate Distance Field
- Lower Resolution Field
- Reduced Update Frequency
- Temporal Reuse
- Spatial Culling
- Hierarchical Query

近似を使う場合は、どの精度を失うかを把握できるようにする。

## 11. 更新順序・同期・データ寿命

この機能では、単に値を受け渡すだけでなく、どのフレーム・どの Simulation Step の情報を使うかが重要になる。

想定される依存関係:

1. Ribbon Producer が Particle / Geometry / Topology を更新する。
2. Ribbon の空間表現または Segment Buffer を確定する。
3. Spatial Acceleration / Query または Field を生成する。
4. Producer の完了を保証する。
5. Particle Consumer が Query / Field を読む。
6. Particle Response を更新する。
7. Renderer が更新後の Particle を描画する。

実際には CPU / GPU の組み合わせにより処理順序が異なる。Engine Adapter は Resource Transition / Barrier / Fence / Lifetime を担当し、Core は意味論と依存関係を定義する。

次を明確にする:

- 同一フレームの最新データか、前フレームのデータか
- Simulation Substep ごとに更新するか
- Render Frame ごとに更新するか
- Producer が停止・破棄された場合の Field / Buffer の扱い
- Consumer が先に評価された場合の扱い
- Resource Recreation 時の Revision / Generation
- 非同期処理中の旧データ参照
- Stop / Restart / Reset / Seek の挙動

## 12. エンジン非依存性

LIBERA FX の基本方針に従い、Core に Unity / Unreal / Godot 固有の API や GPU API を持ち込まない。

共通契約として扱うもの:

- Spatial Domain / Coordinate Space
- Unit
- Field Semantic / Data Type
- Query Semantics
- Topology Identity / Scope / Generation
- Update / Lifetime Contract
- Capability / Error Contract

Engine Adapter 側で扱うもの:

- GPU Buffer / Texture の確保と破棄
- Compute Dispatch
- Barrier / Resource Transition
- Engine Particle / World Data の接続
- Engine 固有の描画・Material 統合
- GPU Resource Lifetime / Fence

各エンジンで同じ意味の表現を提供することを目標とする。実装方式が異なることは許容するが、未対応機能を黙って無視しない。

## 13. 段階的ロードマップ案

この機能を一度に実装しない。既存の Topology / GPU Particle / Field の優先作業を尊重し、依存基盤が整った後に段階的に進める。

### Phase 0 — ユースケースと現状の棚卸し

- [ ] Ribbon の現行 CPU / GPU 構成と、実際に利用可能な出力を調査する。
- [ ] CPU / GPU Particle の位置・Identity・Custom Attribute へのアクセス経路を調査する。
- [ ] 既存 Topology の Query / Output / Scope の実態を調査する。
- [ ] 既存 Fluid 2D → GPU Particle Field / Flow Map の機能と、本件に再利用できる仕組みを分けて整理する。
- [ ] CPU / GPU / Engine ごとのデータ転送と同期境界を図示する。
- [ ] 最小のデモシナリオと性能目標を決める。

### Phase 1 — Ribbon Spatial Representation

- [ ] Ribbon を Query 可能な空間表現として扱う契約を設計する。
- [ ] Segment / Polyline / Curve のどの表現を Core 契約にするか決める。
- [ ] 最近接点・距離・接線・Ribbon 上の位置を取得する Query を設計する。
- [ ] Ribbon の変形・更新と Spatial Representation の Revision を整合させる。
- [ ] CPU で小規模な Query の正確性を検証する。

### Phase 2 — Spatial Query Core

- [ ] Point-to-Segment / Polyline Query を実装する。
- [ ] Radius Query と Query Budget を実装する。
- [ ] Spatial Acceleration の候補を比較し、最初の方式を選ぶ。
- [ ] Query Result に Identity / Generation / Revision / Validity を持たせる。
- [ ] 大量 Particle / 長い Ribbon の性能テストを整備する。
- [ ] 近接結果の境界条件・退化 Segment・空データを検証する。

### Phase 3 — 最小の Ribbon → Particle Response

- [ ] CPU Particle を Consumer とした最小の End-to-End 経路を作る。
- [ ] Ribbon の近接度を Emission または Custom Attribute に反映する。
- [ ] Falloff / Radius / Strength を Authoring 可能にする。
- [ ] Debug Visualization で影響範囲と対象 Particle を確認できるようにする。
- [ ] Stop / Restart / Reset / Particle Reuse を検証する。

### Phase 4 — GPU 向け Spatial Representation / Query

- [ ] GPU Ribbon の Segment / Geometry 情報を GPU 上で利用可能にする。
- [ ] GPU Particle の位置を CPU に Readback せずに Query できる構成を設計する。
- [ ] GPU Spatial Hash / Grid / BVH / Field などを比較する。
- [ ] Buffer Lifetime / Barrier / Fence / Dispatch Dependency を実装する。
- [ ] CPU と GPU の Query Semantic Conformance Test を整備する。
- [ ] 実エンジン上で大量 Particle の性能と画素結果を検証する。

### Phase 5 — Field Producer としての Ribbon

- [ ] Ribbon Influence / Distance / Direction などの Field Semantic を定義する。
- [ ] Field Bounds / Resolution / Coordinate / Unit / Time を定義する。
- [ ] Ribbon から Field を生成する Producer を実装する。
- [ ] Field Sampling と Blend / Falloff / Decay を実装する。
- [ ] Field Debug View を実装する。
- [ ] Field が Stale / Invalid / Out-of-Bounds の場合の診断を整備する。

### Phase 6 — GPU Particle Field Consumer

- [ ] GPU Particle が Ribbon Field を参照する。
- [ ] Emission / Color / Velocity / Force / Custom Attribute に影響を適用する。
- [ ] Producer / Consumer の GPU Resource Dependency を接続する。
- [ ] CPU Readback を発生させないことを確認する。
- [ ] 異なる Particle System / Scope 間での Field 共有を検証する。

### Phase 7 — 複数影響源・複合表現

- [ ] 複数 Ribbon / 複数 Field の合成を実装する。
- [ ] Add / Max / Blend / Priority などの合成規則を提供する。
- [ ] Propagation / Wake / Decay / Pulse を追加する。
- [ ] 複数の Consumer が同じ Field を利用できるようにする。
- [ ] Query / Field の予算と優先度を制御する。

### Phase 8 — エンジン間の機能整合

- [ ] Unity で同じ意味論・結果を確認する。
- [ ] Unreal Engine で同じ意味論・結果を確認する。
- [ ] Godot で同じ意味論・結果を確認する。
- [ ] 各エンジンの GPU Resource Lifetime / Synchronization を検証する。
- [ ] Editor / Runtime / Converter / MCP / Save / Undo / Redo を整合させる。
- [ ] Capability Matrix と制限事項を更新する。

## 14. 受け入れ条件案

### 機能

- [x] Ribbon が移動・変形しても空間 Query が正しい。
- [x] Ribbon の影響範囲内の Particle を特定できる。
- [x] 距離に応じた反応量を計算できる。
- [ ] Particle の Emission / Color / Velocity 等に反映できる。
- [ ] 反応の時間的な減衰を制御できる。
- [ ] 複数 Ribbon の影響を扱える。

### 性能

- [ ] 大量 Particle に対して無制限な全探索を行わない。
- [ ] Query / Field / Buffer の容量と予算が明示される。
- [ ] GPU Particle の全位置を毎フレーム CPU Readback しない。
- [ ] GPU 同期・転送・メモリコストを計測できる。
- [ ] 負荷超過時に結果が黙って壊れない。

### 正確性・安定性

- [ ] Particle Identity の再利用で誤った Particle に影響しない。
- [ ] Ribbon の破棄・再生成・分岐・空データを扱える。
- [ ] Query / Field の Stale / Invalid を検出できる。
- [ ] Stop / Restart / Reset / Seek で状態が破綻しない。
- [ ] CPU / GPU で共通の意味論を維持する。

### 制作体験

- [ ] アーティストが影響源・対象・範囲・反応を設定できる。
- [ ] 影響範囲と反応値を可視化できる。
- [ ] 未対応の組み合わせが明確に診断される。
- [ ] Save / Load / Undo / Redo / MCP が Authoring 内容と一致する。
- [ ] 日英 UI / Documentation / Sample が整備される。

### エンジン対応

- [ ] Unity / Unreal / Godot の対応範囲を明示する。
- [ ] 実際のエンジン上で描画と Simulation の結果を確認する。
- [ ] 未検証の Engine / OS / GPU API を対応済みと表記しない。

## 15. 既存 Issue との関係・スコープ境界

本件は既存 Issue の代替ではなく、それらを組み合わせた先の具体的なユースケースである。

### #81 — CPU / GPU Topology と Ribbon

- Ribbon の生成・接続・描画・Lifecycle を完成させる基盤。
- 本件は Ribbon の空間的な影響源としての利用を追加で求める。
- #81 の完了だけで本件の Spatial Query / Field Interaction が完成したとはみなさない。

### #82 — World / Physical Field・Fluid と Particle 連携

- Field の意味論・所有権・更新・Sampling・Provider / Consumer の基盤。
- 本件では Ribbon を Field Producer のひとつとして扱う可能性がある。
- #82 の Field Core と、本件固有の Ribbon Spatial Representation / Query は分けて管理する。

### #83 — 1 システム複数 Topology と DAG

- 複数の Topology を構築・再利用・合成するための基盤。
- 本件では Trail Topology、Spatial Neighbor、Filtered Topology などの組み合わせが考えられる。
- Topology DAG と Spatial Query の結果グラフを同一視しない。

### #68 — GPU Flow Resource Declaration

- GPU Resource の宣言・読み書き・Pass Dependency の基盤に関係する。
- 本件の Field / Buffer Producer と Consumer の実行依存を表現する際に参照する。
- #68 の Resource 宣言だけで Spatial Query / Field Semantic が定義されたとはみなさない。

## 16. 初期スコープに含めないもの

最初から以下を必須にしない。

- CPU Particle と GPU Particle が同じ Topology に直接混在し、Cross-Backend Edge を持つこと。
- 任意の 3D Field Representation をすべてサポートすること。
- 完全な Fluid / Physics Solver を本機能の一部として実装すること。
- Gameplay の権威ある World State を VFX が直接変更すること。
- 全ての Engine Spatial Acceleration を Core から直接利用すること。
- 無制限の Query / Field / Buffer サイズを許すこと。
- 初期段階からすべての影響源と Response を汎用ノード化すること。

まずは「Ribbon が移動し、その近くの GPU Particle が発光する」というひとつの完成度の高い体験を成立させる。その後、Velocity / Force / Propagation / 複数影響源へ拡張する。

## 17. 設計上の未決事項

- [ ] Ribbon の空間表現は Segment Buffer、Polyline、Curve のどれを基本契約とするか。
- [ ] Spatial Query は Core API としてどこまで公開するか。
- [ ] Query の出力は直接 Particle Attribute に渡すか、Field に変換するか、両方を提供するか。
- [ ] Ribbon の影響 Field は Dense 3D Texture、Sparse Grid、Analytic Field、Buffer のどれを初期対応にするか。
- [ ] CPU Ribbon → GPU Particle の転送形式と更新頻度。
- [ ] GPU Ribbon → GPU Particle の Resource Dependency と同期方式。
- [ ] 複数 Ribbon の合成を Producer 側で行うか、Field Operator で行うか。
- [ ] Query / Field の更新を Simulation Substep と Render Frame のどちらに同期させるか。
- [ ] 異なる Particle System / Scope の間でどの Identity / Ownership 契約を共有するか。
- [ ] Spatial Query と Topology Builder の責務境界。
- [ ] GPU Capability が不足する Engine での代替・制限の提示方法。
- [ ] 最初のデモで目標とする Particle 数、Ribbon Segment 数、更新頻度、GPU Budget。

これらは実装前にすべて決め切る必要はない。Phase ごとに必要な決定を行い、初期 MVP に不要な複雑性を先取りしない。

## 18. 最初に目指すデモ

最初の完成体験は、次のようなものとする。

**Dense Particle Swarm + Moving Ribbon + Local Glow Response**

- 数万規模を目標とする GPU Particle 群（具体的な数は対象環境で計測して決定）。
- ひとつの Ribbon が Particle 群の中を連続的に移動する。
- Ribbon の中心線から一定距離以内に入った Particle が発光する。
- 距離に応じて発光量が滑らかに変化する。
- Ribbon 通過後の発光は任意の Decay で減衰する。
- Ribbon の位置・形状が変化しても反応が追従する。
- GPU Particle の全位置を CPU に Readback しない。
- Debug 表示で Ribbon、影響半径、Influence Field / Query 結果を確認できる。

このデモが成立すれば、Topology / Ribbon が空間的な構造を提供し、Spatial Query / Field がその影響を配布し、GPU Particle がそれを消費する、という LIBERA FX の複数システム連携を実証できる。

## 19. 完了の考え方

本件の完了は、単に Ribbon の近くの Particle を一度光らせられることではない。

- Ribbon を空間的な影響源として扱える。
- 影響対象を大規模 Particle 群から効率よく特定できる。
- CPU / GPU の境界を明示したうえでデータを共有できる。
- Field を介した疎結合な連携を構築できる。
- Artist が編集・確認・デバッグできる。
- 対応 Engine で同じ意味論を維持できる。
- 性能・同期・寿命・失敗時の挙動が検証されている。

このユースケースは、Topology・Spatial Query・Field の設計を具体的な制作価値に結び付けるための長期目標として保持する。
