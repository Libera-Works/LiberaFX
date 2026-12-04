using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Gpu;

// Private decoder fixture/delivery only; it does not authorize or start playback.
internal static class ExperimentalGpuRibbonDelivery
{
    internal const string MaterialContract = "unreal.gpu-unlit-translucent-rgba-uv0-v1";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        Converters = { new JsonStringEnumConverter(null, false) }
    };

    internal static (byte[] Delivery, byte[] Manifest) Compile(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, long sequence = 0) =>
        CompileCore(graph, resolver, systemId, sequence, allowCrossCarrier: false);

    private static (byte[] Delivery, byte[] Manifest) CompileCore(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, long sequence, bool allowCrossCarrier,
        IReadOnlyList<Guid>? materialScope = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(resolver);
        var (system, material) = ValidateGraphProfile(graph, systemId);
        if (resolver.Project.Engine != "Unreal" || resolver.Project.ProjectId == Guid.Empty ||
            sequence < 0 || sequence > 9007199254740991L ||
            graph.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("Private GPU Ribbon target, source snapshot or sequence is invalid.");
        var state = GpuParticleEditorService.ReadState(system);
        var shared = state.Program.SharedTopology;
        if (shared is not null && !GpuParticleEditorService.SharedRibbonExportAvailable)
            throw new InvalidDataException("Shared GPU Ribbon and Sprite export is not yet available.");
        if (shared is not null && !allowCrossCarrier)
            throw new InvalidDataException("Shared GPU Ribbon and Sprite require a cooked carrier.");
        if ((state.RibbonMode is not null || state.RibbonWidthProfile is not null || state.RibbonTrail is not null) && !allowCrossCarrier)
            throw new InvalidDataException("This raw GPU material package does not support Cross, width profiles or Trail.");
        var definition = GraphNodeDefinition.Find(material.Kind)!;
        var binding = materialScope is null
            ? PrivateRibbonResourceDelivery.ResolveRootMaterial(resolver, material.Id)
            : ResolveScopedMaterial(resolver, material.Id, materialScope);
        if (binding.Binding.Format != "unreal.object-path" ||
            binding.Binding.Value.Length > 1024 ||
            !Regex.IsMatch(binding.Binding.Value, @"^/[A-Za-z0-9_]+(?:/[A-Za-z0-9_]+)+\.[A-Za-z0-9_]+$",
                RegexOptions.CultureInvariant))
            throw new InvalidDataException("Private GPU Ribbon requires a supported Unreal asset object path.");
        var slots = RenderNodeSchema.ReadMaterials(definition, material.Parameters);
        if (slots.Any(slot => slot.Slot != 0 ||
                !string.IsNullOrEmpty(slot.Path) && slot.Path != binding.Binding.Value) || slots.Count > 1)
            throw new InvalidDataException("Private GPU Ribbon material schema and project binding differ.");

        var compiled = GpuCompiler.CompilePrivateRibbon(state.Program);
        var backendErrors = GpuBackendCapabilities.Unreal.Validate(compiled);
        if (backendErrors.Count != 0) throw new GpuValidationException(backendErrors);
        var renderer = state.Program.Flow[2];
        var rendererId = renderer.RendererId!.Value;
        var sprite = shared is null ? null : state.Program.Flow[3];
        if (shared is not null && (shared.Id == systemId || rendererId == systemId ||
            sprite!.RendererId == systemId))
            throw new InvalidDataException("GPU system, topology and renderer identities must be distinct.");
        var shader = compiled.EmitUsf();
        using var metadata = JsonDocument.Parse(compiled.ExportMetadataJson(ShaderFormat.Usf));
        object descriptor = new
        {
            projectId = resolver.Project.ProjectId, systemId, rendererId,
            materialResourceId = binding.Use.ResourceId, rendererFlowId = renderer.Id,
            programId = compiled.ProgramId, contentHash = compiled.ContentHash,
            sourceHash = shader.ContentHash, capacity = compiled.Capacity,
            scope = "Root", space = "World", policy = state.RibbonTrail is null
                ? "gpu-sequential-root-spawn-update-v1" : "gpu-particle-trail-root-spawn-update-v1",
            mode = state.RibbonMode ?? "Single", up = "Y", uv = "Stretch", width = "ParticleSizeX",
            color = "ParticleRgba", engine = "Unreal", bindingFormat = binding.Binding.Format,
            bindingValue = binding.Binding.Value, materialContract = MaterialContract
        };
        var topologyGraphPlan = GpuParticleEditorService.CompileTopologyGraphPlan(system);
        if (state.RibbonTrail is not null || state.RibbonWidthProfile is not null || topologyGraphPlan is not null)
        {
            if (state.RibbonWidthProfile is { } profile)
                GpuRibbonWidthValidation.Validate(profile, state.RibbonWidthWave);
            if (state.RibbonTrail is { } trail)
                GpuRibbonWidthValidation.ValidateTrail(trail, compiled.Capacity);
            var extended = JsonSerializer.SerializeToNode(descriptor, Json)!.AsObject();
            extended["widthProfile"] = JsonSerializer.SerializeToNode(state.RibbonWidthProfile, Json);
            extended["widthWave"] = JsonSerializer.SerializeToNode(state.RibbonWidthWave, Json);
            if (state.RibbonTrail is not null)
                extended["trail"] = JsonSerializer.SerializeToNode(state.RibbonTrail, Json);
            if (topologyGraphPlan is not null)
                extended["topologyGraphPlan"] = JsonSerializer.SerializeToNode(topologyGraphPlan, Json);
            descriptor = extended;
        }
        if (shared is not null)
        {
            var extended = JsonSerializer.SerializeToNode(descriptor, Json)!.AsObject();
            extended["sharedTopology"] = JsonSerializer.SerializeToNode(new
            {
                topologyId = shared.Id, spriteRendererId = sprite!.RendererId!.Value, spriteFlowId = sprite.Id
            }, Json);
            descriptor = extended;
        }
        var ribbonBinding = JsonSerializer.SerializeToNode(new
        {
            flowId = renderer.Id, rendererId, renderer = "private:ordered-ribbon",
            material = binding.Binding.Value, projectId = resolver.Project.ProjectId,
            materialResourceId = binding.Use.ResourceId, materialContract = MaterialContract
        }, Json)!.AsObject();
        if (shared is not null) ribbonBinding["topologyId"] = JsonValue.Create(shared.Id);
        var rendererBindings = new List<JsonNode> { ribbonBinding };
        if (shared is not null)
            rendererBindings.Add(JsonSerializer.SerializeToNode(new
            {
                flowId = sprite!.Id, rendererId = sprite.RendererId!.Value,
                renderer = "private:shared-sprite", material = "builtin:white", topologyId = shared.Id
            }, Json)!);
        var program = new
        {
            programSequence = sequence, nodeId = systemId, canonicalJson = compiled.CanonicalJson,
            metadata = metadata.RootElement, shaderSource = shader.Text,
            registerKernels = compiled.RegisterKernels.Select(kernel => new
            {
                id = kernel.KernelId, stage = kernel.Stage,
                base64 = Convert.ToBase64String(kernel.SerializeLittleEndian())
            }).ToArray(),
            resourceAssetPaths = new Dictionary<string, string>(), rendererBindingsVersion = 4,
            rendererBindings
        };
        var delivery = JsonSerializer.SerializeToUtf8Bytes(new { format = "LFGD", version = shared is null ? 1 : 2, descriptor, program }, Json);
        var manifest = PrivateRibbonResourceDelivery.CreateManifest(delivery, resolver.Project, systemId,
            rendererId, binding, MaterialContract);
        return (delivery, manifest);
    }

    internal static (GraphNodeSnapshot System, GraphNodeSnapshot Material) ValidateGraphProfile(
        GraphSnapshot graph, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        if (systemId == Guid.Empty ||
            graph.Nodes.Count != 2 || graph.Connections.Count != 1 ||
            graph.ExposedItems is { Count: > 0 } || ResourceIdentityExport.HasEmbeddedMetadata(graph) ||
            graph.Nodes.Any(node => node.ChildGraph is not null && !ParticleEmission.TryStaticDefaults(node.ChildGraph, out _, out _) || node.GroupAsset is not null))
            throw new InvalidDataException("Private GPU Ribbon requires one root system and one material source.");
        var system = graph.Nodes.SingleOrDefault(node => node.Id == systemId && GpuParticleEditorService.IsGpu(node.Kind))
            ?? throw new InvalidDataException("Private GPU Ribbon system identity is invalid.");
        var edge = graph.Connections[0];
        var material = graph.Nodes.SingleOrDefault(node => node.Id == edge.SourceNodeId &&
            GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial");
        if (material is null || edge.TargetNodeId != systemId || edge.TargetPortId != "proceduralMaterial" ||
            edge.SourcePortId != "value")
            throw new InvalidDataException("Private GPU Ribbon requires an explicit root Engine Material connection.");
        ParticleTopology.RejectUnsupported(system.Parameters);
        var state = GpuParticleEditorService.ReadState(system);
        if (state.Fluid2D is not null || state.FluidRenderer is not null || state.FluidAutomaticPlane is not null ||
            state.ResourcePlanDraft is not null || state.GeneratedResources is { Count: > 0 } ||
            state.GeneratedConsumers is { Count: > 0 } || state.ResourceAssetPaths.Count != 0 ||
            state.RendererSettings.Count != 0 || state.Drafts.Count != 0 ||
            ParticleMaterialBindings.ReadAll(system.Parameters).Count != 0 ||
            system.Parameters?.Any(parameter => parameter.Id == "burstCount" &&
                (parameter.Value.ValueKind != JsonValueKind.Number || !parameter.Value.TryGetDouble(out var count) || count != 0)) == true)
            throw new InvalidDataException("Private GPU Ribbon does not support additional inputs or renderer settings.");
        var definition = GraphNodeDefinition.Find(material.Kind)!;
        if (RenderNodeSchema.Read(definition, material.Parameters).Count != 0)
            throw new InvalidDataException("Private GPU Ribbon does not support material parameter overrides.");
        return (system, material);
    }

    internal static void SaveDelivery(string path, GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, long sequence = 0)
    {
        var (delivery, manifest) = Compile(graph, resolver, systemId, sequence);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfgd", delivery, manifest);
    }

    internal static (byte[] Package, byte[] Manifest) CompileCookedCarrier(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId) =>
        CompileCookedCarrierCore(graph, resolver, systemId, null);

    internal static (byte[] Package, byte[] Manifest) CompileScopedCookedCarrier(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, IReadOnlyList<Guid> materialScope) =>
        CompileCookedCarrierCore(graph, resolver, systemId, materialScope);

    private static PrivateRibbonResourceDelivery.Material ResolveScopedMaterial(
        ResourceIdentityResolver resolver, Guid materialId, IReadOnlyList<Guid> scope)
    {
        var uses = resolver.Document.Uses.Where(use => use.NodeId == materialId &&
            use.Location == "material:0" && ResourceIdentityScope.Equal(use.InstancePath, scope)).ToArray();
        if (materialId == Guid.Empty || uses.Length != 1 || uses[0].ResourceId == Guid.Empty ||
            resolver.Document.ParameterUses.Any(use => use.NodeId == materialId &&
                ResourceIdentityScope.Equal(use.InstancePath, scope)))
            throw new InvalidDataException("A GPU Ribbon prototype needs one scoped material mapping without parameter overrides.");
        var resolution = resolver.ResolveResource(uses[0].ResourceId, "material");
        if (resolution.Status != ResourceResolutionStatus.Resolved || resolution.Binding is null)
            throw new InvalidDataException("The scoped GPU Ribbon material mapping is unavailable or unsupported.");
        // The prototype is a root-local carrier; the whole-effect mapping remains scoped.
        return new(resolver.Project, uses[0] with { InstancePath = null }, resolution.Binding);
    }

    private static (byte[] Package, byte[] Manifest) CompileCookedCarrierCore(GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId, IReadOnlyList<Guid>? materialScope)
    {
        var (delivery, sourceManifest) = CompileCore(graph, resolver, systemId, 0, allowCrossCarrier: true,
            materialScope: materialScope);
        if (delivery.Length > 16 * 1024 * 1024 - 28)
            throw new InvalidDataException("GPU cooked Ribbon package exceeds its limit.");
        try { using var validated = JsonDocument.Parse(delivery, new JsonDocumentOptions { MaxDepth = 32 }); }
        catch (JsonException ex) { throw new InvalidDataException("GPU cooked Ribbon payload exceeds JSON limits.", ex); }
        var package = new byte[28 + delivery.Length];
        "LFXP"u8.CopyTo(package);
        var state = GpuParticleEditorService.ReadState(graph.Nodes.Single(node => node.Id == systemId));
        BinaryPrimitives.WriteUInt16LittleEndian(package.AsSpan(4), state.RibbonTrail is not null ? (ushort)15 :
            state.RibbonWidthProfile is not null ? (ushort)13 :
            state.RibbonMode == "Cross" ? (ushort)11 : (ushort)9);
        BinaryPrimitives.WriteUInt16LittleEndian(package.AsSpan(6), 24);
        BinaryPrimitives.WriteInt64LittleEndian(package.AsSpan(8), package.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(package.AsSpan(16), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(package.AsSpan(20), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(package.AsSpan(24), (uint)delivery.Length);
        delivery.CopyTo(package, 28);
        var companion = JsonNode.Parse(sourceManifest)?.AsObject()
            ?? throw new InvalidDataException("Invalid GPU cooked Ribbon manifest.");
        companion["packageSha256"] = Convert.ToHexString(SHA256.HashData(package)).ToLowerInvariant();
        var manifest = JsonSerializer.SerializeToUtf8Bytes(companion, Json);
        if (manifest.Length > 65536) throw new InvalidDataException("GPU cooked Ribbon manifest exceeds its limit.");
        return (package, manifest);
    }

    internal static void SaveCookedCarrier(string path, GraphSnapshot graph,
        ResourceIdentityResolver resolver, Guid systemId)
    {
        var (package, manifest) = CompileCookedCarrier(graph, resolver, systemId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }
}
