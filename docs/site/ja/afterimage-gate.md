---
title: 残像サンプルを読む
---

# 残像サンプルを読む

`Assets/Samples/AfterimageGate.lfxproj` を開き、紫のリングと、少し遅れて現れる水色の残像をたどります。
**Sequence・Delay・Spawnable Group・Time・Life Time**の役割を学ぶサンプルです。
パーティクルの編集が初めてなら、先に[最初の噴水](first-fountain.md)を試してください。

グラフを読むだけなら、エンジンは不要です。素材参照はUnreal向けなので、下の描画手順ではUnrealの専用プレビューを使います。

## 1. 2本のSignalをたどる

1. サンプルを開き、**ファイル → 名前を付けて保存** で自分用のコピーを保存します。**Effect Graph** のカードで **グラフを編集** を選びます。
2. **Ignite**（**開始時** ノード）を見つけ、そのSignalが入る **Sequence**（`Split the cue`）を確認します。
3. 一方の枝は、18個の部品でできた紫のリング `Violet gate` を生成します。もう一方は **Delay**（`Wait 0.55 seconds`）で待ってから、12本の水色の残像 `Cyan afterimages` を生成します。
4. それぞれのSpawnable Groupを開きます。**Time**はそのインスタンスが生まれた時刻から始まり、
   **Life Time**はインスタンスの寿命を決めます（リングは1.8秒、残像は1.05秒）。
   部品はどれも、Unreal標準のSphereを描く **Direct Draw** で、時間とともに移動・細くなります。

[![Afterimage Gateのグラフとタイムラインを表示したエディター](../../images/afterimage-gate-editor.png)](../../images/afterimage-gate-editor.png)

画像はエディターのグラフで、エンジンの描画結果ではありません。以前の画面で撮影しているため、
現在はルートのカードからグラフを開き、パネル名も異なります。

## 2. タイミングを変えて比べる

Delayの値だけを変更し、同じ範囲を再生します。最初の演出はそのままで、2つ目の合図が移動します。
**編集 → 元に戻す** で戻して違いを比べてください。見失ったノードは `Ctrl+P` で探せます。

## 3. Unrealで描画を確認する

[Unreal用SDK](production-workflow.md#unreal)を導入し、Unrealで **Window → LIBERA FX Preview** を開いて **Connect to Libera** を選びます。
LIBERA FX の再生バーで **FPS** を `60`、**プレビュー範囲** を `0`〜`144` にして再生・シークします。**54〜63フレーム**付近で2つの演出が重なります。
リングを正面から見られるようにカメラを調整してください。

部品は **Transform** ノードでワールド座標に置かれています。このサンプルは **親の行列**（Owner Matrix）を使っていないため、
どこで再生してもワールドの原点付近に出ます。アクターに付けるには、各配置に **親の行列** を掛けてください。

ライブプレビューはUnreal標準のSphereと専用マテリアルを使います。
通常の `.lfxp` 再生では、エンジン側で素材を割り当ててください。
プレビューが作る一時的なマテリアルは、Unrealアセットとして書き出されるものではありません。

自分の演出を組むには[グラフ制作の基本](authoring.md)、ゲームへ持ち込むには[接続からゲームでの再生まで](production-workflow.md)へ進みます。
