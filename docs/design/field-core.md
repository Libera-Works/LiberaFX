# Field Core — 設計と進め方

関連 Issue: #82（World / Physical Field・Fluid と Particle 連携）、#84（Ribbon を介した空間的 Particle 相互作用）、#81 / #83（Topology）、#68（GPU リソース宣言）。

この文書は別の PC から再開するための設計記録であり、実装の完了を意味しない。各項目は実装・検証の証拠を確認してから完了にする。

> **2026-12-06:** M1–M3 を土台に、Field をエフェクトをまたぐ世界の層へ広げる設計を [world-layers.md](world-layers.md) にまとめた。M4 以降はそちらのマイルストーン（W6 など）に引き継ぐ。

## 1. 決定事項（2026-12-05 合意）

1. **Field をコア機能として新設する。** Field は意味（semantic）・値の型・単位・座標空間・領域・サンプリング・範囲外の扱い・時間・提供元を持つ空間データであり、Texture / Flow Map / Buffer の別名ではない。安定 ID で参照する。
2. **既存の Fluid 2D を Field に統合する。** 現在は GPU Particle の「Fluid モード」だが、独立した Fluid 2D Field ノードに移す。ソルバー・描画・リソース計画はそのまま再利用する。
3. **Particle は Flow Map を介さず Field を直接読む。** GPU Particle には Sample Field（値＋領域内フラグ）、CPU Particle には CPU 側 Field のサンプルを用意する。
4. **Fluid 専用の Flow Map 経路は廃止する**（`FlowMapCoordinates.GeneratedPlane`、`FlowMapEncoding.FloatVelocity/FloatDensity`、`VelocityOutput/DensityOutput` の Flow Map 経由サンプル）。prerelease のため移行は行わず、サンプルは作り直す。静的 Flow Map は Texture Field に置き換える。
5. **Topology と統合する。** Ribbon などの Topology を Field の提供元にし、「Ribbon の近くを漂う粒子がそれに反応して発光する」を最初の Topology ユースケースにする（#84）。
6. **Unreal を先行する。** Unity / Godot は後から同じ意味論で対応する（Fluid 2D の Field2D は 2026-12-07 に対応済み。Fluid 3D の体積は Unreal だけ）。
7. エンジンのビルド・起動・エンジンテストは事前にユーザーへ確認する。.NET テストは随時実行してよい。

## 2. Field の契約

| 項目 | 内容 |
|---|---|
| `id` | 安定 ID（GUID）。名前変更で参照が切れない。 |
| `name` | 表示名。 |
| `semantic` | `Velocity` / `Density` / `Temperature` / `Distance` / `Direction` / `Influence` / `Custom` など。値の意味を失った Float / Vector にしない。 |
| `valueType` | `Scalar` / `Vector2` / `Vector3` / `Vector4`。 |
| `unit` | `MetresPerSecond` / `Metres` / `Normalized` / `Kelvin` / `None` など。座標変換と一緒に検証する。 |
| `space` | 値と座標の空間。`Effect`（エフェクトのワールド空間）または提供元のローカル空間＋変換。サンプル時に消費側のシミュレーション空間へ変換する。 |
| `domain` | 2D 矩形（平面と軸）・3D 箱・解析的（無限 / 半径）など。解像度を持つ場合は格子サイズ。 |
| `sampling` | `Linear` / `Nearest`。 |
| `outOfBounds` | `Clamp` / `Zero` / `Default(value)`。どの場合も消費側は「領域内か」を受け取れる。 |
| `time` | `CurrentFrame`（提供元が同じフレームで先に更新）/ `PreviousFrame`（循環を明示的に切る）。 |
| `provider` | 提供元ノードと出力（Fluid 2D の速度、Texture、Ribbon の距離など）。 |
| `backend` | 値が存在する場所（`Gpu` / `Cpu`）。GPU の Field を CPU から読む読み戻しはしない（非対応として診断）。 |

Field の値は意味論で定義し、保持形式（2D テクスチャー、バッファー、解析式など）は提供元が決める。

## 3. 提供元（Provider）

| 提供元 | Field | 保持 | 段階 |
|---|---|---|---|
| Fluid 2D | Velocity（m/s, Vector2→平面上の Vector3）、Density / Depth（Scalar）、Temperature（Scalar） | GPU テクスチャー（既存 `FieldOutput`） | M2 |
| Texture | 任意 semantic の Scalar / Vector2（静的テクスチャー、旧 Flow Map） | GPU テクスチャー | M2 |
| Ribbon（Topology） | Distance（m）、Direction（最近接点への単位ベクトル）、Tangent、Influence（0–1、半径と減衰） | CPU: Polyline＋加速構造の解析的 Query。GPU: セグメントバッファー（予算付き） | M3–M4 |

将来: World / Engine Provider（Wind、Surface）、Fluid 3D、Field Operators（Blend、Remap、Advect、Decay）。

## 4. 消費側（Consumer）

- **GPU Particle:** カーネルノード `Sample Field`（DSL `sampleField("<field>", position)`）。出力は値（宣言単位・粒子シミュレーション空間）と `Inside`。
- **CPU Particle:** 値ノード `Sample Field`。CPU 側に存在する Field（Ribbon など）を読む。GPU 上の Field は非対応として診断する。
- **Render Graph:** 将来、コンテキストノードとして Field を読む（#94 の拡張点）。

更新順: 提供元は同じスコープ内で消費側より先に更新する（`CurrentFrame`）。循環は暗黙に実行せず、`PreviousFrame` として明示する。

## 5. パッケージとランタイム

- パッケージに Field 表を追加する（id、semantic、valueType、unit、domain と変換、sampling、outOfBounds、provider 参照）。
- Unreal: GPU インタープリターの `SampleFlowMap` を `SampleField` に置き換え、Field 表から提供元テクスチャー・チャンネル・座標変換・範囲外を解決する。Fluid の実行と寿命管理は既存の仕組みを使う。
- Unity / Godot: Unreal と同じ契約の検査と FieldMappings で Field2D を読む（W8、2026-12-07）。Fluid 3D の体積を読むパッケージは明示的に拒否する。

## 6. マイルストーン

- [x] **M1 Core 契約:** Field 記述子・検証（C#）、ネイティブ CPU Field Core（2D 格子と解析的 Field のサンプル、範囲外、診断）とテスト。
- [x] **M2 Fluid の統合:** Fluid 2D ノード（Fluid モードからの移動）、GPU `Sample Field` / `Field Inside`、Flow Map の Fluid 経路の廃止、Undo / 保存 / MCP、パッケージの Field 表、Unreal ランタイム（Unreal でのビルドと実機確認は未実施）。Texture Field（静的 Flow Map の置き換え）は後回し。
- [x] **M3 Ribbon Field（CPU）:** Ribbon の空間表現と CPU Spatial Query（加速構造・予算）、Ribbon Field 提供元、CPU Particle の `Sample Field`、「Ribbon の近くの粒子が発光する」サンプル。
- [ ] **M4 Ribbon Field（GPU）:**（world-layers.md の W6 に吸収） Ribbon セグメントを GPU に渡し、GPU Particle が読み戻しなしで近接を読む。
- [ ] **M5 仕上げ:** 日英ドキュメント、デバッグ表示（領域・影響範囲）、Unity / Godot 対応。

## 7. 進捗メモ

- M1（2026-12-05）: ネイティブ `Core/include/liberafx/engine/Fields/LbField.h` / `Core/Source/Fields/LbField.cpp`（記述子検証、2D 格子サンプル、Polyline 近接インデックスと予算）と `Core/tests/Fields/FieldTests.cpp`。C# 契約 `Converter/Gpu/Fields/FieldContract.cs`（列挙値はネイティブと一致、Fluid 2D / Ribbon 近接の提供元出力表）と `Converter/Gpu.Tests/FieldContractTests.cs`。エンジン側の変更はまだない。
- M2（2026-12-05）: GPU プログラムの `Fields`（`FieldDescriptor` の一覧）は作成済みリソースの後ろのテクスチャースロットを `Field2D` として使う（`Converter/Gpu/Fields/GpuFieldSlots.cs`）。命令 `SampleField`（52）/ `FieldInside`（53）: `Aux` = スロット、`Integer0` = チャンネル | 範囲外 << 4 | Nearest << 8、即値 = 既定値。配信では各 Field を `FieldOutput` の生成バインドにし、既存の FieldMappings（行 0/1 = UV、行 2/3 = 平面の軸、W = 格子解像度）で平面へ写す。エディターは `Fluid2D` ノード種別と `field-add` / `field-update` / `field-remove` 編集。Unity / Godot は Field2D を明示的に拒否する。旧 `VelocityOutput` / `DensityOutput` と `FloatVelocity` / `GeneratedPlane` は削除。
- M3（2026-12-05）: CPU ノード `CpuParticleRibbonField`（作成用、名前で別の CPU Particle システムを指定）を、隠しノード `CpuParticleRibbonFieldScalar`（命令 0x6E、入力 = 結果の種類・元システムのペイロード順・半径、各入力は 4 レーン間隔）へ変換する。ネイティブは Field を使うワールドでだけ、各フレームの開始時（どのシステムも tick する前）に全システムの粒子を誕生順の Polyline（ID の欠けで分割）にして `field::PolylineIndex` を作る。問い合わせはセグメント 4,096 個までで、超えると失敗する。サンプル `CpuRibbonGlow` とネイティブ実行テスト `Tests/RibbonFieldTests.cs`。CPU Ribbon の通常描画出力は実験的なため、サンプルのリボン側は粒子の流れで描く。
- 次は [world-layers.md](world-layers.md) のマイルストーン（S1 / W1 から）。
