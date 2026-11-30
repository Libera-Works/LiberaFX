# Particle materials / パーティクルマテリアル

## 日本語

CPU Sprite Draw の `Material` に `ProceduralMaterial` または `EngineMaterial` を接続します。通常の CPU Sprite Draw の設定は合成方式と描画倍率だけです。旧 Flipbook の設定・読み込み・実行経路は削除しました。旧設定の自動変換は行いません。Sprite エディターのシーケンス／合成アニメーションは別機能として維持しています。

Procedural Material の Flow には `ParticleNormalizedAge`、`ParticleAge`、`ParticleLife`、`ParticleSeed`、`ParticleColor` を追加できます。CPU と GPU の標準属性を参照します。粒子を伴わないメッシュではゼロになります。Seed は粒子の生存期間中に変化しない 0–1 の値です。

CPU の Spawn／Update に `Set Material Param (Scalar/Vector2/Vector3/Vector4)` を置き、パラメータ名と値を設定します。Material に `ParticleParam` を追加し、同じ名前・型を指定します。コンパイラは名前順に最大 4 個の Vector4 ブロックへ割り当てます。一つの値はブロックをまたぎません。同じ名前で型が異なる場合、容量を超える場合、動的な数値 Custom Slot と競合する場合はコンパイルエラーです。GPU の名前付き値の書き込みは今回の CPU ノードには含まれず、GPU のカスタムブロックはゼロです。EngineMaterial へ任意の粒子別カスタム値は渡しません。

Flipbook は Material の `FlipbookUV` で指定します。Input A に UV、Phase にフレーム番号を入力し、Columns・Rows・Loop・StartFrame を設定します。例えば `ParticleNormalizedAge × 総フレーム数` を Phase に渡すと寿命に沿って進みます。Loop を無効にすると最後のセルで停止します。出力 UV を Texture Sample などにつなぎます。粒子ごとのフレーム差によって描画バッチが分割されることはありません。

## English

Connect a `ProceduralMaterial` or `EngineMaterial` to CPU Sprite Draw's `Material` input. The ordinary CPU draw exposes blend mode and draw scale. Legacy CPU Flipbook settings and execution have been removed without automatic conversion. Sprite editor sequences and compositions remain separate features.

Procedural Material supports `ParticleNormalizedAge`, `ParticleAge`, `ParticleLife`, `ParticleSeed` and `ParticleColor` on CPU and GPU billboards. Meshes without particle data read zero. Seed is a stable value in the 0–1 range for the particle's lifetime.

In CPU Spawn or Update, use `Set Material Param (Scalar/Vector2/Vector3/Vector4)`. Read it using a `ParticleParam` operation with the same name and type. The compiler packs names deterministically into four Vector4 blocks without crossing block boundaries, preserving occupied numeric Custom Slots. Conflicting types, capacity overflow and ambiguous dynamic slot overlap are compile errors. These CPU writer nodes do not provide GPU named writes; GPU custom blocks currently read zero. Arbitrary particle custom values are not supplied to EngineMaterial.

`FlipbookUV` accepts UV in Input A and a frame number in Phase. Set Columns, Rows, Loop and StartFrame, then connect its UV output to Texture Sample or another UV operation. For lifetime animation, multiply ParticleNormalizedAge by the frame count. Disable Loop to clamp to the last cell. Different particle frames retain the same draw batch.

## Shared implementation

The 96-byte `LibraParticleMaterialValues` ABI, active-particle range reads, stable seed and program texture packing live in Runtime Core and its public headers. The trusted pixel interpreter is maintained in `Runtime/Shared/Shaders/Procedural/LibraProcedural.compute`; the generator produces Unity, Unreal and Godot shader variants. Adapters handle native buffer/texture uploads and draw submission.

Unreal ships eight versioned procedural master materials for mesh/particle, Alpha/Additive and single/double-sided combinations. CPU particles use one instance index and a shared attribute texture to avoid exhausting vertex interpolators. The material assets must be included in packaged content.

## Verification

On Windows, the same compiler-produced two-particle `.lfxp` was rendered through Unity 7000.0.0a16 / D3D11, Godot 4.7.2 / Vulkan and Unreal 5.7 / D3D11. Each test checks distinct scalar values in one CPU batch and disappearance after Stop. These checks cover standalone package playback in editor hosts. They do not establish exported-player/cook acceptance, Live Preview/Live Game transport, or GPU billboard output using the new particle attributes. The GPU adapter changes have been built; their new attributes still need framebuffer acceptance tests.

Managed tests cover material binding, deterministic packing, conflicting types, recipe persistence, dependency pruning, Sprite editor sequences/compositions and MCP editing. Native tests cover the shared attribute reads and pixel numerical reference, including FlipbookUV. Generated shader verification checks that adapter copies match the shared source.
