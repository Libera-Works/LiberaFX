LiberaGpu.UnrealExport: portable .NET 10 writer of .lfxgpu files, not an Unreal asset.

  using LiberaGpu.UnrealExport;
  var bundle = UnrealGpuExporter.Compile(program, textureObjectPaths);
  byte[] file = UnrealGpuExporter.Serialize(bundle);

A .lfxgpu file is an LFGE block with one GPU program and nothing else: the
binary block of a package's scope (effect-ir.md 4.3), which Core's gpu_payload::readGpuProgram (C ABI
libera_gpu_payload_read_program, docs/design/custom-engine-core.md) reads. The
Unreal GPU effect asset imports it only through that reader. There is no other
bundle format.

textureObjectPaths maps every declared Texture2D resource ID to an Unreal object
path, for example /Game/FX/T_Spark.T_Spark, or the exact explicit token
builtin:white. Unknown builtin tokens are rejected; missing mappings never
fall back to white. Export checks basic path syntax but
does not load assets or validate their types; a UE importer must do so and store
typed UObject references. Extra and missing mappings are rejected.
The current UE interpreter's 256-register and 256 MiB combined particle/register
storage limits are checked during export, before the file reaches Unreal.

The block holds, under the names of Editor/Assets/Package/Blocks.json, metadata (Core's export
metadata: version, purpose SourceExport, runtimeExecuted false, contentHash of
the canonical IR, which is not in the file, kernels, flow, resources), registerKernels (id, stage, the
LGPK packet), resourceAssetPaths (resource id -> object path or
builtin:white) and rendererBindings. Core checks
every rule when it reads the file (one Spawn and one Update kernel, packets,
resources, renderer bindings); the exporter writes nothing Core would
reject for a valid program. This exporter neither installs shaders in UE nor
implements an interpreter, GPU execution, rendering or cooking.

Compile accepts an optional IReadOnlyList<UnrealGpuRendererBinding>. If omitted,
every RenderSprite flow gets builtin:sprite / builtin:default-sprite-alpha /
sizeScale 1 and the compiled default Sprite Render Graph
(GpuRenderKernel.DefaultSprite). Explicit bindings must cover each RenderSprite
flow ID exactly once; a binding without RenderGraph also receives the default
graph. Only builtin:default-sprite-alpha is a valid material here. sizeScale is a finite 0<float<=10000 quad half-extent
multiplier, not simulation, position, velocity, or physics-unit conversion.
Example for an explicit UE starter (canonical Size0.1 becomes 10cm quad
half-extents):
  var paths = new Dictionary<string,string> { ["billboardTexture"] = "builtin:white" };
  var renderers = new[] {
    new UnrealGpuRendererBinding("renderStep", SizeScale:100)
  };
  var bundle = UnrealGpuExporter.Compile(program, paths, renderers);

Tests: Converter/UnrealExport.Tests (shape and binding rules) and the .NET
switch --gpu-program-export, which reads the exported bytes through the native
library (LIBERAFX_NATIVE_TEST_LIBRARY).
