---
title: VERSION Preview リリースノート
release_version: "VERSION"
---

# LIBERA FX VERSION (Preview)

> **プレビュー版（プレリリース）で、リリース候補ではありません:** ファイルの形式は今後も変わることがあります。利用前に [GitHub リリースページ](https://github.com/Libera-Works/LiberaFX/releases/tag/vVERSION) の `SHA256SUMS.txt` でハッシュを確認してください。

公開日: **DATE** (`SHORT_SHA`)

大きな更新です。光になるパーティクル、CPU パーティクルのほとんどのことができる GPU パーティクル、新しいノイズとタイルの絵、ひとりでに動くモデル、新しい水、そしてゲームからエフェクトを操作する分かりやすい方法が入りました。見た目と名前がたくさん変わるので、先に[更新の前に](#before-you-update)を読んでください。

> **2026.12.583 には、グラフが何も言わずに消えることがある不具合があります。** 更新の前に[消えたグラフがないか確かめる](#lost-graphs)を読んでください。取り戻す手順には、古い版が必要です。

## 主な新機能

- **パーティクルがまわりを照らします。** [Light のレンダラー](../light-renderer.md)は、CPU と GPU のパーティクル 1 つ 1 つを光にします。Direct Draw では光を 1 つ置けます。*偽ライト*はたくさんの光のためのもの、*エンジンのライト*は Unreal、Unity、Godot の本物のライトです。
- **GPU パーティクルが CPU パーティクルに追いつきました。** F-Curve、ノイズ、回転、衝突、World Field、Point Set のノードが、[GPU カーネル](../gpu-particles.md#gpu-graph-groups)でも、その中の Graph Group でも使えます。標準モジュールは両方で同じです。同じエフェクトの流体は、そのフレームのうちに読みます。
- **ペイントソフトなしで絵を作れます。** **ノイズ**のノード 1 つに[すべての種類のノイズ](../noises.md)が入りました。[タイルと形](../procedural-resources.md#tiles)や、[芯とふちのある線](../procedural-resources.md#lines)を描くノードも増えました。絵の重さはエディターに出ます。マテリアルが読めるテクスチャは、4 枚から 12 枚になりました。
- **ひとりでに動くモデル。** [頂点アニメーション](../vertex-animation.md)は、アニメーションの付いた `.glb` をたくさんのパーティクルで再生します。1 つずつ違う時刻にでき、ボーンは使いません。
- **水、煙、炎。** 水に厚みができました。浅い水は透け、深い水は暗くなります。[しぶき](../point-sets.md#spray-of-water)も出せます（実験的な機能です）。煙と炎は[シーンの光](../fluid.md#light)を受け、自分自身に影を落とします。[Carry Field](../fields.md#carry-field) を使うと、ノイズが煙といっしょに渦を巻きます。
- **文字とファイルがパーティクルになります。** [テキスト](../point-sets.md#text)は文字を点に変え、[Point File](../point-sets.md#point-files) は OBJ、PLY、glTF、FBX を読みます。
- **1 つのオブジェクトでエフェクトを操作します。** Play、Restart、Finish、Stop、Set Property、Send Signal の名前と決まりが、3 つのエンジンで同じになりました。エフェクトが終わると、イベント **Finished** が知らせます。[ゲームからエフェクトを操作する](../control-from-the-game.md)から始めてください。
- **アニメーションやカットシーンの中のエフェクト。** [アニメーション、Timeline、シーケンサー、AnimationPlayer](../animations-and-cutscenes.md) の範囲に合わせて再生できます。動くエミッターの道に沿って発生するようになったので、速い剣の軌跡もなめらかにつながります。
- **始めやすくなりました。** **ファイル → テンプレートから新規** で、できあがったエフェクトから始められます。続きはチュートリアル[ヒットエフェクトを作る](../first-hit.md)で、すべてのサンプルは絵の付いたページ[サンプル](../samples.md)で見られます。エディターは、引き締まった灰色の見た目になりました。

## 更新の前に {#before-you-update}

### 1. 消えたグラフがないか確かめる {#lost-graphs}

2026.12.583 のエディターの不具合です。もっと前の版にもあるかもしれません。この版で直しました。

**起きたこと：** 次の編集で、開いているキャンバスに見えないグラフが、何も言わずに消えました。

- エフェクトのいちばん上で、ノードを Graph Group に移したとき（ドラッグでも、AI クライアントからでも）、または不明なノードを置き換えたとき：World Field、World Topology、Local Field、Local Topology、Attribute のグラフが消えました。
- パーティクルの中で同じ編集をしたとき：その Topology と Constraint のカードが消えました。

**やること：** このような編集をしたプロジェクトを **2026.12.583 で**開き、グラフが残っているか見てください。なくなっていたら：

1. 編集してからプロジェクトを開いたままなら、Undo で戻ります。
2. Undo の履歴といっしょに保存してあれば、履歴パネルで編集の前の状態に戻ります。
3. どちらでもないときは、バージョン管理かバックアップからファイルを取り出します。

更新の前に行ってください。この版は、古い版の Undo の履歴を引き継ぎません。

### 2. コピーを取ってから、プロジェクトを開く

- **先にプロジェクトをコピーしてください。** 2026.12.583 のプロジェクトは開けますが、古い Undo の履歴は引き継がれず、エディターがそのことを知らせます。次に保存すると、ファイルからも消えます。
- **なくなったノードは変換されません。** 不明なノードとして表示され、置き換えるまで書き出せません。この版に変換スクリプトはなく、保存しても古いファイルのコピーは残りません（[以前の版のプロジェクトを開く](../authoring.md#以前の版のプロジェクトを開く)）。代わりに使うものは、次の表のとおりです。

| なくなったもの | 代わりに使うもの |
| --- | --- |
| Value Noise、Gradient Noise、Cellular、Cell Edges、Fractal、Ridged、Curl（絵のノード） | [ノイズとカールノイズ](../noises.md)。ノイズはいつもつなぎ目なくくり返すようになりました。粗いノイズには、0.1～0.2 の Transform UV の後ろで Scale 16 を使います |
| Emitter Sphere、Emitter Box、Emitter Circle | [形状から放出](../point-sets.md#emit-from-shape)。方向には Random In Sphere、GPU カーネルではモジュールの Sphere、Box、Torus Location。Torus Location は地面に寝ています（前の円は立っていました） |
| CPU Particle Burst、Emitter Burst | Emission ステージのバースト |
| Emitter Delta Row（4 つ） | Emitter Input → Delta Matrix と Break Matrix |
| Source（Skeletal Pose Source） | External Points で「ボーンとソケット」を選びます。ソケットも見つけ、GPU、Spawnable Group、Godot でも動きます。Libera Skeletal Pose Target のコンポーネントは外してください |
| Post Process Screen | [出力プロパティと、シーンに置く LIBERA Post Process Controller](../engine-integration.md#post-process-screen-node) |
| Topology のルールの **Smoothing** | ルールの下に[補間](../particle-topology.md#interpolate)のノード。プロジェクトは**なめらかさがない状態で**開き、不明なノードも出ないので、リボンを見て確かめてください |
| CPU の属性 Custom 0～3 | CPU Particle の一覧**カスタム属性**に、名前を付けて足します |
| FSin、FCos、FTan、FAtan2、FPow、FExp、FLog | F の付かないノード。[精度](../scalar-math-nodes.md#precision)は「高速」か「正確」です |
| Rotate Point、Translate Point | Transform Point か Transform。移動は Add |
| 4 つの Set Material、4 つの Read Particle By ID | 型を選ぶ Set Material Param 1 つと、属性ごとにピンのある Read Particle By ID 1 つ |
| 入力プロパティの Preview Value | プレビューとゲームの両方で使う**初期値**。前の欄の数は引き継がれません |

### 3. すべて書き出し直す

**すべて**のエフェクトと Point Set ライブラリを、この版で書き出し直してください。絵、マテリアル、Spawnable Group、Point Set ライブラリを含む古いパッケージは、プラグインが受け付けません。書き出し直して初めて直る不具合もあります。古いプラグインは新しいパッケージを受け付けないので、エディター、コンバーター、プラグインをいっしょに更新してください。マテリアルのパラメーターを使うプロジェクトでは、`LiberaFxConverter parameters` をもう一度実行します。

### 4. エンジンですること

- **すべてのエンジン：** レベル、シーン、プレハブに置いたエフェクトは**置き直し**が必要です。スクリプトと Blueprint は[新しい名前](#new-names)に変えてください。古い名前は動きません。
- **Unreal：** 更新のあと、エフェクトのあるレベルを開く前に、**編集 → プラグイン** で **Libera Runtime for Unreal** をオンにして再起動します。ビルド済みのプラグインは、プロジェクトがオンにするまで動きません。ソースからリンクしている場合は、`python Plugins/Unreal/Install-LiberaRuntimeForUnreal.py --project-path <project>.uproject --link` をもう一度実行します。レンダーターゲットのスロットは、`project.lfxsettings` をインポートし、そのアセットを **Project Asset** に選びます（[Unreal のスロット](../render-targets.md#slots-in-unreal)）。
- **Unity：** コンポーネントに入れた Spawnable Group の上限は、入れ直しが必要です。置いたエフェクトに保存した Seed は、**Override Seed** をオンにするまで使われません。
- **Godot：** `bin` にある、OS ごとの 2 つのライブラリ `liberafx_godot` と `liberafx_godot.release` を両方コピーします。
- **すべてのエンジン：** インポートすると、エフェクトの Procedural Texture も[隣にアセットとして](../engine-integration.md#texture-assets)作られます。Unity では、更新の直後にすべての `.lfxp` で作られます。編集、移動、削除したものはそのままです。プロジェクトの設定で、テクスチャーをエフェクトの中に残すこともできます。

### 5. エフェクトの見た目を確かめる

次の見た目は、意図して変えました。

- **GPU リボン**は半分の幅になります。スプライトや CPU リボンと同じく、Size 1 が 1 m です。前の見た目にするには、**幅の倍率**を 2 倍にします。
- **Fluid 3D の水**は、すべて見た目が変わります。**色**は深い水に残る光、その不透明度は光が減る速さです。**泡**は、水と水がこすれる所に出ます。前は時間が遅れていたので、水が速く見えることもあります。
- **Unreal：** 標準の見た目の Fluid 2D、Fluid 3D、GPU リボンに、露出、ブルーム、トーンマッピングが効きます。煙は、明るいシーンでは暗く、暗いシーンでは明るくなります。頂点カラーを使うメタボールは暗くなります（前は明るすぎました）。
- **Godot：** Compatibility レンダラーの色が、ほかの 2 つと同じ明るさになりました。前は暗すぎました。
- 絵の付いた**デカール**の向きが、Unreal と Godot でも Unity と同じになりました。Unreal では 90 度回り、Godot では左右が逆でした。
- CPU パーティクルの Spawn と Update の **Time** は、パーティクルの経過時間ではなく、エフェクトの時間です。パーティクルの一生に合わせるものには、**パーティクルの経過時間**をつなぎます。モジュール「ノイズフォース」に自分の値を入れている場合は、更新を受け入れてください。
- **Spawnable Group のあるエフェクトの World Field** は、本来の強さで働きます。前は、動いているインスタンスの数だけ余分に数えていました。**強さ**を上げる必要があるかもしれません。
- **Signal と値だけのエフェクト**は、**アイドル時に自動終了**がオンだと、最初のステップのあとで終わります。オフにするか、寿命を付けてください。

## ゲームからエフェクトを操作する {#new-names}

よく使う名前の、前と後です。[エンジンごとの全部の表](https://github.com/Libera-Works/LiberaFX/blob/vVERSION/docs/design/game-api.md#3-names-before-and-after)（英語）はリポジトリにあります。

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| オブジェクト | `ULiberaSpawnableComponent` → `ULiberaEffectComponent` | `LiberaFxSpawnableComponent` → `LiberaFxEffect` | `LiberaEffectPlayer` → `LiberaFxEffect`（Node3D） |
| アセット | `ULiberaSpawnableAsset`（同じ） | `LiberaFxSpawnableAsset` → `LiberaFxEffectAsset` | `LiberaFxPackage`（同じ） |
| 最初から再生 | `Play(true)` → `Restart()` | `Play(true)` → `Restart()` | `play(…)` → `restart()` |
| すぐに止める | `ForceTerminate()` → `Stop()` | `ForceTerminate()` → `Stop()` | `force_terminate()` → `stop()` |
| Signal を送る | `FireGameSignal…` → `SendSignal…` | `FireGameSignal…` → `SendSignal…` | `fire_game_signal…` → `send_signal` |
| 値を入れる | `SetGame…Property` → `SetProperty…` | `SetGameProperty` → `SetProperty` | `set_game_property` → `set_property` |
| Signal を受け取る | `OnGameIoEvent` → `OnSignal` | `GameIoEventReceived` → `SignalReceived` | `game_io_event` → `signal_received` |
| 変わった値を受け取る | `OnGameIoEvent` → `OnPropertyChanged` | `GameIoEventReceived` → `PropertyChanged` | `game_io_event` → `property_changed` |
| 時間の速さ | `PlayRate` → `TimeScale` | `playRate` → `timeScale` | `set_time_scale` → `time_scale` |
| 先に読み込む | `PrewarmEffect` → `Prewarm` | `PrewarmEffect` → `Prewarm` | `prewarm_package(…)` → `prewarm()` |

**動きが変わったこと：**

- **再生中のエフェクトに Play を呼んでも、何も起きません。** 最初から再生するのは Restart です。
- **Set Property は Play の前でも使え、値は残ります。** Stop、Restart、次の Play のあとも、Clear Property を呼ぶまで変わりません。オブジェクトを使い回すときは、戻すときに Clear Properties を呼びます。
- エフェクトの状態は、Idle、Loading、Playing、Ending、Finished、Failed の 6 つです。一時停止の間も「再生中」は true です。
- **Stop は、いつもその呼び出しの中でエフェクトを終わらせます。** 始まっていないものや、失敗したものも同じです。グラフはもう動きません。
- エフェクトが返事として送る Signal は、呼び出しの中ではなく、エフェクトの次のフレームで届きます。
- Point Set ライブラリがないエフェクトは待ち（Loading）、警告 1 つでライブラリの名前を知らせます。
- ビューの名前 `Menu` に特別な意味はなくなり、Menu Camera もなくなりました。`SetCameraView("Menu", camera)`、Godot では `set_camera_view` を使います。
- CPU パーティクルのイベント（「Pop CPU Particle Event」）はなくなりました。**パーティクル Signal 出力**を出力 Signal につなぐと、ほかの Signal と同じようにゲームに届きます。
- Godot：`duration` はなくなりました。エフェクトの寿命か `finish(seconds)` を使います。イベントは Dictionary ではなく `LiberaFxGameIoEvent` のオブジェクトです。ノードか親を隠すと、エフェクトも隠れます。

**新しいこと：**

- イベント **Finished** は、1 回の Play につき 1 回、理由（Ended、Stopped、Failed）といっしょに届きます。**When Finished** を使うと、オブジェクトを自動で隠したり消したりできます。
- [グローバル](../game-io.md#globals-in-the-game)：風のように、ゲームのすべてのエフェクトに渡す値や Signal です。
- Signal から、送られた場所と、そのときのエフェクトの出力プロパティが分かります。[State Signal](../game-io.md#state-signal) は、どのエフェクトが送ったかと、それがなくなったことを知らせます。
- [シード](../time-and-determinism.md#seeds)：エフェクト 1 つ、またはゲーム全体のランダムな見た目をくり返せます。
- 3 つのエンジンのどれでも、[画面のないサーバー](../engine-integration.md#no-graphics)でエフェクトを再生できます。専用サーバーのビルドは、まだ確認していません。

## 分野ごとの変更

### エディター

- **見た目：** 灰色の **LiberaFX - Smoky Quartz** が標準になりました。紫の配色は LiberaFX - Amethyst、明るい配色は LiberaFX - Moonstone という名前になりました。自分で選んだ配色と文字の大きさはそのままです。入力欄と一覧の行は低くなり、文字は 13、パラメーターはどれも 1 行です。小数の入る値には、いつも小数点が付きます（0.0）。
- Transform の最初のピンが **親** になりました。つないだ線はそのままです。
- 検索に、ノードの名前が最後まで出ます。
- **新しいノード：** 変数、変数を読む、変数に書く。Select。And、Or、Xor、Not。条件で Signal を分ける「分岐」（一覧では「品質による分岐」の代わりです）。
- **一覧がすっきりしました：** Group Input、Spawn Input、Particle Input などは 1 つずつになり、型を選びます。
- **プロジェクトのファイルが小さくなりました：** Undo の履歴は、変わった所だけを圧縮して持ちます。どこまで保存するかも選べます。
- プロジェクトのレンダラーで描けないノードは[灰色になり、理由が出ます](../engine-differences.md#grey-nodes)。[Feature Level](../quality-lod.md#feature-levels) を使うと、小さなレンダラーでエフェクトの一部をオフにできます。
- GPU のスプライト、モデル、リボンが**バウンズ**の外に描かれると、プレビューが知らせます。前は、何も言わずにエフェクトが消えていました。**プレビューに合わせてボックスを決める**で直せます。
- Procedural Texture を[絵として書き出し](../procedural-resources.md#write-pictures)、好きなタイミングのスプライトとして再生できます。Godot とつなぐと、[流体](../fluid.md#pictures)でもできます。フォルダーは毎回たずねます。
- 大きなグラフでも、Undo、Redo、履歴パネル、開いたままのノード一覧が速く動きます。開いているウィンドウは、どれも言語の切り替えに従います。
- 自分の**[ノードパック](../node-packs.md)**：式はすべてのグラフのノードになり、シェーダー関数は Godot と Unity で動き、C# のコードでもノードを作れます。見本のパックが付いています。
- **AI クライアント：** AI はグラフをブロックごとに作り、絵で確かめられます。モジュールは `group-add` で置きます（`gpu_modules` はなくなりました）。`libera_write_pictures` にはフォルダーが必要です。
- サンプルは 105 個です。HitShield、SwordTrail、CpuButterflies、CpuTextReveal、CpuWaterMagic、天気のサンプルなど、多くが新しくなったか作り直されました。古いサンプル約 30 個は、一覧から外れたか名前が変わりました。そこから作ったプロジェクトには影響しません。

### パーティクル

- Rate の**発生が、動くエミッターの道に沿って広がります**。標準でオンで、前に作ったエフェクトでも同じです。**動いた道に沿って発生させる**でオフにできます。バーストはまとまったままです。
- **パーティクル ID** の意味が 1 つになりました。1 から始まる、生まれた順の番号です。GPU カーネルではバッファーの中の場所でした。そのピンは**スロット**という名前になりました。カーネルで何もしていなかった Read By ID と Exists By ID は、使えなくなりました。
- **GPU パーティクルは、Spawn が置いた場所から始まります。** CPU と同じく、最初の Update のステップは 0 です。速い火花は、より元に近い所から始まります。Delta Time で割るカーネルは、0 を考えに入れてください。
- **寿命を決めていない GPU パーティクル**は、CPU と同じく 1 秒ではなく 2 秒生きます。
- 寿命がステップのちょうど整数倍のパーティクルは、最後のステップで終わります。前は、約半分が 1 ステップ長く生きていました。
- パーティクルの Signal は、それぞれ自分のパーティクルの値を運びます。前は、同じステップの Signal がどれも 1 つのパーティクルの値を持っていました。
- 新しいこと：エフェクトが終わるまで残るパーティクル。[面の辺](../topology.md#surface-edges)に沿って点をつなぐトポロジー。点が均等に並ぶ球とドーム。同じ場所の点を 1 つにする[1 点にまとめる距離](../point-sets.md#merge-distance)。網のつながり 1 本ごとの乱数。
- イベントが速度を運びます。1 つのパーティクルが同じステップで Emit Event を 2 回出すと、2 つではなく 1 つの点になります。
- テキストと Point File は、65,536 点まで書き出せます。前は約 4,400 点で止まりました。
- 法線を読むマテリアルのリボンは、長さの方向になめらかな陰影が付きます。

### グループと、エフェクトの中のエフェクト

- **Effect ノードに置いたエフェクトは、その場所で単独で再生したときと同じに見え、同じに終わります。** Field、Topology、Attribute グラフ、Constraint Solver、値を渡すグループを含むものなど、断られていた多くのエフェクトも置けます。場所のずれを手で足していた値は、外してください。
- **自分を除く**がオンの Field も、中に置いたエフェクトの、タグの付いたパーティクルを集めるようになりました。除くには、別のタグか**タグの合わせ方**を使います。
- **Spawnable Group は、32 ではなく 4,096 個のインスタンスを同時に動かせます。** 多すぎる Spawn は飛ばして数え、警告 1 つでグループと設定の名前を知らせます。
- エフェクトに自分の**寿命**を付けられます。Game I/O と「現在のカメラ」は、グループの中でも使えます。

### 流体と Field

- 流体は、ほかの Field に線でつなげる Field になりました。同じエフェクトの中ならタグは要りません。World Field から密度と温度も読めます。
- GPU パーティクルは、流体をより細かい格子で読みます（64 × 64 × 64 セルまで）。
- Fluid 3D の不透明度を下げると、煙と炎の光も弱くなります。
- 新しい [Line Velocity Field](../fields.md)：リボンが、自分の動く速さでパーティクルを運びます。
- 残る風は、エフェクトが 1 つも再生されていない間も弱まります。大きすぎて風を残せない Field は、そのことを知らせます。

### 見た目とマテリアル

- Procedural Material で Engine Model を、すべてのスロットに描けます。デカールのマテリアルで Fluid 2D を見せられます（Unreal と Unity）。
- スプライトとモデル用の新しいマテリアルのパラメーター `libera.params/WorldOffset` と `libera.params/WorldDirection`。
- [Post Process](../engine-integration.md#post-process-controller) は、エンジン自身のポストプロセスで動きます。エフェクトは値を出し、シーンの Controller がそれを使います。どこで、どの順番で、どのくらい強くかけるかは、ゲームが決めます。HDRP には対応していません。
- メタボールは、1 を超える色を保ちます。
- 別の Normal Map を読む Normal Map が正しくなりました。前は、中のほうが平らでした。

### 数値の小さな違い

CPU、GPU、絵が同じ式を使うようになったので、多くの結果で最後の桁が変わることがあります。気づくかもしれないのは次のものです。

- **Round** と、ノイズやタイルの Scale は、どこでもちょうど半分を 0 から遠いほうへ丸めます。2.5 は 3 です。
- **Mod** と、Divide のあとの Floor は、GPU で 1 段ずれることがあった所も正しくなりました。格子や列が、そこで変わることがあります。
- Low が High より大きい **Smoothstep** は下がる曲線になり、Min が Max より大きい **Clamp** は Max になります。CPU では、どちらもエフェクトが止まっていました。
- Sin、Cos、Pow などは標準で「高速」になり、約 100 万分の 1 ずれます。前の値にするには、**設定 → プロジェクト → プロジェクトとフォルダー** で「正確」を選びます。

### Unreal

- シーケンサーと、ノーティファイ **Libera Effect**、**Libera Effect (Timed)** からエフェクトを再生できます。
- レベルのすべてのエフェクトが、World Field、点、予算を共有します。スイッチ **Use Shared Simulation** はなくなりました。
- 開始に失敗したときの **On Error** は、On Finished のすぐ前に届きます。断られた呼び出しは、結果を返すだけです。
- **Set Package** は、再生中のエフェクトを止めなくなりました。新しいパッケージは Restart で再生され、None を入れると止まります。
- Procedural Model に片面のマテリアルを使うと、外側が描かれます。前は内側でした。Engine Mesh や Skeletal Mesh の上のエミッターは、前と違うランダムな場所から始まります。
- GPU パーティクルは、31 段を超えるマテリアルを描けます。
- Blueprint だけのプロジェクトを、ビルド済みのプラグインでパッケージ化できます。
- ライブプレビューはゲームスレッドを止めなくなり、切れても自動でつなぎ直します。Shipping ビルドには入りません。`ConnectToEditor` は、つながる前に戻ります。`bIsConnected` と `Status` を見てください。
- C++：1 フレームに 2 回 Tick されたコンポーネントは、1 回だけ進みます。`OnHostStarted`、`OnSharedFrameCompleted`、`EvaluateAtTime` はなくなりました。名前で呼ぶ関数に `FLiberaName` の形が増えたので、`GET_FUNCTION_NAME_CHECKED` はコンパイルできません。`FName(TEXT("SendSignal"))` と書いてください。

### Unity

- プロジェクトで初めて GPU パーティクルを再生するときの待ち時間が、Direct3D 12 では数分から数秒に、Direct3D 11 では約半分になりました。
- ガベージコレクターの仕事が減り、リボンのあるエフェクトは速く始まります。
- LOD の距離は、単位がメートルでないプロジェクトでもメートルです。
- デカールと Render Texture のスロットは、スクリプトで描画するカメラにも従います。
- URP：LIBERA FX の露出、ライト、シーンの深度、流体は、LIBERA FX の Renderer Feature がなくても動きます。ビルドしたゲームでも同じです。Post Process には必要です。
- すべてのエフェクトが World Field、点、予算を共有します。共有シミュレーションのスイッチはなくなりました。
- Timeline のトラックには、パッケージ `com.unity.timeline` が必要です。
- マテリアルのパラメーターは、シェーダーにまったく同じ名前のプロパティがあれば、対応づけなしで動きます。対応づけがあれば、そちらが優先です。
- ライブプレビューは、切れると 5 回まで自動でつなぎ直します。入っているのは Unity エディターだけです。

### Godot

- エフェクトは 1 つのノード `LiberaFxEffect` です。再生できなかった理由は、シグナル `failed(code, message)` で分かります。ノードのスクリプトに、`failed` と `finished` という名前のシグナルは作れません。
- [View Place](../view-place.md)：UI と 2D ゲームの中のエフェクト。Unity と Unreal には、あとで入ります。
- Compatibility レンダラーでも、エフェクトの CPU の部分を再生します。再生できない部分は、インポートのときに名前が出ます。
- GPU パーティクルのシェーダーを、ゲームを終わっても取っておくので、次の起動の待ち時間が短くなります。
- つないだ Godot プロジェクトから選んだアセットが、そのプロジェクトに記録されます。古い版の ID があるプロジェクトでは、**ウィンドウ → コンテンツ → リソースID** で **共有IDを維持** を一度選んでください。
- ライブプレビューは、切れると 5 回まで自動でつなぎ直し、何回目かをドックに表示します。リリース用のエクスポートには入りません。

### C インターフェースと自作エンジン

`liberafx_native` をリンクするプログラムは、すべてビルドし直してください。今のやり方は[自作エンジン](../custom-engine.md)にあります。

- **フォルダー：** ランタイムは `Core/Source` と `Core/include` です（前は `Runtime/`）。`liberafx/LiberaFX.h` は、今もすべてを含みます。`LbInterop*.h` はなくなりました。ソースからエディターを動かすには `dotnet run --project Editor/LiberaFx.csproj -c Release` を使います。
- **変わったもの：** `libera_effect_world_advance` は、4 つ目の引数にワールドの経過時間を取ります。`LiberaEffectFrame.reserved` は `flags` です。`LiberaGameIoEvent` は 192 バイト、`LiberaInstanceOptions` は 48 バイト（24 も使えます）、`LiberaSpawnableHostOptions` は 64 バイトです。advance が返す `LIBERA_QUEUE_REJECTED` は、まだ何もしておらず、読まれていないイベントがあるという意味です。再生中のエフェクトに null の名前を渡すと NodeNotFound になります。
- **GPU の Field ソース：** `libera_spawnable_host_set_field_source_scope` を一度呼び、Particle Field を集めるパスの Draw Matrix から `libera_spawnable_host_field_origin` を引きます。
- **なくなったもの：** `InstanceSession`。CPU トポロジーのジャーナルとスナップショット（`Topology.h`）。`LbTopology.h` の組み立て関数。`libera_gpu_verification_*`。`libera_render_target_slots_read`（`LiberaFxConverter slots` で変換します）。流体の 1 段ずつの関数（`libera_fluid2d_plan` など。`libera_gpu_work_make` を使います）。`libera_spawnable_host_cpu_particle_pop_event`。
- **新しいもの：** ライブプレビューの全部を行うライブラリ `liberafx_live_preview`（開発用のビルドだけ）。`GlobalGameIo.h`。名前を番号で受け取る関数（`…_by_id`）。
- **シェーダーキット：** いくつかの関数が `GpuShared/VmFormulas.generated.lsl` と `GpuShared/GradientNoise.lsl` に移り、`LiberaGpuLength`、`LiberaGpuNormalize`、`LiberaGpuDot` の float2 と float3 の形はなくなりました。`WorldField.lsl` か `PixelNoise.lsl` を読み込むモジュールは、その前に `Random.lsl` を読み込みます。
- **ゲームが送る点：** 属性 Normal、Velocity、Rotation、Radius も、位置と同じようにエンジンの軸と単位から変換されます。自分で変換している場合は、それをやめるか、別の名前にしてください。
- **リポジトリのスクリプト**は Python になり、オプションは `--project-path` のような形です。`Tools/Invoke-LocalVerification.ps1` は `Tests/Verify-Packages.py` と `Tools/Select-Tests.py` になりました。`Tools/Measure-VmBaseline.ps1`、`Tools/Invoke-WithEngineLock.ps1`、`review-preflight.ps1` は、同じ名前の `.py` です。

## 直した不具合

どれも、前のリリースにもあった不具合です。

- **ノードをグループに移すか、不明なノードを置き換えると、ほかのグラフが**何も言わずに消えました（[やること](#lost-graphs)）。
- **エフェクトが止まったままになりました：** グループのインスタンスを上限より多く出したとき、1 フレームにとても多くの開始、終了、Signal が重なったとき、もう終わったグループの中から Signal が来たとき。
- 終わったグループにまだパーティクルが残っていると、**Stop と Finish** が失敗しました。
- **Effect Warmup** は、エディターのプレビューでしか動きませんでした。ゲームでも、CPU パーティクルに効くようになりました（1,200 ステップまで）。Spawnable Group の Warmup は何もしていなかったので、0 より大きい値は受け付けません。
- 約 60 m より離れて風がいくつも残ると、**残る風**が吹かない場所がありました。
- **Point Set のタグ**がエフェクト全体を持ち主の場所へ動かし、Spawnable Group の中のトポロジーのリボンが、パーティクルからずれて描かれました。
- Spawnable Group の中で、**Point Set から数を取るバースト**が空でした。
- 中のグループだけが持ち主を読む**入れ子のグループ**を書き出せませんでした（「Sequence contains more than one matching element」）。
- **Delay のあとでパーティクルを出すエフェクト**が、ひとりでに終わりませんでした。
- **一時停止：** エフェクトの一時停止中に発生させたバーストは、GPU パーティクルでも CPU パーティクルと同じく、時間が再び進んだときに生まれます。1 回の停止中の複数のバーストは、まとめて生まれます。Unity：GPU のイベントのすぐあとで一時停止しても、そこから生まれるパーティクルが失われなくなりました。
- Unreal と Unity で、**パラメーターのあるマテリアルを選ぶ**と、プレビューと書き出しが止まりました。
- 複製したプロジェクトで、**ウィンドウ → コンテンツ → リソースID** の **共有IDを維持** を押せず、選んだアセットがそのプロジェクトに記録されませんでした。
- **コピーした Procedural Material** と、置いたエフェクトの中のものが、パーティクルの値を失いました。
- **GPU リボン**の継ぎ目に、暗い点や明るい点が出ました。カメラを向く CPU リボンは、カメラがないとエフェクトを止めました。
- **Fluid 3D：** ボックスが水を切る面に、白いむらが出ました。
- **Unreal と Godot：** 画面分割で、カメラのまわりの雨や雪が 2 人目に出ませんでした。
- **Unreal と Unity：** 場所を名前で読むと、エフェクトの原点が 2 回足されました。スクリプトで直していた場合は、それを外してください。
- **Unity：** プロジェクトから選んだアセットが、そのプロジェクトに記録されず、プレビューにも出ませんでした。選んだプレハブや読み込んだモデルは、最初のメッシュとして扱います。
- **Unreal：** 標準でオンの設定 **Use Less CPU when in Background** のために、LIBERA FX のエディターが前にある間、ライブプレビューの絵が止まっていました。設定はオンのままで動くようになりました。
- **Unreal：** GPU スプライトの Procedural Material に、自分で作ったパーティクルの属性が届きませんでした。
- **Godot：** 同じ種類の CPU スプライトのエフェクトが 2 つ以上、1 つのレンダーターゲットのスロットに描くと、シーンのほうに出ました。ライトの近くのリボンが、影のマップを毎フレーム描き直させました。エフェクトのノードに `_ready` や `_process` のあるスクリプトを付けると、エフェクトが止まりました。

## 一緒に更新するもの {#upgrade-together}

- エディター、コンバーター、エンジンのプラグインを**いっしょに**入れ替え、[更新の前に](#before-you-update)の手順に従ってください。
- **2026.12.579 より前の版から：** 先に [2026.12.579 の手順](2026.12.579.md#upgrade-together)、次にこのページの手順を行います。変換スクリプト 2 つは、2026.12.579 のリリースページにあります。

対応エンジン：Unreal Engine 5.8 と 5.9、Unity 6.3 LTS と 7.0、Godot 4.8。

ダウンロード：エディターとコンバーター（Windows x64 の `.zip` / `.msi`、Linux x64、macOS arm64。macOS 版は署名・公証なし）、`LiberaForUnreal-VERSION-UE5.8-win64.zip` と `LiberaForUnreal-VERSION-UE5.9-win64.zip`（ビルド済みの Win64 プラグイン）、`LiberaForUnreal-VERSION.zip`（ソースのプラグイン）、`LiberaForUnity-VERSION.zip`、`LiberaForGodot-VERSION.zip`、`LiberaSDK-source-VERSION.zip`。

## 分かっている問題

- **Unity：** モデルを選んでも、マテリアルは付いてきません。マテリアルも割り当てないと、エフェクトが出ません（「No Unity Material binding exists for render material slot 0」）。
- **Unity：** シェーダーのプロパティと名前が違うマテリアルのパラメーターは、対応づけないとエフェクトが再生されません（[#613](https://github.com/Libera-Works/LiberaFX/issues/613)）。
- **Unity：** URP アセットかカメラの HDR がオフだと、明るい加算の色が白や灰色に見えます。
- **Unity：** ビルドしたゲームをその PC で初めて動かすとき、最初のエフェクトで数秒止まることがあります（[#579](https://github.com/Libera-Works/LiberaFX/issues/579)）。
- **Unreal：** コンテンツの一覧を初めて開くと、サムネイル用のシェーダーをコンパイルする間、Unreal が数分止まることがあります。
- **Opaque と Masked** のマテリアルは、まだ影を落としません。
- **ライト**に影はなく、壁を通り抜けます。偽ライトの代わりにエンジンのライトを使うレンダラーもあります。[エンジンの上限](../light-renderer.md#limits-of-the-engine)を見てください。
- **頂点アニメーション**は、Unreal の Forward と Mobile のレンダラーではまだ試していません。
- **Derived Field** が読むリボンやトポロジーの点は、4,096 個までです。
- **メタボール**は、Voxel Size より小さいと描かれないことがあります。
- **Godot の Mobile と Compatibility：** 1 つのメッシュに出るデカールは 8 枚までです。大きな床は分けてください。
- **Godot の Direct3D 12：** 読み込み中に `prewarm()` を呼ばないと、最初の GPU パーティクルのエフェクトでゲームが一瞬止まります。GPU のエフェクトを約 1,000 個同時に出すと、描かれないものが出ることがあります（[#617](https://github.com/Libera-Works/LiberaFX/issues/617)）。
- **画面分割：** カメラに依存する描画は、2 つ目のビューの分だけ、どのエンジンでも時間がかかります。
- エンジンごとに違う点は[エンジンごとの違い](../engine-differences.md)にあります。

## このリリースで確認したこと

- [パッケージのビルド RUN](https://github.com/Libera-Works/LiberaFX/actions/runs/RUN) は、ソース `FULL_SHA` で、すべてのジョブに合格しました。
- ダウンロードした成果物で、バージョンとソース、エディターとコンバーターの起動ファイル、ライセンスと第三者の表示、ネイティブライブラリ、SDK のソースのハッシュを確認しました。リリース用マシンのユーザー名とフォルダー名が、どのファイルにもないことも確認しました。Unreal 5.8 と 5.9 のビルド済みプラグインは、同じソースからリリース用マシンでビルドしました。
- 配布する Windows 版のエディターは起動し、配布するコンバーターは付属サンプルを変換できます。共有の Point Set を読む 2 つのサンプルは、先にその名前をプロジェクトに登録する必要があります。配布するプラグインで完成したゲームを作り、再生しました。Unreal Engine 5.9（Blueprint と C++）、Unity 6.3（Built-in と URP、Mono と IL2CPP、Direct3D 11 と 12）、Godot 4.8（Forward+、Mobile、Compatibility）です。Unity と Godot のゲームにはビルド 2026.12.611 を使いました。このリリースのプラグインとの違いは、バージョンとソースの表示だけです。
- リリース用マシン（Windows 11）でのエンジンのテストは、失敗もスキップもありません。Unreal Engine 5.9 と 5.8 が各 252 件、Unity 6000.3.30f1 が 183 件、7000.0.0a16 が 184 件、Godot 4.8 が 395 項目です。エディター、コンバーター、ネイティブのテストもすべて合格しました。これらは、このリリースの直前のコミットで実行しました。その後の変更は、関係するテストで確認し直しました。Unreal 5.8 のテストは 3 回に分けました。テストがワールドを片付ける時に、エンジン付属の Water プラグインが原因で 5.8 が落ちることがあるためです。
- macOS と Linux での描画は確認していません。

## ダウンロード

- [GitHub Release vVERSION](https://github.com/Libera-Works/LiberaFX/releases/tag/vVERSION)
- [すべてのリリースノート](../release-notes.md)

ソース: [SHORT_SHA](https://github.com/Libera-Works/LiberaFX/commit/FULL_SHA) · [パッケージングの実行](https://github.com/Libera-Works/LiberaFX/actions/runs/RUN)
