---
title: GPU パーティクル制作
---

[トップ](index.md) · [画面リファレンス](editor-reference.md) · [標準ノード図鑑](node-reference.md)

# GPU パーティクル制作

大量の粒子を動かすには **GPU Particle** を使います。コンテナーをダブルクリックすると、CPU パーティクルと共通の流れ（**Emission → Spawn → Update → Topology → RenderSprite / RenderRibbon**）で編集できる Flow 画面が開きます。

- **Emission**: CPU パーティクルと共通のホスト側グラフです（`Emission Start`、`Burst`、`Emitter Context`、`Previous Value`、Group Input に対応。詳細は [CPU パーティクルとエミッター](cpu-particles.md#emission-host-graph) を参照してください）。
- **Spawn / Update カーネル**: 左側に粒子属性用の **Particle Stage Input** と、エミッター／時間情報用の **Emitter State Input**（`DeltaTime`, `Time`, `Emitter Position`, `Emitter Delta Position`, 折りたたみ可能な `Emitter Matrix (Rows)`）が並びます。ノード検索（`Tab` / 右クリック **Add GPU node...**）から **Ease**（31 種類のイージング）や **Emitter Box / Sphere / Circle** などのノードを追加でき、未接続入力はデフォルト値にフォールバックします。
- **RenderSprite / RenderRibbon**: カード上に接続中の Material サマリーを表示し、**Edit draw settings** からインスペクターでマテリアルバインディングやフォールバックテクスチャーを設定できます。追加はカード下の **+ Add Renderer** から行い、CPU Particle と同じ **GPU Sprite Renderer**、**GPU Sprite Animation Renderer**、**GPU Ribbon Renderer** を選べます。Sprite はテクスチャー全体を描き、Sprite Animation は Sprite エディターで作ったアニメーションを再生します。Sprite エディターからアニメーションを適用すると、最初の Sprite レンダラーが Render Graph を保ったまま Sprite Animation レンダラーに切り替わります。
- **Topology**: 現在のトポロジーモード表示と **Edit Topology DAG** ボタンを備えています（パンくずは `ドキュメント > GPU Particle > Topology DAG`）。GPU Trail の上限はエディターおよび UE5 側リーダー／シェーダーで **最大 1,000,000 粒子・1,024 ポイント** まで引き上げられており、マルチパス DAG（`Spatial` / `ShortestPath` / `NeighborPropagation`）の `topologyGraphPlan` 出力にも対応しています（UE5 RDG での実機描画検証は今後の対象です）。

一般の Trail・Chain 出力は未対応です。Unreal CPU / GPU 専用 private 構成は実験的で描画未検証です。
開発用の非公開 CPU・GPU 実験は実行方式が異なり、互換ではありません。通常のリボン制作・エフェクト出力・再生はできません。
未検証の実験的 GPU リボンには、Spawnable 内を含む、その粒子があるグラフで GPU Particle を選び、インスペクターの **実験的 GPU 連続リボンを有効化** を押します。先に容量を256以下にし、Spawn Rate を明示してください。未変更の既定白 Billboard とエミッター形状を置き換えますが、元に戻せます。各 private GPU program は単一の Spawn → Update 構成のみ対応します。Chain または Trail、Single または Cross、必要に応じて幅カーブと波を選びます。UE PIE 色テストではルートを GPU Particle のみとし、リソース識別対応の Unreal エディターを1つ接続してください。素材の対応付けは不要です。プロジェクトを保存し、粒子を選択したままインスペクターの **Unreal の色テストを作成…**（File からも選択可能）で新しいローカル名を指定します。素材・テクスチャー・ライティングは表示されず、通常出力はできません。エンジンでの描画は未検証です。

`.lfxp` と同名の `.lfxribbon.json` を一緒に置き、Unreal の **Tools → LIBERA FX diagnostics → Import GPU PIE vertex-color diagnostic...** で `.lfxp`（プロジェクトや付属ファイルではない）を選び、診断の制限に明示的に同意します。付属ファイルは自動で読み込まれます。保存失敗時は別の新しい名前で再試行し、同名の本体・付属ファイルや `.ribbon-*.partial` が残っていないか確認してください。他者のファイルは削除しないでください。

**Cross リボンに変更** と **Single リボンに変更** で保存される方式を変更でき、1回の操作として元に戻せます。Cross は同じ中心・幅・色・UV を持つ直交面を追加します。この UE 限定 GPU 構成はワールド空間・容量256以下で、幅プロファイルがない Cross は最大255エッジ・3,060頂点です。他の上限も適用され、超過は失敗します。性能と Unity・Godot との等価性は未検証です。Cross 診断と cooked 素材は別バージョンで、黙って Single には変換しません。

粒子ごとの履歴には GPU 容量を1～64に設定し、**粒子ごとの GPU Trail に切り替え** を選びます。**粒子容量 / Trail 最大数（1～64）** は GPU 容量と等しく、CPU の独立した生存粒子数上限とは異なります。**粒子あたりの点数（2～8）** と **最小移動距離（0.0001～10000）** は、この World Ribbon 構成では World 単位で設定します。粒子別の実際の採取位置と幅・色を保持し、閾値内でも現在位置の先端は追随します。死亡時に履歴は消え、再利用スロットは新しい ID として履歴を継承しません。**出生順 GPU Chain に切り替え** で生存粒子間の接続に戻し、容量の変更は切り替え後に行います。幅や波の編集では Trail が保持され、幅プロファイル未指定時は細分化しません。

未検証の UE 5.8 DX12 単一 GPU private 構成です。ルート専用の PIE 色診断は従来どおり Actor の恒等変換が必要です。cooked World 再生では、有限で float 範囲内の Actor 位置を未接続時の生成 Position の既定値に使います。明示的な絶対 Position や既存履歴へは変換せず、回転・スケールも自動適用しません。後述の実験的 Spawnable 経路は独立 World スコープと明示的な Capture／Live 入力を追加しますが、暗黙の空間的な親追従ではありません。シーク、フェード、死後残存、通常出力、Unity、Godot は未対応です。GPU は float、CPU は double のため数値の等価性は未検証。Cross と幅プロファイルは生存粒子が少なくても保持世代あたり最大約4.15 MBを確保し、性能は未計測です。診断 v14 と cooked v15 は独立した policy と目的です。グラフ・履歴を含むプロジェクトは形式23、グループは形式14が必要です。writer と Native の結合や描画は未検証です。

インスペクター **GPU の各パスに沿う幅** では1～32距離キーと粒子幅倍率0～10,000を編集します。距離0～1は生存パスごとに正規化され、幅＝粒子サイズX×倍率×max(0, カーブ)です。キーの値は0～1,000,000、補間は一定・線形・三次で、傾きと重みは MCP から編集できます。**幅の波を有効化** は幅に max(0, 1 + 振幅 × sin(2π × (パスあたりの周期数 × 距離 − 毎秒の周期数 × スコープ時間 + 初期位相))) を乗算します。振幅0～1、パスあたり周期数0～2、速度−10～10、初期位相0～1周期で、正の速度は始点から終点方向です。幅0も可能で、中心・色・UVは変化しません。スコープ時間は GPU 完了通知ではなく記録されたフレーム時刻で、一時停止・float 精度・実描画は未検証です。非ゼロ値の float ゼロへのアンダーフローや非正規数への変換や距離の float 変換後の重複は拒否します。各エッジ最低1分割・正規化距離1/16以下の固定解像度は、急な変化やキー位置を必ず拾う保証はありません。容量256の Cross は最大48,960頂点です。プロファイルと波を削除すると幅は従来動作に戻りますが、Trail は明示的に Chain に切り替えるまで維持されます。UE の private 構成のみで、通常出力・Unity・Godot には対応しません。履歴を含むプロジェクトは形式20、グループは形式11です。

Unreal の **Tools → LIBERA FX diagnostics → Import GPU PIE vertex-color diagnostic...** からインポートし、GPU Ribbon Component に診断アセットを設定して限定プレビューを有効にし、限定ホスト条件に明示的に同意します。PIE 中に Component を選択し、Details の操作で再生・停止・再インポートします。再インポートは先に再生を失効させ、失敗時は以前のバイト列とパスを保持しますが、自動再生しません。UE 5.8、DX12、GPU 1台、表示中の単位変換 Actor が必要です。素材・テクスチャー・ライティングや標準の透過ソートへの対応ではありません。

別の **実験的 CPU / GPU リボン素材出力（未検証）…** には、ルートの GPU Particle とその Material 入力に接続した Engine Material のみ、Engine Material の `material:0` に登録した実際の Unreal 素材 binding、およびリソース識別対応 Unreal 接続1つが必要です。GPU `.lfxp` と付属ファイル（Chain v9/v11/v13、Trail v15）を作成し、上書きや通常出力の有効化はしません。Unreal 側の独立して信頼したアーティファクト・プロジェクト・素材・限定ホストの承認が必要で、付属ファイルのハッシュや出力は承認やコンパイラー由来の証明ではありません。Editor / PIE の実素材再生は拒否されます。cooked 再生と UI は未検証です。

未検証の Unreal ソース上の手順では、**Tools → LIBERA FX experimental cooked GPU → Import cooked GPU Ribbon actual-material candidate...** を使用します。インポートしたアセットの Details で、所有者が **Register independently trusted cooked pair + material...** を選び、別途信頼した cooked ファイル組と正確な base UMaterial または uniform 上書きのみの Material Instance Constant を指定し、表示される制限を確認します。バイト一致は来歴の証明ではありません。**Assign to selected actor's existing Libra Effect...** は既存 Component の GpuEffect に割り当てる1回の操作で、粒子 Component の追加は不要です。Actor は有限の変換と float 範囲内の位置を保ち、ネイティブ座標は `EffectAxes=(1,2,3)`・`HostUnitsPerMetre=1` です。位置は未接続時の生成 Position の既定値だけに使い、Actor を動かす・回す・拡縮しても、作者の絶対 Position や既存 World 粒子・Trail は移しません。標準の透過ソートには対応しません。再インポートは先に承認を失効させ、失敗時は以前のバイト列とパスを保持しますが、自動再生しません。UE 5.8 DX12・GPU 1台での cooked 再生、シェーダー、描画結果、性能は未検証です。

cooked GPU のソース経路では、対応する Surface/Unlit/Translucent の親シェーダーを共用し、constant instance の色・不透明度・Texture2D の違いを Ribbon に使えます。親から継承する uniform 上書きにも対応します。バインド先は親ではなく、**使用する instance 自身の正確なパス**です。対象は scalar・float-vector/color・null でない Texture2D の上書きに限り、dynamic instance・static permutation/material layer・その他のパラメーター種別には対応しません。親を含む chain は最大16マテリアルです。既存の登録操作が親のパスと uniform 値を記録し、変更後は同じ操作で再登録が必要です。親・作者のパラメーター・テクスチャーは Stop 後も GPU の退役完了まで変更できませんが、通常の UE texture streaming は維持します。再生中のパラメーター編集や PIE 実素材対応ではありません。instance の cook、実際のパラメーター出力、退役は未実行・未検証です。

有限で float 範囲内でも、大きな座標や任意に小さい幅・速度の精度は保証されません。Actor を原点に置いても、粒子自身が遠方へ移動すれば精度低下が起こり得る点は未解決です。例えば World X = 2,097,152 では float の間隔（ULP）が0.25のため、1/60の移動や幅0.1が失われ得ます。粒子位置、Trail サンプル、頂点は絶対 World float で、後からビュー変換を加えても失われた精度は戻りません。入力検査は非有限値や範囲超過を拒否しますが、丸め・アンダーフローや ULP 未満の演算全般を検出・保証するものではありません。
Actor の位置を許可したことは、この制限の解決や Unreal Large World Coordinates（LWC）の精度保証を**意味しません**。

旧バージョン1の実験的 Trail / Chain 下書きは MCP からのみ作成・変更できます。上記の GPU 専用 Trail とは別です。いずれのパーティクルの下書きもエフェクト全体のコンパイルとパッケージ出力を妨げ、GPU パーティクルの下書きはそのパーティクルの GPU ソース出力も妨げます。削除するには、パーティクルのあるグラフで選択し、インスペクター（または GPU Flow）の **Trail / Chain の下書きを削除** を押します。削除は元に戻せます。ボタンが無効な場合はワークスペース・ノード・パラメーターのロックを解除してください。MCP の `libera_graph_set_particle_topology` にパーティクルの `nodeId` と `draft: null` を渡しても削除できます。[MCP ガイド](mcp-guide.md)を参照してください。

パッケージ出力が妨げられた場合、ステータスに最初の対象パーティクルと、そのパーティクルを含むグループが表示されます。グループを表示順に開いて対象を探し、削除後に再度出力して他の下書きがないか確認してください。

外側のグラフはエフェクトのタイミングと Signal、内側の GPU カーネルは粒子の値を扱います。格子状の煙・水・炎には、同じ画面から使える [Fluid2D](fluid-2d.md) を選びます。分からない言葉は [GPU の用語集](glossary.md#gpu)で確認できます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## Spawnable 内 GPU Ribbon：実験的 cooked 経路

**ソース実装段階で、コンパイル・cooked 再生・画素・性能は未検証です。PIE の実素材再生はまだできません。** 後述する限定的な共有 profile は、任意の Topology・複数 Renderer 全般への対応を示すものではありません。

1. エフェクト直下や Spawnable のテンプレート内に実験的 Ribbon を作り、各システムに同じスコープの Engine Material を接続します。システムには見分けやすい名前を付けます。表示名と安定した system・topology・renderer UUID は別物です。Single/Cross、幅・波、Trail は既存の上限内で使用します。
2. 対応するリソース識別付き Unreal 接続を選び、File またはインスペクターの **Export experimental Unreal GPU Ribbon effect…** で新しいファイル名を指定します。親エフェクト、cooked prototype のファイル組、テンプレート・システムの名前／UUID／ハッシュを記した index を出力します。通常出力を有効化する操作ではありません。対応する出力ツールは [MCP ガイド](mcp-guide.md)を参照してください。
3. 各 prototype を既存の実験的 cooked GPU importer からインポートし、既存の trusted pair・素材 owner を登録します。**この経路では個々の prototype を Actor の GpuEffect に割り当てません。**
4. 親を通常の Spawnable パッケージとしてインポートします。Unreal アセットの Details にある **GPU Ribbon Prototypes (Experimental World / Cooked Only)** へ index の値を設定します。`ContainerId` はテンプレート UUID（エフェクト直下はゼロ）、`SystemId` は GPU システム UUID、`Source` は対応する cooked prototype アセットです。親を既存 Libra Effect の **Package** に割り当て、GpuEffect には割り当てません。

同じテンプレート・システムの全 instance は1つの prototype を共有しますが、生存 instance ごとに GPU スコープ、出生 ID、Trail 履歴、時計、consumer の退役が独立します。ネストした所有関係は既存 Spawnable のライフサイクルを使い、動的な親の停止・強制終了で対象の子孫を退役させます。**World 粒子が親の位置・回転へ追従する意味ではありません。**

GPU システムが複数ある場合は、root だけのエフェクトでも、上記のエフェクト全体出力と Actor の **Package** を使います。GpuEffect の個別再生を増やす方式ではありません。ソース経路では effect の Host を1つに保ち、GPU 所有者を `(container, instance, system)` で識別します。root の各システム、兄弟システム、同じテンプレートの別 instance は独立した所有者です。同じスコープの manifest に通常 GPU・Fluid2D・private Ribbon を混在でき、GPU システム数は合計16までです。Renderer 数で simulation の所有者を増やしません。

adapter は全生存スコープの入力・binding を解決してから、そのフレームの GPU producer を各システム最大1回だけ submit します（delta=0 で burst もない場合は dispatch しません）。各 Ribbon の Sprite／Ribbon consumer は同じ cohort にそれぞれの完了 fence を保持します。scope の停止では対象 scope だけを除去し、GPU owner の致命的な異常では effect 内の全 GPU を閉じ、別システムだけを描画し続けません。これはソース上の scheduling・失効処理であり、複数システムをまたぐ atomic GPU transaction や完了 ACK ではありません。複数システムの実行と root／子の組合せは未検証です。private CPU Ribbon パッケージは別経路のままで、この出力には混在できません。

instance ごとの発生位置には、その instance の Capture／Live の FloatX3 値を GPU Particle の **発生位置（既定値）** に接続します。値は Actor からの相対値ではなく **絶対 World** です。次の producer の新規粒子の Position 既定値と、カーネルで明示的に読む EmitterPosition uniform にだけ渡します。**作者が Position を書いた場合は、その値を完全に優先します。** 例えば `(10,0,0)` は Actor や接続した既定値に関係なく `(10,0,0)` のままです。未接続時は Actor の現在の World 位置が既定値になります。

**発生源の行列** は独立した入力です。有限なアフィン行列の4行を、カーネルの明示的な uniform 読取だけに渡します。未接続時は単位行列です。Position への自動変換や、行列の平行移動成分を発生位置へ加えることはしません。組み合わせたい場合はグラフ上で明示します。Capture の保持と Live の再評価は既存 Spawnable host が instance 別に行い、評価済みの値を次の GPU producer より前にコピーします。Live の変更で既存粒子や保存済み Trail 点を平行移動しません。値の欠落・幅の不一致・非有限値・float 範囲超過では、古い値を再利用せず再生を閉じます。

これらの入力接続には、上記の実験的 Unreal エフェクト全体出力が必要です。通常の GPU 出力や他エンジン経路では新しい位置接続を黙殺せず拒否します。単体の素材専用 prototype 出力は素材専用のままです。

対象は UE 5.8・DX12・GPU 1台の cooked Game です。Actor／root は表示中かつ有限の変換、位置は float 範囲内、`EffectAxes=(1,2,3)`・`HostUnitsPerMetre=1` に保ちます。親の回転・スケールは自動適用しません。Local、Draw Matrix、任意の追加 GPU パラメーター、動的 rate／burst、カメラ／リソースの上書き、PIE 実素材は拒否します。World 原点が変更された場合も、古い履歴を黙って rebase せず再生を閉じます。生成レートは prototype に保存した静的値です。root／子や通常 GPU／Ribbon の混在も同じスコープ表で扱いますが、上限は維持し、無制限の同時 instance は保証しません。

親パッケージ、prototype、承認した依存物を変更した場合は、有効な参照・登録で再生し直します。重複キー・参照欠落・本体／付属ファイルの厳密なハッシュ不一致は別素材への置換ではなく失敗です。backend 全体の上限8は **同時 instance 8個の保証ではなく、物理世代8個**で、処理中や退役待ちも含みます。Stop は admission を閉じますが、GPU 完了や依存物を即変更できることは意味しません。

### GPU Topology の共有：Ribbon と Sprite

private cooked のソース実装では、1つの Chain または粒子別 Trail の Topology を、**Ribbon 1つと Sprite 1つ**で共有します。任意の Renderer 組合せや、実エンジン再生を確認済みという意味ではない限定的な実験 profile です。保存する関係は Topology・Renderer の安定 UUID で識別し、表示名や粒子バッファーの slot を識別子にしません。旧単体 Ribbon の形式とは明確に分けます。

admit したスコープの各フレームで Spawn・Update をそれぞれ1回だけ実行し、Chain の接続または安定出生 ID 別の Trail 履歴を1回 commit します。Ribbon の形状生成はその確定世代を読み取り、Sprite は**同じ scope・epoch・receipt**の現在粒子を読みます。Sprite の追加で履歴点・simulation・粒子 ID を二重更新しません。形状／Topology の receipt 失敗や共有 Sprite の入力不正では両方を表示せず、古い出力へ戻しません。

Sprite はカメラ正対・alpha blend の **組み込み白 × 粒子 RGBA**です。粒子の `Size.xy` が全幅／全高、`Rotation` はラジアンです。depth は読み取りのみで、書き込みません。texture・material・animation・size-scale の上書きと標準透過ソートには対応しません。Ribbon の実素材は既存の独立した承認を維持し、Sprite が任意の実素材を使用できる承認を追加するものではありません。

cooked GPU source の直接割当と、root／Spawnable instance ごとの厳密な prototype binding は同じ Native 経路を使います。停止・置換・失効は両 Renderer の新規 admission を閉じます。どちらかを描画する前に2つの consumer fence を登録し、既に admit した描画 batch は**両 consumer と producer／source の処理が完了するまで**バッファーと素材を保持します。Stop は GPU 完了ではありません。

World のみ、UE 5.8・DX12・GPU 1台・cooked の限定条件は変わりません。raw delivery・PIE 実素材・Local・通常出力・他エンジン経路は拒否を維持します。World float の精度限界は未解決で、LWC 精度保証もありません。シェーダーのコンパイル、writer／Native 往復、Sprite＋Ribbon の実描画、ネストした停止と負荷時の退役は未検証です。

## 同梱サンプルを触る

サンプルは編集可能な出発点です。画像の読み込みは不要です。サンプルを含む
LIBERA FX と、GPU パーティクル・Fluid2D に対応した同じ版のエンジン連携を用意し、
[制作フロー](production-workflow.md)に沿ってプレビューを接続します。
コンパイルだけでは描画されません。以下の見た目は目標であり、実エンジン描画の確認結果ではありません。

| `Assets/Samples` のサンプル | 内容 |
| --- | --- |
| `GpuCurlTurbulence.lfxproj` | カールノイズで動く青い粒子雲。タービュランスで速さを変えます。まずはこちら。 |
| `GpuFluidVelocity.lfxproj` | Fluid2D の煙の速度出力を粒子が読み取ります。 |
| `GpuCurl100k.lfxproj` | より大きなカールノイズの例。上限 100,000、毎秒 12,500 粒子です。負荷を確認してから試してください。 |

### カールとタービュランスで粒子を動かす

渦に沿って漂う青い粒子雲を作るサンプルです。**Curl Noise** が流れる方向を作り、
**Turbulence** が場所や時間によって速さを変えます。フルイドの計算は使いません。

1. **File → Open** で `Assets/Samples/GpuCurlTurbulence.lfxproj` を開き、
   **Save As** で作業用のコピーを保存します。`GpuCurlTurbulence` をダブルクリックします。
2. Flow の **Spawn**、**Update**、**RenderSprite** は、それぞれ生成時の設定、
   生きている間の動き、見た目を担当します。**最大粒子数**は `4096`、
   **1秒あたりの発生数**は `240`。半径 `1.5` の球の中に、青い粒子が生まれます。
   描画には組み込みの白い画像 `builtin:white` を使っています。
3. プレビューを接続し、FPS を `60`、再生範囲を `0–1200` にして再生します。
   青い粒子が徐々に増えて漂う想定です。最大粒子数は上限なので、
   最初からその数が表示されるわけではありません。発生と1秒のフェードインを待ちます。
4. **Spawn → カーネルを開く** で **カーネルグラフ** を開きます。右の **属性出力** で
   `寿命 (Lifetime)` に書き込まれる `Constant : Float` を探し、選択します。
   **GPU プロパティ**の **定数**を `12` から `6` に変え、**適用**を押します。
   寿命は生成時に決まるため、先頭から再生し直すと違いを比べやすくなります。
   同様に `サイズ (Size)` につながる `Constant : Float2` を選び、
   `0.025, 0.025` を `0.05, 0.05` にすると、新しく生まれる粒子が大きくなります。
5. **フローへ**で戻り、**Update → カーネルを開く** を選びます。ノードが多い場合は
   **全体を表示**や拡大・移動を使い、`Curl Noise : Float3` の出力から
   `Mul : Float3` の A へ線をたどります。その Mul の B につながる
   `Constant : Float` を選び、**定数**の `1.2` を `0.5` にして **適用**します。
   渦に沿う動きが弱くなる想定です。上向きの動きは別に加えられるため、停止はしません。
6. 同じ Update で `Turbulence : Float` の出力につながる `Mul : Float` を探します。
   その Mul の A につながる `Constant : Float` の `0.65` を `0` にして **適用**すると、
   タービュランスによる速さの変化を減らせます。同時に全体の速度係数も小さくなります。
   **コンパイル**で診断を確認し、先頭から再生して元の値と比べてみましょう。

`Constant` の値はノードを選んだときに右側に表示されます。同じ名前のノードが
複数あるので、上記の接続先と型を目印にしてください。

<span id="gpu-fluid-velocity"></span>

### Fluid2D の速度で粒子を運ぶ

1. `Assets/Samples/GpuFluidVelocity.lfxproj` を開き、別名で保存します。
   親グラフに `Fluid 2D smoke` ノードと `Particles following fluid` があります。
   両方は同じスコープにあり、粒子側がフルイドの Field を宣言するため、グラフの線は不要です。
2. `Particles following fluid` を開きます。インスペクターの **Field** 欄で、`velocity` と
   `density` が `Fluid 2D smoke` の速度と密度の Field を読みます。流体の範囲外では 0 を読みます。
   フルイドの計算は同じフレームで粒子より先に実行されます。
3. **Update → カーネルを開く** で **カーネルグラフ**を確認します。
   `属性を読む · 位置 (Position)` から `Sample Field · velocity` へ線がつながり、
   その位置のフルイドの速度を読みます。速度は `速度 (Velocity)` に出力され、
   `Uniformを読む · デルタ時間 (deltaTime)` と掛け合わせて位置を進める計算にも使われます。
   `Sample Field · density` は煙の濃い所で粒子の不透明度を上げます。
   Spawn は煙の発生源近くに粒子を置きます。上限 `2048`、毎秒 `100` 粒子、寿命 `4` 秒です。
4. 対応エンジンに接続し、`60` FPS・`0–600` フレームで再生します。
   黄色い粒子が煙の速度に運ばれ、煙の濃い所で明るくなる想定です。Field は現在 Unreal で再生できます。64 × 64 セルのフルイドは
   粒子を見やすくするため出力面をオフにしていますが、計算は続きます。
   煙と比べたいときはフルイド画面の **出力面：自動／オン／オフ** をオンにします。

粒子を流れにゆっくり追従させるには、Update のノードを次のように変更します。
線は出力ピンから入力ピンへドラッグしてつなぎます。

1. カーネルグラフ上で `Space` キーを押すか右クリックし、`Mul`（`Vector3`）を追加します。
   新しい `Mul` の B につながる `Constant : Vector3` を選び、**Inspector** パネルで `X / Y / Z` を `0.5, 0.5, 0.5` に編集します。
2. `Sample Field · velocity` の出力を、新しい `Mul : Vector3` の A につなぎます。
   もともと A につながっていた線は置き換わります。
3. 新しい `Mul` の出力を、元からある時間を掛ける `Mul : Vector3` の A につなぎます。
   その Mul の B には **Stage Input** の `DeltaTime` がつながっています。
4. 新しい `Mul` の出力を **Stage Output** の `Velocity` に直接つなぎます。
   これで速度の出力と位置を進める計算の両方に同じ倍率がかかります。
5. **コンパイル**で診断を確認し、先頭から再生して比べます。
   黄色い粒子がフルイドの流れに沿いながら、変更前よりゆっくり進む想定です。

流体の範囲外ではこの Field は 0 を読みます。端の値を使うには、インスペクターの **Field** 欄で
**範囲外**を変更します。双方の変換行列は可逆である必要があり、
生成元と粒子を離すと参照位置が変わります。親子をまたぐリソース共有や同一フレームの循環は未対応です。
Field の詳細は [Fluid2D の説明](fluid-2d.md#drive-another-gpu-particle-system)を参照してください。

## パーティクルプログラムを開く

1. ノード一覧の **Core / GPU** から **GPU パーティクル** をメイングラフに追加します。
2. **GPU パーティクル** をダブルクリックします。
   パンくずが CPU グラフから GPU ワークスペースに切り替わります。
3. Spawn または Update カードの **カーネルを開く** を押すと、計算グラフを編集できます。
   **フローへ** でフローに、**メイングラフへ** でメイングラフに戻ります。

![Spawn のフローカード、GPU パレット、描画設定が表示された GPU Particle ワークスペース](../images/editor/gpu-flow.png)

画像は以前の英語 UI と初期プログラムの例で、上記のサンプルではありません。
画像内のステータスは現在のエンジン連携の対応状況を示すものではありません。

中央に並ぶのは設定した実行順で、実行中のトレースではありません。カードは次の順で読みます。

| フェーズ | 編集する内容 |
| --- | --- |
| **Spawn** | Position、Velocity、Lifetime、Size、Color など粒子の初期値を決めます。初期プログラムの `emitterPosition` はエフェクト側から受け取る発生位置です。 |
| **Update** | 粒子が生きている間の動きを決めます。現在の位置や速度から次の値を計算し、属性へ書き戻します。毎秒の変化量には経過時間 `deltaTime` を掛けます。 |
| **RenderSprite** | シミュレーション結果を描画します。テクスチャ、マテリアルプリセット、描画サイズ倍率を設定します。倍率が変えるのは描画サイズで、シミュレーションの Size 属性ではありません。 |

### 初期 Spawn 形状を選ぶ

Spawn フローカードの **Spawn の放出形状** で、新しい粒子の初期位置を選びます。
ビルボードの描画形状は変わりません。**Point（点）**、**Box（体積）**、
**Sphere（均一な体積）**、**Circle（XY円周）** を選べます。
Box の半径（half-extents）は 0 以上、Sphere と Circle の半径も 0 以上です。
Sphere は球の内側に粒子を均一に配置します。
Circle は XY 平面の円周上に配置し、Z は変えません。

形状が加えるのは、Spawn の **Position** 属性へ書き込む値を中心とした、
粒子ごとのシード付きオフセットです。Position の書き込みがない場合は、
ホストから渡される `emitterPosition` を中心にします。Point はオフセットを加えません。
形状設定が保存されていない既存 GPU ドキュメントは、従来の Spawn 位置を維持し、
開いたときは Point として表示されます。Box の半径（half-extents）や
Sphere/Circle の半径を編集したら、Spawn カードの **形状寸法を適用** で適用します。

**最大粒子数** はプログラム全体の粒子容量です。チェックマークで変更を適用します。
粒子の保持数に関わる設定で、発生頻度ではありません。

## Spriteエディターのアニメーションとパーツ合成を使う

**Window → Sprite Animation** でセル、コマ順、コマごとの表示時間やパーツ合成を作ります。
同じグラフの **GPU Particle** を選び、**選択ノードに適用** を押してください。
再編集は **選択ノードの設定を読み込む** で行えます。アニメーション用のカーネルを手作業で組む必要はありません。

更新済みのビルボード描画では、粒子ごとの経過時間から、GPU上で再生状態を選びます。
表示パーツの位置・回転・拡縮キーと、粒子内でのパーツの順番を保ちます。
同じ粒子のシミュレーション結果を使うため、合成用に粒子を増やしたり、
粒子データをCPUへ読み戻したりしません。ただしパーツが増える分、頂点と重なり描画の負荷は増えます。
半透明粒子全体を奥行き順に並べ替える機能ではありません。

GPUの描画設定にある **Spriteエディターのアニメーションを使う** で、編集データを残して
切り替えられます。描画設定の適用ボタンで保存してください。
FPS・再生範囲・ループはSpriteエディターの設定を使い、スロー再生も粒子の時刻に反映します。
元テクスチャーは編集時と同じ画像サイズが必要です。
GPUのfloat精度で区別できないほど近いコマ・キーの時刻は、明示的にエラーにします。

GPU実行ペイロード **4**、描画設定 **2** に対応したネイティブ連携とビルボードシェーダーが必要です。
粒子バッファーや計算カーネルの形式は変えていません。以前のPreviewバイナリーはそのままでは対応しません。
操作の流れと等間隔Flipbookとの違いは、[CPU側の説明](cpu-particles.md)も参照してください。

Unity連携では、GPUの計算とカメラへの描画投入を分け、時間が進まないときも最後の状態を表示します。
Windows / Unity 7000.0.0a16 / D3D11のPlay Modeで、通常カメラによる表示・停止・再再生を確認しています。
Unity 7 alphaで同梱シェーダーを試す場合は、起動時に `-enable-builtin-rp-fallback` が必要です。

## カーネルを編集する

![型付きの演算パレット、値ノード、属性への書き込みを表示した Spawn カーネルグラフ](../images/editor/gpu-kernel.png)

画像は以前の英語 UI の例で、現在のサンプルではありません。

1. Spawn カーネルを開き、**Lifetime** の書き込み元を選びます。最初の試し方として、
   Float の定数を変更し、コンパイルします。これは粒子の寿命で、CPU 側のエフェクトの寿命ではありません。
2. 計算を追加するときは **GPU ノード** で型を選んで演算を追加し、互換性のある入力へ出力をつなぎます。
   ノードを選んで設定を確認します。ほかの演算や属性の書き込みに使われていない値は、粒子の状態を更新しません。
3. **属性出力** で、計算結果を更新したい属性に割り当てます。たとえば Update では
   Position と Velocity を読み、`Position + Velocity × deltaTime` を計算して Position に書きます。
   型の不一致、入力不足、フローの不正は **診断** で確認します。

グラフの線は出力ピンから入力ピンへドラッグしてつなぎます。入力に別の線をつなぐと、
元の接続は置き換わります。ノードを置くだけでは粒子の値は変わらないため、
計算結果を使うノードや **属性出力** までつながっているか確認してください。

<details markdown="1">
<summary>テキスト表示について</summary>

**型付き DSL** は **カーネルグラフ** と同じ内容をテキストで表示・編集するための画面です。
ノードによる制作には必要ありません。HLSL や汎用スクリプトではなく、制限された言語です。
**グラフ → テキスト** で生成し、**テキスト → IR を適用**で変更を反映します。
不正なテキストは下書きとして残り、最後の有効なグラフを置き換えません。
</details>

## コンパイル・出力・エンジン上での確認

**コンパイル** を実行し、診断を解消してから出力します。専用ワークスペースから移植可能な IR や
対応シェーダーソースを出力でき、シェーダーを出力する際は対応するメタデータも保持します。
**コンパイルや出力が成功しても GPU 上で実行したことにはなりません。**
対象エンジンでバインディングを解決し、バックエンドに必要なアセットを構築または取り込んだうえで、
粒子の動きと描画を確認します。シェーダーソースや旧形式の生バイトコードだけではエフェクト一式になりません。
エディターは GPU も CPU と同じ `.lfxp` パッケージに出力します。
単体コンバーターも同じコンパイラーで CPU・GPU・Fluid2D を出力します。取り込みには同じリリースの SDK を使ってください。
[ゲームエンジンとの連携](engine-integration.md)も参照してください。

セルの切り出し・コマの配置・適用の手順は [パーティクルのアニメーション](sprite-animation.md)を参照してください。

## 次に進む

- [エンジンに接続してエフェクトを再生する](production-workflow.md)。
- [表示されない・思った動きにならないときの確認](troubleshooting.md)。
- [標準ノードの働きを調べる](node-reference.md)。
