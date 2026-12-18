using System.Buffers.Binary;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Converter.Gpu;

internal static class SpawnablePackageBinaryTests
{
    private static readonly byte[] EmptyGpuPrograms = "{\"version\":1,\"programs\":[]}"u8.ToArray();

    public static void Run(string outputPath)
    {
        var package = SpawnableGroupPackage.Compile(FireworksSample.Create());
        var binary = Verify(package);
        Require(binary.AsSpan(0, 4).SequenceEqual("LFXP"u8), "Portable package signature missing.");
        Directory.CreateDirectory(Path.GetDirectoryName(outputPath)!);
        File.WriteAllBytes(outputPath, binary);
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".metadata.lfxp"), Verify(CreateMetadataFixture()));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".legacy.lfxp"), VerifyOlderContainerRejected(package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".legacy-tail.lfxp"), VerifyOlderTailRejected(package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".root.lfxp"), VerifyRootPayloads());
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".gpu-programs.lfxp"), VerifyGpuPrograms());
        var godotGpu = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        godotGpu.CreateNode(new("GpuParticle"));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".godot-gpu.lfxp"),
            Verify(SpawnableGroupPackage.Compile(godotGpu.CreateSnapshot())));
        // Unity's LiberaFxSpawnableGpuIntegrationVerification: one root GPU particle that lives until RequestNaturalEnd
        // (AutoDestroyWhenIdle off), its node id, and the same particle with AutoDestroyWhenIdle on and initial-burst-only
        // emission, which Unity rejects: nothing keeps it alive, so it would idle at once (continuous emission keeps a
        // root alive and is accepted). One node id, so one Unity GPU binding serves both.
        var rootGpu = new GraphWorkspaceViewModel(new UndoRedoManager());
        var rootGpuNode = rootGpu.CreateNode(new("GpuParticle"));
        foreach (var autoDestroy in new[] { false, true })
        {
            rootGpu.AutoDestroyWhenIdle = autoDestroy;
            var rootGpuSnapshot = rootGpu.CreateSnapshot();
            if (autoDestroy)
                rootGpuSnapshot = rootGpuSnapshot with { Nodes = rootGpuSnapshot.Nodes.Select(node =>
                    node.Id != rootGpuNode.Id ? node : node with { ChildGraph = node.ChildGraph! with {
                        Nodes = node.ChildGraph.Nodes.Select(stage => !ParticleEmission.IsStage(stage.Kind) ? stage :
                            stage with { ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(n =>
                                n.Kind.Value == "EmitterRate"
                                    ? n with { Parameters = [new("rate", "float", JsonSerializer.SerializeToElement(0d))] }
                                    : n).ToArray() } }).ToArray() } }).ToArray() };
            var rootGpuPackage = SpawnableGroupPackage.Compile(rootGpuSnapshot);
            Require(rootGpuPackage.AutoDestroyWhenIdle == autoDestroy && rootGpuPackage.Templates.Count == 0 &&
                rootGpuPackage.DynamicEmissionKeepAlive == !autoDestroy &&
                rootGpuPackage.RootGpuContainers.Select(node => node.Id).SequenceEqual([rootGpuNode.Id]),
                "The root GPU fixture must hold exactly its one root GPU particle.");
            File.WriteAllBytes(Path.ChangeExtension(outputPath, autoDestroy ? ".root-gpu-autoidle.lfxp" : ".root-gpu.lfxp"),
                Verify(rootGpuPackage));
            if (!autoDestroy) File.WriteAllText(Path.ChangeExtension(outputPath, ".root-gpu.node.txt"), rootGpuNode.Id.ToString());
        }
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".godot-flow-map.lfxp"), Verify(CreateGodotFlowMapFixture()));
        var batchVariants = new List<(string Name, SpawnableGroupPackage Package)>();
        var adapter = CreateAdapterFixture(includeGpu: false, batchVariants: batchVariants);
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".adapter.lfxp"), Verify(adapter.Package));
        foreach (var (name, variant) in batchVariants)
            File.WriteAllBytes(Path.ChangeExtension(outputPath, "." + name + ".lfxp"), Verify(variant));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".adapter.ids.json"), adapter.Identities);
        var godotMaterial = CreateAdapterFixture(includeGpu: false, includeMaterials: true);
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".godot-material.lfxp"), Verify(godotMaterial.Package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".godot-material.ids.json"), godotMaterial.Identities);
        var adapterGpu = CreateAdapterFixture(includeGpu: true);
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".adapter-gpu.lfxp"), Verify(adapterGpu.Package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".adapter-gpu.ids.json"), adapterGpu.Identities);
        var gpuSpawnable = CreateGpuSpawnableFixture();
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".gpu.lfxp"), Verify(gpuSpawnable.Package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".gpu.ids.json"), gpuSpawnable.Identities);
        var godotGpuMatrix = CreateGpuSpawnableFixture(includeDrawMatrix: true);
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".godot-gpu-matrix.lfxp"), Verify(godotGpuMatrix.Package));
        File.WriteAllBytes(Path.ChangeExtension(outputPath, ".template-gameio.lfxp"), CreateTemplateGameIoFixture());
        Console.WriteLine($"Canonical Spawnable package and older-container rejection passed ({binary.Length} bytes).");
    }

    public static byte[] Verify(SpawnableGroupPackage package)
    {
        var binary = SpawnableGroupPackageBinary.Serialize(package);
        var expectedContainerVersion = LiberaFx.Models.FormatVersions.SpawnablePackageBinary;
        Require(binary.AsSpan(0, 4).SequenceEqual("LFXP"u8) &&
            BinaryPrimitives.ReadUInt16LittleEndian(binary.AsSpan(4)) == expectedContainerVersion &&
            BinaryPrimitives.ReadUInt32LittleEndian(binary.AsSpan(16)) == package.Version,
            "Current writer must emit the package's matching LFXP container/package version.");
        using (var emptyRootPrograms = JsonDocument.Parse(package.RootGpuPrograms.Length == 0
                   ? EmptyGpuPrograms : package.RootGpuPrograms))
            Require(emptyRootPrograms.RootElement.GetProperty("version").GetInt32() == LiberaFx.Models.FormatVersions.GpuExecutablePayload &&
                emptyRootPrograms.RootElement.GetProperty("programs").ValueKind == JsonValueKind.Array,
                "Current package root executable GPU payload must use the versioned schema.");
        var decoded = SpawnableGroupPackageBinary.Deserialize(binary);
        Require(decoded.ParentBytecode.SequenceEqual(package.ParentBytecode), "Round-trip parent bytecode changed.");
        Require(decoded.RootRenderConfiguration.SequenceEqual(package.RootRenderConfiguration), "Round-trip root render configuration changed.");
        Require(decoded.RootGpuPrograms.SequenceEqual(EffectiveGpuPrograms(package.RootGpuPrograms)), "Round-trip root GPU programs changed.");
        Require(JsonSerializer.SerializeToUtf8Bytes(decoded.RootGpuContainers).SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers)), "Round-trip root GPU containers changed.");
        Require(decoded.Templates.Count == package.Templates.Count, "Round-trip template count changed.");
        foreach (var pair in decoded.Templates.Zip(package.Templates))
        {
            Require(pair.First.Bytecode.SequenceEqual(pair.Second.Bytecode), "Round-trip template bytecode changed.");
            Require(pair.First.RenderConfiguration.SequenceEqual(pair.Second.RenderConfiguration), "Round-trip template render configuration changed.");
            Require(pair.First.GpuPrograms.SequenceEqual(EffectiveGpuPrograms(pair.Second.GpuPrograms)), "Round-trip template GPU programs changed.");
            Require(pair.First.CpuPrograms.SequenceEqual(pair.Second.CpuPrograms), "Round-trip template CPU programs changed.");
        }
        Require(decoded.ParentBytecode.SequenceEqual(package.ParentBytecode) &&
            decoded.RootRenderConfiguration.SequenceEqual(package.RootRenderConfiguration) &&
            decoded.RootGpuPrograms.SequenceEqual(EffectiveGpuPrograms(package.RootGpuPrograms)) &&
            JsonSerializer.SerializeToUtf8Bytes(decoded.RootGpuContainers)
                .SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers)) &&
            decoded.AutoDestroyWhenIdle == package.AutoDestroyWhenIdle &&
            decoded.HasDeferredSignals == package.HasDeferredSignals &&
            decoded.HasChildDeferredSignals == package.HasChildDeferredSignals &&
            decoded.OnStartNodeId == package.OnStartNodeId &&
            decoded.OnDestroyNodeId == package.OnDestroyNodeId &&
            decoded.Templates.Count == package.Templates.Count &&
            decoded.Templates.Zip(package.Templates).All(pair =>
                pair.First.ContainerId == pair.Second.ContainerId &&
                pair.First.SignalTypeId == pair.Second.SignalTypeId &&
                pair.First.Bytecode.SequenceEqual(pair.Second.Bytecode) &&
                pair.First.RenderConfiguration.SequenceEqual(pair.Second.RenderConfiguration) &&
                pair.First.GpuPrograms.SequenceEqual(EffectiveGpuPrograms(pair.Second.GpuPrograms)) &&
                pair.First.ParentContainerId == pair.Second.ParentContainerId &&
                pair.First.CpuPrograms.SequenceEqual(pair.Second.CpuPrograms) &&
                pair.First.Inputs.SequenceEqual(pair.Second.Inputs) &&
                SameOptional(pair.First.Outputs, pair.Second.Outputs) &&
                SameOptional(pair.First.LiveInputs, pair.Second.LiveInputs) &&
                SameOptional(pair.First.CapturedInputs, pair.Second.CapturedInputs) &&
                SameOptional(pair.First.SignalInputs, pair.Second.SignalInputs) &&
                SameOptional(pair.First.SignalOutputs, pair.Second.SignalOutputs) &&
                pair.First.Lifecycle == pair.Second.Lifecycle &&
                JsonSerializer.SerializeToUtf8Bytes(pair.First.GpuContainers)
                    .SequenceEqual(JsonSerializer.SerializeToUtf8Bytes(pair.Second.GpuContainers))) &&
            SameGameIoPorts(decoded.GameIoPorts, package.GameIoPorts) &&
            decoded.DestroyRoutes.Count == package.DestroyRoutes.Count &&
            decoded.DestroyRoutes.Zip(package.DestroyRoutes).All(pair =>
                pair.First.SourceContainerId == pair.Second.SourceContainerId &&
                pair.First.TargetContainerId == pair.Second.TargetContainerId &&
                pair.First.DelayNodeId == pair.Second.DelayNodeId &&
                pair.First.Captures.SequenceEqual(pair.Second.Captures)) &&
            decoded.SignalRoutes.SequenceEqual(package.SignalRoutes),
            "Portable package round-trip changed compiled lifecycle data.");
        Reject(() => SpawnableGroupPackageBinary.Deserialize(binary.AsSpan(0, binary.Length - 1)),
            "truncated portable package");
        var truncatedRoot = binary.AsSpan(0, binary.Length - 1).ToArray();
        BinaryPrimitives.WriteUInt64LittleEndian(truncatedRoot.AsSpan(8), (ulong)truncatedRoot.Length);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(truncatedRoot), "truncated root payload");
        var unsupportedVersion = binary.ToArray();
        unsupportedVersion[4] = 255;
        Reject(() => SpawnableGroupPackageBinary.Deserialize(unsupportedVersion), "unknown portable package format");
        var futureVersion = binary.ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(futureVersion.AsSpan(4), 7);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(futureVersion),
            "future package version must not be interpreted as the current payload");
        var invalidBoolean = binary.ToArray();
        invalidBoolean[28] = 2; // autoDestroyWhenIdle, after the header and the empty target engine
        Reject(() => SpawnableGroupPackageBinary.Deserialize(invalidBoolean), "invalid portable package boolean");
        var invalidRootPrograms = binary.ToArray();
        invalidRootPrograms[RootGpuProgramsOffset(package) + sizeof(int)] = 0xff;
        Reject(() => SpawnableGroupPackageBinary.Deserialize(invalidRootPrograms), "invalid root GPU program UTF-8");
        if (package.Templates.Count != 0)
        {
            // Template GPU program blobs follow the root one; corrupt the last byte of the last template's blob.
            var end = RootGpuProgramsOffset(package) + sizeof(int) + EffectiveGpuPrograms(package.RootGpuPrograms).Length;
            foreach (var template in package.Templates)
                end += sizeof(int) + EffectiveGpuPrograms(template.GpuPrograms).Length;
            var invalidTemplatePrograms = binary.ToArray();
            invalidTemplatePrograms[end - 1] = 0xff;
            Reject(() => SpawnableGroupPackageBinary.Deserialize(invalidTemplatePrograms), "invalid template GPU program UTF-8");
        }
        return binary;
    }

    private static byte[] VerifyOlderContainerRejected(SpawnableGroupPackage package)
    {
        var current = SpawnableGroupPackageBinary.Serialize(package);
        var rootGpuContainers = JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers);
        var rootTailBytes = sizeof(int) + package.RootRenderConfiguration.Length +
            sizeof(int) + rootGpuContainers.Length + TailProgramBytes(package);
        var legacy = current.AsSpan(0, current.Length - rootTailBytes).ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(legacy.AsSpan(4), 2);
        BinaryPrimitives.WriteUInt64LittleEndian(legacy.AsSpan(8), (ulong)legacy.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(legacy.AsSpan(16), 9);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(legacy), "older container (no root render tail)");
        var mixed = legacy.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(mixed.AsSpan(16), SpawnableGroupPackage.FormatVersion);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(mixed), "mismatched container/package versions");
        return legacy;
    }

    private static byte[] VerifyOlderTailRejected(SpawnableGroupPackage package)
    {
        var current = SpawnableGroupPackageBinary.Serialize(package);
        var tailBytes = TailProgramBytes(package);
        var legacy = current.AsSpan(0, current.Length - tailBytes).ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(legacy.AsSpan(4), 3);
        BinaryPrimitives.WriteUInt64LittleEndian(legacy.AsSpan(8), (ulong)legacy.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(legacy.AsSpan(16), 10);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(legacy), "older container (no program tail)");
        return legacy;
    }

    private static int TailProgramBytes(SpawnableGroupPackage package) =>
        sizeof(int) + EffectiveGpuPrograms(package.RootGpuPrograms).Length +
        package.Templates.Sum(template => sizeof(int) + EffectiveGpuPrograms(template.GpuPrograms).Length);

    private static byte[] EffectiveGpuPrograms(byte[] bytes) => bytes.Length == 0 ? EmptyGpuPrograms : bytes;

    // The root GPU program blob (length, then bytes) is the first program blob written; CPU program blobs follow
    // the GPU ones, so the offset is found in the serialized package rather than counted from its end.
    private static int RootGpuProgramsOffset(SpawnableGroupPackage package)
    {
        var binary = SpawnableGroupPackageBinary.Serialize(package);
        var programs = EffectiveGpuPrograms(package.RootGpuPrograms);
        var blob = new byte[sizeof(int) + programs.Length];
        BinaryPrimitives.WriteInt32LittleEndian(blob, programs.Length);
        programs.CopyTo(blob, sizeof(int));
        var offset = binary.AsSpan().IndexOf(blob);
        if (offset < 0) throw new InvalidOperationException("The root GPU program blob is missing from the package.");
        return offset;
    }

    private static byte[] VerifyRootPayloads()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        void Draw(string asset)
        {
            var draw = DrawJson.PlacedModel(graph, asset).Placement;
            var position = graph.CreateNode(GraphNodeKind.FloatX3);
            Require(graph.TryConnectNodes(position, draw, out _, "position"),
                "Could not connect the render fixture's runtime position.");
        }
        Draw("/Engine/BasicShapes/Cube.Cube");
        var ordinary = graph.CreateNode(GraphNodeKind.GraphGroup);
        graph.EnterGraph(ordinary);
        Draw("/Engine/BasicShapes/Cube.Cube");
        var rootGpu = DrawGpu([1, 2, 3]);
        graph.NavigateToGraph(0);
        var template = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        graph.EnterGraph(template);
        Draw("/Engine/BasicShapes/Sphere.Sphere");
        var childGpu = DrawGpu([4, 5, 6]);
        graph.NavigateToGraph(0);
        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        using var rootRender = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(rootRender.RootElement.GetProperty("cpuParticles").GetArrayLength() == 2 &&
            !rootRender.RootElement.GetRawText().Contains("Sphere", StringComparison.Ordinal) &&
            package.RootGpuContainers.Select(node => node.Id).SequenceEqual([rootGpu]) &&
            package.Templates.Single().GpuContainers.Select(node => node.Id).SequenceEqual([childGpu]),
            "Root payloads lost ordinary Group contents or included Spawnable template contents.");
        Guid DrawGpu(double[] translation)
        {
            var transform = graph.CreateNode(new("Transform"));
            graph.SetParameter(transform, "position", JsonSerializer.SerializeToElement(translation));
            var gpu = graph.CreateNode(new("GpuParticle"));
            Require(graph.TryConnectNodes(transform, gpu, out _, "drawMatrix", "value"),
                "The GPU Draw Matrix pin did not accept a Matrix.");
            return gpu.Id;
        }
        void VerifySourceIds(byte[] render, byte[] bytecode, Guid expectedGpu, byte[] otherBytecode)
        {
            using var scene = JsonDocument.Parse(render);
            foreach (var draw in scene.RootElement.GetProperty("cpuParticles").EnumerateArray())
                foreach (var row in draw.GetProperty("drawMatrixRowNodeIds").EnumerateArray())
                    Require(bytecode.AsSpan().IndexOf(row.GetGuid().ToByteArray(bigEndian: true)) >= 0,
                        "Render binding references a source missing from its own runtime program.");
            var transform = scene.RootElement.GetProperty("gpuDrawTransforms").EnumerateArray().Single();
            var rows = transform.GetProperty("rowNodeIds").EnumerateArray()
                .Select(row => row.GetGuid().ToByteArray(bigEndian: true)).ToArray();
            Require(transform.GetProperty("nodeId").GetGuid() == expectedGpu && rows.Length == 4 &&
                rows.All(row => bytecode.AsSpan().IndexOf(row) >= 0 && otherBytecode.AsSpan().IndexOf(row) < 0),
                "GPU draw transform rows must only reference the owning program.");
        }
        var templatePackage = package.Templates.Single();
        VerifySourceIds(package.RootRenderConfiguration, package.ParentBytecode, rootGpu, templatePackage.Bytecode);
        VerifySourceIds(templatePackage.RenderConfiguration, templatePackage.Bytecode, childGpu, package.ParentBytecode);
        var pending = LiberaFxMcpTools.CompileSpawnable(new ActiveGraphProvider(graph));
        Dispatcher.UIThread.RunJobs();
        using var mcp = JsonDocument.Parse(pending.GetAwaiter().GetResult());
        Require(Convert.FromBase64String(mcp.RootElement.GetProperty("rootRenderConfigurationBase64").GetString()!)
                .SequenceEqual(package.RootRenderConfiguration) &&
            Convert.FromBase64String(mcp.RootElement.GetProperty("rootGpuProgramsBase64").GetString()!)
                .SequenceEqual(package.RootGpuPrograms) &&
            Convert.FromBase64String(mcp.RootElement.GetProperty("templates")[0]
                .GetProperty("gpuProgramsBase64").GetString()!)
                .SequenceEqual(package.Templates.Single().GpuPrograms) &&
            mcp.RootElement.GetProperty("rootGpuContainers").GetArrayLength() == 1,
            "MCP compilation dropped root payloads.");
        return Verify(package);
    }

    private static byte[] VerifyGpuPrograms()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var rootGpu = graph.CreateNode(new("GpuParticle")).Id;
        var ordinary = graph.CreateNode(GraphNodeKind.GraphGroup);
        graph.EnterGraph(ordinary);
        var nestedRootGpu = graph.CreateNode(new("GpuParticle")).Id;
        graph.NavigateToGraph(0);
        var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        graph.EnterGraph(spawnable);
        var templateGpu = graph.CreateNode(new("GpuParticle")).Id;
        _ = graph.CreateNode(new("LifeTime"));
        graph.NavigateToGraph(0);

        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        using var rootPayload = JsonDocument.Parse(package.RootGpuPrograms);
        using var templatePayload = JsonDocument.Parse(package.Templates.Single().GpuPrograms);
        var rootPrograms = rootPayload.RootElement.GetProperty("programs").EnumerateArray().ToArray();
        var templatePrograms = templatePayload.RootElement.GetProperty("programs").EnumerateArray().ToArray();
        Require(rootPayload.RootElement.GetProperty("version").GetInt32() == LiberaFx.Models.FormatVersions.GpuExecutablePayload &&
            rootPrograms.Length == 2 && templatePrograms.Length == 1 &&
            rootPrograms.Select(program => program.GetProperty("nodeId").GetGuid()).ToHashSet()
                .SetEquals([rootGpu, nestedRootGpu]) &&
            templatePrograms[0].GetProperty("nodeId").GetGuid() == templateGpu &&
            package.RootGpuContainers.Select(node => node.Id).ToHashSet().SetEquals([rootGpu, nestedRootGpu]) &&
            package.Templates.Single().GpuContainers.Select(node => node.Id).SequenceEqual([templateGpu]),
            "Executable GPU payloads mixed root and Spawnable ownership or lost nested root GPU nodes.");
        var overLimit = new GraphSnapshot(Enumerable.Range(0, 17).Select(_ =>
            new GraphNodeSnapshot(Guid.NewGuid(), new("GpuParticle"), "GPU", 0, 0,
                "GpuParticle", GraphPortCategory.Parameter)).ToArray(), []);
        Reject(() => _ = GpuProgramDeliveryService.CreateExecutablePayload(overLimit),
            "more than 16 executable GPU programs in one scope");
        // A GPU particle with no engine resource references is valid: textures reach particles through materials.

        foreach (var item in rootPrograms.Concat(templatePrograms))
        {
            var delivery = item.GetProperty("delivery");
            using var canonical = JsonDocument.Parse(delivery.GetProperty("canonicalJson").GetString()!);
            var metadata = delivery.GetProperty("metadata");
            // One delivery for every engine: register packets for the shared interpreter, no per-engine shader.
            Require(!item.TryGetProperty("unityMetadataJson", out _) && !item.TryGetProperty("unityShaderSource", out _) &&
                !delivery.TryGetProperty("shaderSource", out _) && !metadata.TryGetProperty("sourceHash", out _) &&
                canonical.RootElement.GetProperty("id").GetString() == metadata.GetProperty("programId").GetString() &&
                delivery.GetProperty("registerKernels").GetArrayLength() > 0,
                "GPU programs must carry one engine-neutral delivery of register packets.");
        }
        return Verify(package);
    }

    private static (SpawnableGroupPackage Package, byte[] Identities) CreateAdapterFixture(bool includeGpu,
        bool includeMaterials = false, List<(string Name, SpawnableGroupPackage Package)>? batchVariants = null)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var signal = graph.CreateNode(GraphNodeKind.Signal);
        var rootPosition = graph.CreateNode(GraphNodeKind.FloatX3);
        var (rootDraw, _, rootPlacement) = DrawJson.PlacedModel(graph, "/Engine/BasicShapes/Cube.Cube");
        var material = new EngineAsset("/Game/FX/ModelMaterial", "Godot material", "material", "Godot", Materials:
            [new(0, "/Game/FX/ModelMaterial", "Godot material",
                [new("strength", "scalar", JsonSerializer.SerializeToElement(0.75)),
                 new("effect_color", "vector", JsonSerializer.SerializeToElement(new[] { 0.25, 0.5, 0.75, 1 })),
                 new("effect_texture", "texture", JsonSerializer.SerializeToElement("/Game/FX/MaterialTexture"))])]);
        if (includeMaterials)
        {
            graph.AssignRenderMaterial(rootDraw, material, 0);
        }
        Require(graph.TryConnectNodes(rootPosition, rootPlacement, out _, "position"),
            "Could not connect the adapter fixture's root constant position.");

        var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(graph.TryConnectNodes(signal, spawnable, out _, "spawn"),
            "Could not connect the adapter fixture's root Signal to its Spawnable.");
        Require(graph.EnterGraph(spawnable), "Could not enter the adapter fixture's Spawnable.");
        var lifeTime = graph.CreateNode(new("LifeTime"));
        graph.SetParameter(lifeTime, "seconds", JsonSerializer.SerializeToElement(2d));
        var time = graph.CreateNode(GraphNodeKind.Time);
        var vector = graph.CreateNode(new("ScalarToVector3"));
        var (templateDraw, _, templatePlacement) = DrawJson.PlacedModel(graph, "/Engine/BasicShapes/Cube.Cube");
        if (includeMaterials)
        {
            graph.AssignRenderMaterial(templateDraw, material, 0);
            Require(graph.TryConnectNodes(time, templateDraw, out _,
                templateDraw.InputPorts.Single(port => port.Name == "strength").Id),
                "Could not connect the material fixture's child-local strength.");
        }
        Require(graph.TryConnectNodes(time, vector, out _, "a") &&
            graph.TryConnectNodes(vector, templatePlacement, out _, "position"),
            "Could not connect the adapter fixture's template time-to-position chain.");
        Guid? gpuNodeId = null;
        if (includeGpu) gpuNodeId = graph.CreateNode(new("GpuParticle")).Id;
        graph.NavigateToGraph(0);

        var package = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
        if (batchVariants is not null)
        {
            // Godot batching smokes (same identities as adapter.lfxp): a second root model with its own
            // mesh at x = 3.5, then the root Cube mirrored by a draw-local scale of (-1, 1, 1).
            var (_, _, extraPlacement) = DrawJson.PlacedModel(graph, "/Game/Tests/Transparent");
            graph.SetParameter(extraPlacement, "position", JsonSerializer.SerializeToElement(new[] { 3.5, 0, 0 }));
            batchVariants.Add(("opaque-batch", SpawnableGroupPackage.Compile(graph.CreateSnapshot())));
            graph.SetParameter(rootPlacement, "scale", JsonSerializer.SerializeToElement(new[] { -1d, 1, 1 }));
            batchVariants.Add(("opaque-mirrored-local", SpawnableGroupPackage.Compile(graph.CreateSnapshot())));
            graph.SetParameter(rootPlacement, "scale", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1 }));
            // Per-particle mirroring: the root Cube's Render Graph scales its model by (-1, 1, 1), so its
            // placement inside the Direct Draw's MultiMesh has a negative determinant.
            batchVariants.Add(("model-mirrored-render", SpawnableGroupPackage.Compile(MirrorRenderScale(graph.CreateSnapshot(), DrawJson.DirectDrawOf(graph, rootDraw).Id))));
        }
        var identities = JsonSerializer.SerializeToUtf8Bytes(new
        {
            rootSignalNodeId = signal.Id,
            rootDrawNodeId = rootDraw.Id,
            spawnableContainerId = spawnable.Id,
            templateDrawNodeId = templateDraw.Id,
            lifeTimeNodeId = lifeTime.Id,
            timeNodeId = time.Id,
            vectorNodeId = vector.Id,
            gpuNodeId
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        return (package, identities);
    }

    // The Direct Draw drawId's model renderer gets a Render Graph scale of (-1, 1, 1).
    private static GraphSnapshot MirrorRenderScale(GraphSnapshot graph, Guid drawId)
    {
        var vector = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.FloatX3);
        GraphNodeSnapshot Renderer(GraphNodeSnapshot renderer)
        {
            if (renderer.ChildGraph is not { } render || render.Nodes.All(node => node.Kind.Value != RenderGraphSchema.OutputKind)) return renderer;
            var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var scale = new GraphNodeSnapshot(Guid.NewGuid(), vector.Kind, "Mirror scale", 400, 600, vector.PortType, vector.PortCategory,
                Parameters: [new("value", "vector3", JsonSerializer.SerializeToElement(new[] { -1d, 1, 1 }))]);
            return renderer with { ChildGraph = render with
            {
                Nodes = [.. render.Nodes, scale],
                Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "scale")),
                    new(scale.Id, output.Id, "scale")]
            } };
        }
        var mirrored = 0;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.Id != drawId || node.ChildGraph is not { } child) return node;
            mirrored++;
            return node with { ChildGraph = child with { Nodes = child.Nodes.Select(Renderer).ToArray() } };
        }).ToArray();
        Require(mirrored == 1, "The mirrored-render fixture needs the root Direct Draw.");
        return graph with { Nodes = nodes };
    }

    private static byte[] CreateTemplateGameIoFixture()
    {
        var inputDefinition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.InputProperty);
        var input = new GraphNodeSnapshot(Guid.NewGuid(), inputDefinition.Kind, inputDefinition.Name, 0, 0,
            inputDefinition.PortType, inputDefinition.PortCategory, Parameters:
            [
                new("name", "string", JsonSerializer.SerializeToElement("template-input")),
                new("valueType", "int", JsonSerializer.SerializeToElement(0))
            ]);
        var child = new GraphSnapshot([input], []);
        var program = VfxProgram.Compile(child);
        var rootProgram = VfxProgram.Compile(new GraphSnapshot([], []));
        var template = new SpawnableTemplate(Guid.NewGuid(), Guid.NewGuid(), program.ToBinary(),
            [], [], []);
        return SpawnableGroupPackageBinary.Serialize(new SpawnableGroupPackage(rootProgram.ToBinary(), [template]));
    }

    private static SpawnableGroupPackage CreateGodotFlowMapFixture()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var gpu = graph.CreateNode(new("GpuParticle"));
        var state = GpuParticleEditorService.ReadState(gpu);
        const string resourceId = "godotFlowMap";
        var resources = state.Program.Resources.Append(new ResourceDeclaration
        {
            Id = resourceId, Kind = ResourceKind.FlowMap2D, Width = 2, Height = 2, FlowMap = new()
        }).ToList();
        var spawn = state.Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Spawn);
        var replacement = GpuDsl.Compile(
            "@Position = sampleFlowMap(\"godotFlowMap\", float3(0, 0, 1));" +
            "@Size = sampleFlowMap(\"godotFlowMap\", float2(2, -1));",
            spawn.Id, spawn.Stage, resources: resources);
        var paths = new Dictionary<string, string>(state.ResourceAssetPaths)
        {
            [resourceId] = "/Game/FX/T_GodotFlow.T_GodotFlow"
        };
        graph.SetParameter(gpu, GpuParticleEditorService.ParameterId, JsonSerializer.SerializeToElement(state with
        {
            ResourceAssetPaths = paths,
            Program = state.Program with
            {
                Resources = resources,
                Kernels = state.Program.Kernels.Select(kernel => kernel == spawn ? replacement : kernel).ToList()
            }
        }, GpuParticleEditorService.Json));
        return SpawnableGroupPackage.Compile(graph.CreateSnapshot());
    }

    // Every renderer card in the graph (child graphs included) gets this Fixed box centre.
    private static GraphSnapshot WithRendererBoundsCenter(GraphSnapshot graph, double[] center)
    {
        var value = new NodeParameterSnapshot(RendererBounds.CenterParameterId, "vector3", JsonSerializer.SerializeToElement(center));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 }
                ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != value.Id), value] }
                : node.ChildGraph is { } child ? node with { ChildGraph = WithRendererBoundsCenter(child, center) } : node).ToArray()
        };
    }

    private static (SpawnableGroupPackage Package, byte[] Identities) CreateGpuSpawnableFixture(
        bool includeDrawMatrix = false)
    {
        // Neither fixture auto-destroys: the Godot scope smoke keeps its controller after the child retires, and with
        // AutoDestroyWhenIdle a root that only spawns a GPU child counts as idle at once and ends that child in the
        // frame it spawned (Unity's LiberaFxSpawnableGpuIntegrationVerification inspects the live child scope).
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { AutoDestroyWhenIdle = false };
        var onStart = graph.CreateNode(new("OnStart"));
        var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(graph.TryConnectNodes(onStart, spawnable, out _, "spawn", "then") &&
            graph.EnterGraph(spawnable),
            "Could not connect On Start to the finite GPU Spawnable.");
        var lifeTime = graph.CreateNode(new("LifeTime"));
        graph.SetParameter(lifeTime, "seconds", JsonSerializer.SerializeToElement(2d));
        var gpu = graph.CreateNode(new("GpuParticle"));
        if (includeDrawMatrix)
        {
            var transform = graph.CreateNode(new("Transform"));
            graph.SetParameter(transform, "position", JsonSerializer.SerializeToElement(new[] { 250d, 0, 0 }));
            Require(graph.TryConnectNodes(transform, gpu, out _, "drawMatrix", "value"),
                "The Godot GPU fixture could not connect its child Draw Matrix.");
        }
        graph.NavigateToGraph(0);
        // The Fixed box is in the scope owner's space, not the Draw Matrix's (bounds.md §1): the moved particles need
        // a box around x = 250, or the engine culls them.
        var snapshot = includeDrawMatrix ? WithRendererBoundsCenter(graph.CreateSnapshot(), [250d, 0, 0]) : graph.CreateSnapshot();
        var package = SpawnableGroupPackage.Compile(snapshot);
        Require(package.OnStartNodeId == onStart.Id && package.RootGpuContainers.Count == 0 &&
            package.Templates.Single().GpuContainers.Select(node => node.Id).SequenceEqual([gpu.Id]),
            "GPU Spawnable fixture must start one finite GPU template and keep root GPU empty.");
        using var configuration = JsonDocument.Parse(package.Templates.Single().RenderConfiguration);
        Require(configuration.RootElement.TryGetProperty("gpuDrawTransforms", out _) == includeDrawMatrix,
            "The GPU Draw Matrix metadata must match whether the pin is connected.");
        var identities = JsonSerializer.SerializeToUtf8Bytes(new
        {
            onStartNodeId = onStart.Id,
            spawnableContainerId = spawnable.Id,
            lifeTimeNodeId = lifeTime.Id,
            gpuNodeId = gpu.Id,
            lifeTimeSeconds = 2
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        return (package, identities);
    }

    private static SpawnableGroupPackage CreateMetadataFixture()
    {
        var containerId = Guid.Parse("10000000-0000-0000-0000-000000000001");
        var targetContainerId = Guid.Parse("10000000-0000-0000-0000-000000000002");
        var typeId = Guid.Parse("20000000-0000-0000-0000-000000000001");
        var nodeId = Guid.Parse("30000000-0000-0000-0000-000000000001");
        var sourceNodeId = Guid.Parse("30000000-0000-0000-0000-000000000002");
        var routeCapture = new SpawnableRouteCapture(nodeId, 1, containerId, sourceNodeId, 3);
        var template = new SpawnableTemplate(containerId, typeId, [1, 2, 3],
            [new("color", nodeId, "Color", 4, true, true)], [4, 5], [],
            new(nodeId, sourceNodeId, nodeId), [new("out", sourceNodeId, "Color")],
            [routeCapture], [new(nodeId, 1, null, sourceNodeId, 0)],
            [new("signal-in", nodeId, sourceNodeId)], [new("signal-out", sourceNodeId)]);
        return new([6, 7, 8], [template])
        {
            AutoDestroyWhenIdle = false,
            HasDeferredSignals = true,
            HasChildDeferredSignals = true,
            OnStartNodeId = nodeId,
            OnDestroyNodeId = sourceNodeId,
            RootRenderConfiguration = [11, 12],
            GameIoPorts =
            [
                new(nodeId, "input-signal", GameIoPortKind.InputSignal, 0, false, [sourceNodeId]),
                new(sourceNodeId, "output-color", GameIoPortKind.OutputProperty, 4, true)
            ],
            DestroyRoutes = [new(containerId, targetContainerId, [routeCapture], sourceNodeId)],
            SignalRoutes = [new(containerId, nodeId, sourceNodeId)]
        };
    }

    private static void Reject(Action action, string name)
    {
        try { action(); } catch (InvalidDataException) { return; }
        throw new InvalidOperationException($"Unsupported {name} was accepted.");
    }

    private static bool SameOptional<T>(IReadOnlyList<T>? first, IReadOnlyList<T>? second) =>
        first is null ? second is null : second is not null && first.SequenceEqual(second);

    private static bool SameGameIoPorts(IReadOnlyList<GameIoPort> first, IReadOnlyList<GameIoPort> second) =>
        first.Count == second.Count && first.Zip(second).All(pair =>
            pair.First.NodeId == pair.Second.NodeId &&
            pair.First.Name == pair.Second.Name &&
            pair.First.Kind == pair.Second.Kind &&
            pair.First.Width == pair.Second.Width &&
            pair.First.IsColor == pair.Second.IsColor &&
            SameOptional(pair.First.RuntimeNodeIds, pair.Second.RuntimeNodeIds));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
