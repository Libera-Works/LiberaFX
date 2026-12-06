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
                    new FlowStep { Id = "sprite", Kind = FlowKind.RenderSprite, RendererId = Guid.NewGuid(), TopologyId = sharedTopologyId }]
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
