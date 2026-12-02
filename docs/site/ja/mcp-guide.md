---
title: MCP クライアントを接続する
---

# MCP クライアントを接続する

LIBERA FX は、現在の制作グラフをローカルの Model Context Protocol（MCP）サーバーで公開します。MCP クライアントからグラフを確認・編集できます。これはエンジンのライブプレビュー接続とは別の仕組みです。編集対象のドキュメントをアクティブにして、エディターを起動したままにしてください。

Unreal 専用の実験的 CPU Sprite アルファでは、`libera_graph_set_cpu_sprite_topology` にルートシステムと唯一の Sprite 描画の ID、および方向・集約・空時の動作・自分を含めるか・予算をすべて明示します。確認は `libera_graph_get_cpu_sprite_topology`、削除は `libera_graph_remove_cpu_sprite_topology`。`libera_graph_export_cpu_sprite_topology` は新しい絶対ローカル `.lfxp` に出力し、上書きせず、グラフ限定チャットでは使用できません。通常出力・GPU 対応・描画検証済みを意味しません。厳格な条件、素材とイベントの制限は [CPU パーティクル](cpu-particles.md#実験的-cpu-sprite-アルファのトポロジーunreal) を参照してください。

別の **未検証・Unreal 専用の CPU Ribbon と Sprite 共有実験**は `libera_graph_particle_capabilities` で利用可能状態を確認できます。ルート CPU Particle に Sprite Draw を2つ用意し、ルートに `CpuRibbonSpriteRoles` ノードを追加します。CPU Particle の `libera_graph_describe_node_ports` で描画参照出力 `cpu-renderer:{renderer GUID}` を確認し、`libera_graph_connect_nodes` の `sourceId` に CPU Particle、`targetId` に役割ノード、`sourcePortId` に対応する出力、`targetPortId` に `ribbon` または `sprite` を指定します。異なる2出力を使ってください。名前で役割は決まりません。[CPU パーティクル](cpu-particles.md)に従いソースと binding を準備したら、`libera_graph_export_cpu_ribbon_sprite` にルート CPU の `nodeId` と新しい絶対ローカル `.lfxp` の `path` を指定します。描画 ID は接続から解決します。上書きせず、グラフ限定チャットでは使用できず、同名の付属ファイルも作ります。通常出力・Unity/Godot 対応・製品向け承認・描画検証済みを意味しません。PIE には明示的な実素材プレビューの opt-in、cooked Game には別の承認が必要です。

別の **未検証 Unreal Spawnable リボン実験**では、Spawnable のみを経由して CPU Particle へ移動し、`libera_graph_set_cpu_ribbon_diagnostic` を使います。`libera_graph_export_spawnable_cpu_ribbon` にその `nodeId` と新しい絶対ローカル `.lfxp` の `path` を渡すと、現在のグラフからテンプレート ID を決定します。再生中の個々のインスタンスを選ぶ必要はありません。Engine Material の `material:0` は Spawnable の全階層のスコープに対応付けます。リボン単独と Sprite 共有の両方で Chain／Trail、Single／Cross、幅カーブと波、入れ子 Spawnable、Delay、ルート On Destroy、destroy／signal route に対応します。Trail の履歴はインスタンスごとに独立し、波は各インスタンスの生成時刻から始まります。任意の Sprite 専用 Engine Material も全階層のスコープに対応付けます。容量は1～256、Unreal の Max Active Per Template は1～32です。Sprite の事前確保容量は再生開始時に 32 MiB の予算を確認し、超過フレームでは両描画を停止します。Spawn／Update の Particle Input Float・Bool・Vector3・Vector4 には Capture／Live や組み込み計算を接続できます。他の粒子システムや描画・通常 Graph Group・group asset・Signal／Mesh 入力・粒子出力・外部の放出／レート・Game I/O は拒否します。自然終了は On Destroy を実行して残りのインスタンスを描き切ります。Stop は即時停止し、On Destroy を実行しません。

GPU の `gpu_enable_ribbon_diagnostic` は既定の Billboard を実験的リボンに置き換えます。Sprite の同時描画は追加しません。`gpu_set_ribbon_renderer_name` は任意の表示名を変更しますが UUID は変えません。`libera_graph_export_spawnable_gpu_ribbon` に新しい絶対ローカル `.lfxp` の `path` のみを渡すと、エフェクト全体と GPU リボンごとのプロトタイプ・付属ファイル、テンプレート／システム／描画名と ID の一覧を出力します。各プロトタイプをインポートして既存の Unreal cooked 権限で登録し、一覧を使って対応するソースを割り当てます。インスタンスはソースを共有しますが、実行状態は別々です。Unreal 5.8 DX12 cooked Game のこの経路ではネイティブ軸の絶対 World 位置を使います。**発生位置（既定値）**が未接続の場合は Actor のワールド位置が既定値で、接続時は加算せず絶対位置を使います。Actor の回転・スケールは自動適用されず、「発生源の行列」は位置を変換せず行だけを渡します。Live の変更は今後のシミュレーションに反映され、既存粒子や軌跡は移動しません。有限な変換、固定放出、対応する入力が必要です。PIE 実素材は未対応、予算不足時は同時再生を拒否します。別のルート診断は引き続き原点・単位変換限定です。いずれも上書きせず、グラフ限定チャットでは使用できません。複数ファイル出力の失敗時は新規ファイルが残ることがあります。出力は承認や描画検証ではありません。独立して再利用できる Topology ソースと一般的な複数 consumer は未実装です。

GPU Spawnable 経路では、再生中の World Origin の変更時に既存粒子を再配置せず停止します。GPU の float 精度は有限で、大規模ワールド座標の精度は保証されません。Local 空間と PIE 実素材再生は未対応です。

CPU／GPU パーティクル Flow の **トポロジー** カードで **トポロジーを作成** し、必要なら名前を付け、不足するリボンまたは Sprite を追加します。トポロジーはこのシステムに属し、他のシステムとは共有できません。保存した下書きは出力できません。削除すると元の Renderer に戻ります。MCP では `libera_graph_create_topology`、`libera_graph_rename_topology_draft`、`libera_graph_delete_topology_draft` を使います。**既定の Sprite を実験的リボンに置き換え** は別の単一 Renderer 操作です。

CPU の **Sprite と粒子を共有するリボンを追加（実験中）** は Sprite を残し、別のリボン・素材入力・役割接続を1回の操作で追加します。既存リボンには Sprite を追加できます。リボン専用の Engine Material を接続し、容量を1～256に設定します。MCP では `libera_graph_add_shared_cpu_ribbon(nodeId)` と `libera_graph_remove_shared_cpu_ribbon(nodeId)` を使用します。リボン削除時は ID とプロファイル・波・Trail を含む設定が出力できない下書きに保持され、再追加時に復元します。素材入力は再接続してください。元に戻すと以前の状態が復元します。出力は実験的・未検証です。

GPU Flow にも同じ共有 Renderer 操作があり、MCP では `gpu_add_shared_ribbon_sprite`、`gpu_remove_shared_ribbon_sprite`、`gpu_set_shared_topology_name`、`gpu_set_shared_sprite_name` を使います。Sprite の削除時は出力できないトポロジー下書きが残ります。別の Unreal cooked 出力は実験的・未検証であり、通常出力や再生承認ではありません。Sprite は既定の白と粒子の色・サイズ・回転を使用します。Sprite の独自素材と上書き、PIE、Local 空間は未対応で、GPU World の float 精度と実描画は未検証です。

新しく ID を持つ CPU トポロジーと GPU 共有トポロジーには、プロジェクト形式 26 またはグループアセット形式 17 が必要です。以前のトポロジーデータは読み込めますが、旧エディターでは新形式を開けません。

CPU Flow では **トポロジー名** と保存されたトポロジー UUID を表示します。名前は表示専用です。`libera_graph_set_cpu_ribbon_topology_name` で名前を編集でき、`libera_graph_inspect_cpu_ribbon_effect` で作者が設定したスコープ・システム・トポロジー・Renderer の ID を確認できます。`libera_graph_export_cpu_ribbon_effect` は実行中のインスタンスではなくドキュメント全体を対象とします。実験的な Unreal 実装はソース上で接続済みですが、ビルドと再生は未検証です。CPU の Sprite 単独システムとその他の CPU 描画種類は拒否します。

検査結果の `mixedExportAvailable` は混在出力の可否を示します。CPU／GPU Ribbon 混在出力には双方の Ribbon が1つ以上必要で、完全なパッケージと GPU プロトタイプ一覧に結び付いたバージョン3の CPU 付属ファイルと GPU プロトタイプのペアを保存します。異なる CPU Ribbon 素材リソースごとに authority を用意し全 CPU エントリーを明示的に承認し、各 GPU プロトタイプも別途承認して割り当てます。対象は cooked Unreal 5.8 DX12 のみです。子の Force は複数システムエフェクトと単一 Spawnable CPU Ribbon でソース接続済みで、GPU 実素材の PIE と Local、Fluid、空でない procedural リソースは未対応です。出力は承認ではなく、ビルド・再生・画素は未検証で、GPU の大規模ワールド座標の精度は保証されません。

混在ドキュメントには CPU Ribbon エフェクト出力を使います。GPU 専用の出力は CPU システムを黙って省略せず、拒否します。

**実験的 Unreal GPU リボンエフェクトを出力…** は、ルートまたは Spawnable の GPU リボンから使用できます。エフェクト全体と各リボンのプロトタイプ・付属ファイルを出力し、各スコープの GPU プログラムは合計16個までです。出力にはルートと Spawnable のリボン、通常の GPU／Fluid を含められます。複数システムのネイティブソースは接続済みですが、ビルド・実行・画素は未検証です。作者が設定したシステムとトポロジーの UUID は実行時インスタンス ID とは異なり、インスタンスを選ぶ必要はありません。この GPU 専用の出力は CPU リボントポロジーを拒否します。混在時は CPU リボンエフェクト出力を使います。

## 安全に接続する

既定の Streamable HTTP エンドポイントは次のとおりです。

```text
http://127.0.0.1:8765/mcp
```

サーバーは loopback のみで待ち受けます。LIBERA FX と同じコンピューター上で MCP クライアントを実行してください。別のコンピューターやリモート／クラウドのクライアントから、エディターのリスナーへ接続することはできません。すべてのリクエストに `X-LiberaFx-Token` ヘッダーが必要です。ブラウザー由来の Origin リクエストは拒否されます。

1. LIBERA FX で **表示 → MCP 接続...** を選びます。**MCP 接続**パネルに、現在の **Streamable HTTP エンドポイント**と `X-LiberaFx-Token` が表示されます。
2. **トークンを表示**を選び、隣の **コピー**ボタンでコピーします。トークンはパスワードと同様に扱い、チャット、ソースファイル、共有設定、ログへ貼り付けないでください。エディターを再起動すると新しいトークンになります。
3. ポートを変更する場合は、**編集 → 設定... → サーバー**を開き、**MCP ポート**を変更して**サーバー設定を保存**を選びます。変更は LIBERA FX の再起動後に適用されます。再起動後に **表示 → MCP 接続...** を開き、表示されたエンドポイントを使ってください。
4. 同じパネルに **AI 操作用スキル**の欄があります。**同梱 SKILL.md**にスキルの保存場所が表示されます。対応するエージェントに導入する場合は、ローカルの保存先を指定し、**導入 / 更新**を選びます。スキルは任意の操作ガイドであり、MCP 認証の代わりにはなりません。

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

Trail・Chain（リボン）は `libera_graph_particle_capabilities` で CPU・GPU 共通の対応状況を確認できます。`gpu_describe` も同じ `trailChain` 状態を返します。接続中のエンジンの機能一覧ではありません。旧バージョン1の下書きは MCP からのみ作成・変更できます。UE の CPU / GPU 専用 Trail とは別です。

別途用意した未検証の UE PIE 頂点色診断は一般の Trail / Chain 出力ではありません。`libera_graph_set_cpu_ribbon_diagnostic` は固定されたルート CPU 診断の有効化・削除、`gpu_enable_ribbon_diagnostic` は対応するルート GPU Particle の変換を1回の操作として行います。`libera_graph_export_cpu_ribbon_diagnostic` と `libera_graph_export_gpu_ribbon_diagnostic` は明示した新規ローカルパスに診断専用 `.lfxp` と付属ファイルを出力し、上書きしません。いずれもリソース識別対応の Unreal 接続を1つ必要とし、CPU は実際のマテリアル対応付けも必要です。素材やテクスチャーは表示せず、通常出力の有効化やエンジン再生の証明にはなりません。これらのファイル出力ツールはグラフ限定チャットでは使用できません。条件は [CPU](cpu-particles.md) と [GPU](gpu-particles.md) を参照してください。

`libera_graph_inspect_unreal_color_test` はファイルを書かずに現在の CPU または GPU ルートグラフの構造を確認します。`graphStructureReady` と `issues` は接続先・素材対応付け・実行や描画を確認しません。出力ツールは必要な接続先と対応付けを別途確認します。`.lfxp` と同名の `.lfxribbon.json` を一緒に置き、Unreal の各診断インポートでは `.lfxp` のみを選びます。保存失敗時は新しい名前で再試行し、同名の本体・付属ファイルや `.ribbon-*.partial` を確認してください。他者のファイルは削除しないでください。

非公開の **CPU 限定**オフスクリーン調査では、`libera_graph_export_cpu_ribbon_diagnostic` の `engine` に `Unity` または `Godot` を明示できます（既定は従来どおり `Unreal`）。対応するエンジンのリソース識別接続を1つだけ接続し、Engine Material のプロジェクト別 binding を登録してください。これは来歴として記録されるだけで、素材の描画や承認ではありません。Chain／Trail、Single／Cross、設定した幅カーブと波を保持し、未対応入力は代替せず拒否します。出力は未検証であり、通常出力・実素材の描画・GPU 再生・Scene 描画ではありません。Unity は実験用 native・managed オプションを有効にした standalone player、信頼した分離プロジェクトと同梱診断 shader が必要で、既存 Component から手動で時刻を進めてピクセルをコピーします。Godot は test hooks、`LIBERAFX_CPU_RIBBON_ISOLATED=1`、正確に 4.7.0 stable が必要で、手動で時刻を進めてピクセルをコピーし、次の各フレーム前に readback を待ちます。生成される付属ファイルは両入口で読まれず、承認の証拠でもありません。いずれもビルド・実行しておらず、API 互換性・描画・退役・コストは未検証です。インスペクターのボタンは Unreal 専用のままです。

Unity の通常 `.lfxp` インポーターはこの非公開パッケージを拒否します。分離した診断ハーネスでは、バイト列を変えずに `.bytes` に複製して `TextAsset` として渡し、一時的な `LiberaFxSpawnableAsset` に `SetPackageBytes` で設定し、`ConfigureForSession` の後に D 形式のプロジェクト ID とカメラで `PlayCpuRibbonColorDiagnostic` を呼びます。Godot のテスト入口にはパッケージのバイト列と正規順の16バイト project ID を直接渡します。コピーしたピクセルはどちらも自動表示されません。

`libera_graph_set_cpu_ribbon_mode` と `gpu_set_ribbon_mode` は、有効なソースの `Single`／`Cross` を1回の操作として変更します。通常出力は有効にならず、選択済み Chain / Trail は保持されます。CPU・GPU Cross は UE 限定で未検証です。`libera_graph_set_cpu_ribbon_width_profile` は CPU 限定の幅倍率と正規化距離キーを1回で編集します。`keys: null` は明示的な恒等カーブ、それ以外は `distance`、`value`、`inSlope`、`outSlope`、`inWeight`、`outWeight`、`interpolation`（`Constant`・`Linear`・`Cubic`）を持つ距離順の1～32キーです。距離0～1、値0～1,000,000、傾き±1,000,000、重み0.01～0.99、倍率0～10,000の有限値のみです。空カーブと GPU ノードは拒否します。パスごとに正規化し、固定解像度では急な変化を見落とす場合があります。[CPU パーティクル](cpu-particles.md)を参照してください。

`libera_graph_set_cpu_ribbon_width_wave` は null で無効化、または `{amplitude,distanceCycles,cyclesPerSecond,phaseCycles}` でルート CPU の波を有効化します。幅プロファイルがない場合は明示的な恒等カーブを作成します。`libera_graph_reset_cpu_ribbon_width_profile` は幅プロファイルと波を削除します。波のシークは未対応で、UE 動作は未検証です。

`libera_graph_export_cpu_ribbon_material_experiment` は、opt-in の PIE プレビューまたは独立承認を要する cooked 再生用の、別の未検証 Unreal CPU 素材実験を出力します。明示的な CPU ソースで Single、Cross、Trail、幅プロファイルを使用でき、下書きのない従来 Single も受け付けます。いずれも実際の Unreal 素材対応付けとリソース識別対応 Unreal 接続1つを必要とし、relation は1に固定します。PIE でもインポート済み素材 mapping とプロジェクト素材権限が必要で、cooked 再生にはさらにアーティファクトとホストの承認が必要です。付属ファイルは承認ではありません。既存ファイルを上書きせず、グラフ限定チャットでは使用できません。手順と制限は [CPU パーティクル](cpu-particles.md)を参照してください。

`gpu_set_ribbon_width_profile` はルート GPU の幅プロファイルと任意の波を1回で編集します。`profile` は null または `{widthScale,keys:[{distance,value,inSlope,outSlope,inWeight,outWeight,interpolation}]}`、補間は整数0（一定）・1（線形）・2（三次）です。`wave` は null または `{amplitude,distanceCycles,cyclesPerSecond,phaseCycles}` です。プロファイルなしの波は明示的な恒等プロファイルを作り、両方 null は両方削除します。キーの範囲は CPU と同じですが、非ゼロ値の float アンダーフローや非正規数への変換と float 化後に重複する距離は拒否します。波の範囲・サンプリング・スコープ・制限と未検証状態は [GPU パーティクル](gpu-particles.md)を参照してください。

`libera_graph_set_cpu_ribbon_trail` は有効なルート CPU ソースの出生順 Chain と粒子ごとの Trail を切り替え、`maxParticles`（1～64）、`maxPoints`（2～8）、`minDistance`（0.0001～10000）を1回で編集します。UE private 経路は未検証で、固定容量を超える設定は拒否されます。通常出力・逆方向シークは未対応で、GPU Trail は別の private 設定です。[CPU パーティクル](cpu-particles.md)を参照してください。

`gpu_set_ribbon_trail` は GPU Trail と出生順 Chain の切り替え、および `maxParticles`・`maxPoints`・`minDistance` の設定を1回で行います。GPU の `maxParticles` は現在の容量と同じ1～64、点数は2～8、距離は0.0001～10000です。CPU と異なり Trail 有効中は容量を変更できません。未検証の UE 5.8 DX12 PIE 色診断と cooked 素材経路はいずれも Actor の恒等変換が必要で、位置は厳密に0です。原点以外は精度を保つ対応まで拒否します。原点限定でも作者が作る大座標や ULP 未満の移動・幅の精度は保証されません。制限と未検証の性能は [GPU パーティクル](gpu-particles.md)を参照してください。

`libera_graph_export_gpu_ribbon_material_experiment` は別形式の未検証 GPU cooked 限定 `.lfxp` と付属ファイルを作成します（従来 Single v9、Cross v11、幅プロファイル v13）。既存の `gpu_enable_ribbon_diagnostic` は共通の実験的ソースを有効にする操作で、素材の承認ではありません。素材出力では Engine Material を GPU Particle に接続し、実際の Unreal 素材を登録してください。PIE 診断（Single v8、Cross v10、幅プロファイル v12）ではルートに GPU Particle だけが必要です。どちらの出力も Unreal 接続を必要とし、上書きせず、通常出力とは別です。cooked 素材には Unreal 側で独立して信頼したアーティファクト・プロジェクト・素材・限定ホストの承認が必要で、ハッシュはコンパイラー由来や承認の証明ではありません。cooked のソース経路は精度を保つ対応まで原点以外の Actor 配置・回転・スケール変更を拒否します。PIE の実素材再生は未対応です。再生と画素は未検証です。この出力ツールはグラフ限定チャットでは使用できません。

現在、リボンのエンジン別出力先はありません。Unreal・Unity・Godot のいずれでも下書きのコンパイルは拒否されます。エンジン別の実装作業だけでは機能は有効になりません。

現在のグラフの CPU または GPU Particle コンテナーに対し、`libera_graph_set_particle_topology` で実験的な下書きを編集できます。`draft` に `{"version":1,"topology":"Trail","ribbon":"Cross","width":1.0}` を渡し、削除には `null` を渡します。Topology は `Trail`／`Chain`、Ribbon は `Single`／`Cross`、幅は `[0, 10000]` の有限な粒子サイズ倍率です。`libera_graph_read_particle_topology` で読み取れ、編集は元に戻せてプロジェクトに保存されます。これは下書きのみで、順序・形状・幅のアニメーション・シェーダー・エンジン動作はまだ保証されません。いずれのパーティクルの下書きもエフェクト全体のコンパイルとパッケージ出力を妨げ、GPU パーティクルの下書きはそのパーティクルの GPU ソース出力も妨げます。グラフまたは履歴に下書きがあるプロジェクトは形式 15、下書きを含むグループアセットは形式 6 となり、旧版では黙って無視せず読み込みを拒否します。

`libera_graph_inspect_particle_topology` は現在のグラフとその子グラフにある下書きを、粒子ノード ID、相対コンテナーパス、CPU/GPU の種類、バージョン付き設定とともに一覧表示します。これは診断のみで、実行用データは生成しません。コンパイル前に対象のグラフへ移動し、`libera_graph_set_particle_topology` に `null` を渡すと下書きを削除できます。パーティクルを選択し、インスペクターまたは GPU Flow の **Trail / Chain の下書きを削除** から削除することもできます。削除は元に戻せ、ワークスペース・ノード・パラメーターのロック解除が必要です。

バージョン 1 の下書きでは、診断結果も含め、上記の大文字・小文字を区別する文字列値を保持します。数値の列挙値や未知の項目は拒否されます。エディターの型付き検証は実行可能なパッケージ契約を意味しません。

### 配線に reroute を追加する

> **依頼：** 指定した2つのノード間にある配線へ reroute を追加してください。他の接続は変更しないでください。
>
> **クライアント：** `libera_graph_read` で正確な送信元・接続先 GUID とポート ID を確認し、`libera_graph_insert_reroute` を呼び出してからグラフを再確認します。この編集はドキュメントの Undo 履歴に入り、1回分は `libera_graph_undo` で戻せます。

### ライブプレビュー中に値を調整する

> **依頼：** ライブプレビューが接続されています。`Pulse` ノードを探し、既存の intensity パラメーターを `0.75` にしてください。変更前に対象ノードとパラメーターを確認し、変更後はプレビューピアが値を更新したか調べてください。
>
> **クライアント：** `libera_preview_clients` でピアを確認し、`libera_graph_read` でノード ID とパラメーターを読みます。`libera_graph_set_parameter` で値を変更し、必要なら `libera_preview_telemetry` で利用可能な実行時サンプルを確認します。

グラフ編集はアクティブな制作ドキュメントを変更します。接続中で対応するエンジンプレビューには変更が届く場合がありますが、MCP サーバー自体がエフェクトを描画するわけではありません。エンジンのプレビューと診断表示で結果を確認してください。エンジン接続は[接続からゲームでの再生まで](production-workflow.md)、画面内の場所は[ウィンドウ・パネル一覧](editor-reference.md)を参照してください。
