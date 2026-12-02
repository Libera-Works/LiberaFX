using System.Text.Json;
using System.Text;
using System.Buffers.Binary;
using System.Security.Cryptography;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Main;
using LibraGpu.Core;

// Parent test runner must call Run(); this file does not start an editor or engine.
internal static class ResourceIdentityTests
{
    public static void Run()
    {
        var projectA = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        var projectB = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        var unity = new EngineProjectIdentity("Unity", Guid.NewGuid());
        var modelA = Guid.NewGuid();
        var modelB = Guid.NewGuid();
        var material = Guid.NewGuid();
        var parameter = Guid.NewGuid();
        var nodeId = Guid.NewGuid();
        var sourceId = Guid.NewGuid();
        const string sharedPath = "/Game/Models/Shared.Shared";
        const string oldPath = "/Game/Models/Old.Old";
        var asset = new EngineAsset(oldPath, "Old", "model", "Unreal", Materials:
        [
            new(0, "/Game/Materials/Old.Old", "Old", [
                new("OldName", "scalar", JsonSerializer.SerializeToElement(0.25))
            ])
        ]);
        var schema = RenderNodeSchema.Encode(asset);
        var pin = RenderNodeSchema.Describe(schema).Single().Id;
        var modelDef = GraphNodeDefinition.All.Single(item => item.TypeName == "ModelDraw");
        var sourceDef = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.Float);
        var source = new GraphNodeSnapshot(sourceId, sourceDef.Kind, "Source", 0, 0,
            sourceDef.PortType, sourceDef.PortCategory);
        var node = new GraphNodeSnapshot(nodeId, modelDef.Kind, "Model", 100, 0,
            modelDef.PortType, modelDef.PortCategory, Parameters:
            [
                new("assetPath", "string", JsonSerializer.SerializeToElement(oldPath)),
                new("materialSchema", "string", JsonSerializer.SerializeToElement(schema)),
                new(pin, "float", JsonSerializer.SerializeToElement(0.85))
            ]);
        var graph = new GraphSnapshot([source, node], [new(sourceId, nodeId, pin)]);
        var document = new ResourceIdentityDocument(1,
        [
            new(modelA, "model", "Model A"), new(modelB, "model", "Model B"),
            new(material, "material", "Material", [
                new(parameter, "scalar", "Opacity", JsonSerializer.SerializeToElement(0.25),
                    JsonSerializer.SerializeToElement(0.0), JsonSerializer.SerializeToElement(1.0))
            ])
        ],
        [
            new(projectA, modelA, "model", new("unreal.object-path", sharedPath)),
            new(projectB, modelB, "model", new("unreal.object-path", sharedPath)),
            new(unity, modelA, "model", new("unity.addressable", "my-key")),
            new(projectA, material, "material", new("unreal.object-path", "/Game/Materials/New.New"))
        ],
        [
            new(projectA, material, parameter, "scalar",
                new("unreal.material-parameter.v1", """{"name":"Renamed","association":2,"index":-1}"""))
        ],
        [new(nodeId, "assetPath", modelA), new(nodeId, "material:0", material)],
        [new(nodeId, pin, material, parameter)]);
        using var store = new MemoryStream();
        ResourceIdentityStore.Write(store, document);
        store.Position = 0;
        document = ResourceIdentityStore.Read(store);
        var probe = new Probe();
        var resolverA = new ResourceIdentityResolver(document, projectA, probe);
        var resolverB = new ResourceIdentityResolver(document, projectB, probe);
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.Resolved, "A mapping");
        Require(resolverB.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.Unregistered, "Same path is not a cross-project mapping");
        Require(resolverA.ResolveResource(modelB, "model").Status == ResourceResolutionStatus.Unregistered, "Same path is not identity");
        Require(resolverB.ResolveResource(modelB, "model").Status == ResourceResolutionStatus.Resolved, "B mapping");
        Require(new ResourceIdentityResolver(document, unity, probe).ResolveResource(modelA, "model").Status ==
            ResourceResolutionStatus.Resolved, "Unity opaque mapping");
        Require(resolverA.ResolveResource(modelA, "texture").Status == ResourceResolutionStatus.TypeMismatch, "Use kind");
        probe.Online = false;
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.Offline, "Offline");
        probe.Online = true;
        probe.Status = ResourceResolutionStatus.Missing;
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.Missing, "Missing");
        probe.Status = ResourceResolutionStatus.QueryFailure;
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.QueryFailure, "Query failure");
        probe.Status = ResourceResolutionStatus.Resolved;
        probe.Throw = true;
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.QueryFailure, "Adapter exception");
        probe.Throw = false;
        probe.ActualKind = "texture";
        Require(resolverA.ResolveResource(modelA, "model").Status == ResourceResolutionStatus.TypeMismatch, "Adapter kind");
        probe.ActualKind = null;
        VerifyPrivateRibbonMaterialDelivery(document, projectA, projectB, probe, nodeId, material);
        VerifyPrivateGpuRibbonDelivery(document, projectA, projectB, probe, material);
        VerifyPrivateCpuRibbonInputRejection(document, projectA, probe, material);
        VerifyPrivateCpuDirectMaterialDelivery(document, projectA, projectB, probe, material);
        WriteCompilerFixtureWhenRequested();

        var before = JsonSerializer.Serialize(graph);
        using var legacy = JsonDocument.Parse(RenderProgramBindings.CreateScene(graph, 1));
        using var mapped = JsonDocument.Parse(RenderProgramBindings.CreateScene(graph, 1, new ResourceIdentityRenderContext(resolverA)));
        var oldNode = legacy.RootElement.GetProperty("nodes")[0];
        var newNode = mapped.RootElement.GetProperty("nodes")[0];
        Require(oldNode.GetProperty("assetPath").GetString() == oldPath, "Legacy path");
        Require(newNode.GetProperty("assetPath").GetString() == sharedPath, "Resolved path");
        Require(newNode.GetProperty("materials")[0].GetProperty("path").GetString() == "/Game/Materials/New.New", "Material path");
        var input = newNode.GetProperty("inputs").EnumerateArray().Single(item => item.GetProperty("id").GetString() == pin);
        Require(input.GetProperty("sourceNodeId").GetGuid() == sourceId &&
            input.GetProperty("defaults")[0].GetDouble() == 0.85 &&
            input.GetProperty("materialParameter").GetProperty("name").GetString() == "Renamed",
            "Mapped parameter keeps pin, wire and value");
        Require(JsonSerializer.Serialize(graph) == before, "Resolution must not migrate or rewrite the graph");
        var embedded = new EmbeddedResourceIdentities(1,
            [new("assetPath", modelA), new("material:0", material)], [new(pin, material, parameter)]);
        var embeddedNode = node with
        {
            Parameters = [.. node.Parameters!,
                new(ResourceIdentityExport.EmbeddedParameterId, ResourceIdentityExport.EmbeddedParameterType,
                    JsonSerializer.SerializeToElement(embedded))]
        };
        var embeddedGraph = graph with { Nodes = [source, embeddedNode] };
        GraphValidator.ValidateDocument(embeddedGraph);
        var embeddedBefore = JsonSerializer.Serialize(embeddedGraph);
        var materialBinding = document.ResourceBindings.Single(item => item.Project == projectA && item.ResourceId == material).Binding;
        var parameterBinding = document.ParameterBindings.Single().Binding;
        var snapshot = new ResourceBindingSnapshot(1, projectA, true,
        [
            new(document.ResourceBindings.Single(item => item.Project == projectA && item.ResourceId == modelA).Binding,
                ResourceResolutionStatus.Resolved, "model"),
            new(materialBinding, ResourceResolutionStatus.Resolved, "material")
        ],
        [new(materialBinding, parameterBinding, ResourceResolutionStatus.Resolved, "scalar")]);
        var embeddedMap = document with { Uses = [], ParameterUses = [] };
        using var manifest = JsonDocument.Parse(ResourceIdentityExport.CreateManifest(embeddedGraph, embeddedMap,
            projectA, new ResourceIdentitySnapshotProbe(snapshot)));
        var manifestInput = manifest.RootElement.GetProperty("renderConfiguration").GetProperty("nodes")[0]
            .GetProperty("inputs").EnumerateArray().Single(item => item.GetProperty("id").GetString() == pin);
        Require(manifest.RootElement.GetProperty("parameterUses")[0].GetProperty("parameterId").GetGuid() == parameter &&
            manifestInput.GetProperty("sourceNodeId").GetGuid() == sourceId &&
            manifestInput.GetProperty("defaults")[0].GetDouble() == 0.85 &&
            manifestInput.GetProperty("materialParameter").GetProperty("name").GetString() == "Renamed",
            "Embedded identities must survive export without losing the legacy pin, wire or value.");
        Require(JsonSerializer.Serialize(embeddedGraph) == embeddedBefore, "Embedded export changed its input.");
        var moved = document with
        {
            ResourceBindings = document.ResourceBindings.Select(binding =>
                binding.Project == projectA && binding.ResourceId == modelA
                    ? binding with { Binding = new("unreal.object-path", "/Game/Moved/M.M") } : binding).ToArray()
        };
        var movedResult = new ResourceIdentityResolver(moved, projectA, probe).ResolveResource(modelA, "model");
        Require(movedResult.Binding?.Value == "/Game/Moved/M.M" && modelA == moved.Resources[0].Id, "Move preserves identity");
        var withoutParameter = document with { ParameterBindings = [] };
        Require(new ResourceIdentityResolver(withoutParameter, projectA, probe).ResolveParameter(material, parameter, "scalar").Status ==
            ResourceResolutionStatus.Unregistered, "Parameter requires explicit mapping");
        try
        {
            _ = RenderProgramBindings.CreateScene(graph, 1,
                new ResourceIdentityRenderContext(new ResourceIdentityResolver(withoutParameter, projectA, probe)));
            throw new Exception("Unregistered parameter was silently delivered.");
        }
        catch (InvalidDataException) { }
        try
        {
            _ = RenderProgramBindings.CreateScene(graph, 1, new ResourceIdentityRenderContext(resolverB));
            throw new Exception("Different project silently reused a binding.");
        }
        catch (InvalidDataException) { }
        var invalidRange = document with
        {
            Resources = document.Resources.Select(resource => resource.Id == material
                ? resource with { Parameters = [resource.Parameters![0] with { Maximum = JsonSerializer.SerializeToElement(0.1) }] }
                : resource).ToArray()
        };
        try { ResourceIdentityStore.Validate(invalidRange); throw new Exception("Invalid range accepted."); }
        catch (InvalidDataException) { }
    }

    private static void VerifyPrivateRibbonMaterialDelivery(ResourceIdentityDocument original,
        EngineProjectIdentity project, EngineProjectIdentity other, Probe probe, Guid sourceId, Guid materialId)
    {
        var document = original with { ParameterUses = [] };
        var resolved = PrivateRibbonResourceDelivery.ResolveRootMaterial(
            new ResourceIdentityResolver(document, project, probe), sourceId);
        var bytes = new byte[] { 1, 2, 3 };
        var system = Guid.NewGuid();
        var renderer = Guid.NewGuid();
        using var manifest = JsonDocument.Parse(PrivateRibbonResourceDelivery.CreateManifest(
            bytes, project, system, renderer, resolved, "cpu-ribbon-translucent-vertex-rgba-uv-v1"));
        VerifyPrivateRibbonPairWrite(bytes, PrivateRibbonResourceDelivery.CreateManifest(
            bytes, project, system, renderer, resolved, "cpu-ribbon-translucent-vertex-rgba-uv-v1"));
        var root = manifest.RootElement;
        Require(root.GetProperty("evidence").GetString() == "caller-supplied-snapshot-not-live" &&
            root.GetProperty("project").GetProperty("projectId").GetGuid() == project.ProjectId &&
            root.GetProperty("systemId").GetGuid() == system && root.GetProperty("rendererId").GetGuid() == renderer &&
            root.GetProperty("uses")[0].GetProperty("resourceId").GetGuid() == materialId &&
            root.GetProperty("uses")[0].GetProperty("binding").GetProperty("format").GetString() == "unreal.object-path" &&
            root.GetProperty("uses")[0].GetProperty("binding").GetProperty("value").GetString() == "/Game/Materials/New.New" &&
            root.GetProperty("materialContract").GetString() == "cpu-ribbon-translucent-vertex-rgba-uv-v1" &&
            root.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
            "Private Ribbon delivery preserves target-scoped portable identity and binds the exact package.");
        Reject(() => PrivateRibbonResourceDelivery.ResolveRootMaterial(
            new ResourceIdentityResolver(document, other, probe), sourceId));
        Reject(() => PrivateRibbonResourceDelivery.CreateManifest(
            bytes, other, system, renderer, resolved, "cpu-ribbon-translucent-vertex-rgba-uv-v1"));
        Reject(() => PrivateRibbonResourceDelivery.ResolveRootMaterial(
            new ResourceIdentityResolver(original, project, probe), sourceId));
        var nestedOnly = document with
        {
            Uses = document.Uses.Select(use => use.NodeId == sourceId && use.Location == "material:0"
                ? use with { InstancePath = [Guid.NewGuid()] } : use).ToArray()
        };
        Reject(() => PrivateRibbonResourceDelivery.ResolveRootMaterial(
            new ResourceIdentityResolver(nestedOnly, project, probe), sourceId));
        probe.Online = false;
        try { Reject(() => PrivateRibbonResourceDelivery.ResolveRootMaterial(
            new ResourceIdentityResolver(document, project, probe), sourceId)); }
        finally { probe.Online = true; }
    }

    private static void VerifyPrivateRibbonPairWrite(byte[] payload, byte[] manifest, string extension = ".lfxp")
    {
        var directory = Path.Combine(Environment.CurrentDirectory, ".private-ribbon-test-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            var path = Path.Combine(directory, "effect" + extension);
            var companion = Path.Combine(directory, "effect.lfxribbon.json");
            PrivateRibbonResourceDelivery.WritePair(path, extension, payload, manifest);
            Require(File.ReadAllBytes(path).SequenceEqual(payload) &&
                File.ReadAllBytes(companion).SequenceEqual(manifest), "Private delivery writes both exact files.");
            try
            {
                PrivateRibbonResourceDelivery.WritePair(path, extension, payload, manifest);
                throw new Exception("Existing private pair overwritten.");
            }
            catch (IOException) { }
            File.Delete(path);
            try
            {
                PrivateRibbonResourceDelivery.WritePair(path, extension, payload, manifest);
                throw new Exception("Existing private companion overwritten.");
            }
            catch (IOException) { }
            Require(!File.Exists(path) && File.ReadAllBytes(companion).SequenceEqual(manifest),
                "A one-sided existing pair is not replaced.");
            File.Delete(companion);
            Reject(() => PrivateRibbonResourceDelivery.WritePair(path, extension, [9], manifest));
            Require(!File.Exists(path) && !File.Exists(companion), "Digest mismatch writes no files.");
            var blocked = Path.Combine(directory, "blocked" + extension);
            Directory.CreateDirectory(blocked);
            var failed = false;
            try { PrivateRibbonResourceDelivery.WritePair(blocked, extension, payload, manifest); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { failed = true; }
            Require(failed && Directory.Exists(blocked) &&
                !File.Exists(Path.Combine(directory, "blocked.lfxribbon.json")) &&
                !Directory.EnumerateFiles(directory, "*.partial").Any(),
                "Failed final publish retains the pre-existing directory and rolls back our companion.");
        }
        finally { Directory.Delete(directory, recursive: true); }
    }

    private static void VerifyPrivateGpuRibbonDelivery(ResourceIdentityDocument original,
        EngineProjectIdentity project, EngineProjectIdentity other, Probe probe, Guid resourceId)
    {
        var systemId = Guid.NewGuid();
        var sourceId = Guid.NewGuid();
        var renderer = GpuParticleEditorService.NewPrivateRibbonRenderer("ribbon");
        var sample = GpuSamples.CreateEmitter(128);
        var state = new GpuEditorState
        {
            Program = sample with
            {
                Version = 2, SpawnRate = 10, Resources = [],
                Flow = [sample.Flow[0] with { SpawnShape = null }, sample.Flow[1], renderer]
            }
        };
        var gpuDef = GraphNodeDefinition.All.Single(d => GpuParticleEditorService.IsGpu(d.Kind));
        var materialDef = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var system = new GraphNodeSnapshot(systemId, gpuDef.Kind, "GPU", 0, 0,
            gpuDef.PortType, gpuDef.PortCategory, Parameters:
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]);
        var source = new GraphNodeSnapshot(sourceId, materialDef.Kind, "Material", 0, 0,
            materialDef.PortType, materialDef.PortCategory);
        var graph = new GraphSnapshot([system, source], [new(sourceId, systemId, "proceduralMaterial", "value")]);
        var doc = original with { Uses = [new(sourceId, "material:0", resourceId)], ParameterUses = [] };
        var resolver = new ResourceIdentityResolver(doc, project, probe);
        var (bytes, manifestBytes) = ExperimentalGpuRibbonDelivery.Compile(graph, resolver, systemId);
        Require(ExperimentalGpuRibbonDelivery.ValidateGraphProfile(graph, systemId).Material.Id == sourceId,
            "GPU material preflight identifies the exact material source.");
        var (carrier, carrierManifest) = ExperimentalGpuRibbonDelivery.CompileCookedCarrier(graph, resolver, systemId);
        var templateId = Guid.NewGuid();
        var templateDefinition = GraphNodeDefinition.All.Single(definition => definition.Kind == GraphNodeKind.SpawnableGroup);
        var template = new GraphNodeSnapshot(templateId, templateDefinition.Kind, "Emitter", 0, 0,
            templateDefinition.PortType, templateDefinition.PortCategory, ChildGraph: graph);
        var scopedDocument = doc with { Uses = [new(sourceId, "material:0", resourceId, [templateId])] };
        var wholeGraph = new GraphSnapshot([template], []) { ResourceIdentities = scopedDocument };
        var scopedResolver = new ResourceIdentityResolver(scopedDocument, project, probe);
        var scopedContext = new ResourceIdentityRenderContext(scopedResolver, graph: wholeGraph);
        var spawnableDelivery = ExperimentalGpuSpawnableRibbonPackage.Compile(wholeGraph, scopedContext);
        var prototype = spawnableDelivery.Prototypes.Single();
        var spawnablePackage = SpawnableGroupPackageBinary.Deserialize(spawnableDelivery.Package);
        Require(spawnablePackage.Templates.Single().DynamicEmissionKeepAlive &&
            prototype.RendererId == renderer.RendererId && prototype.RendererName == system.Name,
            "An emitting private GPU child remains alive and reports the stable renderer identity and display name.");
        var rootGraph = graph with { ResourceIdentities = doc };
        var rootDelivery = ExperimentalGpuSpawnableRibbonPackage.Compile(rootGraph,
            new ResourceIdentityRenderContext(resolver, graph: rootGraph));
        Require(SpawnableGroupPackageBinary.Deserialize(rootDelivery.Package).DynamicEmissionKeepAlive,
            "An emitting private GPU root remains alive.");
        var secondId = Guid.NewGuid();
        var secondMaterial = source with { Id = Guid.NewGuid(), Name = "Material 2" };
        var secondState = state with { Program = state.Program with { Id = "gpu_" + secondId.ToString("N"),
            Flow = [state.Program.Flow[0], state.Program.Flow[1], GpuParticleEditorService.NewPrivateRibbonRenderer("ribbon")] } };
        var secondSystem = system with { Id = secondId, Name = "GPU 2", Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(secondState, GpuParticleEditorService.Json))] };
        var ordinaryId = Guid.NewGuid();
        var ordinaryState = new GpuEditorState
        {
            Program = GpuSamples.CreateEmitter() with { Id = "gpu_" + ordinaryId.ToString("N") },
            ResourceAssetPaths = new() { ["billboardTexture"] = "builtin:white" },
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        };
        var ordinary = system with { Id = ordinaryId, Name = "Ordinary GPU", Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(ordinaryState, GpuParticleEditorService.Json))] };
        var fluidId = Guid.NewGuid();
        var fluidState = ordinaryState with
        {
            Program = ordinaryState.Program with { Id = "gpu_" + fluidId.ToString("N") },
            Fluid2D = new(), FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
        };
        var fluid = system with { Id = fluidId, Name = "Fluid", Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(fluidState, GpuParticleEditorService.Json))] };
        var nestedId = Guid.NewGuid();
        var nestedSource = source with { Id = Guid.NewGuid(), Name = "Nested material" };
        var nestedState = state with { Program = state.Program with { Id = "gpu_" + nestedId.ToString("N"),
            Flow = [state.Program.Flow[0], state.Program.Flow[1], GpuParticleEditorService.NewPrivateRibbonRenderer("ribbon")] } };
        var nestedSystem = system with { Id = nestedId, Name = "Nested GPU", Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(nestedState, GpuParticleEditorService.Json))] };
        var nestedTemplate = template with { ChildGraph = new GraphSnapshot([nestedSystem, nestedSource],
            [new(nestedSource.Id, nestedId, "proceduralMaterial", "value")]) };
        var mixedDocument = doc with { Uses = [new(sourceId, "material:0", resourceId),
            new(secondMaterial.Id, "material:0", resourceId), new(nestedSource.Id, "material:0", resourceId, [templateId])] };
        var mixed = new GraphSnapshot([system, source, secondSystem, secondMaterial, ordinary, fluid, nestedTemplate],
            [new(sourceId, systemId, "proceduralMaterial", "value"),
                new(secondMaterial.Id, secondId, "proceduralMaterial", "value")]) { ResourceIdentities = mixedDocument };
        PreviewResourceBindings.ValidateScopedResourceNodes(mixed, mixedDocument, allowEffectResourceNodes: true);
        Reject(() => PreviewResourceBindings.ValidateScopedResourceNodes(mixed, mixedDocument, allowEffectResourceNodes: false));
        var gpuUseDocument = mixedDocument with { Uses = [new(ordinaryId, "material:0", resourceId)] };
        PreviewResourceBindings.ValidateScopedResourceNodes(mixed, gpuUseDocument, allowEffectResourceNodes: true);
        Reject(() => PreviewResourceBindings.ValidateScopedResourceNodes(mixed, gpuUseDocument, allowEffectResourceNodes: false));
        var wrongScopeDocument = mixedDocument with { Uses = [new(sourceId, "material:0", resourceId, [templateId])] };
        Reject(() => PreviewResourceBindings.ValidateScopedResourceNodes(mixed, wrongScopeDocument, allowEffectResourceNodes: true));
        var mixedResolver = new ResourceIdentityResolver(mixedDocument, project, probe);
        var mixedDelivery = ExperimentalGpuSpawnableRibbonPackage.Compile(mixed,
            new ResourceIdentityRenderContext(mixedResolver, graph: mixed));
        var (preparedPrototypes, preparedReferences) = ExperimentalGpuSpawnableRibbonPackage.CompileReferences(mixed,
            new ResourceIdentityRenderContext(mixedResolver, graph: mixed));
        Require(preparedPrototypes.Count == mixedDelivery.Prototypes.Count &&
            preparedPrototypes.All(item => preparedReferences.TryGetValue(item.SystemId, out var reference) &&
                reference.CarrierSha256 == item.CarrierSha256 && reference.ManifestSha256 == item.ManifestSha256),
            "Prepared GPU references must bind every collected prototype's exact carrier and manifest hashes.");
        var indexPath = Path.Combine(Environment.CurrentDirectory, "planned-mixed.lfxp");
        var gpuPlan = ExperimentalGpuSpawnableRibbonPackage.CreateOutputPlan(indexPath, mixedDelivery.Prototypes);
        var mixedPlan = ExperimentalGpuSpawnableRibbonPackage.CreateOutputPlan(indexPath, mixedDelivery.Prototypes,
            includeCpuCompanion: true);
        using (var index = JsonDocument.Parse(mixedPlan.Index))
            Require(gpuPlan.Index.AsSpan().SequenceEqual(mixedPlan.Index) &&
                mixedPlan.Paths.Count == gpuPlan.Paths.Count + 1 &&
                mixedPlan.Paths.Contains(Path.ChangeExtension(indexPath, ".lfxribbon.json")) &&
                index.RootElement.GetProperty("prototypes").GetArrayLength() == mixedDelivery.Prototypes.Count &&
                index.RootElement.GetProperty("prototypes")[0].GetProperty("carrierSha256").GetString() ==
                    mixedDelivery.Prototypes[0].CarrierSha256,
                "The planned index must be the exact GPU index bytes and reserve the mixed CPU companion.");
        Reject(() => ExperimentalGpuSpawnableRibbonPackage.CreateOutputPlan(indexPath,
            [mixedDelivery.Prototypes[0] with { CarrierSha256 = new string('0', 64) }], includeCpuCompanion: true));
        var mismatchedMixedManifest = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 3, packageSha256 = Convert.ToHexString(SHA256.HashData(mixedDelivery.Package)).ToLowerInvariant(),
            gpu = new { indexSha256 = new string('0', 64) }
        });
        Reject(() => ExperimentalGpuSpawnableRibbonPackage.SaveMixed(mixedPlan, mixedDelivery.Package,
            mismatchedMixedManifest, mixedDelivery.Prototypes));
        var mixedPackage = SpawnableGroupPackageBinary.Deserialize(mixedDelivery.Package);
        using (var rootPrograms = JsonDocument.Parse(mixedPackage.RootGpuPrograms))
        using (var childPrograms = JsonDocument.Parse(mixedPackage.Templates.Single().GpuPrograms))
            Require(mixedDelivery.Prototypes.Count == 3 &&
                rootPrograms.RootElement.GetProperty("ribbonPrograms").GetArrayLength() == 2 &&
                rootPrograms.RootElement.GetProperty("programs").GetArrayLength() == 1 &&
                rootPrograms.RootElement.GetProperty("fluidPrograms").GetArrayLength() == 1 &&
                childPrograms.RootElement.GetProperty("ribbonPrograms").GetArrayLength() == 1,
                "GPU effect packaging retains multiple root and child Ribbon prototypes alongside ordinary GPU and Fluid programs.");
        var cpuDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.IsContainer(d.Kind));
        var cpuChild = CpuParticleSchema.CreateChild(cpuDef.Kind);
        var cpuId = Guid.NewGuid();
        var cpuMaterialId = Guid.NewGuid();
        var topologyId = Guid.NewGuid();
        var cpuInput = cpuChild.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var cpu = new GraphNodeSnapshot(cpuId, cpuDef.Kind, "CPU Ribbon", 0, 0,
            cpuDef.PortType, cpuDef.PortCategory, ChildGraph: cpuChild,
            Parameters: [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                ParticleTopology.Encode(new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                    ParticleRibbonMode.Single, 1) { TopologyId = topologyId }))]);
        var cpuMaterial = source with { Id = cpuMaterialId, Name = "CPU material" };
        var cpuDocument = mixedDocument with
        {
            Uses = [.. mixedDocument.Uses, new(cpuMaterialId, "material:0", resourceId)]
        };
        var cpuAndGpu = mixed with
        {
            Nodes = [.. mixed.Nodes, cpu, cpuMaterial],
            Connections = [.. mixed.Connections, new(cpuMaterialId, cpuId, CpuParticleSchema.PortId(cpuInput.Id), "value")],
            ResourceIdentities = cpuDocument
        };
        Reject(() => ExperimentalCpuRibbonAuthoring.PrepareMixedDelivery(indexPath, cpuAndGpu,
            new ResourceIdentityResolver(cpuDocument, project, probe)));
        var supportedMixed = cpuAndGpu with { Nodes = cpuAndGpu.Nodes.Where(node => node.Id != fluidId).ToArray() };
        var mixedPrepared = ExperimentalCpuRibbonAuthoring.PrepareMixedDelivery(indexPath, supportedMixed,
            new ResourceIdentityResolver(cpuDocument, project, probe));
        var mixedDecoded = ExperimentalCpuRibbonPackage.DeserializeEffect(mixedPrepared.Package, project);
        using (var mixedManifest = JsonDocument.Parse(mixedPrepared.Manifest))
        using (var mixedScene = JsonDocument.Parse(mixedDecoded.Package.RootRenderConfiguration))
            Require(mixedPrepared.Prototypes.Count == 3 && mixedDecoded.Entries.Single().TopologyId == topologyId &&
                mixedManifest.RootElement.GetProperty("version").GetInt32() == 3 &&
                mixedManifest.RootElement.GetProperty("gpu").GetProperty("indexSha256").GetString() ==
                    Convert.ToHexString(SHA256.HashData(mixedPrepared.Plan.Index)).ToLowerInvariant() &&
                !mixedScene.RootElement.TryGetProperty("cpuParticles", out _) &&
                !mixedScene.RootElement.TryGetProperty("cpuParticleVersion", out _),
                "Mixed preparation binds the exact GPU index and stores CPU rendering only in its topology entry.");
        using (var payload = JsonDocument.Parse(spawnablePackage.Templates.Single().GpuPrograms))
        {
            var ribbonProgram = payload.RootElement.GetProperty("ribbonPrograms")[0];
            Require(payload.RootElement.GetProperty("version").GetInt32() == 5 &&
                ribbonProgram.GetProperty("nodeId").GetGuid() == systemId &&
                ribbonProgram.GetProperty("carrierSha256").GetString() ==
                    Convert.ToHexString(SHA256.HashData(prototype.Carrier)).ToLowerInvariant() &&
                ribbonProgram.GetProperty("manifestSha256").GetString() ==
                    Convert.ToHexString(SHA256.HashData(prototype.Manifest)).ToLowerInvariant() &&
                prototype.ContainerId == templateId && prototype.SystemName == system.Name,
                "Spawnable GPU payload must match its scoped, named prototype and exact content hashes.");
        }
        var positionDef = GraphNodeDefinition.All.Single(d => d.Kind == GraphNodeKind.FloatX3);
        var matrixDef = GraphNodeDefinition.All.Single(d => d.Kind.Value == "Transform");
        var position = new GraphNodeSnapshot(Guid.NewGuid(), positionDef.Kind, "Position", 0, 0,
            positionDef.PortType, positionDef.PortCategory);
        var matrix = new GraphNodeSnapshot(Guid.NewGuid(), matrixDef.Kind, "Matrix", 0, 0,
            matrixDef.PortType, matrixDef.PortCategory);
        var withInputs = graph with
        {
            Nodes = [.. graph.Nodes, position, matrix],
            Connections = [.. graph.Connections, new(position.Id, systemId, "emitterPosition"),
                new(matrix.Id, systemId, "emitterMatrix", "value")]
        };
        var withInputsRoot = wholeGraph with { Nodes = [template with { ChildGraph = withInputs }] };
        var withInputsDelivery = ExperimentalGpuSpawnableRibbonPackage.Compile(withInputsRoot,
            new ResourceIdentityRenderContext(scopedResolver, graph: withInputsRoot));
        using (var render = JsonDocument.Parse(SpawnableGroupPackageBinary.Deserialize(withInputsDelivery.Package)
            .Templates.Single().RenderConfiguration))
        {
            var binding = render.RootElement.GetProperty("gpuEmitterPositions")[0];
            Require(binding.GetProperty("nodeId").GetGuid() == systemId &&
                binding.GetProperty("sourceNodeId").GetGuid() != position.Id &&
                render.RootElement.GetProperty("gpuEmitterTransforms")[0].GetProperty("rowNodeIds").GetArrayLength() == 4,
                "Private Ribbon inputs retain a normalized position and four independent matrix rows.");
        }
        Reject(() => GpuProgramDeliveryService.Create(withInputs, 0));
        Reject(() => SpawnableGroupPackage.Compile(withInputs));
        Reject(() => SpawnableGroupPackage.Compile(wholeGraph, resourceContext: scopedContext));
        var extraInput = wholeGraph with { Nodes = [template with { ChildGraph = graph with
        {
            Connections = [.. graph.Connections, new(sourceId, systemId, "spawnRate", "value")]
        } }] };
        Reject(() => ExperimentalGpuSpawnableRibbonPackage.Compile(extraInput,
            new ResourceIdentityRenderContext(scopedResolver, graph: extraInput)));
        using var carrierJson = JsonDocument.Parse(carrierManifest);
        Require(carrier.AsSpan(0, 4).SequenceEqual("LFXP"u8) &&
            BinaryPrimitives.ReadUInt16LittleEndian(carrier.AsSpan(4, 2)) == 9 &&
            BinaryPrimitives.ReadUInt16LittleEndian(carrier.AsSpan(6, 2)) == 24 &&
            BinaryPrimitives.ReadInt64LittleEndian(carrier.AsSpan(8, 8)) == carrier.Length &&
            BinaryPrimitives.ReadUInt32LittleEndian(carrier.AsSpan(16, 4)) == 1 &&
            BinaryPrimitives.ReadUInt32LittleEndian(carrier.AsSpan(20, 4)) == 0 &&
            BinaryPrimitives.ReadUInt32LittleEndian(carrier.AsSpan(24, 4)) == bytes.Length &&
            carrier.AsSpan(28).SequenceEqual(bytes) && carrierJson.RootElement.EnumerateObject().Count() == 9 &&
            carrierJson.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(carrier)).ToLowerInvariant() &&
            carrierJson.RootElement.GetProperty("materialContract").GetString() == ExperimentalGpuRibbonDelivery.MaterialContract,
            "Cooked GPU v9 preserves the legacy source but hashes the complete distinct carrier.");
        Reject(() => SpawnableGroupPackageBinary.Deserialize(carrier));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(carrier, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(carrier, project, "unreal.object-path"));
        VerifyPrivateRibbonPairWrite(carrier, carrierManifest, ".lfxp");
        VerifyPrivateRibbonPairWrite(bytes, manifestBytes, ".lfgd");
        using var delivery = JsonDocument.Parse(bytes);
        using var manifest = JsonDocument.Parse(manifestBytes);
        var root = delivery.RootElement;
        var descriptor = root.GetProperty("descriptor");
        var program = root.GetProperty("program");
        var sourceText = program.GetProperty("canonicalJson").GetString()!;
        var shaderText = program.GetProperty("shaderSource").GetString()!;
        using var canonical = JsonDocument.Parse(sourceText);
        var metadata = program.GetProperty("metadata");
        var packets = program.GetProperty("registerKernels");
        static string Hash(string value) => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(value))).ToLowerInvariant();
        Require(root.GetProperty("format").GetString() == "LFGD" &&
            descriptor.GetProperty("rendererId").GetGuid() == renderer.RendererId &&
            descriptor.GetProperty("materialResourceId").GetGuid() == resourceId &&
            descriptor.GetProperty("projectId").GetGuid() == project.ProjectId &&
            canonical.RootElement.GetProperty("version").GetInt32() == 2 &&
            canonical.RootElement.GetProperty("flow")[2].GetProperty("rendererId").GetGuid() == renderer.RendererId &&
            metadata.GetProperty("flow")[2].GetProperty("rendererId").GetGuid() == renderer.RendererId &&
            program.GetProperty("rendererBindings")[0].GetProperty("rendererId").GetGuid() == renderer.RendererId &&
            metadata.GetProperty("version").GetInt32() == 6 &&
            metadata.GetProperty("customFloatStride").GetInt32() == 0 &&
            metadata.GetProperty("hasSpawnRate").GetBoolean() &&
            metadata.GetProperty("spawnRate").GetDouble() == 10 &&
            descriptor.GetProperty("contentHash").GetString() == Hash(sourceText) &&
            metadata.GetProperty("contentHash").GetString() == Hash(sourceText) &&
            descriptor.GetProperty("sourceHash").GetString() == Hash(shaderText) &&
            metadata.GetProperty("sourceHash").GetString() == Hash(shaderText) &&
            manifest.RootElement.GetProperty("materialContract").GetString() == ExperimentalGpuRibbonDelivery.MaterialContract &&
            manifest.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
            "Private GPU delivery and manifest bind the same authored renderer, resource, project and bytes.");
        var crossSystem = system with { Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(state with { RibbonMode = "Cross" }, GpuParticleEditorService.Json))] };
        var crossGraph = graph with { Nodes = [crossSystem, source] };
        var (crossCarrier, crossManifest) = ExperimentalGpuRibbonDelivery.CompileCookedCarrier(crossGraph, resolver, systemId);
        using var crossDelivery = JsonDocument.Parse(crossCarrier.AsMemory(28));
        using var crossManifestJson = JsonDocument.Parse(crossManifest);
        Require(BinaryPrimitives.ReadUInt16LittleEndian(crossCarrier.AsSpan(4, 2)) == 11 &&
            crossDelivery.RootElement.GetProperty("descriptor").GetProperty("mode").GetString() == "Cross" &&
            crossDelivery.RootElement.GetProperty("program").GetProperty("canonicalJson").GetString() == sourceText &&
            crossManifestJson.RootElement.GetProperty("packageSha256").GetString() ==
                Convert.ToHexString(SHA256.HashData(crossCarrier)).ToLowerInvariant(),
            "GPU cooked Cross uses v11 and preserves the canonical Single source.");
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(crossGraph, resolver, systemId));
        Reject(() => SpawnableGroupPackageBinary.Deserialize(crossCarrier));
        var gpuProfile = new GpuRibbonWidthProfile(2, [
            new(0, 0, 0, 1, 0.2, 0.4, 2),
            new(1, 1, 1, 0, 0.6, 0.8, 1)
        ]);
        var gpuWave = new GpuRibbonWidthWave(0.5, 2, 1, 0);
        var profileSystem = system with { Parameters =
            [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(state with
                { RibbonMode = "Cross", RibbonWidthProfile = gpuProfile, RibbonWidthWave = gpuWave }, GpuParticleEditorService.Json))] };
        var profileGraph = graph with { Nodes = [profileSystem, source] };
        var (gpuWidthCarrier, gpuWidthManifest) = ExperimentalGpuRibbonDelivery.CompileCookedCarrier(profileGraph, resolver, systemId);
        using (var profileDelivery = JsonDocument.Parse(gpuWidthCarrier.AsMemory(28)))
        using (var profileManifest = JsonDocument.Parse(gpuWidthManifest))
        {
            var profileDescriptor = profileDelivery.RootElement.GetProperty("descriptor");
            Require(BinaryPrimitives.ReadUInt16LittleEndian(gpuWidthCarrier.AsSpan(4, 2)) == 13 &&
                profileDescriptor.EnumerateObject().Count() == 23 &&
                profileDescriptor.GetProperty("mode").GetString() == "Cross" &&
                profileDescriptor.GetProperty("widthProfile").GetProperty("keys").GetArrayLength() == 2 &&
                profileDescriptor.GetProperty("widthWave").GetProperty("distanceCycles").GetDouble() == 2 &&
                profileDelivery.RootElement.GetProperty("program").GetProperty("canonicalJson").GetString() == sourceText &&
                profileManifest.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(gpuWidthCarrier)).ToLowerInvariant(),
                "GPU v13 width and wave preserve the program and hash the full carrier.");
        }
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(profileGraph, resolver, systemId));
        var gpuTrail = new GpuRibbonTrailSettings(64, 8, 0.0001);
        var sharedTopologyId = Guid.NewGuid();
        var sharedState = state with
        {
            Program = state.Program with
            {
                Version = 3, Capacity = 64, SharedTopology = new(sharedTopologyId, "Topology"),
                Flow = [state.Program.Flow[0], state.Program.Flow[1], renderer with { TopologyId = sharedTopologyId },
                    new FlowStep { Id = "sprite", Kind = FlowKind.RenderBillboard, RendererId = Guid.NewGuid(), TopologyId = sharedTopologyId }]
            }
        };
        foreach (var trail in new GpuRibbonTrailSettings?[] { null, gpuTrail })
        {
            var sharedSystem = system with { Parameters =
                [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(sharedState with { RibbonTrail = trail }, GpuParticleEditorService.Json))] };
            var sharedGraph = graph with { Nodes = [sharedSystem, source] };
            var (sharedCarrier, _) = ExperimentalGpuRibbonDelivery.CompileCookedCarrier(sharedGraph, resolver, systemId);
            using var sharedPayload = JsonDocument.Parse(sharedCarrier.AsMemory(28));
            var sharedRoot = sharedPayload.RootElement;
            var sharedProgram = sharedRoot.GetProperty("program");
            var bindings = sharedProgram.GetProperty("rendererBindings");
            Require(sharedRoot.GetProperty("version").GetInt32() == 2 &&
                BinaryPrimitives.ReadUInt16LittleEndian(sharedCarrier.AsSpan(4, 2)) == (trail is null ? 9 : 15) &&
                sharedRoot.GetProperty("descriptor").GetProperty("sharedTopology").EnumerateObject().Count() == 3 &&
                bindings.GetArrayLength() == 2 && bindings[0].EnumerateObject().Count() == 8 &&
                bindings[1].EnumerateObject().Count() == 5 &&
                sharedProgram.GetProperty("metadata").GetProperty("version").GetInt32() == 7 &&
                !sharedProgram.GetProperty("metadata").TryGetProperty("sharedTopology", out _),
                "Shared GPU cooked Chain and Trail use LFGD2, metadata7 and exact shared bindings.");
            Reject(() => ExperimentalGpuRibbonDelivery.Compile(sharedGraph, resolver, systemId));
        }
        foreach (var useProfile in new[] { false, true })
        {
            var trailState = state with
            {
                Program = state.Program with { Capacity = 64 },
                RibbonMode = "Cross",
                RibbonTrail = gpuTrail,
                RibbonWidthProfile = useProfile ? gpuProfile : null,
                RibbonWidthWave = useProfile ? gpuWave : null
            };
            var trailSystem = system with { Parameters =
                [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(trailState, GpuParticleEditorService.Json))] };
            var trailGraph = graph with { Nodes = [trailSystem, source] };
            var (trailCarrier, trailManifestBytes) = ExperimentalGpuRibbonDelivery.CompileCookedCarrier(trailGraph, resolver, systemId);
            using var trailPayload = JsonDocument.Parse(trailCarrier.AsMemory(28));
            using var trailManifest = JsonDocument.Parse(trailManifestBytes);
            var trailDescriptor = trailPayload.RootElement.GetProperty("descriptor");
            Require(BinaryPrimitives.ReadUInt16LittleEndian(trailCarrier.AsSpan(4, 2)) == 15 &&
                trailPayload.RootElement.EnumerateObject().Count() == 4 &&
                trailDescriptor.EnumerateObject().Count() == 24 &&
                trailDescriptor.GetProperty("policy").GetString() == "gpu-particle-trail-root-spawn-update-v1" &&
                trailDescriptor.GetProperty("capacity").GetInt32() == 64 &&
                trailDescriptor.GetProperty("trail").GetProperty("maxParticles").GetInt32() == 64 &&
                trailDescriptor.GetProperty("trail").GetProperty("minDistance").GetDouble() == 0.0001 &&
                (trailDescriptor.GetProperty("widthProfile").ValueKind != JsonValueKind.Null) == useProfile &&
                (trailDescriptor.GetProperty("widthWave").ValueKind != JsonValueKind.Null) == useProfile &&
                trailPayload.RootElement.GetProperty("program").EnumerateObject().Count() == 9 &&
                trailManifest.RootElement.EnumerateObject().Count() == 9 &&
                trailManifest.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(trailCarrier)).ToLowerInvariant(),
                "GPU Trail v15 has exact cooked shape and optional profile/wave.");
            Reject(() => ExperimentalGpuRibbonDelivery.Compile(trailGraph, resolver, systemId));
        }
        Require(packets.GetArrayLength() == 2, "Private GPU delivery has exactly two kernel packets.");
        for (var index = 0; index < 2; index++)
        {
            var kernel = canonical.RootElement.GetProperty("kernels")[index];
            var packet = packets[index];
            var binary = Convert.FromBase64String(packet.GetProperty("base64").GetString()!);
            Require(binary.Length >= 8 && binary.AsSpan(0, 4).SequenceEqual("LGPK"u8) &&
                BinaryPrimitives.ReadUInt32LittleEndian(binary.AsSpan(4, 4)) is 1 or 2 &&
                packet.GetProperty("id").GetString() == kernel.GetProperty("id").GetString() &&
                packet.GetProperty("stage").GetString() == kernel.GetProperty("stage").GetString() &&
                metadata.GetProperty("kernels")[index].GetProperty("id").GetString() == kernel.GetProperty("id").GetString(),
                "Writer emits real ordered LGPK packets for the same source and metadata kernels.");
        }
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(graph, new(doc, other, probe), systemId));
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(graph with { Connections = [] }, resolver, systemId));
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(graph with
        {
            Connections = [new(sourceId, systemId, "drawMatrix", "value")]
        }, resolver, systemId));
        Reject(() => ExperimentalGpuRibbonDelivery.Compile(graph with
        {
            Nodes = [system, source with { ChildGraph = new([], []) }]
        }, resolver, systemId));
    }

    private static void VerifyPrivateCpuRibbonInputRejection(ResourceIdentityDocument original,
        EngineProjectIdentity project, Probe probe, Guid resourceId)
    {
        var cpuDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.IsContainer(d.Kind));
        var materialDef = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var inputDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.Name(d.Kind) == "CpuParticleInputSignal");
        var child = CpuParticleSchema.CreateChild(cpuDef.Kind);
        var spawn = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        var extra = new GraphNodeSnapshot(Guid.NewGuid(), inputDef.Kind, "event", 0, 0,
            inputDef.PortType, inputDef.PortCategory);
        var modifiedStage = spawn with { ChildGraph = spawn.ChildGraph! with
        {
            Nodes = [.. spawn.ChildGraph!.Nodes, extra]
        } };
        var systemId = Guid.NewGuid();
        var sourceId = Guid.NewGuid();
        var renderer = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var materialInput = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var system = new GraphNodeSnapshot(systemId, cpuDef.Kind, "CPU", 0, 0,
            cpuDef.PortType, cpuDef.PortCategory, ChildGraph: child with
            {
                Nodes = child.Nodes.Select(n => n.Id == spawn.Id ? modifiedStage : n).ToArray()
            });
        var source = new GraphNodeSnapshot(sourceId, materialDef.Kind, "Material", 0, 0,
            materialDef.PortType, materialDef.PortCategory);
        var graph = new GraphSnapshot([system, source],
            [new(sourceId, systemId, CpuParticleSchema.PortId(materialInput.Id), "value")]);
        var doc = original with { Uses = [new(sourceId, "material:0", resourceId)], ParameterUses = [] };
        Reject(() => ExperimentalCpuRibbonPackage.CompileDelivery(graph,
            new ResourceIdentityResolver(doc, project, probe), systemId, renderer.Id, 1, 1));
    }

    // LFRD 16: explicit Ribbon + white Sprite renderer UUIDs on one root CPU system.
    private static void VerifySharedRibbonSpriteDelivery(GraphSnapshot singleGraph, ResourceIdentityResolver resolver,
        EngineProjectIdentity project, Guid systemId, Guid ribbonId, Guid sourceId)
    {
        var spriteDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.Name(d.Kind) == "CpuParticleSpriteDraw");
        var spriteId = Guid.NewGuid();
        GraphSnapshot WithSystem(Func<GraphNodeSnapshot, GraphNodeSnapshot> edit) => singleGraph with
        {
            Nodes = singleGraph.Nodes.Select(node => node.Id == systemId ? edit(node) : node).ToArray()
        };
        GraphNodeSnapshot AddSprite(GraphNodeSnapshot node, Guid id) => node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = [.. node.ChildGraph!.Nodes, new(id, spriteDef.Kind, "White Sprite", 40, 0,
                    spriteDef.PortType, spriteDef.PortCategory)]
            }
        };
        GraphNodeSnapshot Capacity(GraphNodeSnapshot node, int capacity) => node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != "capacity"),
                new("capacity", "int", JsonSerializer.SerializeToElement(capacity))]
        };
        var shared = WithSystem(node => Capacity(AddSprite(node, spriteId), 64));
        var (bytes, manifest) = ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, ribbonId, spriteId);
        var read = ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(bytes, project, "unreal.object-path").Descriptor;
        Require(read.RendererId == ribbonId && read.SpriteRendererId == spriteId && read.SpriteScene is { Length: > 0 } &&
            !read.Cross && read.Relation == 1 && read.MaterialContract == ExperimentalCpuRibbonPackage.DirectMaterialContract &&
            manifest.Length > 0, "Ribbon + Sprite keeps both explicit renderer UUIDs and the Ribbon material binding.");
        using (var scene = JsonDocument.Parse(read.SpriteScene!))
        {
            var draw = scene.RootElement.GetProperty("cpuParticles")[0];
            Require(draw.GetProperty("rendererId").GetGuid() == spriteId && draw.GetProperty("nodeId").GetGuid() == systemId &&
                draw.GetProperty("assetPath").GetString() == "builtin:white" && !draw.TryGetProperty("materials", out _),
                "The shared Sprite scene draws builtin:white for the explicitly selected Sprite renderer.");
        }
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(bytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(
            ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(singleGraph, resolver, systemId, ribbonId).Package,
            project, "unreal.object-path"));
        // Explicit selection only: no inference from wiring, names or positions.
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, ribbonId, Guid.Empty));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, Guid.Empty, spriteId));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, spriteId, spriteId));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, spriteId, ribbonId));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, ribbonId, Guid.NewGuid()));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared, resolver, systemId, ribbonId, sourceId));
        // A Sprite-only graph and a third renderer are not silently accepted.
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(WithSystem(node => Capacity(node, 64)),
            resolver, systemId, ribbonId, spriteId));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(
            WithSystem(node => Capacity(AddSprite(AddSprite(node, spriteId), Guid.NewGuid()), 64)),
            resolver, systemId, ribbonId, spriteId));
        // Flow view's Add Renderer creates the Sprite's own material boundary.
        // It is accepted only while exclusive to the Sprite and empty on the parent.
        var boundaryDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.Name(d.Kind) == "CpuParticleInputMaterial");
        var boundaryId = Guid.NewGuid();
        GraphNodeSnapshot AddBoundary(GraphNodeSnapshot node) => node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = [.. node.ChildGraph!.Nodes, new(boundaryId, boundaryDef.Kind, "Sprite Material", 20, 0,
                    boundaryDef.PortType, boundaryDef.PortCategory)],
                Connections = [.. node.ChildGraph!.Connections, new(boundaryId, spriteId, "material", "value")]
            }
        };
        var flowShared = WithSystem(node => Capacity(AddBoundary(AddSprite(node, spriteId)), 64));
        var (flowBytes, _) = ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(flowShared, resolver, systemId, ribbonId, spriteId);
        var flowRead = ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(flowBytes, project, "unreal.object-path").Descriptor;
        Require(flowRead.SpriteRendererId == spriteId && flowRead.SpriteScene!.AsSpan().SequenceEqual(read.SpriteScene!),
            "An empty Sprite-owned material input still resolves to the same builtin:white Sprite scene.");
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(flowShared with
        {
            Connections = [.. flowShared.Connections, new(sourceId, systemId, CpuParticleSchema.PortId(boundaryId), "value")]
        }, resolver, systemId, ribbonId, spriteId));        // The Sprite's own Engine Material on its own input becomes the slot-0
        // material of the shared Sprite, through the same explicit mapping rules.
        var materialDef = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var spriteMaterialId = Guid.NewGuid();
        var customShared = flowShared with
        {
            Nodes = [.. flowShared.Nodes, new(spriteMaterialId, materialDef.Kind, "Sprite Material", 0, 80,
                materialDef.PortType, materialDef.PortCategory)],
            Connections = [.. flowShared.Connections,
                new(spriteMaterialId, systemId, CpuParticleSchema.PortId(boundaryId), "value")]
        };
        var ribbonUse = resolver.Document.Uses.Single(use => use.NodeId == sourceId);
        var customResolver = new ResourceIdentityResolver(resolver.Document with
        {
            Uses = [.. resolver.Document.Uses, new(spriteMaterialId, "material:0", ribbonUse.ResourceId)]
        }, project, new Probe());
        var builtinMappings = flowShared with { ResourceIdentities = resolver.Document };
        var customMappings = customShared with { ResourceIdentities = customResolver.Document };
        Require(ReferenceEquals(PreviewResourceBindings.ValidateSharedCpuRibbonMappings(
                builtinMappings, sourceId, null), resolver.Document) &&
            ReferenceEquals(PreviewResourceBindings.ValidateSharedCpuRibbonMappings(
                customMappings, sourceId, spriteMaterialId), customResolver.Document),
            "The live shared export must accept both builtin Sprite and separately mapped Sprite materials.");
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(customMappings, sourceId, null));
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(customMappings, sourceId, sourceId));
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(customMappings, sourceId, Guid.NewGuid()));
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(customMappings with
        {
            ResourceIdentities = customResolver.Document with
            {
                Uses = [ribbonUse, new(spriteMaterialId, "material:0", ribbonUse.ResourceId, [Guid.NewGuid()])]
            }
        }, sourceId, spriteMaterialId));
        var instancePath = new[] { Guid.NewGuid(), Guid.NewGuid() };
        var childMappings = customMappings with
        {
            ResourceIdentities = customResolver.Document with
            {
                Uses = [ribbonUse with { InstancePath = instancePath },
                    new(spriteMaterialId, "material:0", ribbonUse.ResourceId, instancePath)]
            }
        };
        Require(ReferenceEquals(PreviewResourceBindings.ValidateSharedCpuRibbonMappings(
                childMappings, sourceId, spriteMaterialId, instancePath), childMappings.ResourceIdentities),
            "Nested shared materials must resolve within the complete Spawnable scope.");
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(
            childMappings, sourceId, spriteMaterialId, [instancePath[^1]]));
        Reject(() => PreviewResourceBindings.ValidateSharedCpuRibbonMappings(
            childMappings, sourceId, spriteMaterialId));
        var groupDef = GraphNodeDefinition.All.Single(d => d.Kind == GraphNodeKind.SpawnableGroup);
        var roleDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.Name(d.Kind) == CpuParticleSchema.SharedRendererRolesKind);
        var roleId = Guid.NewGuid();
        var authoredScope = customShared with
        {
            Nodes = [.. customShared.Nodes, new(roleId, roleDef.Kind, "Renderer Roles", 0, 0,
                roleDef.PortType, roleDef.PortCategory)],
            Connections = [.. customShared.Connections,
                new(systemId, roleId, "ribbon", CpuParticleSchema.RendererPortId(ribbonId)),
                new(systemId, roleId, "sprite", CpuParticleSchema.RendererPortId(spriteId))]
        };
        var nestedScope = new GraphSnapshot(
            [new(instancePath[0], groupDef.Kind, "Outer", 0, 0, groupDef.PortType, groupDef.PortCategory,
                ChildGraph: new GraphSnapshot(
                    [new(instancePath[1], groupDef.Kind, "Inner", 0, 0, groupDef.PortType, groupDef.PortCategory,
                        ChildGraph: authoredScope)], []))], [])
        { ResourceIdentities = childMappings.ResourceIdentities };
        var projection = CpuParticleSchema.RemoveChildSharedRendererRoles(nestedScope, instancePath, systemId,
            out var projectedRibbon, out var projectedSprite);
        var scopedResolver = new ResourceIdentityResolver(childMappings.ResourceIdentities!, project, new Probe());
        var scopedProfile = ExperimentalCpuRibbonPackage.ValidateChildSharedSpriteGraph(
            projection, instancePath[^1], systemId, projectedRibbon, projectedSprite);
        Require(scopedProfile.MaterialId == sourceId && scopedProfile.SpriteMaterialId == spriteMaterialId &&
            scopedProfile.Path.SequenceEqual(instancePath),
            "Nested shared export must resolve both materials at the complete authored scope.");
        var (nestedBytes, nestedManifest) = ExperimentalCpuRibbonPackage.CompileChildSharedSpriteDelivery(
            projection, scopedResolver, instancePath[^1], systemId, projectedRibbon, projectedSprite);
        var nestedDescriptor = ExperimentalCpuRibbonPackage.DeserializeChildMaterial(nestedBytes, project, "unreal.object-path").Descriptor;
        Require(nestedDescriptor.RendererId == ribbonId && nestedDescriptor.SpriteRendererId == spriteId &&
            nestedDescriptor.SpriteScene is { Length: > 0 } && nestedManifest.Length > 0,
            "Nested shared delivery preserves both renderer UUIDs and the Sprite scene.");
        var childTopology = Guid.NewGuid();
        var rootTopology = Guid.NewGuid();
        var rootSystemId = Guid.NewGuid();
        var rootMaterialId = Guid.NewGuid();
        var cpuDef = GraphNodeDefinition.All.Single(d => CpuParticleSchema.IsContainer(d.Kind));
        var rootChild = CpuParticleSchema.CreateChild(cpuDef.Kind);
        var rootRenderer = rootChild.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var rootInput = rootChild.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        NodeParameterSnapshot TopologyParameter(Guid id) =>
            new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                ParticleTopology.Encode(new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                    ParticleRibbonMode.Single, 1) { TopologyId = id }));
        var identifiedScope = authoredScope with
        {
            Nodes = authoredScope.Nodes.Select(node => node.Id == systemId
                ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParticleTopology.ParameterId),
                    TopologyParameter(childTopology)] } : node).ToArray()
        };
        var identifiedNested = nestedScope.Nodes[0] with
        {
            ChildGraph = nestedScope.Nodes[0].ChildGraph! with
            {
                Nodes = [nestedScope.Nodes[0].ChildGraph!.Nodes[0] with { ChildGraph = identifiedScope }]
            }
        };
        var effectDocument = childMappings.ResourceIdentities! with
        {
            Uses = [.. childMappings.ResourceIdentities!.Uses, new(rootMaterialId, "material:0", ribbonUse.ResourceId)]
        };
        var effectGraph = new GraphSnapshot(
        [
            identifiedNested,
            new(rootSystemId, cpuDef.Kind, "Root CPU", 0, 0, cpuDef.PortType, cpuDef.PortCategory,
                ChildGraph: rootChild, Parameters: [TopologyParameter(rootTopology)]),
            new(rootMaterialId, materialDef.Kind, "Root material", 0, 0, materialDef.PortType, materialDef.PortCategory)
        ], [new(rootMaterialId, rootSystemId, CpuParticleSchema.PortId(rootInput.Id), "value")])
        { ResourceIdentities = effectDocument };
        var effectSelection = ExperimentalCpuRibbonAuthoring.Collect(effectGraph);
        var effectResolver = new ResourceIdentityResolver(effectDocument, project, new Probe());
        ExperimentalCpuRibbonPackage.ValidateEffectEntries(effectSelection.Projected, effectSelection.Entries);
        var effectDelivery = ExperimentalCpuRibbonPackage.CompileEffectDelivery(effectSelection.Projected,
            effectResolver, effectSelection.Entries);
        var effectEntries = ExperimentalCpuRibbonPackage.DeserializeEffect(effectDelivery.Package, project).Entries;
        Require(effectEntries.Count == 2 &&
            effectEntries.Any(item => item.TopologyId == rootTopology && item.Descriptor.RendererId == rootRenderer.Id) &&
            effectEntries.Any(item => item.TopologyId == childTopology && item.Descriptor.SpriteRendererId == spriteId &&
                item.Descriptor.TemplateContainerId == instancePath[^1]),
            "The whole-effect package retains root and nested shared CPU renderer identities.");
        Reject(() => ExperimentalCpuRibbonPackage.ValidateChildSharedSpriteGraph(
            nestedScope, instancePath[^1], systemId, ribbonId, spriteId));
        var expectedSpritePath = customResolver.ResolveResource(ribbonUse.ResourceId, "material").Binding!.Value;
        var (customBytes, _) = ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(customShared, customResolver,
            systemId, ribbonId, spriteId);
        var customRead = ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(customBytes, project,
            "unreal.object-path").Descriptor;
        Require(customRead.RendererId == ribbonId && customRead.SpriteRendererId == spriteId &&
            customRead.MaterialResourceId == read.MaterialResourceId,
            "A custom Sprite material keeps both explicit renderer UUIDs and the Ribbon's own material.");
        using (var scene = JsonDocument.Parse(customRead.SpriteScene!))
        {
            var draw = scene.RootElement.GetProperty("cpuParticles")[0];
            var materials = draw.GetProperty("materials");
            Require(draw.GetProperty("assetPath").GetString() == "builtin:white" && materials.GetArrayLength() == 1 &&
                materials[0].GetProperty("slot").GetInt32() == 0 &&
                materials[0].GetProperty("path").GetString() == expectedSpritePath &&
                !draw.TryGetProperty("textures", out _) && !draw.TryGetProperty("inputs", out _),
                "The shared Sprite scene carries exactly the mapped slot-0 Unreal material.");
        }
        // Never drawn white instead: an unmapped Sprite material fails.
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(customShared, resolver,
            systemId, ribbonId, spriteId));
        // The Sprite material must be its own node, used only by the Sprite.
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(customShared with
        {
            Connections = [.. customShared.Connections, new(spriteMaterialId, ribbonId, "material", "value")]
        }, customResolver, systemId, ribbonId, spriteId));
        var ribbonInput = singleGraph.Nodes.Single(node => node.Id == systemId).ChildGraph!.Connections
            .Single(edge => edge.TargetNodeId == ribbonId && edge.TargetPortId == "material").SourceNodeId;
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(WithSystem(node => Capacity(AddSprite(node, spriteId), 64) is var added
            ? added with
            {
                ChildGraph = added.ChildGraph! with
                {
                    Connections = [.. added.ChildGraph!.Connections, new(ribbonInput, spriteId, "material", "value")]
                }
            } : added), resolver, systemId, ribbonId, spriteId));
        // The shared Sprite stage is bounded to 256 particles.
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(WithSystem(node => AddSprite(node, spriteId)),
            resolver, systemId, ribbonId, spriteId));
        Reject(() => ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(WithSystem(node => Capacity(AddSprite(node, spriteId), 257)),
            resolver, systemId, ribbonId, spriteId));
        // The Sprite reads particles, not Ribbon geometry: Cross (like Trail,
        // profile and wave) is accepted and round-trips through LFRD 16 flags.
        var crossShared = ExperimentalCpuRibbonPackage.CompileSharedSpriteDelivery(shared with
        {
            Nodes = shared.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                        ParticleTopology.Encode(new(ParticleTopology.CrossDiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                            ParticleRibbonMode.Cross, 1)))]
            }).ToArray()
        }, resolver, systemId, ribbonId, spriteId).Package;
        var crossRead = ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(crossShared, project, "unreal.object-path").Descriptor;
        Require(crossRead.Cross && crossRead.SpriteScene is not null && crossRead.TrailSettings is null,
            "Ribbon + Sprite keeps the Cross Ribbon shape.");
        // Tampered descriptors are rejected by the reader.
        var section = 32 + BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(24, 4));
        var sectionLength = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(section - 4, 4));
        var spriteOffset = section + sectionLength - read.SpriteScene!.Length - 4 - 16;
        var sameRenderer = bytes.ToArray();
        ribbonId.ToByteArray(bigEndian: true).CopyTo(sameRenderer, spriteOffset);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(sameRenderer, project, "unreal.object-path"));
        var wrongScene = bytes.ToArray();
        Guid.NewGuid().ToByteArray(bigEndian: true).CopyTo(wrongScene, spriteOffset);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(wrongScene, project, "unreal.object-path"));
        var badFlags = bytes.ToArray();
        // Root LFRD 16 has no bit 3; wave without a profile is invalid.
        BinaryPrimitives.WriteUInt32LittleEndian(badFlags.AsSpan(section + 12, 4), 8);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(badFlags, project, "unreal.object-path"));
        BinaryPrimitives.WriteUInt32LittleEndian(badFlags.AsSpan(section + 12, 4), 4);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeSharedSpriteMaterial(badFlags, project, "unreal.object-path"));
    }

    private static void VerifyPrivateCpuDirectMaterialDelivery(ResourceIdentityDocument original,
        EngineProjectIdentity project, EngineProjectIdentity other, Probe probe, Guid resourceId)
    {
        var cpu = GraphNodeDefinition.All.Single(d => CpuParticleSchema.IsContainer(d.Kind));
        var material = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var child = CpuParticleSchema.CreateChild(cpu.Kind);
        var renderer = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var input = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var systemId = Guid.NewGuid();
        var sourceId = Guid.NewGuid();
        var graph = new GraphSnapshot(
        [
            new(systemId, cpu.Kind, "CPU", 0, 0, cpu.PortType, cpu.PortCategory, ChildGraph: child),
            new(sourceId, material.Kind, "Material", 0, 0, material.PortType, material.PortCategory)
        ], [new(sourceId, systemId, CpuParticleSchema.PortId(input.Id), "value")]);
        var document = original with { Uses = [new(sourceId, "material:0", resourceId)], ParameterUses = [] };
        var resolver = new ResourceIdentityResolver(document, project, probe);
        Require(MainViewModel.TryGetCpuDiagnosticSelection(graph, systemId, out var selectedRenderer, out var selectedMaterial) &&
            selectedRenderer == renderer.Id && selectedMaterial == sourceId &&
            !MainViewModel.TryGetCpuDiagnosticSelection(graph, sourceId, out _, out _) &&
            !MainViewModel.TryGetCpuDiagnosticSelection(graph with { Nodes = [graph.Nodes[0]] }, systemId, out _, out _),
            "The explicit diagnostic selects one root CPU renderer and its material node.");
        var (oldBytes, oldManifest) = ExperimentalCpuRibbonPackage.CompileDelivery(graph, resolver, systemId, renderer.Id, 1, 1);
        Require(ExperimentalCpuRibbonPackage.ValidateGraphProfile(graph, systemId, renderer.Id) == sourceId,
            "The material export preflight identifies the exact root material source.");
        Reject(() => ExperimentalCpuRibbonPackage.ValidateGraphProfile(graph with { Connections = [] }, systemId, renderer.Id));
        Reject(() => ExperimentalCpuRibbonPackage.ValidateGraphProfile(graph, systemId, Guid.NewGuid()));
        var (bytes, manifest) = ExperimentalCpuRibbonPackage.CompileDirectMaterialDelivery(graph, resolver, systemId, renderer.Id, 1, 1);
        var diagnosticGraph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == systemId ? node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                        ParticleRibbonMode.Single, 1)))]
            } : node).ToArray()
        };
        var (diagnosticBytes, diagnosticManifest) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(diagnosticGraph, resolver, systemId, renderer.Id);
        Require(ExperimentalCpuRibbonPackage.ValidateDiagnosticGraph(diagnosticGraph, systemId, renderer.Id) == sourceId,
            "CPU diagnostic preflight validates the same connected material as its writer.");
        var crossGraph = diagnosticGraph with
        {
            Nodes = diagnosticGraph.Nodes.Select(node => node.Id == systemId ? node with
            {
                Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                        ParticleTopology.Encode(new(ParticleTopology.CrossDiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                            ParticleRibbonMode.Cross, 1)))]
            } : node).ToArray()
        };
        var (crossDiagnostic, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(crossGraph, resolver, systemId, renderer.Id);
        var (crossMaterial, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(crossGraph, resolver, systemId, renderer.Id);
        Require(ExperimentalCpuRibbonPackage.DeserializeCrossDiagnostic(crossDiagnostic, project, "unreal.object-path").Descriptor.Cross &&
            ExperimentalCpuRibbonPackage.DeserializeCrossMaterial(crossMaterial, project, "unreal.object-path").Descriptor.Cross,
            "CPU Cross has distinct diagnostic and material schemas.");
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(crossDiagnostic, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(crossMaterial, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeCrossMaterial(crossDiagnostic, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeCrossDiagnostic(crossMaterial, project, "unreal.object-path"));
        var singleGraph = diagnosticGraph with
        {
            Nodes = diagnosticGraph.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                        ParticleRibbonMode.Single, 1)))]
            }).ToArray()
        };
        Require(ExperimentalCpuRibbonPackage.HasAuthoredMaterialSource(
                ParticleTopology.Read(singleGraph.Nodes.Single(node => node.Id == systemId).Parameters)) &&
            !ExperimentalCpuRibbonPackage.HasAuthoredMaterialSource(null),
            "The editor and MCP route an explicit Single to authored material export, but not a draft-free root.");
        Require(ExperimentalCpuRibbonPackage.ValidateAuthoredMaterialGraph(singleGraph, systemId, renderer.Id) == sourceId,
            "The authored Single material export uses the connected material.");
        var (singleMaterial, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(singleGraph, resolver, systemId, renderer.Id);
        var singleRead = ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(singleMaterial, project, "unreal.object-path").Descriptor;
        Require(!singleRead.Cross && singleRead.WidthScale == 1 && singleRead.Relation == 1 &&
            singleRead.WidthCurve is null && singleRead.WidthWave is null && singleRead.TrailSettings is null,
            "An authored Single retains its width in the existing direct material schema.");
        Reject(() => ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(graph, resolver, systemId, renderer.Id));
        var firstTopology = Guid.NewGuid();
        var secondTopology = Guid.NewGuid();
        var secondSystem = Guid.NewGuid();
        var secondSource = Guid.NewGuid();
        var secondChild = CpuParticleSchema.CreateChild(cpu.Kind);
        var secondRenderer = secondChild.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var secondInput = secondChild.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        NodeParameterSnapshot TopologyParameter(Guid id) =>
            new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                ParticleTopology.Encode(new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                    ParticleRibbonMode.Single, 1) { TopologyId = id }));
        var effectDocument = document with
        {
            Uses = [new(sourceId, "material:0", resourceId), new(secondSource, "material:0", resourceId)]
        };
        var effectGraph = singleGraph with
        {
            Nodes = [.. singleGraph.Nodes.Select(node => node.Id == systemId
                    ? node with { Parameters = [TopologyParameter(firstTopology)] } : node),
                new(secondSystem, cpu.Kind, "CPU 2", 0, 0, cpu.PortType, cpu.PortCategory,
                    Parameters: [TopologyParameter(secondTopology)], ChildGraph: secondChild),
                new(secondSource, material.Kind, "Material 2", 0, 0, material.PortType, material.PortCategory)],
            Connections = [.. singleGraph.Connections,
                new(secondSource, secondSystem, CpuParticleSchema.PortId(secondInput.Id), "value")],
            ResourceIdentities = effectDocument
        };
        var effectSelection = ExperimentalCpuRibbonAuthoring.Collect(effectGraph);
        ExperimentalCpuRibbonPackage.ValidateEffectEntries(effectSelection.Projected, effectSelection.Entries);
        var effect = ExperimentalCpuRibbonPackage.CompileEffectDelivery(effectSelection.Projected,
            new ResourceIdentityResolver(effectDocument, project, probe), effectSelection.Entries);
        var decodedEffect = ExperimentalCpuRibbonPackage.DeserializeEffect(effect.Package, project);
        Require(decodedEffect.Entries.Count == 2 &&
            decodedEffect.Entries.Any(item => item.TopologyId == firstTopology && item.Descriptor.SystemId == systemId) &&
            decodedEffect.Entries.Any(item => item.TopologyId == secondTopology && item.Descriptor.RendererId == secondRenderer.Id),
            "A whole-effect export preserves both independently identified root CPU Ribbon systems.");
        var unlisted = new GraphNodeSnapshot(Guid.NewGuid(), cpu.Kind, "Unlisted CPU", 0, 0,
            cpu.PortType, cpu.PortCategory, ChildGraph: CpuParticleSchema.CreateChild(cpu.Kind));
        Reject(() => ExperimentalCpuRibbonPackage.ValidateEffectEntries(effectSelection.Projected with
            { Nodes = [.. effectSelection.Projected.Nodes, unlisted] }, effectSelection.Entries));
        Reject(() => ExperimentalCpuRibbonAuthoring.Collect(effectGraph with
        {
            Nodes = effectGraph.Nodes.Select(node => node.Id == systemId
                ? node with { Parameters = singleGraph.Nodes.Single(original => original.Id == systemId).Parameters }
                : node).ToArray()
        }));
        VerifySharedRibbonSpriteDelivery(singleGraph, resolver, project, systemId, renderer.Id, sourceId);
        var crossSection = 32 + BinaryPrimitives.ReadInt32LittleEndian(crossMaterial.AsSpan(24, 4));
        var badFlags = crossMaterial.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(badFlags.AsSpan(crossSection + 12, 4), 0);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeCrossMaterial(badFlags, project, "unreal.object-path"));
        var curve = new FCurveSnapshot([
            new(Guid.NewGuid(), 0, 0, 0, 2, CurveInterpolation.Cubic, 1.0 / 3.0 + 5e-10, 0.4),
            new(Guid.NewGuid(), 1, 3, -1, 0, CurveInterpolation.Linear, 0.6, 0.3)
        ]);
        var widthGraph = crossGraph with
        {
            Nodes = crossGraph.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.WidthProfileVersion,
                        ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Cross, 0) { WidthCurve = curve }))]
            }).ToArray()
        };
        var (widthMaterial, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(widthGraph, resolver, systemId, renderer.Id);
        var (widthDiagnostic, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(widthGraph, resolver, systemId, renderer.Id);
        var widthMaterialRead = ExperimentalCpuRibbonPackage.DeserializeWidthMaterial(widthMaterial, project, "unreal.object-path").Descriptor;
        var widthDiagnosticRead = ExperimentalCpuRibbonPackage.DeserializeWidthDiagnostic(widthDiagnostic, project, "unreal.object-path").Descriptor;
        Require(widthMaterialRead.Cross && widthMaterialRead.WidthScale == 0 &&
            widthMaterialRead.WidthCurve!.Keys.Select(k => (k.TimeSeconds, k.Value, k.InSlope, k.OutSlope, k.InWeight, k.OutWeight, k.Interpolation))
                .SequenceEqual(curve.Keys.Select(k => (k.TimeSeconds, k.Value, k.InSlope, k.OutSlope, k.InWeight, k.OutWeight, k.Interpolation))) &&
            widthDiagnosticRead.WidthScale == 0 && widthDiagnosticRead.Cross,
            "Width profiles roundtrip all fields, including weighted cubic and zero scale.");
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeCrossMaterial(widthMaterial, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWidthDiagnostic(widthMaterial, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWidthMaterial(widthDiagnostic, project, "unreal.object-path"));
        var badWidthFlags = widthMaterial.ToArray();
        var widthSection = 32 + BinaryPrimitives.ReadInt32LittleEndian(widthMaterial.AsSpan(24, 4));
        BinaryPrimitives.WriteUInt32LittleEndian(badWidthFlags.AsSpan(widthSection + 12, 4), 2);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWidthMaterial(badWidthFlags, project, "unreal.object-path"));
        Reject(() => ParticleTopology.RejectUnsupported(widthGraph));
        var singleWidthGraph = widthGraph with
        {
            Nodes = widthGraph.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.WidthProfileVersion,
                        ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 2) { WidthCurve = curve }))]
            }).ToArray()
        };
        var (singleWidthMaterial, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(singleWidthGraph, resolver, systemId, renderer.Id);
        Require(!ExperimentalCpuRibbonPackage.DeserializeWidthMaterial(singleWidthMaterial, project, "unreal.object-path").Descriptor.Cross,
            "Single width profile remains Single in schema 6.");
        var cpuWave = new CpuRibbonWidthWave(1, 2, -10, 1);
        var waveGraph = widthGraph with
        {
            Nodes = widthGraph.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.WidthWaveVersion,
                        ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Cross, 0)
                        { WidthCurve = curve, WidthWave = cpuWave }))]
            }).ToArray()
        };
        var (waveMaterial, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(waveGraph, resolver, systemId, renderer.Id);
        var (waveDiagnostic, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(waveGraph, resolver, systemId, renderer.Id);
        var waveRead = ExperimentalCpuRibbonPackage.DeserializeWaveMaterial(waveMaterial, project, "unreal.object-path").Descriptor;
        var wavePreview = ExperimentalCpuRibbonPackage.DeserializeWaveDiagnostic(waveDiagnostic, project, "unreal.object-path").Descriptor;
        Require(waveRead.Cross && waveRead.WidthScale == 0 && waveRead.WidthWave == cpuWave &&
            waveRead.MaterialContract == ExperimentalCpuRibbonPackage.DirectMaterialContract &&
            wavePreview.MaterialContract == ExperimentalCpuRibbonPackage.ColorDiagnosticContract &&
            wavePreview.WidthWave == cpuWave && wavePreview.WidthCurve!.Keys.Count == 2,
            "CPU schema 8/9 retain explicit wave and width settings.");
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWidthMaterial(waveMaterial, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWaveMaterial(waveDiagnostic, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWaveDiagnostic(waveMaterial, project, "unreal.object-path"));
        var malformedWave = waveMaterial.ToArray();
        BinaryPrimitives.WriteInt64LittleEndian(malformedWave.AsSpan(malformedWave.Length - 32, 8),
            BitConverter.DoubleToInt64Bits(2));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeWaveMaterial(malformedWave, project, "unreal.object-path"));
        var trailSettings = new CpuRibbonTrailSettings(32, 8, 0.1);
        GraphSnapshot TrailGraph(FCurveSnapshot? trailCurve, CpuRibbonWidthWave? trailWave, bool cross = false) => waveGraph with
        {
            Nodes = waveGraph.Nodes.Select(node => node.Id != systemId ? node : node with
            {
                Parameters = [new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.TrailVersion,
                        ParticleTopologyMode.Trail, cross ? ParticleRibbonMode.Cross : ParticleRibbonMode.Single, 1)
                        { WidthCurve = trailCurve, WidthWave = trailWave, TrailSettings = trailSettings }))]
            }).ToArray()
        };
        var (plainTrail, _) = ExperimentalCpuRibbonPackage.CompileAuthoredMaterialDelivery(TrailGraph(null, null), resolver, systemId, renderer.Id);
        var plainRead = ExperimentalCpuRibbonPackage.DeserializeTrailMaterial(plainTrail, project, "unreal.object-path").Descriptor;
        Require(plainRead.TrailSettings == trailSettings && plainRead.WidthCurve is null && plainRead.WidthWave is null && !plainRead.Cross,
            "Trail without an authored profile must not synthesize a subdividing identity profile.");
        var (waveTrail, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(TrailGraph(curve, cpuWave), resolver, systemId, renderer.Id);
        var (plainTrailDiagnostic, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(TrailGraph(null, null), resolver, systemId, renderer.Id);
        var (crossWaveTrail, _) = ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(TrailGraph(curve, cpuWave, true), resolver, systemId, renderer.Id);
        VerifyEngineColorFixtures(project, curve, cpuWave, diagnosticBytes, crossDiagnostic, widthDiagnostic, waveDiagnostic,
            plainTrailDiagnostic, waveTrail, crossWaveTrail);
        VerifyEngineColorWriter(project, document, systemId, renderer.Id, resourceId,
            [diagnosticGraph, crossGraph, widthGraph, waveGraph, TrailGraph(null, null), TrailGraph(curve, cpuWave), TrailGraph(curve, cpuWave, true)],
            [diagnosticBytes, crossDiagnostic, widthDiagnostic, waveDiagnostic, plainTrailDiagnostic, waveTrail, crossWaveTrail]);
        Reject(() => CpuRibbonEngineColorFixture.Create(bytes, project, new("Unity", Guid.NewGuid())));
        var trailRead = ExperimentalCpuRibbonPackage.DeserializeTrailDiagnostic(waveTrail, project, "unreal.object-path").Descriptor;
        Require(trailRead.TrailSettings == trailSettings && trailRead.WidthCurve!.Keys.Count == 2 && trailRead.WidthWave == cpuWave,
            "Trail diagnostic retains explicit profile and wave.");
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeTrailMaterial(waveTrail, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeTrailDiagnostic(plainTrail, project, "unreal.object-path"));
        var badTrail = plainTrail.ToArray();
        var trailSection = 32 + BinaryPrimitives.ReadInt32LittleEndian(badTrail.AsSpan(24, 4));
        BinaryPrimitives.WriteUInt32LittleEndian(badTrail.AsSpan(trailSection + 12, 4), 4);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeTrailMaterial(badTrail, project, "unreal.object-path"));
        Reject(() => ParticleTopology.RejectUnsupported(TrailGraph(null, null)));
        Reject(() => ExperimentalCpuRibbonPackage.CompileColorDiagnosticDelivery(graph, resolver, systemId, renderer.Id));
        Reject(() => ExperimentalCpuRibbonPackage.CompileDelivery(diagnosticGraph, resolver, systemId, renderer.Id, 1, 1));
        Reject(() => ExperimentalCpuRibbonPackage.CompileDirectMaterialDelivery(diagnosticGraph, resolver, systemId, renderer.Id, 1, 1));
        Reject(() => ExperimentalCpuRibbonPackage.ValidateGraphProfile(diagnosticGraph, systemId, renderer.Id));
        var oldRead = ExperimentalCpuRibbonPackage.Deserialize(oldBytes, project, "unreal.object-path");
        var directRead = ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(bytes, project, "unreal.object-path");
        var diagnosticRead = ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(diagnosticBytes, project, "unreal.object-path");
        using var oldJson = JsonDocument.Parse(oldManifest);
        using var directJson = JsonDocument.Parse(manifest);
        using var diagnosticJson = JsonDocument.Parse(diagnosticManifest);
        Require(oldRead.Descriptor.MaterialContract is null &&
            directRead.Descriptor.MaterialContract == ExperimentalCpuRibbonPackage.DirectMaterialContract &&
            diagnosticRead.Descriptor.MaterialContract == ExperimentalCpuRibbonPackage.ColorDiagnosticContract &&
            diagnosticRead.Descriptor.Relation == 1 && diagnosticRead.Descriptor.WidthScale == 1 &&
            directRead.Descriptor.RendererId == renderer.Id && directRead.Descriptor.MaterialResourceId == resourceId &&
            oldJson.RootElement.GetProperty("materialContract").GetString() == ExperimentalCpuRibbonPackage.LegacyMaterialContract &&
            directJson.RootElement.GetProperty("materialContract").GetString() == ExperimentalCpuRibbonPackage.DirectMaterialContract &&
            diagnosticJson.RootElement.GetProperty("materialContract").GetString() == ExperimentalCpuRibbonPackage.ColorDiagnosticContract &&
            diagnosticJson.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(diagnosticBytes)).ToLowerInvariant() &&
            directJson.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
            "Legacy, direct and PIE diagnostic profiles have distinct descriptors and matching manifests.");
        Reject(() => ExperimentalCpuRibbonPackage.Deserialize(bytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(oldBytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.Deserialize(diagnosticBytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(diagnosticBytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(bytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(oldBytes, project, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(bytes, other, "unreal.object-path"));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(bytes, project, "unity.addressable"));
        var malformed = bytes.ToArray();
        var contractOffset = malformed.AsSpan().IndexOf(Encoding.UTF8.GetBytes(ExperimentalCpuRibbonPackage.DirectMaterialContract));
        Require(contractOffset >= 0, "Direct contract is stored in the package.");
        malformed[contractOffset] = (byte)'X';
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(malformed, project, "unreal.object-path"));
        var malformedDiagnostic = diagnosticBytes.ToArray();
        var diagnosticOffset = malformedDiagnostic.AsSpan().IndexOf(Encoding.UTF8.GetBytes(ExperimentalCpuRibbonPackage.ColorDiagnosticContract));
        Require(diagnosticOffset >= 0, "Diagnostic purpose is stored in the package.");
        malformedDiagnostic[diagnosticOffset] = (byte)'X';
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(malformedDiagnostic, project, "unreal.object-path"));
        var sectionOffset = 32 + BinaryPrimitives.ReadInt32LittleEndian(diagnosticBytes.AsSpan(24, 4));
        Require(diagnosticBytes.AsSpan(sectionOffset, 4).SequenceEqual("LFRD"u8), "Diagnostic contains an LFRD section.");
        var wrongRelation = diagnosticBytes.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(wrongRelation.AsSpan(sectionOffset + 80, 4), 2);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(wrongRelation, project, "unreal.object-path"));
        var wrongWidth = diagnosticBytes.ToArray();
        BinaryPrimitives.WriteInt64LittleEndian(wrongWidth.AsSpan(sectionOffset + 84, 8), BitConverter.DoubleToInt64Bits(2));
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(wrongWidth, project, "unreal.object-path"));
        var forgedVersion = diagnosticBytes.ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(forgedVersion.AsSpan(sectionOffset + 4, 2), 2);
        Reject(() => ExperimentalCpuRibbonPackage.DeserializeDirectMaterial(forgedVersion, project, "unreal.object-path"));
        Reject(() => PrivateRibbonResourceDelivery.WritePair(
            Path.Combine(Environment.CurrentDirectory, "invalid-private-ribbon.lfxp"), ".lfxp", bytes, oldManifest));
        Reject(() => PrivateRibbonResourceDelivery.WritePair(
            Path.Combine(Environment.CurrentDirectory, "invalid-private-ribbon.lfxp"), ".lfxp", diagnosticBytes, manifest));
        VerifyPrivateRibbonPairWrite(bytes, manifest);
        var directory = Path.Combine(Environment.CurrentDirectory, ".private-ribbon-test-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            var materialPath = Path.Combine(directory, "material.lfxp");
            ExperimentalCpuRibbonPackage.SaveDirectMaterialDelivery(materialPath, graph, resolver, systemId, renderer.Id, 1, 1);
            Require(File.ReadAllBytes(materialPath).SequenceEqual(bytes) &&
                File.ReadAllBytes(Path.Combine(directory, "material.lfxribbon.json")).SequenceEqual(manifest),
                "The explicit cooked material export saves the separate v2 package and companion.");
            try
            {
                ExperimentalCpuRibbonPackage.SaveDirectMaterialDelivery(materialPath, graph, resolver, systemId, renderer.Id, 1, 1);
                throw new Exception("Existing material experiment overwritten.");
            }
            catch (IOException) { }
            var path = Path.Combine(directory, "preview.lfxp");
            ExperimentalCpuRibbonPackage.SaveColorDiagnosticDelivery(path, diagnosticGraph, resolver, systemId, renderer.Id);
            Require(File.ReadAllBytes(path).SequenceEqual(diagnosticBytes) &&
                File.ReadAllBytes(Path.Combine(directory, "preview.lfxribbon.json")).SequenceEqual(diagnosticManifest),
                "The explicit PIE diagnostic saves its distinct v3 .lfxp payload and companion.");
            try
            {
                ExperimentalCpuRibbonPackage.SaveColorDiagnosticDelivery(path, diagnosticGraph, resolver, systemId, renderer.Id);
                throw new Exception("Existing diagnostic overwritten.");
            }
            catch (IOException) { }
            try
            {
                ExperimentalCpuRibbonPackage.SaveDirectMaterialDelivery(path, graph, resolver, systemId, renderer.Id, 1, 1);
                throw new Exception("Material export overwrote the diagnostic.");
            }
            catch (IOException) { }
            Require(File.ReadAllBytes(path).SequenceEqual(diagnosticBytes), "V2 export preserves existing v3 bytes.");
            var collision = Path.Combine(directory, "existing.lfxp");
            File.WriteAllBytes(collision, [1]);
            try
            {
                ExperimentalCpuRibbonPackage.SaveColorDiagnosticDelivery(
                    collision, diagnosticGraph, resolver, systemId, renderer.Id);
                throw new Exception("Diagnostic collided with an ordinary package.");
            }
            catch (IOException) { }
            Require(!File.Exists(Path.Combine(directory, "existing.lfxribbon.json")) &&
                File.ReadAllBytes(collision).SequenceEqual(new byte[] { 1 }),
                "Diagnostic does not create a companion beside an existing ordinary package.");
        }
        finally { Directory.Delete(directory, recursive: true); }
    }

    private static void WriteCompilerFixtureWhenRequested()
    {
        var path = Environment.GetEnvironmentVariable("LIBERAFX_LFGD_FIXTURE_PATH");
        if (string.IsNullOrWhiteSpace(path)) return;
        var target = Path.GetFullPath(path);
        var root = Path.GetFullPath(Environment.CurrentDirectory).TrimEnd(Path.DirectorySeparatorChar) +
            Path.DirectorySeparatorChar;
        if (!target.StartsWith(root, OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
            throw new InvalidDataException("The private compiler fixture must be written inside the current project directory.");
        var project = new EngineProjectIdentity("Unreal", Guid.Parse("11111111-1111-4111-8111-111111111111"));
        var systemId = Guid.Parse("22222222-2222-4222-8222-222222222222");
        var rendererId = Guid.Parse("33333333-3333-4333-8333-333333333333");
        var resourceId = Guid.Parse("44444444-4444-4444-8444-444444444444");
        var materialNodeId = Guid.Parse("55555555-5555-4555-8555-555555555555");
        var sample = GpuSamples.CreateEmitter(64);
        var state = new GpuEditorState
        {
            Program = sample with
            {
                Version = 2,
                SpawnRate = 10,
                Resources = [],
                Flow = [sample.Flow[0] with { SpawnShape = null }, sample.Flow[1],
                    new() { Id = "privateRibbon", Kind = FlowKind.RenderRibbon, RendererId = rendererId }]
            }
        };
        var gpu = GraphNodeDefinition.All.Single(d => GpuParticleEditorService.IsGpu(d.Kind));
        var material = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var graph = new GraphSnapshot(
        [
            new(systemId, gpu.Kind, "GPU", 0, 0, gpu.PortType, gpu.PortCategory,
                Parameters: [new("gpuState", "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]),
            new(materialNodeId, material.Kind, "Material", 0, 0, material.PortType, material.PortCategory)
        ], [new(materialNodeId, systemId, "proceduralMaterial", "value")]);
        var document = new ResourceIdentityDocument(1,
            [new(resourceId, "material", "Fixture")],
            [new(project, resourceId, "material", new("unreal.object-path", "/Game/DecoderOnly/Materials/M_Ribbon.M_Ribbon"))],
            [], [new(materialNodeId, "material:0", resourceId)], []);
        ExperimentalGpuRibbonDelivery.SaveDelivery(target, graph,
            new ResourceIdentityResolver(document, project, new Probe()), systemId);
    }

    private static void VerifyEngineColorWriter(EngineProjectIdentity sourceProject, ResourceIdentityDocument document,
        Guid systemId, Guid rendererId, Guid resourceId, GraphSnapshot[] graphs, byte[][] sources)
    {
        foreach (var engine in new[] { "Unity", "Godot" })
        {
            var target = new EngineProjectIdentity(engine, Guid.NewGuid());
            var binding = engine == "Unity"
                ? new OpaqueBinding("unity.asset-guid-local-id.v1", "00000000-0000-0000-0000-000000000001:1")
                : new OpaqueBinding("godot.res-path.v1", "res://fixture.tres");
            var mapped = document with
            {
                ResourceBindings = [new(target, resourceId, "material", binding)],
                ParameterBindings = []
            };
            var resolver = new ResourceIdentityResolver(mapped, target, new Probe { ActualKind = "material" });
            for (var index = 0; index < graphs.Length; index++)
            {
                var before = JsonSerializer.Serialize(graphs[index]);
                var (package, manifest) = ExperimentalCpuRibbonPackage.CompileEngineColorDiagnosticDelivery(
                    graphs[index], resolver, systemId, rendererId);
                Require(before == JsonSerializer.Serialize(graphs[index]),
                    "Diagnostic export must not alter authored topology or saved graph state.");
                var independent = CpuRibbonEngineColorFixture.Create(sources[index], sourceProject, target);
                Require(package.AsSpan().SequenceEqual(independent),
                    "Real authoring writer must match the independent engine diagnostic fixture for every profile.");
                using var json = JsonDocument.Parse(manifest);
                Require(json.RootElement.GetProperty("project").GetProperty("engine").GetString() == engine &&
                    json.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(package)).ToLowerInvariant() &&
                    json.RootElement.GetProperty("evidence").GetString() == "caller-supplied-snapshot-not-live",
                    "The companion identifies the exact package but does not confer authority.");
            }
            var wrong = mapped with { ResourceBindings = [new(target, resourceId, "material", new("unreal.object-path", "/Game/M.M"))] };
            Reject(() => ExperimentalCpuRibbonPackage.CompileEngineColorDiagnosticDelivery(graphs[0],
                new ResourceIdentityResolver(wrong, target, new Probe { ActualKind = "material" }), systemId, rendererId));
        }
        Reject(() => ExperimentalCpuRibbonPackage.CompileEngineColorDiagnosticDelivery(graphs[0],
            new ResourceIdentityResolver(document, sourceProject, new Probe { ActualKind = "material" }), systemId, rendererId));
    }

    private static void VerifyEngineColorFixtures(EngineProjectIdentity sourceProject, FCurveSnapshot curve,
        CpuRibbonWidthWave wave, params byte[][] sources)
    {
        var expectedFlags = new uint[] { 0, 1, 3, 7, 0, 6, 7 };
        for (var index = 0; index < sources.Length; index++)
        {
            foreach (var engine in new[] { "Unity", "Godot" })
            {
                var target = new EngineProjectIdentity(engine, Guid.NewGuid());
                var fixture = CpuRibbonEngineColorFixture.Create(sources[index], sourceProject, target);
                var baseLength = BinaryPrimitives.ReadInt32LittleEndian(fixture.AsSpan(24, 4));
                var sourceBaseLength = BinaryPrimitives.ReadInt32LittleEndian(sources[index].AsSpan(24, 4));
                var sectionOffset = 32 + baseLength;
                Require(baseLength == sourceBaseLength &&
                    fixture.AsSpan(28, baseLength).SequenceEqual(sources[index].AsSpan(28, sourceBaseLength)) &&
                    BinaryPrimitives.ReadInt64LittleEndian(fixture.AsSpan(8, 8)) == fixture.Length &&
                    BinaryPrimitives.ReadInt32LittleEndian(fixture.AsSpan(sectionOffset - 4, 4)) == fixture.Length - sectionOffset,
                    "The fixture retains the authored CPU payload and a bounded carrier.");
                using var stream = new MemoryStream(fixture, sectionOffset, fixture.Length - sectionOffset);
                using var fields = new BinaryReader(stream, Encoding.UTF8);
                Require(fields.ReadBytes(4).AsSpan().SequenceEqual("LFRD"u8) &&
                    fields.ReadUInt16() == (index >= 4 ? 15 : 14) && fields.ReadUInt16() == 0 &&
                    fields.ReadUInt32() == (index >= 4 ? 2u : 1u) && fields.ReadUInt32() == expectedFlags[index],
                    "Each engine fixture keeps the authored topology, mode, profile and wave flags.");
                var ids = fields.ReadBytes(48);
                Require(ids.AsSpan().SequenceEqual(sources[index].AsSpan(32 + sourceBaseLength + 16, 48)),
                    "The authored system, renderer and resource provenance IDs must be preserved.");
                Require(new Guid(fields.ReadBytes(16), bigEndian: true) == target.ProjectId &&
                    fields.ReadUInt32() == 1, "The fixture has the explicit target project and fixed relation.");
                Require(fields.ReadDouble() == (index is 2 or 3 ? 0 : 1),
                    "The authored width scale must be preserved.");
                string Text() => Encoding.UTF8.GetString(fields.ReadBytes(checked((int)fields.ReadUInt32())));
                Require(Text() == engine &&
                    Text() == (engine == "Unity" ? "unity.asset-guid-local-id.v1" : "godot.res-path.v1") &&
                    Text() == (engine == "Unity" ? "00000000-0000-0000-0000-000000000001:1" : "res://fixture.tres") &&
                    Text() == (engine == "Unity" ? "unity.cpu-vertex-color-diagnostic-v1" : "godot.cpu-vertex-color-diagnostic-v1"),
                    "Engine-owned diagnostic contracts and fixture-only provenance remain distinct.");
                if ((expectedFlags[index] & 2) != 0)
                {
                    var count = fields.ReadUInt32();
                    Require(count == 2, "Width keys were lost.");
                    foreach (var key in curve.Keys)
                    {
                        Require(fields.ReadDouble() == key.TimeSeconds && fields.ReadDouble() == key.Value &&
                            fields.ReadDouble() == key.InSlope && fields.ReadDouble() == key.OutSlope &&
                            fields.ReadDouble() == key.InWeight && fields.ReadDouble() == key.OutWeight &&
                            fields.ReadUInt32() == (uint)key.Interpolation,
                            "Width keys must retain their exact authored values.");
                    }
                }
                if ((expectedFlags[index] & 4) != 0)
                    Require(fields.ReadDouble() == wave.Amplitude && fields.ReadDouble() == wave.DistanceCycles &&
                        fields.ReadDouble() == wave.CyclesPerSecond && fields.ReadDouble() == wave.PhaseCycles,
                        "Wave parameters must retain their exact authored values.");
                if (index >= 4)
                    Require(fields.ReadUInt32() == 32 && fields.ReadUInt32() == 8 && fields.ReadDouble() == 0.1,
                        "Trail limits and movement threshold must be preserved.");
                Require(stream.Position == stream.Length, "The fixture must not append unknown descriptor data.");
                Reject(() => ExperimentalCpuRibbonPackage.DeserializeColorDiagnostic(fixture, sourceProject, "unreal.object-path"));
                Reject(() => ExperimentalCpuRibbonPackage.DeserializeTrailDiagnostic(fixture, sourceProject, "unreal.object-path"));
            }
        }
        Reject(() => CpuRibbonEngineColorFixture.Create(sources[0], sourceProject, new("Unreal", Guid.NewGuid())));
        Reject(() => CpuRibbonEngineColorFixture.Create(sources[0], sourceProject, new("Unity", Guid.Empty)));
        Reject(() => CpuRibbonEngineColorFixture.Create(sources[0][..^1], sourceProject, new("Unity", Guid.NewGuid())));
    }

    private static void Reject(Action action)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException("Unsupported private Ribbon material mapping was accepted.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class Probe : IResourceBindingProbe
    {
        public bool Online { get; set; } = true;
        public ResourceResolutionStatus Status { get; set; } = ResourceResolutionStatus.Resolved;
        public string? ActualKind { get; set; }
        public bool Throw { get; set; }
        public bool IsOnline(EngineProjectIdentity project) => Online;
        public ResourceProbeResult QueryResource(EngineProjectIdentity project, OpaqueBinding binding)
        {
            if (Throw) throw new InvalidOperationException("adapter error");
            return new(Status, ActualKind ?? (binding.Value.Contains("Materials", StringComparison.Ordinal) ? "material" : "model"));
        }
        public ResourceProbeResult QueryParameter(EngineProjectIdentity project, OpaqueBinding resourceBinding, OpaqueBinding parameterBinding) =>
            new(Status, ActualKind ?? "scalar");
    }
}
