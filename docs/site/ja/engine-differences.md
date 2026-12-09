---
title: エンジンごとの違い
---

[ドキュメントのトップ](index.md) · [SDK・ランタイムの詳細](engine-integration.md)

# エンジンごとの違い

**この表に載っている項目を除き**、どの機能も Unreal Engine・Unity・Godot で同じように動きます。
ここに載っていない機能は、3 つのエンジンすべてで対応・確認済みです。

| 機能 | Unreal | Unity | Godot |
| --- | :---: | :---: | :---: |
| [品質による分岐](signals-and-lifecycle.md) | ✓ | ✓ | ✗ |
| [インスタンス別ゲーム I/O](game-io.md#talk-to-one-spawned-instance) | ✓ | ✓ | ? |
| [カメラごとの向き](render-graph.md#engine-support)（GPU レンダラー、複数カメラの同時描画） | ✓ | ✓ | △ |
| [Scene Depth](fields.md#collide-with-the-scene-scene-depth) | ✓ | ? | ✓ |
| [Fluid 2D](fluid-2d.md) の面と [Fluid 3D](fluid-3d.md) のボリューム：トーンマッピングと並べ替え | △ | ✓ | ✓ |
| [Metaball Renderer](render-graph.md#metaball-contract)（CPU・Direct・GPU） | ? | ? | ? |
| Godot の Compatibility レンダラーでの GPU パーティクル・流体・Scene Depth | — | — | ✗ |

✓ 対応 · ✗ 未対応 · ? 実装済み・未検証 · △ 制限付きで動作

## 補足

* **品質による分岐（Godot）：** Godot のアダプターが品質レベルを渡さないため、分岐を決められません。
* **インスタンス別ゲーム I/O（Godot）：** 呼び出しはありますが、専用のテストはまだありません。
* **カメラごとの向き（Godot）：** すべてのレンダラーがビューポートのアクティブなカメラを向きます。CPU レンダラーはどのエンジンでも 1 台のカメラを向きます。
* **Scene Depth（Unity）：** ビルトインのレンダーパイプラインで確認済みです。URP はまだ確認していません。
* **流体（Unreal）：** Fluid 2D の面と Fluid 3D のボリュームはトーンマッピングの後に描きます。2D の面はシーンの物体の後ろに隠れず、ほかの半透明物とも並べ替えられません。Unity と Godot は 2D の面をシーンのメッシュとして描きます。3D のボリュームは、どのエンジンでも物体の後ろに隠れません。
* **Metaball Renderer（全エンジン）：** C++ Core（`LbMetaballMesher`）および Shader SDK（`GpuMetaball`）の DXC コンパイルは確認済みですが、Unreal・Unity・Godot 実機でのビルドと描画確認はまだ実行していません。
* **Compatibility レンダラー（Godot）：** Forward+ か Mobile を使ってください。Compatibility やヘッドレス実行では GPU パーティクルと流体が拒否され、Scene Depth も取り込めません。

## 同じ機能で、呼び方が違うもの

次の項目は機能の不足ではありません。エンジンごとのやり方で同じことができます。

* **スクリプトアクション**（`action.` で始まる出力 Signal でゲームのコードを動かす）：Unity は `BindScriptAction`、Godot は `bind_script_action`。Unreal では Blueprint のイベント **On Game Io Event** で出力 Signal を受け、そこで入力プロパティを設定します。[ゲーム I/O](game-io.md) を参照してください。
* **Godot の Direct Draw** では、メッシュとテクスチャを `set_mesh_binding` / `set_texture_binding` で割り当てます。[Direct Draw](direct-draw.md) を参照してください。
