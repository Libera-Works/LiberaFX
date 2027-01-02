---
title: 自分のノードを作る
---

[ホーム](index.md) · [GPU で動かすパーティクル](gpu-particles.md) · [Particle](cpu-particles.md) · [シェーダー言語](shader-language.md) · [一括変換](batch-conversion.md)

# 自分のノードを作る

> **対象：** テクニカルアーティスト、プログラマー — LIBERA FX にないノードを足して、プロジェクトのみんなで使います。

**ノードパック** は、プロジェクト独自のノードを入れたフォルダーです。ノードの書き方は、必要なことに合わせて選びます。

| 書き方 | 使えるところ | 必要なもの |
|---|---|---|
| [数式](#own-gpu-nodes) | すべてのエンジンの Particle カード（GPU と [CPU](#own-nodes-cpu)）、Render Graph | テキストファイル |
| [何行かのテキスト](#own-node-files) | すべてのエンジンの CPU と GPU（使える場所は自分で指定） | ノードごとに 1 つのテキストファイル |
| [C# のコード](#own-code-nodes) | すべてのエンジンの GPU で動かす Particle カード | 自分でビルドし、実行を許可した DLL |
| [シェーダー関数](#own-shader-nodes) | Godot と Unity の GPU で動かす Particle カード | プロジェクトのシェーダー（変えるたびに書き出し直す） |

まず数式で試してください。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

* TOC
{:toc}

</details>

## サンプルを試す {#sample}

サンプルのプロジェクト `NodePack.Studio` には、ノードが 3 つ入ったパックがあります。**Pulse**（数式。CPU パーティクルでも使える）、**Glow**（Pulse を使う数式）、**Wobble**（シェーダー関数）です。

1. フォルダー `Samples/NodePack.Studio` を、自分の場所にコピーします。ダウンロードしたものでは `Editor` フォルダーの中にあります。macOS ではアプリの中の `Contents/MacOS` にあります。リポジトリでは一番上の階層にあります。
2. **設定 > プロジェクト > プロジェクトとフォルダー** でプロファイルを作ります。**プロジェクト専用ノード定義のディレクトリ** にコピーの `nodes` フォルダーを、**プロジェクト設定ファイル** にコピーの `project.lfxsettings` を指定します。
3. `effects/Pulse.lfxproj` を開き、[接続したエンジン](production-workflow.md)でプレビューします。上の列が GPU、下の列が CPU の Particle です。どちらも大きさに **Pulse** を使っているので、同じ見た目になります。
4. `nodes/fx/liberafx-node-pack.json` の **Pulse** の数式を変えて保存すると、両方の列が変わります。

`effects/Wobble.lfxproj` は、高さに **Wobble**、明るさに **Glow** を使います。[シェーダー関数を使うノード](#own-shader-nodes)の手順のあと、Godot と Unity で再生できます。

コマンドラインでは、コピーしたフォルダーで次のように実行します。

```
LiberaFxConverter batch effects out --nodes nodes --project project.lfxsettings
```

エンジンごとのパッケージ（たとえば `out/Pulse.godot.lfxp`）ができます。

## 数式で作るノード {#own-gpu-nodes}


組み込みのノードを組み合わせた短い数式で、ノードを作れます。プロジェクトのノードフォルダーの中にサブフォルダーを作り、`liberafx-node-pack.json` という名前のファイルを置きます。

```json
{
  "schemaVersion": 1,
  "id": "studio.nodes.fx",
  "version": "1.0.0",
  "operators": [
    { "id": "Pulse", "displayName": "Pulse", "typePolicy": "FloatUnary",
      "inputs": [{ "id": "time", "type": "Float" }],
      "graph": "0.5 + 0.5 * sin(time)" }
  ]
}
```

パックの id の最初の部分は、プロジェクトの owner（ここでは `studio`）です。**設定 > プロジェクト > ノードパック** で一度だけ決めます。

これで、GPU 向けのノード検索（**動かす場所** が **GPU** のときの Spawn・Update と、GPU の Render Graph）に出ます。**設定 > プロジェクト > ノードパック** には、フォルダーにあるパックがチェックボックス付きで並びます。チェックが付いているあいだ、そのパックが使われます。チェックを外すと、パックのノードは一覧に出なくなります。すでに使っているエフェクトでは、ノードは消えずに印が付き、もう一度チェックを付けるまで変換できません。間違いのあるパックには、その理由が出ます。この選択は[プロジェクト設定ファイル](editor-reference.md#servers-and-projects)に入るので、チームとコマンドラインも同じ選択に従います。

```json
"owner": "studio",
"nodePacksOff": ["studio.nodes.sky"]
```

数式の `time` はこのノード自身の入力で、エフェクトの時計ではありません。**Time** でも **Age** でも、好きな値をつなぎます。数式に使えるのは、自分の入力、数値、`+ - * /`、入力だけで結果が決まる GPU の関数、同じパックの別のノードです。入力は 5 つまでです。数式に間違いがあると、その行と場所に印を付けて知らせます。

パックの式を変えると、それを使うすべてのエフェクトが、次の変換から変わります。開いているプレビューはすぐに変わります。[ノードのファイル](#own-node-files)は違い、エディターの再起動が必要です。一部のエフェクトだけを変えたいときは、入力を足すか、別のノードを作ります。

コマンドラインでは `--nodes` と `--project` を付けます（[一括変換](batch-conversion.md)）。

## C# のコードで作るノード {#own-code-nodes}

くり返しや、パーティクルの属性、条件による組み立てなど、数式では書けないノードは、C# の DLL が組み込みのノードから組み立てられます。DLL が動くのはエフェクトの変換のときだけで、ゲームの中では動きません。そのため、どのエンジンでも使えます。

1. .NET 10 のクラスライブラリを作り、`LiberaFx.Nodes.Abstractions.dll` を参照します。このファイルは、エディターやコンバーターと同じフォルダーにあります。使えるのは .NET とこのファイルだけです。
2. どのコードがどのノードを作るかを、公開クラス 1 つに書きます：

```csharp
using LiberaFx.Nodes;

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry) => registry.Lower(new Ripple(), "Ripple");

    private sealed class Ripple : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes)
            {
                var sum = kernel.Constant(0);
                for (var wave = 1; wave <= 4; wave++)
                {
                    var scaled = kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave));
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", scaled));
                }
                kernel.Replace(node, sum);
            }
        }
    }
}
```

3. DLL をパックのフォルダーにコピーします。パックのファイルに DLL の名前を書き、`"graph"` の代わりに `"handler": true` と書きます：

```json
"assembly": "StudioNodes.dll",
"operators": [
  { "id": "Ripple", "typePolicy": "FloatUnary",
    "inputs": [{ "id": "x", "type": "Float" }], "handler": true }
]
```

**DLL は、あなたの権限で動くプログラムです。** LIBERA FX が勝手に動かすことはありません。**設定 > プロジェクト > ノードパック** で **… をこのコンピューターで実行することを許可する** にチェックを付け、ファイルが表示される確認に答えてください。それまで、DLL が必要なノードは一覧に出ず、変換もできません。同じパックの数式のノードは使えます。

- 許可は、このコンピューターのあなたのものです。プロジェクトには保存されないので、ほかの人のプロジェクトと一緒に許可が届くことはありません。
- 許可は、今のファイルの内容に対するものです。ファイルが変わると、自分でビルドし直したときも、もう一度確認します。前に許可した版の許可は残るので、2 つのプロジェクトで別々の版のパックを使えます。チェックを外すと、表示されている版の許可だけを取り消します。前の DLL がすでに動いていたときは、エディターを再起動すると新しい DLL が使えます。
- コマンドラインでは、パックと DLL の SHA-256 を指定します：`--trust-pack studio.nodes.fx=<sha256>`。指定がなければ DLL は動きません。DLL が必要なエフェクトのメッセージに、指定する文字列がそのまま出ます。エディターでの許可は、コマンドラインでは使われません。

DLL で作るノードは数式の中では使えません。持てるのは入力だけで、独自の設定項目は持てません。

### C# のコードのサンプル {#code-sample}

公開リポジトリのフォルダー [`Samples/NodePack.Studio.Handler`](https://github.com/Libera-Works/LiberaFX/tree/main/Samples/NodePack.Studio.Handler)（ダウンロードには入っていません）は、上の手順のとおりに作ったプロジェクトで、エフェクトも付いています。ノード **Ripple** は 4 つの波を足し合わせます。独立したパック `studio.nodes.code` なので、[サンプルのプロジェクト](#sample)はこれがなくても動きます。リポジトリのコピー、サンプルのプロジェクトのコピー、.NET 10 SDK を用意してください。

1. リポジトリのフォルダーでビルドします：`dotnet build Samples/NodePack.Studio.Handler -c Release`。その中の `bin/Release/net10.0` が、そのまま完成したパックになります。中身は `StudioNodes.dll` と `liberafx-node-pack.json` です。
2. この 2 つのファイルを、コピーしたプロジェクトの新しいフォルダー `nodes/code` に入れます。`effects/Ripple.lfxproj` は、コピーの `effects` フォルダーに入れます。
3. **設定 > プロジェクト > ノードパック** で **StudioNodes.dll をこのコンピューターで実行することを許可する** にチェックを付け、確認に答えます。
4. `effects/Ripple.lfxproj` を開き、接続したエンジンでプレビューします。一列に並んだパーティクルが、4 つの波を足した形に上下します。

コマンドラインでは、許可もコマンドに書きます。まず `--trust-pack` を付けずに実行してください。足す文字列が、ビルドした DLL の SHA-256 と一緒にメッセージに出ます。

```
LiberaFxConverter batch effects out --nodes nodes --project project.lfxsettings --trust-pack studio.nodes.code=<sha256>
```

## 何行かで書くノード {#own-node-files}

数式は 1 行です。値を 2 回使う、パーティクルの値を読むなど、何行か必要なノードは、パックの `nodes` フォルダーに置く**ノード定義ファイル**として書きます。LIBERA FX のノードと同じように、すべてのエンジンの CPU と GPU で使えます。次の例は、数値をなめらかに上限より下に抑えます。

```json
{
  "schemaVersion": 1,
  "typeId": "5b0d3a1e-8c5f-4f0e-9a53-2f4f5f2f6a10",
  "namespace": "studio.nodes.fx",
  "kind": "SoftLimit",
  "name": "Soft Limit",
  "group": "Studio",
  "portType": "Float",
  "portCategory": "Parameter",
  "places": { "default": "usable", "gpuRender": "usable", "gpuStage": "usable" },
  "inputPorts": [
    { "id": "number", "name": "Number" },
    { "id": "limit", "name": "Limit" }
  ],
  "parameters": [
    { "id": "number", "name": "Number", "type": "float", "defaultValue": 0 },
    { "id": "limit", "name": "Limit", "type": "float", "defaultValue": 1 }
  ],
  "content": [
    "Number : input Scalar",
    "Limit : input Scalar",
    "",
    "size = max(Limit, 0.000001)",
    "output Value = Number * size / (size + abs(Number))"
  ]
}
```

`liberafx-node-pack.json` の隣の `nodes/SoftLimit.json` に保存します。プロジェクトの中では、たとえば `nodes/fx/nodes/SoftLimit.json` です。

- `content` には、[エフェクトのテキスト形式](carina.md)で行を書きます。`Number : input Scalar` は、id が `number` の入力です。ここでは、入力と出力の名前を大文字で始めます。
- `namespace` にはパックの `id` を書きます。エフェクトはこの名前でノードを保存するので、パックがないときに、どのパックかを表示できます。
- `typeId` には、ほかのノードと重ならない UUID を書きます。`typeId` か名前が同じノードが 2 つあると、両方のファイルを示すエラーになります。`content` のあるノードと数式が同じ名前のときもエラーです。
- `places` には、ノードを使える場所を書きます。合わない場所は書かないでください。
- このファイルがあるパックでは、`operators` を省けます。ほかはこれまでのパックと同じです。チェックを外すと、このノードも使えなくなります。
- **ノードのファイルを変えたときは、エディターを再起動してください。** それまでは、エディターもプレビューも読み込んだときのノードを使い、エディターはファイル名の入ったメッセージを表示します。コマンドラインのコンバーターは、変えたファイルをすぐに読みます。
- プロジェクトのアーカイブにこのノードは入りません。アーカイブにパックの名前が出るので、パックのフォルダーをコピーしてください。

## 同じノードを CPU パーティクルで使う {#own-nodes-cpu}

パックのノードは、CPU での計算のしかたを書くまでは GPU 専用です。CPU パーティクル、Effect Graph、CPU の Render Graph に GPU 専用のノードを置くと、何を足せばよいかを書いたエラーになります。

**数式のノード**には `"cpu": "graph"` を足します。CPU でも同じ数式を計算し、値は GPU と同じです。ビルドはいりません。

```json
{ "id": "Pulse", "typePolicy": "FloatUnary",
  "inputs": [{ "id": "time", "type": "Float" }],
  "graph": "0.5 + 0.5 * sin(time)", "cpu": "graph" }
```

これで、Effect Graph、Spawn・Update（CPU と GPU）、Render Graph のノード検索に、パックの名前のグループで出ます。ポートは演算の入力と同じで、名前・型・初期値もそのままです。LIBERA FX がパックのファイルから毎回作るので、内容をそろえておく 2 つ目のファイルはありません。入力を足す、消す、名前を変えるときは、エディターを起動し直してください。

- エフェクトは、パックの `id` と演算の `id` でノードを保存します。使っているエフェクトがあるあいだは、この 2 つを変えないでください。
- 入力と結果は `Float`、`Float2`、`Float3`、`Float4` のどれかにします。ほかの型の数式は、GPU だけで使えます。
- `"cpu"` を書かない数式もノードになります。使えるのは GPU の Spawn・Update と GPU の Render Graph だけです。

**ノード定義ファイルを自分で書く**と、ノードの名前・ポート・説明を自分で決められます。ノードフォルダーに[ファイル](editor-reference.md#servers-and-projects)を置き（ポートは `Float`、`FloatX2`、`FloatX3`、`FloatX4`）、たとえば `Studio.Pulse` なら、パックに `"renderNodes": ["Studio.Pulse"]` と書きます。そのファイルが使われ、ノードは自動では作られません。エフェクトはファイルの `typeId` を保存するので、すでに使っているファイルは消さないでください。

**C# のコードで作るノードとシェーダー関数のノード**では、C++ 版を[カスタムノード](engine-integration.md)として書きます。

1. ノード定義ファイルを `"runtime"` 付きで書き、`"renderNodes"` にその名前を書きます。
2. その `typeId` を `"cpu"` に書きます：`"cpu": "5d1c2a40-…"`。
3. C++ のノードを、ほかのカスタムノードと同じようにゲームで登録します。2 つの版の結果をそろえるのは、書く人の役目です。

`"cpu": "graph"` の数式では、`random`、整数（`Int`、`UInt`）の計算、入力から来るノイズのシードは使えません。メッセージがその場所を示します。エディターでは C++ 版は動きません。そのノードのカードには**ゲームの C++ で動くノード**と出て、使っているエフェクトはエディターでは計測できません。そのエフェクトは、ノードを登録したエンジンのプロジェクトでプレビューしてください。

## シェーダー関数を使うノード（Godot と Unity） {#own-shader-nodes}

数式では足りないとき、自分でシェーダーに書いた関数をノードから呼べます。Godot と Unity の、**動かす場所** が **GPU** の Spawn と Update で使えます。[エンジンの違い](engine-differences.md)を見てください。数式で書けるものは数式で書いてください。どのエンジンでも動き、この手順もいりません。

1. パックのファイルで、`"graph"` の代わりに `"lsl": "StudioWobble"` と書きます。`typePolicy` は `FloatUnary` か `FloatBroadcast`、入力は `Float` を 1〜4 個です。
2. パックの `shaders` フォルダーの `.lsl` ファイルに関数を書きます：`float StudioWobble(float time, float speed) { ... }`。名前は、プロジェクトの owner から始めます（`studio` なら `Studio`）。関数は数値を受け取って数値を返すだけで、パーティクルやテクスチャは読めません。
3. プロジェクトのシェーダーを書き出します：`LiberaFxConverter shaders --project project.lfxsettings --nodes <フォルダー> --engine godot --outdir <Godot プロジェクトの中のフォルダー>`。Unity では `--engine unity --outdir <フォルダー>` とし、Unity プロジェクトの `Assets` の下の、`Resources` という名前のフォルダーを指定します。
4. Godot では、プロジェクト設定 `libera_fx/shaders/project_interpreter` に、できた `libera-interpreter.lfxshaders` を指定します。Unity は、できた 3 つのファイルを名前で見つけます：`LiberaProjectGpuParticle.compute`、`LiberaProjectGpuParticleD3D12.compute`（同じシェーダーの Direct3D 12 用）、`LiberaProjectShaders.bytes`。3 つとも残してください。書き出したゲームには、必要なものだけが入ります。

**Unity で、関数を変えたあとのコンパイルにかかる時間**は、プロジェクトのグラフィックス API で変わります。待つのは、変えたあと最初に GPU のエフェクトを再生するときです。手元の PC では次のとおりです。

| グラフィックス API | 時間 |
|---|---|
| Direct3D 12 | 約 3 秒 |
| Direct3D 11 | 3〜4 分 |
| Vulkan | 9〜11 分 |

Direct3D 12 では、このシェーダーに Unity の新しいコンパイラー（DXC）を使います。パーティクルの結果は、丸め誤差を除いて同じです。グラフィックス API は **Project Settings > Player > Other Settings > Graphics APIs for Windows** で決まります。複数の API 向けにゲームをビルドすると、それぞれの時間がかかります。変わっていないファイルは書き直さないので、そのときはコンパイルも起きません。**Godot では、最初の GPU エフェクトを再生するときの約 5 秒です。** 自分の関数がないときと同じです。カーブなどをいろいろ試すあいだは、数式のほうが早く済みます。数式を変えても、シェーダーのコンパイルは起きません。

**関数の間違い**は、Windows（x64）では、エンジンに渡す前に見つけられます。それには Microsoft のシェーダーコンパイラー（DXC）が必要です。LIBERA FX には入っていません。**設定 > プロジェクト > ノードパック**の**コンパイラーを入手…**を選ぶと、ダウンロード元、サイズ、ライセンスのファイル、保存先（ユーザーデータのフォルダー）が表示されます。**ダウンロード**を選ぶとダウンロードします（32.5 MB）。インターネットにつながらないコンピューターでは、別のコンピューターでダウンロードしたファイルを選べます。同じページの**コンパイラーを削除**で削除できます。

コンパイラーがあると、そのページのパックのカードと、手順 3 のコマンドに、関数とファイルの名前と行が出ます。間違いがあるとき、コマンドは何も書き出しません。確認のためにコンパイルするのは関数だけなので、約 0.1 秒で済みます。コンパイラーがないときは確認せず、ページとコマンドにそのことを表示します。コマンドはいつもどおり書き出します。コンバーターが何かをダウンロードすることはありません。Godot のコンパイラーは別のものなので、確認を通った関数がエラーになることもあります。

エンジンで関数がコンパイルできないときは、パックのファイル名と行の付いたエラーが 1 つ出ます。そのパックの関数を使うエフェクトは再生されず、ほかのエフェクトは再生されます。LIBERA FX のプラグインを更新したあとは、手順 3 をやり直すように求めるエラーが出ることがあります。

関数はエフェクトではなく、ゲームのシェーダーに入っています。パックを変えたあとにすることは、次のとおりです。

| パックで変えたもの | 今あるエフェクト | すること |
|---|---|---|
| 関数の中身 | 新しい中身で再生される | シェーダーを書き出し直す（手順 3） |
| パックの別のノード | 今までどおり再生される | シェーダーを書き出し直す |
| ノードの入力（追加、削除、名前、順番）や `typePolicy` | 再生されず、メッセージにノードの名前が出る | シェーダーを書き出し直し、そのノードを使うエフェクトも書き出し直す |
| ノードの削除や名前の変更 | 再生されず、メッセージにノードの名前が出る | そのノードを使うエフェクトを直す |

書き出したあとに中身が変わった関数でエフェクトが再生されると、エンジンのログに、パックごとに 1 行、両方のバージョンが出ます。警告ではありません。エフェクトの統計（Godot は `get_statistics()` の `node_packs`、Unity は `Statistics` の `NodePacks`）には、使っているパックが並び、変わったものに印が付きます。この行を消したいときは、エフェクトを書き出し直します。パックを変えたら `version` も上げてください。LIBERA FX はバージョンを比べませんが、メッセージに出ます。
