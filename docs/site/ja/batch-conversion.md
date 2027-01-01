---
title: 一括コンバーターとビルド自動化
---

# 一括コンバーターとビルド自動化

> **対象：** ビルドエンジニア・テクニカルアーティスト向け — GUI なしで `.lfxproj` を `.lfxp` へ一括変換し、CI やゲームビルドに組み込みます。

配布物の **Converter** フォルダーを使い、LIBERA FX の GUI を起動せず変換できます。
出力するのはエフェクトのパッケージで、Unity／Unreal／Godot のインポート・
割り当て・ゲームビルドは別工程です。[制作フロー](production-workflow.md)も参照してください。

コンバーターはエディターの **VFX を書き出す...** と同じパッケージのコンパイラーを使うため、
エディターで書き出せるものはすべて変換できます。Spawnable Group とネストしたスコープ、
CPU／GPU パーティクル、Fluid 2D・Fluid 3D、World Field や Topology のグラフ、
Procedural のリソース、レンダラーが対象です。コンバーターとエンジン SDK は同じビルドを使ってください。
エディターと同じく、対象エンジンごとにパッケージを書き出します（`Spark.unreal.lfxp`・`Spark.unity.lfxp`・
`Spark.godot.lfxp`）。各エンジン用に設定したエンジンアセットが入ります（[エンジンごとのリソース](production-workflow.md#engine-resources)）。
エディターもコンバーターも、パッケージを書き出す前にランタイムで一度読み込みます。ランタイムが受け付けない
パッケージは書き出さず、エフェクト名を付けて知らせます。前からあるファイルはそのまま残ります。ネイティブの
LIBERA FX ライブラリがない環境では、この確認をせずに書き出し、そのことを一度だけ知らせます（形状や Point Set を
使うエフェクトは、変換そのものにこのライブラリが要ります）。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## 単体変換とフォルダー一括変換

![一括コンバーターの流れ：.lfxproj → LiberaFxConverter（CLI）→ エンジン別の .lfxp パッケージ](../images/diagrams/batch-conversion-cli.png)

以下は Windows PowerShell で、配布物の `Converter` フォルダーから実行する例です。
コンバーターと SDK は同じビルドを使います。

```powershell
.\LiberaFxConverter.exe --help
.\LiberaFxConverter.exe convert "C:\FX\Source\Spark.lfxproj" "C:\FX\Build\Spark.lfxp"
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\FX\Build"
```

出力名はベース名として扱います。`Spark.lfxp` を指定すると、文書の対象エンジンごとに `Spark.<エンジン>.lfxp` を
同じ場所へ書き出します。`batch` は入力以下の `.lfxproj` を再帰的に探し（ジャンクションやシンボリックリンクはたどりません）、
相対階層を維持します。たとえば Unreal と Godot が対象の文書なら次のとおりです。

```text
C:\FX\Source\Combat\Hit.lfxproj
    → C:\FX\Build\Combat\Hit.unreal.lfxp
    → C:\FX\Build\Combat\Hit.godot.lfxp
```

ソース文書・ライブラリは書き換えません。出力が既にある場合は失敗し、
明示的な `--force` で上書きを許可します。
ファイル単位では一時ファイル経由で置換しますが、**一括処理全体がトランザクションではありません**。
途中で失敗しても、ほかの変換成功済みファイルが残ることがあります。

## テキスト一覧から変換する

```powershell
.\LiberaFxConverter.exe batch --list "C:\FX\effects.txt" "C:\FX\Build"
```

一覧には1行に1つの`.lfxproj`を書きます。相対パスは一覧ファイルの場所が基準です。
空行と`#`から始まるコメントは無視します。

```text
# effects.txt
Source/Radial.lfxproj
Source/Fountain.lfxproj
Source/Curl.lfxproj
```

既定では入力のファイル名を`.lfxp`へ変えて出力します。出力名を指定する場合は、
入力パスの後にTABと相対出力パス（例：`Particles/Fountain.lfxp`）を追加します。
`batch-list <一覧> <出力フォルダー>`でも同じ動作になります。
出力先の重複やフォルダー外へのパスは変換開始前に拒否します。
個別ファイルの失敗後も残りを処理し、1件でも失敗すれば終了コードは0以外になります。
既存出力の上書きには`--force`が必要です。

## 共有 Group とプロジェクト固有 Node

標準モジュール（Normalize Age、Initialize Particle など、LIBERA FX に付属するもの）は、
オプションなしで常に見つかります。`--groups` のフォルダーに標準モジュールと同じ ID の Group がある場合、
内容が同じなら受け付け、違えば失敗します。

無人ビルドはエディターで選択中のプロジェクト設定を暗黙には参照しません。
必要なライブラリを明示します。

```powershell
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\FX\Build" `
    --groups "C:\FX\Libraries\Shared" `
    --groups "C:\FX\Libraries\Project" `
    --nodes "C:\FX\NodeDefinitions" `
    --force
```

| オプション | 動作 |
| --- | --- |
| `--groups <directory>` | 複数指定可。参照 Group を指定ライブラリの最新版へ解決します。不足・競合は保存済みコピーへ黙って戻さず失敗します。 |
| `--embedded-groups` | 保存された埋め込みリビジョンへ意図的に固定します。再現ビルド用の選択であり、エラー時の自動代替ではありません。 |
| `--nodes <directory>` | 複数指定可。プロジェクト固有の JSON 定義を読み込み、不正定義は拒否します。未実装の native Node やエンジン登録コードを作る機能ではありません。 |
| `--project <file>` | プロジェクト設定ファイル（`project.lfxsettings`）。指定すると、このプロジェクトのエディターが作るものと同じパッケージになります。共有の Point Set 名、レンダーターゲットのスロット、品質レベルと LOD プリセット、Global Game I/O、[Sin や Pow などの精度](scalar-math-nodes.md#precision)、`--nodes` のフォルダーにあるノードパックのうちプロジェクトで使うもの（[自分のノード](node-packs.md#own-gpu-nodes)）を、ここから読みます。対象 Renderer も調べます。指定しないと、新しいプロジェクトの初期設定で変換し、共有の Point Set 名を読むエフェクトはエラーになります。`bake` でも使えます。Group ライブラリのフォルダーはこのファイルに入っていないので、`--groups` で指定します。 |
| `--target-renderers <id,id>` | ゲームで使う可能性のある[レンダラー](engine-differences.md#check-renderers)です（例：`Godot/compatibility,Unity/urp`）。`--project` のファイルにある一覧の代わりに使います。エフェクト全体は描けないレンダラーごとに `warning: <入力>: …` の行が出て、描かれないノードの数と、エフェクトが再生を始めるかどうかがわかります。エフェクトはそのまま変換し、終了コードは 0 のままです。知らない id なら止まり、使える id を表示します。 |
| `--trust-pack <パックの id>=<sha256>` | 複数指定可。ノードパックの DLL を、内容の SHA-256 が一致するときだけ実行します（[C# のコードで作るノード](node-packs.md#own-code-nodes)）。DLL はプログラムです。指定がなければ動かず、内容が違うときはコマンドが止まります。 |
| `--force` | 既存出力の上書き許可。古い不要ファイルの削除・差分ビルドをする機能ではありません。 |

`warning: <input>: Material '<名前>': …` という行は、マテリアルの処理の 4 分の 1 以上が、同じ値の計算のやり直しであることを示します。
シェーダーが同時に覚えられる数より多くの値を、その絵が必要とするためです。どのノードをテクスチャにすると最も効果的かも表示します。
エディターでは、同じ内容が絵の横に表示されます。エフェクトの変換は、そのまま行われます。

再現性が必要なビルドでは、コンバーター・SDK・プロジェクト・Group／Node ライブラリの
リビジョンを固定してください。「最新版」は**その変換時に渡したライブラリ内の最新版**です。
リリースでは入力をスナップショット化し、デスクトップで開いている設定に依存させません。

## ゲームビルドへ組み込む

1. 固定した編集元を取得し、ソースとは別の新しい staging フォルダーを用意します。
2. 必要な Group／Node オプションを渡して `batch` を実行します。
3. **終了コードが0以外ならビルドを止めます。** 部分成功した staging や前回の古い成果物を配布しません。
4. 成功したパッケージをエンジンへ配置し、通常のインポート／再インポートとリソース検証後、cook／build／export します。
5. デスクトップエディターを起動せず、読込と実画面を確認します。

```powershell
.\LiberaFxConverter.exe batch "C:\FX\Source" "C:\BuildStaging\FX" `
    --groups "C:\FX\Libraries\Shared" --force
if ($LASTEXITCODE -ne 0) {
    throw "Effect conversion failed; do not publish these outputs."
}
```

終了コードは**0＝すべて成功、1＝変換・入出力失敗、2＝コマンド指定不正**です。
入力フォルダーが無い、入力が0件、一覧が空の場合も失敗します。Unity AssetDatabase・Unreal commandlet・Godot importer を
代行する CLI ではないため、エンジン側のビルドツールは変換後に実行します。
新しい staging を使うことで、削除・改名済みエフェクトの古い出力が残る事故も防げます。

## 以前の版のファイルを今の形にする {#upgrade}

`upgrade` は、最初の正式リリースより後の版のための命令です。以前の版のファイルを、新しい版の形で書き直します。それまでファイルの形は 1 つなので、変えるものはありません。
[以前のプレビュー版](troubleshooting.md#earlier-previews)のファイルは、読めないファイルとして名前を出します。先にコミットするかコピーを取り、ほかの人が触っていない時に変換してください。以前の版の LIBERA FX では、新しいファイルを開けません。

```powershell
.\LiberaFxConverter.exe upgrade "C:\FX\Source" --check
.\LiberaFxConverter.exe upgrade "C:\FX\Source" --report "C:\FX\upgrade.json"
```

- ファイル 1 つか、フォルダー（下のフォルダーも全部）を渡します。プロジェクト、モジュール（`.lfxgroup`）、Point Set と Sprite Animation の
  ライブラリが対象です。
- 変換したファイルの隣に、元のファイルが `<名前>.v1.lfxproj~` として残ります。
- `--check` は何も書かず、変わるファイルを知らせます。`--report` は、全部のファイルの結果を JSON に書きます。
- 全部が今の形なら 0 で終わります。読めないファイルや、新しい版のファイルがある時は 1 です。

## エフェクトが何になるかを見る {#inspect}

`inspect --pyxis` は、エフェクトのプログラムを [Pyxis](glossary.md) として表示します。Pyxis は、コンバーターがパッケージを書く前に、グラフから作る命令の列です。

```powershell
.\LiberaFxConverter.exe inspect "C:\FX\Source\Spark.lfxproj" --pyxis --engine unity --output "C:\FX\Spark.txt"
```

```text
CPU Fountain/spawn: 30 instructions
  # ReadsAttribute: Seed
  # WritesAttribute: Color, Lifetime, Position, Size, Velocity
  v16 = Constant Float 21                      ; Fountain/spawn/deterministicRandomDirection
  v18 = CallParameter Float3 RandomInSphere v7, v16, v17  ; Fountain/spawn/deterministicRandomDirection
```

- `#` の行は、プログラムが外と読み書きするものです。パーティクルの Attribute、エンジンが渡す数値（`Uniform`）、Field、Point Set、テクスチャがあります。
- ほかの行は、1 行が 1 つの命令です。値の名前、すること、型、読む値が並びます。`;` の後ろは、その命令の元になったエフェクトの行です。かっこに入った名前は、コンバーターが足した処理です。
- `--engine` でエンジンを選びます。付けない時は、プロジェクトの最初のターゲットエンジンです。`--output` を付けない時は、コンソールに表示します。
- パッケージは書きません。読むための表示なので、形は版ごとに変わることがあります。

`inspect --vela` は、GPU Particle の Spawn と Update を、LIBERA FX のシェーダー言語 [Vela](glossary.md) の文で表示します。

```text
GPU Update update: 34 statements
    float3 v25 = LiberaGpuCurlNoise(v21, v22, v23, v24); // (update00030)
```

- 1 つの命令が 1 つの文になり、順番も同じです。横に、元になったエフェクトの行が付きます。まだ Vela で書けないプログラムは、待っている処理の名前と一緒に表示します。
- `--shaders <フォルダー>` を付けると、そのプログラムごとに、`--engine` で選んだエンジン用のシェーダー全体を書き出します。隣に、製品に入っているインタープリターも書きます。
  読むためと測るためのファイルです。エンジンは読み込まず、エフェクトの再生は今までと同じです。

## Field・SDF・Flow Map・Point Set を CLI でベイクする

エディターを開かずに、CLI の `bake` コマンドで `.lfxbake` や Flow Map 用 PNG を書き出せます。

```powershell
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Field.lfxbake" --field "FieldName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Sdf.lfxbake" --sdf "SdfFieldName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Flow.png" --flow-map "FlowMapName"
.\LiberaFxConverter.exe bake "C:\FX\Effect.lfxproj" "C:\FX\Baked\Points.lfxbake" --point-set "PointSetName"
```

## マテリアルパラメーターのファイルを書き出す {#material-parameters}

プロジェクトは、自分のマテリアルパラメーターに名前を付けられます（最大 32 個、1 つにつき Float 4 つ）。
一覧と、プロジェクトの `owner`（オーナー名）は、プロジェクト設定ファイル（`project.lfxsettings`）に入っています。
`parameters` コマンドは、その名前にチャンネル番号と既定値を結び付けるシェーダーファイルを、エンジンごとに書き出します。

| オプション | 意味 |
|---|---|
| `--project <file>` | プロジェクト設定ファイル。 |
| `--plugin unreal\|unity\|godot` | 対象のエンジンプラグイン。`<owner>.ush`、`<owner>.hlsl`、`<owner>.gdshaderinc` のどれかを書き出します。 |
| `--outdir <directory>` | 出力先のフォルダー。このフォルダーの外には何も書きません。 |
| `--verify` | 何も書かず、ファイルが無いか古いときに失敗します。 |

書き出したファイルをコミットし、CI で確認します。

```powershell
.\LiberaFxConverter.exe parameters --project "C:\FX\project.lfxsettings" `
    --plugin unity --outdir "C:\Game\Assets\Shaders\LiberaParameters" --verify
if ($LASTEXITCODE -ne 0) {
    throw "The material parameter files are out of date."
}
```

終了コードは、**0＝書き出した、または最新だった、1＝`--verify` で古いファイルが見つかった、または処理に失敗した、2＝オプションの誤り**です。
同じ一覧からは、いつも同じ内容のファイルができます。最新のファイルは書き直しません。
このコマンドが書いたものではない同名のファイルがあるときは、そのまま残して失敗します。

一覧は増えるだけです。並び順がそのまま番号なので、パラメーターは削除せず「引退」にし、そのチャンネルは二度と使いません。
スプライトレンダラーとモデルレンダラーは、このチャンネルへパーティクルごとの値を渡します。名前の付け方、エフェクトからの渡し方、各エンジンでの読み方は、[Material Parameters](material-parameters.md)にあります。

## グローバルの名前をゲームのコードとして書き出す {#globals}

プロジェクトの[グローバルゲーム I/O](game-io.md#global-game-io) は、プロジェクト設定ファイルにある名前の一覧です。
`globals` コマンドはそれをコードとして書き出します。項目ごとの ID と、入力ごとに値の型に合った関数が入ります。

| オプション | 意味 |
|---|---|
| `--project <file>` | プロジェクト設定ファイル。 |
| `--plugin unreal\|unity\|godot\|c` | 対象。`LiberaGlobals.generated.h`、`LiberaGlobals.cs`、`libera_globals.gd`、C ABI 用の `libera_globals.h` のどれかを書き出します。 |
| `--outdir <directory>` | 出力先のフォルダー。このフォルダーの外には何も書きません。 |
| `--verify` | 何も書かず、ファイルが無いか古いときに失敗します。 |

入力 `WindDirection` からは `SetWindDirection`、Signal の `Lightning` からは `SendLightning` ができます。GDScript の関数は `set_wind_direction` と `send_lightning` です。出力は `Outputs` の下に入ります。
GDScript の ID は `ID_` で始まります。名前を変えると古い名前はなくなるので、まだ使っている C++ と C# のコードはコンパイルできません。

呼び出し方と、エンジンごとの一覧の置き場所は[ゲームでグローバルを使う](game-io.md#globals-in-the-game)にあります。独自エンジンでは、`LiberaFxConverter globals-list --project <ファイル> --output <ファイル> [--verify]` が、ゲームの読むバイナリーの一覧を書き出します。

終了コードは、**0＝書き出した、または最新だった、1＝`--verify` で古いファイルが見つかった、または処理に失敗した、2＝オプションの誤り**です。
手で書いた項目などに `id` がないと失敗します。エディターで一覧を一度保存すると `id` が付きます。最新のファイルは書き直しません。

## Resource Identity の診断用マニフェスト

エンジンごとに設定したアセットは、上の通常の `convert`・`batch` で書き出されます。
診断用に、1 つのエンジンプロジェクト向けの対応表マニフェスト（`.lfxrm`）も出力でき、これは**単体の `convert` のみ**です。

```powershell
.\LiberaFxConverter.exe convert "C:\FX\Mapped.lfxproj" "C:\FX\Build\Mapped.lfxrm" `
    --binding-snapshot "C:\FX\Bindings\snapshot.json" `
    --target-engine Unity --target-project "11111111-2222-4333-8444-555555555555"
```

例の GUID は実際のエンジンプロジェクトの永続 ID に置き換えます。
必要な場合のみ `--resource-map <file>` を追加し、文書内の対応付けと一致させます。
snapshot はそのプロジェクトのリソース・プロパティの厳密な照会結果を呼び出し側が明示するものです。
**ライブ確認ではなく**、名前から推測した対応表でもありません。

`.lfxrm` は対応付け・診断・コンパイル済みデータを含みますが、
エンジン用エフェクトとしてインポートできません。
`batch` にこの出力オプションを渡すこともできません。
[ID と snapshot の仕様](https://github.com/Libera-Works/LiberaFX/blob/main/docs/resource-identity.txt)を参照してください。

## ソースから使う場合

リポジトリのルートからは、同じ変換を次のように実行できます。

```powershell
dotnet run --project Converter\Cli -- batch "C:\FX\Source" "C:\FX\Build" --embedded-groups
```

こちらはリポジトリ所定の .NET SDK とビルド環境が必要です。
配布版コンバーターでは GUI 起動や `dotnet run` は不要です。
ソースからのビルドには、共通のシェーダーモジュールからエンジン用シェーダーを作り直す
開発者向けの `shaders` コマンドもありますが、エフェクト制作では使いません。
