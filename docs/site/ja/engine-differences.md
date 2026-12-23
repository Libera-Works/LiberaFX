---
title: エンジンごとの違い
---

[ドキュメントのトップ](index.md) · [SDK・ランタイムの詳細](engine-integration.md)

# エンジンごとの違い

**このページに載っている項目を除き**、どの機能も Unreal Engine・Unity・Godot で同じように動きます。
最初の表は、どのレンダラーを使っていても残る違いです。レンダラーによって変わるものは[レンダラーごとに描けるもの](#renderers)にあります。

<!-- engine-table:begin -->
| 機能 | Unreal | Unity | Godot |
| --- | :---: | :---: | :---: |
| Metaball Renderer の組み込みの面：ライティングと影 | △ | △ | ✓ |
| Engine Material で読む[モデルの中の位置](material-parameters.md#model-space)：CPU パーティクルと Direct Draw | ✓\* | △ | ✓\* |
| [GPU パーティクルの Constraint](gpu-particles.md#gpu-constraints) | ✓ | △ | △ |
| プロジェクトの[シェーダー関数を使うノード](node-packs.md#own-shader-nodes) | ✗\* | ✓ | ✓ |
| GPU パーティクル システムから作る [Particle Field](fields.md#field-kinds-combine-formulas-lines-moving-air-and-particles)（GPU で集めて読み戻す） | ? | ✓ | ✓ |
| [GPU パーティクルの持ち主の不連続](game-io.md)の入力 | ? | ✓ | ✓ |
| [エフェクトの統計](limits-and-costs.md#read-the-numbers-in-an-engine)：GPU スロット、インスタンス、頂点、流体の取りこぼし | △\* | △\* | ? |
| [描画ビュー](render-graph.md#render-view)：各スコープは、そのビューを描くカメラにだけ描かれる | △ | △ | △ |
| [広いワールド](large-worlds.md)：ワールド原点から遠い場所での、倍精度・カメラ相対の描画 | ✓ | △ | △ |
| AI アシスタント用の[プレビューの絵](mcp-guide.md)（`libera_preview_pictures`） | ✗\* | ✗\* | ✓ |
| [View Place](view-place.md)：画面上の四角い場所に映すエフェクト（UI・2D ゲーム用） | ✗\* | ✗\* | ✓ |
| [流体を絵に書き出す](mcp-guide.md)：流体カードの **絵に書き出す…**、`libera_write_pictures` | ✗\* | ✗\* | ✓ |
| [水のしぶき](point-sets.md#spray-of-water)：Fluid 3D の水面から作るイベントの点（実験的、第 1 段階） | ✗\* | ✗\* | ✓ |
| [品質とLOD](quality-lod.md)：カメラごとに自分のLOD帯で描画 | △ | △ | △ |
<!-- engine-table:end -->

✓ 動く · △ 制限付きで動く（[補足](#notes)を参照） · ✗ ない · ? 組み込み済みだが未確認 · \* プラグインのコードで確認しただけで、専用のテストはない

## 印の意味 {#marks}

2 つの表は同じ印を使います。**✓ と △ は、エンジンの中で動かすテストがある**という意味です。コンパイルできただけのものには付けません。\* が付いた印は、プラグインのコードを読んで確認したものです。まだ誰も確認していないものは **?** です。使う前に、自分のプロジェクトで試してください。テストは Windows で動かしています。ほかのプラットフォームについては[検証範囲](engine-integration.md#verification-boundaries)を参照してください。

## レンダラーごとに描けるもの {#renderers}

同じエンジンでも、レンダラーによって描けるものが違います。この表は、エディターが読むエンジンの定義ファイルから作っています。

ゲームで使う可能性があるレンダラーは、**設定 ▸ プロジェクト ▸ 対象レンダラー** で選びます。どこかのプラットフォームや品質レベルで使うものは、すべてチェックしてください。このページには、まだ誰も確認していない機能の数（下の表の「?」）もレンダラーごとに出ます。

最初の行は、レンダラーの **Feature Level** です。1（最小）、2（控えめ）、3（フル）の 3 段階があります。LIBERA FX 独自の段階で、エンジンや Direct3D の Feature Level とは別のものです。レンダラーを大まかに分けるだけのもので、プロジェクトごとに変えられます。何が描けるかは、その下の行を見てください。

### 灰色のノード {#grey-nodes}

選んだレンダラーのどれかで描かれないノードは、グラフで**灰色**になり、名前の前に小さな印（線を引いた画面）が付きます。どのレンダラーで描かれないか、そこで何が起きるか、どうすればよいかは、ツールチップとインスペクターに出ます。エラーではありません。ノードは編集でき、ほかのレンダラーでは再生します。エラーのあるノードは、灰色でも赤い枠のままです。

- 描かれないノードを中に持つノードも灰色になり、印に**その数**が出ます。印をクリックすると最初のノードへ移動し、戻ってもう一度クリックすると次のノードへ移動します。Effect ノードの印は、エフェクトのファイルを開きます。
- ルートのページのカードとタイルにも、その先のグラフにある数が出ます。
- 判断に使うのは、エフェクトの[対象エンジン](editor-reference.md)のレンダラーだけです。
- 制限があるだけのものや、まだ確認していないものは、灰色になりません。インスペクターに書かれます。
- インスペクターの印をクリックすると、対象レンダラーのページが開きます。

レンダラーを選んでいなければ、灰色のノードはありません。今のところ、エディターはノードの種類で判断します。動く Procedural Texture は、まだ見分けられません。

### 表

<!-- renderer-table:begin -->
| 機能 | Unreal Engine Deferred | Unreal Engine Forward | Unreal Engine Mobile | Unity URP | Unity Built-in | Godot Forward+ | Godot Mobile | Godot Compatibility |
| --- | :-: | :-: | :-: | :-: | :-: | :-: | :-: | :-: |
| LIBERA FX の Feature Level（1 最小、2 控えめ、3 フル） | 3 | 3 | 1 | 3 | 2 | 3 | 2 | 1 |
| [CPU のスプライト](cpu-particles.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU のモデル](cpu-particles.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓ |
| [頂点アニメーション](vertex-animation.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU のリボン](ribbon-renderer.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓ |
| [CPU のメタボール](render-graph.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓ |
| [GPU パーティクル](gpu-particles.md) | ✓ | ? | ✗\* (1) | ✓ | ✓ | ✓ | ✓ | ✗ |
| [GPU のメタボールやリボンに付けた Engine Material](engine-integration.md#engine-materials) | ✓ | ? | ✗\* (1) | ? | ✓ | △ (2) | △ (2) | ✗\* |
| [流体](fluid.md) | △ (3) | ? | ✗\* (1) | ? | ✓ | ✓ | ✓ | ✗ |
| [変化しない Procedural Texture](procedural-resources.md) | ✓ | ? | ? | ✓\* | ✓ | ✓ | ✓ | ✓ (4) |
| [動く Procedural Texture](procedural-resources.md) | ✓ | ? | ? | ✓\* | ✓ | ✓ | ✓ | ✗\* (5) |
| [Procedural Material](procedural-resources.md) | ✓ | ? | ? | ✓ | ✓ | ✓ | ✓ | ✓\* |
| [ソフトパーティクル（Depth Fade）](procedural-resources.md#soft-particles) | ✓ | ? | ? | ✓ (6) | ? | ✓ | ✓ | ? |
| [デカール](decal-renderer.md) | △ (7) | ? | ? | △ (8) | ✗\* (9) | △ (10) | △ (10) | ? |
| [デカールのマテリアルで使う流体のテクスチャ](decal-renderer.md#material) | ✓ | ? | ✗\* (1) | ✓ | ✗\* (9) | ✗ (11) | ✗ (11) | ✗\* (11) |
| [ライト](light-renderer.md) | ✗\* (12) | ✗\* (12) | ✗\* (12) | ✗\* (12) | ✗\* (12) | ✓ | △ (13) | △ (14) |
| [Scene Depth との衝突](fields.md#collide-with-the-scene-scene-depth) | ✓ | ? | ✗\* | ✓ | ✓ | ✓ | ✓ | ✗\* |
| [ポストプロセス（画面）](engine-integration.md#post-process) | △ (15) | ? | ? | ✓ (16) | △ (17) | △ (17) | ✗\* (18) | ✗\* |
| [Render Target：スプライト](render-targets.md) | ✓ | ? | ✗\* | ✓ | ✓ | ✓ | ✓ | ? |
| [Render Target：モデル・リボン・メタボール](render-targets.md) | △ (19) | ? | ✗\* | ✓ | ✓ | ✓ | △ (20) | ? |
| [ディストーション](render-targets.md) | ✓ | ? | ✗\* | ✓ (16) | ✓ | ✓ | ✗ (18) | ✗\* |

1. Shader Model 5 が必要です。エフェクト全体が再生を始めません。
2. libera_metaball.gdshaderinc を読み込むシェーダーのマテリアルが必要です。ほかのマテリアルでは組み込みの見た目になります。
3. 2D の面は物の後ろに隠れず、ほかの半透明の物との並べ替えもしません。
4. インポートのときに作る画像ファイルを使って再生します。
5. 時間を使わず、入力もつながないテクスチャにしてください。エフェクト全体が再生を始めません。
6. URP アセットの Depth Texture をオンにする必要があります。
7. Max angle がありません。デカールは箱の中のすべての面に映ります。
8. URP のレンダラーに Decal の機能が必要です。Engine Material は、_LiberaDecalColor という名前のプロパティーがあるときだけデカールの色を受け取ります。
9. Unity のデカールには URP が必要です。
10. Max angle が 90 以上だと、箱の中のすべての面に映ります。Engine Material から使うのはテクスチャと色だけで、シェーダーは使いません。
11. デカールは流体なしで描かれます。
12. まだ作っていません。
13. MSAA がオンの間は、Fake Light もエンジンのライトになります。
14. Fake Light もエンジンのライトになります。
15. 放射状のぼかしは、まだ画像で確認していません。
16. URP のレンダラーに LIBERA FX のポストプロセスの機能が必要です。
17. ブルームの変更は効きません。
18. エフェクトからシーンの画像に書き込めません。
19. ターゲットに描けるのは、アンリットか半透明のマテリアルだけです。
20. 負の値と深度テストには Forward+ が必要です。
<!-- renderer-table:end -->

印の意味は[上の表と同じ](#marks)です。描けない部分（✗）があっても、注に書いていなければ、エフェクトのほかの部分は再生します。

自分のエンジンも、[同じ形式](custom-engine.md#renderers)でレンダラーを書きます。

## 補足 {#notes}

* **品質とLOD：** どのエンジンでもレンダーターゲットのスロットはシーン全体で 1 枚のテクスチャなので、その下のカードはどれかのカメラの帯が描画している間はスロットに描画されます。Unreal と Unity はデカールも同じように配置します。Godot のデカールは他のカードと同じくカメラごとに描画されます。Godot で LOD 帯を持てるのは、予約したレイヤー 1 つにつきカメラ 1 台です（`libera_fx/lod/view_layer_count`、既定 8、レイヤー 1〜20 の範囲内）。LOD Fade（切り替え時間、#249）は、ビューごとにそのビューの値になります（[複数のビューでの LOD Fade](quality-lod.md#lod-fade-views)）。デカールはどのエンジンでもフェードせず、境目ですぐに切り替わります。Unreal で必要なときだけ描く Scene Capture に自分の LOD Fade を持たせるには **Always Persist Rendering State** が要ります。
* **品質による分岐（Godot）：** ゲームが渡すティア（`LiberaFxQuality.set_tier`、またはプレイヤー自身の `quality_tier_override`）と比べます。渡されていなければ、どのエンジンでも同じく、プロファイルの既定ティア、次にプロジェクトの既定ティア、それもなければ High です。
* **ライブプレビュー：** 3つのエンジンとも、Windows では **Connect to LIBERA FX** がこの PC の LIBERA FX を見つけます。
  ほかのプラットフォームでは招待情報を貼り付けます（[対応プラットフォーム](production-workflow.md#platform-scope)）。
  Unreal は LIBERA FX Preview タブに、Godot はエディターの 3D ビューポートに、Unity は Scene ビューに描きます。
  Godot と Unity は、編集中のシーンと一緒に描きます。
* **エフェクトの統計：** CPU 時間、CPU パーティクル、ランタイムのカウンターはどのエンジンでも同じです。Godot はさらに GPU パーティクルのスロット数とバイト数（流体のグリッドを含む）、リボンの頂点数、CPU インスタンス数、流体の取りこぼし、省いた描画データの作成を報告します。このうち確認済みなのは、省いた作成だけです。Unreal は GPU パーティクルのスロット数、CPU インスタンス数、描画データのバイト数、省いた作成を報告し、流体の取りこぼしはログに出すだけです。Unity は省いた作成を報告します。GPU のスロット数は各 `LiberaGpuParticleRuntime` の `Capacity`（Statistics ウィンドウにも表示）にあり、流体の取りこぼしはログに出すだけです。エフェクトごとの GPU 時間はどのエンジンも測りません。
* **カメラごとの向き（全エンジン）：** Render Graph がカメラを読むスプライト、モデル、リボン、メタボールと、View Depth / Distance で並べ替えるスプライト、モデル、カメラを向くリボンは、描くカメラごとに計算します。そうでない描画は全カメラで 1 回だけ計算します。CPU のメタボールは、そのようなカメラごとにメッシュを作り直すので、メタボールがもう 1 つあるのと同じくらいの負荷です。デカールとレンダーターゲットのスロットは、1 台のカメラで計算します。カメラを読むデカールは、カードに[注意書き](decal-renderer.md#one-camera)が出ます。2 台以上のカメラが描くと、ログにも 1 回だけ出ます。Unreal はビューごとにプリミティブを 1 つ作り、16 ビューまでです。Godot はカメラごとに、そのカメラ用に予約した LOD レイヤーへコピーを 1 つ作ります。予約したレイヤーより多いカメラには描かれません（1 回ログに出ます）。
* **描画ビュー（全エンジン）：** Render Texture スロットへの描画がビューに従うのは Unity だけです。Fluid 2D／3D のボリュームはまだビューを見ません。
* **描画ビュー（Godot）：** Game 以外のビューのスコープは、そのビューの表示レイヤー（レイヤー 29〜32）に描かれます。
  タグを付けたカメラや割り当てたカメラには、カリングマスクにそのレイヤーが足されます。Game のエフェクトはノードのレイヤーの
  ままなので、ビュー用のカメラにも映ります。映したくないときは、そのレイヤーをカメラのカリングマスクから外してください。
  Game 以外のビューは 4 つまでです。5 つ目は警告を出して Game に描きます。
* **広いワールド（Unity・Godot）：** エフェクトはどこでも同じ結果を計算し、原点も倍精度で足しますが、その後エンジンは単精度のワールド座標で描画します（Unity は常に、Godot は標準ビルドで）。1,000 km 先では約 6 cm 刻みで、そこに置いたエンジン自身の物体と同じ精度です。Unreal は倍精度でカメラ相対に描画します。Unity の Fluid 3D のボリュームと Scene Depth、Godot の Fluid 3D のレイマーチは、変換を float で組み立てます。
* **流体（Unreal）：** Fluid 2D の面と Fluid 3D のボリュームは、シーンとそのモーションブラーの後、ブルーム・露出・トーンマッピングの前に描きます。ポストプロセスを切ったビューと、Unreal のモバイルレンダラーが Shader Model 5 で動く場合（未確認）は、できあがった絵の上に描くので、露出・ブルーム・トーンカーブはかかりません。Shader Model 5 未満では GPU のエフェクトは始まりません。マテリアルのない GPU リボンも同じ決まりです。[露出の打ち消し](fluid.md#exposure-compensation)で露出の影響を取り除けます（絵が変わるのは Unreal と、Unity の URP の Post Exposure です）。マテリアルについては[露出の打ち消し](procedural-resources.md#exposure-compensation)を参照してください。2D の面はシーンの物体の後ろに隠れず、ほかの半透明物とも並べ替えられません。Unity と Godot は 2D の面をシーンのメッシュとして描きます。3D のボリュームは、どのエンジンでも物体の後ろに隠れません。
* **Compatibility レンダラー（Godot）：** Forward+ か Mobile を使ってください。Compatibility では GPU パーティクルと流体、流体のテクスチャを映す描画を出さず、Scene Depth も取り込めませんが、エフェクトのほかの部分は再生します。ヘッドレス実行については[グラフィックスなしの実行](engine-integration.md#no-graphics)を参照してください。プロジェクトが Compatibility のときは、そうした部分のあるエフェクトをインポートすると、その部分の名前を挙げて警告します。ゲーム中も、再生したときに警告します。ファイルのないプロシージャルテクスチャを使うエフェクトは始まりません。一覧は [Compatibility レンダラーで再生できるもの](godot-compatibility.md) にあります。ComputeOnly の [トポロジーバックエンド](engine-integration.md#topology-backend) でも、そこでは CPU パーティクルのトポロジーを CPU で作ります（線は同じです）。
* **拡張の再読み込み（Godot）：** 対応していません（`reloadable = false`）。エフェクトを再生したあとに、実行中のゲームで
  `GDExtensionManager` を使って拡張を外すと、Godot が落ちます。代わりに Godot を起動し直してください。
* **`SkeletonModifier3D`（IK）が動かすボーン（Godot）：** ボーンの名前を書いた[ボーンスロット](engine-integration.md#bone-slots)には、
  モディファイアの前のポーズが入ります。IK の結果を使うには、そのボーンに `BoneAttachment3D` を付け、ボーンとは違う名前にして、
  その名前をリストに書きます。動いているポーズでどれだけ遅れるかは測っていません。
* **LOD を持つメッシュの GPU Model Renderer（Godot）：** 見た目は同じですが、生きているパーティクルだけでなくパーティクル容量の全部が頂点シェーダーを通ります。Godot では、メッシュの LOD と GPU が決める描画数を組み合わせられないためです。Godot はモデルのインポート時に LOD を作ります。小さなパーティクル用のメッシュでは、インポートドックの **Generate LODs** をオフにするか、容量を生きている数に近づけてください。1 回の描画で頂点が 100 万以上になるときは、LIBERA FX がメッシュごとに 1 回警告します。`get_statistics()` の `lod_models_drawing_capacity` は、そうした描画の数です。
* **Metaball の組み込みの面**（マテリアルをつないでいないとき）：Unreal はライティングなしの頂点カラーで描き、メタボールの面は影を落としません。Unity の `Libera/Metaball` はライティングあり（URP とビルトインのパイプラインではメインのディレクショナルライトと環境光、HDRP ではカメラからのライト）ですが、影を落とすパスと深度だけのパスがありません。Godot はライティングありの頂点カラーです。独自のライティングには Engine Material をつないでください。
* **Engine Material で読むモデルの中の位置（Unity）：** CPU パーティクルと Direct Draw のモデルは、ワールドに
  置かれた 1 つのメッシュにまとめて描きます。そのため、Object 空間の位置や法線を読む Engine Material には、ワールドの
  値が見えます。パーティクルの回転・大きさ・位置は、LIBERA FX のサブグラフかシェーダーの関数で読みます
  （[モデルの中の位置](material-parameters.md#model-space)）。**Read/Write** がオフのメッシュと、パラメーターを読む
  マテリアルで UV チャンネル 6 をもともと使っているメッシュは、パーティクルを 1 つずつ描くので、Object 空間は
  いつもどおりです。関数はそこでも使えます。Unity の GPU パーティクルと、Unreal と Godot のモデルには、この違いはありません。
* **Metaball の面の座標空間：** Unreal と Unity は面をワールド空間で書き、オブジェクトの変換は単位行列です。そのため、オブジェクト空間の位置や法線を読む Engine Material にはワールド空間の値が渡ります。Godot はエフェクト空間のまま、描画の変換の下に置き、原点をエフェクトの持ち主の位置（描画順の基準点）へ移します。
* **Engine Material を付けた GPU Metaball と GPU パーティクルのリボン（Godot）：** Godot ではメッシュの頂点を GPU から書けないため、面は頂点シェーダーで読み出します。Engine Material は、`libera_metaball.gdshaderinc` を include して `LIBERA_METABALL_VERTEX` を呼ぶシェーダーの `ShaderMaterial` にしてください（[エンジンのマテリアル](engine-integration.md#engine-materials)を参照）。`StandardMaterial3D` などそれ以外のマテリアルでは組み込みの面（リボンは組み込みの帯）で描き、Godot が 1 回警告を出します。Procedural Material と、CPU の Metaball Renderer・Ribbon Renderer では、マテリアルをふつうに使えます。
* **GPU パーティクルの持ち主の不連続（Unreal）：** 組み込みましたが、GPU パーティクルの中でこの入力を読むテストはまだありません。
* **GPU パーティクル システムから作る Particle Field（Unreal）：** 組み込みましたが、値を比べるテストはまだありません。
* **GPU パーティクルのコンストレイント（Unity と Godot）：** エフェクトの再生中は 3 つのエンジンすべてでソルバーが動き、確認済みです。Unity と Godot では、デバッガーの記録フレームと選択フレームでまだソルバーが動きません。Unity はコンストレイントのあるプログラムでそれらを拒否し、Godot は拘束なしで表示します。
* **見えない描画を省く処理：** Unreal はレンダラー自身の結果を使うので、遮蔽とすべてのビューを含みます。Unity と Godot は描画のカリング用ボックスをカメラの視錐台とだけ比べるため、遮蔽された描画は作り続けます。Godot は、エフェクトのワールドを映しているすべてのビューポートのカメラを調べます。更新が Disabled のビューポート、隠れているウィンドウ、隠れている SubViewportContainer の中は数えません。更新が *When Visible* か *Once* のものは、描いているかどうかを Godot が教えないので、いつも数えます。Unity の GPU カードは、省いている間も、それが見えるカメラでは評価します。
* **ポストプロセス（画面）：** Unreal では放射ブラーの描画はまだ未確認です。Unity はビルトインのレンダーパイプラインで確認済みです。URP の機能はまだ動かしておらず、HDRP には対応していません。Godot は Forward+ レンダラーが必要です。Mobile ではパスがシーンの色に書き込めないため、警告を出して飛ばします。Godot はブルームの変化をまだ反映しません。
* **レンダーターゲット：** Unreal、Unity（ビルトインパイプラインと、`LiberaFxPostProcessFeature` を追加した URP）、Godot は、Procedural Material か既定のマテリアルを使う CPU・GPU・Direct のスプライトをスロットへ描き、ディストーション合成を実行します。Unreal は、Render Texture ターゲットの下の Model・Ribbon・Metaball レンダラーと Engine Material を使うスプライトを、それぞれのマテリアルでスロットへ描きます。マテリアルはアンリットか半透明に限ります（エミッシブを RGB に、不透明度を A に書きます。エンジンのメッシュの既定のマテリアルのような、ライティングする不透明のマテリアルは何も描かず、1 回ログに出します）。マテリアルのない GPU パーティクルの Ribbon はまだ飛ばします（1 回ログに出します）。Unity は、それぞれのマテリアルでスロットへ描きます（スロットのブレンドは、マテリアルのコピーにブレンドのプロパティを通して設定します）。Godot は、Model・Metaball・Ribbon レンダラーと Engine Material を使うスプライトを、レイヤービューを通してスロットへ描きます（それぞれの Godot マテリアルで描きます。符号付きの値と深度テストには Forward+ が必要です。Metaball の組み込みの面のようにライティングするマテリアルは、カメラに映るディレクショナル・オムニ・スポットのライトを受けますが、環境光は受けません）。Godot のディストーション合成には Forward+ が必要です（Mobile ではスロットは描きますが、合成は飛ばします）。3 つのエンジンとも、**InUse** のスロットを描くものがある間は残します。Framebuffer のレンダラーは、どのエンジンでもこれまでどおり描きます。
* **描画順：** Global Order は、Unreal では半透明の並べ替えの優先度に、Godot ではマテリアルの `render_priority` に、Unity ではレンダーキュー（3000 + Global Order）になります。Godot と Unity では、Global Order が 0 以外のときはマテリアルのコピーで描くので、共有の Engine Material は変わりません。Unreal と Unity は描画のバウンズの中心で並べるため、並べ替える描画のバウンズは持ち主の位置を中心にした箱になり、レンダラーのバウンズを含みます（Unity はスタックの 1 つにつき 1 mm ずつカメラ側へずらします）。カリングは正しいままですが、パーティクルが持ち主から遠く離れると甘くなります。Unreal では、マテリアルのない GPU パーティクルのリボンレンダラーはシーンの半透明描画の後に描かれ、順番の外にあります。
* **自分のマテリアルでの UV：** LIBERA FX の V は、スプライトではどのエンジンでも下へ増えます。Unity では、LIBERA FX の流れをスプライトや読み込んだモデルに使うマテリアルで V を逆にします。Unreal と Godot では、エンジンの画像をリボンに貼るマテリアルで V を逆にします。[UV](material-parameters.md#uv) を見てください。
* **エンジンのテクスチャを読む Point Texture：** 各エンジンは画像の行を、そのエンジンの UV と同じ順に送ります（Unreal と Godot は上の行が v = 0、Unity は下の行が v = 0）。そのため、エンジンのメッシュの上では、そのエンジンがテクスチャを描く位置に色が付きます。エディターで作った形は UV がどのエンジンでも同じなので、エンジンのテクスチャは Unity に比べて Unreal と Godot で上下が逆になります。Procedural Texture はどのエンジンでも同じに読みます。
* **デカールのレンダラー（全エンジン）：** どのエンジンにも組み込み済みです。画素での確認（同じ大きさの目印のモデルと並べて、デカールが同じ向きと形に貼られるか）は 3 つのエンジンで合格しています（Unity は URP）。Unreal Engine には最大の角度がなく、箱の中のすべての面に貼ります。Unity は URP でだけ描きます（レンダラーに URP の Decal Renderer Feature が必要です）。ビルトインのパイプラインでは何も描かず、警告を 1 回出します。Unity では、同じ Color のデカールは、すべてのエフェクトを通してマテリアルの写し 1 つを共有します。色が 1 つ増えるごとに、マテリアルと描画も 1 つ増えます。1 つのマテリアルで同時に出せる色は 256 までで、それを超えたデカールは使用中のいちばん近い色で描かれ、エフェクトの統計（`Unmerged`）にそのことが出ます。既定のデカールは、その色を Base_Map として使います。Engine Material に色が届くのは、`_LiberaDecalColor` という名前の Color のプロパティを持つときだけです。そのプロパティがなければ色は付きません。Unreal Engine では、既定のデカールも Engine Material も、マテリアルの Decal Color ノードで色を受け取ります。Unity は最大の角度の 90 % から最大の角度までで薄くなって消えます。Godot は箱から背を向けた面を区別できないので、最大の角度が 90 以上だと箱の中のすべての面に貼ります。Godot は StandardMaterial3D のシェーダーではなく、albedo・normal・emission のテクスチャと albedo の色を使います。同じ理由で、Godot のデカールは [Fluid 2D](fluid.md) のテクスチャを表示できません。流体なしで描き、警告を 1 回出します。どのエンジンでも同じに描ける LIBERA FX 自前のスクリーンスペースデカールは今後足します（#173）。GPU Decal Renderer は GPU から読み戻した行でデカールを置くので、パーティクルより遅れます。Unreal Engine と Godot で 2〜3 フレーム、Unity のバッチの実行では最大で約 13 フレームです。読み戻しが間に合わないフレームは、前のデカールのままです。
* **マテリアルのないスプライトとデカール（全エンジン）：** 組み込みのスプライトはテクスチャのない四角形、組み込みのデカールは箱全体で、どちらもパーティクルの色で描きます。エンジン側で形を足すことはありません。丸い見た目にしたいときは、Procedural Texture などをエフェクトでつないでください。
* **Unity での明るい加算の色：** 1 を超える色には、URP Asset とカメラの **HDR** をオンにしてください。オフのままだと、アルファを掛ける前に色が 1 で切られるので、明るい加算の粒が白や灰色になります。
* **Unity の色（ガンマのプロジェクト）：** ほかのエンジンと色がそろうのは、カラースペースがリニアのプロジェクトだけです。ランタイムはリニアの色で計算しますが、ガンマのプロジェクトでは Unity がガンマで変換と合成をするので、色が変わります。

## ソフトパーティクル {#soft-particles}

Procedural Material の **深度フェード** と **カメラフェード** はどこでも同じように動きます。距離はメートルで、シーンの深度を読めないときの深度フェードは 1（ぼかさない）で、推測はしません。カメラフェードは深度を使わないので、マテリアルが描ける所ならどこでも動きます。組み込みのスプライトのマテリアルの **ソフト距離** と **カメラフェード** の設定も同じ決まりで、同じ深度を読みます（Unreal は `M_LiberaSprite_*` のマスター）。各エンジンの深度の読み方は次のとおりです。

* **Unreal:** Procedural Material のマスター（`M_Procedural_*`）は半透明で、**Scene Depth** と **Pixel Depth** を読みます。センチメートルをメートルに直します。マスターは最初に使ったときにエディターが作ります。
* **Unity:** カメラの深度テクスチャ `_CameraDepthTexture` を読みます。組み込みのパイプラインでは、深度フェードを使うマテリアルを付けると LIBERA FX がカメラの深度テクスチャをオンにします。URP では URP アセット（またはカメラ）の **Depth Texture** をオンにしてください。オフのときの深度フェードは 1 です。URP の Render Scale でも正しく動きます（0.5 で確認）。XR のシングルパスインスタンシングにはまだ対応していません。深度は URP の目ごとのテクスチャから読みますが、スプライトと Procedural Material のパスはまだ目を選びません。バッチの実行には XR の機器がないので、確かめていません。HDRP は対象外です。
* **Godot:** Forward+・Mobile・Compatibility の深度テクスチャ（`hint_depth_texture`）を、逆射影で距離に直して読みます。
* **シーンが無い所:** エディターのプレビュー、テクスチャのベイク、レンダーターゲットに描くパスは深度を読まないので、どちらのフェードも 1 です。

## 不透明とマスクのマテリアル {#opaque-masked}

[ブレンド](procedural-resources.md#blending)が **不透明** か **マスク** の Procedural Material は、どのエンジンでも同じ形に描かれ、マスクの輪郭も同じ位置に出ます。違いは次のとおりです。

* **影：** Procedural Material はどのエンジンでも影を落としません。影を落とすモデルは、Engine Material を使う Unity の GPU Model Renderer だけです（これまでどおり、マテリアルが決めます）。
* **Unity のビルトインパイプライン：** カメラの深度テクスチャに入らないので、その手前のソフトパーティクルはぼけません。

## 単位 {#units}

エフェクトはメートルで、X が右、Y が上、Z が前の向きで作ります。各エンジンは
それぞれの単位と軸で再生し、ランタイムが境界で変換するので、同じ `.lfxp` は
どのエンジンでも同じ大きさに見えます。

| | Unreal | Unity | Godot |
| --- | --- | --- | --- |
| 1 m あたりの単位 | 100（cm） | 1 | 1 |
| エフェクトの X / Y / Z はエンジンの | Y / Z / X | X / Y / Z | X / Y / −Z |

* **自動で変換されるもの：** Owner Matrix と Draw Matrix、World Position
  プロパティ、Field の形状・問い合わせ・物理イベント、エンジンのメッシュから作る
  Point Set、ボーンとソケット、プロシージャルメッシュ、そして
  **Set Property Spatial**（Unreal）、`SetPropertySpatial`（Unity）、
  `set_property_spatial`（Godot）で設定した空間の Input Property です。
  **Set Property Values**（Unreal。ほかのエンジンでは種類を渡さない呼び出し）は数値をそのまま渡すので、位置や向きではない値に使います。
* **スプライトの大きさ：** スプライトの大きさは、Render Graph が決めるメートルに
  Draw Scale を掛けたものです。パーティクルシステムの Draw Matrix（と持ち主の
  スケール）はスプライトを動かし回しますが、大きさは変えません。Direct Draw の
  スプライトとメタボールは、Draw Matrix が置く 1 つの物なので、行列のスケールで
  大きさも変わります（[Direct Draw](direct-draw.md)）。モデルとそのメッシュは、
  どちらでも Draw Matrix に合わせて拡大縮小します。これはどのエンジンでも同じです。
* **アクターのスケールはスケールで、単位変換ではありません：** 持ち主を 2 倍に
  すると、Draw Matrix で置いたパーティクルの間隔が 2 倍になり、モデルも 2 倍に
  なります。これはどのエンジンでも同じです。単位を「変換」するために Unreal の
  アクターのスケールを 100（や 0.01）にしないでください。変換はランタイムが
  すでに行っているので、エフェクトが 100 倍大きく（小さく）なります。
* **Render Graph はメートルで見ます：** Render Graph はどのエンジンでも
  エフェクトのワールド（メートル）で評価されます。そのため、カメラ距離での
  フェード、速度による引き伸ばし、デカールの大きさは、持ち主のスケールや
  エンジンの単位に関係なく同じ数値になります。デカールとメタボールの大きさは
  メートルです。ソフトパーティクル（Depth Fade、Camera Fade）もメートルで測ります。
* **メートルで決まった長さ：** バウンズの余白（持ち主のスケールでは変わりません）、
  Draw Stack の 1 段（カメラ側へ 1 mm）、リボンの幅も同じようにエンジンの単位に
  なります。
* **デバッグ表示はエンジンのワールドに出ます：** Debug Text と Debug Model の
  Matrix はエフェクト空間です。エンジンの単位と軸で同じ場所に表示され、
  Debug Text の大きさはメートルです。
* **エフェクトが返す値はエフェクト空間です：** Output Property の値とルートの値は
  メートル・Y が上で、エフェクトの原点からの相対値です。**World Position** だけは
  絶対座標なので、原点を足す必要はありません。それ以外の値は、
  **Convert Effect To World** / **Effect Location To World**（Unreal）と
  `ConvertEffectToWorld` / `EffectPositionToWorld`（Unity）でエンジンの
  ワールドの値にできます。[ゲーム I/O](game-io.md) を参照してください。
* **1 つのワールドに 1 つの座標系：** ワールドを共有するエフェクト（World Field）は、
  同じ軸と 1 m あたりの単位を使ってください。違う場合、エンジンは 1 回だけ警告を
  出し、ワールドは最初のエフェクトの座標系を使います。
* **表の値の出どころ：** 各エンジンの軸と単位は、エンジン定義
  （`Assets/Engines/<engine>.json` の `coordinates`）に書いてあります。エディターは
  これでエンジンのメッシュを変換し、各エンジンの既定値がこれと同じことをテストで
  確かめています。自作のエンジンも同じように空間を書きます
  （[自作のエンジンへの組み込み](custom-engine.md#engine-definition)）。
* **独自の空間を持つゲーム**（Z アップのゲーム、別の単位）は、エフェクトを再生する
  ところで座標系を変えます。Unity は `LiberaFxEffect.CoordinateBasis`
  （インスペクターかスクリプト、次の Play から）、Unreal は Libera Effect
  コンポーネントの **Effect Axes** と **Host Units Per Metre**（詳細パネルか
  Blueprint）、Godot は再生前にプレイヤーの `set_coordinate_basis()` です。
  エフェクトはこれまでどおりメートル・Y アップで作ります。

## 同じ機能で、呼び方が違うもの

次の項目は機能の不足ではありません。エンジンごとのやり方で同じことができます。

* **スクリプトアクション**（`action.` で始まる出力 Signal でゲームのコードを動かす）：Unity は `BindScriptAction`、Godot は `bind_script_action`。Unreal では Blueprint のイベント **On Signal**（または **Bind Signal**）で出力 Signal を受け、そこで入力プロパティを設定します。[ゲーム I/O](game-io.md) を参照してください。
* **Godot の Direct Draw** では、メッシュとテクスチャを `set_mesh_binding` / `set_texture_binding` で割り当てます。[Direct Draw](direct-draw.md) を参照してください。
* **エンジンメッシュの Point Set** は、各エンジン固有の軸と単位（Unreal：Z アップ・cm・左手系、Unity：Y アップ・m・左手系、Godot：Y アップ・m・右手系）を effect space（Y アップ・m）へ変換するため、位置・法線・接線・Binormal・ポーズ・モーフ差分・**Point Set Weight** の高さは 3 エンジンで同じように動作します（メッシュのピボット位置はアセットに依存します）。[Point Sets](point-sets.md#use-engine-meshes) を参照してください。
