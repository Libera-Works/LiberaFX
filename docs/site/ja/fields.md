---
layout: bilingual
title: フィールド（開発中 / Now in Development）
lang: ja
translation_url: /fields/
---

# フィールド（Fields） <span class="doc-badge doc-badge-dev">Now in Development</span>

> **開発ステータス：Now in Development** — 空間フォース・ベクトルフィールド・SDF などを独立したノードとして組み、**CPU Particle** / **GPU Particle** / **Fluid2D** で横断利用できる **Fields** 大カテゴリーは現在開発中です。

## 予定している機能

- **再利用可能なフィールドグラフ**: 空間フォースやスカラー場をグラフとして組み、複数のパーティクルシステムや流体シミュレーションへ共通接続できます。
- **主な組み込みフィールド（予定）**:
  - 重力・ドラッグ・渦（Vortex）・ターゲット追従（Goal / Target: [Issue #93](https://github.com/Libera-Works/LiberaFX/issues/93)）
  - 3D Curl Noise / Turbulence / Gradient Noise / Flow Map フィールド
  - 減衰マスク（Sphere / Box / Cone / 距離・寿命カーブ）
- **現在すでに使える関連機能**:
  - **GPU Particle** カーネル内では、`Gradient Noise 3D`・`FBM`・`Turbulence`・`Curl Noise`・`Flow Map`・`Ease` ノードをそのまま使用できます。
  - **Fluid2D** では、`Acceleration`・`Noise`・`CurlNoise`・`Smoothstep` などのセルフォースと、生成フィールド出力（Generated Field）をすでに利用できます。

エフェクトが自分で作って読むフルイドや Flow Map テクスチャは **Local Field** です。[Local Field](local-field.md) をご覧ください。

現在利用可能な機能は [GPU パーティクル制作](gpu-particles.md)・[CPU パーティクルと Emitter](cpu-particles.md)・[Fluid2D](fluid-2d.md) をご覧ください。
