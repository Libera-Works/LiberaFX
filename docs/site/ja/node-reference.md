---
title: 標準ノード図鑑
---

[トップ](index.md) · [画面リファレンス](editor-reference.md) · [グラフ制作ガイド](authoring.md)

# 標準ノード図鑑

ピン・型・既定値の意味は[グラフの用語](glossary.md#graphs)を参照してください。

**新規作成時に置かれる Signal は [開始時（On Start）](#node-onstart) です。** 削除してもノード一覧から再作成できます。Spawnable Group の分類にありますが、エフェクトのルートでも使います。通常の [Signal（Signal）](#node-signal) とは別のノードです。

追加された10種類の演算と使用例は[スカラー演算の使い方](scalar-math-nodes.md)を参照してください。更新後のランタイム・SDK が必要です。

[CPU Particle](cpu-particles.md) と[リボンレンダラー](ribbon-renderer.md)には、専用の制作手順と対応範囲の説明があります。

[クォータニオンと乱数](quaternion-random.md)では、回転の表現と再現可能な乱数の使い方を説明します。

標準ノードの 502 定義を掲載しています。一部の型別定義は、独立した検索項目ではなく、接続に応じて切り替わります。ピンと既定値は基本定義のものです。掲載は全エンジンでの再生を保証するものではありません。

- [実行フローと寿命](#category-control)
  - [Signal ノード (2)](#family-15)
  - [ライフサイクル (16)](#family-7)
  - [Spawnable Group (19)](#family-16)
    - [インスタンスのイベントと経過時間 (3)](#family-16-scope)
    - [Spawnable の入力 (8)](#family-16-inputs)
    - [Spawnable の出力 (8)](#family-16-outputs)
  - [ロジック (17)](#family-8)
  - [Emission (6)](#family-group-emission)
- [値と演算](#category-values)
  - [パラメーターノード (7)](#family-13)
  - [算術 (48)](#family-9)
    - [スカラー演算 (30)](#family-9-scalars)
    - [角度と三角関数 (11)](#family-9-angles)
    - [整数と型変換 (6)](#family-9-integers)
    - [時間 (1)](#family-9-time)
  - [ベクトル (59)](#family-18)
    - [ベクトル演算 (29)](#family-18-arithmetic)
    - [成分と型変換 (20)](#family-18-components)
    - [幾何演算 (10)](#family-18-geometry)
  - [行列 / Transform (14)](#family-10)
  - [向き (2)](#family-12)
  - [クォータニオン (13)](#family-group-quaternion)
  - [乱数 (5)](#family-group-random)
  - [カーブノード (1)](#family-0)
- [Group とホスト入出力](#category-composition)
  - [グラフノード (2)](#family-4)
  - [Group の入出力 (18)](#family-5)
  - [ゲーム I/O (5)](#family-3)
  - [インスタンス別ゲームI/O (4)](#family-6)
  - [ホストから受け取る変換 (2)](#family-11)
- [描画とパーティクル](#category-visuals)
  - [描画 (12)](#family-14)
  - [リボン (2)](#family-group-ribbon)
  - [Emitter (11)](#family-group-emitters)
  - [CPU Particle (54)](#family-group-cpu-particles)
  - [GPU (4)](#family-2)
- [オーサリングとプレビュー](#category-tools)
  - [ユーティリティー (1)](#family-17)
  - [デバッグ（プレビュー専用） (2)](#family-1)
- [その他の定義](#category-other)
  - [衝突 (5)](#family-group-collision)
  - [カスタム Topology (3)](#family-group-custom-topology)
  - [Field (15)](#family-group-field)
  - [Flow (3)](#family-group-flow)
  - [ノイズ (4)](#family-group-noise)
  - [Point Attributes (3)](#family-group-point-attributes)
  - [Point Set (19)](#family-group-point-sets)
  - [プレビュー (1)](#family-group-preview)
  - [Procedural (98)](#family-group-procedural)
  - [Render Graph (10)](#family-group-render-graph)
  - [Topology (15)](#family-group-topology)
- [標準 Group モジュール (57)](#standard-modules)

<span id="category-control"></span>
## 実行フローと寿命

### Signal ノード {#family-15}

<span id="node-sequence"></span>
#### シーケンス

`Sequence` — Signalを受け取るたびに、出力を上から順に実行します。各出力の接続先は1つです。Delayの継続やSpawnableの終了は待ちません。

- **入力:** Signal `signal`: `Signal`
- **出力:** 1 `then_0`: `Signal`, 2 `then_1`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - 出力数 `outputs` (`int`): `2`

<span id="node-signal"></span>
#### Signal

`Signal` — グラフとタイムラインで使う Signal の入口を作ります。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** 定義上の既定ピン: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ

### ライフサイクル {#family-7}

<span id="node-currentphase"></span>
#### 現在のフェーズ

`CurrentPhase` — このエフェクトまたは Spawnable インスタンスのフェーズと、そのフェーズに入ってからの秒数です。CPU パーティクルの Spawn・Update ステージでは、パーティクルが属するエフェクトまたはインスタンスのフェーズを返し、同じステップではどのパーティクルも同じ値です。Render Graph・カスタム Topology・Point Attributes では、いつも Start と 0 です。LifecyclePhase の Enum Select で非選択のパラメーター／Signal 分岐を実行対象から除外できます。

- **入力:** なし
- **出力:** Phase `phase`: `enum:4a94e882-39e8-4efb-92c7-180000000030`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、Custom Topology、Point Attributes

<span id="node-delay"></span>
#### 遅延

`Delay` — 所属するエフェクトまたは Spawnable のローカル時間でSignalを遅延します。予約と後続処理が残る間は所有者が生存し、手動停止で取り消します。

- **入力:** Signal `signal`: `Signal`, Seconds `seconds`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission
- **設定と既定値:**
  - 秒 `seconds` (`float`): `1`

<span id="node-deltatime"></span>
#### デルタ時間

`DeltaTime` — 現在の評価で進んだ時間を読み取ります。

- **入力:** なし
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-effectage"></span>
#### エフェクト経過時間

`EffectAge` — エフェクト全体の経過時間を、時間倍率適用後と実時間の二つの出力で読み取ります。Effect ノードが再生するエフェクトの中では、いちばん外側のエフェクトが始まってからの時間です。このエフェクトと一緒に始まる動きには、「インスタンス経過時間」を使います。

- **入力:** なし
- **出力:** 倍率適用後の時間 `value`: `Float`, 実時間 `real`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-enterend"></span>
#### 終了フェーズへ

`EnterEnd` — インスタンスごとにフェーズを保持します。同じフェーズへの再入場でも要求時刻から時計を再開し、次の評価境界で切り替えます。状態・乱数・子・寿命 は保持し、End でも自動破棄しません。LifecyclePhase の Enum Select で非選択のパラメーター／Signal 分岐を実行対象から除外できます。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission

<span id="node-enterloop"></span>
#### ループフェーズへ

`EnterLoop` — インスタンスごとにフェーズを保持します。同じフェーズへの再入場でも要求時刻から時計を再開し、次の評価境界で切り替えます。状態・乱数・子・寿命 は保持し、End でも自動破棄しません。LifecyclePhase の Enum Select で非選択のパラメーター／Signal 分岐を実行対象から除外できます。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission

<span id="node-enterstart"></span>
#### 開始フェーズへ

`EnterStart` — インスタンスごとにフェーズを保持します。同じフェーズへの再入場でも要求時刻から時計を再開し、次の評価境界で切り替えます。状態・乱数・子・寿命 は保持し、End でも自動破棄しません。LifecyclePhase の Enum Select で非選択のパラメーター／Signal 分岐を実行対象から除外できます。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission

<span id="node-finishstate"></span>
#### Finish の状態

`FinishState` — エフェクトが終わりに向かっているかを読みます。ゲームが Finish を呼んだとき、または「アイドル時に自動で終了」が終わらせ始めたときからです。「終了中」はそこから true、「Finish からの時間」はエフェクト時間の秒数です（それまでは 0）。「進み具合」は Finish に渡した時間で 0 から 1 へ進みます。時間を渡さないときは、エフェクトの一番上のパーティクルがまだ生きていられる最長の時間で進み、それが分からないときは 0 のままです。値はどのパーティクルでも同じで、Spawnable Group の中でもエフェクト全体の値です。

- **入力:** なし
- **出力:** 終了中 `finishing`: `Bool`, Finish からの時間（秒） `time`: `Float`, 進み具合（0〜1） `progress`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-forcecurrent"></span>
#### 現在を強制終了

`ForceCurrent` — 現在の Spawnable インスタンス（ルートではエフェクト全体）を中断します。End・自然 Destroy を発火せず、待機 Signal と描画を破棄します。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ

<span id="node-forceeffect"></span>
#### 全体を強制終了

`ForceEffect` — エフェクトと全生成インスタンスを中断します。End・自然 Destroy は実行せず、ジョブ完了境界でホストが描画を解放します。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ

<span id="node-instancenormalizedage"></span>
#### インスタンス正規化経過時間

`InstanceNormalizedAge` — 現在のインスタンスの寿命に対する経過割合を読み取ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-instanceremaining"></span>
#### インスタンス残り寿命

`InstanceRemaining` — 現在のインスタンスの残り寿命時間を読み取ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission

<span id="node-lifetime"></span>
#### 寿命

`LifeTime` — エフェクトのルート、または Spawnable Group の直下に、それぞれ 1 つまで配置します。秒数はエフェクト（またはそのインスタンス）の開始時に一度だけ確定します。時間が来ると放出を止め、残っているものが終わるのを待って自然に終わります。それより前には、処理がなくなっても終わりません。ノードがないインスタンスは無限寿命です。ノードがないエフェクトは「アイドル時に自動終了」の設定に従います。

- **入力:** Seconds `seconds`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - 秒 `seconds` (`float`): `2`

<span id="node-loopclock"></span>
#### 区間ループ時計

`LoopClock` — フェーズ内ループには フェーズ内時間 を接続し、Time が -1 の場合はインスタンスの経過時間を使用します。パーティクルのステージの中では、-1 はパーティクルの年齢です。Vector4 は区間時間・0 始まり index・累積境界数・完了値です。長いジャンプは境界 Signal 1 回と累積数で通知します。Arm は要求より後の境界だけを待ち、完了済みでは使用できません。Reset で長さ・回数を再取得します。寿命や破棄は推測しません。

- **入力:** Time (-1: age of the instance; in a particle stage the particle's age) `time`: `Float`, Interval `length`: `Float`, Count `count`: `Float`, Limit count (0/1) `bounded`: `Float`, Arm next boundary `arm`: `Signal`, Reset `reset`: `Signal`
- **出力:** Time / Index / Boundaries / Complete `value`: `FloatX4`, Boundary `boundary`: `Signal`, Complete `complete`: `Signal`, Next boundary after request `armedBoundary`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Interval `length` (`float`): `1`
  - Count `count` (`float`): `0`
  - Limit count (0/1) `bounded` (`float`): `0`

<span id="node-ondestroy"></span>
#### 自然終了時

`OnDestroy` — エフェクトのルート、または Spawnable Group の直下に配置します。エフェクト（またはそのインスタンス）が自然に終わり、パーティクルも、中で始めたインスタンスも、待っている処理もなくなったときに一度発火します。Spawnable Group の中では Destroy (natural) の直前に発火し、Destroy (natural) は これで始めたものが終わるのを待ちます。Stop や強制終了では発火しません。

- **入力:** なし
- **出力:** Then `then`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group

<span id="node-phasetime"></span>
#### フェーズ内時間

`PhaseTime` — このエフェクトまたは Spawnable インスタンスのフェーズと、そのフェーズに入ってからの秒数です。CPU パーティクルの Spawn・Update ステージでは、パーティクルが属するエフェクトまたはインスタンスのフェーズを返し、同じステップではどのパーティクルも同じ値です。Render Graph・カスタム Topology・Point Attributes では、いつも Start と 0 です。LifecyclePhase の Enum Select で非選択のパラメーター／Signal 分岐を実行対象から除外できます。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、Custom Topology、Point Attributes

### Spawnable Group {#family-16}

<span id="family-16-scope"></span>
#### インスタンスのイベントと経過時間

<span id="node-instanceage"></span>
##### インスタンス経過時間

`InstanceAge` — 現在の生成済みインスタンスの経過時間を、ルートではエフェクトの経過時間を、時間倍率適用後と実時間の二つの出力で読み取ります。

- **入力:** なし
- **出力:** 倍率適用後の時間 `value`: `Float`, 実時間 `real`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-onstart"></span>
##### 開始時

`OnStart` — 新規プロジェクトに最初から置かれる「開始時」ノードです。エフェクト開始時に Then を一度送ります。Spawnable 内では、そのインスタンスの開始時に一度実行します。削除した場合は Undo で戻すか、ノード一覧で「開始時」を検索して追加し、Then を接続し直してください。最初のノード固有の ID は不要です。同じスコープの直下に置ける「開始時」は1個です。

- **入力:** なし
- **出力:** Then `then`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission

<span id="node-ownerdestroy"></span>
##### 親の終了要求

`OwnerDestroy` — Spawnable Group の直下に配置します。親が自然終了または明示終了するとき一度通知されます。インスタンスを強制終了しません。

- **入力:** なし
- **出力:** Then `then`: `Signal`
- **使える場所:** Spawnable Group

<span id="family-16-inputs"></span>
#### Spawnable の入力

<span id="node-spawninputbool"></span>
##### Spawn入力（真偽値）

`SpawnInputBool` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`bool`): `false`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputcolor"></span>
##### スポーン入力（Color）

`SpawnInputColor` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Color`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`color`): `[1, 1, 1, 1]`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputfloat"></span>
##### スポーン入力（Scalar）

`SpawnInputFloat` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`float`): `0`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputmatrix"></span>
##### スポーン入力（Matrix）

`SpawnInputMatrix` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Matrix`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputsignal"></span>
##### スポーン入力（Signal）

`SpawnInputSignal` — Spawnable Group にローカルSignal入力を追加します。Signalは現在稼働中の全子インスタンスへ配信されます。Spawnは新しいインスタンスを生成し、Destroyは発生元ごとのライフサイクルイベントとして扱います。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** Then `then`: `Signal`
- **使える場所:** Spawnable Group

<span id="node-spawninputvector2"></span>
##### スポーン入力（Vector2）

`SpawnInputVector2` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`vector2`): `[0, 0]`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputvector3"></span>
##### スポーン入力（Vector3）

`SpawnInputVector3` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`vector3`): `[0, 0, 0]`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="node-spawninputvector4"></span>
##### スポーン入力（Vector4）

`SpawnInputVector4` — この Spawnable Group に入力ピンを追加します。「生成時に固定」は初期値を保持し、「随時更新」は OnStart と毎回の更新前に親の値を読み取ります。寿命 は生成時の一度だけ確定します。

- **入力:** なし
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`
  - 入力値の更新 `bindingMode` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新

<span id="family-16-outputs"></span>
#### Spawnable の出力

<span id="node-spawnoutputbool"></span>
##### Group 出力（真偽値）

`SpawnOutputBool` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `Bool`
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`bool`): `false`

<span id="node-spawnoutputcolor"></span>
##### Group 出力 (Color)

`SpawnOutputColor` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `Color`
- **出力:** 定義上の既定ピン: `Color`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`color`): `[1, 1, 1, 1]`

<span id="node-spawnoutputfloat"></span>
##### Group 出力 (Scalar)

`SpawnOutputFloat` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`float`): `0`

<span id="node-spawnoutputmatrix"></span>
##### Group 出力 (Matrix)

`SpawnOutputMatrix` — このグループが終わったときに生成する兄弟のグループ（Destroy → Spawn）へ行列を渡します。そのグループのインスタンスの行列につなぐと、次のインスタンスをこのインスタンスが終わった場所に置けます。スポーン入力（Matrix）にもつなげます。値はインスタンスが終わるときに取り込みます。つながなければ単位行列です。

- **入力:** Value `a`: `Matrix`
- **出力:** 定義上の既定ピン: `Matrix`
- **使える場所:** Spawnable Group

<span id="node-spawnoutputsignal"></span>
##### Group 出力 (Signal)

`SpawnOutputSignal` — このノードに到達したインスタンスごとにローカルSignalイベントを発火します。ホストは発生元インスタンスを保ったまま親へルーティングします。自然終了のDestroy出力とは別です。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Spawnable Group

<span id="node-spawnoutputvector2"></span>
##### Group 出力 (Vector2)

`SpawnOutputVector2` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`vector2`): `[0, 0]`

<span id="node-spawnoutputvector3"></span>
##### Group 出力 (Vector3)

`SpawnOutputVector3` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`vector3`): `[0, 0, 0]`

<span id="node-spawnoutputvector4"></span>
##### Group 出力 (Vector4)

`SpawnOutputVector4` — Spawnable テンプレートの境界に値の出力を作ります。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - Value `value` (`vector4`): `[0, 0, 0, 0]`

### ロジック {#family-8}

<span id="node-and"></span>
#### かつ

`And` — つないだ入力がすべて True のとき True。入力は＋で増やせます。つないでいない入力は数えません。

- **入力:** A, B, … `in0..15`: `Bool`（動的 2〜16、既定 2）
- **出力:** Value `value`: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `&&`, `all`, `both`, `かつ`, `論理積`, `すべて`, `両方`

<span id="node-branch"></span>
#### 分岐

`Branch` — 届いた Signal を、届いた時点の条件で「真」か「偽」の一方へ送ります。1 ステップに複数届いても、それぞれが持っている値と一緒に一方へ進みます。品質で分けるには、品質ティアを数値比較につなぎ、その条件をここへつなぎます。

- **入力:** Signal `signal`: `Signal`, 条件 `condition`: `Bool`
- **出力:** 真 `whenTrue`: `Signal`, 偽 `whenFalse`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **検索でも見つかる語:** `if`, `condition`, `gate`, `quality branch`, `分岐`, `条件`, `もし`, `品質による分岐`
- **設定と既定値:**
  - 条件 `condition` (`bool`): `true`

<span id="node-compare"></span>
#### 数値比較

`Compare` — 2つのスカラー値を厳密に比較します。Bに配線がないときは、カードの数と比べます。ConditionはTrueかFalse、EventはModeに従って別途発火するSignalです。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** Condition `condition`: `Bool`, Event `event`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - B `b` (`float`): `0.0`
  - 演算 `operation` (`CompareOperator`): < (0) — 選択肢: < / <= / == / != / >= / >
  - モード `mode` (`CompareMode`): FalseからTrue (0) — 選択肢: FalseからTrue / Trueの更新ごと

<span id="node-not"></span>
#### ではない

`Not` — 入力が False なら True、True なら False。つながなければ入力は False です。

- **入力:** A `in0`: `Bool`
- **出力:** Value `value`: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `!`, `invert`, `false`, `否定`, `反転`, `ではない`

<span id="node-or"></span>
#### または

`Or` — つないだ入力のどれか 1 つでも True なら True。入力は＋で増やせます。つないでいない入力は数えません。

- **入力:** A, B, … `in0..15`: `Bool`（動的 2〜16、既定 2）
- **出力:** Value `value`: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `||`, `any`, `either`, `または`, `論理和`, `どれか`

<span id="node-qualitybranch"></span>
#### 品質による分岐

`QualityBranch` — 以前からのカードです。新しいエフェクトでは、品質ティアを数値比較につなぎ、分岐を使います。Signal が届いたとき、ゲームの品質ティアと比べて一方へ送ります。ゲームが渡さなければ、プロファイルの既定、次にプロジェクトの既定、それもなければ High です。

- **入力:** Signal `signal`: `Signal`
- **出力:** Last comparison (0/1) `condition`: `Float`, True `whenTrue`: `Signal`, False `whenFalse`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Comparison `comparison` (`HostQualityComparison`): GreaterOrEqual (5) — 選択肢: Equal / NotEqual / Less / LessOrEqual / Greater / GreaterOrEqual
  - Quality tier `tier` (`HostQualityTier`): High (2) — 選択肢: Low / Medium / High / Ultra / Cinematic

<span id="node-qualitytier"></span>
#### 品質ティア

`QualityTier` — 今の品質ティアを数値で出します（0 Low、1 Medium、2 High、3 Ultra、4 Cinematic）。ゲームがティアを渡すまでは High（2）です。

- **入力:** なし
- **出力:** ティア（0 Low〜4 Cinematic） `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes

<span id="node-readvariable"></span>
#### 変数を読む

`ReadVariable` — このグラフにある変数の、ステップの始めの値です。同じステップで書いた値は、次のステップから読めます。

- **入力:** なし
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU の Update ステージ、GPU の Update ステージ
- **検索でも見つかる語:** `get variable`, `local variable`, `変数を読む`, `変数`, `読む`
- **設定と既定値:**
  - 変数 `name` (`string`): `""`

<span id="node-scalability"></span>
#### スケーラビリティ

`Scalability` — 品質ティア（Low・Medium・High・Ultra・Cinematic）ごとに値を 1 つ出します。ゲームの品質設定に合わせてその場で切り替わり、ゲームが品質を渡す前は High を使います。数・レート・サイズ・細かさなど、弱いプラットフォームで下げてよい値に使います。バッファは最大のサイズのままなので、ティアを変えても再確保は起きません。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes
- **設定と既定値:**
  - Low `low` (`float`): `0.25`
  - Medium `medium` (`float`): `0.5`
  - High `high` (`float`): `1`
  - Ultra `ultra` (`float`): `1`
  - Cinematic `cinematic` (`float`): `1`

<span id="node-select"></span>
#### 選ぶ

`Select` — 入力のうち 1 つを出します。数で選ぶときはピンの番号（1.9 は 1）、Bool で選ぶときは「偽」か「真」です。入力は＋で増やせます。最初につないだ線で型が決まります。選ばれていない入力は、0 で割るなどの誤りがあっても無視されます。

- **入力:** 選ぶ値 `index`: `Float`, 0–15 `in0..15`: `Float`（動的 2〜16、既定 2）
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `select`, `if`, `switch`, `choose`, `branch`, `ternary`, `選ぶ`, `選択`, `条件`, `分岐`, `切り替え`, `もし`
- **設定と既定値:**
  - 選ぶ値 `index` (`float`): `0`
  - 範囲の外 `outOfRange` (`SelectRange`): 端で止まる (0) — 選択肢: 端で止まる / くり返す

<span id="node-setvariable"></span>
#### 変数に書く

`SetVariable` — シグナルが来たとき、このグラフにある変数に新しい値を書きます。「変数を読む」には、次のステップから出ます。

- **入力:** 書く `signal`: `Signal`, Value `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU の Update ステージ、GPU の Update ステージ
- **検索でも見つかる語:** `write variable`, `local variable`, `store`, `remember`, `変数に書く`, `変数`, `書く`, `覚える`
- **設定と既定値:**
  - 変数 `name` (`string`): `""`
  - 値 `value` (`float`): `0`

<span id="node-signaland"></span>
#### Signal AND

`SignalAnd` — 各入力から1回ずつイベントを受け取ります。同一更新では同じEffect更新中の両入力を要求し、両方まで蓄積では最初の到着を更新をまたいで保持します。1更新につき最大1回発火します。

- **入力:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **出力:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - モード `mode` (`SignalAndMode`): 同一更新内 (0) — 選択肢: 同一更新内 / 両方まで蓄積

<span id="node-signalcapturevector4"></span>
#### Signal 値を取得（Vector4）

`SignalCaptureVector4` — 到着ごとに有限・無単位の利用者定義数値 4 個を取得します。値は後続入力、Signal は実行経路へ接続します。FIFO 分岐でも到着単位の所有スナップショットを保持し、エンジンオブジェクトやポインターは保持しません。単値・法線・色の意味には明示変換や Break を使います。同一インスタンス内の文脈であり、別インスタンスや非同期メッセージではありません。

- **入力:** Value `value`: `FloatX4`, Capture `signal`: `Signal`
- **出力:** Captured value `value`: `FloatX4`, Signal with value `signal`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ

<span id="node-signalor"></span>
#### Signal OR

`SignalOr` — いずれかの入力でSignalを発火します。Effect更新ごとに最大1回です。Pulseはその更新だけ有効な数値0/1です。

- **入力:** A `a`: `Signal`, B `b`: `Signal`, Reset `reset`: `Signal`
- **出力:** Pulse `pulse`: `Float`, Signal `signal`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ

<span id="node-signaltonumber"></span>
#### Signalを数値化

`SignalToNumber` — 受信Signalを同一更新内のPulse、Resetまで保持するLatch、またはResetでクリアされる正確なイベントCounterに変換します。

- **入力:** Signal `signal`: `Signal`, Reset `reset`: `Signal`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - モード `mode` (`SignalToNumberMode`): Pulse (0) — 選択肢: Pulse / Latch / Counter

<span id="node-variable"></span>
#### 変数

`Variable` — ステップをまたいで覚えている値です。Update ステージでは粒ごとに 1 つ、エフェクトグラフ・スポーナブルグループ・エミッションでは再生中のエフェクトごとに 1 つです。読み書きできるのは、このグラフの中だけです。ほかのステージ、描画、グループの中のグラフからは読めません。そこへ渡すときは、属性を使ってください。

- **入力:** なし
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU の Update ステージ、GPU の Update ステージ
- **検索でも見つかる語:** `local variable`, `declare`, `state`, `memory`, `remember`, `変数`, `宣言`, `覚える`, `記憶`
- **設定と既定値:**
  - 名前 `name` (`string`): `"Variable"`
  - 型 `type` (`string`): `"Float"`
  - 初期値 `initial` (`float`): `0`

<span id="node-xor"></span>
#### どちらか一方

`Xor` — True の入力が奇数個のとき True。2 入力なら、値がちがうとき True。入力は＋で増やせます。つないでいない入力は数えません。

- **入力:** A, B, … `in0..15`: `Bool`（動的 2〜16、既定 2）
- **出力:** Value `value`: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `exclusive or`, `different`, `排他的論理和`, `どちらか一方`

### Emission {#family-group-emission}

<span id="node-burstperevent"></span>
#### イベントごとの Burst

`BurstPerEvent` — イベントの点を持つ Point Set のイベント 1 つにつき、決めた数の粒を出します。生まれるのはイベントの次のフレームです。Spawn requests に足します。Spawn では、粒のイベントが、どのイベントの粒かを教えます。イベントごとの粒の数は 1 から 1024 までの整数です。

- **入力:** なし
- **出力:** Requested total `value`: `Float`
- **使える場所:** Emission
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`
  - イベントごとの粒の数 `perEvent` (`float`): `20`

<span id="node-emissionburst"></span>
#### Burst

`EmissionBurst` — Emit を受け取るたびに Count を読み、Requested total に加算します。遅延は最初の Burst まで待つ時間です。回数は Emit 1 回で出す Burst の数、間隔は次の Burst までの時間です。Then は Burst のたびに送られます。Requested total を Emission グラフの出力に加算してください。

- **入力:** Emit `signal`: `Signal`, Count `value`: `Float`
- **出力:** Requested total `value`: `Float`, Then `signal`: `Signal`
- **使える場所:** Emission
- **設定と既定値:**
  - Count `value` (`float`): `0`
  - 遅延（秒） `delay` (`float`): `0`
  - 回数 `repeats` (`float`): `1`
  - 間隔（秒） `interval` (`float`): `0.1`

<span id="node-emissionstart"></span>
#### Emission Start

`EmissionStart` — Emitter のスコープが開始したときに Then を一度送ります。生成個数が 0 の場合も送られます。

- **入力:** なし
- **出力:** Then `then`: `Signal`
- **使える場所:** Emission

<span id="node-emittercontext"></span>
#### Emitter Context

`EmitterContext` — CPU／GPUのEmission内で使います。Matrixはパーティクル側へ渡す行列のスナップショットです。前回行列と前回時刻は、直前に完了したシミュレーション更新の値です。初回の時間差は0です。Resetで両方の履歴を初期化します。同じEmitter内のContextノードは履歴を共有します。

- **入力:** Reset history `reset`: `Signal`
- **出力:** Matrix `matrix`: `Matrix`, Previous matrix `previousMatrix`: `Matrix`, Time `time`: `Float`, Previous time `previousTime`: `Float`, Delta time `deltaTime`: `Float`, Has previous `hasPrevious`: `Bool`
- **使える場所:** Emission

<span id="node-particleemission"></span>
#### Emission

`ParticleEmission` — CPU／GPU Particle 共通のホスト側グラフです。累積生成数を合流して Spawn requests に渡します。Group 入力 ノードを置くと Particle 本体に入力ピンが現れます。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** パーティクル直下

<span id="node-previousvalue"></span>
#### Previous Value

`PreviousValue` — シミュレーション時刻ごとに値を記録します。初回は前回値＝現在値、Has previousはfalseです。次の更新から、前回完了した更新の値を返します。Resetで現在の入力値を記録し直します。状態はグラフのインスタンスごとに独立します。循環接続には対応しません。ホストグラフ用で、GPUのパーティクルごとの履歴ではありません。

- **入力:** Value `value`: `Float`, Reset `reset`: `Signal`
- **出力:** Previous `value`: `Float`, Current snapshot `current`: `Float`, Has previous `hasPrevious`: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Value type `valueType` (`PreviousValueType`): Scalar (0) — 選択肢: Scalar / Vector2 / Vector3 / Vector4 / Matrix


<span id="category-values"></span>
## 値と演算

### パラメーターノード {#family-13}

<span id="node-bool"></span>
#### 真偽値

`Bool` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `Bool`
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`bool`): `false`

<span id="node-color"></span>
#### 色

`Color` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `Color`
- **出力:** 定義上の既定ピン: `Color`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`color`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-float"></span>
#### スカラー

`Float` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`float`): `0.0`

<span id="node-floatx2"></span>
#### 2 次元ベクトル

`FloatX2` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`vector2`): `[0.0, 0.0]`

<span id="node-floatx3"></span>
#### 3 次元ベクトル

`FloatX3` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-floatx4"></span>
#### 4 次元ベクトル

`FloatX4` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-int32"></span>
#### 整数

`Int32` — 設定した値をグラフで使います。

- **入力:** 定義上の既定ピン: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `value` (`int`): `0`

### 算術 {#family-9}

<span id="family-9-scalars"></span>
#### スカラー演算

<span id="node-abs"></span>
##### 絶対値

`Abs` — 絶対値を求めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-add"></span>
##### 加算

`Add` — A と B を加算します。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-booltofloat"></span>
##### 真偽値からスカラー

`BoolToFloat` — false を 0、true を 1 に変換し、数値入力へ渡します。

- **入力:** Value `a`: `Bool`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-ceil"></span>
##### 切り上げ

`Ceil` — 正の無限大の方向に整数へ丸めます。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`

<span id="node-clamp"></span>
##### Clamp

`Clamp` — 値を指定範囲に収めます。

- **入力:** Value `a`: `Float`, Min `b`: `Float`, Max `c`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Value `a` (`float`): `0.0`
  - Min `b` (`float`): `0.0`
  - Max `c` (`float`): `1.0`

<span id="node-divide"></span>
##### 除算

`Divide` — A を B で割ります。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`

<span id="node-ease"></span>
##### イージング

`Ease` — 0〜1の進行度に対して easings.net 準拠のイージング補間を適用します。種別 Speeds は、始まりと終わりの速さを自分で決めるカーブです。0 は止まった状態、1 は Linear と同じ速さです。前の動きの終わりと次の動きの始まりを同じ速さにすると、なめらかにつながります。

- **入力:** 進行度（0〜1） `t`: `Float`, 始まりの速さ `startSpeed`: `Float`, 終わりの速さ `endSpeed`: `Float`
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 進行度（0〜1） `t` (`float`): `0.0`
  - イージング種別 `type` (`EasingType`): Linear (0) — 選択肢: Linear / InSine / OutSine / InOutSine / InQuad / OutQuad / InOutQuad / InCubic / OutCubic / InOutCubic / InQuart / OutQuart / InOutQuart / InQuint / OutQuint / InOutQuint / InExpo / OutExpo / InOutExpo / InCirc / OutCirc / InOutCirc / InBack / OutBack / InOutBack / InElastic / OutElastic / InOutElastic / InBounce / OutBounce / InOutBounce / Speeds
  - 始まりの速さ `startSpeed` (`float`): `0.0`
  - 終わりの速さ `endSpeed` (`float`): `0.0`

<span id="node-exp"></span>
##### 指数関数

`Exp` — e の Value 乗を計算します。「高速」の相対誤差は約2e-7。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 精度 `precision` (`string`): `""`

<span id="node-exp2"></span>
##### 2の累乗

`Exp2` — 2 の値乗を計算します。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`

<span id="node-floor"></span>
##### Floor

`Floor` — Multiple の倍数に切り下げます。

- **入力:** Value `a`: `Float`, Multiple `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - Multiple `b` (`float`): `1.0`

<span id="node-fraction"></span>
##### 小数部分

`Fraction` — 値からその床関数を引きます。例：-1.25 は 0.75 になります。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`

<span id="node-inverselerp"></span>
##### 逆線形補間

`InverseLerp` — (値 - 開始値) / (終了値 - 開始値) を返し、範囲制限しません。両端が等しい場合は失敗します。

- **入力:** Value `a`: `Float`, Start `b`: `Float`, End `c`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 開始値 `b` (`float`): `0.0`
  - 終了値 `c` (`float`): `1.0`

<span id="node-lerp"></span>
##### 線形補間

`Lerp` — 重み入力で A から B へ線形補間します。

- **入力:** A `a`: `Float`, B `b`: `Float`, T `c`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`
  - T `c` (`float`): `0.5`

<span id="node-log"></span>
##### Log

`Log` — A の自然対数。「高速」の相対誤差は約1e-7。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `1.0`
  - 精度 `precision` (`string`): `""`

<span id="node-log10"></span>
##### Log10

`Log10` — 常用対数を求めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `1.0`

<span id="node-mad"></span>
##### Mad

`Mad` — A × B + C を求めます。

- **入力:** A `a`: `Float`, B `b`: `Float`, C `c`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`
  - C `c` (`float`): `0.0`

<span id="node-max"></span>
##### 最大値

`Max` — 大きい方の値を返します。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-min"></span>
##### 最小値

`Min` — 小さい方の値を返します。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-modulo"></span>
##### 剰余

`Modulo` — 除算の剰余。結果の符号は被除数と同じです。除数がゼロの場合は失敗します。

- **入力:** Value `a`: `Float`, Divisor `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 除数 `b` (`float`): `1.0`

<span id="node-multiply"></span>
##### 乗算

`Multiply` — A と B を乗算します。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `1.0`
  - B `b` (`float`): `1.0`

<span id="node-pow"></span>
##### Pow

`Pow` — A の B 乗。「高速」の相対誤差は、結果が 0.0001〜10,000 なら約2e-6、最大でも 2e-5。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `1.0`
  - 精度 `precision` (`string`): `""`

<span id="node-remap"></span>
##### 範囲の変換

`Remap` — 値を、ある範囲から別の範囲へ移します。「元の下端」は「先の下端」に、「元の上端」は「先の上端」になり、ほかの値はその間に入ります。元の範囲の外の値は、先の範囲の外へ出ます。止めるには Clamp を足します。ベクトルは数ごとに移します。

- **入力:** 値 `a`: `Float`, 元の下端 `inLower`: `Float`, 元の上端 `inUpper`: `Float`, 先の下端 `outLower`: `Float`, 先の上端 `outUpper`: `Float`
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `Map Range`
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 元の下端 `inLower` (`float`): `0.0`
  - 元の上端 `inUpper` (`float`): `1.0`
  - 先の下端 `outLower` (`float`): `0.0`
  - 先の上端 `outUpper` (`float`): `1.0`

<span id="node-round"></span>
##### Round

`Round` — 最も近い整数値に丸めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-saturate"></span>
##### 0〜1 に収める

`Saturate` — 値を0〜1の範囲に制限します。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`

<span id="node-sign"></span>
##### Sign

`Sign` — 値の符号を求めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-smoothstep"></span>
##### 滑らかなステップ

`Smoothstep` — 下限で0、上限で1となる滑らかな変化。下限を上限より大きくすると、カーブは下がります。下限と上限は違う値にしてください。

- **入力:** Value `a`: `Float`, Low `b`: `Float`, High `c`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 下限 `b` (`float`): `0.0`
  - 上限 `c` (`float`): `1.0`

<span id="node-sqrt"></span>
##### Sqrt

`Sqrt` — 平方根を求めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-step"></span>
##### ステップ

`Step` — 境界より小さければ0、境界以上なら1を返します。

- **入力:** Value `a`: `Float`, Edge `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`
  - 境界 `b` (`float`): `0.0`

<span id="node-subtract"></span>
##### 減算

`Subtract` — A から B を引きます。

- **入力:** A `a`: `Float`, B `b`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - B `b` (`float`): `0.0`

<span id="node-truncate"></span>
##### ゼロ方向に切り捨て

`Truncate` — ゼロに近づく方向に整数へ丸めます。

- **入力:** Value `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 値 `a` (`float`): `0.0`

<span id="family-9-angles"></span>
#### 角度と三角関数

<span id="node-atan"></span>
##### ATan

`ATan` — 逆正接をラジアンで求めます。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-atan2"></span>
##### ATan2

`ATan2` — 向き (X, Y) の角度（ラジアン、-π〜π）。最初の入力が Y です。「高速」の誤差は約5e-7。GPU ではいつも「高速」。

- **入力:** Y `a`: `Float`, X `b`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Y `a` (`float`): `0.0`
  - X `b` (`float`): `0.0`
  - 精度 `precision` (`string`): `""`

<span id="node-cos"></span>
##### Cos

`Cos` — 角度（ラジアン）のコサイン。「高速」の誤差は約3e-7（角度は 65,536 まで）。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - 精度 `precision` (`string`): `""`

<span id="node-degtorad"></span>
##### DegToRad

`DegToRad` — 度をラジアンに変換します。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-normalizedeg"></span>
##### NormalizeDeg

`NormalizeDeg` — 度で表した角度を一定範囲に折り返します。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-normalizerad"></span>
##### NormalizeRad

`NormalizeRad` — ラジアンで表した角度を一定範囲に折り返します。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-pi"></span>
##### PI

`PI` — 円周率 π を出力します。

- **入力:** なし
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-radtodeg"></span>
##### RadToDeg

`RadToDeg` — ラジアンを度に変換します。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`

<span id="node-sin"></span>
##### Sin

`Sin` — 角度（ラジアン）のサイン。「高速」の誤差は約1e-6（角度は 65,536 まで）。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - 精度 `precision` (`string`): `""`

<span id="node-tan"></span>
##### Tan

`Tan` — 角度（ラジアン）のタンジェント。「高速」の相対誤差は約3e-6（角度は 65,536 まで）。

- **入力:** A `a`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`float`): `0.0`
  - 精度 `precision` (`string`): `""`

<span id="node-twopi"></span>
##### TwoPI

`TwoPI` — 2π を出力します。

- **入力:** なし
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="family-9-integers"></span>
#### 整数と型変換

<span id="node-floattoint32"></span>
##### スカラー→Int32（ゼロ方向に切り捨て）

`FloatToInt32` — 浮動小数点数を符号付き 32 ビット整数に明示変換します。

- **入力:** Value `a`: `Float`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-int32add"></span>
##### Int32 加算

`Int32Add` — A と B を加算します。

- **入力:** A `a`: `Int32`, B `b`: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32divide"></span>
##### Int32 除算

`Int32Divide` — A を B で割ります。

- **入力:** A `a`: `Int32`, B `b`: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `1`

<span id="node-int32multiply"></span>
##### Int32 乗算

`Int32Multiply` — A と B を乗算します。

- **入力:** A `a`: `Int32`, B `b`: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32subtract"></span>
##### Int32 減算

`Int32Subtract` — A から B を引きます。

- **入力:** A `a`: `Int32`, B `b`: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`int`): `0`
  - B `b` (`int`): `0`

<span id="node-int32tofloat"></span>
##### Int32→スカラー

`Int32ToFloat` — 符号付き 32 ビット整数を浮動小数点数に明示変換します。

- **入力:** Value `a`: `Int32`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="family-9-time"></span>
#### 時間

<span id="node-time"></span>
##### 時間

`Time` — エフェクトが始まってからの秒数です。Spawnable Group の中では、そのインスタンスが始まってからの秒数です。パーティクルの Spawn・Update や Render Graph の中でも同じで、どのパーティクルも同じ時間を読みます。パーティクルの年齢には パーティクルの経過時間 を使います。Point Attributes の中では 0 です。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

### ベクトル {#family-18}

<span id="family-18-arithmetic"></span>
#### ベクトル演算

<span id="node-absvector2"></span>
##### AbsVector2

`AbsVector2` — 絶対値を求めます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-absvector3"></span>
##### AbsVector3

`AbsVector3` — 絶対値を求めます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-absvector4"></span>
##### AbsVector4

`AbsVector4` — 絶対値を求めます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-addvector2"></span>
##### Vector2 加算

`AddVector2` — A と B を加算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-addvector3"></span>
##### Vector3 加算

`AddVector3` — A と B を加算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-addvector4"></span>
##### Vector4 加算

`AddVector4` — A と B を加算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-colorramp"></span>
##### 色のグラデーション

`ColorRamp` — 並べた色の中から、位置の色を出します。0 が最初の色、1 が最後の色で、その間に 14 個までキーを置けます。0 より前と 1 より後は、端の色のままです。同じ位置の 2 つのキーは、くっきりした境目になります。

- **入力:** 位置 `position`: `Float`, 最初の色 `start`: `Color`, 最後の色 `end`: `Color`
- **出力:** 色 `value`: `Color`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `gradient`, `グラデーション`
- **設定と既定値:**
  - 位置 `position` (`float`): `0.0`
  - 最初の色 `start` (`color`): `[0, 0, 0, 1]`
  - 最後の色 `end` (`color`): `[1, 1, 1, 1]`
  - キー `keys` (`colorKeys`): `[]`
  - キーの間 `between` (`string`): `"linear"`

<span id="node-dividevector2"></span>
##### Vector2 除算

`DivideVector2` — A を B で割ります。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-dividevector3"></span>
##### Vector3 除算

`DivideVector3` — A を B で割ります。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-dividevector4"></span>
##### Vector4 除算

`DivideVector4` — A を B で割ります。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-evendirections"></span>
##### 均等な方向

`EvenDirections` — 球、上半分の球、水平な円のどれかに、決めた数だけ方向を均等に並べ、そのうちの 1 本を出します。長さは 1 です。番号は 0 から数えます。たとえば「粒のイベント」の「Burst の中の番号」をつなぎます。番号が数を超えると、また上から始まります。上は +Y です。

- **入力:** 番号 `number`: `Float`, 数 `count`: `Float`
- **出力:** 方向 `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `fibonacci`, `golden angle`, `sphere`, `spread`, `黄金角`, `球`, `均等`
- **設定と既定値:**
  - 番号 `number` (`float`): `0.0`
  - 数 `count` (`float`): `20.0`
  - 形状 `shape` (`string`): `"sphere"`

<span id="node-lerpvector2"></span>
##### LerpVector2

`LerpVector2` — 重み入力で A から B へ線形補間します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`, T `c`: `Float`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector3"></span>
##### LerpVector3

`LerpVector3` — 重み入力で A から B へ線形補間します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`, T `c`: `Float`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-lerpvector4"></span>
##### LerpVector4

`LerpVector4` — 重み入力で A から B へ線形補間します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`, T `c`: `Float`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - T `c` (`float`): `0.5`

<span id="node-maxvector2"></span>
##### MaxVector2

`MaxVector2` — 大きい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-maxvector3"></span>
##### MaxVector3

`MaxVector3` — 大きい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-maxvector4"></span>
##### MaxVector4

`MaxVector4` — 大きい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-minvector2"></span>
##### MinVector2

`MinVector2` — 小さい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-minvector3"></span>
##### MinVector3

`MinVector3` — 小さい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-minvector4"></span>
##### MinVector4

`MinVector4` — 小さい方の値を返します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-multiplyvector2"></span>
##### Vector2 乗算

`MultiplyVector2` — A と B を乗算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[1.0, 1.0]`
  - B `b` (`vector2`): `[1.0, 1.0]`

<span id="node-multiplyvector3"></span>
##### Vector3 乗算

`MultiplyVector3` — A と B を乗算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[1.0, 1.0, 1.0]`
  - B `b` (`vector3`): `[1.0, 1.0, 1.0]`

<span id="node-multiplyvector4"></span>
##### Vector4 乗算

`MultiplyVector4` — A と B を乗算します。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`
  - B `b` (`vector4`): `[1.0, 1.0, 1.0, 1.0]`

<span id="node-remapvector2"></span>
##### Remap Vector2

`RemapVector2` — 値を、ある範囲から別の範囲へ移します。「元の下端」は「先の下端」に、「元の上端」は「先の上端」になり、ほかの値はその間に入ります。元の範囲の外の値は、先の範囲の外へ出ます。止めるには Clamp を足します。ベクトルは数ごとに移します。

- **入力:** 値 `a`: `FloatX2`, 元の下端 `inLower`: `Float`, 元の上端 `inUpper`: `Float`, 先の下端 `outLower`: `Float`, 先の上端 `outUpper`: `Float`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `Map Range`
- **設定と既定値:**
  - 値 `a` (`vector2`): `[0.0, 0.0]`
  - 元の下端 `inLower` (`float`): `0.0`
  - 元の上端 `inUpper` (`float`): `1.0`
  - 先の下端 `outLower` (`float`): `0.0`
  - 先の上端 `outUpper` (`float`): `1.0`

<span id="node-remapvector3"></span>
##### Remap Vector3

`RemapVector3` — 値を、ある範囲から別の範囲へ移します。「元の下端」は「先の下端」に、「元の上端」は「先の上端」になり、ほかの値はその間に入ります。元の範囲の外の値は、先の範囲の外へ出ます。止めるには Clamp を足します。ベクトルは数ごとに移します。

- **入力:** 値 `a`: `FloatX3`, 元の下端 `inLower`: `Float`, 元の上端 `inUpper`: `Float`, 先の下端 `outLower`: `Float`, 先の上端 `outUpper`: `Float`
- **出力:** 値 `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `Map Range`
- **設定と既定値:**
  - 値 `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - 元の下端 `inLower` (`float`): `0.0`
  - 元の上端 `inUpper` (`float`): `1.0`
  - 先の下端 `outLower` (`float`): `0.0`
  - 先の上端 `outUpper` (`float`): `1.0`

<span id="node-remapvector4"></span>
##### Remap Vector4

`RemapVector4` — 値を、ある範囲から別の範囲へ移します。「元の下端」は「先の下端」に、「元の上端」は「先の上端」になり、ほかの値はその間に入ります。元の範囲の外の値は、先の範囲の外へ出ます。止めるには Clamp を足します。ベクトルは数ごとに移します。

- **入力:** 値 `a`: `FloatX4`, 元の下端 `inLower`: `Float`, 元の上端 `inUpper`: `Float`, 先の下端 `outLower`: `Float`, 先の上端 `outUpper`: `Float`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `Map Range`
- **設定と既定値:**
  - 値 `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - 元の下端 `inLower` (`float`): `0.0`
  - 元の上端 `inUpper` (`float`): `1.0`
  - 先の下端 `outLower` (`float`): `0.0`
  - 先の上端 `outUpper` (`float`): `1.0`

<span id="node-subtractvector2"></span>
##### Vector2 減算

`SubtractVector2` — A から B を引きます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-subtractvector3"></span>
##### Vector3 減算

`SubtractVector3` — A から B を引きます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-subtractvector4"></span>
##### Vector4 減算

`SubtractVector4` — A から B を引きます。 成分ごとに計算します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="family-18-components"></span>
#### 成分と型変換

<span id="node-breakvector2"></span>
##### Vector2 分解

`BreakVector2` — ベクトルの各成分を個別の出力ピンに分けます。

- **入力:** Value `a`: `FloatX2`
- **出力:** X `x`: `Float`, Y `y`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-breakvector3"></span>
##### Vector3 分解

`BreakVector3` — ベクトルの各成分を個別の出力ピンに分けます。

- **入力:** Value `a`: `FloatX3`
- **出力:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-breakvector4"></span>
##### Vector4 分解

`BreakVector4` — ベクトルの各成分を個別の出力ピンに分けます。

- **入力:** Value `a`: `FloatX4`
- **出力:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-colortovector4"></span>
##### Color から Vector4

`ColorToVector4` — RGBA の各成分を Vector4 として扱います。

- **入力:** Color `a`: `Color`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-composevector2"></span>
##### Vector2 を合成

`ComposeVector2` — 2 つの数値（X、Y）から Vector2 を作ります。つないでいない入力は、インスペクターの値を使います。

- **入力:** X `x`: `Float`, Y `y`: `Float`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - X `x` (`float`): `0.0`
  - Y `y` (`float`): `0.0`

<span id="node-composevector3"></span>
##### Vector3 を合成

`ComposeVector3` — 3 つの数値（X、Y、Z）から Vector3 を作ります。別々の値からスケールやオフセットを作るときに使います。つないでいない入力は、インスペクターの値を使います。逆は Vector3 分解です。

- **入力:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - X `x` (`float`): `0.0`
  - Y `y` (`float`): `0.0`
  - Z `z` (`float`): `0.0`

<span id="node-composevector4"></span>
##### Compose Vector4

`ComposeVector4` — 4 個のスカラー入力を Vector4 に組み立てます。

- **入力:** R `r`: `Float`, G `g`: `Float`, B `b`: `Float`, A `a`: `Float`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - R `r` (`float`): `0.0`
  - G `g` (`float`): `0.0`
  - B `b` (`float`): `0.0`
  - A `a` (`float`): `1.0`

<span id="node-maskvector2"></span>
##### Vector2 マスク

`MaskVector2` — ノードの成分設定で使用する成分を選びます。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - チャンネル（x, y, z, w） `channels` (`string`): `"xy"`

<span id="node-maskvector3"></span>
##### Vector3 マスク

`MaskVector3` — ノードの成分設定で使用する成分を選びます。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - チャンネル（x, y, z, w） `channels` (`string`): `"xyz"`

<span id="node-maskvector4"></span>
##### Vector4 マスク

`MaskVector4` — ノードの成分設定で使用する成分を選びます。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - チャンネル（x, y, z, w） `channels` (`string`): `"xyzw"`

<span id="node-scalartovector2"></span>
##### スカラーから Vector2

`ScalarToVector2` — スカラーの値をベクトルの各成分にコピーします。

- **入力:** Value `a`: `Float`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-scalartovector3"></span>
##### スカラーから Vector3

`ScalarToVector3` — スカラーの値をベクトルの各成分にコピーします。

- **入力:** Value `a`: `Float`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-scalartovector4"></span>
##### スカラーから Vector4

`ScalarToVector4` — スカラーの値をベクトルの各成分にコピーします。

- **入力:** Value `a`: `Float`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-vector2tovector3"></span>
##### Vector2 から Vector3

`Vector2ToVector3` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 追加成分の値 `fill` (`float`): `0.0`

<span id="node-vector2tovector4"></span>
##### Vector2 から Vector4

`Vector2ToVector4` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 追加成分の値 `fill` (`float`): `0.0`

<span id="node-vector3tovector2"></span>
##### Vector3 から Vector2

`Vector3ToVector2` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-vector3tovector4"></span>
##### Vector3 から Vector4

`Vector3ToVector4` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 追加成分の値 `fill` (`float`): `0.0`

<span id="node-vector4tocolor"></span>
##### Vector4 から Color

`Vector4ToColor` — 4 成分を RGBA として扱います。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `Color`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-vector4tovector2"></span>
##### Vector4 から Vector2

`Vector4ToVector2` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-vector4tovector3"></span>
##### Vector4 から Vector3

`Vector4ToVector3` — ベクトルの成分数を明示変換します。追加する成分がある場合は入力ピンを確認してください。

- **入力:** Value `a`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="family-18-geometry"></span>
#### 幾何演算

<span id="node-crossvector3"></span>
##### CrossVector3

`CrossVector3` — 二つの 3 次元ベクトルの外積を返します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector2"></span>
##### DotVector2

`DotVector2` — 内積をスカラーで返します。

- **入力:** A `a`: `FloatX2`, B `b`: `FloatX2`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`
  - B `b` (`vector2`): `[0.0, 0.0]`

<span id="node-dotvector3"></span>
##### DotVector3

`DotVector3` — 内積をスカラーで返します。

- **入力:** A `a`: `FloatX3`, B `b`: `FloatX3`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`
  - B `b` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-dotvector4"></span>
##### DotVector4

`DotVector4` — 内積をスカラーで返します。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`
  - B `b` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-lengthvector2"></span>
##### LengthVector2

`LengthVector2` — ユークリッド長をスカラーで返します。

- **入力:** A `a`: `FloatX2`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-lengthvector3"></span>
##### LengthVector3

`LengthVector3` — ユークリッド長をスカラーで返します。

- **入力:** A `a`: `FloatX3`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-lengthvector4"></span>
##### LengthVector4

`LengthVector4` — ユークリッド長をスカラーで返します。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

<span id="node-normalizevector2"></span>
##### NormalizeVector2

`NormalizeVector2` — ベクトルの方向を正規化します。

- **入力:** A `a`: `FloatX2`
- **出力:** Value `value`: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector2`): `[0.0, 0.0]`

<span id="node-normalizevector3"></span>
##### NormalizeVector3

`NormalizeVector3` — ベクトルの方向を正規化します。

- **入力:** A `a`: `FloatX3`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector3`): `[0.0, 0.0, 0.0]`

<span id="node-normalizevector4"></span>
##### NormalizeVector4

`NormalizeVector4` — ベクトルの方向を正規化します。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A `a` (`vector4`): `[0.0, 0.0, 0.0, 0.0]`

### 行列 / Transform {#family-10}

<span id="node-decomposetransform"></span>
#### Transform を分解

`DecomposeTransform` — 変換行列から位置・回転・スケールを取り出します。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** Position `position`: `FloatX3`, Rotation (degrees) (X roll, Y pitch, Z yaw) `rotation`: `FloatX3`, Scale (reflection sign on X) `scale`: `FloatX3`, Valid (1=TRS, 0=failure; outputs zero) `valid`: `Float`, Rotation (quaternion) (XYZW) `quaternion`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-extracttrmatrix"></span>
#### TR 行列を抽出 (Scale なし)

`ExtractTRMatrix` — 行列から平行移動と回転のみを抽出し、Scale を (1, 1, 1) にリセットします。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** TR Matrix `value`: `Matrix3x4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-matrixaxes"></span>
#### 行列の軸

`MatrixAxes` — 変換行列を X・Y・Z 軸の列と移動量に分解します。カメラでは X = Right、Y = Up、Z = Forward です。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** X 軸 `xAxis`: `FloatX3`, Y 軸 `yAxis`: `FloatX3`, Z 軸 `zAxis`: `FloatX3`, 移動量 `translation`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-matrixbreak"></span>
#### 行列を行に分解

`MatrixBreak` — 行列の各行を個別に取り出します。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 行列の型（未接続のとき） `type` (`MatrixType`): 3x4 (1) — 選択肢: 3x3 / 3x4 / 4x4

<span id="node-matrixcompose"></span>
#### 行列を作成

`MatrixCompose` — 各行から行列を組み立てます。

- **入力:** Row 0 `row0`: `FloatX4`, Row 1 `row1`: `FloatX4`, Row 2 `row2`: `FloatX4`, Row 3 `row3`: `FloatX4`
- **出力:** Matrix `value`: `Matrix`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、Attribute、Local Field、パーティクルの Constraint、プレビューの動きのグラフ
- **設定と既定値:**
  - 行 0 `row0` (`vector4`): `[1, 0, 0, 0]`
  - 行 1 `row1` (`vector4`): `[0, 1, 0, 0]`
  - 行 2 `row2` (`vector4`): `[0, 0, 1, 0]`
  - 行 3 `row3` (`vector4`): `[0, 0, 0, 1]`
  - 行列の型 `type` (`MatrixType`): 3x4 (1) — 選択肢: 3x3 / 3x4 / 4x4

<span id="node-matrixinverse"></span>
#### 逆行列

`MatrixInverse` — 逆行列を求め、有効かどうかを確認します。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** Inverse (zero on failure) `value`: `Matrix`, Valid (1=success, 0=failure) `valid`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-matrixmultiply"></span>
#### 行列の積 (親 × ローカル)

`MatrixMultiply` — 入力順に二つの行列を掛け合わせます。

- **入力:** Parent `parent`: `Matrix`, Local `local`: `Matrix`
- **出力:** Matrix `value`: `Matrix`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、Attribute、Local Field、パーティクルの Constraint、プレビューの動きのグラフ

<span id="node-tomatrix3x3"></span>
#### 3x3 行列に変換

`ToMatrix3x3` — 3x4 行列の回転とスケールを残し、移動量を捨てます。

- **入力:** Matrix `matrix`: `Matrix3x4`
- **出力:** Matrix 3x3 `value`: `Matrix3x3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-tomatrix3x4"></span>
#### 3x4 行列に変換

`ToMatrix3x4` — 3x3 または 4x4 の行列を 3x4 にします。3x3 は移動量 0 になります。4x4 は先頭 3 行を使い、最後の行が (0, 0, 0, 1) でなかったときは Valid が 0 になります。

- **入力:** Matrix `matrix`: `Matrix`
- **出力:** Matrix 3x4 `value`: `Matrix3x4`, Valid (1=affine, 0=dropped a projective row) `valid`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-tomatrix4x4"></span>
#### 4x4 行列に変換

`ToMatrix4x4` — 3x4 のアフィン行列に行 (0, 0, 0, 1) を足して 4x4 にします。行列型の出力プロパティなど、4x4 を受け取る入力の前に使います。

- **入力:** Matrix `matrix`: `Matrix3x4`
- **出力:** Matrix 4x4 `value`: `Matrix4x4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-transform"></span>
#### 位置・回転・スケール

`Transform` — 位置・回転・スケールからローカル行列を作ります。親を接続すると親 × ローカル（右から作用）、未接続ならローカルのままです。

- **入力:** 親（省略可能な親行列。出力は 親 × ローカル、未接続の場合はローカル行列です。） `parent`: `Matrix3x4`, Position `position`: `FloatX3`, Rotation `rotation`: `FloatX3`, Scale `scale`: `FloatX3`
- **出力:** Matrix `value`: `Matrix3x4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、Attribute、Local Field、パーティクルの Constraint、プレビューの動きのグラフ
- **検索でも見つかる語:** `Make Transform`, `TRS`, `SRT`, `Position Rotation Scale`
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 回転（度）（X ロール・Y ピッチ・Z ヨー） `rotation` (`vector3`): `[0, 0, 0]`
  - スケール `scale` (`vector3`): `[1, 1, 1]`
  - 合成順（行列の積・右から作用） `order` (`TransformOrder`): TRS (0) — 選択肢: TRS / TSR / RTS / RST / STR / SRT

<span id="node-transformdirection"></span>
#### 方向を変換

`TransformDirection` — 行列の平行移動を除いて、ベクトルを回転（とスケール）します（w = 0）。行列の回転とスケールは掛かり、平行移動は掛かりません。

- **入力:** Matrix `matrix`: `Matrix`, Direction `direction`: `FloatX3`
- **出力:** Direction `value`: `FloatX3`, W `w`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 方向 `direction` (`vector3`): `[0, 0, 1]`

<span id="node-transformpoint"></span>
#### 座標を変換

`TransformPoint` — 平行移動を含めて点を変換します。回転だけを入れた **Transform** とつなぐと、点を原点の周りに回転します。点をずらすだけなら **Add** を使います。

- **入力:** Matrix `matrix`: `Matrix`, Point (W=1) `point`: `FloatX3`
- **出力:** Point `value`: `FloatX3`, W `w`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **検索でも見つかる語:** `Rotate Point`, `Translate Point`
- **設定と既定値:**
  - 座標 `point` (`vector3`): `[0, 0, 0]`

<span id="node-twopointtransform"></span>
#### 2 点の間の変換

`TwoPointTransform` — 2 つの点の間にメッシュを置きます。ビーム、レーザー、動く 2 点の間の稲妻に使います。行列は中点（または 始点）に置かれ、長さの軸 を 終点 の方へ向け、その軸を 2 点の距離に合わせて伸ばします。その軸に沿って 1 m のメッシュが、始点 から 終点 まで届きます。残りの 2 軸は 幅 倍になります。そのうち 長さの軸 の次の軸（X と Z のときは Y、Y のときは Z）は、できるだけ 上 の方を向きます。最後の軸は右手系になるように決まります。上 が向きと平行なときは、代わりに +Z を使います（向きが Z に沿うときは +X）。始点 と 終点 が同じ点のときは、回転なし・長さ 0 です。長さ（2 点の距離、メートル）と 方向（始点 から 終点 への単位ベクトル、2 点が同じなら 0）も出力します。

- **入力:** 始点 `start`: `FloatX3`, 終点 `end`: `FloatX3`, 上 `up`: `FloatX3`, 幅 `width`: `Float`
- **出力:** Matrix `value`: `Matrix3x4`, 長さ `length`: `Float`, 方向 `direction`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 始点 `start` (`vector3`): `[0, 0, 0]`
  - 終点 `end` (`vector3`): `[0, 0, 1]`
  - 上 `up` (`vector3`): `[0, 1, 0]`
  - 幅 `width` (`float`): `1.0`
  - 長さの軸（始点から終点へ伸ばすメッシュの軸） `lengthAxis` (`TwoPointLengthAxis`): Y (1) — 選択肢: X / Y / Z
  - ピボット `pivot` (`TwoPointPivot`): 中央（中点。ピボットが中心のメッシュ用） (0) — 選択肢: 中央（中点。ピボットが中心のメッシュ用） / 始点（ピボットが端にあるメッシュ用）

### 向き {#family-12}

<span id="node-cameraanchor"></span>
#### カメラの基準

`CameraAnchor` — カメラを追う行列です。プレイヤーのまわりに出すエミッター（雨、雪）に使います。現在のカメラ の カメラ行列 をつなぎ、基準の行列 をパーティクルの Emitter 行列 につなぎます。位置 はカメラの位置だけを追い、軸は世界の軸のままです。位置とヨー は、カメラが見ている方向（地面に平らにした向き）へ、世界の上向きの軸のまわりで回します。ピッチとロールは引き継がないので、プレイヤーが上や下を見ても、ボリュームは傾きません。回転すべて は、カメラの回転をすべて引き継ぎます（ビューに固定したボリューム向け）。Offset は基準を自分の軸で動かします（たとえば 8 m 前）。カメラ行列 をつながないときは、世界の原点です。

- **入力:** カメラ行列 `camera`: `Matrix`
- **出力:** 基準の行列 `matrix`: `Matrix`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - 追う方法 `rotation` (`CameraAnchorFollow`): 位置 (0) — 選択肢: 位置 / 位置とヨー / 回転すべて
  - オフセット（m） `offset` (`vector3`): `[0, 0, 0]`

<span id="node-currentcamera"></span>
#### 現在のカメラ

`CurrentCamera` — ゲームがシミュレーション用に渡すエフェクトカメラ。エフェクト空間のワールド行列（列：Right・Up・Forward・Position）と Valid、さらに 投影（x：0 透視・1 平行、y：縦の画角（ラジアン）か平行投影の高さ、z：アスペクト、w：ニア）とカット（カメラが飛んだフレームだけ 1）です。ビューでどのカメラかを選びます。既定は Game（プレイヤーのカメラ）で、ゲームがカメラを渡す好きな名前も使えます。位置や軸は 行列の軸 または Transform を分解 で取り出します。ビューごとの描画には Render Graph の描画ビューを使います。

- **入力:** なし
- **出力:** カメラ行列 `matrix`: `Matrix`, 有効 `valid`: `Float`, 投影（モード・画角か高さ・アスペクト・ニア） `projection`: `FloatX4`, カット `cut`: `Float`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - ビュー `view` (`string`): `"Game"`

### クォータニオン {#family-group-quaternion}

<span id="node-quaternionaxisangle"></span>
#### 軸角からクォータニオン

`QuaternionAxisAngle` — 軸を正規化し、右手系の正方向に指定角度（度）だけ回転します。軸が 0 のときは回転なしになります。オイラー角の X/Y とは符号が逆です。

- **入力:** Axis `axis`: `FloatX3`, Angle (degrees) `angle`: `Float`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 回転軸 `axis` (`vector3`): `[0, 0, 1]`
  - 角度（度） `angle` (`float`): `0`

<span id="node-quaternioncompose"></span>
#### クォータニオン XYZW 合成

`QuaternionCompose` — 4つの数値から FloatX4 XYZW を構築します。自動正規化はしません。W の既定値は1。ゼロは有効な回転ではありません。

- **入力:** X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - X `x` (`float`): `0`
  - Y `y` (`float`): `0`
  - Z `z` (`float`): `0`
  - W `w` (`float`): `1`

<span id="node-quaternionconjugate"></span>
#### 共役クォータニオン

`QuaternionConjugate` — (-X,-Y,-Z,W) を返します。自動正規化はしません。逆クォータニオンと等しいのは単位長の場合だけです。

- **入力:** Quaternion XYZW `q`: `FloatX4`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionconstant"></span>
#### クォータニオン

`QuaternionConstant` — XYZW で表す固定の回転です（既定は回転なしの (0, 0, 0, 1)）。エフェクトのコンパイル時に正規化します。ゼロはコンパイルエラーです。

- **入力:** 定義上の既定ピン: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `value` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionfromeuler"></span>
#### オイラー角からクォータニオン

`QuaternionFromEuler` — 単位は度。LIBERA の行列と同じ Rz(ヨー)*Ry(-ピッチ)*Rx(-ロール) です。出力 XYZW はオイラー角の成分ではありません。

- **入力:** Roll Pitch Yaw (degrees) `euler`: `FloatX3`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - ロール X / ピッチ Y / ヨー Z（度） `euler` (`vector3`): `[0, 0, 0]`

<span id="node-quaternionidentity"></span>
#### クォータニオン単位回転

`QuaternionIdentity` — 回転なしを表す FloatX4 XYZW = (0,0,0,1)。成分はベクトル4分解の X/Y/Z/W ピンで取り出せます。

- **入力:** なし
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ

<span id="node-quaternioninverse"></span>
#### 逆クォータニオン

`QuaternionInverse` — 非単位長も含め conjugate(q)/length(q)^2 を返します。ゼロはエラーです。

- **入力:** Quaternion XYZW `q`: `FloatX4`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionmultiply"></span>
#### クォータニオン乗算

`QuaternionMultiply` — ハミルトン積 A*B。B を先に、A を後に適用します。自動正規化や暗黙のベクトル回転はしません。

- **入力:** A (applied second) `a`: `FloatX4`, B (applied first) `b`: `FloatX4`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - A（後に適用） `a` (`vector4`): `[0, 0, 0, 1]`
  - B（先に適用） `b` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionnormalize"></span>
#### クォータニオン正規化

`QuaternionNormalize` — XYZW を桁あふれに配慮して正規化します。ゼロを単位回転に置き換えず、エラーにします。

- **入力:** Quaternion XYZW `q`: `FloatX4`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaternionrotatevector"></span>
#### クォータニオンでベクトル回転

`QuaternionRotateVector` — 正規化した XYZW で明示的にベクトルを回転します。移動・拡縮はしません。ゼロはエラーです。

- **入力:** Quaternion XYZW `q`: `FloatX4`, Vector `vector`: `FloatX3`
- **出力:** Rotated Vector `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`
  - ベクトル `vector` (`vector3`): `[1, 0, 0]`

<span id="node-quaternionslerp"></span>
#### クォータニオン球面補間

`QuaternionSlerp` — 両端を正規化し最短回転を補間します。T を0..1に制限し、q/-q やほぼ同じ向きにも対応します。ゼロの端点はエラーです。

- **入力:** From XYZW `a`: `FloatX4`, To XYZW `b`: `FloatX4`, T (0..1) `t`: `Float`
- **出力:** Quaternion XYZW `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 開始（XYZW） `a` (`vector4`): `[0, 0, 0, 1]`
  - 終了（XYZW） `b` (`vector4`): `[0, 0, 0, 1]`
  - T (0..1) `t` (`float`): `0.5`

<span id="node-quaterniontoeuler"></span>
#### クォータニオンからオイラー角

`QuaternionToEuler` — XYZW を正規化し、行列と同じロール/ピッチ/ヨー（度）を返します。ジンバルロック時はロールを0にします。ゼロはエラーです。

- **入力:** Quaternion XYZW `q`: `FloatX4`
- **出力:** Roll Pitch Yaw (degrees) `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`

<span id="node-quaterniontomatrix"></span>
#### クォータニオンを行列に

`QuaternionToMatrix` — クォータニオン XYZW の回転行列（3x3）を返します。先に正規化し、ゼロのときは単位行列です。移動を足すには 3x4 行列に変換、行列でベクトルを回すには 方向を変換 を使います。

- **入力:** Quaternion XYZW `q`: `FloatX4`
- **出力:** Matrix 3x3 `value`: `Matrix3x3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - クォータニオン（XYZW） `q` (`vector4`): `[0, 0, 0, 1]`

### 乱数 {#family-group-random}

<span id="node-randomfloat"></span>
#### スカラー乱数

`RandomFloat` — シードとサンプル番号から状態を持たず最小値～最大値を生成します。逆順は交換します。識別子は Scalar ピン上の整数 0..4294967295 です。 つながっていないとき、CPU のステージと Render Graph ではシードにパーティクルのものを使い、0 のサンプル番号はノードの ID から決まる番号になるため、パーティクルごと・ノードごとに違う値になります。 ノードシード（0..65535）は、このノード専用の乱数列を選びます。ノードシードを変えると同じシードから別の値になり、同じノードシードなら同じ値になります。パーティクルやインスタンスのシードには引き続き従います。GPU では random(seed, sample, nodeSeed * 65536u) が同じ値になります。

- **入力:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min `min`: `Float`, Max `max`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - シード（整数 0..4294967295） `seed` (`float`): `0`
  - サンプル番号（整数 0..4294967295） `sampleIndex` (`float`): `0`
  - 最小値 `min` (`float`): `0`
  - 最大値 `max` (`float`): `1`
  - ノードシード（整数 0..65535） `nodeSeed` (`float`): `0`
  - 乱数の元 `seedFrom` (`RandomSeedSource`): 入っている場所と同じ (0) — 選択肢: 入っている場所と同じ / いつも同じ / 共通（ゲーム） / 完全にランダム

<span id="node-randominsphere"></span>
#### 単位球内の乱数

`RandomInSphere` — 半径に立方根を用い、体積を考慮して単位球内の点を生成します。シードと番号は符号なし32ビット整数値の Scalar です。 つながっていないとき、CPU のステージと Render Graph ではシードにパーティクルのものを使い、0 のサンプル番号はノードの ID から決まる番号になるため、パーティクルごと・ノードごとに違う値になります。 ノードシード（0..65535）は、このノード専用の乱数列を選びます。ノードシードを変えると同じシードから別の値になり、同じノードシードなら同じ値になります。パーティクルやインスタンスのシードには引き続き従います。GPU では random(seed, sample, nodeSeed * 65536u) が同じ値になります。

- **入力:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **出力:** Point `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - シード（整数 0..4294967295） `seed` (`float`): `0`
  - サンプル番号（整数 0..4294967295） `sampleIndex` (`float`): `0`
  - ノードシード（整数 0..65535） `nodeSeed` (`float`): `0`
  - 乱数の元 `seedFrom` (`RandomSeedSource`): 入っている場所と同じ (0) — 選択肢: 入っている場所と同じ / いつも同じ / 共通（ゲーム） / 完全にランダム

<span id="node-randomint"></span>
#### 整数乱数（Scalar）

`RandomInt` — 両端を含む最小値～最大値の整数を Scalar で返します。逆順は交換。端点は符号付き32ビット整数。棄却法で剰余写像の偏りを除きます。Int32 へは明示変換してください。 つながっていないとき、CPU のステージと Render Graph ではシードにパーティクルのものを使い、0 のサンプル番号はノードの ID から決まる番号になるため、パーティクルごと・ノードごとに違う値になります。 ノードシード（0..65535）は、このノード専用の乱数列を選びます。ノードシードを変えると同じシードから別の値になり、同じノードシードなら同じ値になります。パーティクルやインスタンスのシードには引き続き従います。GPU では random(seed, sample, nodeSeed * 65536u) が同じ値になります。

- **入力:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min (inclusive integer) `min`: `Float`, Max (inclusive integer) `max`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **出力:** Integer (Scalar) `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - シード（整数 0..4294967295） `seed` (`float`): `0`
  - サンプル番号（整数 0..4294967295） `sampleIndex` (`float`): `0`
  - 最小値（端を含む整数） `min` (`float`): `0`
  - 最大値（端を含む整数） `max` (`float`): `10`
  - ノードシード（整数 0..65535） `nodeSeed` (`float`): `0`
  - 乱数の元 `seedFrom` (`RandomSeedSource`): 入っている場所と同じ (0) — 選択肢: 入っている場所と同じ / いつも同じ / 共通（ゲーム） / 完全にランダム

<span id="node-randomunitsphere"></span>
#### 単位球面上の乱数

`RandomUnitSphere` — Zと方位角の等面積標本化で単位球面上の方向を生成します。シードと番号は符号なし32ビット整数値の Scalar です。 つながっていないとき、CPU のステージと Render Graph ではシードにパーティクルのものを使い、0 のサンプル番号はノードの ID から決まる番号になるため、パーティクルごと・ノードごとに違う値になります。 ノードシード（0..65535）は、このノード専用の乱数列を選びます。ノードシードを変えると同じシードから別の値になり、同じノードシードなら同じ値になります。パーティクルやインスタンスのシードには引き続き従います。GPU では random(seed, sample, nodeSeed * 65536u) が同じ値になります。

- **入力:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Node Seed (0..65535) `nodeSeed`: `Float`
- **出力:** Unit Direction `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - シード（整数 0..4294967295） `seed` (`float`): `0`
  - サンプル番号（整数 0..4294967295） `sampleIndex` (`float`): `0`
  - ノードシード（整数 0..65535） `nodeSeed` (`float`): `0`
  - 乱数の元 `seedFrom` (`RandomSeedSource`): 入っている場所と同じ (0) — 選択肢: 入っている場所と同じ / いつも同じ / 共通（ゲーム） / 完全にランダム

<span id="node-randomvector3"></span>
#### 3D ベクトル乱数

`RandomVector3` — XYZごとに異なるストリームで直方体内の値を生成します。逆順の端点は成分ごとに交換。シードと番号は符号なし32ビット整数値の Scalar です。 つながっていないとき、CPU のステージと Render Graph ではシードにパーティクルのものを使い、0 のサンプル番号はノードの ID から決まる番号になるため、パーティクルごと・ノードごとに違う値になります。 ノードシード（0..65535）は、このノード専用の乱数列を選びます。ノードシードを変えると同じシードから別の値になり、同じノードシードなら同じ値になります。パーティクルやインスタンスのシードには引き続き従います。GPU では random(seed, sample, nodeSeed * 65536u) が同じ値になります。

- **入力:** Seed (uint32) `seed`: `Float`, Sample Index (uint32) `sampleIndex`: `Float`, Min XYZ `min`: `FloatX3`, Max XYZ `max`: `FloatX3`, Node Seed (0..65535) `nodeSeed`: `Float`
- **出力:** Vector `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - シード（整数 0..4294967295） `seed` (`float`): `0`
  - サンプル番号（整数 0..4294967295） `sampleIndex` (`float`): `0`
  - 最小 XYZ `min` (`vector3`): `[0, 0, 0]`
  - 最大 XYZ `max` (`vector3`): `[1, 1, 1]`
  - ノードシード（整数 0..65535） `nodeSeed` (`float`): `0`
  - 乱数の元 `seedFrom` (`RandomSeedSource`): 入っている場所と同じ (0) — 選択肢: 入っている場所と同じ / いつも同じ / 共通（ゲーム） / 完全にランダム

### カーブノード {#family-0}

<span id="node-floatfcurve"></span>
#### Fカーブ（スカラー）

`FloatFCurve` — Time につないだ時間での F カーブの値を出力します。つながないときは「時間」ノードと同じで、エフェクトまたは Spawnable インスタンスが始まってからの秒数を使います。パーティクルの寿命に沿ったカーブには、パーティクルの経過時間（秒）か正規化経過時間（0〜1）を Time につなぎます。

- **入力:** Time `time`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - テーブル `lut` (`string`): `""`
  - テーブルのサンプル数（0 = エフェクトの設定） `lutSamples` (`int`): `0`
  - テーブルの精度 `lutBits` (`string`): `""`


<span id="category-composition"></span>
## Group とホスト入出力

### グラフノード {#family-4}

<span id="node-graphgroup"></span>
#### Graph Group

`GraphGroup` — グラフをまとめ、入出力の境界を公開します。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** すべてのグラフ

<span id="node-spawnablegroup"></span>
#### Spawnable Group

`SpawnableGroup` — ダブルクリックして生成されるインスタンスを編集します。Then は Spawn 時に即座に発火し、Destroy は自然終了時のみ発火します。一時停止 がオンの間、インスタンスは止まります。時間が止まり、計算もされず、止まったときの絵のまま表示されます。

- **入力:** Spawn `spawn`: `Signal`, インスタンスの行列 `instanceMatrix`: `Matrix`, 一時停止 `paused`: `Bool`
- **出力:** Then (immediate) `then`: `Signal`, Destroy (natural) `destroy`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - インスタンスの行列の取り込み `instanceMatrixBinding` (`SpawnInputMode`): 生成時に固定 (0) — 選択肢: 生成時に固定 / 随時更新
  - 乱数の元 `seedFrom` (`SystemSeedSource`): エフェクト (0) — 選択肢: エフェクト / いつも同じ（自分のシード） / 完全にランダム
  - シード `seed` (`float`): `0`

### Group の入出力 {#family-5}

<span id="node-groupinputbool"></span>
#### Group 入力（真偽値）

`GroupInputBool` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `Bool`
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`bool`): `false`

<span id="node-groupinputcolor"></span>
#### Group 入力 (Color)

`GroupInputColor` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `Color`
- **出力:** 定義上の既定ピン: `Color`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupinputfloat"></span>
#### Group 入力 (Scalar)

`GroupInputFloat` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`float`): `0`

<span id="node-groupinputint32"></span>
#### Group 入力 (Int32)

`GroupInputInt32` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `Int32`
- **出力:** 定義上の既定ピン: `Int32`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`int`): `0`

<span id="node-groupinputmatrix"></span>
#### Group 入力 (Matrix)

`GroupInputMatrix` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `Matrix`
- **出力:** 定義上の既定ピン: `Matrix`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ

<span id="node-groupinputsignal"></span>
#### Group 入力 (Signal)

`GroupInputSignal` — 所属する Groupの境界にSignalの入力を作ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Signal`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ

<span id="node-groupinputvector2"></span>
#### Group 入力 (Vector2)

`GroupInputVector2` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `FloatX2`
- **出力:** 定義上の既定ピン: `FloatX2`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupinputvector3"></span>
#### Group 入力 (Vector3)

`GroupInputVector3` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupinputvector4"></span>
#### Group 入力 (Vector4)

`GroupInputVector4` — 所属する Groupの境界に値の入力を作ります。

- **入力:** 既定値 `value`: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-groupoutputbool"></span>
#### Group 出力（真偽値）

`GroupOutputBool` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `Bool`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`bool`): `false`

<span id="node-groupoutputcolor"></span>
#### Group 出力 (Color)

`GroupOutputColor` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `Color`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`color`): `[0, 0, 0, 1]`

<span id="node-groupoutputfloat"></span>
#### Group 出力 (Scalar)

`GroupOutputFloat` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`float`): `0`

<span id="node-groupoutputint32"></span>
#### Group 出力 (Int32)

`GroupOutputInt32` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `Int32`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`int`): `0`

<span id="node-groupoutputmatrix"></span>
#### Group 出力 (Matrix)

`GroupOutputMatrix` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `Matrix`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ

<span id="node-groupoutputsignal"></span>
#### Group 出力 (Signal)

`GroupOutputSignal` — 所属する Groupの境界にSignalの出力を作ります。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ

<span id="node-groupoutputvector2"></span>
#### Group 出力 (Vector2)

`GroupOutputVector2` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `FloatX2`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector2`): `[0, 0]`

<span id="node-groupoutputvector3"></span>
#### Group 出力 (Vector3)

`GroupOutputVector3` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `FloatX3`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-groupoutputvector4"></span>
#### Group 出力 (Vector4)

`GroupOutputVector4` — 所属する Groupの境界に値の出力を作ります。

- **入力:** 定義上の既定ピン: `FloatX4`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

### ゲーム I/O {#family-3}

<span id="node-inputproperty"></span>
#### 入力プロパティ

`InputProperty` — エフェクトのルートとホストの境界に値の入力を作ります。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、World Field、Local Field
- **設定と既定値:**
  - スコープ `scope` (`string`): `"Effect"`
  - 名前 `name` (`string`): `""`
  - 種類 `valueType` (`PropertyValueType`): Scalar (0) — 選択肢: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / 真偽値 / ワールド位置
  - 初期値 `initialValue` (`float`): `0`

<span id="node-inputsignal"></span>
#### 入力 Signal

`InputSignal` — ゲームが送るイベント。値の型を選ぶと、発火ごとの値が Value ピンに出ます。ゲーム I/O の「値を持つシグナル」を参照してください。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** Then `then`: `Signal`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - スコープ `scope` (`string`): `"Effect"`
  - 名前 `name` (`string`): `""`
  - 値の型 `valueType` (`SignalValueType`): なし (0) — 選択肢: なし / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / ワールド位置
  - プレビューの値 `previewValue` (`vector4`): `[0, 0, 0, 0]`

<span id="node-outputproperty"></span>
#### 出力プロパティ

`OutputProperty` — エフェクトのルートとホストの境界に値の出力を作ります。

- **入力:** Value `value`: `Float`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - 名前 `name` (`string`): `""`
  - 種類 `valueType` (`PropertyValueType`): Scalar (0) — 選択肢: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / 真偽値 / ワールド位置

<span id="node-outputsignal"></span>
#### 出力 Signal

`OutputSignal` — Signal が届くたびにゲームへ送るイベント。値の型を選ぶと、Value ピンの値がイベントに載ります。1 つのエフェクトにたくさんの炎があるときは、Spawnable Group の中に置くと、どれが送ったかがイベントでわかります（ゲーム I/O の「State Signal」）。

- **入力:** Signal `signal`: `Signal`, 位置 `position`: `FloatX3`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - スコープ `scope` (`string`): `"Effect"`
  - 名前 `name` (`string`): `""`
  - 値の型 `valueType` (`SignalValueType`): なし (0) — 選択肢: なし / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / ワールド位置

<span id="node-ownerdiscontinuity"></span>
#### 持ち主の不連続

`OwnerDiscontinuity` — エフェクトの持ち主がこのフレームで不連続に跳んだことを知らせます。カメラのカット、別のカメラやボーンへの切り替え、テレポートなどです。ゲームが報告するか（ReportOwnerDiscontinuity）、エンジン側が自動で検出します（付け替え、1 フレームの移動距離のしきい値、現在のカメラ のカット。エフェクトごとに切り替え可能）。何をするかはグラフで決めます。Then / 起きた を Emission のバースト（先に埋める）、寿命 を 0 にする入力（消す）、位置 に 移動量 を足す入力（置き直す）につなぎます。種類 と 距離 で分岐できます。種類 はゲームの値（0 以上）か、-1 付け替え、-2 テレポート、-3 カメラのカットです。起きた が 0 のフレームでは、ほかの出力は最後の報告の値のままです。

- **入力:** なし
- **出力:** Then `then`: `Signal`, 起きた `active`: `Float`, 種類 `kind`: `Float`, 移動量 `offset`: `FloatX3`, 距離 `distance`: `Float`, 差分行列 `delta`: `Matrix`, 前の行列 `previous`: `Matrix`, 新しい行列 `next`: `Matrix`
- **使える場所:** Effect Graph

### インスタンス別ゲームI/O {#family-6}

<span id="node-instanceinputproperty"></span>
#### インスタンス入力プロパティ

`InstanceInputProperty` — 生成済みインスタンスとホストの境界に値の入力を作ります。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - 名前 `name` (`string`): `""`
  - 種類 `valueType` (`PropertyValueType`): Scalar (0) — 選択肢: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / 真偽値 / ワールド位置
  - 初期値 `initialValue` (`float`): `0`

<span id="node-instanceinputsignal"></span>
#### インスタンス入力Signal

`InstanceInputSignal` — 生成された 1 つのインスタンス用の入力 Signal。値の型を選ぶと、発火ごとの値が出ます。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** Then `then`: `Signal`
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - 名前 `name` (`string`): `""`
  - 値の型 `valueType` (`SignalValueType`): なし (0) — 選択肢: なし / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / ワールド位置
  - プレビューの値 `previewValue` (`vector4`): `[0, 0, 0, 0]`

<span id="node-instanceoutputproperty"></span>
#### インスタンス出力プロパティ

`InstanceOutputProperty` — 生成済みインスタンスとホストの境界に値の出力を作ります。

- **入力:** Value `value`: `Float`
- **出力:** なし
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - 名前 `name` (`string`): `""`
  - 種類 `valueType` (`PropertyValueType`): Scalar (0) — 選択肢: Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / 真偽値 / ワールド位置

<span id="node-instanceoutputsignal"></span>
#### インスタンス出力Signal

`InstanceOutputSignal` — 生成された 1 つのインスタンスの出力 Signal。値の型を選ぶと、イベントに値が載ります。

- **入力:** Signal `signal`: `Signal`
- **出力:** なし
- **使える場所:** Spawnable Group
- **設定と既定値:**
  - 名前 `name` (`string`): `""`
  - 値の型 `valueType` (`SignalValueType`): なし (0) — 選択肢: なし / Scalar / Vector2 / Vector3 / Vector4 / Color / Matrix / ワールド位置

### ホストから受け取る変換 {#family-11}

<span id="node-instancematrix"></span>
#### インスタンスの行列

`InstanceMatrix` — この Spawnable インスタンスの変換です。グループの インスタンスの行列 ピンにつないだ値で、何もつながなければ単位行列です。Emitter や Draw の Matrix につなぐと、インスタンスの粒をその位置に出せます。この位置は、LOD の距離、描く順番、範囲の基準にもなります。

- **入力:** 定義上の既定ピン: `Matrix`
- **出力:** Matrix `value`: `Matrix3x4`
- **使える場所:** Spawnable Group

<span id="node-ownermatrix"></span>
#### 親の行列

`OwnerMatrix` — ホストから渡されたオーナーの変換を読み取ります。

- **入力:** 定義上の既定ピン: `Matrix`
- **出力:** Matrix `value`: `Matrix3x4`
- **使える場所:** Effect Graph、Spawnable Group、Attribute、Local Field、パーティクルの Constraint


<span id="category-visuals"></span>
## 描画とパーティクル

### 描画 {#family-14}

<span id="node-cpuparticledecalrenderer"></span>
#### CPU Decal Renderer

`CpuParticleDecalRenderer` — 生きている CPU パーティクル（Direct Draw では 1 点）ごとに、デカールの箱をシーンに投影して貼ります。焦げ跡、地面の魔法陣、着弾の跡などに使います。Render Graph が箱を置きます。位置 が中心、Y 軸 が投影する面の法線（既定では地面へ下向きに投影）、X 軸 / Z 軸 が貼る面の向き、サイズ（メートル）が幅（X）・投影の深さ（Y）・長さ（Z）、色 が色（アルファで薄くなる）です。Material には、各エンジンのデカール用のマテリアルを エンジンマテリアル でつなぎます（Unreal：Deferred Decal ドメイン、Unity：URP のデカールのシェーダー、Godot：Decal がアルベド・法線・エミッションのテクスチャを使う StandardMaterial3D）。つながないと、デカールはただの四角になります。Procedural Material ではデカールを描けません。最大の角度 で貼る面の傾きを制限します（180 ならすべての面）。エンジン自身のデカールで描くので、ライティングや制限はエンジンに従います（エンジンの違いを参照）。

- **入力:** Material `material`: `Material`
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** デカール（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - 最大の角度 `maxAngle` (`float`): `180`

<span id="node-cpuparticlelightrenderer"></span>
#### CPU Light Renderer

`CpuParticleLightRenderer` — 生きている CPU パーティクル（Direct Draw では 1 点）が、まわりのシーンを照らします。Render Graph で光ごとに、位置、色（アルファを掛けます）、明るさ（1 で、1 m 先の白いつや消しの面が白くなります）、半径（メートル。光はここで終わります）を決めます。ライトの種類：「偽ライト」は画面の上に重ねて描く光で、たくさん出しても軽く済みます。「エンジンのライト」はエンジンの本物の光で、強いものから「エンジンのライトが同時に光る数」までが光ります。偽ライトを描けないレンダラーでは、エンジンのライトになります。どちらも影は出ず、光は壁を通り抜けます。薄い壁の近くでは半径を小さくしてください。

- **入力:** なし
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** ライト（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - ライトの種類 `lightType` (`string`): `"fake"`
  - エンジンのライトが同時に光る数 `maxLights` (`int`): `8`

<span id="node-cpuparticlemetaballrenderer"></span>
#### CPU Metaball Renderer

`CpuParticleMetaballRenderer` — 生存している CPU パーティクル（Direct Draw では 1 点）を Marching Cubes で滑らかな 3D メタボールメッシュとして描画します。Material ピンに エンジンマテリアル または Procedural Material を接続できます（未接続なら、カメラを向いた所ほど明るい面）。パーティクルの色は頂点カラーとして表面で滑らかにブレンドされます。「影を落とす」をオンにすると、不透明（Opaque）かマスク（Masked）のマテリアルが影を落とします（最初はオフ）。形状で、すべてのパーティクルを箱・カプセル・リングにできます。Render Graph の出力形状（0 球、1 箱、2 カプセル、3 リング）につなぐとパーティクルごとに選べて、違う形どうしが溶け合います。サイズは形を囲む箱の全体の大きさ（メートル。カプセルは Y 方向に立ち、輪は水平で Y が太さ）、3 つの軸が向き、溶け合う幅は表面からどこまで離れた相手と溶け合うか（1 ボクセルサイズ以上）です。球は半径だけを使います。

- **入力:** Material `material`: `Material`
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** CPU のメタボール（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - 形状 `shape` (`string`): `"sphere"`
  - Iso Level `isoLevel` (`float`): `0.5`
  - Voxel Size `voxelSize` (`float`): `0.1`
  - Max Grid Resolution `maxGridResolution` (`int`): `48`
  - 影を落とす `castShadows` (`bool`): `false`

<span id="node-cpuparticlemodeldraw"></span>
#### CPU Model Renderer

`CpuParticleModelDraw` — 生きている CPU パーティクルごとに（Direct Draw では 1 つ）モデルを描きます。Model ピンには エンジンモデル か Procedural Model をつなぎます。Material ピンにマテリアル（エンジンマテリアル か Procedural Material）をつなぐと、モデル自身のマテリアルを置き換えます。位置・軸・スケール・色は Render Graph で決めます。色はインスタンスごとのカスタムデータとしてマテリアルに渡ります（Unreal は PerInstanceCustomData 0〜3、Godot は INSTANCE_CUSTOM、Unity は _LiberaCustomData）。Unity でモデルを 1 つのメッシュに展開して描くときは、色は使われていない一番大きい TexCoord に入ります。Unreal ではマテリアルに Used with Instanced Static Meshes が必要で、ないとレンダラーを描かず、そのマテリアルを警告で示します。パーティクルの並べ替えで、モデルを奥から順や古い順・新しい順に描けます。「影を落とす」をオンにすると、不透明（Opaque）かマスク（Masked）のマテリアルが影を落とします（最初はオフ）。

- **入力:** Model `model`: `Model`, Material `material`: `Material`
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** CPU のモデル（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - パーティクルの並べ替え `sortMode` (`string`): `"None"`
  - 並べ替えの方法 `sortMethod` (`string`): `"Exact"`
  - 軸ごとのセル数 `sortCells` (`int`): `4`
  - バケット数 `sortBuckets` (`int`): `128`
  - 影を落とす `castShadows` (`bool`): `false`

<span id="node-cpuparticleradialblurrenderer"></span>
#### CPU Radial Blur Renderer

`CpuParticleRadialBlurRenderer` — 生きている CPU パーティクル（Direct Draw では 1 点）を中心に、画面を放射状にぼかします。Render Graph で点ごとに決めます。届く距離（メートル）はぼかしが終わる所、強さはぼかしの量、長さは放射に沿ったぼかしの長さ（中心までの距離に対する割合）、弱まり方は弱まる速さ、回転は渦にする角度です。大きい爆発と小さい爆発を、いくつでも並べられます。カメラの後ろの点は何もぼかしません。「手前をぼかさない」がオンなら、中心より手前の物はくっきり残ります。ポストプロセスのほかの値と同じく、シーンに LiberaFx の Post Process Controller が必要です。数百点を超えるときは、数を減らして届く距離を長くしてください。

- **入力:** なし
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** ポストプロセス（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - 手前をぼかさない `depthTest` (`bool`): `true`

<span id="node-cpuparticleribbonrenderer"></span>
#### CPU Ribbon Renderer

`CpuParticleRibbonRenderer` — 名前付きの Topology（◆ 名前）の点、または Direct Draw の 点 ピンにつないだリボン点リスト・点履歴を通る帯を描きます。幅・色・向き・シングル/クロス・ループ（最後の点を最初の点につないで輪にする）・UV を調整でき、各点の位置は Render Graph で決まります。見た目はコンテナにあるこのレンダラーの Material ピンにつないだマテリアルだけで決まります。エンジンマテリアル（マテリアル 1 つ）か Procedural Material をつなぎ、なければ点の色で塗った組み込みの白い帯を描きます。GPU Ribbon Renderer は、Procedural Material ならそのテクスチャを帯に貼り、エンジンマテリアル なら帯を面にしてそのマテリアルで描きます。

- **入力:** 点 `points`: `RibbonPoints`, Material `material`: `Material`, 幅の倍率 `width`: `Float`, 乗算色 `tint`: `FloatX4`, 描画行列 `drawMatrix`: `Matrix`
- **出力:** 定義上の既定ピン: `RenderInstance`
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** CPU のリボン（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - Topology `topology` (`string`): `""`
  - 幅の倍率 `width` (`float`): `1`
  - 乗算色 `tint` (`vector4`): `[1, 1, 1, 1]`
  - カメラ向き `cameraFacing` (`bool`): `true`
  - クロスリボン（2面） `crossRibbon` (`bool`): `false`
  - ループ `loop` (`bool`): `false`
  - 露出の打ち消し（0〜1、マテリアルなしのとき） `exposureCompensation` (`float`): `0`
  - 固定上方向 `up` (`vector3`): `[0, 1, 0]`
  - UV モード `uvMode` (`RibbonUvMode`): 引き伸ばし (0) — 選択肢: 引き伸ばし / タイル / 3 スライス (長さ) / 3 スライス (比率) / タイル (ワールド)
  - 繰り返し長 `repeatLength` (`float`): `1`
  - 先端の長さ `headLength` (`float`): `1`
  - 末端の長さ `tailLength` (`float`): `1`
  - 先端の比率（0〜1） `headRatio` (`float`): `0.25`
  - 末端の比率（0〜1） `tailRatio` (`float`): `0.25`
  - 先端の U 終端（3 スライス） `headU` (`float`): `0.25`
  - 末端の U 幅（3 スライス） `tailU` (`float`): `0.25`

<span id="node-cpuparticlespritedraw"></span>
#### CPU Sprite Renderer

`CpuParticleSpriteDraw` — 生存しているすべての CPU パーティクルに四角形をマテリアル（エンジンマテリアル または Procedural Material）で描きます。マテリアルがなければパーティクルの色の無地の四角（アルファ合成。光らせるには、合成方式を「加算」にした Procedural Material をつなぎます）を使います。Sprite エディターのアニメーションはマテリアル側（LiberaFlipbookSample）で再生され、フレームブレンドでスローモーション時のコマ間をなめらかにつなぎます。パーティクルの並べ替えで、通常合成の煙を奥から順（奥行きか距離）や古い順・新しい順に描けます。

- **入力:** Material `material`: `Material`
- **出力:** なし
- **使える場所:** パーティクル直下
- **エンジンに必要な機能:** CPU のスプライト（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - パーティクルの並べ替え `sortMode` (`string`): `"None"`
  - 並べ替えの方法 `sortMethod` (`string`): `"Exact"`
  - 軸ごとのセル数 `sortCells` (`int`): `4`
  - バケット数 `sortBuckets` (`int`): `128`
  - フレームブレンド `frameBlend` (`bool`): `false`
  - Draw scale `drawScale` (`float`): `1`

<span id="node-directdraw"></span>
#### Direct Draw

`DirectDraw` — 描画行列 の位置に、レンダラーカードで 1 つ描きます。レンダラーごとに Render Graph があります。開くとレンダラーが並びます。

- **入力:** Draw Matrix `drawMatrix`: `Matrix`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - World Field に書き込む `fieldWrite` (`bool`): `false`

<span id="node-enginematerial"></span>
#### エンジンマテリアル

`EngineMaterial` — エンジン側のマテリアルアセットと動的パラメーターを、Renderer の Material ピンへ接続します。

- **入力:** なし
- **出力:** Material `value`: `Material`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Material schema `materialSchema` (`string`): `"{\"version\":1,\"materials\":[],\"parameters\":[]}"`

<span id="node-enginemodel"></span>
#### エンジンモデル

`EngineModel` — エンジン側のモデルアセットとマテリアルスロット・動的パラメーターを、Renderer の Model ピンへ接続します。Model ピンには Procedural Model もつなげます。

- **入力:** なし
- **出力:** Model `value`: `Model`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Model `assetPath` (`string`): `""`
  - Material schema `materialSchema` (`string`): `"{\"version\":1,\"materials\":[],\"parameters\":[]}"`

<span id="node-enginetexture"></span>
#### エンジンテクスチャ

`EngineTexture` — エンジン側のテクスチャアセット (対象エンジンごとに 1 つ) です。エンジンマテリアル や Renderer のマテリアルのテクスチャパラメーターのピン、または Procedural Material のテクスチャのピンへ接続します。 Procedural Material では、「端」で絵の外側を選びます (「止める」は端の色のまま)。「読み方」をノーマルマップにすると、絵を向きとして読みます。

- **入力:** なし
- **出力:** Texture `value`: `Texture`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - Texture `assetPath` (`string`): `""`
  - 端 `edge` (`string`): `"repeat"`
  - 読み方 `readAs` (`string`): `"color"`

<span id="node-vertexanimation"></span>
#### 頂点アニメーション

`VertexAnimation` — アニメーション付きの .glb から作る、自分で動くモデルです。なびく旗や、こわれる箱などに使います。エディタがファイルを 1 回読み、全フレームをプロジェクトに保存するので、ゲームにも別の PC にもファイルは要りません。ゲーム中はシミュレーションをせず、コピーごとに違う時刻を再生できます。動く・回る・縮む部品、形の変化（モーフターゲット）、ボーン、マテリアルの単色を読みます。テクスチャは読みません。モデルレンダラーの Model 入力につなぎます。ファイルの速さで自動的に動きます。ループはくり返し、それ以外は最後で止まります。粒子は自分の経過時間、Direct Draw はエフェクトの時間を使います。自分で動かすには、レンダラーの 描画出力 の「アニメーション」に 0〜1 をつなぎます。例: 頂点アニメーション「flag.glb」→ モデルレンダラー。どの旗もなびきます。

- **入力:** なし
- **出力:** Model `value`: `Model`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、プレビューの動きのグラフ
- **エンジンに必要な機能:** 頂点アニメーション（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - ファイル `file` (`string`): `""`
  - ループ `loop` (`string`): `"auto"`
  - 開始 `start` (`string`): `"together"`
  - 1 秒のフレーム数 `frameRate` (`float`): `30.0`
  - 位置（.exr） `textureFile` (`string`): `""`
  - 法線または回転（.exr） `textureSecond` (`string`): `""`
  - テクスチャの動き方 `textureMovement` (`string`): `"vertices"`
  - テクスチャのフレーム数（0 = 全部） `textureFrames` (`int`): `0`
  - 最小の値（縮めたテクスチャ） `textureLow` (`float`): `0.0`
  - 最大の値（縮めたテクスチャ） `textureHigh` (`float`): `0.0`
  - テクスチャの並び `textureLayout` (`string`): `"auto"`

### リボン {#family-group-ribbon}

<span id="node-ribbonpointhistory"></span>
#### リボン点履歴

`RibbonPointHistory` — 位置・幅・色を時間ごとに記録し、点数・保持時間・最大の長さで制限した軌跡（先に達した制限が効き、末尾はなめらかに切れる）を Direct Ribbon Renderer や名前付きの Topology に渡します。

- **入力:** 位置 `position`: `FloatX3`, 幅 `width`: `Float`, 色 `color`: `FloatX4`
- **出力:** 定義上の既定ピン: `RibbonPoints`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - ソース名 `sourceName` (`string`): `""`
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 幅 `width` (`float`): `1`
  - 色 `color` (`vector4`): `[1, 1, 1, 1]`
  - 最大点数 `capacity` (`int`): `64`
  - 最大保持時間（秒） `maxAge` (`float`): `1`
  - 最大の長さ（0 で無効） `maxLength` (`float`): `0`
  - 点の間隔 `minDistance` (`float`): `0`

<span id="node-ribbonpointlist"></span>
#### リボン点リスト

`RibbonPointList` — 位置の順序付きリストを Direct Ribbon Renderer（Direct Draw の Points ピンにつなぐ）や名前付きの Topology に渡します。ノード上またはインスペクターで Position ピン（2〜64）を増減して動的に接続できます。

- **入力:** Position 0–63 `position0..63`: `FloatX3`（動的 2〜64、既定 2）
- **出力:** 定義上の既定ピン: `RibbonPoints`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - ソース名 `sourceName` (`string`): `""`

### Emitter {#family-group-emitters}

<span id="node-emitfromshape"></span>
#### 形状から放出

`EmitFromShape` — 新しいパーティクルごとに、Attribute Graph の形状の上の場所を出します。点・表面・縁・内側から選びます。「エミッターに従う」がオンなら、場所はエフェクトと一緒に動き、回ります。オフセットは形状自身の空間で足されます。内側の場所の法線は、表面の法線ではなく、真ん中からの向きです。

- **入力:** オフセット `offset`: `FloatX3`
- **出力:** 位置 `position`: `FloatX3`, 法線 `normal`: `FloatX3`, Location `location`: `Location`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 形状 `pointSet` (`string`): `""`
  - 選び方 `pick` (`string`): `"surface"`
  - オフセット `offset` (`vector3`): `[0, 0, 0]`
  - エミッターに従う `followEmitter` (`bool`): `true`

<span id="node-emitterrate"></span>
#### 連続放出 Emitter

`EmitterRate` — 毎秒の生成率から累積生成数を作ります。端数は Emitter インスタンスごとに繰り越し、同じ時刻の再評価では重複生成しません。続く時間を入れると、エフェクトか Spawnable Group の開始からその秒数で生成を終えます。0 なら終わりません。Emission 内の Spawn requests に出力を加算します。更新用 Signal は不要です。

- **入力:** 毎秒の生成数 `rate`: `Float`
- **出力:** 累積生成数 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、Custom Topology、Point Attributes
- **設定と既定値:**
  - 毎秒の生成数 `rate` (`float`): `30`
  - 続く時間（秒） `duration` (`float`): `0`

<span id="node-eventofparticle"></span>
#### 粒のイベント

`EventOfParticle` — Spawn で使います。同じパーティクルのイベントごとの Burst で生まれた粒が、どのイベントのものかを出します。Location は Read Point Attributes につなぎます。イベントの番号は 1 フレームのイベントを 0 から数え、Burst の中の番号は 1 つのイベントの粒を 0 から数えます。Burst の中の割合は 0 から 1 です。同じパーティクルに放出レートやほかの Burst もあると、その粒はイベントの後に並び、最後のイベントの Location になります。別の Particle カードに分けてください。

- **入力:** なし
- **出力:** Location `location`: `Location`, イベントの番号 `event`: `Float`, Burst の中の番号 `place`: `Float`, Burst の中の割合 `part`: `Float`
- **使える場所:** CPU の Spawn ステージ、GPU の Spawn ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointset"></span>
#### Point Set

`PointSet` — Attribute Graph の Point Set を 1 つ指定し、値として渡します。Point Set Sample、Point Set Info、Sample Curve、Follow Curve の Point Set 入力につなぎます。つながないときは、そのカードで選んだものを読みます。いくつかを選ぶ（Select）につなぐと、再生中に形を選べます。番号か Bool で選び、候補の形はすべてパッケージに入ります。

- **入力:** なし
- **出力:** Point Set `value`: `PointSet`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **検索でも見つかる語:** `shape`, `choose shape`, `switch shape`, `形`, `形を選ぶ`, `形状`
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointsetcount"></span>
#### Point Set Count

`PointSetCount` — Point Set の点（または三角形）の数です。Emission グラフで使います。Burst の値につなぐと、点 1 つにつき粒が 1 つ生まれます。重みをつけた集合（Point Set Weight）は、選んだ部分だけを数えます。エンジンのメッシュは、エンジンがメッシュを送ってから数えるので、それまでは 0 です。

- **入力:** なし
- **出力:** 数 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`
  - 数える要素 `domain` (`string`): `"vertex"`

<span id="node-pointsetcurvefollow"></span>
#### Follow Curve

`PointSetCurveFollow` — パーティクルを毎ステップ曲線の Point Set に沿って動かし、位置を設定します。u = 開始 U（開始 Location をつなぐと、その全体の u を足します）+ 速さ × 経過時間 です。パーティクルは曲線の法線と従法線の面の中で、半径の円を位相から角速度で回ります。終点では: ループは u を回り込ませ、止まるは終点で止め、消すは u が 0〜1 を出たらパーティクルを終わらせます。Matrix は曲線を置く場所です（つながないと Emitter 入力 の行列）。「曲線の番号」は、曲線がいくつもある Point Set（「曲線」にした文字など）の 1 本を選びます。Update ステージのシグナルの流れに入れます。Ribbon renderer とつなぐと、らせんを描きます。

- **入力:** Signal `signal`: `Signal`, 開始 Location `location`: `Location`, 開始 U `start`: `Float`, 速さ（u/秒） `speed`: `Float`, 半径 `radius`: `Float`, 角速度（度/秒） `angularSpeed`: `Float`, 位相（度） `phase`: `Float`, 経過時間 `age`: `Float`, Matrix `matrix`: `Matrix`, Point Set `pointSet`: `PointSet`, 曲線の番号 `curve`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`
  - 終点では `end` (`string`): `"loop"`
  - 開始 U `start` (`float`): `0`
  - 速さ（u/秒） `speed` (`float`): `0.25`
  - 半径 `radius` (`float`): `0`
  - 角速度（度/秒） `angularSpeed` (`float`): `360`
  - 位相（度） `phase` (`float`): `0`
  - 曲線の番号 `curve` (`float`): `0`

<span id="node-pointsetcurvesample"></span>
#### Sample Curve

`PointSetCurveSample` — 曲線の Point Set を全体の u（長さで 0 が始点、1 が終点。閉じた曲線では回り込みます）で読みます。位置・接線・法線・従法線と、曲線の Matrix を出します。Matrix の X・Y・Z 軸は法線・従法線・接線に通る点のスケールを掛けたもので、原点は位置です。Location・スケール・長さ（始点から）・ロールは詳細の中です。「曲線の番号」（詳細）は、曲線がいくつもある Point Set（「曲線」にした文字など）の 1 本を選びます。最後の番号の次は最初に戻るので、パーティクル ID をつなぐと粒がすべての曲線に分かれます。位置は曲線自身の空間なので、Emitter 入力 の行列（座標を変換）で動かします。

- **入力:** U `u`: `Float`, Point Set `pointSet`: `PointSet`, 曲線の番号 `curve`: `Float`
- **出力:** 位置 `position`: `FloatX3`, 接線 `tangent`: `FloatX3`, 法線 `normal`: `FloatX3`, 従法線 `binormal`: `FloatX3`, 曲線の Matrix `matrix`: `Matrix`, Location `location`: `Location`, スケール `scale`: `FloatX3`, 長さ `length`: `Float`, ロール `roll`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`
  - U `u` (`float`): `0`
  - 曲線の番号 `curve` (`float`): `0`

<span id="node-pointsetinfo"></span>
#### Point Set Info

`PointSetInfo` — Point Set の点（頂点）の数と、三角形の数です。

- **入力:** Point Set `pointSet`: `PointSet`
- **出力:** 点の数 `pointCount`: `Float`, 三角形の数 `primitiveCount`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-pointsetread"></span>
#### Read Point Attributes

`PointSetRead` — Location にある Point Set の属性（位置・法線・UV0・色。接線・UV1・従法線・スケールは詳細の中）を読みます。三角形の上では角の値を混ぜるので、モデルが動いてもパーティクルは表面に乗ったままです。曲線では法線・従法線・接線がフレームで、UV0 は（全体の u, 区間の u）、UV1 は（始点からの長さ, ロール）、スケールは通る点のスケールです。位置はモデル自身の空間なので、Emitter 入力 の行列で動かします。

- **入力:** Location `location`: `Location`
- **出力:** 位置 `Position`: `FloatX3`, 法線 `Normal`: `FloatX3`, UV0 `UV0`: `FloatX2`, 色 `Color`: `Color`, 接線 `Tangent`: `FloatX4`, UV1 `UV1`: `FloatX2`, 従法線 `Binormal`: `FloatX3`, スケール `Scale`: `FloatX3`, ボーン番号 `BoneIndices`: `FloatX4`, ボーンの重み `BoneWeights`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ

<span id="node-pointsetreadattribute"></span>
#### Read Point Attribute

`PointSetReadAttribute` — Location にある Point Set の、自分で作った属性を名前で読みます。Point Attributes カードで属性を宣言し（描画出力 の「Point attributes」に、例えば Size:Float）、ここに同じ名前を入れて型を選びます。三角形の上では角の値を混ぜます。その属性を宣言していない Point Set では 0 になります。 共有名の属性では、Velocity・Rotation・Radius がゲームの軸と単位から変換され、ほかの名前は送られたまま届きます。Normal は Read Point Attributes で読みます。 Location をつながないと、頂点そのものの属性を読みます。Procedural Model のピンに入れる値に使え、言葉の文字を 1 つずつ、それぞれの中心で回せます。

- **入力:** Location `location`: `Location`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 属性 `attribute` (`string`): `""`
  - 型 `type` (`string`): `"Float"`

<span id="node-pointsetsample"></span>
#### Point Set Sample

`PointSetSample` — パーティクルごとに Point Set の中の場所を 1 つ選び、Location として出力します。表面は三角形を面積に比例して選び、その上の点を一様に選びます（曲線では区間を長さに比例して選びます）。頂点は頂点を選びます。番号を 0 以上にすると、乱数ではなくその三角形か頂点を選びます。乱数の系列が同じなら、Spawn と Update で同じ場所になります。曲線の Point Set では、曲線（u の位置）は番号で渡した全体の u（長さで 0 が始点、1 が終点）に置きます。曲線スイープはエフェクト時間でスイープの秒数をかけて曲線を進みます。曲線に等間隔はバースト向けで、1 ステップで発生したパーティクルを曲線に均等に並べます。レートで出すと、1 ステップに生まれるのは数個だけで、いつも同じ場所になります。レートには表面か曲線スイープを使います。曲線がいくつもある Point Set（「曲線」にした文字）では、「曲線の番号」で 1 本を選びます。最後の番号の次は、最初の曲線に戻ります。Location は Read Point Attributes につなぐか、パーティクルステージ出力 ▸ Location に保存して、あとで読み直せます。 番号の扱い（番号を指定したとき）: 「先頭に戻る」は、最後の要素の次に最初へ戻ります。「最後で止める」は、最後の要素のままです。別の集合に合わせるは、「合わせる集合」の要素の並びに合わせて、この集合の上に番号を引き伸ばします（番号 × この集合の数 ÷ 合わせる集合の数）。500 点の形の粒 i が、2000 点の形の対応する点を見つけられます。モーフに使います: 集合 A で Index = パーティクル ID として生まれ、同じ Index と「合わせる集合 = A」で集合 B から Target を書きます。

- **入力:** 番号 `index`: `Float`, Point Set `pointSet`: `PointSet`, 曲線の番号 `curve`: `Float`
- **出力:** Location `location`: `Location`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`
  - 選び方 `domain` (`string`): `"surface"`
  - 番号 `index` (`float`): `-1`
  - 番号の扱い `indexMode` (`string`): `"wrap"`
  - 合わせる集合 `fitTo` (`string`): `""`
  - 乱数の系列 `stream` (`int`): `0`
  - スイープの秒数 `duration` (`float`): `1`
  - 曲線の番号 `curve` (`float`): `0`

### CPU Particle {#family-group-cpu-particles}

<span id="node-cpuparticle"></span>
#### Particle

`CpuParticle` — 有界プールで CPU パーティクルを実行します。Spawn・Update の子グラフを開いて編集し、通常の CPU 値と Signal をパーティクルごとのスコープで実行します。対応する更新版 SDK が必要です。「寿命が来たら」を「エフェクトの終わりまで残る」にすると、粒は消えません。年齢はここで止まります。終わらない動きには Time を使います。

- **入力:** Emitter Matrix `emitterMatrix`: `Matrix`, Draw Matrix `drawMatrix`: `Matrix`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group
- **設定と既定値:**
  - 動かす場所 `runsOn` (`ParticleRunsOn`): CPU (0) — 選択肢: CPU / GPU
  - ソース名 `sourceName` (`string`): `""`
  - World Field に書き込む `fieldWrite` (`bool`): `false`
  - Field 読み戻しのセル（タグ付きの流体） `fieldCell` (`float`): `0.5`
  - パーティクル上限 `capacity` (`int`): `1024`
  - シード `seed` (`float`): `1`
  - 乱数の元 `seedFrom` (`SystemSeedSource`): エフェクト (0) — 選択肢: エフェクト / いつも同じ（自分のシード） / 完全にランダム
  - 発生をばらけさせる `spreadBirths` (`bool`): `true`
  - 寿命が来たら `whenLifeEnds` (`ParticleLifeEnd`): 消える (0) — 選択肢: 消える / エフェクトの終わりまで残る
  - 年齢が止まる所（× 寿命） `ageStopsAt` (`float`): `1`
  - Signal キューのサイズ `queueCapacity` (`int`): `4096`

<span id="node-cpuparticleage"></span>
#### パーティクルの経過時間

`CpuParticleAge` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Age `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlearrive"></span>
#### Arrive

`CpuParticleArrive` — パーティクルを Start から Target へ動かし、Arrival Time ちょうどに着かせます。動き方は イージング で決めます。時間 は粒の Age（秒）か、時間 を 正規化経過時間 にしたときは正規化経過時間（Age / Life）です。時間 をつなげば自分で進め方を決められます。Start をつながなければ粒の Home、Target をつながなければ粒の Target を使います。位置 を パーティクルステージ出力 に書き込んで使います。書き込んでいる間は、力による動きより Arrive が優先されます。Progress（0〜1、イージング後）は、ほかの値の補間に使えます。色 は Progress で Start Color から Target Color へ色を移します（Progress を 0〜1 に収めるので、行き過ぎるイージングでも色は範囲を出ません）。つながなければ、粒の Source Color（生まれたときの色。自動で記録）と Target Color を使います。

- **入力:** Start `start`: `FloatX3`, Target `target`: `FloatX3`, Arrival Time `arrivalTime`: `Float`, 時間 `time`: `Float`, Start Color `startColor`: `Color`, Target Color `targetColor`: `Color`
- **出力:** 位置 `position`: `FloatX3`, Progress `progress`: `Float`, 色 `color`: `Color`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Arrival Time `arrivalTime` (`float`): `1`
  - イージング `ease` (`EasingType`): Linear (0) — 選択肢: Linear / InSine / OutSine / InOutSine / InQuad / OutQuad / InOutQuad / InCubic / OutCubic / InOutCubic / InQuart / OutQuart / InOutQuart / InQuint / OutQuint / InOutQuint / InExpo / OutExpo / InOutExpo / InCirc / OutCirc / InOutCirc / InBack / OutBack / InOutBack / InElastic / OutElastic / InOutElastic / InBounce / OutBounce / InOutBounce / Speeds
  - 時間 `timeMode` (`ArriveTimeMode`): Age（秒） (0) — 選択肢: Age（秒） / 正規化経過時間

<span id="node-cpuparticleattributesinput"></span>
#### パーティクルステージ入力

`CpuParticleAttributesInput` — CPU Spawn・Update ステージ開始時の現在のパーティクル属性を読み取ります。

- **入力:** なし
- **出力:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, Step Delta `stepDelta`: `Float`, ID `id`: `Float`, Seed `seed`: `Float`, 回転 `rotation`: `Float`, 向き `orientation`: `FloatX4`, Location `location`: `Location`, Target `target`: `FloatX3`, Target Color `targetColor`: `Color`, Home `home`: `FloatX3`, Source Color `sourceColor`: `Color`, InvMass `invMass`: `Float`, 自然長の倍率 `restScale`: `Float`, 張り `tension`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **検索でも見つかる語:** `Particle Position`, `Particle Velocity`, `Particle Color`, `Particle Size`, `Particle Life`, `Particle Age`, `Particle ID`, `Particle Seed`, `Particle Step Delta`, `パーティクルの色`, `パーティクルのサイズ`, `パーティクルの寿命`, `パーティクルの経過時間`, `パーティクル ID`, `パーティクルのシード`, `パーティクルのステップ時間差`

<span id="node-cpuparticleattributesoutput"></span>
#### パーティクルステージ出力

`CpuParticleAttributesOutput` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`, 回転 `rotation`: `Float`, 向き `orientation`: `FloatX4`, Location `location`: `Location`, Target `target`: `FloatX3`, Target Color `targetColor`: `Color`, Home `home`: `FloatX3`, Source Color `sourceColor`: `Color`, InvMass `invMass`: `Float`, 自然長の倍率 `restScale`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **検索でも見つかる語:** `Set Particle Position`, `Set Particle Velocity`, `Set Particle Color`, `Set Particle Size`, `Set Particle Life`, `Set Particle Age`, `パーティクルの位置を設定`, `パーティクルの速度を設定`, `パーティクルの色を設定`, `パーティクルのサイズを設定`, `パーティクルの寿命を設定`, `パーティクルの経過時間を設定`

<span id="node-cpuparticlecolor"></span>
#### パーティクルの色

`CpuParticleColor` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Color `value`: `Color`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticleconstraintshape"></span>
#### Constraint Shape

`CpuParticleConstraintShape` — このシステムの Constraint Solver のパーティクルを押さえる形を 1 つ置きます。平面、球、箱から選びます。パーティクルの Constraint の中で、Constraint Solver の上に置き、上から下へつなぎます。形ごとにカードを 1 枚置き、最大 8 枚です。形はソルバーの毎回の反復の中で、つながりのあとに上のカードから順に働くので、つながりに引かれて粒が突き抜けることはありません。2 つの形が食い違うときは最後の形が勝ちます。平面: 粒は法線の向く側に残ります。オフセットは法線に沿った距離（m）です。球と箱: 粒は外に残り、「内側」をオンにすると中に残ります。箱は軸に沿っています。値はパーティクルの空間で、単位は m です。「行列」（任意）は形の置き場所です。位置と回転で動いて回り、拡大縮小で大きさが変わります（球はいちばん大きい値を使います）。行列で動く形は自分の速さで押し、「衝突の摩擦」があれば上に乗ったものを一緒に運びます。この中に置いた「親の行列」「位置・回転・スケール」「行列を作成」「行列の積」からつなぎます。「親の行列」をつなぐと、形はエフェクトの持ち主に付いていきます。CPU パーティクルだけの機能で、GPU パーティクルで「行列」につなぐとエラーになります。固定した粒と、つながりのない粒は押さえません。Constraint Solver の「衝突の半径」と「衝突の摩擦」は、すべての形に効きます。つながっていないパーティクルを跳ね返すには Collide ノードを使います。例: ロープの下に球を置くと、ロープが球に掛かります。

- **入力:** 形 `shapes`: `Constraint`, 行列 `matrix`: `Matrix3x4`
- **出力:** 定義上の既定ピン: `Constraint`
- **使える場所:** パーティクルの Constraint
- **設定と既定値:**
  - 形状 `shape` (`string`): `"plane"`
  - 法線 `normal` (`vector3`): `[0, 1, 0]`
  - オフセット（m） `offset` (`float`): `0`
  - 中心 `center` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.5`
  - 半分の大きさ（m） `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - 内側 `inside` (`bool`): `false`

<span id="node-cpuparticleconstraintsolver"></span>
#### Constraint Solver

`CpuParticleConstraintSolver` — パーティクル同士をつないで、ロープ、鎖、ゴムひも、布にします。パーティクルの Connect（更新のあとのステージ）にある Constraint の、いちばん下に置きます。すべての粒の Update が終わったあと、つながった粒どうしを、Topology がつないだときの距離へ引き戻します。つながりは自分では作りません。「伸びのつながり」でこの Constraint より上にある Topology の ◆（たとえば Source → Chain → Topology の出力）を選ぶと、その Topology がつないだ粒の組がすべてつながりになります。「曲げのつながり」（任意）で 2 つ目の Topology を選ぶと、そのつながりは柔らかく（「曲げの柔らかさ」）なり、形が折れ曲がりにくくなります（例: カスタム Topology で Link To = Index + 2）。「テザーのつながり」（任意）で選んだ Topology の粒の組は、離れすぎないことだけを守ります。つながれたときの距離に「テザーの長さ」を掛けた距離より遠くへは行かず、近づくのは自由です。すべての粒を、吊るしている固定した粒とつなぐと（1 本のロープなら カスタム Topology で Link To = 0）、反復回数が少なくても長いロープや布が伸びません。固定した粒は何本でもテザーを持てます。テザーは切れず、Tension にも入りません。Topology は同じステップの中で粒をつなぐので、生まれた粒は、生まれたときからつながっています。InvMass（パーティクルステージ出力 の詳細ピン。GPU Particle では同じ名前の属性）は粒の動きやすさで、0（または負の値や有限でない値）にすると固定され、自分の Update にだけ従います。自然長の倍率（同じカードの詳細ピン、既定 1）は粒のつながりの静止長の倍率で、両端の平均が使われます。1 より小さいと縮み、負の値は 0 と同じです。補正と減衰を受けるのは生きたつながりを持つ粒だけで、ほかの粒は Update の動きのままです。硬さは「伸びやすさ」で決まり、0 で伸びず、大きいほど伸びます。「反復回数」と「サブステップ」は、つながりがその硬さに届くまで補正する量で、増やすほど重くなります。「減衰」は毎ステップ動きを弱めます。「破断の伸び率」を 1 より大きくすると、その比率より伸びたつながりが切れ、両方の粒が生きている間は切れたままです。上に Constraint Shape カード（平面、球、箱、最大 8 枚）を並べると、同じ反復の中でつながった粒を押さえるので、つながりに引かれて突き抜けません。「衝突の半径」はどの形からもその距離だけ離し、「衝突の摩擦」（0〜1）は形の上の滑りを弱めます。張り（パーティクルステージ入力 の詳細ピン）で、粒のいちばん伸びたつながりが静止長からどれだけ離れているか（0.1 = 10%）を読めます。1 つのパーティクルに Constraint をいくつでも置けます。上から順に動き、下のものが勝ちます。床を持たない下の Constraint が、上の Constraint の床を突き抜けさせることがあります。そのときは、両方に同じ Constraint Shape を置きます。InvMass と 自然長の倍率 は Spawn か Update で書きます。

- **入力:** 形 `shapes`: `Constraint`
- **出力:** 定義上の既定ピン: `ConstraintSolver`
- **使える場所:** パーティクルの Constraint
- **設定と既定値:**
  - 伸びのつながり `stretchTopology` (`string`): `""`
  - 曲げのつながり `bendTopology` (`string`): `""`
  - テザーのつながり `tetherTopology` (`string`): `""`
  - 反復回数 `iterations` (`int`): `8`
  - サブステップ `substeps` (`int`): `1`
  - 伸びやすさ `compliance` (`float`): `0`
  - 曲げの柔らかさ `bendCompliance` (`float`): `0.001`
  - 減衰 `damping` (`float`): `0.01`
  - テザーの長さ `tetherLength` (`float`): `1`
  - 切れる伸び率 `breakStretch` (`float`): `0`
  - 衝突の半径 `collideRadius` (`float`): `0`
  - 衝突の摩擦 `collideFriction` (`float`): `0`

<span id="node-cpuparticlecustomread"></span>
#### Particle Custom Attribute

`CpuParticleCustomRead` — CPU Spawn・Update ステージ開始時の現在のパーティクル属性を読み取ります。

- **入力:** Slot `slot`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Slot `slot` (`int`): `0`

<span id="node-cpuparticlecustomwrite"></span>
#### Set Particle Custom Attribute

`CpuParticleCustomWrite` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Slot `slot`: `Float`, Value `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Slot `slot` (`int`): `0`
  - Value `value` (`float`): `0`

<span id="node-cpuparticledeltaposition"></span>
#### Emitter Delta Position

`CpuParticleDeltaPosition` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Delta Position `value`: `FloatX3`
- **使える場所:** CPU ステージ

<span id="node-cpuparticleemitevent"></span>
#### イベントを発行

`CpuParticleEmitEvent` — Signal 到着時に、現在のパーティクルをその時点の状態でイベント点にし、Then へ進みます。イベントを発行 を読む イベントの点 が次のフレームでこの点を読みます。「イベント名」で、1 つのシステムのイベントを区別します。イベントの点 は、1 つの名前のイベントか、すべてのイベントを読みます。1 つのパーティクルが 1 ステップで複数回発行しても点は 1 つで、その点が発行したすべての名前を持ちます。例: 更新 で 数値比較 Position.y < 0 → イベントを発行 → Life を 0 に設定すると、雨粒が地面に当たった場所で跳ねを出せます。CPU Spawn・Update 専用です。

- **入力:** Emit `signal`: `Signal`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - イベント名 `eventName` (`string`): `""`

<span id="node-cpuparticleemitterinput"></span>
#### Emitter 入力

`CpuParticleEmitterInput` — CPU Spawn・Update 内で Emitter の属性を読み取ります。差分行列は前のシミュレーションステップからの変化で、Matrix 入力へ直接接続できます。

- **入力:** なし
- **出力:** Emitter 行列 `matrix`: `Matrix`, 差分行列 `deltaMatrix`: `Matrix`, エフェクト時間 `time`: `Float`, シード `seed`: `Float`, 放出率 `rate`: `Float`, 最大数 `capacity`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticleid"></span>
#### パーティクル ID

`CpuParticleId` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** ID (UInt32 sample index) `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticleinputbool"></span>
#### パーティクル入力（真偽値）

`CpuParticleInputBool` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleinputfloat"></span>
#### パーティクル Scalar 入力

`CpuParticleInputFloat` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleinputmaterial"></span>
#### パーティクル入力マテリアル

`CpuParticleInputMaterial` — レンダラーカードのマテリアル入力です。1 つのカードの Material ポートにつながり、コンテナ（CPU Particle、GPU Particle、Direct Draw）に「カード名: Material」というピンとして出ます。そのピンに エンジンマテリアル か Procedural Material をつなぎます。テクスチャはマテリアルを通してだけレンダラーに届きます。カードと一緒に追加・削除されます。

- **入力:** なし
- **出力:** Material `value`: `Material`
- **使える場所:** パーティクル直下

<span id="node-cpuparticleinputmodel"></span>
#### Particle Input Model

`CpuParticleInputModel` — モデルを描くレンダラーカードのモデル入力です。カードの Model ポートにつながり、コンテナ（CPU Particle、GPU Particle、Direct Draw）に「カード名: Model」というピンとして出ます。そのピンに エンジンモデル か Procedural Model をつなぎます。カードと一緒に追加・削除されます。

- **入力:** なし
- **出力:** Model `value`: `Model`
- **使える場所:** パーティクル直下

<span id="node-cpuparticleinputsignal"></span>
#### パーティクル Signal 入力

`CpuParticleInputSignal` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `Signal`
- **使える場所:** CPU ステージ

<span id="node-cpuparticleinputvector3"></span>
#### パーティクル Vector3 入力

`CpuParticleInputVector3` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleinputvector4"></span>
#### パーティクル Vector4 入力

`CpuParticleInputVector4` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** なし
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleintegratemotion"></span>
#### 移動積分

`CpuParticleIntegrateMotion` — 純粋データフローの移動積分ノードです。Velocity + Acceleration × Delta と Position + 新Velocity × Delta を計算し、パーティクルステージ出力 向けの Position / Velocity を出力します。

- **入力:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Acceleration `acceleration`: `FloatX3`, Delta `delta`: `Float`
- **出力:** Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Position `position` (`vector3`): `[0, 0, 0]`
  - Velocity `velocity` (`vector3`): `[0, 0, 0]`
  - Acceleration `acceleration` (`vector3`): `[0, 0, 0]`
  - Delta `delta` (`float`): `0`

<span id="node-cpuparticlelife"></span>
#### パーティクルの寿命

`CpuParticleLife` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Life `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlemove"></span>
#### パーティクルを移動

`CpuParticleMove` — Signal 到着時、速度 += 加速度 × stepDelta、位置 += 速度 × stepDelta の順に更新します。Update の CPU ステージイベントから接続します。

- **入力:** Update `signal`: `Signal`, Acceleration `acceleration`: `FloatX3`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Acceleration `acceleration` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleneighbors"></span>
#### 近傍のパーティクル

`CpuParticleNeighbors` — 同じ CPU Particle の他の生存パーティクルのうち、このパーティクルの現在位置から Radius 未満の距離にあるもの（自身を除く）をステップ開始時のスナップショットから検索します。Count、Found、Nearest ID（見つからなければ 0。ID 指定でパーティクルを読み取るノードと組み合わせ可能）、Nearest Distance（見つからなければ Radius）、Center（近傍の平均位置。見つからなければ自身の位置）を出力します。Search Limit（1〜65536）はパーティクルごとに調べるセルとパーティクル数の上限で、到達すると Complete が false になり、結果は調べたパーティクルだけを反映します。ステージに配置しない限りコストはかかりません。

- **入力:** Radius `radius`: `Float`
- **出力:** Count `count`: `Float`, Found `found`: `Bool`, Nearest ID `nearestId`: `Float`, Nearest Distance `nearestDistance`: `Float`, Center `center`: `FloatX3`, Complete `complete`: `Bool`
- **使える場所:** CPU ステージ
- **設定と既定値:**
  - Radius `radius` (`float`): `1`
  - Search Limit `searchLimit` (`int`): `256`

<span id="node-cpuparticleoutputbool"></span>
#### パーティクル出力（真偽値）

`CpuParticleOutputBool` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** 定義上の既定ピン: `Bool`
- **出力:** 定義上の既定ピン: `Bool`
- **使える場所:** CPU ステージ
- **設定と既定値:**
  - Default `value` (`bool`): `false`

<span id="node-cpuparticleoutputfloat"></span>
#### パーティクル Scalar 出力

`CpuParticleOutputFloat` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** CPU ステージ
- **設定と既定値:**
  - Default `value` (`float`): `0`

<span id="node-cpuparticleoutputsignal"></span>
#### パーティクル Signal 出力

`CpuParticleOutputSignal` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** 定義上の既定ピン: `Signal`
- **出力:** 定義上の既定ピン: `Signal`
- **使える場所:** CPU ステージ

<span id="node-cpuparticleoutputvector3"></span>
#### パーティクル Vector3 出力

`CpuParticleOutputVector3` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** 定義上の既定ピン: `FloatX3`
- **出力:** 定義上の既定ピン: `FloatX3`
- **使える場所:** CPU ステージ
- **設定と既定値:**
  - Default `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticleoutputvector4"></span>
#### パーティクル Vector4 出力

`CpuParticleOutputVector4` — コンテナに名前付き CPU Property・Signal 境界を追加します。入力値は同じステップで一貫して読み取り、出力 Signal は次のステップで CPU パーティクルの外側のグラフに届き、送ったパーティクル自身の出力 Property の値が付きます。入力 Signal は 更新 に置き、多くのパーティクルが外側の 1 つの Property に書く場合は、一番新しいパーティクルの値が残ります。

- **入力:** 定義上の既定ピン: `FloatX4`
- **出力:** 定義上の既定ピン: `FloatX4`
- **使える場所:** CPU ステージ
- **設定と既定値:**
  - Default `value` (`vector4`): `[0, 0, 0, 0]`

<span id="node-cpuparticleposition"></span>
#### パーティクルの位置

`CpuParticlePosition` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Position `value`: `FloatX3`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlereadattribute"></span>
#### パーティクルカスタム属性

`CpuParticleReadAttribute` — この CPU パーティクルのカスタム属性を名前で読みます。何かが書くまでは 0 です。同じ属性は、ほかのステージやレンダラーからも読めます。

- **入力:** なし
- **出力:** Value `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **検索でも見つかる語:** `read attribute`, `get attribute`, `custom data`, `カスタム属性`, `属性を読む`
- **設定と既定値:**
  - 属性 `attribute` (`string`): `""`

<span id="node-cpuparticlereadbyid"></span>
#### ID 指定でパーティクルを読み取る

`CpuParticleReadById` — 指定した ID の生存パーティクルの属性を（ステップ開始時のスナップショットから）読み取ります。ID - 1 の追従や先頭パーティクル（ID 1）の参照に使えます。

- **入力:** ID `id`: `Float`
- **出力:** Found `found`: `Bool`, Position `position`: `FloatX3`, Velocity `velocity`: `FloatX3`, Color `color`: `Color`, Size `size`: `FloatX2`, Life `life`: `Float`, Age `age`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - ID `id` (`float`): `1`

<span id="node-cpuparticleseed"></span>
#### パーティクルのシード

`CpuParticleSeed` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Seed `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlesetage"></span>
#### パーティクルの経過時間を設定

`CpuParticleSetAge` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Age `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Age `value` (`float`): `0`

<span id="node-cpuparticlesetattribute"></span>
#### パーティクルカスタム属性を設定

`CpuParticleSetAttribute` — 信号が来たときに、この CPU パーティクルのカスタム属性に書きます。ときどきだけ書くときに使います。毎ステップ書くときは「パーティクルステージ出力」を使います。

- **入力:** 書く `signal`: `Signal`, Value `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **検索でも見つかる語:** `set attribute`, `write attribute`, `custom data`, `カスタム属性`, `属性に書く`
- **設定と既定値:**
  - 属性 `attribute` (`string`): `""`
  - 値 `value` (`float`): `0`

<span id="node-cpuparticlesetcolor"></span>
#### パーティクルの色を設定

`CpuParticleSetColor` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Color `value`: `Color`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Color `value` (`color`): `[1, 1, 1, 1]`

<span id="node-cpuparticlesetlife"></span>
#### パーティクルの寿命を設定

`CpuParticleSetLife` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Life `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Life `value` (`float`): `2`

<span id="node-cpuparticlesetmaterial"></span>
#### マテリアル値を設定

`CpuParticleSetMaterial` — パーティクルごとの値を、この名前のマテリアルパラメーターに書き込みます。Type は値の型です。数値、Vector2、Vector3、Vector4 から、マテリアルの ParticleParam ノードと同じものを選びます。型を変えると Value ピンの線は外れます。

- **入力:** Set `signal`: `Signal`, Value `value`: `Float`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - パラメーター名 `parameterName` (`string`): `"Parameter"`
  - 型 `type` (`string`): `"Float"`
  - Value `value` (`float`): `0`

<span id="node-cpuparticlesetposition"></span>
#### パーティクルの位置を設定

`CpuParticleSetPosition` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Position `value`: `FloatX3`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Position `value` (`vector3`): `[0, 0, 0]`

<span id="node-cpuparticlesetsize"></span>
#### パーティクルのサイズを設定

`CpuParticleSetSize` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Size `value`: `FloatX2`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Size `value` (`vector2`): `[1, 1]`

<span id="node-cpuparticlesetvelocity"></span>
#### パーティクルの速度を設定

`CpuParticleSetVelocity` — Signal 到着時に現在のパーティクル属性を書き換え、Then へ進みます。CPU Spawn・Update 専用です。

- **入力:** Set `signal`: `Signal`, Velocity `value`: `FloatX3`
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Velocity `value` (`vector3`): `[0, 1, 0]`

<span id="node-cpuparticlesize"></span>
#### パーティクルのサイズ

`CpuParticleSize` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Size `value`: `FloatX2`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlespawn"></span>
#### 生成

`CpuParticleSpawn` — 通常の CPU グラフとして編集します。Spawn は生成時に一度、Update はシミュレーションの各ステップで一度実行します。属性の読み取りはステージ開始時の値です。属性変更は Signal setter をつなぎます。

- **入力:** なし
- **出力:** なし
- **使える場所:** パーティクル直下

<span id="node-cpuparticlespawnindex"></span>
#### 生成インデックス

`CpuParticleSpawnIndex` — Spawn で、このステップで生成されたパーティクルの中での順番（0, 1, 2 …）。それより前に生成されたパーティクルでは -1。例: Floor(生成インデックス ÷ 40) が、40 個ずつの火花が始まる イベントの点 の頂点です。

- **入力:** なし
- **出力:** Index `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlespring"></span>
#### Spring

`CpuParticleSpring` — 減衰付きのばねのように、パーティクルを目標へ引き寄せます。Target をつなぐか、つながずに粒自身の Target か Home（目標 で選択）へ引き寄せます。Stiffness は引く強さです。Damping Ratio が 1 なら行き過ぎずに止まり、1 より小さいと揺れ、1 より大きいとゆっくり近づきます。加速度は World Field や Local Field の力と足し合わせて使えます。速度 をそのまま書き込むこともできます。位置・速度・Delta は、つながなければ粒自身の値を使います。

- **入力:** Target `target`: `FloatX3`, Stiffness `stiffness`: `Float`, Damping Ratio `dampingRatio`: `Float`, 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, Delta `delta`: `Float`
- **出力:** 加速度 `acceleration`: `FloatX3`, 速度 `velocity`: `FloatX3`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 目標 `goal` (`ParticleGoalSource`): 生まれた位置 (1) — 選択肢: 目標 / 生まれた位置
  - Stiffness `stiffness` (`float`): `20`
  - Damping Ratio `dampingRatio` (`float`): `1`

<span id="node-cpuparticlestageevent"></span>
#### CPU ステージイベント

`CpuParticleStageEvent` — 通常の CPU グラフとして編集します。Spawn は生成時に一度、Update はシミュレーションの各ステップで一度実行します。属性の読み取りはステージ開始時の値です。属性変更は Signal setter をつなぎます。

- **入力:** なし
- **出力:** Then `then`: `Signal`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticlestepdelta"></span>
#### パーティクルのステップ時間差

`CpuParticleStepDelta` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Step delta `value`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticleupdate"></span>
#### 更新

`CpuParticleUpdate` — 通常の CPU グラフとして編集します。Spawn は生成時に一度、Update はシミュレーションの各ステップで一度実行します。属性の読み取りはステージ開始時の値です。属性変更は Signal setter をつなぎます。

- **入力:** なし
- **出力:** なし
- **使える場所:** パーティクル直下

<span id="node-cpuparticlevelocity"></span>
#### パーティクルの速度

`CpuParticleVelocity` — CPU Spawn・Update 内で現在のパーティクル属性を読み取ります。値はパーティクルに属し、システム全体の乱数列ではありません。

- **入力:** なし
- **出力:** Velocity `value`: `FloatX3`
- **使える場所:** CPU ステージ、GPU ステージ

<span id="node-cpuparticleworldfield"></span>
#### World Field

`CpuParticleWorldField` — このエフェクトの World Field グラフ にある Field を名前で読みます。Field はフレーム開始時のワールド内のすべての Libera エフェクトを見ます。Influence は最も近いソースで 1、Radius で 0。Direction は最も近いソースへの向き、Force は集めた Field の力を合成したものです。リボン形の Field では、Along はリボンに沿った 0〜1 の位置、Tangent はリボンの向きです。覚える Field では、最も近いパーティクルについて Captured（捕まっていれば 1）、Time Since Captured（捕まってからの秒数）、Capture Order（捕まった順。最初が 0）を出します。外部の形では、Distance は符号つき、Direction は表面の法線、Velocity は最も近い形の速度です。単独で再生したエフェクト (プレビューなど) は自分しか見えないので、自分のパーティクルを読むには 自分を除く をオフにします。 Position は読む場所です。つながなければパーティクル自身の位置を読みます。Enabled がオフの間は Field を探しません。出力は近くに何もないときの値になり、Distance は Radius です。1 つのノードから複数の出力を読んでも、探すのは 1 回だけです。例: Force を Velocity に足すと、パーティクルが別のエフェクトへ引き寄せられます。 Color（詳細）は、最も近い収集点が持つ色です。パーティクルの色、または Point Set の点の Color です（各チャンネル 8 ビット）。 Channels（詳細）は最も近い外部の形の 4 つの値（Libera Field Source の Channels）です。例: ゲームが設定する溜め量。

- **入力:** Position `position`: `FloatX3`, Enabled `enabled`: `Bool`
- **出力:** Influence `influence`: `Float`, Inside `inside`: `Float`, Distance `distance`: `Float`, Direction `direction`: `FloatX3`, Force `force`: `FloatX3`, Count `count`: `Float`, Nearest Point `nearest`: `FloatX3`, Along `along`: `Float`, Tangent `tangent`: `FloatX3`, Captured `captured`: `Float`, Time Since Captured `sinceCaptured`: `Float`, Capture Order `captureOrder`: `Float`, Velocity `velocity`: `FloatX3`, Density `density`: `Float`, Temperature `temperature`: `Float`, Color `color`: `Color`, Channels `channels`: `FloatX4`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Field `field` (`string`): `""`
  - Enabled `enabled` (`bool`): `true`

<span id="node-cpuparticleworldfieldcolor"></span>
#### World Field (Color)

`CpuParticleWorldFieldColor` — このエフェクトの World Field グラフ にある Field を名前で読みます。Field はフレーム開始時のワールド内のすべての Libera エフェクトを見ます。Influence は最も近いソースで 1、Radius で 0。Direction は最も近いソースへの向き、Force は集めた Field の力を合成したものです。リボン形の Field では、Along はリボンに沿った 0〜1 の位置、Tangent はリボンの向きです。覚える Field では、最も近いパーティクルについて Captured（捕まっていれば 1）、Time Since Captured（捕まってからの秒数）、Capture Order（捕まった順。最初が 0）を出します。外部の形では、Distance は符号つき、Direction は表面の法線、Velocity は最も近い形の速度です。単独で再生したエフェクト (プレビューなど) は自分しか見えないので、自分のパーティクルを読むには 自分を除く をオフにします。 Position は読む場所です。つながなければパーティクル自身の位置を読みます。Enabled がオフの間は Field を探しません。出力は近くに何もないときの値になり、Distance は Radius です。1 つのノードから複数の出力を読んでも、探すのは 1 回だけです。例: Force を Velocity に足すと、パーティクルが別のエフェクトへ引き寄せられます。 Color（詳細）は、最も近い収集点が持つ色です。パーティクルの色、または Point Set の点の Color です（各チャンネル 8 ビット）。 Channels（詳細）は最も近い外部の形の 4 つの値（Libera Field Source の Channels）です。例: ゲームが設定する溜め量。

- **入力:** Result `kind`: `Float`, Field `field`: `Float`
- **出力:** Value `value`: `Color`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="node-cpuparticleworldfieldscalar"></span>
#### World Field (Scalar)

`CpuParticleWorldFieldScalar` — このエフェクトの World Field グラフ にある Field を名前で読みます。Field はフレーム開始時のワールド内のすべての Libera エフェクトを見ます。Influence は最も近いソースで 1、Radius で 0。Direction は最も近いソースへの向き、Force は集めた Field の力を合成したものです。リボン形の Field では、Along はリボンに沿った 0〜1 の位置、Tangent はリボンの向きです。覚える Field では、最も近いパーティクルについて Captured（捕まっていれば 1）、Time Since Captured（捕まってからの秒数）、Capture Order（捕まった順。最初が 0）を出します。外部の形では、Distance は符号つき、Direction は表面の法線、Velocity は最も近い形の速度です。単独で再生したエフェクト (プレビューなど) は自分しか見えないので、自分のパーティクルを読むには 自分を除く をオフにします。 Position は読む場所です。つながなければパーティクル自身の位置を読みます。Enabled がオフの間は Field を探しません。出力は近くに何もないときの値になり、Distance は Radius です。1 つのノードから複数の出力を読んでも、探すのは 1 回だけです。例: Force を Velocity に足すと、パーティクルが別のエフェクトへ引き寄せられます。 Color（詳細）は、最も近い収集点が持つ色です。パーティクルの色、または Point Set の点の Color です（各チャンネル 8 ビット）。 Channels（詳細）は最も近い外部の形の 4 つの値（Libera Field Source の Channels）です。例: ゲームが設定する溜め量。

- **入力:** Result `kind`: `Float`, Field `field`: `Float`
- **出力:** Value `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

<span id="node-cpuparticleworldfieldvec3"></span>
#### World Field (Vector3)

`CpuParticleWorldFieldVec3` — このエフェクトの World Field グラフ にある Field を名前で読みます。Field はフレーム開始時のワールド内のすべての Libera エフェクトを見ます。Influence は最も近いソースで 1、Radius で 0。Direction は最も近いソースへの向き、Force は集めた Field の力を合成したものです。リボン形の Field では、Along はリボンに沿った 0〜1 の位置、Tangent はリボンの向きです。覚える Field では、最も近いパーティクルについて Captured（捕まっていれば 1）、Time Since Captured（捕まってからの秒数）、Capture Order（捕まった順。最初が 0）を出します。外部の形では、Distance は符号つき、Direction は表面の法線、Velocity は最も近い形の速度です。単独で再生したエフェクト (プレビューなど) は自分しか見えないので、自分のパーティクルを読むには 自分を除く をオフにします。 Position は読む場所です。つながなければパーティクル自身の位置を読みます。Enabled がオフの間は Field を探しません。出力は近くに何もないときの値になり、Distance は Radius です。1 つのノードから複数の出力を読んでも、探すのは 1 回だけです。例: Force を Velocity に足すと、パーティクルが別のエフェクトへ引き寄せられます。 Color（詳細）は、最も近い収集点が持つ色です。パーティクルの色、または Point Set の点の Color です（各チャンネル 8 ビット）。 Channels（詳細）は最も近い外部の形の 4 つの値（Libera Field Source の Channels）です。例: ゲームが設定する溜め量。

- **入力:** Result `kind`: `Float`, Field `field`: `Float`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、CPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Result `kind` (`int`): `0`
  - Field `field` (`int`): `0`

### GPU {#family-2}

<span id="node-flowmapfield"></span>
#### Flow Map Field

`FlowMapField` — テクスチャに描いた固定の流れを Field として出します。名前で読むほか、流体を押す、別の Field を運ぶこともできます。Local Field のページを参照してください。

- **入力:** なし
- **出力:** Field `field`: `Field`
- **使える場所:** Local Field
- **エンジンに必要な機能:** 流体（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - テクスチャ `assetPath` (`string`): `""`
  - U 軸（0 X、1 Y、2 Z） `axisU` (`int`): `0`
  - V 軸（0 X、1 Y、2 Z） `axisV` (`int`): `2`
  - ワールド最小（U, V） `worldMinimum` (`vector2`): `[-1, -1]`
  - ワールド最大（U, V） `worldMaximum` (`vector2`): `[1, 1]`
  - スケール（m/s）（最大のとき） `scale` (`float`): `1`
  - 一辺のセル数（8〜256） `cells` (`int`): `128`
  - 焼き込み元の World Field `bakeField` (`string`): `""`
  - 焼き込む時刻（秒） `bakeTime` (`float`): `0`
  - 焼き込む平面の高さ `bakeHeight` (`float`): `0`
  - 焼き込み解像度 `bakeResolution` (`int`): `256`

<span id="node-fluid2d"></span>
#### Fluid 2D

`Fluid2D` — 2D の格子で煙・水・炎を計算します。ダブルクリックで Fluid Flow を開きます。Fluid2D のページを参照してください。

- **入力:** 描画行列 `drawMatrix`: `Matrix`, Pushed by `pushedBy`: `Field`, Field の強さ `fieldStrength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** Local Field
- **エンジンに必要な機能:** 流体（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - Pushed by `pushedBy` (`string`): `""`
  - World Field に書き込む `fieldWrite` (`bool`): `false`
  - Field の強さ `fieldStrength` (`float`): `1`
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-fluid3d"></span>
#### Fluid 3D

`Fluid3D` — 3D の格子で煙・炎・水のボリュームを計算します。Fluid 3D のページを参照してください。

- **入力:** 描画行列 `drawMatrix`: `Matrix`, Pushed by `pushedBy`: `Field`, Filled by `filledBy`: `Field`, Field の強さ `fieldStrength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** Local Field
- **エンジンに必要な機能:** 流体（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - Pushed by `pushedBy` (`string`): `""`
  - Filled by `filledBy` (`string`): `""`
  - World Field に書き込む `fieldWrite` (`bool`): `false`
  - Field の強さ `fieldStrength` (`float`): `1`
  - Field 読み戻しのセル（タグ付きの流体） `fieldCell` (`float`): `0.5`
  - Fluid workspace `gpuState` (`gpuState`): `{}`

<span id="node-gpuparticle"></span>
#### GPU Particle

`GpuParticle` — パーティクルを GPU で動かします。開くと Spawn・Update カーネルとレンダラーがあります。「寿命が来たら」を「エフェクトの終わりまで残る」にすると、粒は消えません。年齢はここで止まります。終わらない動きには Time を使います。

- **入力:** 発生位置（既定値） `emitterPosition`: `FloatX3`, Emitter 行列 `emitterMatrix`: `Matrix`, 描画行列 `drawMatrix`: `Matrix`, 不連続: 起きた `discontinuityHappened`: `Float`, 不連続: 種類 `discontinuityKind`: `Float`, 不連続: 距離 `discontinuityDistance`: `Float`, 不連続: 移動量 `discontinuityOffset`: `FloatX3`, 不連続: 差分行列 `discontinuityDelta`: `Matrix`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group
- **エンジンに必要な機能:** GPU パーティクル（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - 乱数の元 `seedFrom` (`SystemSeedSource`): エフェクト (0) — 選択肢: エフェクト / いつも同じ（自分のシード） / 完全にランダム
  - 発生をばらけさせる `spreadBirths` (`bool`): `true`
  - 寿命が来たら `whenLifeEnds` (`ParticleLifeEnd`): 消える (0) — 選択肢: 消える / エフェクトの終わりまで残る
  - 年齢が止まる所（× 寿命） `ageStopsAt` (`float`): `1`
  - ソース名 `sourceName` (`string`): `""`
  - World Field に書き込む `fieldWrite` (`bool`): `false`
  - Field 読み戻しのセル（タグ付きの流体） `fieldCell` (`float`): `0.5`
  - GPU workspace `gpuState` (`gpuState`): `{}`


<span id="category-tools"></span>
## オーサリングとプレビュー

### ユーティリティー {#family-17}

<span id="node-comment"></span>
#### コメント

`Comment` — 実行内容を変えずにグラフへ説明を付けます。

- **入力:** なし
- **出力:** なし
- **使える場所:** すべてのグラフ
- **設定と既定値:**
  - テキスト `text` (`string`): `""`
  - コメントの書式 `format` (`CommentFormat`): プレーンテキスト (0) — 選択肢: プレーンテキスト / Markdown / HTML
  - 幅 `width` (`float`): `360`
  - 高さ `height` (`float`): `200`
  - フォント（空欄で既定） `fontFamily` (`string`): `""`
  - フォントサイズ（0 で既定） `fontSize` (`float`): `0`
  - 画像 `image` (`commentImage`): `""`

### デバッグ（プレビュー専用） {#family-1}

<span id="node-debugmodel"></span>
#### デバッグモデル［プレビュー専用］

`DebugModel` — ワールド空間の行列を観測する描画専用ノードです（行列の未接続時は単位行列）。配布出力からはデバッグ描画・文字列・専用アセットを必ず除去します。無効ノードもグラフ上には残ります。

- **入力:** ワールド行列 `matrix`: `Matrix`, 表示（0/1） `visible`: `Float`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - 有効（ライブ転送時のみ） `enabled` (`bool`): `true`
  - モデルアセット `assetPath` (`string`): `""`
  - ワールドサイズ `size` (`float`): `1`
  - 表示（0/1） `visible` (`float`): `1`

<span id="node-debugtext"></span>
#### デバッグテキスト［プレビュー専用］

`DebugText` — ワールド空間の行列を観測する描画専用ノードです（行列の未接続時は単位行列）。配布出力からはデバッグ描画・文字列・専用アセットを必ず除去します。無効ノードもグラフ上には残ります。

- **入力:** ワールド行列 `matrix`: `Matrix`, 表示（0/1） `visible`: `Float`
- **出力:** なし
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **設定と既定値:**
  - 有効（ライブ転送時のみ） `enabled` (`bool`): `true`
  - テキスト `text` (`string`): `"Debug"`
  - ワールドサイズ `size` (`float`): `1`
  - 表示（0/1） `visible` (`float`): `1`


<span id="category-other"></span>
## その他の定義

### 衝突 {#family-group-collision}

<span id="node-collidebox"></span>
#### 箱に衝突

`CollideBox` — Field を使わずに、パーティクルを軸にそろった箱（Center、Half Size。パーティクルの空間）で跳ね返します。Inside を 1 にすると、箱の中に閉じ込めます。中心が箱の中に入ってしまったパーティクルは、いちばん近い面から外へ出します。Radius・Bounce・Friction と出力は「平面に衝突」と同じです。GPU の Collide Shape と同じ計算です。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 半径（m） `radius`: `Float`, Bounce（0〜1） `bounce`: `Float`, Friction（0〜1） `friction`: `Float`, Center `center`: `FloatX3`, Half Size（m） `halfSize`: `FloatX3`, Inside（0 か 1） `inside`: `Float`
- **出力:** 位置 `value`: `FloatX3`, 速度 `velocity`: `FloatX3`, Hit `hit`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 速度 `velocity` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.05`
  - サイズから半径 `radiusFromSize` (`bool`): `false`
  - サイズの倍率 `sizeFactor` (`float`): `1`
  - Bounce（0〜1） `bounce` (`float`): `0.5`
  - Friction（0〜1） `friction` (`float`): `0.1`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - Half Size（m） `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - Inside（0 か 1） `inside` (`float`): `0`

<span id="node-collidefield"></span>
#### Field に衝突

`CollideField` — SDF Field の面（図形やメッシュ。画面に映っていなくても面の全体）か、Scene Depth Field の面（カメラに映っている物）でパーティクルを跳ね返します。Field を選び、動いたあとのパーティクルの 位置 と 速度 をつなぎます。Radius・Bounce・Friction と出力は「平面に衝突」と同じです。CPU でも GPU でも動きます。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 半径（m） `radius`: `Float`, Bounce（0〜1） `bounce`: `Float`, Friction（0〜1） `friction`: `Float`
- **出力:** 位置 `value`: `FloatX3`, 速度 `velocity`: `FloatX3`, Hit `hit`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - Field `field` (`string`): `""`
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 速度 `velocity` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.05`
  - サイズから半径 `radiusFromSize` (`bool`): `false`
  - サイズの倍率 `sizeFactor` (`float`): `1`
  - Bounce（0〜1） `bounce` (`float`): `0.5`
  - Friction（0〜1） `friction` (`float`): `0.1`

<span id="node-collideplane"></span>
#### 平面に衝突

`CollidePlane` — Field を使わずに、パーティクルを無限の平面（地面・壁）で跳ね返します。動いたあとのパーティクルの 位置 と 速度 をつなぎます。平面は Point と 法線 で決め、法線 の向く側が空いている側です。Radius はパーティクルの半径（m）です。「サイズから半径」をオンにすると、代わりにパーティクルの Size の小さいほうの辺の半分 × サイズの倍率 になり、大きさが変わる間も合わせます。Bounce は面に向かう速さがどれだけ戻るか（0 で止まる、1 でそのまま）、Friction は面に沿う速さをどれだけ失うか（0〜1）です。平面の外へ押し出した 位置、跳ね返ったあとの 速度、Hit（このステップで当たっていれば 1、ほかは 0）を出します。当たったら消す：寿命 に 1 - Hit を掛けます。当たった回数：Hit をカスタム属性に足します。当たった所から生む：Hit → イベントを発行 と イベントの点。GPU の Collide Shape と同じ計算です。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 半径（m） `radius`: `Float`, Bounce（0〜1） `bounce`: `Float`, Friction（0〜1） `friction`: `Float`, Point `point`: `FloatX3`, 法線 `normal`: `FloatX3`
- **出力:** 位置 `value`: `FloatX3`, 速度 `velocity`: `FloatX3`, Hit `hit`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 速度 `velocity` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.05`
  - サイズから半径 `radiusFromSize` (`bool`): `false`
  - サイズの倍率 `sizeFactor` (`float`): `1`
  - Bounce（0〜1） `bounce` (`float`): `0.5`
  - Friction（0〜1） `friction` (`float`): `0.1`
  - Point `point` (`vector3`): `[0, 0, 0]`
  - 法線 `normal` (`vector3`): `[0, 1, 0]`

<span id="node-collidescenedepth"></span>
#### シーンの深度に衝突

`CollideSceneDepth` — カメラに映っている物（エンジンのシーンの深度）で CPU パーティクルを跳ね返します。GPU の Collide に Scene Depth の Field をつないだときと同じ計算です。動いたあとのパーティクルの 位置 と 速度 をつなぎます。Radius・Bounce・Friction と出力は「平面に衝突」と同じです。Thickness（m）は、面の後ろのどこまでを当たったとみなすかで、薄い壁を抜けないようにします。当たるのは画面に映っている物だけで、エンジンは深度を 1 フレーム遅れで渡します。画面の外や、深度を渡さないエンジンでは何にも当たりません（Hit は 0）。深度は、エンジンのワールドのすべてのエフェクトで共通です。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 半径（m） `radius`: `Float`, Bounce（0〜1） `bounce`: `Float`, Friction（0〜1） `friction`: `Float`, 厚さ（m） `thickness`: `Float`
- **出力:** 位置 `value`: `FloatX3`, 速度 `velocity`: `FloatX3`, Hit `hit`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **エンジンに必要な機能:** Scene Depth との衝突（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 速度 `velocity` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.05`
  - サイズから半径 `radiusFromSize` (`bool`): `false`
  - サイズの倍率 `sizeFactor` (`float`): `1`
  - Bounce（0〜1） `bounce` (`float`): `0.5`
  - Friction（0〜1） `friction` (`float`): `0.1`
  - 厚さ（m） `thickness` (`float`): `0.5`

<span id="node-collidesphere"></span>
#### 球に衝突

`CollideSphere` — Field を使わずに、パーティクルを球（Center、Sphere Radius）で跳ね返します。Inside を 1 にすると、球の中に閉じ込めます。Radius・Bounce・Friction と出力は「平面に衝突」と同じです。GPU の Collide Shape と同じ計算です。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 半径（m） `radius`: `Float`, Bounce（0〜1） `bounce`: `Float`, Friction（0〜1） `friction`: `Float`, Center `center`: `FloatX3`, 球の半径（m） `sphereRadius`: `Float`, Inside（0 か 1） `inside`: `Float`
- **出力:** 位置 `value`: `FloatX3`, 速度 `velocity`: `FloatX3`, Hit `hit`: `Float`
- **使える場所:** CPU ステージ、GPU ステージ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0, 0, 0]`
  - 速度 `velocity` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.05`
  - サイズから半径 `radiusFromSize` (`bool`): `false`
  - サイズの倍率 `sizeFactor` (`float`): `1`
  - Bounce（0〜1） `bounce` (`float`): `0.5`
  - Friction（0〜1） `friction` (`float`): `0.1`
  - Center `center` (`vector3`): `[0, 0, 0]`
  - 球の半径（m） `sphereRadius` (`float`): `1.0`
  - Inside（0 か 1） `inside` (`float`): `0`

### カスタム Topology {#family-group-custom-topology}

<span id="node-topologybirthoffset"></span>
#### 生まれ順でずらした点

`TopologyBirthOffset` — 生まれた順で Offset だけずらした点の番号です（-1 で 1 つ前の点）。なければ -1。

- **入力:** なし
- **出力:** 点 `point`: `Float`
- **使える場所:** Custom Topology
- **設定と既定値:**
  - Offset（-1 で 1 つ前の点） `offset` (`int`): `-1`

<span id="node-topologynearestpoint"></span>
#### 一番近い点

`TopologyNearestPoint` — 半径の中で一番近いほかの点の番号です。なければ -1。対象で古い点だけ・新しい点だけに絞れます。

- **入力:** なし
- **出力:** 点 `point`: `Float`, 距離 `distance`: `Float`
- **使える場所:** Custom Topology
- **設定と既定値:**
  - 近傍の半径 `radius` (`float`): `100`
  - 対象 `direction` (`string`): `"any"`

<span id="node-topologypoint"></span>
#### Topology の点

`TopologyPoint` — 規則を実行している点です。Index は生きている点を生まれた順に数えた番号（0 が一番古い）、Count は生きている点の数です。経過時間と寿命は秒、正規化経過時間は生まれたときが 0、終わりが 1 です。Point Set の点には年齢がないので、3 つとも 0 です。

- **入力:** なし
- **出力:** 番号 `index`: `Float`, Count `count`: `Float`, 位置 `position`: `FloatX3`, 色 `color`: `Color`, サイズ `size`: `Float`, 経過時間 `age`: `Float`, 寿命 `life`: `Float`, 正規化経過時間 `normalizedAge`: `Float`, ID `id`: `Float`
- **使える場所:** Custom Topology

### Field {#family-group-field}

<span id="node-worldfieldcarry"></span>
#### Carry Field

`WorldFieldCarry` — 流れに運ばれる Field です。運ばれるものを Field に、運ぶものを Flow につなぎます（流体、Simulation Field、Particle Field など）。例: Noise を煙の流体に運ばせると、煙と一緒に渦を巻きます。秒数は、流れを何秒さかのぼってから最初に戻るかです。戻るところが見えないように、2 つの読み取りを混ぜます。絵が糸のようにちぎれるときは、秒数を小さくします。何も記憶しないので、ループしても時刻を飛ばしても同じ絵になります。Composite Field の連結の中に入れられる Carry Field は 1 つで、8 段のうちの 1 段と数えます。

- **入力:** Field `source`: `Field`, 流れ `flow`: `Field`, 秒数 `seconds`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Carried"`
  - 秒数 `seconds` (`float`): `0.25`

<span id="node-worldfieldcollectexternal"></span>
#### Collect External Shapes

`WorldFieldCollectExternal` — ゲーム側が Libera Field Source で登録した形（アクター、ボーン、ソケットに付けた球、カプセル、箱。タグ、速度、強さ、4 つの Channels つき）を毎フレーム集めます。World Field ノードでは、Distance が最も近い表面までの符号つき距離（内側は負）、Inside が形の内側で 1、Direction が表面の法線、Nearest Point が表面の点、Velocity が形の速度、Channels（詳細）が最も近い形の Channels です。Force の大きさは「押す強さ」×形の強さで、表面から「表面の外へ届く距離」離れると 0 になります。押し方の「外へ」は法線の向きに押し（強さが負なら引き寄せ）、「まわりを回る」は形の上向きの軸のまわりを回します。例: Libera.Hand タグの手が群れを散らし、手が離れると Spring で元の場所へ戻ります。

- **入力:** 表面の外へ届く距離 `radius`: `Float`, 押す強さ `strength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Shapes"`
  - タグの合わせ方 `queryMode` (`WorldFieldMatch`): どれか (0) — 選択肢: どれか / すべて / どれも無し
  - 表面の外へ届く距離 `radius` (`float`): `1`
  - 押す強さ `strength` (`float`): `1`
  - 押し方 `push` (`WorldFieldExternalPush`): 外へ (0) — 選択肢: 外へ / まわりを回る
  - 合成 `combine` (`WorldFieldCombine`): 足す (0) — 選択肢: 足す / 最も強いもの / 最も弱いもの
  - 形の上限 `maxSources` (`int`): `64`

<span id="node-worldfieldcollectfields"></span>
#### Collect Libera Fields

`WorldFieldCollectFields` — 他の Libera エフェクトが公開した Field のうち、タグが合うものを毎フレーム集めます。合成: 「足す」は力を足し合わせ（Influence は最も強いもの）、「最も強いもの」「最も弱いもの」はそれだけを使います。誰が先に公開しても結果は同じです。例: Wind タグの Field を全部合わせたものが世界の風です。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"World"`
  - タグの合わせ方 `queryMode` (`WorldFieldMatch`): どれか (0) — 選択肢: どれか / すべて / どれも無し
  - 自分を除く `excludeSelf` (`bool`): `true`
  - 合成 `combine` (`WorldFieldCombine`): 足す (0) — 選択肢: 足す / 最も強いもの / 最も弱いもの
  - Field の上限 `maxSources` (`int`): `64`

<span id="node-worldfieldcollectfluids"></span>
#### Collect Libera Fluids

`WorldFieldCollectFluids` — ワールド内のすべての Libera エフェクトから、タグが一致する Fluid 2D / Fluid 3D のシミュレーションを毎フレーム集めます。流体は「World Field に書き込む」をオンにすると参加し、タグは Tags ボタンで選びます。エンジンが各流体を GPU 上で粗いグリッド（各軸 64 セルまで）に縮めます。GPU パーティクルには、もっと細かいグリッド（各軸 256 セル、全体で 262144 セルまで。Fluid 3D なら 64 x 64 x 64）を GPU 上で写します。同じエフェクトの流体はそのフレームのグリッド、別のエフェクトの流体は 1 フレーム前のグリッドです。CPU で読むときは読み戻すので、2〜3 フレーム遅れます。だれも読まない流体に費用はかかりません。World Field ノードでは、Velocity が流体の速度（m/s）、Force が Velocity × 強さ、Influence が密度（最大 1）、Inside が流体の箱の内側で 1、Count がその点を含む流体の数です。重なった流体は速度を足し合わせます。Fluid 2D は平面のまわりに粗いセル 1 つ分の厚みを持ちます。例: Smoke タグの煙が、別のエフェクトの CPU パーティクルを運びます。

- **入力:** 強さ `strength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field
- **エンジンに必要な機能:** 流体（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Fluid"`
  - タグの合わせ方 `queryMode` (`WorldFieldMatch`): どれか (0) — 選択肢: どれか / すべて / どれも無し
  - 強さ `strength` (`float`): `1`
  - 自分を除く `excludeSelf` (`bool`): `true`
  - 流体の上限 `maxSources` (`int`): `4`

<span id="node-worldfieldcollectparticles"></span>
#### Collect Libera Particles

`WorldFieldCollectParticles` — ワールド内のすべての Libera エフェクトから、タグが一致するパーティクルを毎フレーム集めます。タグは Tags ボタンで選びます。「タグの合わせ方」で「どれか」「すべて」「どれも無し」を選べます。形を「リボン」にすると、各システムの連続するパーティクルをリボン（軌跡のように）としてつなぎ、Along と Tangent を出します。「入ったものを覚える」をオンにすると、中心（Offset）から半径以内に入ったパーティクルごとに、入った時刻と順番を覚えます。外に出て「忘れるまで」の秒数がたつと忘れます。覚えたものは World Field の Captured などで読めるほか、World Topology グラフ のソースにも使えます（Field 名を入れる）。Effect Graph の World Field ノードでは Field 名で参照します。例: クリスタルが半径 5 以内の Ki タグのパーティクルを集め、Count で光らせます。

- **入力:** 半径 `radius`: `Float`, 中心（Offset） `offset`: `FloatX3`, 忘れるまで（秒）（外に出てから） `forget`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Nearby"`
  - タグの合わせ方 `queryMode` (`WorldFieldMatch`): どれか (0) — 選択肢: どれか / すべて / どれも無し
  - 半径 `radius` (`float`): `1`
  - 自分を除く `excludeSelf` (`bool`): `true`
  - 形状 `shape` (`WorldFieldParticleShape`): 点 (0) — 選択肢: 点 / リボン
  - 粒子の上限 `maxSources` (`int`): `4096`
  - 入ったものを覚える `memory` (`bool`): `false`
  - 中心（Offset） `offset` (`vector3`): `[0, 0, 0]`
  - 忘れるまで（秒）（外に出てから） `forget` (`float`): `0.5`

<span id="node-worldfieldcomposite"></span>
#### Composite Field

`WorldFieldComposite` — このグラフの Field を合成します。A と B に Field ノードの出力をワイヤでつなぎます。3 つ目からの Field もカードにそのままドロップすれば、同じ演算で合わさります（C、D …）。Add は力を足します（影響度は強い方）。Multiply は A に B の影響度（「使う値」で密度か温度も選べます）を掛けるマスクです（Noise × Primitive の球 = 球の中だけの乱流）。Blend が使うのは A と B だけで、Blend の値、または Weight につないだ Field の影響度・密度・温度で A から B へ混ぜます。Max / Min は影響度が強い方 / 弱い方を選びます。別の演算も使うときは、Composite を次の Composite の A につなぎます（1 つの連結で Field は 9 つまで）。例: (Noise × Bounds) + Bounds で、球の中で渦を巻き、外へ出たものを引き戻します。

- **入力:** A `a`: `Field`, B `b`: `Field`, 重み `weight`: `Field`, 混ぜ具合 `blend`: `Float`, C, D, … `more0..6`: `Field`（動的 0〜7、既定 0）
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Composite"`
  - 演算 `operation` (`WorldFieldCompositeOperation`): 足す (0) — 選択肢: 足す / 掛ける（マスク） / 混ぜる / 強い方 / 弱い方
  - 使う値 `by` (`WorldFieldCompositeBy`): 影響度 (0) — 選択肢: 影響度 / 密度 / 温度
  - 混ぜ具合 `blend` (`float`): `0.5`

<span id="node-worldfieldderived"></span>
#### Derived Field

`WorldFieldDerived` — このエフェクトがすでに持っている線から作る Field です。Ribbon: 選んだ CPU パーティクルシステムの粒を、生まれた順につないだ軌跡。Topology: 選んだ Topology（◆）の線。Curve: 曲線の Point Set（Procedural Spline か Engine Spline。Engine Spline の 2 本目以降も含みます）。半径の中で、いちばん近い線までの Distance、Direction、Along、Tangent と、そこへ引き寄せる力（Direction × 強さ × 影響度）を返します。曲線では、線に沿った流れ（Tangent × 流れ）と線のまわりの渦（(Tangent × Direction) × 渦）も足します。読めるのはこのエフェクトだけです。

- **入力:** 半径 `radius`: `Float`, 強さ `strength`: `Float`, 流れ `flow`: `Float`, 渦 `swirl`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Lines"`
  - 元 `source` (`WorldFieldDerivedSource`): リボン（パーティクル） (0) — 選択肢: リボン（パーティクル） / Topology / 曲線（Point Set）
  - パーティクルシステム `system` (`string`): `""`
  - Topology `topology` (`string`): `""`
  - 曲線の Point Set `pointSet` (`string`): `""`
  - 半径 `radius` (`float`): `1`
  - 強さ `strength` (`float`): `1`
  - 流れ `flow` (`float`): `0`
  - 渦 `swirl` (`float`): `0`

<span id="node-worldfieldgather"></span>
#### Particle Field

`WorldFieldGather` — 1 つのパーティクルシステムの粒から作る Field です。同じスコープ（World Field グラフならルート）の CPU か GPU のパーティクルシステムを選びます。毎フレーム、粒を格子（Offset のまわりの箱の半分の大きさ、セルの大きさ。1 軸 64 セル、全部で 32768 セル、粒は 65536 個まで）に集めます。集めるもの Density: 力は混み合ったセルから押しのけます（密度の勾配を下る向き）。Velocity: Velocity は粒の平均の速度で、力 = Velocity × 強さ。Attribute: カスタム属性の平均（GPU は属性の名前、CPU はカスタム スロットの番号と属性のレーン数）。影響度 = セルの粒の数 ÷ 満杯の密度（1 まで）。Velocity と Attribute は、粒が満杯の密度より少ないセルでは弱まります。遅れ: CPU のシステムはフレーム開始時の粒を読みます（1 フレーム遅れ。自分の Field を自分が読むときも同じ）。GPU のシステムは GPU で集めて読み戻します（2〜3 フレーム遅れ）。

- **入力:** 満杯の密度（1 セルの粒の数） `fullDensity`: `Float`, 強さ `strength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Crowd"`
  - パーティクルシステム `system` (`string`): `""`
  - 集めるもの `channel` (`WorldFieldGatherChannel`): 速度 (1) — 選択肢: 密度（混み合いから押しのける） / 速度 / カスタム属性
  - 属性 `attribute` (`string`): `""`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - 半分の大きさ `extent` (`vector3`): `[4, 4, 4]`
  - セルの大きさ（m） `cell` (`float`): `0.5`
  - 満杯の密度（1 セルの粒の数） `fullDensity` (`float`): `4`
  - 強さ `strength` (`float`): `1`

<span id="node-worldfieldlinevelocity"></span>
#### Line Velocity Field

`WorldFieldLineVelocity` — このエフェクトがすでに持っている線の速度です。半径の中で、選んだ Topology（◆）のいちばん近い線の、いちばん近い場所の Velocity を返します。Trail の点は、先頭がその点を置いたときの速度を覚えています。ほかの線の点は、いまの速度を返します。力は Velocity × 強さです。引き寄せる力はなく、離れても弱くなりません。同じ Topology の Derived Field と Composite Field の Multiply で合成すると、線の近くで強く、半径の端で 0 になります。速いリボンほど、煙やダストを遠くまで運びます。線は CPU パーティクルか Point Set から作ります。読む側は CPU パーティクルでも GPU パーティクルでもかまいません。読めるのはこのエフェクトだけです。

- **入力:** 半径 `radius`: `Float`, 強さ `strength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"LineVelocity"`
  - Topology `topology` (`string`): `""`
  - 半径 `radius` (`float`): `1`
  - 強さ `strength` (`float`): `1`

<span id="node-worldfieldprocedural"></span>
#### Procedural Field

`WorldFieldProcedural` — 位置の式で作る、どこまでも続く Field です。Noise: カールノイズ（たまらずに渦を巻く流れ）で、影響度は 0〜1 のノイズです。周波数で渦の大きさ（1 m あたり）、オクターブ数で細かさ、流れる速さで時間とともに流れ、シードで別の模様になります。Gradient: Offset で 0、Offset + End で 1 になり、End の向きに 強さ × 影響度 で押します。Radial: Offset から外へ押し（強さが負なら引き寄せ）、半径で 0 になるまで Falloff の累乗で弱まります。端が無いので、Composite の Multiply で Primitive Field を掛けて範囲を決めるのが基本です。

- **入力:** 強さ `strength`: `Float`, Offset `offset`: `FloatX3`, 周波数（1 m あたり） `frequency`: `Float`, オクターブ数 `octaves`: `Float`, 流れる速さ `speed`: `Float`, シード `seed`: `Float`, 終点（Offset から） `end`: `FloatX3`, 半径 `radius`: `Float`, 弱まり方（累乗） `falloff`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Noise"`
  - パターン `mode` (`WorldFieldProceduralPattern`): ノイズ (0) — 選択肢: ノイズ / グラデーション / 放射
  - 強さ `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - 周波数（1 m あたり） `frequency` (`float`): `0.5`
  - オクターブ数 `octaves` (`int`): `2`
  - 流れる速さ `speed` (`float`): `0.2`
  - シード `seed` (`int`): `0`
  - 終点（Offset から） `end` (`vector3`): `[0, 1, 0]`
  - 半径 `radius` (`float`): `5`
  - 弱まり方（累乗） `falloff` (`float`): `1`

<span id="node-worldfieldpublishattractor"></span>
#### Primitive Field

`WorldFieldPublishAttractor` — 近くのものを押す形の Field を、選んだタグを付けて公開します。他のエフェクトは Collect Libera Fields で読みます。形は点（半径の球）、箱（半分の大きさ。エフェクトの軸に沿います）、カプセル（エフェクトの Y に沿った線分。半分の長さ = 半分の大きさの Y）です。押す強さは芯で「強さ」、芯から「半径」離れると 0 になります。押し方: 「引き寄せ」は中心へ引き、「風」は Direction の向きに吹き、「渦」は Direction を軸に渦を巻きます。時間: 「ずっと」は続き、「一瞬」は Duration 秒だけ、「弱まる」は Duration 秒かけて 0 へ弱まります（エフェクトの開始から数えます）。「エンジンの物理も押す」をオンにすると、範囲内の剛体にも同じ力がかかります（一瞬のものは 1 回の衝撃）。Linger（秒）は押す力を空気に残します。Field が吹いている間は世界で共有する風のグリッド（1 m のセル）を満たし、終わった後は Linger 秒かけて弱まりながら広がります。Collect Libera Fields とエンジン側の Receiver は、その残った力も受けます。Offset は芯をエフェクトの原点から動かします。Shell（m）は、届く範囲のいちばん外側にある、その厚さの帯だけを押します（衝撃波）。Growth（m/秒）は時間とともに半径を広げます（負なら縮めます）。遅延（秒）は Field の開始を遅らせます。例: 爆発は、強さを負にした点で、時間は一瞬、エンジンの物理をオン。収縮してから爆発するには、引き寄せの Field（一瞬 0.5 秒）と、強さ負・Delay 0.5・Growth 20・Shell 1 の Field を重ねます。

- **入力:** 半径 `radius`: `Float`, 強さ `strength`: `Float`, Offset `offset`: `FloatX3`, 半分の大きさ `extent`: `FloatX3`, Shell（m）（0 = 届く範囲のすべて） `shell`: `Float`, Growth（m/秒） `growth`: `Float`, 遅延（秒） `delay`: `Float`, 方向 `direction`: `FloatX3`, Duration（秒） `duration`: `Float`, Linger（秒）（通りすぎた後に空中に残る時間。0 で無効） `linger`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Pull"`
  - 半径 `radius` (`float`): `10`
  - 強さ `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - 形状 `coreShape` (`WorldFieldShape`): 点 (0) — 選択肢: 点 / 箱 / カプセル
  - 半分の大きさ `extent` (`vector3`): `[0.5, 0.5, 0.5]`
  - Shell（m）（0 = 届く範囲のすべて） `shell` (`float`): `0`
  - Growth（m/秒） `growth` (`float`): `0`
  - 遅延（秒） `delay` (`float`): `0`
  - 押し方 `forceMode` (`WorldFieldPush`): 引き寄せ (0) — 選択肢: 引き寄せ / 風 / 渦
  - 方向 `direction` (`vector3`): `[1, 0, 0]`
  - 時間 `timeShape` (`WorldFieldTime`): ずっと (0) — 選択肢: ずっと / 一瞬 / 弱まる
  - Duration（秒） `duration` (`float`): `1`
  - エンジンの物理も押す `physics` (`bool`): `false`
  - Linger（秒）（通りすぎた後に空中に残る時間。0 で無効） `linger` (`float`): `0`

<span id="node-worldfieldscenedepth"></span>
#### Scene Depth

`WorldFieldSceneDepth` — カメラに映っているものの深度です。パーティクルの当たり判定に使います。Spawn や Update の World Field（Inside、Distance、Direction = 表面の法線、Nearest Point = 表面の点）か Field に衝突 で読みます。厚み は表面の裏側のどこまでを内側とみなすかです。当たるのは画面に映っているものだけです。CPU パーティクルでは、Field のいらない「シーンの深度に衝突」を使います。

- **入力:** 定義上の既定ピン: `Float`
- **出力:** 定義上の既定ピン: `Float`
- **使える場所:** World Field
- **エンジンに必要な機能:** Scene Depth との衝突（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Scene"`
  - 厚み `thickness` (`float`): `0.5`

<span id="node-worldfieldsdf"></span>
#### SDF Field

`WorldFieldSdf` — 表面までの符号付き距離です。内側は負で、外向きの法線（方向）と表面上の最も近い点（最近点）も、どこでも読めます。形状：Shapes につないだ SDF Shape の列を、オフセットに置いた Field のローカル空間で使います。焼き込み：形状またはメッシュファイル（OBJ）から「SDF を焼き込み」で作った距離の格子を使います。力のモード — 反発：半径の内で表面から外へ押す。吸着：表面へ引き、表面の外「浮かせる距離」の位置で止める。流れ：表面に沿って流す（流れの向きを表面に沿わせたもの）。なし：押さず、距離・方向・内側を読むためだけに使う。影響度は内側で 1、外では半径で 0 まで下がります。

- **入力:** Shapes `shapes`: `SdfShape`, 半径 `radius`: `Float`, 強さ `strength`: `Float`, Offset `offset`: `FloatX3`, 浮かせる距離（m） `hover`: `Float`, 流れの向き `direction`: `FloatX3`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Surface"`
  - ソース `source` (`WorldFieldSdfSource`): 形状 (0) — 選択肢: 形状 / 焼き込み
  - 力のモード `forceMode` (`WorldFieldSdfForce`): 反発 (0) — 選択肢: 反発 / 吸着 / 流れ / なし
  - 半径 `radius` (`float`): `1`
  - 強さ `strength` (`float`): `1`
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - 浮かせる距離（m） `hover` (`float`): `0`
  - 流れの向き `direction` (`vector3`): `[1, 0, 0]`
  - 焼き込み解像度 `bakeResolution` (`int`): `32`
  - 焼き込むメッシュファイル `bakeMesh` (`string`): `""`
  - ファイルの上 `bakeMeshUp` (`string`): `"+y"`
  - ファイルの正面 `bakeMeshFront` (`string`): `"+z"`
  - 1 単位のメートル `bakeMeshUnit` (`float`): `1.0`
  - 左右を反転 `bakeMeshMirror` (`bool`): `false`

<span id="node-worldfieldsdfshape"></span>
#### SDF Shape

`WorldFieldSdfShape` — SDF Field の形状の 1 つです。球（サイズ X = 半径）、箱（サイズ = 半分の大きさ）、カプセル（X = 半径、Y = Y 方向の半分の長さ）、トーラス（X = 輪の半径、Y = 管の半径、Y 軸まわり）、平面（+Y を向く XZ 平面）、Point Set（Attribute Graph で作った、動かない形：モデル・文字・曲線。「厚み」は、内側のない形に付く厚さ）。Previous で形状をつなぎ、それぞれが前の形状に「演算」で合わさります（最初の形状が表面の始まり）。スムーズ演算は「滑らか」メートルにわたってなめらかにつなぎます。

- **入力:** Previous `previous`: `SdfShape`, 滑らか（m） `smooth`: `Float`, 中心 `center`: `FloatX3`, 回転（度） `rotation`: `FloatX3`, サイズ `size`: `FloatX3`
- **出力:** 形状 `shape`: `SdfShape`
- **使える場所:** World Field、Local Field
- **設定と既定値:**
  - 形状 `primitive` (`WorldFieldSdfPrimitive`): 球 (0) — 選択肢: 球 / 箱 / カプセル / トーラス / 平面 / Point Set
  - 演算 `operation` (`WorldFieldSdfOperation`): 和 (0) — 選択肢: 和 / 差 / 積 / スムーズ和 / スムーズ差 / スムーズ積
  - 滑らか（m） `smooth` (`float`): `0.25`
  - 中心 `center` (`vector3`): `[0, 0, 0]`
  - 回転（度） `rotation` (`vector3`): `[0, 0, 0]`
  - サイズ `size` (`vector3`): `[0.5, 0.5, 0.5]`
  - Point Set `pointSet` (`string`): `""`
  - セル数（0：自動） `cells` (`int`): `0`
  - 厚さ（m） `thickness` (`float`): `0.05`

<span id="node-worldfieldsimulation"></span>
#### Simulation Field

`WorldFieldSimulation` — 自分で動く風です。Offset のまわりの箱（半分の大きさ）をセルに分けた格子で、Source につないだ Field が毎フレーム速度を押します。風は自分の流れに乗って運ばれ、拡散で広がり、減衰の秒数で弱まります（0 で残り続けます）。Fluid はさらに風がたまらないようにするので、押した空気が渦や渦の輪になります。読む側は Velocity と、力 = Velocity × 強さ を受け取ります。1 軸 64 セル、全部で 32768 セルまで。計算は CPU で、GPU パーティクルも同じ格子を読みます。ノードプロパティの「焼き込み」で焼き込み秒数ぶんの格子をノードに保存すると、「焼き込みを再生」でシミュレーションの代わりにそれを再生します（どのエンジンでも同じ結果）。

- **入力:** ソース `source`: `Field`, Offset `offset`: `FloatX3`, 減衰（秒）（0 で残る） `decay`: `Float`, 拡散（0〜1） `diffusion`: `Float`, 強さ `strength`: `Float`
- **出力:** Field `field`: `Field`
- **使える場所:** World Field
- **設定と既定値:**
  - Field 名 `fieldName` (`string`): `"Wind"`
  - ソルバー `solver` (`WorldFieldSolver`): 速度 (0) — 選択肢: 速度 / 流体
  - Offset `offset` (`vector3`): `[0, 0, 0]`
  - 半分の大きさ `extent` (`vector3`): `[4, 4, 4]`
  - セルの大きさ（m） `cell` (`float`): `0.5`
  - 減衰（秒）（0 で残る） `decay` (`float`): `1`
  - 拡散（0〜1） `diffusion` (`float`): `0.1`
  - 強さ `strength` (`float`): `1`
  - 焼き込みを再生 `playBaked` (`bool`): `false`
  - 焼き込み秒数 `bakeSeconds` (`float`): `4`
  - 焼き込みフレームレート `bakeFps` (`float`): `30`
  - 焼き込みをループ `bakeLoop` (`bool`): `false`

### Flow {#family-group-flow}

<span id="node-namedreroutedeclaration"></span>
#### 名前付きルーター宣言

`NamedRerouteDeclaration` — 入力ワイヤーの値を名前付きルーターとして宣言し、離れた場所の参照ノードから配線なしで受け取れるようにします。

- **入力:** In `in`: `Float`
- **出力:** Out `out`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Name `name` (`string`): `"Var"`

<span id="node-namedrerouteusage"></span>
#### 名前付きルーター参照

`NamedRerouteUsage` — 同じグラフ内にある同名の「名前付きルーター宣言」から値を受け取ります。

- **入力:** なし
- **出力:** Out `out`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ
- **設定と既定値:**
  - Name `name` (`string`): `""`

<span id="node-reroute"></span>
#### ルーター

`Reroute` — 値を変えずに配線を中継するコンパクトな経由ノードです。

- **入力:** In `in`: `Float`
- **出力:** Out `out`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、パーティクル直下、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、World Field、Local Field、パーティクルの Constraint、Procedural Texture、Procedural Material、Procedural Model、プレビューの動きのグラフ

### ノイズ {#family-group-noise}

<span id="node-curlnoise"></span>
#### カールノイズ

`CurlNoise` — 渦を巻く 3D のベクトル場です。発散がないので、パーティクルが一か所に溜まりません（3 つの FBM のポテンシャルのカール）。Octaves と Gain にかかわらず長さはだいたい 0.5、成分が 1.2 を超えることはまれなので、ほしい速さを掛けて使います。GPU の curlnoise と同じです。強さ・周波数・流れをまとめたのが ノイズフォース モジュールです。

- **入力:** 位置 `position`: `FloatX3`, シード（整数） `seed`: `Float`, オクターブ数（1〜8） `octaves`: `Float`, 次の層の強さ（0〜1） `gain`: `Float`
- **出力:** 値 `value`: `FloatX3`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - シード（整数） `seed` (`float`): `0`
  - オクターブ数（1〜8） `octaves` (`float`): `3`
  - 次の層の強さ（0〜1） `gain` (`float`): `0.5`

<span id="node-fbm"></span>
#### FBM

`Fbm` — フラクタル ノイズです。グラディエント ノイズを Octaves 枚重ね、1 枚ごとに周波数を 2 倍、強さを Gain 倍にして平均します（-1〜1）。GPU の fbm と同じです。

- **入力:** 位置 `position`: `FloatX3`, シード（整数） `seed`: `Float`, オクターブ数（1〜8） `octaves`: `Float`, 次の層の強さ（0〜1） `gain`: `Float`
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - シード（整数） `seed` (`float`): `0`
  - オクターブ数（1〜8） `octaves` (`float`): `3`
  - 次の層の強さ（0〜1） `gain` (`float`): `0.5`

<span id="node-gradientnoise"></span>
#### グラディエント ノイズ

`GradientNoise` — Position のなめらかな 3D グラディエント ノイズです（-1〜1、整数の位置では 0）。GPU の gradientnoise3d と同じ式・同じハッシュなので、CPU と GPU のパーティクルで同じ値になります。模様の大きさは Position に掛ける数で変えます。

- **入力:** 位置 `position`: `FloatX3`, シード（整数） `seed`: `Float`
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - シード（整数） `seed` (`float`): `0`

<span id="node-turbulence"></span>
#### タービュランス

`Turbulence` — FBM と同じ重ね方で、各層の絶対値を足します（0〜1）。もこもこした、いつも正の値です。GPU の turbulence と同じです。

- **入力:** 位置 `position`: `FloatX3`, シード（整数） `seed`: `Float`, オクターブ数（1〜8） `octaves`: `Float`, 次の層の強さ（0〜1） `gain`: `Float`
- **出力:** 値 `value`: `Float`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、GPU ステージ、CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - 位置 `position` (`vector3`): `[0.0, 0.0, 0.0]`
  - シード（整数） `seed` (`float`): `0`
  - オクターブ数（1〜8） `octaves` (`float`): `3`
  - 次の層の強さ（0〜1） `gain` (`float`): `0.5`

### Point Attributes {#family-group-point-attributes}

<span id="node-pointsetnoise"></span>
#### Point Noise

`PointSetNoise` — 点の位置から作る、なめらかな 3D ノイズです（0〜1）。Procedural Field と同じノイズです。Frequency は 1 m あたりの山の数、Octaves を増やすと細かい模様が足されます。Seed を変えると別の模様になります。Point Attributes カードの中でだけ使えます。

- **入力:** なし
- **出力:** 値（0〜1） `value`: `Float`
- **使える場所:** Point Attributes
- **設定と既定値:**
  - 周波数（1 m あたり） `frequency` (`float`): `1`
  - オクターブ数（1〜8） `octaves` (`int`): `3`
  - シード `seed` (`int`): `0`

<span id="node-pointsetpoint"></span>
#### Point Set Point

`PointSetPoint` — Point Attributes のグラフが今計算している点です。Position、Normal、Color、UV0（U、V）、番号、点の数 Count、Fraction ＝ Index ÷ (Count − 1) が取れます。Point Attributes カードの中でだけ使えます。

- **入力:** なし
- **出力:** 位置 `position`: `FloatX3`, 法線 `normal`: `FloatX3`, 色 `color`: `Color`, U `u`: `Float`, V `v`: `Float`, 番号 `index`: `Float`, Count `count`: `Float`, Fraction (Index ÷ (Count − 1)) `fraction`: `Float`
- **使える場所:** Point Attributes

<span id="node-pointsettexture"></span>
#### Point Texture

`PointSetTexture` — 点の UV の位置にあるテクスチャの色です。Point Set を作るときに 1 回だけ読みます（描画用ではなく、シミュレーションの入力です）。ピンに Procedural Texture をつなぐか、Engine texture でエンジンのテクスチャを選びます（画素はエンジンが送ります）。Color をカードの Color につなぐと点に色がつき、そこで生まれた粒は Read Point Attributes で読めます。色はリニアです。点と点のあいだは混ざるので、細かい絵には細かく分けた元を使います。Point Attributes カードの中でだけ使えます。

- **入力:** Procedural Texture `proceduralTexture`: `ProceduralTexture`
- **出力:** 色 `color`: `Color`
- **使える場所:** Point Attributes
- **設定と既定値:**
  - Engine texture `texture` (`string`): `""`
  - UV `uvSet` (`string`): `"uv0"`
  - 0〜1 の外 `address` (`string`): `"wrap"`

### Point Set {#family-group-point-sets}

<span id="node-pointsetattributes"></span>
#### Point Attributes

`PointSetAttributes` — 小さなグラフで各点の Color を計算します。必要なら Normal も書けます。計算は Point Set を作るときに 1 回だけです。カードの「グラフを編集」から開きます。Point Set Point で点の Position、Normal、Color、U、V、番号、Count、Fraction が、Point Noise で位置のなめらかなノイズ（0〜1）が取れます。結果を Color につなぎます。例: Point Noise → Vector4（R・G・B ＝ ノイズ、A ＝ 1）→ Color で、まだら模様になります。後ろに Point Set Weight を置くと、明るいところだけから出せます。Point Set Weight は、このカードが書いた色を読みます。同じ形から別の向きへ粒を飛ばすときは、向きを Normal につなぎます。点を読む側が、長さ 1 にそろえた向きを受け取ります。描画するモデルは変わりません。何もつながないときや、結果が 0 の点では、元の Normal のままです。Skeletal Mesh ではどちらも基本ポーズで決め、Normal は骨と一緒に回ります。

- **入力:** ソース `value`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute

<span id="node-pointsetbranches"></span>
#### Branches

`PointSetBranches` — 線の上に小さい線を、その上にもっと小さい線を、計算で生やします。雷、ひび、根、木、葉っぱの葉脈に使います。つなぐのは、Procedural Spline、「点の置き方」を「曲線」にした Text、またはもう1枚の Branches です。段数: 何回枝分かれするか。0 なら、来た線を折るだけです。1本の線の枝の数: 「始まる所」から「終わる所」までのあいだに生える本数（0 が線の始まり、1 が終わり）。角度: 線からどれだけ開くか。線のまわりの向き: 1つの面の左右、前の枝から決まった角度ずつ回す、ランダム。長さ: 枝の長さを、生えた線の長さの何倍にするか。「場所ごとの長さ」で、線のどこに生えるかで変えられます。太さ: 枝の属性 Width を、生えた線の何倍にするか。それだけでは見た目は変わりません。折れ: 線の途中の何か所を横へずらすか。「折れの大きさ」は、ずらす幅（線の長さの何倍か）です。「なめらか」にすると、角を作らずに曲げます。引っぱり: 枝を下などの決まった向きへ曲げます。ばらつき: 場所、長さ、角度がどれだけ違うか。シード: 数を変えると別の形になり、同じ数ならいつも同じ形です。種類の数: この Point Set 1つに、違う形をいくつ入れるか。

線は1本ごとに属性を持ちます。Level（来た線が 0）、Width（来た線が 1）、Begin と Span（根元から一番遠い先までの道のりの、どこから始まり、どれだけを占めるか。0 から 1）、Variant（0 から）、Random（0 から 1）です。この線に沿う Geometry Sweep で、Radius の式を Width * 0.05 にすると枝が細くなり、End の式を (Grow - Begin) / Span にすると、Grow が 0 から 1 へ進むあいだに、全体が根元から伸びます。形は書き出しの時に計算します。

- **入力:** 線 `value`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 段数 `levels` (`int`): `2`
  - 1本の線の枝の数 `count` (`int`): `5`
  - 始まる所 `from` (`float`): `0.15`
  - 終わる所 `to` (`float`): `0.95`
  - 角度（度） `angle` (`float`): `35`
  - 線のまわりの向き `around` (`string`): `"random"`
  - 平面 `plane` (`string`): `"upright"`
  - 回す角度（度） `turn` (`float`): `137.5`
  - 長さ `length` (`float`): `0.5`
  - 場所ごとの長さ `lengthCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - 太さ `width` (`float`): `0.6`
  - 折れ `kinks` (`int`): `7`
  - 折れの大きさ `kinkSize` (`float`): `0.08`
  - 来た線も折る `kinkGiven` (`bool`): `true`
  - 滑らか `smooth` (`bool`): `false`
  - 引っぱり `pull` (`vector3`): `[0, 0, 0]`
  - ばらつき `random` (`float`): `0.5`
  - シード `seed` (`int`): `1`
  - 種類の数 `variants` (`int`): `1`

<span id="node-pointsetconstrain"></span>
#### 点の Constraint

`PointSetConstrain` — この Point Set の点の位置を Constraint が持ちます。毎フレーム点は Gravity と、Field で ◇ を選んだときはその Force（点の位置で読み、Field の強さを掛ける）で動き、つながりの長さへ引き戻され、Constraint が直した後の点が Point Set の名前で公開されるので、Topology・Draw などすべての読み手は Constraint が直した後の点を見ます。「伸びのつながり」（任意で「曲げのつながり」）には Source がこの Point Set の ◆ Topology を選びます（例: Source → 点の順 → Topology の出力）。つながりは Topology が前のフレームの終わりに作ったもので、休止長はつながりが最初に現れたときの長さです。Point Attributes の列: InvMass（Float、0 で点をソースの位置に固定、既定 1）、RestScale（Float、その点のつながりの休止長の倍率、既定 1）、Tension（Float、書き込み: 点のつながりがどれだけ伸びているか、0 = 休止）。「切れる伸び率」が 1 より大きいと、休止長 × 「切れる伸び率」を超えたつながりが切れます。同じ並びに Constraint Shape カード（平面、球、箱、最大 8 枚）を置くと、毎回の反復の中で点を押さえます。「衝突の半径」はどの形からもその距離だけ離し、「衝突の摩擦」（0〜1）は形の上の滑りを弱めます。Procedural Model・Engine Mesh・External Points・共有ポイント・固定した点で使えます。パーティクルは Update の Constraint Solver を使います。共有ポイントでは Point Source 1 つが 1 本の鎖で、順番は点の順です。なくなった Point Source の鎖はすぐに消えます。例: Procedural Model（Disk）→ Sort Points → Point Attributes（InvMass）→ 点の Constraint → Point Set Output、点の順 で縁を ◆ Band にし Direct Ribbon で描きます（サンプル DirectRubberBand）。

- **入力:** ソース `value`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 伸びのつながり `stretchTopology` (`string`): `""`
  - 曲げのつながり `bendTopology` (`string`): `""`
  - 重力 `gravity` (`vector3`): `[0, -9.81, 0]`
  - Field `field` (`string`): `""`
  - Field の強さ `fieldStrength` (`float`): `1`
  - テザーのつながり `tetherTopology` (`string`): `""`
  - 反復回数 `iterations` (`int`): `8`
  - サブステップ `substeps` (`int`): `1`
  - 伸びやすさ `compliance` (`float`): `0`
  - 曲げの柔らかさ `bendCompliance` (`float`): `0.001`
  - 減衰 `damping` (`float`): `0.01`
  - テザーの長さ `tetherLength` (`float`): `1`
  - 切れる伸び率 `breakStretch` (`float`): `0`
  - 衝突の半径 `collideRadius` (`float`): `0`
  - 衝突の摩擦 `collideFriction` (`float`): `0`

<span id="node-pointsetconstraintshape"></span>
#### Constraint Shape

`PointSetConstraintShape` — この Point Set の Constraint の点を押さえる形を 1 つ置きます。平面、球、箱から選びます。点の Constraint と同じ並びの中で、その前でも後ろでもかまいません。形ごとにカードを 1 枚置き、最大 8 枚です。形は毎回の反復の中で、つながりのあとに、ソース側からカードの順に働くので、つながりに引かれて点が突き抜けることはありません。2 つの形が食い違うときは最後の形が勝ちます。平面: 点は法線の向く側に残ります。オフセットは法線に沿った距離（m）です。球と箱: 点は外に残り、「内側」をオンにすると中に残ります。箱は軸に沿っています。値は点の空間で、単位は m です。「行列」（任意）は形の置き場所です。位置と回転で動いて回り、拡大縮小で大きさが変わります（球はいちばん大きい値を使います）。行列で動く形は自分の速さで押し、「衝突の摩擦」があれば上に乗ったものを一緒に運びます。この中に置いた「親の行列」「位置・回転・スケール」「行列を作成」「行列の積」からつなぎます。固定した点と、つながりのない点は押さえません。点の Constraint の「衝突の半径」と「衝突の摩擦」は、すべての形に効きます。つながっていないパーティクルを跳ね返すには Collide ノードを使います。例: 布の下に球を置き、「衝突の摩擦」を 0.5 にすると、布が球に掛かったまま残ります。

- **入力:** ソース `value`: `Model`, 行列 `matrix`: `Matrix3x4`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 形状 `shape` (`string`): `"plane"`
  - 法線 `normal` (`vector3`): `[0, 1, 0]`
  - オフセット（m） `offset` (`float`): `0`
  - 中心 `center` (`vector3`): `[0, 0, 0]`
  - 半径（m） `radius` (`float`): `0.5`
  - 半分の大きさ（m） `halfSize` (`vector3`): `[0.5, 0.5, 0.5]`
  - 内側 `inside` (`bool`): `false`

<span id="node-pointsetenginemesh"></span>
#### Engine Mesh

`PointSetEngineMesh` — ゲームエンジンのスタティックメッシュをアセット識別子で指定します（例: Unreal の /Game/Rocks/SM_Rock.SM_Rock）。エンジンは モデル描画 のメッシュと同じように識別子をメッシュに結び付け、エフェクト開始時に頂点と三角形を渡します。Position、Normal、Tangent、UV0、UV1、Color をメートル単位・Libera の軸で持ちます。Unreal と Unity は CPU アクセスのないメッシュをエディタでベイクしたコピーから読み、Godot はメッシュを直接読みます。エディタの表は、接続したエンジンがメッシュを送ると表示されます。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - メッシュアセット `mesh` (`string`): `""`

<span id="node-pointsetenginespline"></span>
#### Engine Spline

`PointSetEngineSpline` — ゲームエンジンのスプラインを、スロットで受け取ります。エフェクトが決めるのはスロットの名前だけで、どのスプラインを入れるかはゲーム側の Libera コンポーネントが決めます（指定がなければ、同じアクターやノードにあるスプラインを順に使います）。Unreal は Spline Component、Unity は Spline Container（com.unity.splines）、Godot は Path3D です。スプラインの最大数の分だけ曲線を確保します。1 本目は Point Set の名前のまま、2 本目からは 名前#1、名前#2 … です。エンジンはスプラインが変わるたびに送り直すので、動くスプラインにも対応します。届くまでは Point Set は空です。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - スロット `slot` (`string`): `"Spline"`
  - スプラインの最大数 `count` (`int`): `1`

<span id="node-pointsetevents"></span>
#### イベントの点

`PointSetEvents` — CPU または GPU のパーティクルシステムのうち、直前のフレームでイベントが起きたパーティクルを、三角形のない Point Set にします（属性は パーティクルの点 と同じで、イベントの瞬間の値です）。イベント: 死亡（Life が尽きた、またはグラフが Life を 0 にした）と イベントを発行（Spawn または Update のイベントを発行ノード）。イベント名: その名前のイベントだけ、または（すべて）。切れたつながり: Constraint が切ったつながり（「切れる伸び率」が 1 より大きいとき）1 本につき 1 点です。元は CPU または GPU のパーティクルシステムか、点の Constraint のある Point Set です。Position = つながりの中央、Normal = 向き、UV0 =（伸びた割合、乱数）、UV1.x = 休止長、PointA と PointB = 両端（パーティクルは生成番号、点はその番号）。水のしぶき: Fluid 3D の水面のうち、すぐそばの水との速さの差が「速さの下限」より大きい場所です。Position = 水面の上、Normal = しずくが飛び出す向き（上向きで、少しだけ水から離れる向き）、UV1 =（速さの差 m/s、下限をどれだけ超えたか 0〜1）、Color = 水の色。水の泡: 水面のうち、まわりの多くの側で水の速さが違う（かき混ぜられている）場所です。Position = 水面の上、Normal × UV1.x = そこの水の速度。「量」は、最大の強さ（下限の 2 倍の速さ）のとき 1 平方メートルから 1 秒に出る点の数です。読めるのは GPU パーティクルだけです。読み手には前のフレームのイベントが見えます（水のしぶきと泡は同じフレーム）。1 システムまたは 1 つの Point Set につき 1 フレーム最大 4096 件で、それを超えた分は捨てて数えます。1 イベントにつき K 個生成するには、Point Set Count（これまでのイベント数）× K を Emission カードの Requested total に足し、Spawn では Point Set Sample（Pick を Vertex、Index = Floor(生成インデックス ÷ K)）で各イベントの値を読みます。GPU パーティクルシステムの Emission で同じようにつなぐと、K 個を CPU を通さずに GPU で生みます（K は 1〜1024 の整数）。例: 打ち上げロケットの死亡を イベントの点「Burst」にすると、消えたロケット 1 つが火花 40 個になります。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - パーティクルシステム `system` (`string`): `""`
  - イベント `events` (`string`): `"death"`
  - イベント名 `eventName` (`string`): `""`
  - 量 `amount` (`float`): `5000`
  - 速さの下限（m/s） `fromSpeed` (`float`): `1.25`

<span id="node-pointsetexternalpoints"></span>
#### External Points

`PointSetExternalPoints` — ゲームが送る任意の点のリストを、スロットで受け取ります（敵の位置、着弾点、経由地など）。ゲーム側の Libera コンポーネントが、変わるたびに点（位置と、必要なら法線・UV・色）を渡します。三角形はないので、Point Set Sample では頂点を選びます。届くまでは Point Set は空です。 受け取り元を「共有名」にすると、登録した共有名（例：SM_Chandelier_A/Candles。グループならそのすべての名前）で世界中の出し手が出した点を、このエフェクトから見た位置で受け取ります。名前の属性と Alive（出ている間は 1、消えた点はしばらく 0）も付きます。そのうち Normal・Velocity・Rotation・Radius は、位置と同じようにゲームの軸と単位から変換され、ほかの名前は送られたまま届きます。1 つのエフェクトですべてのシャンデリアを灯せます。出し手がいなければ空です。受け取り元を「ボーンとソケット」にすると、エフェクトを置いたキャラクターのボーンが点になります。「ボーン」には名前をカンマで並べます（hand_l, hand_r）。最初の名前が点 0 です。finger_* は合う名前すべてを取り、; で次のグループが始まります。線は同じグループの点だけを結びます。配置したエフェクトの側で、スロットに別のリストを指定できます。同じエフェクトで、あるキャラクターは両手を、別のキャラクターは両足を結べます。それぞれの点に Alive（ボーンが見つからない間は 0）、Group（0 から）、Velocity（秒速メートル。キャラクターの移動も含みます）、Rotation（クォータニオン）が付きます。Rotation は、ふだんは基本ポーズからどれだけ回ったかです。「絶対回転」を入れると、ボーンやソケット自身の軸の向きになります。Read Point Attribute で読みます。読むものがなければ、エンジンは計算しません。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **検索でも見つかる語:** `bone`, `socket`, `skeleton`, `joint`, `attach`, `hand`, `ボーン`, `骨`, `ソケット`, `スケルトン`
- **設定と既定値:**
  - 受け取り元 `source` (`string`): `"slot"`
  - 共有名 `shared` (`string`): `""`
  - 最後に見た共有名 `sharedName` (`string`): `""`
  - ライブラリ ID `library` (`string`): `""`
  - ライブラリ `libraryName` (`string`): `""`
  - ライブラリの Point Set `libraryOutput` (`string`): `""`
  - 読み込み `libraryLoad` (`string`): `"hard"`
  - スロット `slot` (`string`): `"Points"`
  - ボーン `bones` (`string`): `""`
  - 絶対回転 `absoluteRotation` (`bool`): `false`

<span id="node-pointsetfile"></span>
#### Point File

`PointSetFile` — OBJ・PLY・glTF・FBX ファイルの点です。モデルにも、スキャンした点群にも使えます。エディタがファイルを一度読み、点をプロジェクトの中に保存します。ゲームにも別の PC にも元のファイルは要りません。モデルは面も持つので、Surface を使うと粒が面積に応じて広がります。点群は点だけです。点の数を決めて、表面や内側に均等に散らすこともできます。Position、Normal、UV0、Color をファイルから読みます。OBJ と PLY には、上の向きと 1 単位の長さが書かれていません。ファイルの上、ファイルの正面、1 単位のメートルを確かめてください。設定を変えるとファイルを読み直します。例: Point File「statue.ply」→ Point Set Output「Statue」として、Statue からほこりを出します。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - ファイル `file` (`string`): `""`
  - ファイルの上 `up` (`string`): `"+y"`
  - ファイルの正面 `front` (`string`): `"+z"`
  - 1 単位のメートル `metresPerUnit` (`float`): `1.0`
  - 左右を反転 `mirror` (`bool`): `false`
  - 原点 `origin` (`string`): `"file"`
  - 点の上限（点群） `mostPoints` (`int`): `100000`
  - 点 `pointsFrom` (`string`): `"vertices"`
  - 数（散らすとき） `count` (`int`): `10000`
  - シード（散らすとき） `seed` (`int`): `0`
  - 保存されたら読み直す `readOnSave` (`bool`): `false`

<span id="node-pointsetgrid"></span>
#### Point Grid

`PointSetGrid` — 点を列・行・段に並べた格子です。原点が中心で、となりの点との距離は「間隔」（メートル）です。「床」では行が +Z へ進み、段は上へ重なります。「壁」では行が上から下へ進み、段は +Z を向いて見る人から遠ざかる方へ重なります。番号は行に沿って進み、次の行、次の段へと続きます。Read Point Attribute で、粒ごとの Column（列）、Row（行）、Layer（段）が 0 からの番号で読めます。UV0 は、行に沿って 0 から 1、最初の行から最後の行へ 0 から 1 です。点は 65,536 個までです。点 1 つに粒 1 つを出すには、Point Set Count をバーストにつなぎます。例：Point Grid（14 列、10 行）→ Point Set Output「Cloth」。Spawn で Point Set Sample「Cloth」の Index にパーティクル ID をつなぐと、粒ごとの位置になります。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **検索でも見つかる語:** `rows`, `columns`, `array`, `lattice`, `格子`, `グリッド`, `整列`, `列`, `行`
- **設定と既定値:**
  - 列 `columns` (`int`): `10`
  - 行 `rows` (`int`): `10`
  - 段 `layers` (`int`): `1`
  - 間隔 `spacing` (`float`): `0.2`
  - 置き方 `stands` (`string`): `"floor"`

<span id="node-pointsetjoinlines"></span>
#### Join Lines

`PointSetJoinLines` — 最大8枚のカードの線を、1つの Point Set にまとめます。つなげるのは Procedural Spline、「点」を「曲線」にした Text、Branches です。線はつながらず、閉じた線も開いた線も、幅や値もそのままです。何本かの線を1枚のカードに一緒に渡すときに使います。たとえば Fill の外側の輪と穴、1つの Sweep や「線までの距離」で描く何本かの線です。

- **入力:** 線 1 `lines1`: `Model`, 線 2 `lines2`: `Model`, 線 3 `lines3`: `Model`, 線 4 `lines4`: `Model`, 線 5 `lines5`: `Model`, 線 6 `lines6`: `Model`, 線 7 `lines7`: `Model`, 線 8 `lines8`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute

<span id="node-pointsetoutput"></span>
#### Point Set Output

`PointSetOutput` — Point Set に名前を付けます。中身は、つないだソース（Procedural Model、Procedural Spline、Engine Mesh、Skeletal Mesh、パーティクルの点、Topology Points）の点と属性です。Effect Graph の Point Set Sample が、この名前で点を選びます。例: Procedural Model（球）→ Point Set Output「Body」。ダブルクリックすると、点と三角形を表と 3D ビューで確認できます。Procedural Spline なら通る点とセグメントが表示され、そこで編集できます。「1 点にまとめる距離」（0 = 使わない）は、これより近い点を 1 つと数えます。箱の点は 24 個ではなく 8 個になります。

- **入力:** ソース `model`: `Model`
- **出力:** 定義上の既定ピン: `PointSetOutput`
- **使える場所:** Attribute
- **設定と既定値:**
  - Point Set 名 `name` (`string`): `"Mesh"`
  - 1 点にまとめる距離 `mergeDistance` (`float`): `0`
  - 固定した点を使う `useFrozen` (`bool`): `false`

<span id="node-pointsetparticles"></span>
#### パーティクルの点

`PointSetParticles` — このエフェクトの CPU または GPU パーティクルシステムの生きているパーティクルを、三角形のない Point Set にします。Position、Normal（進む向き）、Color、UV0（年齢 0〜1 と、パーティクルの乱数）、UV1（大きさ）を持ちます。読む側には 1 フレーム前のパーティクルが見えます。GPU のシステムは GPU 上で公開します（スロット順、最大 65536 個）。GPU パーティクルはそのまま読み、CPU の読み手は GPU の読み戻しで 2〜3 フレーム遅れて読みます。Point Set Weight と Point Attributes は使えません。例：パーティクルの点「Sparks」→ Point Set Output「Trail」で、Trail から煙を出します。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - パーティクルシステム `system` (`string`): `""`

<span id="node-pointsetproceduralspline"></span>
#### Procedural Spline

`PointSetProceduralSpline` — ここで編集する曲線です。エンジンがなくても使えます。Catmull-Rom はすべての点を通り、Bezier はそれぞれの通る点の Arrive / Leave のハンドルを使います。Points は通る点、Primitives はセグメントです。セグメントは長さで選ばれるので、Point Set Sample（Surface）を使うと曲線に沿って均等に粒が並びます。位置（Location）で Position、Normal、Tangent を読むと、曲線上の点と向きが得られます。UV0 は（曲線全体での u、セグメント内の u）、UV1 は（始点からの長さ、ロール）です。通る点は Point Set Output をダブルクリックして編集します。表に値を入力したり、3D ビューで通る点やハンドルをドラッグしたり、通る点を追加・削除したりできます。Knots は {position, arrive, leave, up, roll, scale} の JSON の配列で、必要なのは position だけです。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 曲線 `curveType` (`string`): `"catmullRom"`
  - 閉じる `closed` (`bool`): `false`
  - 通る点 `knots` (`string`): `"[{\"position\":[-2,0,0]},{\"position\":[-0.7,0.8,0]},{\"position\":[0.7,-0.8,0]},{\"position\":[2,0,0]}]"`

<span id="node-pointsetskeletalmesh"></span>
#### Skeletal Mesh

`PointSetSkeletalMesh` — アニメーションに追従するゲームエンジンのスケルタルメッシュです（GPU / CPU パーティクルの両方から同じように読めます）。エンジンは Engine Mesh と同じように識別子を解決し、リファレンスポーズと各頂点の 4 本のボーンウェイトを最初に一度、ボーンのポーズを毎ステップ前に渡します。読むたびに触れた頂点をスキニングするので、サンプルしたパーティクルはアニメーションに乗ります。面積によるサンプリングはリファレンスポーズの面積を使います。Unreal はエフェクトのオーナーの Skeletal Mesh Component、Unity はエフェクトのオブジェクトか子の Skinned Mesh Renderer、Godot はメッシュがバインドされた Skeleton 付き MeshInstance3D を読みます。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - スケルタルメッシュ アセット `mesh` (`string`): `""`

<span id="node-pointsetsort"></span>
#### Sort Points

`PointSetSort` — 点の順番を決め、ストリップに分けます。順番どおりにつなぐ Topology（点の順）で使います。並べ方: ソースが作った順のまま、軸に沿って、Center を通る軸のまわりの角度（軸の先から見て反時計回り）、Center からの距離、属性の値。同じ値の点は元の順を保ちます。ストリップ分け: 1 本、並べた点を Parts 等分、属性のチャンネルを ストリップの刻み で丸めた値ごとに 1 本（たとえば Disk の UV0.y で、輪 1 つずつ）。点そのものがセット内で並び替わるので、ほかの読み手（Index 指定や GPU パーティクル）も新しい順で読みます。スプラインはもともと曲線に沿った順なので並べ替えできません。例: Procedural Model（Disk）→ Sort Points（軸のまわりの角度・Y）→ Point Set Output とし、World Topology の 点の順 で縁を輪につなぎます。

- **入力:** ソース `value`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 並べ方 `sortBy` (`string`): `"angle"`
  - 軸 `axis` (`string`): `"y"`
  - 中心 `center` (`vector3`): `[0, 0, 0]`
  - 属性 `attribute` (`string`): `"UV0"`
  - チャンネル `lane` (`string`): `"x"`
  - 降順 `descending` (`bool`): `false`
  - ストリップ分け `strips` (`string`): `"one"`
  - 分割数 `parts` (`int`): `2`
  - ストリップの属性 `stripAttribute` (`string`): `"UV0"`
  - ストリップのチャンネル `stripLane` (`string`): `"y"`
  - ストリップの刻み `stripStep` (`float`): `0.1`

<span id="node-pointsettext"></span>
#### Text

`PointSetText` — 文字を点にして、粒で言葉を作ります。追加すると文字とフォントをきくダイアログが開きます。「文字を編集」で同じダイアログをまた開けます。カードは文字の形を曲線で持つので、あとでこのプロジェクトにもゲームにもフォントは要りません。「点」は輪郭、内側、その両方から選び、「間隔」は点と点の距離です。「曲線」を選ぶと、点の代わりに輪郭の線そのものになります。輪郭 1 つが閉じた曲線 1 本で、Sample Curve と Follow Curve が「曲線の番号」で選びます。このときは文字の属性はありません。文字は原点のまわりに立ち、+Z の方を見て読めます。Read Point Attributes で、粒ごとに Letter、Line、LetterPlace、LetterCenter、Outline、Along を読めます。点と同じ数の粒を出すには、Point Set Count を Burst につなぎます。ツールからは text、font（フォント名、フォントのファイル、または空でエディターのフォント）、secondFont、weight を直接設定でき、文字の形もいっしょに変わります。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 文字 `text` (`string`): `"LIBERA"`
  - サイズ `size` (`float`): `1`
  - 字間 `letterSpacing` (`float`): `0`
  - 行間 `lineSpacing` (`float`): `1.2`
  - そろえ `align` (`string`): `"center"`
  - 点 `points` (`string`): `"both"`
  - 間隔 `spacing` (`float`): `0.03`

<span id="node-pointsettopology"></span>
#### Topology Points

`PointSetTopology` — Topology グラフの Topology の線を Point Set にします。各ストリップの点が点になり（Position、Color、線に沿った Tangent、UV0 = (ストリップ上の位置 0〜1, ストリップ番号)、UV1 = (幅, ストリップ番号)）、各線分がプリミティブになるので、Surface サンプリングで線に沿って均等にパーティクルを出せます。Topology の Source には CPU / GPU のパーティクル、記憶する Field、別の Point Set を使えます。読む側には 1 フレーム前の線が見えます。GPU パーティクルの Topology は GPU 上で公開します（最大 65536 点）。GPU パーティクルはそのまま読み、CPU の読み手は GPU の読み戻しで 2〜3 フレーム遅れて読みます。例: Point Set「Shell」→ Topology Source「Shell」→ Spatial → Topology の出力「Web」、Topology Points「Web」→ Point Set Output「Web Lines」、そして Web Lines から火花を出す。

- **入力:** 定義上の既定ピン: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - Topology `topology` (`string`): `""`

<span id="node-pointsetweight"></span>
#### Point Set Weight

`PointSetWeight` — 点ごとに選ばれやすさを変えます。各点の重みは、選んだ属性のチャンネルを Low で 0、High で 1 に変換した値です。三角形の重みは、面積 × 3 つの角の重みの平均です。Low と High を同じ値にするとマスクになり、その値以上の点だけから出ます。例: Procedural Model → Point Set Weight（色・R・0.5・0.5）→ Point Set Output で、赤い部分だけから出ます。すべての重みが 0 のときは、重みなしと同じに選びます。Skeletal Mesh では基本ポーズの値で重みを決めます。 ボーン（Skeletal Mesh のみ）: 指定したボーンへのスキンウェイトが重みになります。たとえば Hand_L* で、キャラクターの一部分から出せます。 セクション（マテリアルスロットを持つメッシュ）: 指定したセクションの三角形の重みが 1、それ以外が 0 になります。たとえばヘルメットのバイザーだけから出せます（Visor、または 2 番目のセクションなら #1）。番号で拾うときは、選んだ部分だけを順に数えます。

- **入力:** ソース `value`: `Model`
- **出力:** 点 `points`: `Model`
- **使える場所:** Attribute
- **設定と既定値:**
  - 属性 `attribute` (`string`): `"Color"`
  - チャンネル `lane` (`string`): `"x"`
  - ボーン（カンマ区切り。名前* で前方一致） `bones` (`string`): `""`
  - セクション（カンマ区切り。名前* で前方一致、#0 で番号） `sections` (`string`): `""`
  - Low（重み 0） `low` (`float`): `0`
  - High（重み 1） `high` (`float`): `1`

### プレビュー {#family-group-preview}

<span id="node-previewcopy"></span>
#### Preview Copy

`PreviewCopy` — 動きのグラフが今計算しているコピーです。番号、コピーの数、タイムラインが最初に戻った回数、コピーとループごとに違うシードを出します。

- **入力:** なし
- **出力:** 番号 `index`: `Float`, 数 `count`: `Float`, ループ `loop`: `Float`, シード `seed`: `Float`
- **使える場所:** プレビューの動きのグラフ

### Procedural {#family-group-procedural}

<span id="node-geometryarray"></span>
#### 並べる

`GeometryArray` — 直線または円形にメッシュを複数複製して並べます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 回数 `count` (`int`): `1`
  - 円形に並べる `radial` (`bool`): `false`
  - 移動 X `translateX` (`float`): `0`
  - 移動 Y `translateY` (`float`): `0`
  - 移動 Z `translateZ` (`float`): `0`
  - 回転 X `rotateX` (`float`): `0`
  - 回転 Y `rotateY` (`float`): `0`
  - 回転 Z `rotateZ` (`float`): `0`
  - 拡大 X `scaleX` (`float`): `1`
  - 拡大 Y `scaleY` (`float`): `1`
  - 拡大 Z `scaleZ` (`float`): `1`
  - 半径 `radius` (`float`): `0`
  - 開き角度 `sweep` (`float`): `0`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrybend"></span>
#### 曲げる

`GeometryBend` — 指定軸に沿ってメッシュを滑らかに曲げます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 角度（度） `angle` (`float`): `0`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrycopytopoints"></span>
#### 点にコピー

`GeometryCopyToPoints` — 別のジオメトリの各点に、ジオメトリのコピーを1つずつ置きます。

- **入力:** ジオメトリ `geometry`: `Geometry`, 点 `points`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 点の元 `pointsFrom` (`string`): `"geometry"`
  - Point Set `pointSet` (`string`): `""`
  - 法線に沿って立てる `align` (`bool`): `true`
  - スケール（から） `scaleFrom` (`float`): `1`
  - スケール（まで） `scaleTo` (`float`): `1`
  - 回転（から・度） `rotationFrom` (`vector3`): `[0, 0, 0]`
  - 回転（まで・度） `rotationTo` (`vector3`): `[0, 0, 0]`
  - シード `seed` (`int`): `1`

<span id="node-geometryfill"></span>
#### 塗りつぶし

`GeometryFill` — Point Setの閉じた線の内側に、平らな面を張ります。穴も開けられます。厚みは「厚みをつける」で付けます。

- **入力:** なし
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 線 `pointSet` (`string`): `""`
  - 穴 `holes` (`string`): `"byDirection"`
  - 精度 `precision` (`float`): `0.002`
  - 内側にも点を置く `innerPoints` (`bool`): `false`
  - 点の間隔 `distance` (`float`): `0.05`
  - 面を裏返す `flipped` (`bool`): `false`

<span id="node-geometryinflate"></span>
#### 膨らませる

`GeometryInflate` — 法線方向に頂点を押し出して膨らませます（負値で収縮）。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 距離 `distance` (`float`): `0`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrykeeppart"></span>
#### 選んだところを残す

`GeometryKeepPart` — 選んだところの三角形だけを残し、ほかを消します。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 選んだところ以外 `rest` (`bool`): `false`

<span id="node-geometrymerge"></span>
#### 結合

`GeometryMerge` — 最大8つのジオメトリを1つのモデルにまとめます。ピボットは最初のものを使います。

- **入力:** ジオメトリ 1 `geometry1`: `Geometry`, ジオメトリ 2 `geometry2`: `Geometry`, ジオメトリ 3 `geometry3`: `Geometry`, ジオメトリ 4 `geometry4`: `Geometry`, ジオメトリ 5 `geometry5`: `Geometry`, ジオメトリ 6 `geometry6`: `Geometry`, ジオメトリ 7 `geometry7`: `Geometry`, ジオメトリ 8 `geometry8`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model

<span id="node-geometrymirror"></span>
#### ミラー

`GeometryMirror` — 指定軸を基準にメッシュを反転コピーします。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 元の形も残す `keepOriginal` (`bool`): `true`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrynoise"></span>
#### ゆらぎ

`GeometryNoise` — 頂点位置にランダムなゆらぎ（ノイズ変位）を加えます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - オクターブ数（1〜8） `count` (`int`): `1`
  - シード `seed` (`int`): `1`
  - 振幅 `amplitude` (`float`): `0.1`
  - 周波数 `frequency` (`float`): `2`
  - 位相 `phase` (`float`): `0`
  - 速度 `speed` (`float`): `1`
  - 粗さ `roughness` (`float`): `0.5`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrypart"></span>
#### 一部を選ぶ

`GeometryPart` — 一部を選びます。この後のステップは、次の「一部を選ぶ」まで、選んだところだけを変えます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 選び方 `by` (`string`): `"box"`
  - 中心 `center` (`vector3`): `[0, 0.5, 0]`
  - サイズ `size` (`vector3`): `[10, 1, 10]`
  - 方向 `direction` (`vector3`): `[0, 1, 0]`
  - 角度 `angle` (`float`): `45`
  - UV の始め `uvFrom` (`vector2`): `[0, 0]`
  - UV の終わり `uvTo` (`vector2`): `[1, 0.5]`
  - 最初の番号 `first` (`int`): `0`
  - 選ぶ枚数 `run` (`int`): `1`
  - 何枚ごとに `every` (`int`): `2`
  - 選んだところ以外 `rest` (`bool`): `false`

<span id="node-geometrypointset"></span>
#### Point Set

`GeometryPointSet` — Point Set の三角形から始めます。たとえば、Attribute Graph にある読み込んだモデルです。

- **入力:** なし
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - Point Set `pointSet` (`string`): `""`

<span id="node-geometryresult"></span>
#### 結果

`GeometryResult` — 完成したモデルです。ジオメトリをつなぎます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** なし
- **使える場所:** Procedural Model

<span id="node-geometryrevolve"></span>
#### 回転体

`GeometryRevolve` — 輪郭の線を上向きの軸のまわりに回し、1枚の面を作ります。衝撃波の輪・ドーム・シールド・つぼなどに使います。

- **入力:** なし
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 輪郭 `path` (`string`): `"upright"`
  - Point Set `pointSet` (`string`): `""`
  - 高さ `height` (`float`): `1`
  - 内側の半径 `innerRadius` (`float`): `0.5`
  - 外側の半径 `outerRadius` (`float`): `1`
  - 半径か高さ `radiusOrHeight` (`float`): `0.5`
  - 輪郭に沿った半径か高さ `radiusCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - 輪郭の分割数 `segments` (`int`): `32`
  - まわりの分割数 `sides` (`int`): `32`
  - 角度（度） `sweepDegrees` (`float`): `360`
  - 端を閉じる `capped` (`bool`): `false`
  - 面を裏返す `flipped` (`bool`): `false`
  - ねじり（度） `twist` (`float`): `0`
  - 輪郭に沿ったねじり `twistCurve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - 始まり `start` (`float`): `0`
  - 終わり `end` (`float`): `1`
  - 輪郭方向の模様 `textureV` (`string`): `"stretch"`
  - くり返し1回の長さ（m） `tileLength` (`float`): `1`

<span id="node-geometryround"></span>
#### 丸める

`GeometryRound` — 頂点を球面方向に寄せて形状を丸めます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 混合率 `blend` (`float`): `0.5`
  - 半径 `radius` (`float`): `0.5`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometryshape"></span>
#### 基本形状

`GeometryShape` — 基本メッシュの形状・分割数・サイズ・ピボットを設定します。平面（Plane）は X と Y の向きに立っています。床にするには、X 軸まわりに 90 度回します。均等な球と均等な半球は、点が均等に並び、同じ位置の点は 1 つだけです。使うのは U 分割数だけです。テクスチャは真上から見た向きで貼られます。角の丸い箱では、U 分割数が面の平らな部分、V 分割数が丸い辺の半分ずつの分割です。「管の半径」は角の半径で、いちばん短い辺に対する割合です（0.5 でいちばん丸くなります）。

- **入力:** なし
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 基本形状 `shape` (`string`): `"Plane"`
  - U 分割数 `segmentsU` (`int`): `32`
  - V 分割数 `segmentsV` (`int`): `8`
  - サイズ `size` (`vector3`): `[1, 1, 1]`
  - 内径の比率 `innerRadius` (`float`): `0.6`
  - 開き角度 `sweepDegrees` (`float`): `360`
  - 巻き数 `turns` (`float`): `2`
  - 管の半径 `tubeRadius` (`float`): `0.1`
  - 端を閉じる `capped` (`bool`): `true`
  - ピボット `pivotMode` (`string`): `"Center"`
  - ピボットの位置 `pivot` (`vector3`): `[0, 0, 0]`
  - 元形状の頂点番号 `pivotVertex` (`int`): `0`

<span id="node-geometrysolidify"></span>
#### 厚みをつける

`GeometrySolidify` — 面に厚みを付けて立体化します。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 厚み `thickness` (`float`): `0.05`
  - 内外の配分 `offset` (`float`): `0`
  - なめらかにする角度（度）（ふちの曲がりがこの角度までなら側面をなめらかにし、それより大きければ角を立てます。0 なら、すべての角が立ちます。） `smoothBelow` (`int`): `30`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrysubdivide"></span>
#### 細かくする

`GeometrySubdivide` — ポリゴンを細分化して滑らかな変形に備えます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 回数 `count` (`int`): `1`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrysweep"></span>
#### スイープ

`GeometrySweep` — 断面を道すじに沿って動かし、1枚の面を作ります。竜巻・触手・管・平たい帯などに使います。

- **入力:** なし
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 道すじ `path` (`string`): `"line"`
  - Point Set `pointSet` (`string`): `""`
  - 長さ（高さ） `length` (`float`): `1`
  - 道すじの半径 `pathRadius` (`float`): `0.5`
  - 終わりの半径 `pathRadiusTo` (`float`): `0.5`
  - 巻き数 `turns` (`float`): `2`
  - 道すじの分割数 `segments` (`int`): `32`
  - 断面 `section` (`string`): `"round"`
  - 断面の分割数 `sides` (`int`): `12`
  - 断面の開き角度 `sweepDegrees` (`float`): `360`
  - 端を閉じる `capped` (`bool`): `false`
  - 半径 `radius` (`float`): `0.1`
  - 道すじに沿った半径 `radiusCurve` (`curve`): `[{"time": 0, "value": 1, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - ねじり（度） `twist` (`float`): `0`
  - 道すじに沿ったねじり `twistCurve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - 始まり `start` (`float`): `0`
  - 終わり `end` (`float`): `1`
  - 道すじ方向の模様 `textureV` (`string`): `"stretch"`
  - くり返し1回の長さ（m） `tileLength` (`float`): `1`

<span id="node-geometryswirl"></span>
#### 渦巻き

`GeometrySwirl` — 中心からの距離に応じて渦を巻くように回転させます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 角度（度） `angle` (`float`): `0`
  - 半径 `radius` (`float`): `0`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrytaper"></span>
#### 先細り

`GeometryTaper` — 先端に向かって太さ・スケールを先細り（または拡大）させます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 先端の倍率 `endScale` (`float`): `1`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrytransform"></span>
#### 移動・回転・拡大

`GeometryTransform` — メッシュ全体を平行移動・回転・拡大縮小します。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 移動 X `translateX` (`float`): `0`
  - 移動 Y `translateY` (`float`): `0`
  - 移動 Z `translateZ` (`float`): `0`
  - 回転 X `rotateX` (`float`): `0`
  - 回転 Y `rotateY` (`float`): `0`
  - 回転 Z `rotateZ` (`float`): `0`
  - 拡大 X `scaleX` (`float`): `1`
  - 拡大 Y `scaleY` (`float`): `1`
  - 拡大 Z `scaleZ` (`float`): `1`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrytwist"></span>
#### ねじる

`GeometryTwist` — 指定軸の周りに頂点をねじって螺旋状の変形を加えます。速度（毎秒の角度）を入れると、ねじれが軸に沿って流れます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 角度（度） `angle` (`float`): `0`
  - 速度 `speed` (`float`): `0`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-geometrywave"></span>
#### 波うち

`GeometryWave` — 正弦波で頂点を波打たせます。

- **入力:** ジオメトリ `geometry`: `Geometry`
- **出力:** ジオメトリ `value`: `Geometry`
- **使える場所:** Procedural Model
- **設定と既定値:**
  - 有効 `enabled` (`bool`): `true`
  - 値のアニメーションを許可 `animated` (`bool`): `false`
  - 軸 `axis` (`string`): `"Y"`
  - 振幅 `amplitude` (`float`): `0.1`
  - 周波数 `frequency` (`float`): `2`
  - 位相 `phase` (`float`): `0`
  - 速度 `speed` (`float`): `1`
  - モディファイヤーの中心を指定 `customPivot` (`bool`): `false`
  - 中心 X `centerX` (`float`): `0`
  - 中心 Y `centerY` (`float`): `0`
  - 中心 Z `centerZ` (`float`): `0`

<span id="node-imageabs"></span>
#### 絶対値

`ImageAbs` — 符号を取ります。-0.3 は 0.3 になります。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imageadd"></span>
#### 加算

`ImageAdd` — 2 つの入力を加算します（A + B）。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagealphamask"></span>
#### アルファマスク

`ImageAlphaMask` — RGB の色に別のアルファマスクを適用します。

- **入力:** 入力 A `color`: `Color`, 入力 B `mask`: `Float`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagebreak"></span>
#### Vector4 分解

`ImageBreak` — チャンネルを 1 つずつ、別のピンに出します。どの色にも同じ値が入ります。

- **入力:** Value `a`: `FloatX4`
- **出力:** X `value`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **検索でも見つかる語:** `Split`

<span id="node-imagecamerafade"></span>
#### カメラフェード

`ImageCameraFade` — カメラからフェードの開始より近いと 0、フェードの長さをかけて 1 になります。アルファに掛けると、カメラにぶつかる前に粒が消えます。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - フェードの開始 (m) `fadeStart` (`float`): `0.2`
  - フェードの長さ (m) `fadeLength` (`float`): `0.5`

<span id="node-imagechannel"></span>
#### チャンネル分解（Scalar）

`ImageChannel` — RGBA から指定チャンネル（R/G/B/A）を取り出します。

- **入力:** 入力 A `a`: `FloatX4`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 取り出す成分 `channel` (`int`): `0`

<span id="node-imagechecker"></span>
#### 市松模様

`ImageChecker` — 格子状（市松模様）のパターンを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 繰り返し U `repeatU` (`float`): `8`
  - 繰り返し V `repeatV` (`float`): `8`

<span id="node-imageclamp"></span>
#### Clamp

`ImageClamp` — すべてのチャンネルを Min と Max の間に収めます。

- **入力:** Value `a`: `FloatX4`, Min `b`: `FloatX4`, Max `c`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - Min `b` (`float`): `0.0`
  - Max `c` (`float`): `1.0`

<span id="node-imagecolorramp"></span>
#### 色のグラデーション

`ImageColorRamp` — グレースケール値に色のグラデーションを割り当てます。

- **入力:** 入力 A `a`: `Float`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - キー `keys` (`colorKeys`): `[]`
  - 開始色 赤 `startRed` (`float`): `0`
  - 開始色 緑 `startGreen` (`float`): `0`
  - 開始色 青 `startBlue` (`float`): `0`
  - 開始色 アルファ `startAlpha` (`float`): `0`
  - 終了色 赤 `endRed` (`float`): `1`
  - 終了色 緑 `endGreen` (`float`): `1`
  - 終了色 青 `endBlue` (`float`): `1`
  - 終了色 アルファ `endAlpha` (`float`): `1`
  - 下限 `lower` (`float`): `0`
  - 上限 `upper` (`float`): `1`

<span id="node-imagecomposevector2"></span>
#### Vector2 を合成

`ImageComposeVector2` — 2 つの数値から Vector2 を組み立てます。

- **入力:** X（U） `x`: `Float`, Y（V） `y`: `Float`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagecomposevector3"></span>
#### Vector3 を合成

`ImageComposeVector3` — 3 つの数値から Vector3 を組み立てます。

- **入力:** X（U） `x`: `Float`, Y（V） `y`: `Float`, Z（B） `z`: `Float`
- **出力:** 値 `value`: `FloatX3`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagecomposevector4"></span>
#### Vector4 を合成

`ImageComposeVector4` — 4 つの数値から Vector4 を組み立てます。

- **入力:** X（U） `x`: `Float`, Y（V） `y`: `Float`, Z（B） `z`: `Float`, W（A） `w`: `Float`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imageconstant"></span>
#### 定数

`ImageConstant` — 固定の色・数値を生成します。

- **入力:** なし
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 赤 `red` (`float`): `1`
  - 緑 `green` (`float`): `1`
  - 青 `blue` (`float`): `1`
  - アルファ `alpha` (`float`): `1`

<span id="node-imagecos"></span>
#### Cos

`ImageCos` — ラジアンの角度の余弦です。1 から -1 の波で、6.283 ごとにくり返します。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagecross"></span>
#### CrossVector3

`ImageCross` — 2 つの向きの両方に直角な向きを、X、Y、Z から求めます。W は 1 です。65,504 を超える積は制限されます。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `FloatX3`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagecurlnoise"></span>
#### カールノイズ

`ImageCurlNoise` — たまらずに渦を巻く流れを、赤（横）と緑（縦）で返します。0.5 では動きません。ディスプレイスのマップにつなぎ、「マップの読み方」を「ベクトル」にします。つなぎ目なく並びます。

- **入力:** UV `uv`: `FloatX2`, シード `extraSeed`: `Float`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - スケール `scaleU` (`int`): `4`
  - 引き伸ばし `stretch` (`bool`): `false`
  - 縦のスケール `scaleV` (`int`): `4`
  - オクターブ数 `octaves` (`int`): `4`
  - 次の層の強さ `gain` (`float`): `0.5`
  - シード `seed` (`int`): `1`
  - 横に流れる回数 `turnsU` (`int`): `0`
  - 縦に流れる回数 `turnsV` (`int`): `0`
  - スクロールの秒数 `seconds` (`float`): `10`

<span id="node-imagecurve"></span>
#### カーブ

`ImageCurve` — 描いたカーブに各チャンネルを通します。入力は 0 から 1 です。0 より小さい値と 1 より大きい値の結果は「0〜1 の外」で決めます。その端の値のままか、カーブの繰り返しです。

- **入力:** 入力（0〜1。外の値は「0〜1 の外」で決まる） `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - カーブ `curve` (`curve`): `[{"time": 0, "value": 0, "interpolation": "linear"}, {"time": 1, "value": 1, "interpolation": "linear"}]`
  - 0〜1 の外 `outside` (`string`): `"hold"`

<span id="node-imagedepthfade"></span>
#### 深度フェード（ソフトパーティクル）

`ImageDepthFade` — ピクセルのすぐ後ろにシーンがある所で 0、フェードの距離で 1 になります。アルファに掛けると、煙が地面と交わる線がぼけます。シーンの深度を読めないエンジンでは 1 です。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material
- **エンジンに必要な機能:** ソフトパーティクル（Depth Fade）（[レンダラーごとの表](engine-differences.md#renderers)）
- **設定と既定値:**
  - フェードの距離 (m) `fadeDistance` (`float`): `0.5`

<span id="node-imagedisplace"></span>
#### ディスプレイス

`ImageDisplace` — 画像を、別の画像（マップ）でずらします。マップの 0.5 の場所は動きません。画像をつながないと、ずらした UV を返します。

- **入力:** 画像 `picture`: `FloatX4`, マップ `map`: `FloatX4`, マスク `mask`: `Float`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 強さ `strength` (`float`): `0.1`
  - マップの読み方 `readMapAs` (`string`): `"amount"`
  - 向き（度） `direction` (`float`): `0`

<span id="node-imagedistancetolines"></span>
#### 線までの距離

`ImageDistanceToLines` — 線の縁までの距離を出します。縁で 0、内側がプラス、外側がマイナスで、単位は絵の幅です。芯、縁取り、インクの線、まわりの光は、どれもこの 1 つの数の帯です（色のグラデーションなどで色にします）。ストリップは点の並びで、点ごとに位置、幅、光の落ち方（外側で距離がどれだけ速く増えるか）があります。4 つの組まで、それぞれの距離が出ます。計算はテクスチャを作るときだけで、描くときはテクスチャの読み出し 1 回です。このテクスチャは変わらないままにしてください。時間やつないだ値がなければ、計算は 1 回だけで、再生中の全エフェクトが共有します。動き、色、フェードは、それを読むマテリアルで付けます。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 距離 `value`: `Float`, 組 1 の距離 `distance1`: `Float`, 組 2 の距離 `distance2`: `Float`, 組 3 の距離 `distance3`: `Float`, 4 つの距離 `all`: `FloatX4`
- **使える場所:** Procedural Texture
- **設定と既定値:**
  - 線の元 `linesFrom` (`string`): `"drawn"`
  - Point Set `pointSet` (`string`): `""`
  - 見る向き `seenFrom` (`string`): `"front"`
  - 余白 `margin` (`float`): `0.15`
  - 幅 `width` (`float`): `0.01`
  - ストリップ `strips` (`lineStrips`): `[{"points": [[0.3, 0.05, 0.06], [0.56, 0.42, 0.045], [0.42, 0.5, 0.04], [0.66, 0.95, 0]]}]`
  - 角 `corners` (`string`): `"sharp"`
  - 届く距離 `reach` (`float`): `0.12`

<span id="node-imagedistortionring"></span>
#### ディストーションリング

`ImageDistortionRing` — 衝撃波リングの屈折オフセットを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 半径 `radius` (`float`): `0.65`
  - 幅 `width` (`float`): `0.25`
  - 強さ `strength` (`float`): `0.03`

<span id="node-imagedivide"></span>
#### 除算

`ImageDivide` — 入力 A を入力 B で割ります。B が 0 のところは 0 になります。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - B `b` (`float`): `1.0`

<span id="node-imagedot"></span>
#### 内積

`ImageDot` — チャンネルどうしを掛けて足します。長さ 1 の 2 つの向きでは、同じ向きで 1、直角で 0、反対向きで -1 です。65,504 を超える積は制限されます。

- **入力:** A `a`: `FloatX4`, B `b`: `FloatX4`
- **出力:** Value `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 使うチャンネル `components` (`string`): `"2"`

<span id="node-imageexposurecompensation"></span>
#### 露出の打ち消し

`ImageExposureCompensation` — 色から、カメラの露出を打ち消します。不透明度は変わりません。0：焚き火のように、露出に従います。1：魔法の炎のように、どの露出でも同じ見え方になります。最後に、出力の前につなぎます。Unreal：ビューの露出。Unity：Color Adjustments の Post Exposure（URP）。Godot：カメラの露出がこのマテリアルにかからないので、何も変わりません。

- **入力:** 入力 A `a`: `Color`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - 露出の打ち消し（0〜1） `exposureCompensation` (`float`): `0`

<span id="node-imageflipbookuv"></span>
#### フリップブック UV

`ImageFlipbookUV` — 連番スプライトシート用のセル UV を計算します。

- **入力:** UV `uv`: `FloatX2`, 位相（フレーム） `phase`: `Float`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - 列数 `columns` (`int`): `1`
  - 行数 `rows` (`int`): `1`
  - ループ `loop` (`int`): `1`
  - 開始フレーム `startFrame` (`int`): `0`

<span id="node-imagefraction"></span>
#### 小数部分

`ImageFraction` — 小数点より下だけを残します。整数ごとに 0 に戻るので、拡大した UV がくり返します。

- **入力:** Value `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **検索でも見つかる語:** `Fract`, `Frac`

<span id="node-imagefresnel"></span>
#### フレネル

`ImageFresnel` — 面のふちを光らせます。シールド、泡、幽霊、ガラスなどに使います。面がカメラを向いている所は 0、横から見える所は 1 です。指数を大きくすると、ふちが細くなります。光る場所を「中央」にすると、逆になります。面の表と裏は同じ値です。丸みのある面で使います。カメラを向くスプライトや平らなリボンでは、ほぼ全体が 0 です。絵には球を表示します。色のグラデーションで色を付けるか、不透明度に掛けてください。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - 光る場所 `glow` (`string`): `"rim"`
  - 指数 `exponent` (`float`): `3`
  - Normal `normal` (`string`): `"bent"`

<span id="node-imageinvert"></span>
#### 反転

`ImageInvert` — 値を反転します（1 - A）。

- **入力:** 入力 A `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagelastpicture"></span>
#### 前の絵

`ImageLastPicture` — 1 つ前の回の絵を読みます。結果ノードの「繰り返す」がオンのテクスチャで使います。「次の絵」の計算では、マスを 1 つ読みます。同じ場所のマスか、「右へのマス数」「上へのマス数」だけ離れたマスです。ミラーが「六方向」なら、2 つめの向きは 1 つめから 60 度です。それ以外の場所では、できあがった絵を UV の位置で読みます。「値」は 4 チャンネル全部、X から W は 1 つずつです。「番号」は、何枚か作るときの今の絵の番号で、「最初の絵」のノイズのシードなどに使えます。できあがった絵は「絵の番号」の入力で選びます。

- **入力:** UV `uv`: `FloatX2`, 絵の番号 `picture`: `Float`
- **出力:** 値 `value`: `FloatX4`, X `x`: `Float`, Y `y`: `Float`, Z `z`: `Float`, W `w`: `Float`, 番号 `number`: `Float`
- **使える場所:** Procedural Texture
- **設定と既定値:**
  - 右へのマス数 `cellsRight` (`int`): `0`
  - 上へのマス数 `cellsUp` (`int`): `0`
  - マスの間 `betweenCells` (`string`): `"blend"`

<span id="node-imagelength"></span>
#### 長さ

`ImageLength` — ベクトルの長さです。X と Y だけなら、0, 0 からの距離です。結果は 65,504 までです。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 使うチャンネル `components` (`string`): `"2"`

<span id="node-imagelerp"></span>
#### 補間

`ImageLerp` — 補間率に応じて A と B を線形補間します。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 混合率 `blend` (`float`): `0.5`

<span id="node-imagelinear"></span>
#### 線形グラデーション

`ImageLinear` — 一方向の線形グラデーションを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 方向 U `directionU` (`float`): `1`
  - 方向 V `directionV` (`float`): `0`
  - オフセット `offset` (`float`): `0`

<span id="node-imagelodfade"></span>
#### LOD フェード

`ImageLodFade` — この描画の LOD の切り替わりを、描かれる視点ごとに 3 つのチャンネルで返します。フェード（1 で完全に表示。現れるときは 0 から上がり、消えるときは 0 へ下がる）、進み（切り替えの間に 0 から 1。それ以外は 1）、向き（+1 現れる、-1 消える、0 切り替えなし）。チャンネル で 1 つ取り出し、フェードをアルファに掛けます。マテリアルがこれを読む描画は、LOD 設定の切り替え時間のあいだ描かれ続けます。プレビューでは 1、1、0 です。

- **入力:** なし
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Material

<span id="node-imagemask"></span>
#### Vector4 マスク

`ImageMask` — チャンネルを並べ替えます。それぞれ、書いた名前のチャンネルを読みます。yxzw なら X と Y が入れ替わります。

- **入力:** Value `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **検索でも見つかる語:** `Swizzle`
- **設定と既定値:**
  - チャンネル（x, y, z, w） `channels` (`string`): `"xyzw"`

<span id="node-imagemax"></span>
#### 最大

`ImageMax` — 2 つの入力の大きい方を選びます。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagemin"></span>
#### 最小

`ImageMin` — 2 つの入力の小さい方を選びます。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagemultiply"></span>
#### 乗算

`ImageMultiply` — 2 つの入力を乗算します（A × B）。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagenoise"></span>
#### ノイズ

`ImageNoise` — 必ずつなぎ目なく並ぶ、0 から 1 のノイズです。種類は絵の一覧から選びます（パーリン、シンプレックス、ウォーリー、ボロノイ、fBm、タービュランス、リッジ、ガボール、ブルーノイズなど）。ボロノイの境界は境界が、ウォーリー F1 は点が暗く、離れるほど明るくなります。明るい線にするには、絵を反転します。スケールは横に並ぶセルの数で、整数です。

- **入力:** UV `uv`: `FloatX2`, シード `extraSeed`: `Float`
- **出力:** 値 `value`: `Float`, セルの値 `cellValue`: `Float`, セルの中心 `center`: `FloatX2`, セルの UV `cellUv`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - ノイズの種類 `noise` (`string`): `"perlin"` — 選択肢: ホワイト `white` / バリュー `value` / パーリン `perlin` / シンプレックス `simplex` / ウォーリー F1 `worleyF1` / ウォーリー F2 `worleyF2` / ウォーリー F2 − F1 `worleyF2MinusF1` / ボロノイ セル `voronoiCells` / ボロノイ 境界 `voronoiBorders` / fBm `fbm` / タービュランス `turbulence` / リッジ `ridged` / ガボール `gabor` / ブルー `blue`
  - スケール `scaleU` (`int`): `4`
  - 引き伸ばし `stretch` (`bool`): `false`
  - 縦のスケール `scaleV` (`int`): `4`
  - オクターブ数 `octaves` (`int`): `4`
  - 次の層の強さ `gain` (`float`): `0.5`
  - 距離 `noiseDistance` (`NoiseDistance`): ユークリッド（丸） (0) — 選択肢: ユークリッド（丸） / マンハッタン（ひし形） / チェビシェフ（四角）
  - 角度（度） `angle` (`float`): `0`
  - セル内の波の数 `frequency` (`float`): `2`
  - ばらつき（度） `spread` (`float`): `0`
  - シード `seed` (`int`): `1`
  - 横に流れる回数 `turnsU` (`int`): `0`
  - 縦に流れる回数 `turnsV` (`int`): `0`
  - スクロールの秒数 `seconds` (`float`): `10`

<span id="node-imagenormalize"></span>
#### 正規化

`ImageNormalize` — 向きを変えずに、長さを 1 にします。長さ 0 のベクトルは 0 のままです。約 1e-18 より短いものも 0 になります。使わないチャンネルは 0、W は 1 になります。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 使うチャンネル `components` (`string`): `"2"`

<span id="node-imagenormalmap"></span>
#### ノーマルマップ

`ImageNormalMap` — 高さ情報から法線マップ（ノーマルマップ）を生成します。

- **入力:** 入力 A `height`: `Float`
- **出力:** 値 `value`: `FloatX3`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 強さ `strength` (`float`): `2`
  - サンプル幅 `step` (`float`): `0.005`
  - Y反転（0 か 1） `flipY` (`float`): `0`

<span id="node-imageoutput"></span>
#### 出力

`ImageOutput` — 最終出力としてカラーとアルファをまとめます。

- **入力:** 入力 A `a`: `Color`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imageparticleage"></span>
#### パーティクルの経過時間

`ImageParticleAge` — パーティクルの経過時間（秒）を取得します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material

<span id="node-imageparticlecolor"></span>
#### パーティクルの色

`ImageParticleColor` — この描画が Render Graph を通ったあとの色です。Render Graph で変えなければ、パーティクル自身の色になります。

- **入力:** なし
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Material

<span id="node-imageparticlelife"></span>
#### パーティクルの寿命

`ImageParticleLife` — パーティクルの寿命（秒）を取得します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material

<span id="node-imageparticlenormalizedage"></span>
#### パーティクルの正規化経過時間

`ImageParticleNormalizedAge` — パーティクルの正規化寿命（0〜1）を取得します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material

<span id="node-imageparticleparam"></span>
#### パーティクルマテリアルパラメーター

`ImageParticleParam` — レンダラーのカードがこの名前に割り当てたパーティクルの値を読みます。割り当てがないとき、GPU のカードは同じ名前の属性を使います。

- **入力:** なし
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - パラメーター名 `parameterName` (`string`): `"Parameter"`
  - 値の型 `parameterWidth` (`int`): `1`

<span id="node-imageparticleseed"></span>
#### パーティクルのシード

`ImageParticleSeed` — パーティクルごとの固有ランダムシードを取得します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material

<span id="node-imagepixelsize"></span>
#### ピクセルの大きさ

`ImagePixelSize` — 1 ピクセルが UV でどれだけの大きさかを返します。X は横、Y は縦です。画面で幅 100 ピクセルの絵なら 0.01 で、遠くなるほど大きくなります。小さく見えるときに細かい部分を消すのに使います。テクスチャーの中では、1 を解像度で割った値です。

- **入力:** なし
- **出力:** 値 `value`: `FloatX2`, X `x`: `Float`, Y `y`: `Float`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagepolaruv"></span>
#### 極座標 UV

`ImagePolarUV` — 中心のまわりの角度（真上から時計回りに、1 周で 0 から 1）と、中心からの距離を UV として出します。後ろの模様が、放射状の筋、輪、渦になります。横のくり返しを整数にすると、つなぎ目が合います。

- **入力:** UV `uv`: `FloatX2`, 中心 `center`: `FloatX2`
- **出力:** 極座標 UV `value`: `FloatX2`, 角度 `angle`: `Float`, 距離 `distance`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 面 `surface` (`string`): `"flat"`
  - 中心 U `centerU` (`float`): `0.5`
  - 中心 V `centerV` (`float`): `0.5`
  - 距離の倍率 `scale` (`float`): `2`
  - 始まりの角度（度） `angle` (`float`): `0`

<span id="node-imagepower"></span>
#### べき乗

`ImagePower` — 入力 A を B 乗してコントラストを調整します。

- **入力:** 入力 A `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 指数 `power` (`float`): `2`

<span id="node-imageradial"></span>
#### 放射グラデーション

`ImageRadial` — 中心から外側へ広がる放射グラデーションを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 中心 U `centerU` (`float`): `0.5`
  - 中心 V `centerV` (`float`): `0.5`
  - スケール `scale` (`float`): `2`

<span id="node-imageremap"></span>
#### 範囲の変換

`ImageRemap` — 数の範囲を、別の範囲へ移します。元の下端が先の下端に、元の上端が先の上端になります。範囲の外の数は制限しません。制限するには、後ろに Clamp をつなぎます。元の範囲に幅がないときは、先の下端になります。

- **入力:** 値 `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **検索でも見つかる語:** `Map Range`
- **設定と既定値:**
  - 元の下端 `inLower` (`float`): `0.0`
  - 元の上端 `inUpper` (`float`): `1.0`
  - 先の下端 `outLower` (`float`): `0.0`
  - 先の上端 `outUpper` (`float`): `1.0`

<span id="node-imageresult"></span>
#### 結果

`ImageResult` — 画像グラフの結果です。色を Color につなぐか、チャンネル別の出力をオンにして R、G、B、A をつなぐか数値で指定します。マテリアルの Normal は、面が向いて見える方向です。フレネルとサーフェス法線が読みます。変わるのは見た目だけで、モデルから出るパーティクルは、モデル自身の法線に従います。テクスチャの「繰り返す」は、グラフを自分の絵の上で何度も動かします。「最初の絵」は 1 回目の前の絵、「次の絵」は 1 回分の計算です。

- **入力:** 出力 `color`: `Color`, R `r`: `FloatX4`, G `g`: `FloatX4`, B `b`: `FloatX4`, A `a`: `FloatX4`, Normal `normal`: `FloatX3`, 最初の絵 `start`: `FloatX4`, 次の絵 `next`: `FloatX4`
- **出力:** なし
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 繰り返す `repeat` (`bool`): `false`
  - 回数 `repeatSteps` (`int`): `100`
  - マスの数 `repeatCells` (`int`): `128`
  - ミラー `repeatMirror` (`string`): `"none"`
  - 絵のまわり `repeatOutside` (`string`): `"repeats"`
  - 絵の枚数 `repeatPictures` (`int`): `1`
  - Normal の種類 `normalIs` (`string`): `"picture"`
  - R・G・B・A を個別に割り当てる (レンダーターゲット用) `channels` (`bool`): `false`
  - R：使う成分（0 = X/R 〜 3 = W/A） `rComponent` (`int`): `0`
  - R：線がないときの値 `rConstant` (`float`): `0`
  - G：使う成分（0 = X/R 〜 3 = W/A） `gComponent` (`int`): `1`
  - G：線がないときの値 `gConstant` (`float`): `0`
  - B：使う成分（0 = X/R 〜 3 = W/A） `bComponent` (`int`): `2`
  - B：線がないときの値 `bConstant` (`float`): `0`
  - A：使う成分（0 = X/R 〜 3 = W/A） `aComponent` (`int`): `3`
  - A：線がないときの値 `aConstant` (`float`): `0`

<span id="node-imagering"></span>
#### リング

`ImageRing` — 中心と半径・太さを指定したリングマスクを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 中心 U `centerU` (`float`): `0.5`
  - 中心 V `centerV` (`float`): `0.5`
  - 半径 `radius` (`float`): `0.35`
  - 幅 `width` (`float`): `0.05`
  - ぼかし幅 `softness` (`float`): `0.02`

<span id="node-imagesaturate"></span>
#### 0〜1 に収める

`ImageSaturate` — 値を 0〜1 の範囲にクランプします。

- **入力:** 入力 A `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagescrolluv"></span>
#### UV スクロール

`ImageScrollUV` — UV を決めた秒数で整数回だけ動かすので、つなぎ目のない画像なら終わりと始まりがつながります。画像の前に置きます。ノイズには自分のスクロールがあります。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 横に流れる回数 `turnsU` (`int`): `0`
  - 縦に流れる回数 `turnsV` (`int`): `1`
  - 秒数 `seconds` (`float`): `10`

<span id="node-imageshape"></span>
#### 形状

`ImageShape` — 多角形か星を 1 つ、塗りつぶしか輪郭で描きます。「距離」はタイルと同じく縁で 0、真ん中で 1 で、外側は負の数です。多角形は平らな辺で立ち、星は先端が上を向きます。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 形状 `value`: `Float`, 輪郭 `outline`: `Float`, 距離 `distance`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 図形の種類 `shape` (`string`): `"polygon"` — 選択肢: 多角形 `polygon` / 星 `star`
  - 角の数 `corners` (`int`): `5`
  - サイズ `size` (`float`): `0.4`
  - 回転（度） `angle` (`float`): `0`
  - 内側の半径 `dent` (`float`): `0.45`
  - 角の丸み `roundness` (`float`): `0`
  - ぼかし幅 `softness` (`float`): `0`
  - 線の太さ `lineWidth` (`float`): `0.08`
  - 中心 U `centerU` (`float`): `0.5`
  - 中心 V `centerV` (`float`): `0.5`

<span id="node-imagesin"></span>
#### Sin

`ImageSin` — ラジアンの角度の正弦です。-1 から 1 の波で、6.283 ごとにくり返します。

- **入力:** A `a`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagesmoothstep"></span>
#### 滑らかなステップ

`ImageSmoothstep` — 滑らかな S 字カーブで 0〜1 にしきい値補間します。

- **入力:** 入力 A `a`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 下限 `lower` (`float`): `0`
  - 上限 `upper` (`float`): `1`

<span id="node-imagespriteflipbook"></span>
#### スプライトのフリップブック

`ImageSpriteFlipbook` — スプライトの現在セルと次セルをブレンドして取得します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - テクスチャスロット（0～31） `textureSlot` (`int`): `0`

<span id="node-imagespriteflipbookuv"></span>
#### スプライトのフリップブック UV

`ImageSpriteFlipbookUV` — スプライトのセル UV を取得します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - セル `spriteCell` (`int`): `0`

<span id="node-imagespritetime"></span>
#### スプライトの時間

`ImageSpriteTime` — スプライトの再生位相やブレンド値を取得します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - 値 `spriteValue` (`int`): `0`

<span id="node-imagestep"></span>
#### ステップ

`ImageStep` — 境界より小さければ 0、境界以上なら 1 です。くっきりした境目になります。

- **入力:** Value `a`: `FloatX4`, Edge `b`: `FloatX4`
- **出力:** Value `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 境界 `b` (`float`): `0.0`

<span id="node-imagestripes"></span>
#### 縞模様

`ImageStripes` — 一定間隔の縞模様パターンを生成します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 周波数 U `frequencyU` (`float`): `8`
  - 周波数 V `frequencyV` (`float`): `0`
  - 位相 `phase` (`float`): `0`

<span id="node-imagesubtract"></span>
#### 減算

`ImageSubtract` — 入力 A から入力 B を減算します（A - B）。

- **入力:** 入力 A `a`: `FloatX4`, 入力 B `b`: `FloatX4`
- **出力:** 値 `value`: `FloatX4`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagesurfacenormal"></span>
#### サーフェス法線

`ImageSurfaceNormal` — 面が向いている方向を返します。どの軸も -1 から 1 です。座標系が「ワールド」なら、X は右、Y は上、Z は前です。「カメラ」なら、X は画面の右、Y は画面の上、Z は見ている人のほうです。自分で描く光に使います。向きとの内積をとると、その側が明るくなります。いつも、見えている側を向きます。面がない所では 0 です。

- **入力:** なし
- **出力:** 値 `value`: `FloatX3`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - 座標系 `space` (`string`): `"world"`
  - Normal `normal` (`string`): `"bent"`

<span id="node-imagetexturesample"></span>
#### テクスチャ参照

`ImageTextureSample` — 外部または接続されたテクスチャスロットを参照します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `Color`
- **使える場所:** Procedural Material
- **設定と既定値:**
  - テクスチャスロット（0～31） `textureSlot` (`int`): `0`

<span id="node-imagetiles"></span>
#### タイル

`ImageTiles` — 必ずつなぎ目なく並ぶ、六角形、れんが、三角形、ひし形です。「線」は縁を描きます。「距離」は縁で 0、タイルの真ん中で 1 です。「セルの値」はタイルごとのランダムな数、「セルの中心」は真ん中の UV、「セルの UV」はタイルの中で 0 から 1 になります。

- **入力:** UV `uv`: `FloatX2`, シード `extraSeed`: `Float`
- **出力:** 線 `value`: `Float`, 距離 `distance`: `Float`, セルの値 `cellValue`: `Float`, セルの中心 `center`: `FloatX2`, セルの UV `cellUv`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - タイルの種類 `tiles` (`string`): `"hexagons"` — 選択肢: 六角形 `hexagons` / れんが `bricks` / 三角形 `triangles` / ひし形 `rhombuses` / 球に貼る六角形 `sphere`
  - 1 段のタイル数 `scaleU` (`int`): `8`
  - 段の数を自分で決める `stretch` (`bool`): `false`
  - 段の数 `scaleV` (`int`): `8`
  - 段のずれ `rowShift` (`float`): `0.5`
  - 段の向き `tileRows` (`TileRows`): 横 (0) — 選択肢: 横 / 縦
  - 線の太さ `lineWidth` (`float`): `0.08`
  - ぼかし幅 `softness` (`float`): `0.04`
  - シード `seed` (`int`): `1`

<span id="node-imagetime"></span>
#### 時間

`ImageTime` — エフェクトの経過時間（秒）を出力します。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagetransformuv"></span>
#### UV 変換

`ImageTransformUV` — UV 座標を移動・回転・拡大縮小します。

- **入力:** UV `uv`: `FloatX2`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - U 倍率 `scaleU` (`float`): `1`
  - V 倍率 `scaleV` (`float`): `1`
  - U オフセット `offsetU` (`float`): `0`
  - V オフセット `offsetV` (`float`): `0`
  - 角度（度） `angle` (`float`): `0`
  - 中心 U `centerU` (`float`): `0.5`
  - 中心 V `centerV` (`float`): `0.5`

<span id="node-imageuv"></span>
#### UV

`ImageUV` — 0〜1 のテクスチャ座標（UV）を生成します。

- **入力:** なし
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material

<span id="node-imagewarpuv"></span>
#### UV ゆがみ

`ImageWarpUV` — 別の入力値で UV 座標をゆがませます（ディストーション）。

- **入力:** UV `uv`: `FloatX2`, オフセット `offset`: `FloatX2`
- **出力:** 値 `value`: `FloatX2`
- **使える場所:** Procedural Texture、Procedural Material
- **設定と既定値:**
  - 振幅 `amplitude` (`float`): `0.1`
  - 中心の値 `center` (`float`): `0.5`

<span id="node-proceduralmaterial"></span>
#### Procedural Material

`ProceduralMaterial` — Procedural Texture・色・透明度を組み合わせます。Procedural Model と一緒に モデル描画 に接続してください。

- **入力:** テクスチャ 0 `texture0`: `ProceduralTexture`, テクスチャ 1 `texture1`: `ProceduralTexture`, テクスチャ 2 `texture2`: `ProceduralTexture`, テクスチャ 3 `texture3`: `ProceduralTexture`
- **出力:** Output `value`: `Material`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ
- **エンジンに必要な機能:** Procedural Material（[レンダラーごとの表](engine-differences.md#renderers)）

<span id="node-proceduralmodel"></span>
#### Procedural Model

`ProceduralModel` — 基本形状に変形を重ね、ピボットを設定します。ダブルクリックでフローを編集し、モデル描画 に接続してください。

- **入力:** なし
- **出力:** Output `value`: `Model`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、Attribute

<span id="node-proceduraltexture"></span>
#### Procedural Texture

`ProceduralTexture` — ノイズ・グラデーション・マスクからテクスチャを作ります。ダブルクリックでフローを編集できます。同じ静的設定の出力はエフェクト間で共有します。

- **入力:** なし
- **出力:** Output `value`: `ProceduralTexture`
- **使える場所:** Effect Graph、Spawnable Group、Emission、CPU ステージ、Point Attributes
- **エンジンに必要な機能:** 変化しない Procedural Texture（[レンダラーごとの表](engine-differences.md#renderers)）

### Render Graph {#family-group-render-graph}

<span id="node-rendercamerawrap"></span>
#### カメラで折り返す

`RenderCameraWrap` — カメラといっしょに動く箱の中にパーティクルを描きます（雨、雪、ちり）。位置を、カメラの位置＋箱の中心のまわりで箱の大きさごとに折り返します。ある面から出たパーティクルは反対の面から戻るので、箱は途切れなく見えます。カメラが動いても、パーティクルは世界の中の同じ場所に見えます。変わるのは描く位置だけです。シミュレーション、衝突、World Field は、シミュレーションした位置のままです。端のフェード は箱の中で 1 で、面の手前の 端のフェード（メートル）で 0 まで下がります。不透明度に掛けると、折り返しが目立たなくなります。箱はカメラの位置だけを追い、回転は追いません。このレンダラーの Bounds は Camera（CPU なら Auto でも可）にします。位置 をつながないときは、パーティクルの位置を読みます。

- **入力:** 位置 `position`: `FloatX3`
- **出力:** 位置 `position`: `FloatX3`, 端のフェード `fade`: `Float`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 箱の大きさ（m） `size` (`vector3`): `[20, 20, 20]`
  - カメラから箱の中心まで（m） `center` (`vector3`): `[0, 0, 0]`
  - 端のフェード（m） `fade` (`float`): `1`

<span id="node-rendercontext"></span>
#### 描画コンテキスト

`RenderContext` — Renderer の描画変換（シミュレーション空間 → ワールドのエフェクト空間）。

- **入力:** なし
- **出力:** 描画行列 `drawMatrix`: `Matrix3x4`
- **使える場所:** CPU Render Graph、GPU Render Graph

<span id="node-renderfacing"></span>
#### 向き

`RenderFacing` — 描画中のビューでのスプライトの 右方向 と 上方向 を作ります。カメラ はカメラを向きます（ビューの 右方向 と 上方向）。速度 と 軸 は、上方向 をパーティクルの 速度 か固定の 軸 に合わせ、右方向 を見る人の側へ回します。スプライトはその方向に伸びます。方向が 0 のときや見る人を向いているときは カメラ と同じになります。対象 は、その位置にカメラがあるかのように点の方を向きます（上はワールドの Y です。パーティクルの真上や真下、同じ位置にある点では カメラ と同じになります）。位置 と 速度 をつながないときは、パーティクルの値を読みます。

- **入力:** 位置 `position`: `FloatX3`, 速度 `velocity`: `FloatX3`, 軸 `axis`: `FloatX3`, 対象 `target`: `FloatX3`
- **出力:** 右方向 `right`: `FloatX3`, 上方向 `up`: `FloatX3`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 向き `mode` (`RenderFacingMode`): カメラ (0) — 選択肢: カメラ / 速度 / 軸 / 対象
  - 軸 `axis` (`vector3`): `[0, 1, 0]`
  - 対象 `target` (`vector3`): `[0, 0, 0]`

<span id="node-renderorientaxes"></span>
#### 軸の向き

`RenderOrientAxes` — モデルの X、Y、Z 軸 = 行列 × 向き です。クォータニオン（x, y, z, w）で単位軸を回し、行列（たとえば 描画コンテキスト の 描画行列）でワールドへ移します。行列 のスケールも乗ります。行列 をつながないときは単位行列です。既定のモデルのグラフは、描画行列 とパーティクルの 向き を使います。

- **入力:** 行列 `matrix`: `Matrix`, 向き `orientation`: `FloatX4`
- **出力:** X 軸 `xAxis`: `FloatX3`, Y 軸 `yAxis`: `FloatX3`, Z 軸 `zAxis`: `FloatX3`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 向き `orientation` (`vector4`): `[0, 0, 0, 1]`

<span id="node-renderoutput"></span>
#### 描画出力

`RenderOutput` — この Renderer が描画する値。ピンは Renderer の Render Graph 契約から生成され、未接続のピンは記載の既定値を使います。

- **入力:** なし
- **出力:** なし
- **使える場所:** CPU Render Graph、GPU Render Graph、Custom Topology、Point Attributes、プレビューの動きのグラフ
- **設定と既定値:**
  - Point attributes（名前:型, …） `pointAttributes` (`string`): `""`
  - マテリアルパラメーター（owner.params/名前, …） `materialParameters` (`string`): `""`

<span id="node-renderparticle"></span>
#### 描画パーティクル

`RenderParticle` — 描画中のパーティクルの読み取り専用属性。Position と Velocity はワールドのエフェクト空間、Size は描画スケール込みです。Rotation はパーティクルのロール（ラジアン）、Orientation はシミュレーション空間の向きのクォータニオン（x, y, z, w）です。設定しないパーティクルでは 0 と単位クォータニオンになります。Tangent（Ribbon の Render Graph だけ）は、リボンの点での帯の向き（長さ 1）です。描画でシミュレーション属性は変わりません。

- **入力:** なし
- **出力:** 位置 `position`: `FloatX3`, ローカル位置 `localPosition`: `FloatX3`, 速度 `velocity`: `FloatX3`, 色 `color`: `Color`, サイズ `size`: `FloatX2`, 経過時間 `age`: `Float`, 寿命 `life`: `Float`, 正規化経過時間 `normalizedAge`: `Float`, ID `id`: `Float`, シード `seed`: `Float`, 回転 `rotation`: `Float`, 向き `orientation`: `FloatX4`, 接線 `tangent`: `FloatX3`
- **使える場所:** CPU Render Graph、GPU Render Graph

<span id="node-renderparticlecustom"></span>
#### 描画パーティクルのカスタム属性

`RenderParticleCustom` — パーティクルのカスタム属性を 1 つ、描画用に読みます。名前で選びます。値 は選んだ属性の型になります（Bool は 1 か 0）。

- **入力:** なし
- **出力:** 値 `value`: `Float`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 属性 `attribute` (`string`): `""`

<span id="node-renderribbonfacing"></span>
#### リボンの向き

`RenderRibbonFacing` — リボンの各点の面の法線を作り、Ribbon の 描画出力 の 法線 につなぎます。帯の接線は保ったまま、面をカメラ（描画中のビューの位置。平行投影では -Forward）、対象の位置、固定の軸の方へ向けます。方向は、接線に直交する面に写してから使います。軸 を (0, 1, 0) にすると、リボンは地面に沿って平らになります。ねじれ（ラジアン）で、法線を接線のまわりに回せます。方向が接線と平行な点では、ひとつ前の点の幅の向きを引き継ぎます。方向が 0 のときは、Ribbon のレンダラー自身の向きになります。幅の向き は 接線 × 法線 です。使えるのは Ribbon のレンダラーの Render Graph だけです。位置 と 接線 をつながないときは、リボンの点の値を読みます。

- **入力:** 位置 `position`: `FloatX3`, 接線 `tangent`: `FloatX3`, 対象 `target`: `FloatX3`, 軸 `axis`: `FloatX3`, ねじれ `twist`: `Float`
- **出力:** 法線 `normal`: `FloatX3`, 幅の向き `side`: `FloatX3`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 向ける先 `mode` (`RibbonFacingMode`): カメラ (0) — 選択肢: カメラ / 対象の位置 / 固定の軸
  - 対象 `target` (`vector3`): `[0, 0, 0]`
  - 軸 `axis` (`vector3`): `[0, 1, 0]`
  - ねじれ `twist` (`float`): `0`

<span id="node-renderrollaxes"></span>
#### 軸のロール

`RenderRollAxes` — スプライトの 右方向 と 上方向 を 角度（ラジアン）だけ回します。右方向 が 上方向 の側へ回ります。既定のスプライトのグラフは、パーティクルの 回転 で回します。

- **入力:** 右方向 `right`: `FloatX3`, 上方向 `up`: `FloatX3`, 角度 `angle`: `Float`
- **出力:** 右方向 `right`: `FloatX3`, 上方向 `up`: `FloatX3`
- **使える場所:** CPU Render Graph、GPU Render Graph
- **設定と既定値:**
  - 右方向 `right` (`vector3`): `[1, 0, 0]`
  - 上方向 `up` (`vector3`): `[0, 1, 0]`
  - 角度 `angle` (`float`): `0`

<span id="node-renderview"></span>
#### 描画ビュー

`RenderView` — 描画中のビューのカメラ。エフェクト空間のワールド行列（列：Right・Up・Forward・Position）です。ビューごとに評価されます。軸と位置は 行列の軸 で取り出します。投影 は（方式 0 透視／1 オルソ、縦の画角（ラジアン）またはオルソの高さ（メートル）、縦横比＝幅÷高さ、ニア（メートル））です。

- **入力:** なし
- **出力:** ビュー行列 `matrix`: `Matrix4x4`, 投影 `projection`: `FloatX4`
- **使える場所:** CPU Render Graph、GPU Render Graph

### Topology {#family-group-topology}

<span id="node-topologychain"></span>
#### チェーン

`TopologyChain` — 生きているパーティクルを生まれた順につなぎます（数珠のように）。「1本の線の点の数」を決めると、同じ長さの線がたくさんできます。「これより離れたら切る」より隣が遠いところで線を分けます（0 なら分けない）。ソースには CPU パーティクルシステムか、覚える Field を使います（Field では捕まった順につなぎます）。Point Set では、すべてのストリップと Point Source を通る 1 本の線になります。分けて描くには「点の順」を使います。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 1本の線の点の数（0 で1本につなぐ） `pointsPerLine` (`int`): `0`
  - これより離れたら切る（0 で切らない） `maxSegment` (`float`): `0`
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologycustom"></span>
#### カスタム Topology

`TopologyCustom` — 自分で決めた規則で点をつなぎます。「グラフを編集」で開くグラフは点ごとに 1 回実行され、Link To（つなぐ先の点の番号。-1 でつながない）・幅・色を出します。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - Link To を範囲内に折り返す `wrap` (`bool`): `false`

<span id="node-topologyfilter"></span>
#### 除去

`TopologyFilter` — 上の Topology から、指定した長さより長い線分を取り除きます。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - これより長い線分を除く `maxLength` (`float`): `100`

<span id="node-topologyinterpolate"></span>
#### 補間

`TopologyInterpolate` — 上の線の点と点の間に点を足します。点どうしのつながり 1 本が「1 つなぎの分割数」の数に分かれます。Catmull-Rom はすべての点を通り、B スプラインはより柔らかく点の近くを通り、直線は形を変えません。足した点もふつうの点です。リボンの Render Graph で動かせ、Topology Points や Derived Field からも見えます。除去はこのノードの上に置きます。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 曲線 `curve` (`TopologyCurve`): Catmull-Rom (0) — 選択肢: Catmull-Rom / B スプライン / 直線
  - 1 つなぎの分割数（2〜64） `pieces` (`int`): `4`

<span id="node-topologymerge"></span>
#### 合成

`TopologyMerge` — 2 つの Topology をまとめて描きます。A と B にそれぞれつなぎます。

- **入力:** A `a`: `Topology`, B `b`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology

<span id="node-topologyoutput"></span>
#### Topology の出力

`TopologyOutput` — Topology に名前を付けます。Ribbon のレンダラーでこの名前を選ぶと描かれます（Effect Graph では、ノード追加 ▸ Topology ▸ ◆ 名前 で Direct Ribbon Renderer を持つ Direct Draw を追加します）。例: ソース「Sword」→ Topology の出力「Trail」。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `TopologyOutput`
- **使える場所:** Topology
- **設定と既定値:**
  - Topology 名 `name` (`string`): `"Trail"`

<span id="node-topologypointorder"></span>
#### 点の順

`TopologyPointOrder` — Point Set の点を、セット自身の順番どおりにつなぎます（順番は Attribute Graph の Sort Points で決めます）。Sort Points が分けたストリップごとに 1 本になります。前の点と同じ位置にある点（輪の継ぎ目）は 1 回だけつなぎます。Point Set のソース専用です（パーティクルは生まれた順の Chain を使います）。セットが変わらない間、Topology は一度だけ作られます。Direct Ribbon Renderer で描き、Direct Draw の Matrix で動かします。「閉じる」をオンにすると、各ストリップが輪になります。共有ポイントでは、点の Constraint があると Point Source ごとに 1 本、ないとすべての Point Source の点で 1 本です。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 閉じる `closed` (`bool`): `false`
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologypropagation"></span>
#### 伝搬

`TopologyPropagation` — パーティクルの色を近傍へ数回にわたって広げ、広がった色で近傍のつながりを描きます。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 近傍の半径 `radius` (`float`): `100`
  - 1 粒あたりの近傍数（1〜64） `maxNeighbors` (`int`): `4`
  - 最小距離（0 で無効） `minDistance` (`float`): `0`
  - グループ `group` (`string`): `""`
  - つなぐ相手 `joinGroup` (`string`): `"other"`
  - 近傍のまとめ方 `aggregate` (`TopologyAggregate`): 平均 (0) — 選択肢: 平均 / 最大 / 最小 / 合計
  - 回数（1〜4） `passes` (`int`): `1`
  - 混ぜる量（0〜1） `blendWeight` (`float`): `0.5`
  - 自分自身も含める `includeSelf` (`bool`): `true`
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologyradial"></span>
#### 放射

`TopologyRadial` — 中心から点の 1 つずつへ線を引きます。ソースが Field なら中心は Field の中心で、「中心」はそこからのずれです。それ以外では「中心」はエフェクトの空間の位置です。例: 力場が捕まえたものすべてへ、中心から接続線を伸ばします。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 中心 `center` (`vector3`): `[0, 0, 0]`
  - 中心での幅 `tailWidth` (`float`): `1`
  - 中心での不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologysequential"></span>
#### 生成順

`TopologySequential` — 生きているパーティクルを生まれた順につなぎ、古い方を赤、新しい方を青で描きます。生成順の確認に使います。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologyshortestpath"></span>
#### 最短経路

`TopologyShortestPath` — いちばん古いパーティクルから近傍のつながりをたどり、届くパーティクルまでの最短経路を描きます。枝分かれする稲妻のような形になります。到達距離で届く範囲を、距離で薄くするで遠くの端の明るさを決めます。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 近傍の半径 `radius` (`float`): `100`
  - 1 粒あたりの近傍数（1〜64） `maxNeighbors` (`int`): `4`
  - 最小距離（0 で無効） `minDistance` (`float`): `0`
  - グループ `group` (`string`): `""`
  - つなぐ相手 `joinGroup` (`string`): `"other"`
  - 到達距離（0 で無制限） `maxDistance` (`float`): `0`
  - 距離の測り方 `metric` (`TopologyMetric`): 長さ (0) — 選択肢: 長さ / 段数
  - 距離で薄くする `falloff` (`TopologyFalloff`): なし (0) — 選択肢: なし / 直線 / 滑らか
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologysource"></span>
#### ソース

`TopologySource` — Effect Graph の点を使います。リボン点リスト / リボン点履歴 / CPU・GPU パーティクルシステムに付けたソース名、Point Set の名前、または World Field グラフ の覚える Field の名前（Field が捕まえたもの）を入れて、Topology の出力 につなぎます。パーティクル・Point Set・Field では、間にトレイル・チェーン・放射・近傍などの Topology 操作を入れます。

- **入力:** 定義上の既定ピン: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - ソース名 `source` (`string`): `""`

<span id="node-topologyspatial"></span>
#### 近傍

`TopologySpatial` — 近いパーティクル同士をつなぎます。各パーティクルが半径内の近い順に指定数までつながります。網や、火花どうしの稲妻に向いています。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 近傍の半径 `radius` (`float`): `100`
  - 1 粒あたりの近傍数（1〜64） `maxNeighbors` (`int`): `4`
  - 最小距離（0 で無効） `minDistance` (`float`): `0`
  - グループ `group` (`string`): `""`
  - つなぐ相手 `joinGroup` (`string`): `"other"`
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologysurfaceedges"></span>
#### 面の辺

`TopologySurfaceEdges` — 面に辺がある所で点をつなぎます。ワイヤーフレームになります。辺ごとに 1 本で、同じ位置にある点（球の継ぎ目、箱の角や辺）は 1 つとして扱います。点がどう動いてもつながり方は変わらず、距離を調べないので Spatial より軽くなります。ソースが Point Set のときは、そのセットの点をつなぎます。パーティクルのときは、面の点の数だけ出し（Point Set Count）、パーティクル ID を Point Set Sample の 番号 につないで置きます。その点どうしがつながります。形の四角は 2 つの三角形でできているので、対角線も線になります。形の「均等な球」「均等な半球」を使うと、均等な網になります。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - 面 `pointSet` (`string`): `""`
  - 尾の幅 `tailWidth` (`float`): `1`
  - 尾の不透明度 `tailAlpha` (`float`): `1`

<span id="node-topologytrail"></span>
#### トレイル

`TopologyTrail` — パーティクルごとに、最近通った位置で尾を作ります。尾に向かって細く、薄くなります（尾の幅 / 尾の不透明度。1 なら変わらない）。長さ（距離）で尾の長さにも上限を付けられます。時間と距離の上限のうち先に達した方が効き、末尾はなめらかに切れます。パーティクルが消えると、尾は縮んでから消えます。点の間隔だけ動いたら点を足します。下に補間を置くと曲線になります。ソースには CPU パーティクルシステムを使います。

- **入力:** 点 `points`: `Topology`
- **出力:** 定義上の既定ピン: `Topology`
- **使える場所:** Topology
- **設定と既定値:**
  - トレイルの点の数 `points` (`int`): `32`
  - 長さ（秒） `maxAge` (`float`): `0.5`
  - 長さ（距離）（0 で無効） `maxLength` (`float`): `0`
  - 尾の幅 `tailWidth` (`float`): `0`
  - 尾の不透明度 `tailAlpha` (`float`): `0`
  - 点の間隔 `minDistance` (`float`): `0`


<span id="standard-modules"></span>
## 標準 Group モジュール

同梱モジュールはロック済みの再利用 Group です。中のグラフを変更する場合は、プロジェクトライブラリへ複製してください。

### 開始／ループ／終了

単一インスタンスで非選択フェーズを実行しません。開始は時間、ループは回数または Loop 中の End Request 後の次境界で完了します。End Complete でも破棄しません。方針を変更する場合は Group を複製してください。即時終了は非分岐の 終了フェーズへ を別途配線できます。この一巡プリセットの再生し直しにはインスタンスを Reset します。

- **入力:** 各区間長・回数・回数制限・Loop 中の End Request
- **出力:** 選択区間データ（時間・index・累積境界・完了）／フェーズ時間／End Complete
- **フェーズ:** 開始／区間ループ／終了
- **単位:** 秒／整数のループ回数／制限フラグ 0 または 1
- **状態:** インスタンス所有のフェーズと時計。寿命・乱数・子は自動リセットしません
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **開始区間長:** Loop へ入るまでの秒数です。
- **ループ区間長:** 1 区間の秒数です。0 は回数制限ありの場合だけ使用できます。
- **ループ回数:** 0 以上の整数です。Loop への入場時に取得します。
- **ループ回数を制限:** オンなら指定回数で終了します。オフならLoop中の外部終了要求を待ちます。
- **終了区間長:** End Complete までの秒数です。寿命 や破棄の条件にはなりません。

### オイラー位置ステップ

純粋な更新ステップ: positionNext = positionPrevious + velocity * deltaTime。パーティクル状態の受け渡しと保持は呼び出し側の責任です。

- **入力:** 前回位置（Vector3）、速度（Vector3）、delta time（Scalar、秒）。
- **出力:** 次の位置（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 位置単位は呼び出し側定義。速度は位置単位/秒、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **時間スケール:** 入力 delta time に乗算します。シミュレーション状態は生成・保持しません。

### オイラー速度ステップ

純粋な更新ステップ: velocityNext = velocityPrevious + acceleration * deltaTime。パーティクル状態の受け渡しと保持は呼び出し側の責任です。

- **入力:** 前回速度（Vector3）、加速度（Vector3）、delta time（Scalar、秒）。
- **出力:** 次の速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **時間スケール:** 入力 delta time に乗算します。シミュレーション状態は生成・保持しません。

### 方向と速さから初期速度

指定された方向を正規化して速さを乗算します。暗黙の乱数方向や生成状態は追加しません。

- **入力:** 方向（Vector3）と速さ（Scalar）。
- **出力:** 速度（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 方向は無次元。速さと出力速度は呼び出し側定義の位置単位/秒です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **速度スケール:** 入力速さに乗算します。

### Fカーブ（エフェクト時間）

ランタイムのエフェクト時間で評価するスカラー F カーブです。キー時刻は秒であり、正規化パーティクル年齢ではありません。

- **入力:** グラフ入力なし。ランタイムのエフェクト時間で公開 F カーブを評価します。
- **出力:** カーブ値（Scalar）。
- **フェーズ:** エフェクト時間による評価
- **単位:** F カーブのキー時刻とランタイムのエフェクト時間は秒です。出力単位は呼び出し側定義です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** ポータブル C++ Core と Converter のカーブ bytecode。
- **エフェクト時間カーブ:** 秒単位で編集し、パーティクルの正規化経過時間ではなくエフェクト時間で評価します。

### Fカーブ（2次元）

エフェクトの経過時間に応じて、ベクトルの各成分を個別に変化させます。

- **入力:** グラフ入力なし。ランタイムのエフェクト時間で公開 F カーブを評価します。
- **出力:** 変化する値（Vector2）。
- **フェーズ:** エフェクト時間による評価
- **単位:** F カーブのキー時刻とランタイムのエフェクト時間は秒です。出力単位は呼び出し側定義です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** ポータブル C++ Core と Converter のカーブ bytecode。

### Fカーブ（3次元）

エフェクトの経過時間に応じて、ベクトルの各成分を個別に変化させます。

- **入力:** グラフ入力なし。ランタイムのエフェクト時間で公開 F カーブを評価します。
- **出力:** 変化する値（Vector3）。
- **フェーズ:** エフェクト時間による評価
- **単位:** F カーブのキー時刻とランタイムのエフェクト時間は秒です。出力単位は呼び出し側定義です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** ポータブル C++ Core と Converter のカーブ bytecode。

### Fカーブ（4次元）

エフェクトの経過時間に応じて、ベクトルの各成分を個別に変化させます。

- **入力:** グラフ入力なし。ランタイムのエフェクト時間で公開 F カーブを評価します。
- **出力:** 変化する値（Vector4）。
- **フェーズ:** エフェクト時間による評価
- **単位:** F カーブのキー時刻とランタイムのエフェクト時間は秒です。出力単位は呼び出し側定義です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** ポータブル C++ Core と Converter のカーブ bytecode。

### Fカーブ（色）

エフェクトの経過時間に応じて、赤・緑・青・透明度を個別に変化させます。

- **入力:** グラフ入力なし。ランタイムのエフェクト時間で公開 F カーブを評価します。
- **出力:** 変化する RGBA 値（Color）。
- **フェーズ:** エフェクト時間による評価
- **単位:** F カーブのキー時刻とランタイムのエフェクト時間は秒です。出力単位は呼び出し側定義です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** ポータブル C++ Core と Converter のカーブ bytecode。

### ビルボード

ワールド座標の向きを作ります。ターゲットには任意のワールド座標、または 現在のカメラ を 行列の軸 で分解した 移動量 を接続します。軸固定ではワールド上方向を維持します。

- **入力:** Position、Target、ワールド上方向、Local Forward、Local Up、Scale、Pivot。Target は明示入力です（カメラ向きにはカメラ位置を入力）。エンジンの暗黙カメラ参照はありません。
- **出力:** World Matrix（Matrix）と Valid（有効な向きなら Scalar の 1、退化時は 0。無効行列はゼロ）。
- **フェーズ:** 呼び出し側が実行する向き／描画変換準備
- **単位:** Position と Target は呼び出し側のワールド座標単位、Pivot はメッシュローカル単位です。ワールド上方向 とローカル軸は無次元方向、Scale は無次元です。World Matrix はメッシュローカル座標をワールドへ変換します。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **モード:** 球面ビルボード、軸固定、または指定点への注視を選びます。
- **ワールド位置:** メッシュのワールド空間アンカーです。Position と Target は同じ座標系で指定してください。
- **ターゲット／カメラ位置:** メッシュが向く明示的なワールド座標です。カメラ向きにはカメラ位置を渡します。グローバルカメラは検索しません。
- **ワールド上方向:** 基準となる上方向です。樹木ビルボード ではこの軸を維持します。
- **メッシュ前方軸:** Target を向かせるメッシュローカル前方軸です。既定値は +X です。
- **メッシュ上方向軸:** メッシュローカル上方向です。Local Forward と直交させてください。既定値は +Z です。
- **メッシュスケール:** メッシュローカルの非一様スケールです。負値は対応する向きを反転します。
- **メッシュピボット:** ワールド位置 に配置するメッシュローカル上の点です。

### スフィアグローテクスチャ

Procedural Texture ノードで作成したシンプルな放射スフィアグローです。

- **入力:** なし
- **出力:** Procedural Texture（放射スフィアグロー）
- **フェーズ:** エフェクト時間による評価
- **単位:** 正規化 UV (0～1)
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 年齢の正規化

パーティクルの Age を Life で割り、0〜1 にクランプします。「Fカーブ（スカラー）」の Time ピンに繋いで寿命カーブを制御できます。

- **入力:** Age (Scalar) と Life (Scalar)
- **出力:** 正規化経過時間 (0〜1 の Scalar)
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 無次元 [0, 1]
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### ドラッグ

速度に線形減衰（Velocity × max(0, 1 - Drag × Delta)）を適用し、パーティクルを自然に減速・停止させます。

- **入力:** Velocity (Vector3), Drag (Scalar), Delta (Scalar)
- **出力:** 次の速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 重力

速度に重力加速度を加算します（Velocity + Gravity × Delta）。

- **入力:** Velocity (Vector3), Gravity (Vector3), Delta (Scalar)
- **出力:** 次の速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### ノイズフォース

パーティクルの Age とともに流れるカールノイズに沿って Velocity を押します：Velocity + CurlNoise(Position × Frequency + Particle Age × Flow Speed) × Strength × Delta。カールノイズは渦を巻き、パーティクルを一か所に溜めません。長さはだいたい 0.5 なので、Strength は典型的な加速度（m/s²）のおよそ 2 倍です。GPU の curlnoise と同じノイズです。

- **入力:** Position, Velocity, Strength, Frequency (1/m), Flow Speed, Octaves (1〜8), Seed, Delta
- **出力:** 次の速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 渦フォース

Center と Axis まわりの接線方向へ回転力を加えます。

- **入力:** Position, Velocity, Center, Axis, Strength, Delta
- **出力:** 次の速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 放射初速

Center から Position への外向きベクトルを正規化して Speed を掛けます（Normalize(Position - Center) × Speed）。

- **入力:** Position (Vector3), Center (Vector3), Speed (Scalar)
- **出力:** 速度（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 方向は無次元。速さと出力速度は呼び出し側定義の位置単位/秒です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### スポーン座標変換

Emitter 入力 を使ってローカルの初期位置・初速度をワールド空間へ変換します（Apply Scale 0..1 でスケール影響を調整可能）。

- **入力:** Local Position (Vector3), Local Velocity (Vector3), Apply Scale (Scalar 0..1)
- **出力:** Position (Vector3), Velocity (Vector3)
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 方向は無次元。速さと出力速度は呼び出し側定義の位置単位/秒です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### Emitter 追従

Emitter 入力 の 差分行列 を使ってワールド空間のパーティクルを Emitter の動きへ追従させます（Follow Weight 0..1）。

- **入力:** Position (Vector3), Follow Weight (Scalar 0..1)
- **出力:** 次の位置（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 位置単位は呼び出し側定義。速度は位置単位/秒、delta time は秒です。
- **状態:** ステートレスな算術のみ。前回値、呼び出し頻度、積分順序は呼び出し側が管理します。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 球ロケーション

ローカル空間の球ボリューム／殻の位置（Inner Radius Ratio 0..1）と法線を生成します。

- **入力:** Radius (Scalar), Inner Radius Ratio (Scalar 0..1)
- **出力:** Position (Vector3), Normal (Vector3)
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### ボックスロケーション

ローカル空間のボックス内部の位置と外向き法線を生成します。

- **入力:** Size (Vector3)
- **出力:** Position (Vector3), Normal (Vector3)
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### トーラスロケーション

ローカル空間のドーナツ（トーラス）内部／殻の位置と外向き法線を生成します。

- **入力:** Major Radius (Scalar), Minor Radius (Scalar), Inner Ratio (Scalar 0..1)
- **出力:** Position (Vector3), Normal (Vector3)
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### コーンロケーション

ローカル空間のコーン内部／殻の位置と外向き方向を生成します。

- **入力:** Angle deg (Scalar), Length (Scalar), Inner Ratio (Scalar 0..1)
- **出力:** Position (Vector3), Direction (Vector3)
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### メッシュ厚み

メッシュ表面位置を法線方向に Thickness Min〜Max の範囲でオフセットし、厚みを持たせます。

- **入力:** Surface Position (Vector3), Surface Normal (Vector3), Thickness Min (Scalar), Thickness Max (Scalar)
- **出力:** 位置（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### ワールド CPU Particle

Emitter 行列 入力と Identity → 描画行列 を接続済みの編集可能な Graph Group です。発生点が Emitter に追従しつつ、発生済みパーティクルはワールド空間に留まります。

- **入力:** Emitter 行列 (Matrix4x4、例: 親の行列)
- **出力:** なし（ワールド空間に直接パーティクルを描画します）
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### ワールド GPU Particle

Emitter 行列 入力と Identity → 描画行列 を接続済みの編集可能な Graph Group です。発生点が Emitter に追従しつつ、発生済みパーティクルはワールド空間に留まります。

- **入力:** Emitter 行列 (Matrix4x4、例: 親の行列)
- **出力:** なし（ワールド空間に直接パーティクルを描画します）
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 位置や半径・サイズは呼び出し側定義の位置単位、Normal・Direction は無次元の単位ベクトルです。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### パーティクルの初期化

Spawn で、パーティクルの最初の値をまとめて決めます。Life は Life Min〜Life Max の乱数、Size は 1 ± Size Random の乱数を掛けた値、Color、Rotation は Rotation Min〜Max（度、出力はラジアン）の乱数、Inverse Mass は 1 / Mass です。出力を パーティクルステージ出力 につなぎます。寿命でサイズ と 速さでサイズ は同じサイズのばらつきを使います。

- **入力:** Life Min、Life Max（秒）、Size（Vector2、m）、Size Random（割合）、Color、Rotation Min / Max（度）、Mass。
- **出力:** Life、Size（Vector2）、Color、Rotation（ラジアン）、Inverse Mass。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** Life は秒、Size と Mass は m と kg、Rotation の入力は度で出力はラジアン。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速度を足す

Direction のまわりのコーンの中のランダムな向き（Cone Angle は度。0 でまっすぐ、180 で全方向）に、Speed Min〜Speed Max のランダムな速さの速度を足します。向きはコーンの中に均等に散らばります。

- **入力:** Velocity、Direction、Cone Angle（度）、Speed Min、Speed Max（m/s）。
- **出力:** 速度（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 点から速度を足す

Point から離れる向きに、Speed Min〜Speed Max のランダムな速さの速度を足します（負の速さで Point に向かいます）。

- **入力:** Position、Velocity、Point、Speed Min、Speed Max（m/s）。
- **出力:** 速度（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 寿命でサイズ

寿命に沿って Size を決めます。Size × パーティクルの初期化 と同じ乱数のばらつき × Lerp(Start Scale, End Scale, 正規化経過時間) × Scale Curve。毎ステップ最初のサイズから計算し直すので、掛け算がたまりません。

- **入力:** Size（Vector2、m）、Size Random、Start Scale、End Scale。Scale Curve（公開パラメーター）。
- **出力:** Size（Vector2）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 正規化経過時間は Age / Life の 0（誕生）〜1（消滅）。フェードは寿命に対する割合。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **Scale Curve:** 正規化経過時間（0 = 誕生、1 = 消滅）に沿ってサイズに掛けます。

### 寿命で色

寿命に沿って Start Color から End Color へ変えます。間に色のキーを置けば、その色を通ります。アルファは最初の Fade In で現れ、最後の Fade Out で消えます（寿命に対する割合。0 で無効）。さらに Alpha Curve を掛けます。

- **入力:** Start Color、End Color、Fade In、Fade Out（寿命の割合）。色のキー、キーの間、Alpha Curve（公開パラメーター）。
- **出力:** Color。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 正規化経過時間は Age / Life の 0（誕生）〜1（消滅）。フェードは寿命に対する割合。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **色のキー:** 誕生（0）から消滅（1）までの色です。最初のキーが Start Color、最後のキーが End Color で、その間に 14 個まで足せます。
- **キーの間:** 2 つのキーの間の色の変わり方です。線形は一定、滑らかはキーの近くでゆっくり、ステップは次のキーまで変わりません。
- **Alpha Curve:** 正規化経過時間（0 = 誕生、1 = 消滅）に沿ってアルファに掛けます。

### 寿命でアルファ

Color の RGB はそのまま、アルファを Opacity × フェード × Alpha Curve にします。最初の Fade In で現れ、最後の Fade Out で消えます（寿命の割合。既定は寿命全体で消えていきます）。

- **入力:** Color、Opacity、Fade In、Fade Out（寿命の割合）。Alpha Curve（公開パラメーター）。
- **出力:** Color。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 正規化経過時間は Age / Life の 0（誕生）〜1（消滅）。フェードは寿命に対する割合。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **Alpha Curve:** 正規化経過時間（0 = 誕生、1 = 消滅）に沿ってアルファに掛けます。

### 寿命で速度

寿命に沿って Start Velocity から End Velocity へ変わる追加の速度で Position を動かします。追加の速度はパーティクルの Velocity には残らないので、重力やドラッグには影響しません（ほかのエンジンの Velocity over Lifetime と同じです）。

- **入力:** Position、Start Velocity、End Velocity（m/s）、Delta。
- **出力:** 位置（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 寿命で回転

寿命に沿って Rotation を Start から End（度）へ変えます。出力は パーティクルステージ出力 用のラジアンです。

- **入力:** Start、End（度）。
- **出力:** Rotation（ラジアン）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 正規化経過時間は Age / Life の 0（誕生）〜1（消滅）。フェードは寿命に対する割合。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 回転の速さ

毎ステップ、Rotation を Rate（度/秒）とパーティクルごとの乱数 ± Rate Random だけ回します。

- **入力:** Rotation（ラジアン）、Rate、Rate Random（度/秒）、Delta。
- **出力:** Rotation（ラジアン）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速さでサイズ

速さが Speed Min から Speed Max になるにつれて、Size を Scale at Min から Scale at Max 倍にします。

- **入力:** Velocity、Size（Vector2）、Speed Min、Speed Max（m/s）、Scale at Min、Scale at Max。
- **出力:** Size（Vector2）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速さは m/s。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速さで色

速さが Speed Min から Speed Max になるにつれて、Slow Color から Fast Color へ変えます。

- **入力:** Velocity、Slow Color、Fast Color、Speed Min、Speed Max（m/s）。
- **出力:** Color。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速さは m/s。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速度の制限

速さを Max Speed 以下にします。Dampen 1 ですぐに抑え、小さい値では毎ステップその割合だけ近づけます。

- **入力:** Velocity、Max Speed（m/s）、Dampen（0〜1）。
- **出力:** 速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速度の継承

エミッターの速度 × Amount を足します。エミッターの速度は Emitter 入力 の 差分行列 と デルタ時間 から求めます。Spawn で使うと、動くエミッターのパーティクルがその動きを受け継ぎます。

- **入力:** Velocity、Amount。
- **出力:** 速度（Vector3）。
- **フェーズ:** 初期化／呼び出し側が選ぶフェーズ
- **単位:** 速度は m/s、角度は度、Delta は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 距離で発生

Emission のモジュールです。エミッターが 1 m 動くごとに Per Metre 個のパーティクルを出します（Emitter Context から測ります）。1 秒あたり最大 Max Rate 個です。累積生成数 を Spawn requests に足します（たとえば 連続放出 Emitter の隣の Add で）。

- **入力:** Per Metre（個/m）、Max Rate（個/秒）。
- **出力:** 累積生成数（Scalar、連続放出 Emitter と同じ）。
- **フェーズ:** Emission グラフ
- **単位:** 距離は m、レートは 1 秒あたり。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 点への引力

Velocity を Point の方へ Strength（m/s²）で引き寄せます。Radius が 0 より大きいと、Radius で 0 になるように弱まります。

- **入力:** Position、Velocity、Point、Strength（m/s²）、Radius（m、0 で減衰なし）、Delta。
- **出力:** 速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は位置単位/秒、加速度は位置単位/秒²、delta time は秒です。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 球の中で消す

球の中にいる間（Invert が 1 なら外にいる間）、Life を 0 にしてパーティクルを消します。

- **入力:** Position、Life、Center、半径（m）、Invert（0 か 1）。
- **出力:** Life。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 位置と大きさは m。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 箱の中で消す

箱の中にいる間（Invert が 1 なら外にいる間）、Life を 0 にしてパーティクルを消します。Half Size は各軸の箱の大きさの半分です。

- **入力:** Position、Life、Center、Half Size（m）、Invert（0 か 1）。
- **出力:** Life。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 位置と大きさは m。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### カメラ方向へずらす

Render Graph のモジュールです。描く Position をカメラの方へ Offset m ずらします（メッシュの手前に出す光、壁にめり込まないスプライト）。シミュレーションは変わりません。

- **入力:** Position（ワールドのエフェクト空間）、Offset（m）。
- **出力:** 位置（Vector3）。
- **フェーズ:** Render Graph
- **単位:** 距離は m、レートは 1 秒あたり。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 波形

時間とともに揺れる値を出します。サイン、三角、矩形、のこぎりの形に、振幅を掛けてオフセットを足します。0 から 1 の値にするには、両方を 0.5 にします。Time に線がないときは、エフェクトの時間を使います。パーティクルの一生に合わせた波には、「パーティクルの経過時間」をつなぎます。

- **入力:** Time（既定値：エフェクトの時間）、Frequency、Phase、Amplitude、Offset。Shape は設定です。
- **出力:** Value：形 × Amplitude + Offset。どの形も −1 から 1 まで動きます。
- **フェーズ:** どのグラフでも使用可（GPU でも）
- **単位:** Time は秒、Frequency は 1 秒あたりの波の数、Phase は周（1 で 1 つの波）。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 1 つずつ順番に

たくさんのものを順番に動かします。Amount は、自分の番の前は 0、終わると 1 で、その間は増えていきます。番は、前のものより Delay だけ遅れて始まります。Time に時間、Number に何番目かをつなぎます。

- **入力:** Time、Number、Delay、Duration。
- **出力:** Amount（0〜1）。
- **フェーズ:** どのグラフでも使用可（GPU でも）
- **単位:** Time、Delay、Duration は秒。Number は 0 から。Amount は 0〜1。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 水に入ったら消す

Fluid 3D の水の中に入ると、Life を 0 にしてパーティクルを消します。パーティクルの Position で水を読む World Field の Density をつなぎます。しぶきは水面から生まれるので、生まれてから Not Before 秒までは消しません。

- **入力:** Density、Life、Water From、Not Before。
- **出力:** Life。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** Water From は 0〜1（1 ですべて水）。Not Before は秒。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 高さを保つ

速度から上下の分を抜きます。煙や土ぼこりが、低く平らなまま広がります。力を足したあと、最後に置きます。Strength が 1 より小さいと上下の速さが少し残り、毎ステップ減っていきます。

- **入力:** Velocity、Strength。
- **出力:** 速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** Strength は 0〜1（1 で上下の速さなし）。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 距離で消す

Render Graph のモジュールです。Point からの距離で、薄くしたり縮めたりします。Full At ではそのまま、Gone At で消えます。Gone At を Full At より小さくすると、点の近くで消えます。Color と Size は、使うほうだけつなぎます。Update では Amount だけを使い、毎ステップ作り直す色に掛けてください。そうしないと、薄さが積み重なります。

- **入力:** Position、Color、Size、Point、Full At と Gone At（m）。
- **出力:** Amount（0〜1）、Color、Size。
- **フェーズ:** Render Graph
- **単位:** 距離は m、レートは 1 秒あたり。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### またたき

Render Graph のモジュールです。アルファが下がって、また戻ります。火花や星に使います。Variation で、粒ごとに時期と速さが少しずつずれます。0 なら、すべてが同時にまたたきます。

- **入力:** Color、Times per Second、Strength、Variation。
- **出力:** Amount（0〜1）、Color。
- **フェーズ:** Render Graph
- **単位:** Times per Second は 1 秒あたりの回数。Strength と Variation は 0〜1。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 地面に寝かせる

スプライトの Render Graph 用です。スプライトを地面に寝かせます。輪、魔法陣、平らな煙に使います。Right と Upを描画出力につなぎます。Rotation で地面の上を回ります。つながなければ、粒の Rotation です。床とちらつくときは、粒を 0.02 m ほど上げてください。

- **入力:** Rotation。
- **出力:** Right、Up。
- **フェーズ:** Render Graph
- **単位:** Rotation はラジアン。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 速さで伸ばす

スプライトの Render Graph 用です。スプライトが速度の向きに寝て、速いほど長くなります。火花や雨に使います。Right、Up、Sizeを描画出力につなぎます。Length per m/s が 0.05 なら、20 m/s で 2 倍の長さです。Front End が 0 なら真ん中、1 なら先の端が粒の位置に来ます。1 にするときは Position もつなぎます。Size、Position、Rotation は、つながなければ粒の値です。

- **入力:** Size、Position、Rotation、Length per m/s、Front End。
- **出力:** Right、Up、Size、Position。
- **フェーズ:** Render Graph
- **単位:** Length per m/s は、もとの長さの何倍ぶん伸びるか。Front End は 0〜1。Rotation はラジアン。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### モデルを対象に向ける

モデルの Render Graph 用です。モデルの Z を Target に向け、Y は上のままにします。3 つの軸を描画出力につなぎます。Position は、つながなければ粒の位置です。

- **入力:** Position、Target。
- **出力:** X・Y・Z の軸（Vector3）。
- **フェーズ:** Render Graph
- **単位:** 距離は m、レートは 1 秒あたり。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。

### 雪の結晶

計算で育つ雪の結晶です。「繰り返す」をオンにした Procedural Texture で使います。Color、Start、Next を、結果ノードの Color、「最初の絵」、「次の絵」につなぎます。結果ノードでは、「回数」を 100000、「マスの数」を 162、「ミラー」を「六方向」、「絵の枚数」を「結晶の数」と同じにします。計算は書き出しのときに行います。

- **入力:** なし
- **出力:** Color、Start、Next
- **フェーズ:** 書き出し時
- **単位:** UV 0～1
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **シード:** 数を変えると、別の結晶になります。0～4095 です。
- **種類:** 「いろいろ」では、結晶ごとに天気が違います。板、星、シダのどれかだけにもできます。
- **天気の変化:** 結晶が育つ間に、天気が何回変わるかです。多いほど細かい模様になります。
- **結晶の数:** テクスチャに並べる結晶の数です。結果ノードの「絵の枚数」も同じ数にします。
- **マスの数:** 結果ノードの「マスの数」と同じ数です。少ないほど早く終わり、粗くなります。

### 雪の結晶の見た目

「雪の結晶」のテクスチャに、光と色をつけます。Procedural Material で使います。Color を結果ノードに、テクスチャをマテリアルのスロットにつなぎます。どの結晶か、どれだけ回すか、左右を反転するかは、パーティクルのシードで決まります。

- **入力:** マテリアルのテクスチャ 0、パーティクルのシード
- **出力:** Color
- **フェーズ:** ピクセルごと
- **単位:** UV 0～1
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **成長:** 0 はまだ何もなく、1 は完成した結晶です。パーティクルの年齢をカーブに通してつなぐと、育っていきます。
- **回転:** 結晶を回します。1 で 1 回転です。スプライトを回すのと違い、光の向きは変わりません。
- **光の向き:** 絵の中で光が来る方向です。X が右、Y が上です。
- **色:** 氷の明るい側の色です。アルファは不透明度です。
- **新しい氷:** いま育っているふちの明るさです。
- **結晶の数:** 「雪の結晶」の「結晶の数」と同じ数です。
- **小さな点にする大きさ:** 画面でこのピクセル数より小さい結晶は、細い腕がちらつくので、やわらかい点として描きます。0 にすると、点にしません。

### トゥーンの塗り分け

光と影をはっきりした段に塗り分け、縁をきれいに切り抜きます。トゥーン調の煙に使います。スプライトでも流体でも同じノードです。煙の濃さを「濃さ」に、「色」を結果につなぎます。

- **入力:** 濃さ、明るさ
- **出力:** 色。光の段（0～1）は、自分のカラーランプにつなげます
- **フェーズ:** ピクセルごと
- **単位:** UV 0～1
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
- **濃さ:** その場所の煙の濃さです。絵か、流体の FieldOutput の青（チャンネル 2）をつなぎます。つながないと、どこも濃さ 1 です。
- **明るさ:** 起伏のない場所に当たる光の強さです。0 が影、1 が光です。モデルでは、面の向きと光の方向の内積をつなぎます。
- **光の角度:** 絵の中で光が来る方向です。単位は度で、0 が右、90 が上、180 が左です。
- **光までの距離:** 光のほうへどれだけ離れた場所の濃さと比べるかを、絵の大きさに対する割合で決めます。大きいほど影が広くなります。
- **起伏:** 濃さの違いを、どれだけ強く光と影にするかです。0 で平らになります。
- **段数:** 影から光までの色の数です。
- **縁のやわらかさ:** 段の境目と、切り抜いた縁のやわらかさです。0 でくっきりします。
- **切り抜く濃さ:** 濃さがこれより低い場所は描きません。
- **影の色:** いちばん暗い色です。アルファは不透明度です。
- **光の色:** いちばん明るい色です。アルファは不透明度です。

### 水面に浮かべる

パーティクルを水に浮かべます。Fluid 3D の水と一緒に流れ、水面より上なら下へ、下なら上へ動きます。パーティクルの Position で水を読む World Field の Velocity と Density をつなぎます。出てきた Velocity × ステップを Position に足します。

- **入力:** Water Velocity、Density、Hold Speed。
- **出力:** 速度（Vector3）。
- **フェーズ:** 更新ステップ（呼び出し側が実行）
- **単位:** 速度は m/s。Density は 0〜1（1 ですべて水、0.5 が水面）。Hold Speed は水面へ向かう速さ。
- **状態:** ステートレス。隠れたパーティクル状態、スケジューラー、乱数 seed はありません。
- **バックエンド:** 汎用グラフ bytecode / ポータブル C++ Core。ホスト描画は別経路です。
