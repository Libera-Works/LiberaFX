---
title: MCP クライアントを接続する
---

# MCP クライアントを接続する

> **対象：** テクニカルアーティスト・AI 連携利用者向け — MCP クライアントからドキュメント参照、グラフ編集、ライブプレビュー確認を行います。

LIBERA FX は、現在の制作グラフをローカルの Model Context Protocol（MCP）サーバーで公開します。MCP クライアントからグラフを確認・編集できます。これはエンジンのライブプレビュー接続とは別の仕組みです。編集対象のドキュメントをアクティブにして、エディターを起動したままにしてください。

## 安全に接続する

既定の Streamable HTTP エンドポイントは次のとおりです。

```text
http://127.0.0.1:8765/mcp
```

サーバーは loopback のみで待ち受けます。LIBERA FX と同じコンピューター上で MCP クライアントを実行してください。別のコンピューターやリモート／クラウドのクライアントから、エディターのリスナーへ接続することはできません。すべてのリクエストに `X-LiberaFx-Token` ヘッダーが必要です。ブラウザー由来の Origin リクエストは拒否されます。

1. LIBERA FX で **ウィンドウ → MCP 接続...** を選びます。**MCP 接続**パネルに、現在の **Streamable HTTP エンドポイント**と `X-LiberaFx-Token` が表示されます。
2. **トークンを表示**を選び、隣の **コピー**ボタンでコピーします。**接続の設定をコピー** は、アドレスとトークンを、多くのクライアントが受け取る形（`mcpServers`）でまとめてコピーします。このコンピューターにある、クライアント自身の設定ファイルに貼り付けます。トークンはパスワードと同様に扱い、チャット、ソースファイル、共有設定、ログへ貼り付けないでください。エディターを再起動すると新しいトークンになります。
3. ポートを変更する場合は、**編集 → 設定... → サーバー**を開き、**MCP ポート**を変更してディスクのボタン（**サーバー設定を保存**）を押します。変更は LIBERA FX の再起動後に適用されます。再起動後に **ウィンドウ → MCP 接続...** を開き、表示されたエンドポイントを使ってください。
4. 同じパネルに **AI 操作用スキル**の欄があります。**同梱 SKILL.md** に、エディターに同梱されたスキル（エディターのフォルダー内の `Skills/liberafx-operator/SKILL.md`）の場所が表示されます。AI クライアントのスキル用ディレクトリを絶対パスで入力し（`liberafx-operator` フォルダーは自動で追加されます）、**導入 / 更新**を選びます。フォルダーごと導入されます。`SKILL.md` は、AI がどの作業でも読むファイルです。`references/` には、リボン、流体、マテリアルなど作業ごとのファイルがあり、AI は必要なときだけ読みます。古いスキルを更新するときは **既存のファイルをバックアップして置き換える** をオンにします。変わるファイルは、同じ場所の `backup-...` フォルダーに残ります。自分で置いたファイルには触れません。導入後、クライアント側でスキルを読み込み直してください。スキルは、エフェクトの構成（ルートのカード、グラフ間を名前でつなぐこと、親の行列による配置、描画とマテリアル）と結果の確かめ方を AI に教えるものです。MCP 認証の代わりにはなりません。

![MCP ポートを設定するサーバー設定画面](../images/editor/settings-servers-ja.png)

## AI にこのガイドを読ませる

エディターには、インストールした版に合ったこのドキュメント（英語・日本語）が `Docs` フォルダーとして同梱されています。MCP クライアントは次の3つの読み取り専用ツールでこれを読めるため、記憶に頼らずガイドに沿って機能を説明できます。

| ツール | 内容 |
| --- | --- |
| `libera_docs_list` | 同梱ページの一覧を、タイトルと見出し付きで返します（`language` は `en` か `ja`）。操作用スキルのファイルの一覧も返します（`operatorSkill`）。 |
| `libera_docs_search` | 指定した語をすべて含む節を探し、短い抜粋を返します。 |
| `libera_docs_read` | 1ページ、またはその中の1つの `section` を Markdown で返します。 |

たとえば「Point Set とは何？ 先にガイドを読んでから答えて」と頼みます。操作用スキルは、ガイドを検索して読み、`libera_graph_list_node_types` でノード定義も確かめ、ガイドとエディターが食い違う場合はそう伝えるよう指示しています。読めるのはエディターに同梱されたページだけで、ほかのファイルは開きません。

スキルの `SKILL.md` しか持たないクライアントも、残りのファイルを同じ方法で読めます。たとえば `libera_docs_read` のページに `operator-skill/references/graph-editing` を指定します。内容は英語です。

## ツールでできること

![MCP AI アシスタントの流れ：自然な言葉の指示 → ローカル MCP サーバー → 編集可能な .lfxproj グラフ → エンジンプレビュー](../images/diagrams/mcp-ai-workflow.png)

ツールの一覧はエディターが提供します。クライアントは `tools/list` で一覧を取得し、各ツールの説明で用途を確認します。一覧を短くするため、長い説明は入れていません。末尾が `Help: libera_tool_help.` の説明には続きがあり、`libera_tool_help` にツール名を渡すと全文を返します。答えも短くしています。設定していない値は省き、`libera_graph_read` は、ノードの中のグラフについてはノードの一覧だけを返します（すべて読むには `childGraphs: true`）。知らない引数、足りない引数、型の違う引数がある呼び出しは何も変えず、どの引数が違うか、何が必要か、近い名前は何かを答えます。主な分類は次のとおりです。

| 分類 | ツール | 補足 |
| --- | --- | --- |
| ドキュメント操作 | `libera_graph_status`、`libera_graph_open_project`、`libera_graph_save_project`、`libera_files_upgrade` | ファイルダイアログを使わず、絶対パスで `.lfxproj` を開く・保存します。既存ファイルへの上書きには `overwrite: true` が必要です。`libera_files_upgrade` は[以前の版のファイルを変換](batch-conversion.md#upgrade)します。`write: true` がなければ見るだけです。この版には、変換するものがまだありません。 |
| グラフを読む | `libera_graph_read`、`libera_graph_list_node_types`、`libera_graph_describe_node_ports`、`libera_graph_list_enums`、`libera_graph_describe_group`、`libera_graph_describe_spawnable`、`libera_graph_describe_runtime_outputs`、`libera_spawnable_runtime_capabilities`、`libera_graph_particle_capabilities` | 読み取り専用です。ノードの種類・ピン・パラメーター・既定値は、インストール済みの定義から返します。種類の一覧は、今いるグラフで使える型だけを返します（`usableHere`・`places`。すべて見るには `usableHereOnly: false`）。使えない型の作成は拒否されます。 |
| 階層の移動 | `libera_graph_enter`、`libera_graph_up` | Group、Spawnable Group、ルートのカードのグラフ（World Field・World Topology・Attribute）に出入りします。 |
| 編集 | `libera_graph_create_node`、`libera_graph_connect_nodes`、`libera_graph_disconnect_nodes`、`libera_graph_set_parameter`、`libera_graph_set_node_type`、`libera_graph_rename_node`、`libera_graph_move_node`、`libera_graph_delete_node`、`libera_graph_replace_unknown_node`、`libera_graph_apply_plan`、`libera_graph_insert_reroute`、`libera_graph_remove_reroute`、`libera_graph_set_code` | `libera_graph_set_code` は[コードノード](code-node.md)のテキスト全体を書き換えるか、新しく作ります。テキストに間違いがあれば何も変えず、間違いを行番号付きですべて答えます。`libera_graph_create_node` には、新しいノードの名前（`name`）と値（`parameters`）も渡せます。`libera_graph_apply_plan` は複数のノードと配線を1回の呼び出しでまとめて追加します。`parameters` で新しいノードの値を、`changes` で今あるノードの値を決められます。値が 1 つでも間違っていれば何も変わらず、間違っている値をすべて答えます。元に戻すのも 1 回です。`blocks` を渡すと、処理ごとにコメントの枠で分け、題名と説明を付けます。枠をまたぐ値は名前付きリルートで渡します。ノードが 40 個以上のときは `blocks` が必要です。 |
| 元に戻す・やり直す | `libera_graph_undo`、`libera_graph_redo` | ドキュメントの履歴を1編集ずつ戻す・進めます。別の階層で行った編集も対象です。 |
| Group と時間 | `libera_graph_move_into_group`、`libera_graph_expose_parameter`、`libera_graph_expose_curves`、`libera_graph_configure_group_item`、`libera_graph_set_group_instance_value`、`libera_graph_reset_group_instance_value`、`libera_graph_set_group_places`、`libera_graph_set_curve`、`libera_graph_set_signal_keys`、`libera_graph_list_modules`、`libera_graph_insert_module` | **ワールド CPU Particle** などの標準モジュールは、リンクしたインスタンスとして追加されます。 |
| レイアウト | `libera_graph_preview_layout`、`libera_graph_apply_layout` | 指定したノードを左から右へ整列する案を確認してから適用します。 |
| 描画順 | `libera_draw_order`、`libera_draw_order_move`、`libera_draw_order_groups` | Draw Stack（スコープ、Sort Group、描画順に並んだレンダラーカード）を読み、レンダラーをスコープと Target の中で動かし、Sort Group を追加・名前変更・Global Order の変更・削除します。編集 1 回が元に戻す 1 回分です（[Draw Order](draw-order.md)）。 |
| 品質とLOD | `libera_quality_lod`、`libera_quality_settings` | エフェクトのLODの距離（プリセットまたはカスタム）、ヒステリシス、切り替え時間（LOD Fade の時間）、品質ティアごとの各行（描画、レンダラーカード、Spawnable Group。行は上の行が描画するところでだけ描画）と Feature Level ごと（action `featureLevel`）のメンバーシップを読み書きし、プロジェクトのティア名、既定のティア、LODプリセット、LOD の切り替え時間（自分の値をもたないエフェクトが使う）、任意のバジェット（エフェクトのグループ、優先度、超過時の動作とプロジェクトのバジェットグループ）を読み書きします（[Quality and LOD](quality-lod.md)）。 |
| 対象 Renderer | `libera_target_renderers`、`libera_graph_not_drawn` | プロジェクトで使うレンダラーを読み、選びます。Feature Level（LIBERA FX 独自の段階）、描けるもの、まだ誰も確認していないものも返します（[レンダラーごとに描けるもの](engine-differences.md#renderers)）。`libera_graph_not_drawn` は、開いているエフェクトのうち、どれかのレンダラーで描かれないノードを、場所、理由、そのとき起きることとともに返します。 |
| 描画ビュー | `libera_render_view`、`libera_render_view_set` | エフェクトのルートと各 Spawnable Group の描画ビューを読み、1 つを設定します（既定は Game）。設定 1 回が元に戻す 1 回分です（[描画ビュー](render-graph.md#render-view)）。 |
| プレビュー範囲 | `libera_preview_range` | プレビューの時間範囲を読みます。自動（エフェクトが終わるまで再生して最初に戻る。測った長さ、または終わらない）か、プロジェクトに保存した範囲です。`auto`、または開始と終わりを秒で指定した `custom` を設定します。設定 1 回が元に戻す 1 回分です（[プレビュー範囲](editor-reference.md#preview-range)）。 |
| プレビューの動き | `libera_preview_motion` | エンジンのプレビューでエフェクトのオーナーをどう動かすかを読み書きします。`stationary`、`circle` / `sphere`（半径、速さ）、`drag`（モーションパッド。`dragX`/`dragY`/`dragZ` でその場で動かす）、`path`（点、速さ、ループか往復、パスの向きを向く）、`scatter`（箱の中のランダムな場所に 1〜64 個のコピー、ランダムな向き、シード。ループのたびに選び直す）、`graph`（動きのグラフ。入るノードは `graphNodeId`。`asGraph` で circle・sphere・scatter をグラフにする）。プロジェクトに保存し、変更 1 回が元に戻す 1 回分です（[プレビューの動き](editor-reference.md#preview-motion)）。 |
| 水のしぶき | `libera_add_spray` | 水の Fluid 3D にしぶきを付けます。メニューの **しぶきを追加** と同じで、Attribute Graph に Event Points、Effect Graph に GPU で動かす Particle カードができ、しずくは落ちて水に入ると消えます。元に戻す 1 回分です（[水のしぶき](point-sets.md#spray-of-water)）。 |
| プレビューの絵 | `libera_preview_pictures` | 短いエフェクトを目で確かめます。接続中のエンジンが、指定した時刻（既定は 0、0.03、0.07、0.1、0.2、0.3 秒）の絵を描き、1 枚に並べて返します。シードとカメラは固定なので、`compare: true` にすると前回の絵が上、今回の絵が下に並びます。エンジンで見ているプレビューには影響しません。[エンジンごとの違い](engine-differences.md)も見てください。 |
| 絵に書き出す | `libera_write_pictures` | 開いているエフェクトの Fluid 2D、Fluid 3D、Procedural Texture を、続いた絵として書き出します。タイルを並べた PNG 1 枚か、1 コマごとの PNG で、透明を持ちます。流体は接続中のエンジンがそれだけを描き（既定は 2 秒で 64 コマ）、テクスチャはエディターが自分で描きます（既定は 1 秒で 15 コマと、暗いコマ用の空のタイル）。`folder` は毎回必要で、フルパスで渡します。エンジンへの取り込みはしません。ほかの設定はカードに残るので、変えたカードは `nodeId`、`folder`、`replace` だけでもう一度書き出せます。返事には明るさ（スプライトの色に掛ける数）と、Sprite レンダラー用の `spriteData` が入ります。`openInSpriteEditor` はシートをスプライトエディターで開きます。[エンジンごとの違い](engine-differences.md)も見てください。 |
| Effect ノード | `libera_effect_node_add`、`libera_effect_node_status`、`libera_effect_node_update` | 別の `.lfxproj` をアクティブなエフェクトの中で再生する Effect ノードを置く、Effect ノードをファイル・見つからないか・変わったかと一緒に一覧する、ファイルを今すぐ読み直す、1 つをユニーク化する（プロジェクトに保存するのは参照だけ。[Effect ノード](groups.md#effect-nodes)）。 |
| シード | `libera_seed` | エフェクトの乱数をどこから作るかを読み、または決めます。設定 1 回が元に戻す 1 回分です。`fixed` とシード（0〜4294967295、既定は 0）、`shared`（ゲームの次のシード）、`trulyRandom`（完全にランダム）から選びます（[同じ見た目をくり返す、毎回変える](time-and-determinism.md#seeds)）。 |
| ゲームタグ | `libera_game_tags` | エフェクトのルートの Game Tags を読むか、設定します（カンマか改行で区切った自由入力。空文字で消します）。設定 1 回が元に戻す 1 回分です。ゲームタグはチームのルールで、エフェクトタグとは別です（[ゲームタグと時間](game-tags.md)）。 |
| 固定ステップ | `libera_fixed_step` | エフェクトの固定ステップのシミュレーションを読み、刻み（オフ・30・60・120 Hz）と 1 フレームの最大ステップ数を設定します。設定 1 回が元に戻す 1 回分です（[固定ステップ](time-and-determinism.md#fixed-step)）。 |
| Render Graph の向き | `libera_render_graph_orientation` | レンダラーの向きのピンを決めているものを読みます。変えるときは、Render Graph にノードか付属のグループを置いてつなぎます（[向き](render-graph.md#which-way-it-faces)）。 |
| ファイルの点 | `libera_point_file` | OBJ・PLY・glTF・FBX を [Point File](point-sets.md#point-files) ノードに読み込みます。すでに選んだファイルの読み直しもできます。新しい OBJ と PLY には `up`・`front`・`metresPerUnit` が要ります。ファイルに書かれていないからです。glTF と FBX には要りません。`pointsFrom` を `surface` にして `count` と `seed` を渡すと、モデルの面に点を均等に散らします。`values` で、ファイルのほかの数値のうち属性にするものを選びます。点の数、メートルでの大きさ、値とその型、読まなかったものを返します。 |
| 焼き込み | `libera_field_bake` | Simulation Field ノードを（0 秒から焼き込み秒数ぶん）ノードに焼き込み、「焼き込みを再生」をオンにします。`clear` で焼き込みを消します。SDF Field ノードなら、形状またはメッシュファイルを距離の格子に焼き込みます（ソース = 焼き込み）。Flow Map Field ノードなら、焼き込み元の World Field を `Baked/<ノード名>.png` に焼き込んでスケールを設定します。Point Set Output ノードなら、0 秒の時点の点を固定し、「固定した点を使う」をオンにします。 |
| 頂点アニメーション | `libera_vertex_animation` | アニメーション付きの `.glb` を[Vertex Animation](vertex-animation.md)ノードに読み込みます。`.glb` と、動きの入った `.exr` テクスチャも読めます。読み直しもできます。どのアニメーションを使うか、ループ、開始、1 秒のフレーム数を選べます。ファイルにあるアニメーション、フレーム、メートルでの大きさを返します。 |
| Connect | `libera_graph_particle_connect` | **Particle** カード（CPU・GPU）の [Topology と Constraint のカード](constraints.md#connect)を、一覧・追加・移動・削除します。使うつながりが上にない Constraint も直せます。 |
| Topology | `libera_graph_create_topology`、`libera_graph_bind_renderer_topology`、`libera_graph_inspect_particle_topology`、`libera_graph_read_particle_topology`、`libera_graph_delete_topology_draft` など `*_topology*` のツール | 線は通常、パーティクルの Topology Graph に普通のノードとして組みます。一部のツールは古い Topology の下書きを扱います。各ツールの説明を確認してください。 |
| サンプル | `libera_create_particle_sample`、`libera_create_game_effect`、`libera_create_effect_sample` | 動作するサンプルを、開いているドキュメントに追加します。 |
| GPU パーティクル・Fluid | `gpu_describe`、`gpu_create_particle`、`gpu_read_program`、`gpu_apply_plan`、`gpu_compile`、`gpu_export_source`、`gpu_export_bundle`、`gpu_open_workspace`、`gpu_runtime_status` | `gpu_create_particle` は **動かす場所** が **GPU** の **Particle** カードを作り、中身の編集と `runsOn` の切り替えは `libera_graph_*` で行います。`gpu_read_program`・`gpu_compile`・`gpu_export_source`・`gpu_export_bundle` はコンパイラーが作った内容の参照・出力用（読み取り専用）、`gpu_apply_plan` と `gpu_open_workspace` は **Fluid 2D**・**Fluid 3D** 用です。コンパイルしても GPU 上では何も実行しません。 |
| コンパイルと最適化 | `libera_graph_compile`、`libera_graph_compile_spawnable`、`libera_graph_analyze_optimization` | グラフを変えずに検証し、書き出しサイズを比べます。 |
| エンジンのアセットと描画 | `libera_assets_search`、`libera_asset_folders`、`libera_asset_details`、`libera_asset_thumbnail`、`libera_asset_metadata_search`、`libera_asset_metadata_set`、`libera_render_create_model`、`libera_render_create_sprite`、`libera_render_assign_asset`、`libera_render_status`、`libera_target_engines` | アセットの参照に対応したエンジンの接続が必要です。メタデータは LIBERA FX 側に保存され、エンジンのアセットは変更しません。アセットはエフェクトの対象エンジンごとに記録されます（[エンジンごとのリソース](production-workflow.md#engine-resources)）。 |
| ライブラリのアセット | `libera_library_assets` | 多くのエフェクトで共有するアニメーションです（#227、`kind=sprite`）。`list`（ライブラリのアニメーションごとに、リビジョン、ロック、使っているレンダラー）、`save`（ノードのスプライトアニメーションを新しいライブラリのアニメーションとして保存し、それを使う）、`link` / `unlink`（既存のものを使う / ローカルのコピーにする）、`lock` / `unlock`。`kind=points`（#215）は Point Set ライブラリで同じことをします。`save` は Point Set Output のソースのノードをライブラリにし、`link` は External Points カードがライブラリの Point Set を `load=hard`（パッケージに入る）か `soft`（ライブラリの出力ごとの `.lfxpts` ファイル、またはエフェクトの `.lfxbundle` に入れて書き出す。エンジンはそれをエフェクトのスロットに割り当て、出力と点の種類が同じで、エフェクトが読む組み込みの列をすべて持つライブラリなら差し替えられる）で読むようにし、`unlink` はカードをローカルに戻します。ファイルは Group ライブラリのディレクトリに置かれます。 |
| 共有の Point Set | `libera_shared_point_names` | プロジェクトに登録した Point Set の共有名の一覧です（#201）。`list`（名前ごとに、読んでいる External Points カード）、`set`（名前やグループを追加・置き換え。属性は `Size:Float, Tint:Float3` の形）、`remove`（エフェクトが読んでいる間は `confirm=true` がないと消しません）。一覧はプロジェクトのプロジェクト設定ファイルに保存されます。 |
| プロジェクト設定ファイル | `libera_project_settings_file` | レンダーターゲットのスロット、共有名、マテリアルパラメーター、プロジェクトの `owner`（オーナー名）、使わないノードパックを入れるファイルのフルパスです（#216）。`owner` を渡すとその名前を決めます。プロジェクトが出すフルネーム（`studio.params/Glow`）の先頭になり、何かが使い始めたあとは変えられません。`nodePack` と `useNodePack` を渡すと、**設定 > プロジェクト > ノードパック** と同じように [GPU ノードのパック](node-packs.md#own-gpu-nodes)を使うかどうかを変えます。`mathPrecision`（`fast` か `exact`）を渡すと、[Sin や Pow などの精度](scalar-math-nodes.md#precision)を決めます。`path` を省くと読みます（使っている `file`、`shared`、見つかったパックの `nodePacks`、件数）。フルパスを渡すと、チームの共有フォルダーやリポジトリの中のファイルを指定でき、一覧をそこから読み直します。`""` ならローカルの既定のファイルで、ほかの人には見えません。[共有名](point-sets.md#shared-points)を参照してください。 |
| マテリアルパラメーター | `libera_material_parameters` | エンジンのマテリアルがパーティクルごとに読む[Material Parameters](material-parameters.md)の一覧です。LIBERA FX のものと、プロジェクトのもの（最大 32 個）があります。`list`、`append`（名前、意味、x・y・z・w の中身、既定値。プロジェクトにまだ無いときだけ `owner` も必要）、`retire`（引退）。一覧は増えるだけなので、番号は変わりません。変更したあとは、コンバーターの [`parameters` コマンド](batch-conversion.md#material-parameters)でシェーダーファイルを書き出します。 |
| グローバルゲーム I/O | `libera_global_game_io` | プロジェクトの[すべてのエフェクトに共通の入出力](game-io.md#global-game-io)です。`list`（項目ごとに、使っているエフェクト）、`set`（`id` なしなら新しい項目：名前、種類、型、初期値、メモ。`id` を渡すと、渡した項目だけ変更）、`remove`（エフェクトが使っている間は `confirm=true` が必要）。カードで使うには、`libera_graph_set_parameter` で `scope` を `Global` にし、続けて `name` を設定します。 |
| 依存関係 | `libera_dependencies` | プロジェクトの依存関係（開いているエフェクトのフォルダーとグループライブラリにあるすべてのエフェクト。開いていないファイルも含みます）に問い合わせます。`depends_on`（頼っている先）、`depended_by`（頼られている先）、`impact`（削除や名前変更で壊れるもの）、`checks`（だれも出していないタグの読み取り、種類の違い、1 文字違いのタグ、読み合い）、`vertices`（すべての頂点）。頂点は ID で表します（`effect:<assetId>`、`channel:fields:Wind` など）。`incomplete: true` は読めないファイルがあったことを示し、空の答えでも「何もない」とは言えません。[だれが何を読むか](fields.md#dependencies)を参照してください。 |
| 見つからないアセット | `libera_missing_assets`、`libera_missing_assets_reassign` | エフェクトが見つけられないアセットの参照（消えたローカルファイル、接続中のエンジンにないエンジンのパス。`check: true` で今エンジンに問い合わせます）を、使っている場所と一緒に一覧にします。1 か所だけ、またはそのパスのすべての使用箇所を、元に戻す 1 回分の編集で割り当て直します。[「見つからないアセット」と出る](troubleshooting.md#missing-asset) を参照してください。 |
| 絵の計算の量 | `libera_picture_cost` | Procedural Texture と Procedural Material について、インスペクターと同じ内容を読みます。テクスチャを 1 枚出すだけのマテリアルの約何倍か、計算の多いノード、計算を減らす方法です（[絵の計算の量](procedural-resources.md#what-a-picture-costs)）。計算の数で、時間ではありません。 |
| 制限とコスト | `libera_limits`、`libera_statistics` | すべての制限を種類（一時的な制限、未実装の機能、本当の制約）付きで一覧にします。開いているエフェクトをエディターのランタイムで数秒動かし、CPU 時間、パーティクル、メモリ、カウンターを原因の制限と一緒に読みます。CPU パーティクルのどの段階が速い経路から外れたかと、その理由も読めます。Spawnable Group のインスタンスをまとめて複数のスレッドで進めたか、1 つずつ進めたならその理由も返します（[制限とコスト](limits-and-costs.md)）。Spawnable Group の中の GPU で動かす Particle カードごとに、エンジンがインスタンスを 1 ステップ 1 回のディスパッチでまとめて動かすか、インスタンスごとに動かすかとその理由も返します（`gpuBatch`。[GPU の子インスタンス](limits-and-costs.md#gpu-children)）。`profilePath`（`.lfxprofile`）を渡すと、そのプロファイルのバジェットの下で再生し、非表示や停止になるか、どの上限を超えたかを返します（[Quality and LOD](quality-lod.md#budget)）。このマシンでのエフェクトの CPU 側の時間も、1 スレッドと複数スレッドで内訳付きで測ります（`cpuCost`。測っている間はタイムラインが止まります。[このマシンでの CPU](limits-and-costs.md#cpu-on-this-machine)）。 |
| プレビュー | `libera_preview_clients`、`libera_preview_reconnect`、`libera_preview_playback`、`libera_preview_telemetry`、`libera_preview_watch_values`、`libera_preview_profile_control` | 共有のタイムラインを操作し、接続中のエンジンが報告する値を読みます（`libera_preview_clients` には、エンジンごとのプレビュー中のエフェクトの `statistics`（捨てた値付き Signal の発火数など）と、エディターが出す警告が入ります）。 |
| ドキュメント | `libera_docs_list`、`libera_docs_search`、`libera_docs_read` | 上の節を参照してください。 |

## エディター内の AI チャット

**ウィンドウ → AI チャット** も同じサーバーを使いますが、使えるツールは一部です。アクティブなグラフの読み取りと編集（`libera_graph_read`、ノードの種類とピン、`libera_graph_create_node`、`libera_graph_connect_nodes`、`libera_graph_set_parameter`、`libera_graph_apply_plan`、`libera_graph_enter` / `libera_graph_up`、レイアウトなど）と、3つのドキュメント用ツールです。`libera_docs_list`・`libera_docs_search`・`libera_docs_read` を含む読み取り専用のツールは、確認なしで実行されます。グラフや編集中の階層を変えるツールは、実行前に必ず確認を求めます。ファイルを開く・保存する、元に戻す・やり直す、サンプル、アセット、プレビューの操作はチャットでは使えません。エディターの画面か、外部の MCP クライアントを使ってください。

## クライアント設定の例

エディターに表示されている URL とトークンを使います。既定以外のポートを設定した場合は URL も変更してください。クライアントごとに設定形式は異なります。以下は現在の Streamable HTTP 設定例で、実際のトークンは含みません。

### GitHub Copilot CLI または VS Code Copilot

Copilot CLI のユーザー設定には `$COPILOT_HOME/mcp-config.json`（未設定の場合は `~/.copilot/mcp-config.json`）を使います。VS Code の Copilot も MCP サーバー設定 UI または対応する設定ファイルで、共通の `mcpServers` 形式を利用できます。

```json
{
  "mcpServers": {
    "liberafx": {
      "type": "http",
      "url": "http://127.0.0.1:8765/mcp",
      "headers": {
        "X-LiberaFx-Token": "${LIBERAFX_MCP_TOKEN}"
      }
    }
  }
}
```

エディターからコピーした値を `LIBERAFX_MCP_TOKEN` として、クライアントを起動するローカル環境に設定してください。トークンやユーザー固有の秘密情報を含む設定ファイルをコミットしないでください。設定場所や最新の項目は [Copilot MCP 設定リファレンス](https://code.visualstudio.com/docs/agents/reference/mcp-configuration)を確認してください。

### Claude Code

プロジェクト単位の `.mcp.json` では、カスタムヘッダー付き HTTP サーバーを次のように設定できます。

```json
{
  "mcpServers": {
    "liberafx": {
      "type": "http",
      "url": "http://127.0.0.1:8765/mcp",
      "headers": {
        "X-LiberaFx-Token": "REPLACE_WITH_TOKEN_LOCALLY"
      }
    }
  }
}
```

プレースホルダーはローカルで置き換えます。エディター再起動後はトークンが変わるため、未追跡のローカル設定またはユーザー単位の設定に保存し、共有プロジェクトの設定としてコミットしないでください。設定方法の詳細は [Claude Code の MCP ガイド](https://code.claude.com/docs/en/mcp)を参照してください。

## 会話の例

以下は依頼の例であり、ノード名や ID を固定するものではありません。まず現在のグラフとノード一覧を確認し、LIBERA FX が返した正確な種類・GUID・ピン ID を使うよう依頼してください。

### 簡単なエフェクトグラフを作る

> **依頼：** アクティブなグラフと使用できるノードを確認してください。小さな時間変化するパルスを提案し、既存の内容を置き換えたり削除したりする場合は先に確認してください。承認後、取得した ID とピンを使って必要なノードを作成・接続してください。
>
> **クライアント：** `libera_graph_read` でグラフを読み、`libera_graph_list_node_types` で使える種類を確認します。承認後に `libera_graph_create_node` と `libera_graph_connect_nodes` で編集し、最後にグラフを読み直して結果を確認します。

### サンプルから始める

> **依頼：** 開いているドキュメントに GpuCurlTurbulence サンプルを追加してください。
>
> **クライアント：** `libera_create_particle_sample` をそのスタイルで呼びます。サンプルはルートグラフ（および World Field / World Topology / Attribute グラフ）に貼り付けられます。完成した見た目が欲しいときはこちらです。**ファイル → テンプレートから新規** にも同じエフェクトがあります。`libera_create_game_effect` は、自分で作り込むための簡単な部品（打撃・斬撃・炎・魔法陣・爆発・雨・雪・雷など）を、`libera_create_effect_sample` はエンジンのアセットを使う小さなサンプル（色の箱・スプライト・スプライトアニメーション・ヒットマーク）を追加します。

### 機能の意味をたずねる

> **依頼：** Attribute Graph のカードは何をするもの？ ガイドに沿って答えてください。
>
> **クライアント：** `libera_docs_search` を `Attribute Graph` と `language: "ja"` で呼び、最も合う節を `libera_docs_read` で読みます。用途・エディター上の場所・制限をまとめ、参照したページ名も伝えます。

### 配線に reroute を追加する

> **依頼：** 指定した2つのノード間にある配線へ reroute を追加してください。他の接続は変更しないでください。
>
> **クライアント：** `libera_graph_read` で正確な送信元・接続先 GUID とピン ID を確認し、`libera_graph_insert_reroute` を呼び出してからグラフを再確認します。

### ライブプレビュー中に値を調整する

> **依頼：** ライブプレビューが接続されています。`Pulse` ノードを探し、既存の intensity パラメーターを `0.75` にしてください。変更前に対象ノードとパラメーターを確認し、変更後はプレビューピアが値を更新したか調べてください。
>
> **クライアント：** `libera_preview_clients` でピアを確認し、`libera_graph_read` でノード ID とパラメーターを読みます。`libera_graph_set_parameter` で値を変更し、必要なら `libera_preview_telemetry` で利用可能な実行時サンプルを確認します。

グラフ編集はアクティブな制作ドキュメントを変更します。接続中で対応するエンジンプレビューには変更が届く場合がありますが、MCP サーバー自体がエフェクトを描画するわけではありません。エンジンのプレビューと診断表示で結果を確認してください。エンジン接続は[接続からゲームでの再生まで](production-workflow.md)、画面内の場所は[ウィンドウ・パネル一覧](editor-reference.md)を参照してください。
