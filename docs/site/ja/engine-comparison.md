---
title: Niagara との計測比較
---

[ホーム](index.md) · [接続からゲームでの再生まで](production-workflow.md) · [SDK・ランタイムの詳細](engine-integration.md)

# Niagara との計測比較（Unreal 5.9）

開発用の 1 台のマシン（Windows 11、タスクグラフのワーカースレッド 30 本）で、Unreal 5.9 のゲームを実際に動かして（`-game`、1280 × 720、VSync オフ）測った数字です。そのマシンでの実測にすぎず、保証ではありません。どの値も、4 秒のウォームアップのあと、定常状態の 300 フレームの平均で、単位は 1 フレームあたりの ms です。数字はエンジン自身のフレーム時間で、`stat unit` と同じくゲームスレッド・描画スレッド・GPU の 3 つです。空のシーンだけでゲーム 1.5〜1.6、描画 6.3〜6.5、GPU 5.1 ms かかり、下の表の値はこれを含みます。

<details class="page-toc" markdown="1">
<summary>このページの内容</summary>

- [比べたもの](#what)
- [噴水 1 つあたり粒 約 1 個](#one)
- [噴水 1 つあたり粒 約 1,000 個](#thousand)
- [数字からわかること](#reading)
- [自分で測る](#rerun)

</details>

## 比べたもの {#what}

噴水を N 個（N = 10、100、500）並べました。それぞれ、生きている粒が約 1 個または約 1,000 個のスプライトで、シミュレーションは CPU です。噴水は固定したカメラの前に格子状に並び、すべて画面に入っています。

- **Niagara：** N 個のシステム。エンジンに付いている Fountain テンプレートから作り、スプライトレンダラーと CPU シミュレーションのまま、生きている粒の数に合わせて Spawn Rate を変えました。使ったのはエンジンに付いている機能だけです。
- **LIBERA FX（N エフェクト）：** 付属のサンプル CpuFountain のエフェクト N 個を、共有シミュレーションで動かします。
- **LIBERA FX（1 エフェクト + 点渡し）：** 1 つのエフェクトで N 個の噴水をすべて描きます。Libera Point Source が N 個の噴水の位置を 1 つの共有の名前で公開し、エフェクトはその点から粒を出します（[Point Set](point-sets.md) の共有）。

LIBERA FX の 2 つの列は 2 回ずつ測りました。**前** は #256 の 2 つの変更をオフにした状態です（`libera.Threads.PrepareRender 0`、`libera.Threads.AsyncAdvance 0`）。各エフェクトの描画データを、ゲームスレッドで 1 つずつ読みます。**後** は既定の状態です。描画データはゲームのスレッドで読んで詰め、advance はタスクで動きます。

## 噴水 1 つあたり粒 約 1 個 {#one}

| N | 列 | 生きている粒 | ゲーム | 描画 | GPU |
| --- | --- | --- | --- | --- | --- |
| 10 | Niagara | 9 | 1.85 | 7.08 | 5.60 |
| 10 | LIBERA FX、N エフェクト（前 / 後） | 10 | 1.91 / 1.91 | 6.62 / 6.68 | 5.28 / 5.26 |
| 10 | LIBERA FX、1 エフェクト + 点渡し（前 / 後） | 10 | 1.83 / 1.74 | 6.48 / 6.53 | 5.08 / 5.21 |
| 100 | Niagara | 98 | 2.94 | 6.97 | 5.39 |
| 100 | LIBERA FX、N エフェクト（前 / 後） | 100 | 4.47 / 4.97 | 10.08 / 11.27 | 7.67 / 8.16 |
| 100 | LIBERA FX、1 エフェクト + 点渡し（前 / 後） | 100 | 1.79 / 1.92 | 6.52 / 6.86 | 5.21 / 5.30 |
| 500 | Niagara | 496 | 8.99 | 11.50 | 5.61 |
| 500 | LIBERA FX、N エフェクト（前 / 後） | 500 | 15.98 / 14.68 | 40.32 / 38.65 | 22.21 / 22.72 |
| 500 | LIBERA FX、1 エフェクト + 点渡し（前 / 後） | 500 | 1.97 / 1.97 | 6.69 / 6.77 | 5.36 / 5.36 |

## 噴水 1 つあたり粒 約 1,000 個 {#thousand}

| N | 列 | 生きている粒 | ゲーム | 描画 | GPU |
| --- | --- | --- | --- | --- | --- |
| 10 | Niagara | 10,007 | 1.92 | 7.15 | 5.63 |
| 10 | LIBERA FX、N エフェクト（前 / 後） | 10,011 / 10,010 | 2.08 / 2.11 | 6.93 / 7.01 | 5.50 / 5.51 |
| 10 | LIBERA FX、1 エフェクト + 点渡し（前 / 後） | 10,013 / 10,009 | 2.13 / 2.83 | 6.81 / 7.14 | 5.46 / 5.53 |
| 100 | Niagara | 99,977 | 3.77 | 7.81 | 6.05 |
| 100 | LIBERA FX、N エフェクト（前 / 後） | 100,192 / 100,265 | 8.48 / 7.28 | 14.49 / 17.21 | 8.56 / 9.60 |
| 100 | LIBERA FX、1 エフェクト + 点渡し（前 / 後） | 100,376 / 100,395 | 23.17 / 25.56 | 14.65 / 15.85 | 7.08 / 6.96 |
| 500 | Niagara | 499,975 | 12.87 | 16.80 | 10.12 |
| 500 | LIBERA FX、N エフェクト（前 / 後） | 509,651 / 507,158 | 48.82 / 33.19 | 75.23 / 74.80 | 42.52 / 39.28 |
| 500 | LIBERA FX、1 エフェクト + 点渡し | – | – | – | – |

500 × 1,000 の点渡しのエフェクト（1 つで容量 1,000,000 粒）は再生が始まらなかったので、数字はありません。

## 数字からわかること {#reading}

- **1 か所あたりの粒が少なく、場所が多いとき：** 1 エフェクト + 点渡しは、噴水 500 個まで空のシーンとほぼ同じコストです（500 個でゲーム 1.97、描画 6.77、GPU 5.36 ms）。Niagara の 500 システムはゲーム 8.99、描画 11.50 ms です。LIBERA FX を 500 個の別々のエフェクトで出すと、そのどちらよりもずっと重く、その多くは描画スレッドと GPU にかかります（描画 38.65、GPU 22.72 ms）。エフェクトごとに描画が 1 つあり、GPU スプライトの処理もそれぞれに走るためです。
- **#256 の受け渡し：** 粒 1,000 個の別々のエフェクト 500 個では、ゲームスレッドが 1 フレーム 48.82 から 33.19 ms になりました。100 個では 8.48 から 7.28 ms です。粒が少ないときは、受け渡しがもともとコストではなかったので変わりません。
- **大きなエフェクト 1 つ：** 粒 100,000 個のエフェクト 1 つは、ゲームスレッドで 1 フレーム 23〜26 ms かかります。シミュレーションも描画データの読み取りも 1 本のスレッドで動くためです。これを複数のスレッドに分けるのは今後の作業です。
- **Niagara にはまだ及ばないところ：** エフェクトが多いとき、LIBERA FX がいちばん負けているのは描画スレッドと GPU です。次に軽くするのは、エフェクトごとの描画です。

## 自分で測る {#rerun}

計測の仕組みは `Tools/Benchmarks/Unreal/LiberaEngineComparison` にあります（配布物には入りません）。Niagara で作ったものはリポジトリに入れていません。Niagara のシステムは、作業用のプロジェクトの中で、エンジン自身のテンプレートから作ります。

```powershell
# フィクスチャ（engine-fountain-sim-*、engine-fountain-points-*）
$env:LIBERAFX_DATA_ROOT = '<空のフォルダー>'
dotnet run --project Tests/CommentImageSmokeTests.csproj -c Release -- --engine-comparison-fixtures <新しいフォルダー>
# Niagara のシステムを作業用プロジェクトに作る（Rate = 生きている粒の数 / テンプレートの平均寿命 1.575 秒）
UnrealEditor-Cmd <project> -ExecCmds="Automation RunTests Benchmark.LiberaComparison.Niagara.CreateAssets; Quit" -unattended -RenderOffscreen -LiberaComparisonSpawnRates="333.33,3333.33" -LiberaComparisonDrawRates="0.635,635"
# 実際に動いているゲームで測る。<dir>/unreal-scaling.csv に書く
UnrealEditor <project> -game -windowed -ResX=1280 -ResY=720 -nosplash -unattended -ExecCmds="libera.Comparison.Scaling" -LiberaComparisonFixtures=<fixtures> -LiberaComparisonOutput=<dir>
```

オプション：`-LiberaScalingCounts=10,100,500`、`-LiberaScalingLive=1,1000`、`-LiberaScalingColumns=niagara,effects,points`、`-LiberaScalingWarmSeconds=4`、`-LiberaScalingFrames=300`。
