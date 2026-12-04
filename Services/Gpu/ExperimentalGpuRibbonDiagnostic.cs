using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Gpu;

// Separate PIE-only package. Neither its digest nor its source asserts material approval.
internal static class ExperimentalGpuRibbonDiagnostic
{
    internal const string Contract = "unreal.gpu-pie-vertex-rgba-preview-v1";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        Converters = { new JsonStringEnumConverter(null, false) }
    };

    internal static (byte[] Package, byte[] Manifest) Compile(GraphSnapshot graph,
        EngineProjectIdentity project, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(project);
        if (project.Engine != "Unreal" || project.ProjectId == Guid.Empty)
            throw new InvalidDataException("GPU diagnostic requires a ready Unreal project.");
        var state = ValidateGraphProfile(graph, systemId);
        var compiled = GpuCompiler.CompilePrivateRibbon(state.Program);
        var errors = GpuBackendCapabilities.Unreal.Validate(compiled);
        if (errors.Count != 0) throw new GpuValidationException(errors);
        var renderer = state.Program.Flow[2];
        var rendererId = renderer.RendererId!.Value;
        var shader = compiled.EmitUsf();
        using var metadata = JsonDocument.Parse(compiled.ExportMetadataJson(ShaderFormat.Usf));
        object descriptor = new
        {
            projectId = project.ProjectId, systemId, rendererId, rendererFlowId = renderer.Id,
            programId = compiled.ProgramId, contentHash = compiled.ContentHash,
            sourceHash = shader.ContentHash, capacity = compiled.Capacity,
            scope = "Root", space = "World", policy = state.RibbonTrail is null
                ? "gpu-sequential-root-spawn-update-v1" : "gpu-particle-trail-root-spawn-update-v1",
            mode = state.RibbonMode ?? "Single", up = "Y", uv = "Stretch", width = "ParticleSizeX",
            color = "ParticleRgba", engine = "Unreal", diagnosticContract = Contract
        };
        if (state.RibbonTrail is not null || state.RibbonWidthProfile is not null)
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
            descriptor = extended;
        }
        var program = new
        {
            programSequence = 0, nodeId = systemId, canonicalJson = compiled.CanonicalJson,
            metadata = metadata.RootElement, shaderSource = shader.Text,
            registerKernels = compiled.RegisterKernels.Select(kernel => new
            {
                id = kernel.KernelId, stage = kernel.Stage,
                base64 = Convert.ToBase64String(kernel.SerializeLittleEndian())
            }).ToArray(),
            resourceAssetPaths = new Dictionary<string, string>()
        };
        var payload = JsonSerializer.SerializeToUtf8Bytes(new { format = "LFGD-PIE", version = 1, descriptor, program }, Json);
        if (payload.Length > 16 * 1024 * 1024 - 28)
            throw new InvalidDataException("GPU diagnostic payload exceeds its limit.");
        try { using var validated = JsonDocument.Parse(payload, new JsonDocumentOptions { MaxDepth = 32 }); }
        catch (JsonException ex) { throw new InvalidDataException("GPU diagnostic payload exceeds JSON limits.", ex); }
        var bytes = new byte[checked(28 + payload.Length)];
        "LFXP"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), state.RibbonTrail is not null ? (ushort)14 :
            state.RibbonWidthProfile is not null ? (ushort)12 :
            state.RibbonMode == "Cross" ? (ushort)10 : (ushort)8);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), 24);
        BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(8), bytes.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(16), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(20), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(24), (uint)payload.Length);
        payload.CopyTo(bytes, 28);
        var manifest = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1, project, evidence = "caller-supplied-snapshot-not-live",
            packageSha256 = Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
            diagnosticContract = Contract, systemId, rendererId
        }, Json);
        if (manifest.Length > 65536) throw new InvalidDataException("GPU diagnostic manifest exceeds its limit.");
        return (bytes, manifest);
    }

    internal static GpuEditorState ValidateGraphProfile(GraphSnapshot graph, Guid systemId)
    {
        ArgumentNullException.ThrowIfNull(graph);
        GraphValidator.ValidateDocument(graph);
        if (systemId == Guid.Empty ||
            graph.Nodes.Count != 1 || graph.Connections.Count != 0 ||
            graph.ExposedItems is { Count: > 0 } || graph.ResourceIdentities is { Uses.Count: > 0 } ||
            graph.ResourceIdentities is { ParameterUses.Count: > 0 } ||
            ResourceIdentityExport.HasEmbeddedMetadata(graph) ||
            graph.Nodes[0].ChildGraph is not null && !ParticleEmission.TryStaticDefaults(graph.Nodes[0].ChildGraph, out _, out _) || graph.Nodes[0].GroupAsset is not null ||
            graph.Nodes[0].Id != systemId || !GpuParticleEditorService.IsGpu(graph.Nodes[0].Kind))
            throw new InvalidDataException("GPU diagnostic requires one root GPU Particle without external inputs.");
        var node = graph.Nodes[0];
        ParticleTopology.RejectUnsupported(node.Parameters);
        var state = GpuParticleEditorService.WithEmissionDefaults(GpuParticleEditorService.ReadState(node), node.ChildGraph);
        if (state.Program.SharedTopology is not null || state.Program.Version == 3)
            throw new InvalidDataException("Shared GPU Ribbon and Sprite do not support PIE color diagnostics.");
        if (state.Fluid2D is not null || state.FluidRenderer is not null || state.FluidAutomaticPlane is not null ||
            state.ResourcePlanDraft is not null || state.GeneratedResources is { Count: > 0 } ||
            state.GeneratedConsumers is { Count: > 0 } || state.ResourceAssetPaths.Count != 0 ||
            state.RendererSettings.Count != 0 || state.Drafts.Count != 0 ||
            ParticleMaterialBindings.ReadAll(node.Parameters).Count != 0 ||
            node.Parameters?.Any(parameter => parameter.Id == "burstCount" &&
                (parameter.Value.ValueKind != JsonValueKind.Number || !parameter.Value.TryGetDouble(out var count) || count != 0)) == true)
            throw new InvalidDataException("GPU diagnostic does not support external resources, fluid, drafts, or renderer inputs.");
        return state;
    }

    internal static void Save(string path, GraphSnapshot graph, EngineProjectIdentity project, Guid systemId)
    {
        var (package, manifest) = Compile(graph, project, systemId);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }
}
