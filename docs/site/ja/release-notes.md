---
title: リリースノート
---

# リリースノート

バージョンを選ぶと、変更内容・更新方法・確認済みの環境を読めます。
リリースごとに専用ページを残します。エディター・コンバーター・SDKは同じ版へ更新してください。

| バージョン | 公開日 | 主な変更 |
| --- | --- | --- |
| [2026.12.613 Preview](releases/2026.12.613.md) | 2026-12-29 | 光になるパーティクル、CPU パーティクルに追いついた GPU パーティクル、新しいノイズとタイルの絵、頂点アニメーション、新しい水と光を受ける煙、文字と点のファイル、ゲームからの操作の統一、アニメーションやカットシーンの中のエフェクト、テンプレートとエディターの新しい見た目。**先に「更新の前に」を読んでください：** 2026.12.583 にはグラフが消えることがある不具合があります。なくなったノードの置き換え、全エフェクトの書き出し直し、エンジンでの置き直しが必要です。 |
| [2026.12.583 Preview](releases/2026.12.583.md) | 2026-12-21 | 修正：Effect ノードを含むプロジェクトが、最初の保存や別フォルダーへの保存のあとも開けます。前の 2 つの版で開けなくなったファイルも開けます。2026.12.579 からなら、変換も書き出し直しも要りません。 |
| [2026.12.579 Preview](releases/2026.12.579.md) | 2026-12-21 | Merge・Copy to Points・Sweep を使える Procedural のグラフ、形との当たりと裂ける表現を含むコンストレインのグラフ、マテリアルが決める重ね方（不透明とマスクも）、ピクセルごとのリボンのマテリアル、名前で選ぶ値、自分のノードパック、速い起動、新しいサンプル。変換スクリプト 2 つと、全エフェクトの書き出し直しが必要です。 |
| [2026.12.574 Preview](releases/2026.12.574.md) | 2026-12-20 | 標準モジュール・ノイズ・衝突、パーティクルどうしのイベント、デカールと作り直したリボン、Effect ノード、品質と LOD、画面分割、値を持つ Signal、ゲームタグ、Finish、固定ステップ、描画とマテリアルの共有。プロジェクトの変換と一部の作り直し、全エフェクトの書き出し直しが必要です。 |
| [2026.12.469 Preview](releases/2026.12.469.md) | 2026-12-12 | どのプラットフォームでもビット単位で同じ CPU の結果、型どおりの幅の VM（CPU パーティクルが速く小さく）、広いワールドと正確な時間、増えていく事前準備のプール、描画先と Post Process、描画順、カメラと向き、拘束・目標・SDF・焼き込み、独自エンジン、UE 5.8 / 5.9。 |
| [2026.12.376 Preview](releases/2026.12.376.md) | 2026-12-09 | Point Set と Point Attributes・Attribute のカードの流れ、カーブ（Procedural / Engine Spline、Sample / Follow Curve、Curve Field）、Field の種類と Fluid Field、ターゲットエンジンとエンジンごとの書き出しを含むエンジンごとのリソース、Engine Texture ノード、ドキュメントの総点検。 |
| [2026.12.369 Preview](releases/2026.12.369.md) | 2026-12-09 | 全エンジンでマテリアル経由のスプライト、Direct Draw とモデルレンダラー、ワールドへの配置（Owner Matrix）、World Field のコンポーネント・残る風・Scene Depth、Unity / Godot の Fluid 3D、エディターのスクリーンショットの撮り直し。 |
| [2026.12.333 Preview](releases/2026.12.333.md) | 2026-12-08 | LIBERA FX への名称変更、エフェクトをまたぐ World Field / Local Field（Flow Map Field）、3D 流体（UE）、Custom Topology を含むパーティクルごとの Topology Graph と Ribbon レンダラー、Unreal / Unity / Godot 共通の Libera Shader SDK、エディターのルート概要カード。 |
| [2026.12.280 Preview](releases/2026.12.280.md) | 2026-12-03 | 変換ノード自動挿入とインライン編集、リボン UV モード＆カーブ補間、Topology DAG のワイヤー切断・複数親・半自動/整列レイアウト、編集可能な `World CPU/GPU Particle`（`#92`）、`Ease` ノード（31種）、UE 5.7 `UnrealGame` Win64 バイナリプラグイン対応。 |
| [2026.11.191 Preview](releases/2026.11.191.md) | 2026-11-30 | CPU パーティクルのマルチ Renderer Flow・自動ピン公開と Renderer 名付きピンラベル、`rendererTarget` 定義と `CpuParticleSpriteAnimationDraw` 分離、`CpuParticleEmitterInput` / `Delta Matrix` / Signal `Burst` 整理、Solo/Mute 表示フィルタリング。 |
| [2026.11.169 Preview](releases/2026.11.169.md) | 2026-11-29 | Named Reroute ノード、CPU パーティクルモジュール（`Integrate Motion`・`Radial Velocity`・`Normalize Age`）、`CpuParticleEmitterInput`、メッシュ頂点/サーフェスサンプリング、Runtime / SDK 共通化。 |
| [2026.11.155 Preview](releases/2026.11.155.md) | 2026-11-29 | CPU/GPU ステージ入出力カード統一、動的カスタム属性（CPU 64・GPU 無制限）、GPU Inspector 統合とクイックサーチ、Warmup・GPU Initial Burst、F-Curve カラーバー、CPU/GPU リルート対応。 |
| [2026.11.138 Preview](releases/2026.11.138.md) | 2026-11-25 | `.lfxp` へのパッケージ・ライブプレビュー一本化、パラメーターデルタ、リルート修正とワイヤー選択、階層バー、Transform の Parent 入力、MCP ガイド。 |
| [2026.11.128 Preview](releases/2026.11.128.md) | 2026-11-24 | GPU パーティクル F-Curve、パーティクル Material / ProceduralMaterial、NormalMap・UV チェッカーボードプレビュー、折りたたみノードリサイズ、Unreal/Godot ビルド修正。 |
| [2026.11.123 Preview](releases/2026.11.123.md) | 2026-11-24 | 右クリックカスケードメニュー、Reroute配線、横長フロー配置、F-Curveパン統一、Sphere GlowProcedural Group、アプリ内アップデートチェック。 |
| [2026.11.99 Preview](releases/2026.11.99.md) | 2026-11-24 | Unity/Godotマルチプラットフォームバイナリ、コンテンツウィンドウ・Resource Identity統一、Pause/Resume・GPU加算ブレンド対応。 |
| [2026.11.87 Preview](releases/2026.11.87.md) | 2026-11-23 | フレキシブルプレーンの編集、日英検索、GPUパーティクルサンプル、SDK配布の改善。 |
| [2026.11.72 Preview](releases/2026.11.72.md) | 2026-11-22 | CPU・GPUのSpriteアニメーション、Unityのカメラ描画、準備済みホストと複数インスタンスの共有実行。 |

Pagesのバージョン別ノートは2026.11.72から掲載しています。
以前のリリースノートと全ダウンロードは[GitHub Releases](https://github.com/Libera-Works/LiberaFX/releases)をご覧ください。
