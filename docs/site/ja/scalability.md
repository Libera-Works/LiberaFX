---
title: 品質とプラットフォームの上限
---

[ホーム](index.md) · [接続からゲームでの再生まで](production-workflow.md) · [SDK・ランタイムの詳細](engine-integration.md)

# 品質とプラットフォームの上限

1 つのエフェクトパッケージがすべてのプラットフォームで動きます。どれだけの処理をするかは、次の 2 つで決まります。

- **品質ティア**（5 つの枠。プロジェクトが名前を変えなければ Low・Medium・High・Ultra・Cinematic）は、実行中にゲームが渡します。LIBERA FX は独自のティアを持ち、エンジンの品質設定は読みません。ティアごとに何を変えるかは、エフェクト作者が **スケーラビリティ** ノードで決めます。
- **プラットフォームプロファイル**（`.lfxprofile`）は、ゲームチームがプラットフォームごとに書く上限です。エフェクトの数、メモリ、パーティクル数を決めます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## エフェクトアーティスト向け：スケーラビリティノード

![品質ティア（Low〜Cinematic）のライブ切り替えと .lfxprofile によるプラットフォーム上限](../images/diagrams/scalability-tiers.png)

弱いハードウェアで下げてよい数値（スポーンレート、バースト数、サイズ、ノイズの細かさなど）に **スケーラビリティ**（Logic グループ）をつなぎ、インスペクターでティアごとの値を入れます。出力はティアにその場で追従します。プレイヤーが品質設定を変えると、次のステップから新しい値を使います。再起動も引っかかりもありません。

- ゲームがティアを渡す前は **High** を使います。
- **品質ティア**（同じく Logic）は、ティアを数値で出します（0 Low、1 Medium、2 High、3 Ultra、4 Cinematic）。1 つの値で足りないときは比較と組み合わせます。
- バッファは最大のサイズのままです。ティアを下げると使う量が減るだけで、再確保は起きません。
- Signal の行き先を品質で決めるには、**品質ティア** を **数値比較** につなぎ、その **Condition** を [**分岐**](signals-and-lifecycle.md) につなぎます。以前のエフェクトの **品質による分岐** は今までどおり動きます。

### GPU パーティクルで使う {#in-gpu-particles}

GPU で動かす [Particle](gpu-particles.md) カードの Spawn と Update のグラフでも、同じ 2 つが使えます。

- **スケーラビリティ（Scalability）** は入力を持ちません。インスペクターで 5 つの値を入れると、CPU のときと同じくティアにその場で追従する Scalar を出します。
- **Uniformを読む → 品質ティア** は、ティアを Scalar で出します（0 Low … 4 Cinematic）。
- ゲームがティアを渡す前は、CPU と同じく **High** を使います。
- 容量は作者が決めた最大のままです。スケーラビリティ（Scalability）は容量ではなく、ステップごとの処理（サイズ、寿命、ノイズの細かさなど）に使います。

### Render Graph で使う {#in-render-graphs}

レンダラーの [Render Graph](render-graph.md) でも、CPU・GPU どちらのレンダラーでも **Scalability** と **品質ティア** を使えます。シミュレーションと同じティアに追従するので、サイズや色、フェードを品質設定に合わせて下げられます。ゲームがティアを渡す前は **High** を使います。

Custom Topology のルールグラフでは使えません。GPU で動かす Particle ではエフェクトのコンパイル時にエラーになり、CPU パーティクルでは常に High の値になります。

### エディタでティアを試す

タイムラインのバーに **品質** の選択があります。「ゲーム」はゲームが LIBERA FX に渡すティアを使います。ティアを選ぶと、接続中のすべてのエンジンがそのティアで動きます。ゲームの設定を触らずに、Low と High を見比べられます。一覧には、プロジェクトで使うティアがプロジェクト設定の名前で並びます。プレビュー中のエフェクトは最初のパーティクルからそのティアで動き、エディターとの接続が切れるとエンジンはゲームのティアに戻ります。

### プロジェクトでのティアの名前

プロジェクト設定ファイル（**プロジェクト設定**、`project.lfxsettings`）で、5 つのティアの枠に名前を付け、プロジェクトで使う枠と既定のティアを決めます。例：Low、Medium、High、**Epic**、Cinematic は使わない。名前は人のためのもので、パッケージとゲームは枠の番号（0〜4）だけを使います。

## プログラマー向け：プラットフォームプロファイル

プロファイルは小さなテキストファイルです。Core が読み込むので、同じファイルが Unreal・Unity・Godot で使えます。

```ini
; LIBERA FX platform profile
[profile]
name = Handheld
defaultTier = Medium           ; ゲームがティアを渡すまで使う

[limits]
maxEffects = 256
maxActivePerTemplate = 16
memoryPerTemplateKiB = 2048
preparedHostPool = 128
preparedPoolMemoryMiB = 64
preparedPoolIdleTrimSeconds = 30
maxCpuParticles = 20000
maxGpuParticles = 200000
fluidMemoryMiB = 64
fieldMemoryMiB = 32
constraintIterations = 8
signalValuesPerFrame = 256

[tier.Low]                     ; このティアだけにかける上限
maxCpuParticles = 8000
```

- `;` か `#` で始まる行はコメントです。` ;` や ` #` より後ろもコメントになります。
- 65536 より大きい `maxEffects` と `preparedHostPool`、4096 より大きい `maxActivePerTemplate` は、その上限の数として扱い、警告を出します。
- プロファイルに書かれていないキーは、エンジンやコンポーネント側の値のままです。
- 知らないセクションやキーは警告にとどめるので、新しいプロファイルも古いランタイムで読めます。値の書き方が正しくないときはエラーになり、行番号を示します。
- このリリースでプロファイルが置き換えるのは、**最大エフェクト数**（共有エフェクトワールド）、**準備済みホストのプールの上限**（`preparedHostPool`: 1 つのプールが拡張する最大の再生数、既定 1024）、**準備済みプールのメモリー**（`preparedPoolMemoryMiB`: ワールド内の全プールの合計。[再生領域の事前確保](engine-integration.md#prepared-playback) を参照）、増えたプールの**自動の縮小**（`preparedPoolIdleTrimSeconds`: 使用中の数が最初の数以下のまま経過した秒数。未設定なら無効）、**テンプレートごとの最大同時数**、**テンプレートごとのメモリ予算**、**1 フレームに受け付ける、値を持つシグナルの発火数**（`signalValuesPerFrame`: 1〜65536、既定 256。エフェクト 1 つが 2 回の advance のあいだに受け付ける数。発火はためずにその場で実行するので、増やしてもメモリーは増えず、増えるのは発火した分の処理だけ。独自エンジンは `LIBERA_PROFILE_SIGNAL_VALUES_PER_FRAME` で読み、`libera_spawnable_host_set_signal_values_per_frame` に渡します（使っている上限は `libera_spawnable_host_signal_values_per_frame` で読み返せます）。[エフェクトを増やさずに出す](emit-without-new-effects.md) を参照）、**流体の格子のメモリー**（`fluidMemoryMiB`、[流体の格子を事前に確保する](engine-integration.md#preallocate-fluid-grids) を参照）です（その他のキーも検証されます）。

### プロファイルを読み込む

| エンジン | 方法 |
|---|---|
| Unreal | プロジェクトの `Config` フォルダに `LiberaFx.lfxprofile` を置くか、起動時に `SetLiberaRuntimeProfileText` を呼びます（プラットフォームごとに切り替えるなど）。 |
| Unity | `.lfxprofile` ファイルを `Assets` フォルダに置き（Unity が TextAsset として取り込みます）、`LiberaFxEffect` の **Runtime Profile** に割り当てるか（ゲームのすべてのエフェクトに効きます）、起動時に `LiberaFxRuntimeProfile.SetText` を呼びます。 |
| Godot | エフェクトプレイヤーの **runtime_profile** にファイルのパス（例：`res://LiberaFx.lfxprofile`）を設定します（ゲームのすべてのエフェクトに効きます）。書き出したゲームには、プロジェクトの `.lfxprofile` ファイルがすべて入ります（`.gdignore` のあるフォルダのものを除く）。 |

ゲームが使うプロファイルは 1 つです。複数のエフェクトに付けるときは、すべて同じファイルにしてください。最初のものが、そのエフェクトがある間は使われ、違うものは使われず、ログに出ます。Unity の `LiberaFxRuntimeProfile.SetText` は、エフェクトに付けたプロファイルより優先されます。

### Spawnable Group の上限 {#group-limits}

エフェクトのコンポーネントにも、Spawnable Group の安全のための上限が 2 つあります。既定の 0 はランタイム自身の上限を使います。プラットフォームプロファイルに値があれば、そちらが優先されます。インスタンスの数は、ランタイムの上限がいちばん高い値なので、設定では低くすることだけができます。変えた値は次の再生から効きます。

| 上限 | Unreal と Unity | Godot | プロファイル |
|---|---|---|---|
| 1 つのグループの、同時に生きているインスタンスの数 | **Max Active Per Template** | `max_active_per_template` | `maxActivePerTemplate` |
| グループのインスタンスが使うメモリ | **Memory Budget Bytes Per Template**（バイト） | `memory_budget_bytes_per_template`（バイト） | `memoryPerTemplateKiB`（KiB） |

グループが上限に達したときに出ないのは、新しいインスタンスだけです。エフェクトも、生きているインスタンスもそのまま続き、空きができれば新しいインスタンスがまた出ます。エンジンは、エフェクトごと、上限の種類ごとに 1 回だけ警告をログに出し、グループの名前、上限、その上限を決めている設定を示します。ライブプレビューでは、LIBERA FX が同じ警告を、出なかったインスタンスの数と一緒に表示します。エフェクトの統計（Unreal では `GetStatistics`、Unity では `Statistics`、Godot では `get_statistics`）は、これらのグループを **Group Limits**（`GroupLimits`、`group_limits`）に並べ、`groupInstanceRejects` と `groupMemoryRejects` で数えます。

上限に達したら、まずグループに **寿命** があるか、出す頻度に対して長すぎないか、グループの中のグループが掛け算で増えていないか（10 × 10 × 10 で 1000 個になります）を確かめてください。

### 品質ティアを渡す {#provide-the-quality-tier}

ティアはゲームが渡します。0〜4（枠の番号）、-1 は未提供です。LIBERA FX はエンジンの品質設定を読みません。エンジンの設定（Unreal の `sg.EffectsQuality` や Unity の品質レベルなど）に合わせたいゲームは、自分のコードで対応づけて結果を渡します。

| エンジン | ゲームからの渡し方 |
|---|---|
| Unreal | `Set Libera Quality Tier`（Blueprint、`ULiberaQualityLibrary`）またはコンソール変数 `libera.QualityTier`。 |
| Unity | `LiberaFxQuality.Tier = 2;` |
| Godot | `LiberaFxQuality.set_tier(2)`。エフェクトプレイヤー自身の **quality_tier_override**（0〜4）は、そのプレイヤーだけ上書きします。 |

ゲームが何も渡さないときは、プロファイルの `defaultTier`、次にプロジェクトの既定のティア（**設定 ▸ プロジェクト ▸ 品質とLOD**。コンパイル時に各エフェクトに保存されます）、それもなければ **High** を使います。品質による分岐、スケーラビリティ、LODの帯はすべてこのティアを使います。

ティアとカメラ距離ごとにどのレンダラーを描画するかは、エフェクトごとに [Quality and LOD](quality-lod.md) のページで決めます。

### バジェット (任意) {#budget}

バジェットのキーがなければバジェットはありません (既定)。どのエフェクトも動きます。共有エフェクトワールドに上限を守らせるには、次のどれかを書きます。値は整数か `unlimited` で、書かないキーは無制限です。

```ini
[limits]
budgetEffects = 200            ; 同時に動けるエフェクトインスタンス数
maxCpuParticles = 20000        ; 動いているエフェクトの CPU パーティクル数
maxGpuParticles = unlimited    ; GPU パーティクルの枠

[budget.Ambient]               ; バジェットグループ (名前はプロジェクト設定で決める)
effects = 40
cpuParticles = 4000            ; gpuParticles も可。数値のないグループは無制限

[tier.Low.budget.Ambient]      ; ティアごと
effects = 10

[tier.Cinematic]
budgetEffects = unlimited
```

上限を超えている間は、重要度の低いエフェクトから、各エフェクトの**バジェット超過時**の設定どおり非表示か停止にします ([Quality and LOD](quality-lod.md#budget))。距離にはエンジンがゲームのカメラを渡します。テクスチャーに描くカメラも含みます。ゲームはインスタンスの優先度を上書きでき (`libera_spawnable_host_set_budget_priority`)、状態とワールドの使用量を読めます (`libera_spawnable_host_budget`、`libera_effect_world_budget_usage`、グループごとには `libera_effect_world_budget_groups` と `libera_effect_world_budget_group_usage`)。バジェットを外す (プロファイル 0) と、減らされていたインスタンスはすべてすぐに戻ります。エディターの統計カードで、プロファイルのバジェットが 1 つのエフェクトをどう扱うかを確認できます ([Quality and LOD](quality-lod.md#budget))。

### 入りきらないとき

システムの容量を超えたパーティクルのスポーンと、キューを超えたパーティクルのイベント・シグナルは、**捨てて数えます**。エフェクトは動き続けます。各エンジンは、エフェクトと種類ごとに最初の 1 回だけ警告を出します。ドロップ数の取得 API は [SDK・ランタイムの詳細](engine-integration.md) を参照してください。格子が `fluidMemoryMiB` を超える流体は始まらず、同じように数えます。

## 誰も見ていない描画 {#unseen-draws}

LIBERA FX はカリングを自分ではせず、すべてのカメラ・画面分割・遮蔽物を知っているエンジンに任せます。その代わりに、
エンジンから描画カードごとに「描かれたか」を受け取り、誰も見ていない描画の準備をやめます。

- **2 フレーム続けて**描かれなかったカードは**省きます**。描画用の Render Graph を評価せず、インスタンスの書き込みと
  転送もしません。1 フレームだけ見えなかった場合（カメラの切り替えなど）は省きません。
- **シミュレーションは止めません**。パーティクルは普段どおり生まれ、動き、消え、イベントを送るので、もう一度見えたときに
  正しい状態になっています。シミュレーションを遅くするかどうかは、可視性ではなく品質ティアとスケーラビリティが決めます。
- もう一度見えたカードは、そのフレームのうちに作り直します。Unreal では、戻った最初の 1 フレームが、最後に作ったときの姿
  （最大 8 フレーム前）で描かれることがあり、次のフレームからは最新になります。
- 省いている間も **8 フレームに 1 回**は作ります。これでバウンズがパーティクルについていき、パーティクルが視界に入ったことを
  エンジンが判断できます。
- 省く対象は、CPU・GPU パーティクルの Sprite・Model・Metaball カード、CPU のリボン、Direct Draw の Sprite・Model カードです。
  リボンの Trail と線のつながりは動き続け、描くための帯だけを作りません。GPU のリボン、Render Texture スロットへの描画、Fluid の面、デバッグ描画は常に作ります。GPU カードは、バウンズが
  **Fixed** のときだけ省きます。Fixed でない GPU カードは世界全体を覆うので、常に見えている扱いになります。

各エンジンには、デバッグ用にこの動作を止めるスイッチと、カードごとの状態（`drawn`、`unseen`、`skipped (not visible)`、`off (quality/LOD)`）の
一覧があります。[SDK・ランタイムの詳細](engine-integration.md#unseen-draws) を参照してください。
