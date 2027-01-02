---
title: Godot の Compatibility レンダラーで再生できるもの
---

# Godot の Compatibility レンダラーで再生できるもの

Forward+ と Mobile では、どのエフェクトも再生できます（Mobile のデカールは、1 つのメッシュに 8 枚まで）。**Compatibility** は OpenGL で描画し、コンピュートシェーダーがないため、エフェクトの一部が動きません。

| エフェクトの部分 | Compatibility では |
| --- | --- |
| CPU パーティクル：スプライト、リボン、モデル、メタボール、ライト | 再生します |
| CPU パーティクルと Direct Draw のデカール | 再生します。[1 つのメッシュに 8 枚まで](decal-renderer.md#eight-decals)、1 つの画面に 64 枚までです。8 枚の上限は Mobile にもあります |
| Procedural Model と Procedural Material | 再生します |
| ファイルのある Procedural Texture（インポートが作ったもの、または自分で差し替えたもの） | 再生します |
| ファイルのない Procedural Texture | 出しません。マテリアルは代わりに[完全に透明な黒](procedural-resources.md#no-picture)を読み、ほかの部分は再生します |
| GPU パーティクル | 出しません。ほかの部分は再生します |
| Fluid 2D・Fluid 3D と、そのテクスチャを映す描画 | 出しません。ほかの部分は再生します |
| ポストプロセス（フラッシュ、ビネット、色、ブラー）とディストーション | 出しません。警告も出ません。ほかの部分は再生します |
| Scene Depth | 取り込めません |
| ポストプロセス | 出しません。ほかの部分は再生します |
| 自分のマテリアルでの[露出の打ち消し](procedural-resources.md#exposure-compensation)（`exposure.gdshaderinc`） | 何も変えません。ここではカメラの露出が `EMISSION` にかかりません |

## 色

エフェクトの色は、Godot のどのレンダラーでも同じです。Compatibility で違うのは次の 2 つです。

* **透明な描画の重なり：** Compatibility は、半透明と加算のピクセルを sRGB の値で混ぜます。Forward+ と Mobile はリニアの光で混ぜます。そのため、半透明のふちや重なった光は、見え方が少し変わります。レンダラーの仕組みによるものです。
* **自分で書いたシェーダー：** エフェクトの色はリニアの光です。しかし Compatibility では、`ALBEDO` と `EMISSION` が sRGB の値を受け取り、`source_color` のテクスチャも sRGB の値を返します。変換しないと、エフェクトが暗く見えます。次の 2 つの関数が変換します。Forward+ と Mobile では何も変えません。

```glsl
shader_type spatial;
render_mode unshaded;
#include "res://addons/liberafx/shaders/libera_color.gdshaderinc"
#include "res://addons/liberafx/shaders/libera_sprite.gdshaderinc"
uniform sampler2D Texture : source_color;
void vertex() { LIBERA_SPRITE_VERTEX }
void fragment() {
    vec4 c = LiberaFlipbookSample(Texture, UV);
    c = vec4(LiberaLinear(c.rgb), c.a) * LiberaColor(); // テクスチャをリニアの光にして、エフェクトの色を掛ける
    ALBEDO = LiberaOutput(c.rgb);                       // 最後に一度だけ変換する
    ALPHA = c.a;
}
```

`StandardMaterial3D` のような、シェーダーを書かないマテリアルは、頂点カラーをそのまま使います。頂点カラーをアルベドにした `StandardMaterial3D` を CPU メタボールに付けると、Compatibility では暗く見えます。組み込みの見た目を使うか、`LiberaOutput(COLOR.rgb)` と書いたシェーダーを使ってください。

## Procedural Texture

インポートは、時間で変わらない Procedural Texture ごとにファイルを作り（[エフェクトのテクスチャ](engine-integration.md#texture-assets)を参照）、エフェクトはそのファイルで再生します。Compatibility では、インポートが絵を CPU で描きます。Forward+ や Mobile で GPU が描く絵と同じものです。プロジェクトのレンダラーを変えても、ファイルはそのまま使えます。

次の場合はファイルがないため、Compatibility ではエフェクトを[絵なしで](procedural-resources.md#no-picture)再生します。

* エフェクトのプロジェクトを LIBERA FX のエディターで一度も保存していない：保存して、もう一度エクスポートしてください。
* ビルドマシンなど、ウィンドウなしでインポートした：エディターで一度インポートし、できたファイルをコミットしてください。
* インポート設定かプロジェクト設定で **Inside the effect** を選んでいる。
* ファイルを削除した：**Missing Files** を *Make again* にしてください。

時間で変わるテクスチャにはファイルがありません。多くの炎のように、それを使うエフェクトをすべて見せるには、Forward+ か Mobile を使ってください。

## 警告

* **インポート時**（プロジェクトが Compatibility のとき）：そのエフェクトで再生できない部分を、テクスチャの名前とともに知らせます。
* **ゲーム中**（エフェクトごとに 1 回）：GPU パーティクルか流体を出さなかったことを知らせます。Procedural Texture を出さなかったことは、カードごとに 1 回知らせます。

プロジェクトのレンダラーを変えても、エフェクトは自動では再インポートされません。変更後にインポート時の警告を見るには、エフェクトを選び、インポートドックの **再インポート** を押してください。ほかに、次の 2 つに注意してください。

* **以前のバージョンの LIBERA FX が Compatibility でインポートしたエフェクト**には、再インポートするまでテクスチャのファイルがありません。
* **エフェクトの `.assets.tres` ファイルを失い、さらにレンダラーも変えた場合**、次のインポートはすでにあるテクスチャのファイルを見分けられず、隣に 2 つ目を作ります。`.assets.tres` はエフェクトと一緒にコミットしてください。2 つできてしまったら、不要なほうを削除して再インポートしてください。
