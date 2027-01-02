---
title: 制限とコスト
---

[ホーム](index.md) · [接続からゲームでの再生まで](production-workflow.md) · [SDK・ランタイムの詳細](engine-integration.md)

# 制限とコスト

LIBERA FX は、エフェクトにどれだけコストがかかっているか、どの制限に当たったかを示します。黙って処理を間引くことはありません。落としたスポーン、切り詰めた Field、省いた描画はすべて数えられ、その原因になった制限の名前が付きます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 制限の 3 つの種類

制限はどれも 1 つの種類に属します。コンパイルエラー、エディターの診断、エンジンの実行時警告の末尾には、`[limit render-scope-draws: temporary limit]` のように制限の ID と種類が付きます。

| 種類 | 意味 | 対処 |
| --- | --- | --- |
| **temporary limit**（一時的な制限） | LIBERA FX が当面決めている大きさで、あとで引き上げます。 | 引き上げられるまでは、処理を分けてください（スコープを増やす、1 つのスコープの描画を減らすなど）。 |
| **feature not available yet**（未実装の機能） | その機能が、このエンジンやこの場所ではまだありません。 | 別のノードや別のエンジンを使ってください。機能が入ると制限はなくなります。 |
| **real constraint**（本当の制約） | メモリ、エンジンやグラフィックス API の制限、インデックスの大きさ、設定した容量です。 | 処理を減らすか、容量やプラットフォームプロファイルの上限を上げてください。 |

エディターの **プレビュー** ペインの **統計と制限 → 制限** に、すべての制限が並びます。AI クライアントは `libera_limits` で同じ一覧を読めます。

| 制限 ID | 種類 | 値 |
| --- | --- | --- |
| `cpu-particle-capacity` | 本当の制約 | CPU で動かす各 Particle カードの容量：最大 1,000,000 粒、容量いっぱいで最大 512 MiB（粒の列、バッチで動かない Spawn / Update ステージの粒ごとの VM、使うときは近傍・パス・Constraint のデータ）。超えるシステムは開始せず、再生の呼び出しが *InsufficientWork* を返します。 |
| `cpu-particle-signal-queue` | 本当の制約 | システムのシグナルキューの容量（メモリを使うのはシグナル入力があるシステムだけ） |
| `field-max-sources` | 本当の制約 | Field の Max Sources。[Derived Field と Line Velocity Field](fields.md) は 4,096 点 |
| `particle-field-points` | 本当の制約 | Particle Field 1 つにつき 65536 パーティクル |
| `gpu-point-set-points` | 本当の制約 | GPU のパーティクルの点 / Topology Points 1 つにつき 65536 点・65536 線分 |
| `event-points-per-frame` | 本当の制約 | イベントの点で、CPU パーティクルシステム 1 つ、または Constrain Points のある Point Set 1 つにつき 1 フレーム 4096 件。それを超えた分は捨てて数える |
| `event-names` | 本当の制約 | イベント名は、CPU または GPU のパーティクルシステム 1 つにつき 8 個。名前のない「イベントを発行」も 1 個と数えます（イベントの点） |
| `game-signal-values-per-frame` | 本当の制約 | [値を持つシグナル](game-io.md#signal-values)の発火は、エフェクト 1 つにつき 1 フレーム 256 回まで（プラットフォームプロファイルの `signalValuesPerFrame` で 1〜65536 に変更可）。超えた呼び出しは *QueueRejected* を返し、何も実行せず、数えられる（`signalValueRejects`） |
| `signal-properties-per-effect` | 本当の制約 | ゲームがまだ受け取っていない [Signal の出力プロパティ](game-io.md#signal-properties)は、エフェクト 1 つにつき数値 65,536 個（512 KiB）、グローバルゲーム I/O のストア 1 つにつき 1,048,576 個（8 MiB）まで。超えた Signal は出力プロパティなしで届き、数えられる（`signalPropertyDrops`、ストアでは `droppedProperties`） |
| `global-signals-waiting` | 本当の制約 | ゲームが送ったグローバルゲーム I/O の Signal は、進めないワールドや、1 フレームで受け取りきれないエフェクトに 1,024 個まで待たせておける。残るのは新しいもので、古いものは捨てて数える（ストアの統計の `droppedSignals`） |
| `group-instances` | 本当の制約 | 1 つの Spawnable Group が同時に動かせるインスタンスは、1 つのエフェクトの中で合計 4096 まで（**Max Active Per Template** でもっと低くできます）。超えた Spawn は作られず、数えられます。エフェクトは続きます。 |
| `group-memory` | 本当の制約 | 1 つの Spawnable Group のインスタンスが使うメモリは 4 MiB まで（既定。パーティクルは含みません）。メモリが残っていない Spawn は作られず、数えられます。エフェクトは続きます。 |
| `vertex-animation-size` | 本当の制約 | テクスチャで動くモデル 1 つにつき、1024 テクセルの行が 8192 行、4096 フレーム、262144 頂点、1048576 三角形、65536 部品 |
| `field-grid-cells` | 本当の制約 | 1 軸 64 セル、全体で 32768 セル |
| `sdf-grid-cells` | 本当の制約 | 1 軸 256 セル、1 つの [SDF Field](fields.md#surfaces-sdf-field) の形状すべてで 262144 セル |
| `fields-per-effect` | 本当の制約 | 256 Field |
| `constraint-shapes` | 本当の制約 | Constraint 1 つにつき [Constraint Shape](constraints.md#constraint-shapes) 8 つ |
| `fluid-memory-cap` | 本当の制約 | プラットフォームプロファイルの `fluidMemoryMiB`（[品質とプラットフォームの上限](scalability.md)） |
| `fluid-light-grid-cells` | 本当の制約 | [Fluid 3D に当たる光](fluid.md#light)：1 軸 64 セル、全体で 32768 セル、最大 512 KiB。大きな Fluid では影がやわらかくなります。光を当てなければ格子も負荷もありません |
| `gpu-particle-capacity` | 本当の制約 | GPU で動かす各 Particle カードの容量 |
| `gpu-registers` | 本当の制約 | コンパイルされた GPU ステージあたり 512 ワードのレジスタ（Float は 1 ワード、Float3 は 3 ワード。読まれなくなった値のワードは再利用され、定数はレジスタを使わない） |
| `gpu-texture-slots` | 本当の制約 | GPU で動かす Particle 1 つにつきテクスチャ 4 枚（Scene Depth が 1 枚使います。Field は使いません） |
| `unreal-srv-64` | 本当の制約 | シェーダーステージあたり 64 SRV（GPU で動かす Particle は 8） |
| `unity-d3d11-uav-8` | 本当の制約 | D3D11 のコンピュートカーネルあたり 8 UAV（GPU で動かす Particle は 4） |
| `generated-draw-bindings` | 本当の制約 | スコープあたり 64 の生成描画テクスチャ |
| `gpu-particle-stride` | 本当の制約 | GPU パーティクル 1 粒につき 512 バイト（カスタム属性を含む） |
| `gpu-work-budget` | 一時的な制限 | GPU プログラム 1 つにつき 256 MiB |
| `effect-gpu-memory` | 本当の制約 | 1 つのエフェクトの中で生きているもので、GPU のメモリ 512 MiB。もっと必要なエフェクトは止まり、ログにエフェクトの名前、必要だった量、上限が出ます。**数えるもの：** GPU パーティクル（Render Graph、リボン、Constraint、Point Set を含む）、流体、Procedural の Model、Material、Texture（テクスチャのピクセルを除く）。どのエンジンでも、合わせて 512 MiB です。1 つのモデルなど、エフェクトの複数のインスタンスが使うものは 1 回だけ数えます。Procedural のリソースは 1 つのスコープで 64 MiB までです。**数えないもの：** Procedural Texture のピクセル、自分で用意したテクスチャ、メッシュ、マテリアル、CPU パーティクル、並べ替えなどエンジンが描画に使う分。流体の数に上限はありません。書き出すときは、エフェクト本体と Spawnable Group を 1 つずつ、ランタイムと同じ計算で調べます（パーティクル、レジスター、パケット、Trail などのトポロジー、読み戻す表、流体）。1 つで上限を超えるとエラー、半分を超えると警告です。合計、同時に動く数、プロシージャルのリソースは調べません。プロジェクトの C++ ノードや GPU 演算子を使うものは、エラーは出ますが、警告は出ません |
| `render-scope-draws` | 一時的な制限 | レンダースコープあたり 128 描画 |
| `gpu-programs-per-scope` | 一時的な制限 | スコープあたり 16 GPU プログラム |
| `gpu-ribbon-draws` | 一時的な制限 | GPU で動かす Particle 1 つにつき Ribbon Renderer 8 つ |
| `gpu-interpolated-points` | 本当の制約 | [補間](particle-topology.md#interpolate) のあとの GPU リボン 1 本につき 1,048,576 点（容量 × つなぎ方の点の数 × 1 つなぎの分割数） |
| `gpu-ribbon-mesh` | 本当の制約 | **Engine Material** を付けた GPU リボン（Unreal では Procedural Material を付けたものも）1 本につき四角形 65,536 枚（容量 × つなぎ方の点の数 × 1 つなぎの分割数。十字のリボンはその 2 倍）。超えた分は描かず、ログにエフェクトごとに一度知らせます |
| `procedural-texture-size` | 本当の制約 | [Procedural Texture](procedural-resources.md) は一辺 8,192 ピクセルまで（グラフィックスメモリ 512 MiB）。デバイスの上限がこれより小さいこともあります |
| `pixel-program-rows` | 本当の制約 | Procedural Texture・Material のプログラムは 65,536 行（約 32,000 ステップ）まで。ノードの数に制限はありません |
| `repeated-picture` | 本当の制約 | Procedural Texture の[繰り返し](procedural.md#repeat-picture)は、一辺 256 マス、100,000 回、64 枚まで |
| `material-textures` | 本当の制約 | 12 つの [Procedural Material](procedural-resources.md) が読めるテクスチャは 12 種類まで。同じテクスチャを 2 か所で読んでも 1 つと数えます |
| `picture-line-pieces` | 本当の制約 | [線までの距離](procedural-resources.md#lines) ノード 1 つにつき、点から点までの線が 4,096 本まで |
| `procedural-model-size` | 本当の制約 | [Procedural Model](procedural-resources.md#merge-and-copy-to-points) 1 つにつき 65,536 頂点、131,072 三角形まで。再生中に変わるモデルは 16,384 頂点、32,768 三角形まで。使うメモリは 32 MiB まで。メッセージにノードの名前が出ます。ノードの数そのものに上限はありません |
| `procedural-resources` | 一時的な制限 | スコープあたり 64 Procedural のリソース |
| `composite-field-steps` | 一時的な制限 | Composite の連結は 8 段まで |
| `render-config-size` | 一時的な制限 | スコープあたり 4 MiB のレンダー設定 |
| `package-size` | 本当の制約 | 1 つのエフェクトにつき 512 MiB。エディタはこれより大きいパッケージを書き出さず、どのエンジンもインポートしません |
| `live-preview-size` | 本当の制約 | ライブプレビューでエンジンに表示できるエフェクトは 1 つにつき 128 MiB まで。どのエンジンでも同じです。これより大きいエフェクトは、書き出してインポートすれば使えます |
| `gpu-particle-counts` | 未実装の機能 | 生きている GPU パーティクル数は読み戻さない |
| `gpu-time-per-effect` | 未実装の機能 | GPU 時間はフレーム全体でのみ計測 |
| `rule-graph-tier` | 未実装の機能 | ルールグラフは品質ティア High を読む |

<a id="sorting-cost"></a>

### 並べ替えの費用

CPU の Sprite / Model レンダラーの **パーティクルの並べ替え**（[煙を奥から順に描く](cpu-particles.md#sort-particles)）は、
そのレンダラーの粒を毎フレーム CPU で並べ替えます。粒の数が増えなくなれば、新しいメモリーは確保しません。1 コアで測った値です
（[並べ替えの方法](cpu-particles.md#sort-method)）。

| 粒の数 | 正確 | セル（軸ごとに 8） | バケット（512） |
| --- | --- | --- | --- |
| 10,000 | 0.55 ms | 0.10 ms | 0.04 ms |
| 100,000 | 6.9 ms | 1.2 ms | 0.47 ms |
| 1,000,000 | 93 ms | 16 ms | 16 ms |

GPU の Sprite / Model レンダラーでは GPU で並べ替えます。**正確**：キーを作る 1 回と、短いパスを log2(N)·(log2(N)+1)/2 回です
（N は上限を 2 の累乗に切り上げた数。65,536 なら 136 回）。メモリーは 1 つあたり 8 バイトです。**セル** と **バケット**：上限に
かかわらず 5 回で、メモリーは粒 1 つあたり 4 バイトと数 KB の集計です。**しない** なら費用はかかりません。並べ替えは粒ごとなので、クロスした板ポリや
突き抜け合う粒は直せません（[並べ替えでは直せないもの](cpu-particles.md#sort-particles)）。

### 大きな半透明のスプライト

[Procedural Material](procedural-resources.md) はピクセルごとに絵を計算し直すため、大きな半透明のスプライトや、何枚も重なるスプライトでは負荷がずっと大きくなります。見た目に問題がなければ、スプライトレンダラーの **Material** ピンには何もつながないでください。組み込みの軽いスプライトで描かれます。

### CPU パーティクルのシーン深度

**シーンの深度に衝突**（[カメラに映っている物との衝突](cpu-particles.md#collide-with-the-scene-depth)）は、エンジンのワールドのどれかのエフェクトが使うまでは費用がかかりません。使うと、エンジンは深度パスのあとに小さなコンピュートパスを 1 つ（256 × 256 テクセルまで）と、1 フレームあたり 256 KiB までの非同期の読み戻しを足します。GPU を待つことはありません。CPU 側では、Core が進めるたびに画像を 1 回コピーし（独自エンジンからは 1024 × 1024 の float まで）、衝突の判定 1 回ごとに 3〜5 テクセルを読みます。

<a id="effect-nodes"></a>

### Effect ノード

置いた [Effect ノード](groups.md#effect-nodes) は 1 つずつ、パッケージの中の Spawnable テンプレートになります。同じファイルの
同じリビジョンを再生する Effect ノードは、そのプログラムのコピーを 1 つ共有します。2 つ目以降が増やすのは、ピンと経路の分の
数百バイトだけです。ユニーク化した Effect ノード、それ自体が Effect ノードを含む
エフェクトやエンジンアセット（モデル・マテリアル・テクスチャ）を使うエフェクトの Effect ノードは、自分のコピーを持ちます。動いているインスタンス 1 つの費用は、相手のエフェクトを単体で再生したときと
同じです。Effect ノードの入れ子は 4 段までです。

<a id="first-shader-compile"></a>

### シェーダーの初回コンパイル

エンジンは、LIBERA FX のシェーダーをプロジェクトで初めて使うとき（Unity では、パッケージを初めて読み込んだときや、
シェーダーのバリアントを初めて使うとき）にコンパイルし、結果を残します。2 回目からはすぐに始まります。開発用の PC 1 台で新しいプロジェクトを測ると、Unity 6.3（D3D11）ではパッケージ全体で約 1.5 分です。
GPU パーティクルのコンピュートシェーダーが約 30 秒、Fluid 2D と Fluid 3D の力のカーネルがそれぞれ 2〜3 秒、ほかのカーネルは
どれも 5 秒未満、描画のパス（スプライトのバリアントをすべて含む）は全部で約 30 秒です。Unity 7.0 もほぼ同じです。時間は PC によって変わります。
この時間は、プロジェクトのシェーダーのキャッシュ（Unity の `Library` フォルダー）
ごとに 1 回だけかかります。そのフォルダーを消すと、もう一度かかります。
Godot のゲームでは、compute シェーダーの分がプレイヤーの PC ごとに 1 回かかります（[最初の GPU 再生](engine-integration.md#godot-first-gpu-play)）。

### グラフのコンパイル {#how-a-graph-is-compiled}

書き出すとき、コンバーターは CPU パーティクルの各ステージを書き込む前に短くします。特定のノードではなくグラフのデータの流れを見るので、グラフをどう組んでも同じように働きます。

- 何か所かで読んでいる粒の属性（または粒の年齢）は、1 回だけ読みます。
- 同じ入力の同じ計算が 2 回あれば、1 回だけ計算します。
- 結果をどこも使わないコピーは省きます。エラーで粒を止める可能性のある計算は残すので、エラーは前と同じところで起きます。

粒は、これらをしない場合とビット単位で同じになります。避けるべきノードも、それだけで速くなるつなぎ方もありません。読みやすいグラフを組んでください。ライブプレビューとデバッガーでは、ノードはすべてそのまま残ります。

## 数えるもの {#what-is-counted}

| カウンター | 内容 | 制限 |
| --- | --- | --- |
| `cpuSpawns` | 落としたスポーン | `cpu-particle-capacity` |
| `cpuEvents` | 1 フレームの 4096 個を超えて捨てた Event Points（消滅、発行したイベント、切れたリンク） | `event-points-per-frame` |
| `cpuSignals` | 落としたパーティクルシグナル（パーティクルへ入るキューがいっぱい、またはメモリ不足） | `cpu-particle-signal-queue` |
| `fieldTruncations` | ソースを省いた Field のバインド | `field-max-sources` |
| `particleFieldTruncations` | 65536 パーティクルを超えた Particle Field の収集 | `particle-field-points` |
| `fluidDrops` | 動かなかった流体 | `fluid-memory-cap` |
| `visibilitySkips` | 見えていないので省いた描画データの作成 | なし（損失ではありません: [Draw Order](draw-order.md#bounds)） |
| `qualityStopSpawns` | Spawnable Group が品質ティアで止まっているあいだに捨てた Spawn | なし（設定どおり: [オフのとき](quality-lod.md#when-off)） |
| `signalValueRejects` | 1 フレームの上限を超えて断られた、値を持つシグナルの発火 | `game-signal-values-per-frame` |
| `groupInstanceRejects` | Spawnable Group のインスタンスが上限まで動いていたため、作られなかった Spawn | `group-instances` |
| `groupMemoryRejects` | グループのインスタンス用のメモリが尽きたため、作られなかった Spawn | `group-memory` |
| `signalPropertyDrops` | 受け取っていないものが多すぎて、出力プロパティなしで届いた出力Signal | `signal-properties-per-effect` |
| `rendererMissing` | プロジェクト独自のレンダラーがエンジンに登録されていないため、省いた描画（始まったエフェクトやインスタンスごとに 1 回。どのレンダラーかはログに出ます） | — |
| `gpuEventSpawns` | GPU の Event Points（パーティクルの終わりや、水のしぶき）から生まれるはずだった GPU パーティクルのうち、1 ステップの数がシステムの Capacity を超えたため生まれなかったもの。同時に生きている数が Capacity を超え、前のパーティクルがまだ場所を使っていて生まれなかったものは数えません | `gpu-particle-capacity` |

エフェクトが初めて処理を落としたり切り詰めたりすると、エンジンはカウンターごとに 1 回だけ制限付きの警告を出し、エフェクトはそのまま動き続けます。

<a id="measure-in-the-editor"></a>
## エディターで測る

エディターには独自のレンダラーがないので、コンパイルしたエフェクトをエディターのランタイムで動かして CPU 側を測ります。

1. **プレビュー** ペインの **統計と制限** を開きます。
2. 動かす秒数（既定 2 秒）を決めて **計測** を押します。
3. フレームあたりの CPU 時間（最新・平均・最大）、システムごとの CPU パーティクル数・容量・メモリ、0 でないカウンターとその制限を確認します。システムのメモリーは生きているパーティクルの数に合わせて 64 個単位で容量まで増え、再生中は解放されません（準備済みの再生は最初から容量分を持ちます）。
4. 各システムの Spawn と Update がどちらの経路で動いたかを確認します。CPU パーティクルの段階は通常 **まとめて実行する経路**（32 粒ずつ。インタープリターの約 10 倍速い）で動きます。乗れない段階には `Update: interpreter (reason: a custom node with state, set-up or clean-up)` のような行が出て、原因が 1 つのノードならそのノード名も出ます。理由は、まとめて実行する経路で扱えない Logical ノード（Loop Clock、Signal Capture、粒自身の Signal が Reset に届く Previous Value）、状態を持つカスタムノード、まとめて実行する経路でまだ扱えないパーティクルのノード、まとめて実行する経路で扱えない Signal のノードやとても長い Signal の流れ、カスタムノードにつないだ Particle Input、そのステップに届いたイベントやシグナル、まとめて実行する経路では直せなかったおかしな値（それを持つ 32 粒の分だけ）、そして Update がまとめて動くときだけまとめて動く Spawn です。速くするには、そのノードを置き換えるか別の段階に移します。
5. <a id="gpu-children"></a>Spawnable Group の中の GPU で動かす Particle が、インスタンスをまとめて動かしているかを確認します。エンジンは 1 つのテンプレートの生きているインスタンスすべてを **1 ステップ 1 回のディスパッチ** でシミュレーションします（同じエフェクトのヒット 100 個でも GPU のパスは 1 個分とほぼ同じ）。インスタンスごとの時間・デルタ・シード・ステップ数・行列はデータとして渡すので、時間の速さが違ってもまとめて動きます。まだインスタンスごとに動くシステムには `GPU Sparks (Hit): one dispatch per instance (topology: ...)` のような行が出ます。理由はまとめ処理の現在の制限で、広げていく予定のものです（避けるべきノードという意味ではありません）。GPU Topology（Ribbon レンダラー、カスタム Topology）、Constraint、GPU のイベントスポーンと Event Points、GPU Point Set の公開、Particle Field と Field の読み戻し、同じインスタンスの流体を読むテクスチャスロット、World Field や Point Set の読み取りです。3 つのエンジンとも同じようにまとめて動かします。まとめて動くシステムは、パーティクルを自分のプログラムの **共有 GPU プール** に置きます。プールはプログラムごとに 1 つで、そのプログラムを使うエフェクトやパッケージがすべて共有し、1 フレームにステージごと 1 回でまとめて進みます。`Shared GPU pools: Sparks (Hit) 20.0 KiB a running system` の行は、動いているシステム 1 つがそこで使うメモリです。空になったプールは 2 秒残すので、数フレームごとに生成と破棄を繰り返すエフェクト（ヒットや足音）は、確保し直さずに同じプールを使います。MCP の `libera_statistics` も同じ内容を `gpuBatch`（`storage`、`slotBytes`）で返し、エンジンごとの理由は `engines` に入ります。
6. <a id="unmerged-draws"></a>まとめて描けないレンダラーを確認します。同じテンプレートのエフェクトはマテリアルを共有するので、たくさん出してもまとめて描けます（[描画のバッチ化](engine-integration.md#draw-batching)）。`Not merged: Sparks: /Game/M_Spark: animated material parameter Glow: ...` のような行は、エンジンマテリアルのパラメーターをグラフで動かしているという意味です。この場合はエフェクトごとに別のマテリアルになり、描画もまとまりません。パラメーターを定数にするか、パーティクルの色を使うとまとまります。MCP の `libera_statistics` も同じ内容を `unmerged` で返します。
7. <a id="unwritten-attributes"></a>GPU で動かす Particle のカスタム属性が 0 のままなら、`GPU Sparks: nothing writes Heat, so it is not stored and reads 0` のような行を探します。**Spawn** か **Update** のグラフでその属性に書き込んでください。書き込むまではメモリーを使いません。MCP `libera_statistics` では `gpuUnwrittenAttributes` に同じ内容が入ります。
8. <a id="gpu-instructions"></a>GPU が 1 粒ごとに実行する命令の数を確認します。`GPU Sparks: Spawn 15, Update 17, Render Graph 36 instructions per particle` のような行です（数字は例です）。書き出したパッケージに入る命令をそのまま数えています。Render Graph は、CPU で動く粒も含めて、描く粒ごとに動きます。レンダラーが複数あるシステムでは、レンダラーごとの数が並びます。グラフの 2 つの版を比べるための数で、時間ではありません。ノイズ 1 回は、足し算 1 回よりずっと重い命令です。前の版で書き出したエフェクトには、もっと多くの命令が入っていることがあります。その場合は書き出し直してください。MCP `libera_statistics` では `gpuInstructions` に同じ内容が入ります。
9. 任意（バジェット）: **計測** の前に **予算プロファイル** にランタイムプロファイル（`.lfxprofile`）を入れると、そのバジェットの下で再生します。非表示や停止になるか、いつからか、どの上限（全体か予算グループ）を超えたかを、それぞれの使用量と上限と一緒に表示します（[Quality and LOD](quality-lod.md#budget)）。バジェットは使うときだけです。プロファイルがなければ何も制限されません。
10. 続けて、下の **このマシンでの CPU** を確認します。

<a id="cpu-on-this-machine"></a>
### このマシンでの CPU

**計測** は上の数値のあとで、ゲームと同じランタイムのエフェクトワールドの中でエフェクトの CPU 側の時間を測ります。エンジンを開く必要はありません。

- 最初の 1 秒はエフェクトを動かすだけで数えません（ウォームアップ）。そのあと、設定した秒数をフレームごとに測ります。ウォームアップの間に終わるエフェクトは、代わりに最初から最後までを測り、カードにそう表示します。
- これを 2 回、並べて表示します。**1 スレッド**（エフェクトそのものの費用。忙しいゲームがスレッドを 1 つしか渡さないとき）と、**最大 8 スレッド**（エディターがゲームと同じようにスレッドをランタイムに渡します。[スレッド](custom-engine.md#threads) を参照）です。
- それぞれ、1 フレームあたりのミリ秒（平均、95 パーセンタイル、最大）と、その内訳です。**Particles**（CPU パーティクルのシステムのステップ。その中の Field の読み書きも含みます）、**Spawn, Signals and the rest**（親のグラフ、Spawn と Signal の受け渡し、スケジュール）、**Spawnable children**（子インスタンスの開始と終了）、**Field/Topology**（World Field、Point Set とその Topology）。World Field を使うエフェクトでは、Field/Topology のうち World Field の分を別の行に出し、その中の **Lingering wind**（Linger を使う Field の残る風）と **Simulation Fields**（速度の格子を進める計算）も分けて出します。
- 1 フレームあたりの CPU パーティクル数、測った時間の隣に **コンパイル時の重み**（コンパイラーが見積もったエフェクトの費用。時間を測る前のエフェクトの順番に使います）、そしてマシン（CPU 名と論理コア数）。

使い道は、同じマシンで変更の前と後を比べることです。描画、GPU、エンジンへの結果の受け渡しは含みません。コンソールや別の CPU では数値が変わります。重いプログラムは先に閉じてください。測っている間はタイムラインが一時停止します（接続したエンジンのプレビューは止まり、再生ボタンの横に **CPU コストを計測しています** と出ます）。終わると再生を続けます。

準備済みの再生 1 つが、パーティクルのほかに持つもの:
- スポーンやアップデートのグラフがパーティクルごとの状態を持つシステムは、パーティクルの枠ごとに小さなインタープリターの状態（数百バイトと、そのグラフの作業メモリー）も持ちます。このようなシステムの容量が大きいと、再生 1 つあたり数 MB になります。パーティクルごとの状態を持たないグラフは、枠ごとには何も持ちません。
- アニメーションせず、エンジンのテクスチャを読まない Procedural な Point Set は 1 度だけ作られ、そのエフェクトのすべての再生で共有されます。アニメーションするもの、エンジンのメッシュ、エンジンのテクスチャを読む Point Set は再生ごとに持ちます。
- シグナルのキュー、スポーンのキュー、Game IO のイベントキューは、エフェクトがそれを使うときだけ作られます。

GPU パーティクル、流体、描画のコストは、次のとおりエンジンで測ります。

## エンジンで数値を読む {#read-the-numbers-in-an-engine}

どのエンジンでもランタイムから同じ数値が得られ、エンジンだけが知っている値（GPU パーティクルのスロット数とバイト数、インスタンス数、リボンの頂点数）が加わります。

- **Unreal:** Libera Effect コンポーネントの `Get Statistics`（Blueprint）、コンソールの `stat LiberaFX`、エンジン全体の GPU 時間（LiberaFX GPU Simulate、Render Graph、Fluid 3D）は `stat gpu`。
- **Unity:** `LiberaFxEffect.Statistics`、プロファイラーマーカー **LiberaFX.Advance**、**Window → LIBERA FX → Statistics**。制限の一覧は `LiberaFxLimits.All()`。
- **Godot:** `LiberaFxEffect` の `get_statistics()` が Dictionary を返します。テスト中に画面へ表示するには、アドオンフォルダーの `liberafx_statistics_overlay.gd` を `CanvasLayer` に付けてください。

多くのエフェクトをゲームのスレッドで動かすときは、エフェクトワールドがこのエフェクトをどの順で動かすかを示す数値が 2 つ増えます。**スケジュールの重み** は、コンパイラーがパッケージに書いたコストで、エフェクトを計測するまで使います。**スケジュール時間** は、ワールドの中で計測した advance の時間を、フレームをまたいで平滑化したものです（Unreal `ScheduleWeight` / `ScheduleMs`、Unity `ScheduleWeight` / `ScheduleMs`、Godot `schedule_weight` / `schedule_ms`、MCP `libera_statistics` の `schedule`。時間は [このマシンでの CPU](#cpu-on-this-machine) の 1 スレッドの計測から取ります）。変わるのは順番だけで、結果は変わりません。[スレッド](custom-engine.md#threads) を参照してください。

準備済みの再生プール（ホスト数、待機中のホスト数、拡張、拒否した取得、バイト数）はワールドごとに読みます。[再生領域の事前確保](engine-integration.md#prepared-playback) を参照してください。拒否した取得はそこで `exhausted` として数え、エフェクトは通常のホストで再生します。

エフェクトごとの GPU 時間はどのエンジンでも測りません（`gpu-time-per-effect`）。エンジンの GPU プロファイラーを使ってください。エンジンごとに埋まる値は [エンジンごとの違い](engine-differences.md) を見てください。

## ツール向け: C ABI

`liberafx/Statistics.h` に `libera_spawnable_host_set_cost_timing` と `libera_spawnable_host_cost_timing`（`LiberaCostTiming`: CPU コスト計測の内訳。既定はオフで、オフのときランタイムは時計を読みません）、`libera_spawnable_host_statistics`、`libera_spawnable_host_counters`（カウンターだけをメモリ確保なしで返します。`libera_spawnable_host_take_statistics_turn` が知らせたとき（1 秒に数回）に読んで、種類ごとの最初の取りこぼしを警告するためのもので、各エンジンもそうしています）、`libera_spawnable_host_system_statistics`、`libera_spawnable_host_report_engine_statistics`、`libera_spawnable_host_add_engine_count`、`libera_limit_count`、`libera_limit_info`、`libera_statistics_counter_info` があります。構造体はすべて `structSize` で始まり、Field は末尾にだけ追加します。`LiberaSystemStatistics` には段階ごとの経路もあります（`spawnFallback`・`updateFallback`：まとめて実行する経路なら `LIBERA_CPU_BATCH_FALLBACK_NONE`、それ以外は理由。原因のノード。経路ごとの粒の評価回数）。`libera_cpu_batch_fallback_name` は理由の決まった名前を返します。`LiberaEffectStatistics` には、1 つの Spawnable Group のインスタンス（ランチャーのヒット）をまとめて進めたようすもあります（#264）。`groupFallback` は、ゲームのスレッドで進めたなら `LIBERA_CPU_GROUP_FALLBACK_NONE`、それ以外は 1 つずつ順に進めた理由です（スレッドが 1 つしかない、粒が少ない、ポリシーでワーカー安全と宣言していないプロジェクトのカスタムノードがある。そのノードは `groupFallbackNode`）。いちばん大きなまとまりの `groupWorlds` と `groupLanes`、回数の `groups` と `serialGroups` もあります。`libera_cpu_group_fallback_name` は理由の決まった名前を返します。準備済みプールは `liberafx/Playback.h` の `libera_prepared_cache_stats`（`LiberaPreparedCacheStats`、これも `structSize` 付き）と `liberafx/LiberaFX.h` の `libera_spawnable_host_pool_stats` です。
