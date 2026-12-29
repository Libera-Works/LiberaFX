using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;
using LiberaGpu.UnrealExport;

static void Check(bool condition, string message)
{
    if (!condition) throw new Exception(message);
}
static void Reject(Action action)
{
    try { action(); }
    catch (ArgumentException) { return; }
    throw new Exception("Invalid binding accepted.");
}

// Sprites take textures from their materials; declare a texture to exercise explicit texture bindings.
var program = GpuSamples.CreateEmitter() with { Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.Texture2D }] };
var paths = new Dictionary<string, string> { ["billboardTexture"] = "/Game/FX/T_Spark.T_Spark" };
var bundle = UnrealGpuExporter.Compile(program, paths);
var compiled = GpuCompiler.Compile(program);
Check(bundle.Metadata.ContentHash == compiled.ContentHash, "IR hash");
Check(bundle.RegisterKernels.Count == compiled.Kernels.Count, "kernel count");
for (var i = 0; i < bundle.RegisterKernels.Count; i++)
    Check(Convert.FromBase64String(bundle.RegisterKernels[i].Base64).SequenceEqual(compiled.RegisterKernels[i].SerializeLittleEndian()), "packet");
// The file is an LFGE block with one program, which Core's readGpuProgram reads.
JsonNode Written(UnrealGpuBundle exported) =>
    JsonNode.Parse(PackageBlock.Read(PackageBlocks.GpuBlock, UnrealGpuExporter.Serialize(exported)))!["programs"]!.AsArray().Single()!["delivery"]!;
var json = Written(bundle);
Check(json["metadata"]!["purpose"]!.GetValue<string>() == "SourceExport", "purpose");
Check(!json["metadata"]!["runtimeExecuted"]!.GetValue<bool>(), "runtime execution");
Check(json["purpose"] is null && json["kernels"] is null && json["textures"] is null, "no source-bundle envelope");
Check(json["resourceAssetPaths"]!["billboardTexture"]!.GetValue<string>() == paths["billboardTexture"], "path");
Check(json["registerKernels"]![0]!["stage"]!.GetValue<string>() == "Spawn" &&
    json["registerKernels"]![0]!["base64"]!.GetValue<string>() == bundle.RegisterKernels[0].Base64, "packet JSON");
Check(json["rendererBindingsVersion"]!.GetValue<int>() == 1 && json["rendererBindings"]![0]!["renderGraph"]!["base64"] is not null,
    "renderer bindings");
Reject(() => UnrealGpuExporter.Compile(program, new Dictionary<string, string>()));
Reject(() => UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["wrong"] = paths["billboardTexture"] }));
Reject(() => UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["billboardTexture"] = "not-a-path" }));
Reject(() => UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["billboardTexture"] = "/Game/FX/T.T:Subobject" }));
var whitePaths = new Dictionary<string, string> { ["billboardTexture"] = "builtin:white" };
var renderId = compiled.Flow.Single(flow => flow.Kind == FlowKind.RenderSprite).Id;
var whiteBundle = UnrealGpuExporter.Compile(program, whitePaths,
    [new(renderId, SizeScale: 100)]);
var whiteJson = Written(whiteBundle);
Check(whiteJson["resourceAssetPaths"]!["billboardTexture"]!.GetValue<string>() == "builtin:white", "explicit white token");
Check(whiteJson["rendererBindings"]![0]!["material"]!.GetValue<string>() == "builtin:default-sprite-alpha" &&
    whiteJson["rendererBindings"]![0]!["sizeScale"]!.GetValue<float>() == 100, "actual draw presets");
Reject(() => UnrealGpuExporter.Compile(program, new Dictionary<string, string> { ["billboardTexture"] = "builtin:unknown" }));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId, Material: "builtin:default-sprite-additive")]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, []));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new("unknownFlow")]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId), new(renderId)]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId, Material: "/Game/FX/M_Spark.M_Spark")]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId, SizeScale: float.NaN)]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId, SizeScale: 0)]));
Reject(() => UnrealGpuExporter.Compile(program, whitePaths, [new(renderId, SizeScale: 10001)]));
var edited = program with { Capacity = program.Capacity / 2 };
Check(UnrealGpuExporter.Compile(edited, paths).Metadata.ContentHash != bundle.Metadata.ContentHash, "edited IR hash");
// #225: 200 Float4 values live at once (each Color + its own constant, summed only afterwards) need 800 register
// words, past the 512-word limit. Ids order the kernel: constants (c), then the reads (r), the values (a), the sums (s).
const int liveValues = 200;
var registerNodes = new List<GpuNode> { new() { Id = "r", Op = GpuOp.ReadAttribute, Type = GpuType.Float4, Attribute = "Color" } };
for (var i = 0; i < liveValues; i++)
{
    registerNodes.Add(new() { Id = $"c{i:000}", Op = GpuOp.Constant, Type = GpuType.Float4, Value = [i, i, i, i] });
    registerNodes.Add(new() { Id = $"a{i:000}", Op = GpuOp.Add, Type = GpuType.Float4, Inputs = ["r", $"c{i:000}"] });
}
registerNodes.Add(new() { Id = "s000", Op = GpuOp.Add, Type = GpuType.Float4, Inputs = ["a000", "a001"] });
for (var i = 2; i < liveValues; i++)
    registerNodes.Add(new() { Id = $"s{i - 1:000}", Op = GpuOp.Add, Type = GpuType.Float4, Inputs = [$"s{i - 2:000}", $"a{i:000}"] });
var tooManyRegisters = new GpuProgram
{
    Id = "registerLimit",
    Capacity = 1,
    Kernels = [new() {
        Id = "update", Stage = KernelStage.Update, Nodes = registerNodes,
        Writes = [new("w", "Color", $"s{liveValues - 2:000}")]
    }],
    Flow = [new() { Id = "updateStep", Kind = FlowKind.Update, Kernel = "update" }]
};
try
{
    if (GpuProgramBudget.Check(GpuCompiler.Compile(tooManyRegisters)) is not [{ Code: "RegisterWords", KernelId: "update" }])
        throw new Exception("The register limit does not name its kernel.");
    UnrealGpuExporter.Compile(tooManyRegisters, new Dictionary<string, string>());
    throw new Exception("Unreal register limit was not enforced.");
}
catch (NotSupportedException) { }
Console.WriteLine("PASS Unreal GPU program delivery");

if (args.Length == 2 && args[0] == "--white-fixture")
{
    File.WriteAllBytes(args[1], UnrealGpuExporter.Serialize(whiteBundle));
    Console.WriteLine("PASS Exported explicit builtin white/additive fixture");
}

if (args.Length == 3 && args[0] == "--ue-fixtures")
{
    var sourceDirectory = args[1];
    var destinationDirectory = args[2];
    Directory.CreateDirectory(destinationDirectory);
    var options = new System.Text.Json.JsonSerializerOptions { WriteIndented = true };
    foreach (var name in new[] { "math", "noise", "noiseguards" })
    {
        // Each kernel is evaluated on its own, so the fixture is a list of packets, not a program delivery.
        var fixtureProgram = GpuCompiler.Parse(File.ReadAllText(Path.Combine(sourceDirectory, name + ".json")));
        var fixtureCompiled = GpuCompiler.Compile(fixtureProgram);
        var kernels = new JsonArray(fixtureCompiled.RegisterKernels.Select(kernel => (JsonNode)new JsonObject
        {
            ["id"] = kernel.KernelId,
            ["stage"] = kernel.Stage.ToString(),
            ["base64"] = Convert.ToBase64String(kernel.SerializeLittleEndian())
        }).ToArray());
        File.WriteAllText(Path.Combine(destinationDirectory, name + ".kernels.json"),
            new JsonObject { ["contentHash"] = fixtureCompiled.ContentHash, ["kernels"] = kernels }.ToJsonString(options));
        var reference = Path.Combine(sourceDirectory, name + ".reference.json");
        if (File.Exists(reference))
            File.Copy(reference, Path.Combine(destinationDirectory, name + ".reference.json"), overwrite: true);
    }
    // The shader math itself is generated by the Libera Shader SDK (Core/Shared/Shaders/GpuShared).
    Console.WriteLine("PASS Generated canonical UE new-op fixtures");
}
