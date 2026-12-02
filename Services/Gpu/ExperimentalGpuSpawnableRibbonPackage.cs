using System.Security.Cryptography;
using System.Text.Json;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Gpu;

// Explicit Unreal delivery only. The prototypes are root-local carriers; the
// parent package retains the actual template scopes and their stable IDs.
internal static class ExperimentalGpuSpawnableRibbonPackage
{
    internal sealed record Prototype(Guid ContainerId, Guid SystemId, string ContainerName, string SystemName,
        Guid RendererId, string RendererName,
        byte[] Carrier, byte[] Manifest, string CarrierSha256, string ManifestSha256);
    internal sealed record Delivery(byte[] Package, IReadOnlyList<Prototype> Prototypes);
    internal sealed record OutputPlan(string PackagePath, string IndexPath, IReadOnlyList<string> PrototypePaths,
        IReadOnlyList<string> Paths, byte[] Index);

    internal static Delivery Compile(GraphSnapshot graph, ResourceIdentityRenderContext context)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(context);
        if (ParticleTopology.DescribeDrafts(graph).Any(draft => draft.Backend == ParticleTopologyBackend.CPU) ||
            CpuParticleSchema.ContainsSharedRendererRoles(graph))
            throw new InvalidDataException(ExperimentalCpuRibbonAuthoring.MixedExportAvailable
                ? "This effect contains a CPU Ribbon. Select it and use the experimental Ribbon effect export for the complete mixed effect."
                : "CPU Ribbon topology and GPU Ribbon effect delivery cannot be combined yet.");
        var (prototypes, references) = CompileReferences(graph, context);
        var package = SpawnableGroupPackage.CompileWithPrivateGpuRibbons(graph, context, references);
        return new(SpawnableGroupPackageBinary.Serialize(package), prototypes);
    }

    // Produces only the independently approved GPU carriers and their references.
    // It does not create an effect package or enable mixed export.
    internal static (IReadOnlyList<Prototype> Prototypes, IReadOnlyDictionary<Guid, GpuRibbonProgramReference> References)
        CompileReferences(GraphSnapshot graph, ResourceIdentityRenderContext context)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentNullException.ThrowIfNull(context);
        if (ParticleTopology.DescribeDrafts(graph).Any(draft => draft.Backend == ParticleTopologyBackend.GPU))
            throw new InvalidDataException("A GPU topology draft must be attached to its renderers or removed before export.");
        var resolver = context.Resolver;
        if (resolver.Project.Engine != "Unreal" || graph.ResourceIdentities is null ||
            !ResourceIdentityStore.ContentEquals(graph.ResourceIdentities, resolver.Document) ||
            ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException("Experimental GPU Spawnable Ribbon requires explicit Unreal project mappings without embedded metadata.");
        var prototypes = new List<Prototype>();
        var references = new Dictionary<Guid, GpuRibbonProgramReference>();

        void Visit(GraphSnapshot scope, Guid containerId, string containerName)
        {
            var flat = GroupBoundaryLowering.Lower(scope);
            foreach (var system in GpuProgramDeliveryService.Containers(scope))
            {
                var state = GpuParticleEditorService.ReadState(system);
                if (!state.Program.Flow.Any(flow => flow.Kind == FlowKind.RenderRibbon)) continue;
                var incoming = flat.Connections.Where(edge => edge.TargetNodeId == system.Id).ToArray();
                var materialInputs = incoming.Where(edge => edge.TargetPortId == "proceduralMaterial").ToArray();
                if (materialInputs.Length != 1 || materialInputs[0].SourcePortId != "value" ||
                    incoming.Any(edge => edge.TargetPortId is not ("proceduralMaterial" or "emitterPosition" or "emitterMatrix")) ||
                    incoming.GroupBy(edge => edge.TargetPortId).Any(group => group.Count() != 1) ||
                    incoming.Any(edge => flat.Nodes.All(node => node.Id != edge.SourceNodeId)) ||
                    flat.Connections.Any(edge => edge.SourceNodeId == system.Id))
                    throw new InvalidDataException($"GPU Ribbon '{system.Name}' needs one explicit material and accepts only Emitter Position and Emitter Matrix inputs; draw matrix, rate, burst and other inputs are unsupported.");
                var material = flat.Nodes.SingleOrDefault(node => node.Id == materialInputs[0].SourceNodeId &&
                    GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial")
                    ?? throw new InvalidDataException($"GPU Ribbon '{system.Name}' needs an Engine Material in its execution scope.");
                if (flat.Connections.Any(edge => edge.TargetNodeId == material.Id))
                    throw new InvalidDataException($"GPU Ribbon material '{material.Name}' cannot have driven parameters.");
                var projection = new GraphSnapshot([system, material], [materialInputs[0]]);
                var (carrier, manifest) = ExperimentalGpuRibbonDelivery.CompileScopedCookedCarrier(
                    projection, resolver, system.Id, context.GetInstancePath(material.Id));
                var carrierHash = Hash(carrier);
                var manifestHash = Hash(manifest);
                if (!references.TryAdd(system.Id, new(system.Id, carrierHash, manifestHash)))
                    throw new InvalidDataException("GPU Ribbon system IDs must be unique across the effect.");
                var rendererId = state.Program.Flow.Single(flow => flow.Kind == FlowKind.RenderRibbon).RendererId
                    ?? throw new InvalidDataException("GPU Ribbon renderer identity is missing.");
                prototypes.Add(new(containerId, system.Id, containerName, system.Name, rendererId,
                    state.RibbonRendererName ?? system.Name, carrier, manifest,
                    carrierHash, manifestHash));
            }
            foreach (var child in flat.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup))
            {
                if (child.ChildGraph is null) throw new InvalidDataException("Spawnable has no child graph.");
                Visit(child.ChildGraph, child.Id, child.Name);
            }
        }

        Visit(graph, Guid.Empty, "");
        if (prototypes.Count == 0)
            throw new InvalidDataException("The effect has no experimental GPU Ribbon source.");
        return (prototypes.AsReadOnly(), references);
    }

    // The returned index bytes are the exact bytes that must be written and
    // hashed by a mixed delivery manifest. This method performs no file I/O.
    internal static OutputPlan CreateOutputPlan(string path, IReadOnlyList<Prototype> prototypes,
        bool includeCpuCompanion = false)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        ArgumentNullException.ThrowIfNull(prototypes);
        if (prototypes.Count == 0 || prototypes.Any(item => item is null || item.SystemId == Guid.Empty ||
                item.RendererId == Guid.Empty || item.Carrier.Length == 0 || item.Manifest.Length == 0 ||
                item.CarrierSha256 != Hash(item.Carrier) || item.ManifestSha256 != Hash(item.Manifest)) ||
            prototypes.Select(item => item.SystemId).Distinct().Count() != prototypes.Count)
            throw new InvalidDataException("GPU Ribbon prototypes must have unique system IDs and matching content hashes.");
        if (!Path.IsPathFullyQualified(path) || !path.EndsWith(".lfxp", StringComparison.OrdinalIgnoreCase) ||
            new Uri(path).IsUnc || OperatingSystem.IsWindows() &&
            path.AsSpan(Path.GetPathRoot(path)!.Length).Contains(':'))
            throw new InvalidDataException("Choose an absolute local .lfxp path.");
        var full = Path.GetFullPath(path);
        var directory = Path.GetDirectoryName(full)!;
        var stem = Path.GetFileNameWithoutExtension(full);
        var indexPath = Path.Combine(directory, stem + ".gpu-ribbons.json");
        var items = prototypes.Select(item => new
        {
            item.ContainerId, item.SystemId, item.ContainerName, item.SystemName, item.RendererId, item.RendererName,
            carrier = stem + "." + item.ContainerId.ToString("N") + "." + item.SystemId.ToString("N") + ".gpu-ribbon.lfxp",
            item.CarrierSha256, item.ManifestSha256
        }).ToArray();
        var prototypePaths = items.Select(item => Path.Combine(directory, item.carrier)).ToArray();
        var allPaths = prototypePaths.SelectMany(carrier =>
        {
            return new[] { carrier, Path.ChangeExtension(carrier, ".lfxribbon.json") };
        }).Append(indexPath).Append(full)
            .Concat(includeCpuCompanion ? new[] { Path.ChangeExtension(full, ".lfxribbon.json") } : Array.Empty<string>()).ToArray();
        if (allPaths.Distinct(StringComparer.OrdinalIgnoreCase).Count() != allPaths.Length)
            throw new IOException("Output package, prototype, companion and index paths must be distinct.");
        var index = JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 1, engine = "Unreal", verified = false, approvalGrantedByExport = false,
            instructions = "Import each prototype with its same-stem companion and assign the registered CookedAsset to GpuRibbonSources using the template and system IDs.",
            prototypes = items
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        return new(full, indexPath, Array.AsReadOnly(prototypePaths), Array.AsReadOnly(allPaths), index);
    }

    internal static IReadOnlyList<string> Save(string path, Delivery delivery)
    {
        ArgumentNullException.ThrowIfNull(delivery);
        var plan = CreateOutputPlan(path, delivery.Prototypes);
        if (plan.Paths.Any(File.Exists))
            throw new IOException("An output package, prototype, companion or index already exists; choose a new name.");
        try
        {
            for (var i = 0; i < plan.PrototypePaths.Count; i++)
                PrivateRibbonResourceDelivery.WritePair(plan.PrototypePaths[i],
                    ".lfxp", delivery.Prototypes[i].Carrier, delivery.Prototypes[i].Manifest);
            WriteNew(plan.IndexPath, plan.Index);
            WriteNew(plan.PackagePath, delivery.Package);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new IOException("GPU Ribbon export failed; newly created prototype or index files may remain. Inspect them before retrying with a new name.", ex);
        }
        return plan.Paths;
    }

    // Multiple files cannot be made atomically visible as one filesystem
    // transaction. Publish the package last and roll back owned files on error.
    internal static IReadOnlyList<string> SaveMixed(OutputPlan plan, byte[] package, byte[] manifest,
        IReadOnlyList<Prototype> prototypes)
    {
        ArgumentNullException.ThrowIfNull(plan);
        ArgumentNullException.ThrowIfNull(package);
        ArgumentNullException.ThrowIfNull(manifest);
        var expected = CreateOutputPlan(plan.PackagePath, prototypes, includeCpuCompanion: true);
        if (package.Length == 0 || !plan.Index.AsSpan().SequenceEqual(expected.Index) ||
            plan.IndexPath != expected.IndexPath || !plan.Paths.SequenceEqual(expected.Paths) ||
            !plan.PrototypePaths.SequenceEqual(expected.PrototypePaths))
            throw new InvalidDataException("The mixed delivery output plan differs from its GPU index.");
        using (var document = JsonDocument.Parse(manifest))
        {
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object ||
                root.EnumerateObject().Count(item => item.Name == "version") != 1 ||
                !root.TryGetProperty("version", out var version) || version.ValueKind != JsonValueKind.Number ||
                !version.TryGetInt32(out var number) || number != 3 ||
                root.EnumerateObject().Count(item => item.Name == "gpu") != 1 ||
                !root.TryGetProperty("gpu", out var gpu) || gpu.ValueKind != JsonValueKind.Object ||
                Digest(root, "packageSha256") != Hash(package) || Digest(gpu, "indexSha256") != Hash(plan.Index))
                throw new InvalidDataException("The mixed companion does not match the package and GPU index.");
        }
        foreach (var item in prototypes)
        {
            using var document = JsonDocument.Parse(item.Manifest);
            if (Digest(document.RootElement, "packageSha256") != item.CarrierSha256)
                throw new InvalidDataException("A GPU prototype companion does not match its carrier.");
        }
        if (plan.Paths.Any(File.Exists))
            throw new IOException("An output package, prototype, companion or index already exists; choose a new name.");

        var files = new List<(string Target, byte[] Bytes)>();
        for (var i = 0; i < prototypes.Count; i++)
        {
            files.Add((plan.PrototypePaths[i], prototypes[i].Carrier));
            files.Add((Path.ChangeExtension(plan.PrototypePaths[i], ".lfxribbon.json"), prototypes[i].Manifest));
        }
        files.Add((plan.IndexPath, plan.Index));
        files.Add((Path.ChangeExtension(plan.PackagePath, ".lfxribbon.json"), manifest));
        files.Add((plan.PackagePath, package));
        var staged = new List<(string Stage, string Target)>();
        var published = new List<string>();
        try
        {
            foreach (var (target, bytes) in files)
            {
                var stage = Path.Combine(Path.GetDirectoryName(target)!, $".ribbon-{Guid.NewGuid():N}.partial");
                using var file = new FileStream(stage, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                staged.Add((stage, target));
                file.Write(bytes);
                file.Flush(flushToDisk: true);
            }
            foreach (var item in staged.ToArray())
            {
                File.Move(item.Stage, item.Target);
                staged.Remove(item);
                published.Add(item.Target);
            }
        }
        catch (Exception error)
        {
            var remaining = new List<string>();
            foreach (var path in staged.Select(item => item.Stage).Concat(published.AsEnumerable().Reverse()))
            {
                try { File.Delete(path); }
                catch (Exception cleanupError) when (cleanupError is IOException or UnauthorizedAccessException)
                { remaining.Add(path); }
            }
            throw new IOException(remaining.Count == 0
                ? "Mixed Ribbon export failed; its newly created files were removed."
                : $"Mixed Ribbon export failed; cleanup could not remove: {string.Join(", ", remaining)}", error);
        }
        return plan.Paths;
    }

    private static string? Digest(JsonElement owner, string field) =>
        owner.ValueKind == JsonValueKind.Object &&
        owner.EnumerateObject().Count(item => item.Name == field) == 1 &&
        owner.TryGetProperty(field, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() : null;

    private static void WriteNew(string path, byte[] bytes)
    {
        using var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        file.Write(bytes);
        file.Flush(flushToDisk: true);
    }

    private static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
}
