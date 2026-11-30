# Particle materials / パーティクルマテリアル

## 日本語

CPU Sprite Draw の `Material` に `ProceduralMaterial` または `EngineMaterial` を接続します。通常の CPU Sprite Draw の設定は合成方式と描画倍率だけです。旧 Flipbook の設定・読み込み・実行経路は削除しました。旧設定の自動変換は行いません。Sprite エディターのシーケンス／合成アニメーションは別機能として維持しています。

Procedural Material の Flow には `ParticleNormalizedAge`、`ParticleAge`、`ParticleLife`、`ParticleSeed`、`ParticleColor` を追加できます。CPU と GPU の標準属性を参照します。粒子を伴わないメッシュではゼロになります。Seed は粒子の生存期間中に変化しない 0–1 の値です。

Render カードの「粒子の値 → マテリアル」で、Material に渡す属性と成分を選びます。

1. Material の Flow に `ParticleParam` を追加し、名前と型を設定します。
2. CPU の描画カード、または GPU の RenderBillboard カードを開きます。
3. パラメータの行を開き、経過時間・寿命・カラー・Custom 属性などを選びます。ベクトルでは出力の各成分へ X／Y／Z／W を割り当てられます。
4. 同じ Material を複数の CPU Render で使う場合も、各カードの割り当ては独立します。パラメータ名の変更で割り当ては切れません。型や使用する Material を変更した後は、行の状態を確認してください。削除されたパラメータへの割り当てはカードから解除できます。

CPU は先頭 16 個の Custom スロットを 4 成分ずつ選べます。Spawn／Update で付けたスロット名も候補や成分に表示します。GPU は既存の Custom0／Custom1／Custom2 を XYZ として選べます。GPU に 16 スロットの拡張ストレージを追加する機能ではありません。EngineMaterial へ任意の粒子別カスタム値は渡しません。

「自動（同じ名前の値）」を選ぶと、CPU の `Set Material Param (Scalar/Vector2/Vector3/Vector4)` で書き込んだ同名の値を使います。書き込みがなければゼロです。この名前付き書き込みでは、コンパイラが数値 Custom スロットの使用範囲を避けて最大 4 個の Vector4 ブロックへ割り当てます。型の競合・容量超過・動的スロットとの競合はコンパイルエラーです。Render カードで既存の属性を直接割り当てる場合、追加の書き込みノードやストレージは不要です。

UV スクロールでは、Scalar の `ParticleParam` に Age を割り当て、Material 内でその値を `Compose Vector2` の X（U）、Time を Y（V）へ接続します。それぞれの前に Multiply を置けば、U と V の速度を別々に設定できます。合成した Vector2 を UV に加算してください。

`Compose Vector3`／`Compose Vector4` も各成分の入力元を個別に選択できます。各入力の Scalar（X 成分）を合成します。ベクトルから Scalar を取り出すには「チャンネル分解（Scalar）」で X／Y／Z／W を選びます。合成・分解は Procedural Material と Procedural Texture の両方で使用できます。

Flipbook は Material の `FlipbookUV` で指定します。Input A に UV、Phase にフレーム番号を入力し、Columns・Rows・Loop・StartFrame を設定します。例えば `ParticleNormalizedAge × 総フレーム数` を Phase に渡すと寿命に沿って進みます。Loop を無効にすると最後のセルで停止します。出力 UV を Texture Sample などにつなぎます。粒子ごとのフレーム差によって描画バッチが分割されることはありません。

## English

Connect a `ProceduralMaterial` or `EngineMaterial` to CPU Sprite Draw's `Material` input. The ordinary CPU draw exposes blend mode and draw scale. Legacy CPU Flipbook settings and execution have been removed without automatic conversion. Sprite editor sequences and compositions remain separate features.

Procedural Material supports `ParticleNormalizedAge`, `ParticleAge`, `ParticleLife`, `ParticleSeed` and `ParticleColor` on CPU and GPU billboards. Meshes without particle data read zero. Seed is a stable value in the 0–1 range for the particle's lifetime.

Use **Particle values → Material** on each renderer card:

1. Add `ParticleParam` in the Material flow and choose its name and type.
2. Open the CPU draw card or GPU RenderBillboard card.
3. Expand the parameter row, choose its particle attribute, and select a source component for each destination component.
4. Different CPU renderers can map the same Material independently. Links survive parameter renames. After changing the parameter type or Material, review the row status and clear unused links from the card.

CPU links read the first 16 Custom slots in groups of four, with the names authored in Spawn/Update shown alongside their components. GPU links expose existing Custom0/Custom1/Custom2 as XYZ; they do not add a 16-slot GPU sidecar. Arbitrary particle custom values are not supplied to EngineMaterial.

**Automatic (matching name)** reads a matching CPU `Set Material Param (Scalar/Vector2/Vector3/Vector4)` writer, or zero when none exists. The compiler packs written names into four Vector4 blocks while preserving occupied numeric slots. Conflicting types, capacity overflow and ambiguous dynamic slot overlap are compile errors. Direct renderer links require no additional writer nodes or storage.

For UV scroll, bind a scalar ParticleParam to Age and connect it to **Compose Vector2 → X (U)**. Connect Time to **Y (V)**. Multiply each value independently to control its speed, then add the resulting vector to UV. Value composition stays in the Material flow.

**Compose Vector3** and **Compose Vector4** provide a separate source selector for each component, taking the scalar/X lane of each source. Use **Channel / Break to Scalar** to extract X, Y, Z or W from a vector. Composition and extraction are available in both Procedural Material and Procedural Texture.

`FlipbookUV` accepts UV in Input A and a frame number in Phase. Set Columns, Rows, Loop and StartFrame, then connect its UV output to Texture Sample or another UV operation. For lifetime animation, multiply ParticleNormalizedAge by the frame count. Disable Loop to clamp to the last cell. Different particle frames retain the same draw batch.

## Shared implementation

The 96-byte `LibraParticleMaterialValues` ABI, active-particle range reads, stable seed and program texture packing live in Runtime Core and its public headers. The trusted pixel interpreter is maintained in `Runtime/Shared/Shaders/Procedural/LibraProcedural.compute`; the generator produces Unity, Unreal and Godot shader variants. Adapters handle native buffer/texture uploads and draw submission.

Renderer links are stored as hidden document parameters keyed by stable operation IDs. Compilation specializes each linked renderer's pixel program, including its native PFX1 definition and retained input defaults. Mapped reads use the same Core operation and generated interpreter in every adapter. The original material graph remains editable and reusable.

Unreal ships eight versioned procedural master materials for mesh/particle, Alpha/Additive and single/double-sided combinations. CPU particles use one instance index and a shared attribute texture to avoid exhausting vertex interpolators. The material assets must be included in packaged content.

## Verification

On Windows, compiler-produced `.lfxp` packages were rendered through Unity 7000.0.0a16 / D3D11, Godot 4.7.2 / Vulkan and Unreal 5.7 / D3D11. CPU tests check distinct scalar values explicitly linked from Custom Z in one batch and disappearance after Stop. GPU Custom2 links also passed framebuffer and Stop checks in all three engines. These checks cover standalone package playback in editor hosts; exported-player/cook acceptance and Live Preview/Live Game transport were not tested.

Managed tests cover material binding, independent renderer swizzles, native definition/default consistency, parameter rename, card selection and Undo, snapshot persistence, GPU delivery, dependency pruning, Sprite editor sequences/compositions and MCP editing. Native tests cover the shared attribute reads and pixel numerical reference, including arbitrary swizzles, scalar broadcast, unassigned zero, Compose Vector2 and FlipbookUV. Generated shader verification checks that adapter copies match the shared source.
