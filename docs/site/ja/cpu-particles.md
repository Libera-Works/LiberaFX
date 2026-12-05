---
layout: bilingual
title: CPU パーティクルとエミッター
lang: ja
translation_url: /cpu-particles/
---

# CPU パーティクルとエミッター

**CPU Particle** では、通常のグラフノードを使って粒子の初期位置・動き・寿命・Sprite の見た目を作れます。編集は **Emission（生成制御）→ Spawn（生成）→ Update（更新）→ Topology → Draw（描画）** の順に進めます。

<a id="emission-host-graph"></a>

## Emission ホストグラフ（CPU／GPU 共通）

フロー先頭の **Emission** カードからは、**CPU Particle** と **GPU Particle** で共通のホスト側グラフを開き、連続レートとイベント駆動のバーストを組み合わせて `Spawn requests` へ出力できます（開発中のカードを含みます）：

- **Emission Start**: Emitter のスコープ開始時に `Then` を 1 度送信します（生成数が 0 の場合も発火します）。
- **Burst**: `Emit` を受け取るたびに `Count` をサンプルして `Requested total` に加算し、`Then` を送ります。
- **Emitter Context**: パーティクルバックエンドへ渡す現在の変換行列スナップショット（`Matrix`）と、直前に完了した更新の `Previous matrix` / `Previous time` / 時間差を取得します（`Reset` で履歴初期化）。
- **Previous Value**: ホスト側グラフでシミュレーション時刻ごとに値（`Float` / `Vector2`〜`Vector4` / `Matrix`）をスナップショットし、前回値 `Previous`・現在のスナップショット `Current snapshot`・`Has previous` を返します。`Reset` で現在の入力値を記録し直します（GPU の粒子単位バッファではなくホスト側専用です）。
- **Group Input**: Emission 内に置いた Group Input ノードは、外側の **CPU Particle** / **GPU Particle** ノードの入力ピンとして公開されます。

一般の Trail・Chain 出力は未対応です。下記の UE CPU 専用 private 構成は実験的で、描画未検証です。
開発用の非公開 CPU・GPU 実験は実行方式が異なり、互換ではありません。エディターや MCP から通常のリボン制作・エフェクトのパッケージ出力・再生を行うことはできません。

## 実験的な CPU Ribbon と Sprite の共有（Unreal）

これは別の **Unreal 専用の実験機能で、未検証**です。出力・インポート・PIE・cooked 再生・実際の画素はいずれも未テストです。ルート CPU Particle 1つの同じ粒子を、Ribbon（Chain または Trail、Single または Cross、任意の幅カーブと波）と Sprite で描画します。通常出力と Unity・Godot 再生は未対応です。

1. ルートの **CPU Particle** を選び、インスペクターで **実験的 CPU 連続リボンを有効化** します。リボン単独と同様に Chain／Trail、Single／Cross、任意の幅プロファイルと波を選び、容量を1～256に設定します。外部エミッター入力・子システムは使えません。
2. CPU Particle の Flow を開き、**+ 描画 (Renderer) を追加** から **CPU Sprite Renderer** を選び、Sprite Renderer をちょうど2つにします。インスペクターの **名前** で区別できます。同名や後の改名で接続先は変わりません。
3. ルートグラフへ戻り **実験的 CPU Ribbon と Sprite** を追加します。CPU Particle の **詳細** を開き、異なる2つの描画出力をそれぞれ **Ribbon 描画** と **Sprite 描画** に接続します。役割は名前や素材の接続有無ではなく、この明示接続で決まります。プロジェクトを保存してください。
4. ルート CPU Particle で、Ribbon 描画名の付いた素材入力に **Engine Material** を接続します。Sprite 描画名の素材入力は未接続にして組み込み CPU Sprite の alpha/additive binding を使うか、専用の別の **Engine Material** を接続できます。どちらも Sprite テクスチャは `builtin:white` です。独立したテクスチャ入力とアニメーションは未対応です。使用する各 Engine Material の `material:0` を **View → Content → 資源ID** で実際の Unreal プロジェクトに対応付け、リソース識別対応の Unreal エディターを1つ接続します。
5. ルート CPU Particle を選択し、**ファイル → 実験的 CPU Ribbon と Sprite を出力…** で新しいローカル `.lfxp` を指定します。同名の `.lfxribbon.json` を一緒に置いてください。役割の未選択・曖昧さ、未対応設定、binding 不足は役割推測や代替表示をせず失敗します。出力は成果物の承認ではなく、既存ファイルを上書きしません。

限定的な PIE 実素材プレビューでは、既存 MaterialAuthority と project material mapping を用いて付属ファイルとともにインポートし、Libra Effect Component に Package と ProjectAuthority を設定して **Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）** を有効にします。組み込み Sprite 素材には対応する `builtin:cpu-particle-alpha` または `builtin:cpu-particle-additive` の asset binding が必要です。作者の Sprite 素材には専用 Unreal binding、Surface domain、**Used with Instanced Static Meshes** と準備済み shader が必要です。Ribbon には既存 direct material contract が適用され、PIE は cooked 承認にはなりません。

cooked Game 再生には従来のプロジェクト・素材・成果物・immutable host の独立承認も必要です。停止や検出された無効化時は両描画を撤去しますが、同一エポックのステージングは **GPU 描画の原子性を保証しません**。Sprite 素材が alpha を不透明度に使う保証はなく、PIE の挙動と画素も未検証です。接続を履歴に含むプロジェクトには形式25、グループには形式16が必要です。

### トポロジーから始める（Topology カード）

描画の役割を自分で接続する代わりに、CPU または GPU Particle の Flow にある **Topology** カードから始めることもできます。いずれも1つのパーティクルシステム内で完結し、システム間でのトポロジー共有は未対応です。

1. 既存トポロジーのない、ロック解除済みのパーティクルシステムを選び、Topology カードで **トポロジーを作成** を選びます。名前（1～128文字）を入力すると、独自のトポロジー ID を持つトポロジーの*下書き*ができます。
2. すでに Sprite がある場合は **Sprite と粒子を共有するリボンを追加（実験中）**、すでにリボンがある場合は **リボンと粒子を共有する Sprite を追加（実験中）** を選びます。下書きのトポロジー ID と名前は、元に戻せる1回の操作で新しい共有トポロジーへ引き継がれ、既存の描画はそのまま残ります。追加には Sprite Draw が1つだけある編集可能なシステムが必要です。新しい CPU 下書きは既定の Chain から始まり、リボン削除後の下書きは保持した設定を復元します。
3. 下書きは出力・再生できません（出力時はその下書きを示して失敗します）。元の描画に戻すには **トポロジー下書きを削除** を選びます。

描画を削除すると、そのトポロジーは同じ ID の下書きに戻ります。CPU の **リボンを削除（トポロジー下書きは保持）** は Chain／Trail、Single／Cross、幅プロファイルと波を保持し、リボンの再追加時に復元します。新しいリボンの素材入力は再接続してください。GPU でも共有 Sprite の削除時にトポロジーが下書きに戻ります。下書きは出力できません。保持した CPU のプロファイル・波・Trail には、プロジェクト履歴中の場合も含めてプロジェクト形式27、グループアセット形式18が必要です。これらの操作はすべて元に戻せます。再生は未検証です。

## 実験的な Spawnable 内の CPU Ribbon（Unreal）

この **Unreal 専用の実験機能は未ビルド・未検証** です。出力、インポート、PIE、cooked 再生、描画結果は確認していません。1つの Spawnable の生存中の各インスタンスが、それぞれ自分の粒子から Chain Ribbon を描きます。異なるインスタンスの粒子同士がつながることはありません。

1. リボン用の **Spawnable** を置き、通常どおり生成します（例：ルートの **On Start**、別の Spawnable、破棄・シグナルのルート）。リボンの Spawnable は他の Spawnable の中に入れ子にできます。入れ子の Spawnable、Delay、ルートの **On Destroy**、破棄・シグナルのルートなど通常の Spawnable の動作はそのまま使えます。パーティクルやレンダラーを持てるのはリボンの Spawnable だけで、通常の Graph Group、グループアセット、他のパーティクルシステム、ゲームI/O はエフェクト内のどこにあっても拒否されます。
2. Spawnable の中に **CPU Particle** を1つ置き（Sprite Draw・Input Material・Spawn・Update 各1つ）、インスペクターで CPU リボンを有効にします。Chain または粒子ごとの Trail、Single／Cross、幅カーブ、幅の波に対応します。インスタンスごとにリボンの所有者と Trail 履歴が独立し、波は各インスタンスの経過時間を使うため、それぞれの生成時の位相から始まります。Sprite 共有は編集できますが、出力できません。
3. 同じ Spawnable の中で **Engine Material** を CPU Particle の素材入力へ接続し、**View → Content → 資源ID** でこの Spawnable 用に対応付けます。
4. CPU Particle を選択し、インスペクターの **実験的 Spawnable CPU リボンを出力…** を選びます。`.lfxp` と同じ名前の `.lfxribbon.json` を並べて保管してください。未対応の構成はメッセージを出して失敗し、Sprite への代替は行いません。
5. Unreal では既存の CPU Ribbon 素材権限・承認でインポートし、**Max Active Per Template** を 1〜32 にします。入れ子の場合、付属ファイルの素材スコープにはルートからリボンの Spawnable までの Spawnable の連なりが記録され、インポート時にパッケージと照合されます。1フレームで多数のインスタンスが開始・終了する場合は **Event Capacity** を増やしてください。イベントキューがあふれると再生はエラーで停止します。

開始位置などインスタンスごとの値を使うには、**Spawnable の入力**（Capture または Live）を追加し、Spawnable 内で直接または組み込みの計算ノードを介して、Spawn または Update ステージに置いた **Particle Input Float**・**Bool**・**Vector3**・**Vector4** へ接続します。各インスタンスは粒子の各ステップ開始時に自分の Capture 値または Live 値を読みます。位置はエフェクト空間です。Particle Input Signal／Mesh、粒子の出力、ゲームI/O、システムの放出・レート入力への接続は出力時に拒否されます。

インスタンスの Ribbon はそのインスタンスの終了とともに消え、削除前の最後のフレームまで描画されます。破棄・シグナルのルートで生成されたインスタンスや同じフレームで終了するインスタンスも、他の Spawnable と同じインスタンス単位の後始末を通るため、破棄ルートや出力もそのまま実行されます。**Request Natural End** はルートを穏やかに終了させ、ルートの On Destroy とそこからの破棄ルートを実行し、残りのインスタンスは終わるまで描画を続けます。**Stop** は即時停止で、On Destroy は実行されません。Unity と Godot での再生にはまだ対応していません。

**Spawnable 内の Ribbon + Sprite（未ビルド・未検証）。** ルートと同様に、同じ CPU Particle の2つ目の Sprite Draw でリボン自身の粒子を描けます。リボンは Chain・Trail、Single・Cross、幅カーブ・波のいずれの形状も維持でき、CPU システムの容量は1〜256粒子です。Sprite は組み込みの白い Sprite、または同じ Spawnable 内の専用 Engine Material を使い、同じ Spawnable パスで対応付けます。各インスタンスの Sprite 粒子はリボンと同じフレームから取得するため、死亡・**Stop**・On Destroy で両方が同時に消えます。生存中の全インスタンスで1つの Sprite バッチを共有します。その大きさは再生開始時に、1インスタンスあたり256粒子 × **Max Active Per Template** × 2（同じフレームで終了するインスタンスを含む）として確保されます（32 なら16,384粒子）。**Max Active Per Template** を大きくするとメモリが増え、固定のメモリ上限を超える場合はメッセージを出して再生を開始しません。万一これを超えるフレームでは、粒子を捨てずにメッセージを出して両方の描画を停止します。

<a id="実験的な複数システムの-cpu-ribbon-エフェクトunreal未提供"></a>

## 実験的な複数システムの CPU Ribbon エフェクト（Unreal）

**ソース上で接続済み、未ビルド・未検証です。** 1つのエフェクトに 1〜8 個の CPU Ribbon システム（ルートと任意の深さの Spawnable 内）を含め、それぞれに固有の Topology UUID、Ribbon（全形状）、任意の共有 Sprite を持たせられます。CPU Ribbon を選択し、インスペクターで **実験的リボンエフェクトを出力…** を選びます。実行時インスタンスを選ばずドキュメント全体を収集します。接続中の Unreal resource-identity ピア1つとスコープ付きの素材対応付けが必要です。ソース実装では全システムを1つのエフェクト時計で進め、1つでも失敗すると Ribbon と Sprite をすべて撤去します。CPU システムはすべて列挙が必要です。CPU のみのエフェクトはパッケージ schema 18 で出力し、GPU Ribbon システムを含む場合は下記の混在エフェクトになります。Game I/O、Graph Group、グループアセット、流体（GPU Fluid2D を含む）は無視せず拒否します。

インポート前に Ribbon の異なる素材リソース ID ごとに空の `LibraRibbonMaterialAuthority` を作ります。Unreal で **Prepare unapproved mapping from CPU Ribbon effect...** を選び、`.lfxp` と一覧から該当する Topology・システム・Renderer を選択します。素材と依存関係を確認して CPU direct contract を明示的に選び、authority を保存してください。アシスタントは承認しません。同じ名前の `.lfxribbon.json`（バージョン2）とともに `.lfxp` をインポートすると、各エントリーと素材 authority が検証されます。プロジェクト所有者は別途、独立して検証した同一の成果物ダイジェストで各エントリーを承認し、immutable cooked host を承認します。インポートしたアセットの詳細でプロジェクト authority と別途信頼した `.lfxp` を選び、**Register owner-trusted CPU Ribbon artifact...** を選ぶと、エフェクトでは全 CPU エントリーをまとめて登録し、そのアセットの以前の承認を置き換えます。Libra Effect Component の **承認済みプロジェクトを設定** は全エントリーを承認したプロジェクトだけを受け付けます。再生は cooked Game に加えて明示的な **PIE実素材リボン（実験）** プレビュー（cooked 成果物の承認なしでインポート済み素材 authority を使用）に対応し、Unity と Godot の再生は未対応です。

### CPU／GPU Ribbon 混在エフェクト（実験的）

**ソース上で接続済み、未ビルド・未検証です。** エフェクトに GPU Ribbon システムも含む場合、同じ **実験的リボンエフェクトを出力…** がパッケージ schema 19、バージョン3の CPU 付属ファイル、GPU プロトタイプの一覧と全 GPU プロトタイプを出力します。Unreal の読込・インポート・Component 再生はソース上で接続済みです。1つのエフェクト時計と Stop で両方を動かし、Host のライフサイクルイベントはコールバック前に GPU システムへ適用し、CPU スコープが消えた GPU スコープは各境界で退役させ、CPU・GPU どちらかが失敗すると両方を撤去します。上記と同じ CPU エントリー・素材の設定に加え、各 GPU Ribbon の個別承認された carrier と付属ファイルを使用します。CPU 付属ファイルは完全なパッケージと一覧の両方をダイジェストで結び付けます。出力だけでは承認されません。対象は実験的な Unreal 5.8 DX12 cooked Game のルートと Spawnable です。Spawnable の CPU Ribbon、CPU のみの複数システムエフェクト、混在エフェクトで子インスタンス1つを Force（Force Terminate Scope）する処理は、時間を進めない境界フレームとしてソース上で接続済みで、一時停止中も動作します。そのインスタンスと子孫は CPU・GPU 両方から同時に消え、ルートと兄弟は再生を続け、そのフレームで GPU システムはシミュレーションも Burst 回数の消費も行わず、その後 ForceTerminated コールバックが届きます。**On Host Event** 内からの Force は Busy、すでに退役した対象は Invalid Handle を返し再生は続きます。1フレームに描画する Ribbon ストリームは最大128本で、ルートのエントリー数 + Spawnable のエントリー数 × 2 × **Max Active Per Template** で数え、これを超える設定は Play 時に拒否します。GPU 実素材の PIE、Local 空間、流体、空でない procedural リソースは未対応で、GPU システムの Large World Coordinates 精度は保証しません。ビルド・再生・画素は未検証です。

## 実験的 CPU Sprite アルファのトポロジー（Unreal）

これは別の非公開パッケージで、ソース上の接続のみ、**ビルド・エンジン動作は未検証**です。ルート CPU Particle 1つに Sprite Draw、Input Material、Spawn、Update を各1つ用意します。容量は1～256、暖機は0、素材は `builtin:white`。各ステージには子グラフが必要で、境界 I/O、Game I/O、入れ子、プロジェクトノードは不可です。GPU・Mesh・複数システム／描画などは拒否されます。Sprite はビルボード、Alpha または Additive、アニメーションと行列なしで、描画倍率は float で表現できる正の値が必要です。

インスペクターの **実験的 CPU Sprite アルファのトポロジー** で **Chain の方向**、**集約方法**、**隣接粒子がない場合**、**自分の粒子を含める**、**処理予算（1～65792）** をすべて選び、**適用してアルファ置換を有効化** を押します。明示的な opt-in により、非公開パッケージでは relation 1 の粒子アルファ集約値が Sprite インスタンスのアルファを置換します。元の粒子状態は変更しません。削除、Undo、Redo に対応し、有効中の通常出力は拒否します。設定を履歴に含むプロジェクトは形式24、グループは形式15が必要です。システムを選択し **非公開 Unreal Sprite パッケージを出力** で新しいローカル `.lfxp` を指定します。出力時にも構成を検証し、既存ファイルは上書きしません。書き込み失敗時は不完全な新規ファイルが残ることがあります。

Unreal の通常 `.lfxp` インポーターで `LibraSpawnableAsset` を作り、コンポーネントの Package に設定して Play します。`builtin:cpu-particle-alpha` または `builtin:cpu-particle-additive` を、両面・InstancedStaticMeshes 使用・Texture パラメーターを持ち blend が一致する素材に明示的に対応付けます。インスタンスカスタムデータ index 3 がアルファですが、素材の不透明度に使われる保証はなく、このプリミティブでのピクセルステージ直接参照も未確立です。経路の調査には vertex interpolator と実 RHI 検証が必要ですが、これも表示を保証しません。Additive の発光がアルファを無視する可能性もあります。実際の画素と不透明度は未検証です。

従来イベント配信は同一フレームの複数件を拒否します。非公開の単一 consumer PullBatch は AutoPlay を無効にして Play 前に登録する opt-in で、未取得中は進行・停止・再開始が Busy です。take は順序付き全バッチの受理で、外部副作用は保証しません。通知はポーリングのヒントです。明示破棄や teardown はイベント損失を伴い、操作失敗時の損失範囲は不明です。損失状態は取得まで残り、破棄後の永続性は保証されません。CPU イベントと描画スレッド／GPU の公開は原子的ではありません。

未検証の UE PIE 頂点色診断には、ルート CPU Particle を選び、インスペクターの **実験的 CPU 連続リボンを有効化** を押します。Chain（生存粒子を出生順に接続）か Trail（粒子ごとの採取位置）、Single か Cross、必要に応じて幅カーブと波を選びます。変更は元に戻せます。CPU 入力に Engine Material を1つ接続し、実際のプロジェクトの素材を対応付け、リソース識別対応 Unreal エディターを1つだけ接続してください。プロジェクトを保存し、粒子を選択したままインスペクターの **Unreal の色テストを作成…**（File からも選択可能）で新しいローカル名を指定します。上方向Y・Stretch UV・エフェクトローカル空間で、RGBA は [0,1] が必要です。素材やテクスチャーは表示されず、通常出力もできません。

作成した `.lfxp` と同名の `.lfxribbon.json` を一緒に置き、Unreal の **Window → Import experimental CPU Ribbon PIE color-only diagnostic...** で `.lfxp`（プロジェクトや付属ファイルではない）を選んでから新しい Unreal アセットの保存先を選択します。付属ファイルは自動で読み込まれます。保存失敗時は別の新しい名前を選び、同名の本体・付属ファイルや `.ribbon-*.partial` が残っていないか確認してください。他者のファイルは削除しないでください。未対応構成や容量超過では代替せず失敗します。インポートと描画は未検証です。

Unreal ではインポートした診断アセットを Libra Effect Component に設定し、実験的 PIE プレビューを明示的に有効にします。PIE 開始後に Eject し、実際の PIE Actor と Component を選択して、Details の **Use registered project identity for this PIE instance**、続いて **Play / restart PIE vertex-color diagnostic** を押します。停止と再インポートは別操作です。再インポート時は再生が止まり、失敗しても元のバイト列とパスは保持されますが、自動再生されません。成功後はアセットを明示的に保存し、再度 Play してください。状態とバナーは実素材の再生ではなく診断であることを示します。

別の File 操作 **実験的 CPU / GPU リボン素材出力（未検証）…** は実験的 CPU `.lfxp` と付属ファイルを作成し、PIE 頂点色診断や通常出力とは別です。描画1つと Engine Material 1つを持つルート CPU Particle を選び、実際の素材を対応付けた Unreal エディターを1つ接続してください。Single、Cross、Trail、幅プロファイルは明示した CPU ソースをそのまま使えます。下書きのない従来 Single も受け付けます。他のトポロジー下書きは削除してください。relation は1に固定し、未対応構成は拒否し、既存ファイルは上書きしません。CPU の PIE 実素材プレビューは別途有効化が必要です。cooked 再生にはアーティファクト・プロジェクト・素材・ホストの独立承認が必要で、GPU の素材再生は引き続き cooked 限定です。出力や付属ファイルは承認ではなく、再生はすべて未検証です。

この CPU Ribbon では外部 Emitter Rate は未対応です。CPU Particle の既定放出率を使ってください。PIE 実素材プレビューでは、Libra Effect Component を Deactivate すると一時停止中でも再生が停止し、メッシュが取り除かれます。再開には Activate と Play が必要です。実装はソース上のみで未検証です。

CPU ソースのインスペクター **各パスに沿う幅** で粒子の幅倍率と距離キーを編集します。距離0～1は分断後のパス・枝ごとに正規化されます。幅＝粒子サイズX×倍率×max(0, カーブ)で、0も指定できます。距離順のキーを1～32個、値0～1,000,000で指定し、キーごとに一定・線形・三次を選びます。傾きと重みは MCP から編集でき、最初・最後のキーの外側は端の値を使います。倍率は0～10,000です。サンプリングは各エッジ最低1分割・正規化距離1/16以下の固定解像度で、急な変化やキー位置を必ず拾う保証はありません。容量超過時は古い形を表示せず停止します。UE 上限は元の点256、準備後512点、頂点10,240、インデックス30,720で、他のスコープ上限もあります。一般の Trail/Chain 出力は未対応です。別の GPU 構成も実験的で未検証です。PIE の色診断は頂点色のみで、実素材の PIE プレビューには別途 opt-in が必要です。履歴を含む設定のあるプロジェクトは形式19以降、グループは形式10以降を使用します。エンジン動作は未検証です。

**幅の波を有効化** は幅に max(0, 1 + 振幅 × sin(2π × (パスあたりの周期数 × 正規化距離 − 毎秒の周期数 × ルートのエフェクト時間 + 位相))) を明示的に乗算します。振幅0～1、パスあたり周期数0～2、速度−10～10、初期位相0～1周期で、正の速度は始点から終点方向です。幅0も指定でき、中心・色・UVは変化しません。取得したルートのエフェクト時間を使い、Spawnable 内では各インスタンスの経過時間（生成からの時間）を使います。一時停止・再開始は未検証、シークは未対応です。固定距離サンプリングは波の再現を保証しません。プロファイルと波を削除すると従来の幅1に戻ります。PIE 頂点色診断は private schema 9、実素材プレビューと独立承認を要する cooked 素材は schema 8 です。履歴を含むプロジェクトは形式21、グループは形式12が必要です。

幅プロファイルのない UE CPU Cross の上限は256点、1,024頂点、3,072インデックスです。他のパス・生成履歴容量も適用され、超過は失敗します。Unity・Godot との等価性は示しておらず、性能も未測定です。

この実験ではルートグラフを **CPU Particle** と **Engine Material** のみとし、Material 出力を CPU コンテナーの素材入力へ接続します。CPU コンテナー内の既定 Spawn・Update・Sprite Draw・パーティクル入力マテリアルとその素材接続を保持します。Sprite Draw は変換時の検査用で、この実験では Sprite として描画されません。外部エミッターを接続せず CPU Particle の **既定の毎秒放出数** を設定します。追加のルートノード、ステージ入出力、子スコープ、プロジェクト定義ステージノードは拒否されます。再生可能なのはネイティブランタイムが受理する組み込み演算のみで、Editor の出力成功はその受理の証明ではありません。

**View → Content → 資源ID** で接続中の Unreal エディターを選び、**プロジェクトIDを照会** します。**資源bindingを明示登録** で LIBERA 資源名、種類 `material`、実際の Unreal オブジェクト binding を入力し、**Engine Material** ノードと `material:0` を選んで **登録して選択位置に割り当て** を押します。登録時に実際の binding を照会し、操作は元に戻せますが、素材や cooked ホストを承認するものではありません。プロジェクトを保存し、ルート CPU Particle を選んで上記の実験的素材出力を使います。Unreal インポート時は `.lfxp` と同名の `.lfxribbon.json` を一緒に保持してください。標準の透過ソートには対応しません。

未検証の CPU PIE 実素材プレビューでは、MaterialAuthority を作成し **Prepare unapproved mapping from CPU Ribbon .lfxp...** を使用します。識別子と素材が入力されても承認ではありません。所有者がベース素材と依存関係を確認し、CPU direct contract を選択して保存します。この契約には頂点 RGBA と UV0 を使用する Surface・Unlit・Translucent のベース UMaterial が必要です。ProjectAuthority を登録済みプロジェクトから初期化し、既存の素材 mapping を使って、同名の付属ファイルを置いた `.lfxp` を Unreal の通常インポーターで読み込みます。Libra Effect Component にインポートした Package と project authority を設定し、**Libra Runtime → Private Ribbon** の **Experimental PIE Authored Material Ribbon / PIE実素材リボン（実験）**（既定 OFF）を有効にします。PIE で Auto Play または既存の Play / Stop を使用します。PIE でも既存の素材権限とプロジェクト素材 mapping は必要ですが、cooked 用のアーティファクト・immutable host 承認は不要です。頂点色だけの診断や製品版の承認ではありません。

PIE 経路はルート専用で、エフェクトごとに一時的な UE procedural mesh を1つ使い、非 sRGB の線形8ビット RGBA と UV0 を使用します。collision と shadow はありません。トポロジーが同じ場合は UE の頂点更新を使い、変更時は section を再構築します。せん断は未対応で停止し、素材 StateId、アセットや mapping の変更、内部 mesh／素材の置換・unregister でも停止します。素材や mapping の変更後は再インポートしてください。通常の Host イベントを使用し、失敗時は `LastError` と `LastResult` を確認します。UE での描画・操作・挙動・性能はいずれも未検証です。

cooked 再生では、インポートした source を別のパスにある別途信頼した `.lfxp` に対して明示的に登録し、従来のプロジェクト・素材・アーティファクト・immutable host の独立承認を満たす必要があります。バイト一致は来歴の証明ではなく、ホスト承認も自動設定されません。PIE の例外は cooked の制限を緩和しません。UE cooked 再生と画素も未検証です。
旧バージョン1の実験的 Trail / Chain 下書きは MCP からのみ作成・変更できます。以下の UE CPU 専用 Trail とは別です。いずれのパーティクルの下書きもエフェクト全体のコンパイルとパッケージ出力を妨げ、GPU パーティクルの下書きはそのパーティクルの GPU ソース出力も妨げます。削除するには、パーティクルのあるグラフで選択し、インスペクター（または GPU Flow）の **Trail / Chain の下書きを削除** を押します。削除は元に戻せます。ボタンが無効な場合はワークスペース・ノード・パラメーターのロックを解除してください。MCP の `libera_graph_set_particle_topology` にパーティクルの `nodeId` と `draft: null` を渡しても削除できます。[MCP ガイド](mcp-guide.md)を参照してください。

パッケージ出力が妨げられた場合、ステータスに最初の対象パーティクルと、そのパーティクルを含むグループが表示されます。グループを表示順に開いて対象を探し、削除後に再度出力して他の下書きがないか確認してください。

初めてなら [最初の噴水を作る](first-fountain.md)から進めてください。このページでは、各段階の編集画面と調整できる設定を説明します。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 5つの実画面で編集の流れを確認する

以下は、隔離したサンプルを実際のエディターで開いて撮影した画面です。
エンジン上のパーティクル描画結果ではありません。画像を開くと、ピンや
インスペクターの値を原寸で確認できます。

### 1. 親グラフで放出数を設定する

**CPU パーティクル**を選び、インスペクターで **既定の毎秒放出数**、
粒子上限・Seed・開始時バースト・キュー容量を設定します。Signal による
バーストには **バースト発火** を接続し、**バースト数**を設定または接続します。
CPU パーティクルに **Emitted total** 入力はありません。

以下は旧版の画面で、削除済みの **Emitted total** 接続が写っています。
インスペクターの配置のみ参考にしてください。

[![CPUパーティクルのインスペクターを示す旧版の親グラフ](../images/editor/cpu-particles-root-ja.png)](../images/editor/cpu-particles-root-ja.png)

### 2. CPU パーティクルを開き、編集する階層を選ぶ

中には GPU と同じステージ中心の **生成 → 更新 → 描画** Flow カードが並びます。
生成・更新の「ステージのグラフを開く」で粒子の処理を編集し、描画の「描画設定を編集」で
従来の Inspector を開きます。これは固定のシミュレーションフェーズ順で、Signal 接続や
実行トレースではなく、任意の追加パスにも未対応です。内部の通常 CPU グラフでは
Property／Signal の入出力を使えます。「Flow のメモ」では既存コメントを保持し、
通常の Undo 履歴でメモを追加・編集できます。

[![CPUパーティクルFlowの生成・更新・描画カード](../images/editor/cpu-particles-stages-ja.png)](../images/editor/cpu-particles-stages-ja.png)

### 3. Spawn で生成時の初期値を決める

新規に置いた **CPU Particle** の Spawn には、位置（**Emitter Sphere**）・速度 `(0,1,0)`・寿命 `1.5`・サイズ `(0.16, 0.16)`・色の初期設定が最初から入っています。いずれかの setter を選んで右側のインスペクターで値を調整したり、オレンジ色の Signal 線へ処理を追加したりできます。setter は置くだけでは実行されません。

[![Spawn子グラフのイベントと速度設定ノード、初速度のインスペクター](../images/editor/cpu-particles-spawn-ja.png)](../images/editor/cpu-particles-spawn-ja.png)

### 4. Update で生存中の粒子を動かす

**CPU ステージイベント → Integrate Motion** がシミュレーションの各ステップで粒子の位置を積分します（`位置 += 速度 × stepDelta`）。**Gravity Force**・**Drag**・**Vortex Force**・**Radial Velocity** などの標準モジュールを **Integrate Motion** の前に差し込むだけで簡単に動きを加えられます。画面上部のパンくずでも Update の階層を確認できます。

[![Update子グラフの移動ノードと加速度・抵抗の設定](../images/editor/cpu-particles-update-ja.png)](../images/editor/cpu-particles-update-ja.png)

### 5. Sprite Draw で粒子群の見た目を設定する

Flow に戻り、**描画**の「描画設定を編集」を選びます。
右側でテクスチャ、Alpha／Additive、描画倍率を設定します。
`builtin:white` は明示的に選んだ組込白テクスチャであり、
見つからないアセットを勝手に置き換えるための値ではありません。
この画面は描画設定で、エンジン上の再生プレビューではありません。

[![Sprite Drawを選び、テクスチャとブレンドと描画倍率を表示した画面](../images/editor/cpu-particles-draw-ja.png)](../images/editor/cpu-particles-draw-ja.png)

### 通常の Draw では MeshComponent が増える？

エフェクト側が描画データと互換なバッチを所有します。
Unity は直接描画、Unreal は native primitive／proxy、Godot は RenderingServer の
instance を使います。エフェクト全体を再生する Component／Node は残します。

Component を消しても、メッシュ・マテリアルのリソースや描画命令までなくなるわけでは
ありません。マテリアル、パラメーター、透明物の順序によっては描画を分けます。
粒子データ、CPU・メモリ・転送・オーバードローの負荷も内容に応じて増えます。
詳しくは[エンジンの描画範囲](engine-integration.md#rendering)を参照してください。

## Sprite の粒子群を作る

**CPU パーティクル**から CPU Particle を追加して開き、**生成（Spawn）** または
**更新（Update）** の子グラフを開きます。GPU 専用言語ではなく通常の CPU グラフです。
UUID・ピン・値・履歴・コピー貼り付け・保存は通常の子グラフと同じ仕組みです。
階層の移動自体は Undo を増やしません。
Flow は既存ステージの ID をそのまま表示する方式で、保存形式の移行はありません。
旧プロジェクト、子グラフの編集、境界ポート、履歴の分岐も維持します。

初期 Spawn は位置（**Emitter Sphere**）・速度 `(0,1,0)`・寿命 `1.5`・サイズ `(0.16, 0.16)`・白色を設定し、Update は **CPU ステージイベント → Integrate Motion** につながっています。Spawn の Signal setter で初期属性を変え、Update のイベントから力・抵抗モジュールや属性変更を **Integrate Motion** の前につなぎます（`位置 += 速度 × stepDelta`）。

属性ノードはステージ開始時の値を読みます。setter ごとに暗黙の再読込はしません。
**粒子のステップ時間差**はシミュレーションの時間差（生成時はゼロ）を返し、
通常の Frame Delta はホストのゲームフレーム時間差を維持します。
Spawn は生成時の一度、Update は正のシミュレーションステップごとに一度
（生成時にも delta=0 で一度）実行します。寿命に達した粒子は、その Update 前に消えます。

同階層の **CPU Sprite Renderer** が全粒子をバッチ描画します。粒子ごとの
actor/component は作りません。テクスチャ（`builtin:white` は明示的な組込リソース）、
Alpha/Additive、正の描画倍率を指定します。位置・XY サイズは effect-local で、
描画倍率は双方に適用します。更新版では、Unity は再利用する結合 Mesh の
直接描画、Unreal は native のインスタンス描画、Godot は RenderingServer の
MultiMesh データ一括転送を使い、粒子ごとのシーンオブジェクトを作りません。
RGBA・XY サイズを保持しますが、半透明の粒子単位ソートはありません。
エディターと SDK は同じリリースを使ってください。

Unreal は `USAGE.txt` 記載のインスタンス RGBA 対応 Sprite マテリアルが必要です。
**そのマテリアル自体は同梱していません**。不足・非互換なら明示的に失敗し、
仮リソースへ置換しません。

## 放出・形状・決定的な乱数

コンテナで粒子上限・UInt32 Seed・既定の毎秒放出数・開始時バーストを指定します。
Signal によるバーストには **バースト発火** と **バースト数**を使います。
コンテナは累積値の **Emitted total** 入力を受け付けません。

* **連続放出エミッター**は毎秒放出数の端数を繰り越しますが、その累積出力は
  CPU パーティクルの連続放出入力には接続できません。
* **バーストエミッター**は通常の Signal が届くたびに固定数を自身の累積出力へ加算します。
  Signal によるバーストには CPU パーティクル自身の入力を使います。
* **Box / Sphere / Circle 放出位置**: それぞれ箱・球・XY 円周から **Position** と外向き正規化ベクトル **Normal** を出力でき、放射速度などへそのまま接続できます。
* **エミッター入力**: Spawn／Update 内で **エミッター行列**、**差分行列**、**エフェクト時間**、**シード**、**放出率**、**最大数**を参照できます。
* **メッシュ表面 / メッシュ頂点サンプリング**: 接続した **Procedural Model** から表面（**Mesh Surface Position / Normal / UV / Color**、オプションの **Triangle** 入力が `-1` なら面積重みランダム、`>= 0` なら指定三角形）または頂点（**Mesh Vertex Position / Normal / UV / Color**、**Vertex** 入力が `-1` ならランダム、`>= 0` なら指定頂点）を取得できます。
* **標準モジュール**: **Normalize Age**, **Drag**, **Gravity Force**, **Vortex Force**, **Radial Velocity** のグループモジュールと、純粋な積分ノード **Integrate Motion** を組み合わせて簡単に挙動を構築できます。

移動するエミッターに追従させるには、親グラフの **CPU パーティクル → Emitter
Matrix** に変換を接続し、**更新** 内の **エミッター入力 → 差分行列** を
**座標を変換 → Matrix** などの Matrix 入力につなぎます。差分は現在の
エミッター行列に前のシミュレーションステップの逆行列を掛けたものです。
最初のステップと Emitter Matrix 未接続時は単位行列です。前の行列が逆行列を
持たない場合、現在のランタイムは単位行列にフォールバックします。
既存の **エミッター追従 (Follow Emitter)** モジュールもこの出力を使います。
旧 Emitter Delta Row ノードを使うプロジェクトは読み込めます。個々の行が必要なら
**差分行列** を **行列を行に分解 → Matrix** に接続し、対応する Row 出力を使えます。

サンプリングはシステム Seed と粒子 ID を使い、グローバル RNG を使いません。
ID・Seed は通常の決定的 Random ノードの SampleIndex・Seed にも接続できます。
ID は再生中に単調増加する非ゼロ UInt32 で、スロット再利用時にも再利用しません。
枯渇はエラーです。同じグラフ・Seed・ステップ列での決定性であり、
任意のフレーム分割が同じ軌跡になる保証ではありません。

## プロシージャルメッシュの表面から放出する

**Procedural Model** の表面を、CPU パーティクルの発生位置にできます。
エンジンからメッシュを読み込まず、ツール内だけで放出形状を作れます。

1. 親グラフに **Procedural Model** と **CPU Particle** を追加します。
   モデルの Inspector または Flow で、Sphere などの形状を選びます。
2. モデルの出力を **CPU Particle → Emitter Mesh** へ接続します。
3. **CPU Particle → Spawn** を開き、**Mesh Surface Position → Position** を
   **Set Particle Position → Position** へ接続します。
4. **CPU Stage Event** から **Set Particle Position** へ Signal を接続します。
   ほかの初期値設定も、その後ろへ順番につなぎます。
5. 表面から外向きに飛ばすには、**Mesh Surface Normal** に速度を掛け、
   同じ Signal の列にある **Set Particle Velocity** へ渡します。
6. 初期放出数または放出レート、Sprite Draw の見た目を設定し、対象エンジンで再生します。
   形状の表面に粒子が生まれ、法線の方向へ広がれば成功です。

`CpuMeshSurface` サンプルで、位置と法線の接続を確認できます。
**Mesh Surface UV** と **Mesh Surface Color** も同じ表面上の点を参照します。
Color はメッシュの頂点色で、画像テクスチャーの色を自動取得する機能ではありません。
エミッターの配置には CPU Particle の **Emitter Matrix** を使います。

時間で変形するプロシージャルメッシュも、放出前に更新します。
新しい粒子はその時点の表面から生まれ、既存の粒子はメッシュに貼り付かず、
それぞれのシミュレーションを続けます。対象は **CPU パーティクルとプロシージャルメッシュ**です。
外部エンジンの Static Mesh・Skinned／Skeletal Mesh、および GPU のメッシュ放出は未対応です。

更新済みのネイティブ連携では、このエミッターを Spawnable の内部でも、
事前確保・再利用・共有実行と組み合わせて使えます。
[事前確保と共有実行](engine-integration.md#prepared-playback)も参照してください。
エディターと SDK は同じリリースを使ってください。

## 通常の Property・Signal のやり取り

Spawn・Update に名前付きの粒子 Float・Vector3・Vector4 入出力を追加すると、
コンテナにピンが現れます。その他の数値型は通常の明示的な CPU 変換を使います。
Matrix・Int32・Color・Vector2 専用の境界はまだありません。演算・比較・Signal capture・
対応済みの通常 custom node は GPU DSL に置換せず、粒子ごとの VM 状態で実行します。

入力 Property はシステムの各ステップで一度コピーし、そのステップの全粒子が
一貫した値を読みます。Spawn 入力は生成時の値、Update 入力はライブ値です。
**粒子 Signal 入力は Update に置きます**。外側からの各到着は有界 FIFO に入り、
次のステップで処理される全粒子（そのステップの新生粒子も含む）へ broadcast します。
Spawn は継続的な外部イベントのスコープではありません。

出力 Property・Signal は次の識別情報を保持したキューメッセージです。

```
systemId, nodeId, particleId, time, kind, width, values[4]
```

同じステップで粒子が消えても通知は残ります。外部コードは
`SpawnableHost::popCpuParticleEvent`、対応 C ABI、または各アダプターの
イベント読出 API で取得します。**利用側は有界イベントキューを読み出してください**。
満杯ならエラーになり、黙って破棄しません。simulation worker から
エンジン SDK の callback を呼びません。

多数の粒子を一つの外側 Property に接続する場合、コンテナで
`outputReduction = LastById` を明示しなければコンパイルを拒否します。
これはスロット評価順ではなく最大の粒子 ID を選びます。集約値と外向き Signal は
次のシミュレーションステップに配送します。個々の値・ID が必要な場合は
scoped event API を使ってください。フィードバックは再帰的実行ではなくキューです。

## 近くの粒子に反応する

Spawn または Update に **近傍の粒子** を置くと、同じ CPU パーティクル内の他の
生存粒子に反応できます。たとえば密集した土煙を押し広げたり、集まった火花を
薄くしたりできます。**Radius** を設定するか Float を接続し、次の出力を使います。

* **Count**・**Found**: Radius 未満の距離にある他の粒子の数と有無です。
* **Nearest ID**・**Nearest Distance**: 最も近い粒子（同距離なら小さい ID）です。
  Nearest ID を **ID 指定で粒子を読み取る** に接続すると属性を読めます。
  その **Found** 出力は Bool で、Bool 入力に接続できます。生存粒子なら true、
  近傍がない（ID 0）か生存していない ID なら false で、その他の出力は 0 です。
  近傍がなければ Nearest ID は 0、Nearest Distance は Radius です。
* **Center**: 近傍の平均位置です。近傍がなければ自身の位置です。
  Position から引くと簡単な離反方向になります。
* **Complete**: **Search Limit**（既定 256、1〜65536）に達すると false です。
  その場合の結果は調べた粒子だけを反映します。上限を上げるか Radius を小さくします。

同じステップのすべての検索はステップ開始時の同一スナップショットを読むため、
粒子の処理順に依存せず、同じステップ内で先に書いた位置は見えません。
自身は数えません。1 回の検索で調べるセルと粒子は Search Limit までです。
このノードを使わないエフェクトにコストはありません。使うシステムはステップごとに
生存粒子の位置を 1 回複製し、そのステージは一括（batch）更新ではなく通常の
更新経路になります。エンジン固有のコードはなく、Unity・Unreal・Godot は共通の
C++ ランタイムの同じ実装を使います。このリリースでは、ビルド・テスト・各エンジンでの
動作確認はまだ行っていません。GPU パーティクルのステージでは使えません。

## 実験的：誕生順のパス上で粒子を位置付ける

**粒子パス上の位置（実験的）** は CPU Particle の Update ステージ専用で、Spawn に置くと拒否されます。未ビルドで、どのエンジンでも未検証です。

粒子は誕生順にセグメントを作ります。新しい粒子は、直前に生まれた粒子が生存している場合だけその粒子とつながります。粒子が死ぬとパスはそこで切れ、前後は再接続されません。セグメントは各ステップ開始時の生存粒子から読むため、そのステップで生成された粒子は次のステップまで **On Path** が false です。

* **Index** と **Segment Count**：セグメント内の順位（最も古い粒子が 0）。
* **Normalized Position**：Index / (Segment Count − 1)。粒子が1つなら 0。
* **Distance Along Segment** と **Segment Length**：シミュレーション空間での隣接粒子間の直線距離の合計。
* **Previous ID**・**Next ID**・**Segment ID**：隣の粒子とセグメントの ID（端では 0）。**ID 指定で粒子を読む** ノードに接続できます。

このノードを使わないシステムにコストはかかりません。共通の C++ ランタイムで動作し、GPU Particle のステージでは使えません。

## リボンに反応する（Ribbon Field）

**Ribbon Field** を使うと、同じスコープにある**別の** CPU Particle システムが作るリボンに、この粒子がどれだけ近いかを読めます。例えば、流れの近くを漂う火花を光らせられます。`CpuRibbonGlow` サンプルで試せます。

1. ノードのインスペクターで、**Ribbon particle system** に元になる CPU Particle システムの名前を入力します。その生存粒子を誕生順につないだものがリボンです。誕生順に欠け（鎖の途中で死んだ粒子）があると、リボンはそこで分かれ、前後をつなぎ直しません。
2. **Radius** を設定するか、Float を接続します。
3. 出力を使います。
   * **Influence**: リボン上で 1、Radius で 0 になります。Color や不透明度に掛けると発光を表現できます。
   * **Inside**: Radius 内で 1、それ以外は 0 です。
   * **Distance**: リボン上の最も近い点までの距離です。範囲外では Radius です。
   * **Position Along Ribbon**: 最も古い粒子で 0、最も新しい粒子で 1 です。

どのシステムも、フレーム開始時のリボンを読みます。システムの実行順に関係なく、結果は同じです。自分自身のリボンは読めません。名前が見つからない場合や複数一致する場合はコンパイルエラーになります。粒子ごとの処理量には上限があり、1 回の問い合わせで 4,096 を超えるリボンのセグメントを調べる場合は、フレームを止めずにエフェクトをエラーで停止します。このノードを使わないエフェクトには負荷がかかりません。Unity・Unreal・Godot 共通の C++ ランタイムで動作しますが、エンジン上での動作はまだ確認していません。GPU Particle のステージではまだ使えません。

## Spawnable の所有関係

CPU システムは Spawnable Group 内にも配置でき、Spawnable 自体のネストにも対応します。
粒子・イベントキュー・描画バッチは動的インスタンスごとに独立します。
Capture/Live はルートや同一テンプレートの別個体ではなく、直近の親インスタンスを参照します。
Life Time 到達時はそのスコープの放出を停止し、生存粒子・子孫・予約処理が完了するまで
スコープと描画を維持します。親の強制終了はその配下だけを破棄し、無関係な兄弟には影響しません。

従来の CPU イベント読出 API は引き続き root 専用です。子の通知にはコンテナ GUID と
native instance ID を指定し、Unity/Unreal の `PopScopedCpuParticleEvent`、
Godot の `pop_scoped_cpu_particle_event`、または native の scoped CPU API を使います。
自然退役後も未読通知は元のスコープから読めます。明示 Stop・再生し直しでは破棄します。

## コマ割りテクスチャを再生する（Flipbook）

### Spriteエディターで作ったアニメーションを使う

Spriteエディターで作った任意のセル、コマ順、
コマごとの表示時間、再生範囲、ループ設定をCPUパーティクルにも使えます。
複数パーツの合成も、表示中のパーツの順番と、位置・回転・拡縮のキーを引き継ぎます。

1. **Window → Sprite Animation** を開き、元のテクスチャーを選んでセルとタイムラインを編集します。
   合成する場合はパーツも追加します。
2. 同じグラフで、適用先の **CPU Particle**、またはFlow内の **Draw** を選択し、
   Spriteエディターの **選択ノードに適用** を押します。
   別のSprite Drawノードや、JSONの手書きは必要ありません。
3. エフェクトを再生します。各粒子が生まれた時点から、それぞれのアニメーションを開始します。
   エフェクトの停止・スロー再生も反映します。ループしない場合は、粒子が生きている間は最終コマを保ちます。
4. 再編集するときは対象を選び、**選択ノードの設定を読み込む** を使います。
   設定は保存・再読み込み、Undo/Redoにも残ります。

CPUのDrawにある **Spriteエディターのアニメーションを使う** をオフにすると、
編集データを残したまま無効にできます。有効な編集データがある場合は、
下記の等間隔Flipbook設定より優先します。FPS・再生範囲・ループはSpriteエディターの値を使い、
Flipbook側の「粒子の寿命に合わせる」では、このアニメーションの時間を変更しません。

元画像の幅・高さを粒子のキャンバスとして、各パーツの大きさや移動量を解釈します。
パーツのサイズと変形キーを粒子のXYサイズに適用し、非表示パーツは描画しません。
表示パーツの分だけ描画用の形状は増えますが、粒子自体や粒子ごとのシーンオブジェクトは増やしません。
別々の半透明粒子どうしを並べ替える機能ではありません。

エンジン側には、編集時と同じサイズの元テクスチャーを割り当てます。
Unrealでは、従来どおり **Texture** と **AtlasRect** に対応したCPU用材質も必要です。
CPU描画メタデータのバージョン **4** を使います。エディターと同じリリースの SDK を使ってください。

### 等間隔のグリッドを直接再生する

**CPU Particle → Sprite Draw** を開き、テクスチャを指定して **Flipbookを使う** を
オンにします。4×4枚の画像を毎秒12コマで再生する場合は、**列数**を4、**行数**を4、
**毎秒のコマ数**を12にします。コマは画像の左上から右へ、行ごとに進みます。
**開始コマ**は0始まりです。**ループ**をオフにすると最後のコマで止まります。
**寿命全体に合わせる**をオンにすると、開始コマから最後までを各粒子の寿命で一度再生し、
毎秒のコマ数とループ設定は使いません。エフェクトのスロー再生や停止にも追従します。

列数・行数はそれぞれ1〜64、合計256コマまでです。毎秒のコマ数は0〜1000で、
0は開始コマの静止表示です。追加ノードやJSONの手書きは必要ありません。
合成方式と出力の集約方法も選択式になり、従来の保存値を引き続き使えます。

UnityとGodotではアダプターがUVを処理します。UnrealではCPU用マテリアルに
ベクトルパラメーター **AtlasRect**（既定値`0,0,1,1`）を用意し、
`TexCoord0 * AtlasRect.zw + AtlasRect.xy`で`Texture`をサンプリングします。
既存の粒子色・透明度の設定も使います。Unrealはコマごとに粒子をまとめるため、
エミッターのスコープごとに、使用中のコマ数に応じたインスタンス描画になります。

Flipbook使用時の描画メタデータは`cpuParticleVersion:3`、Draw Matrixのみの場合は2、
従来のCPUエフェクトは1を維持します。対応版のアダプターとnativeライブラリーを組にして
更新してください。80バイトの既存snapshot ABIは維持し、経過時間と寿命は別のscoped APIで取得します。

## 制限・所有権・互換性

* root・通常 Graph Group・Spawnable Group 内の CPU システムに対応します。
  CPU/GPU コンテナの粒子ステージ内入れ子、ステージ内 Draw、
  `Delay`・`LifeTime` 等の遅延 lifecycle は明示的にコンパイルを拒否します。
* Sprite が対象です。向き・位置・サイズ・色は必須の [Render Graph](render-graph.md) が
  ビューごとに決めます（Unreal Engine のみ。Unity・Godot は未対応）。Mesh Draw・Cone・衝突・trail・粒子 ID 指定の
  外部 Signal 配送は未実装です。グラフ入力 Signal は broadcast です。
* 外向き Signal は、Reset などの名前付き入力も含め、配線した入力に届きます。
  コンパイラが出力プログラムに中継を追加するため、グラフに中継ノードを置く必要はありません。
* 粒子上限とキュー上限は固定です。放出要求超過・容量不足・メモリ上限・キュー満杯は
  エラーになり、既に実行した部分はロールバックしません。設定を修正して再生し直します。
* whole-effect host が粒子スロットと連続 work/default バッファを所有し、
  CPU 粒子更新は初期確保後に粒子・ノード・フレームごとのヒープ確保をしません。
  無関係な既存 Spawnable 処理全体が allocation-free という主張ではありません。
* 時刻は単調増加です。逆方向 seek は再生を作り直します。自然終了は放出停止後に
  生存粒子を排出し、Stop・Force は粒子と CPU 通知を消去します。
* CPU 粒子を含むデータも、通常再生・ライブプレビュー共通の `.lfxp` パッケージに格納します。パッケージと CPU payload のバージョンは SDK 互換性契約に従い、対応しない reader は内容を黙って捨てず拒否します。
* 描画 metadata に `cpuParticleVersion:1` と `cpuParticles` を追加します。
  native snapshot は80バイト、scoped event は88バイトです。既存 UUID・値 ABI は変えません。

単体コンバーターは、エディターを起動せずに CPU・GPU・Fluid2D を出力します。
グラフ・package・native pool の回帰テストと、コンパイラーで生成したバイナリーの
native 実行を検証対象にしています。エンジン上の描画確認は別途必要です。

セルの切り出し・コマの配置・適用の手順は [パーティクルのアニメーション](sprite-animation.md)を参照してください。

## 次に進む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。

### 実験的な粒子ごとの CPU Trail

ルート CPU ソースで **粒子ごとの Trail に切り替え** を選びます。**最大粒子数（1～64）**、**粒子あたりの点数（2～8）**、**最小移動距離（0.0001～10000）** はローカル単位です。実際の採取位置を粒子別に保持し、現在位置の先端は閾値内でも追随します。採取時の幅・色を保持し、死亡後の次の採取時と停止・リセット時に履歴を削除します。フェードや死後残存はなく、逆方向シークは未対応です。**出生順 Chain に切り替え** で生存粒子間の接続に戻します。幅カーブ未指定時に自動的に細分化しません。この CPU 設定は UE の非公開 PIE / cooked 出力（ルート、または上記の実験的 Spawnable 出力。インスタンスごとに履歴は独立）と、[MCP](mcp-guide.md) による別の未検証 Unity・Godot 手動オフスクリーン診断に限定されます。通常出力と一般 Scene は未対応です。GPU には別の実験的 Trail 設定があります。固定容量を超えると設定範囲内でも失敗します。実際の描画は未検証です。設定または履歴があるプロジェクトは形式22、グループは形式13です。

UE 固定容量はプロファイルなしで頂点1,024・インデックス3,072、プロファイルありで頂点10,240・インデックス30,720・準備後512点です。容量超過時は古い形を表示せず停止します。
