using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Security.Cryptography;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Compilation;

// One CPU Ribbon of an experimental LFRD 18 effect. ScopePath is the full
// Spawnable chain from the root to the system's own Spawnable (empty for a
// root system). SpriteRendererId is Guid.Empty when the system has no shared
// Sprite. TopologyId is the system's persisted ParticleTopologySettings
// identity; it is never generated here.
internal sealed record CpuRibbonEffectEntry(Guid TopologyId, IReadOnlyList<Guid> ScopePath, Guid SystemId,
    Guid RibbonRendererId, Guid SpriteRendererId);

// Experimental Unreal LFRD 18: several CPU Ribbon systems, at the root and/or
// in Spawnables, in one effect package. Every entry is first projected to the
// existing single-system writer (LFRD 16/17) so it obeys exactly the same
// author rules, then the whole effect is compiled once. The section lists
// every entry; any CPU system, GPU scope, ordinary draw or Game I/O outside the
// list is rejected, never dropped. CPU + GPU mixing is not part of LFRD 18.
internal static partial class CpuRibbonPackage
{
    internal const int EffectMaxEntries = 8;
    internal const int EffectSectionMaxBytes = 65536;
    internal const ushort EffectSchemaVersion = 18;

    internal sealed record EffectEntryDescriptor(Guid TopologyId, Descriptor Descriptor);

    private sealed record ProjectedEntry(CpuRibbonEffectEntry Entry, Descriptor Descriptor, Guid MaterialNodeId,
        JsonElement MaterialUse);

    internal static void ValidateEffectEntries(GraphSnapshot rootSnapshot, IReadOnlyList<CpuRibbonEffectEntry> entries)
    {
        ValidateEffectList(rootSnapshot, entries);
        foreach (var entry in entries)
        {
            var projection = ProjectEntry(rootSnapshot, entry, entries);
            if (entry.ScopePath.Count == 0)
            {
                if (entry.SpriteRendererId != Guid.Empty)
                    _ = ValidateSharedSpriteGraph(projection, entry.SystemId, entry.RibbonRendererId, entry.SpriteRendererId);
                else
                    _ = ValidateAuthoredMaterialGraph(projection, entry.SystemId, entry.RibbonRendererId);
            }
            else if (entry.SpriteRendererId != Guid.Empty)
            {
                _ = ValidateChildSharedSpriteGraph(projection, entry.ScopePath[^1], entry.SystemId,
                    entry.RibbonRendererId, entry.SpriteRendererId);
            }
            else if (ValidateChildAuthoredMaterialGraph(projection, entry.ScopePath[^1], entry.SystemId).RendererId !=
                entry.RibbonRendererId)
            {
                throw new InvalidDataException("The selected Ribbon renderer is not the Ribbon's Sprite Draw.");
            }
        }
    }

    internal static (byte[] Package, byte[] Manifest) CompileEffectDelivery(GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, IReadOnlyList<CpuRibbonEffectEntry> entries)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        ValidateEffectList(rootSnapshot, entries);
        if (resolver.Project.Engine != "Unreal" || resolver.Project.ProjectId == Guid.Empty)
            throw new InvalidDataException("A multi-system CPU Ribbon effect is an experimental Unreal export.");
        if (rootSnapshot.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("CPU Ribbon effect resource snapshot differs from the graph.");
        var projected = new List<ProjectedEntry>(entries.Count);
        foreach (var entry in entries)
            projected.Add(CompileProjectedEntry(rootSnapshot, resolver, entry, entries));
        var full = ParticleEmission.StaticCpuExport(BuildEffectRibbonGraph(rootSnapshot, entries));
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: full);
        var package = SpawnableGroupPackage.Compile(full, resourceContext: context);
        if (package.GameIoPorts.Count != 0 || package.RootGpuContainers.Count != 0 ||
            package.RootGpuPrograms.Length != 0 && !package.RootGpuPrograms.AsSpan().SequenceEqual(EmptyGpu) ||
            package.Templates.Any(item => item.GpuContainers.Count != 0 ||
                item.GpuPrograms.Length != 0 && !item.GpuPrograms.AsSpan().SequenceEqual(EmptyGpu)))
            throw new InvalidDataException("A CPU Ribbon effect cannot contain GPU particles or Game I/O.");
        var rootEntries = projected.Where(item => item.Entry.ScopePath.Count == 0).ToArray();
        ValidateOwner(package.RootRenderConfiguration, package.CpuPrograms, rootEntries, context);
        foreach (var template in package.Templates)
        {
            var owned = projected.Where(item => item.Entry.ScopePath.Count != 0 &&
                item.Entry.ScopePath[^1] == template.ContainerId).ToArray();
            foreach (var item in owned)
            {
                var parentId = item.Entry.ScopePath.Count > 1 ? item.Entry.ScopePath[^2] : (Guid?)null;
                if (template.ParentContainerId != parentId)
                    throw new InvalidDataException("A CPU Ribbon's Spawnable chain differs from its compiled template.");
            }
            ValidateOwner(template.RenderConfiguration, template.CpuPrograms, owned, context);
        }
        foreach (var item in projected.Where(item => item.Entry.ScopePath.Count != 0))
        {
            if (package.Templates.Count(template => template.ContainerId == item.Entry.ScopePath[^1]) != 1)
                throw new InvalidDataException("A CPU Ribbon's Spawnable was not compiled exactly once.");
        }
        if (rootEntries.Length == projected.Count &&
            (package.Templates.Count != 0 || package.DestroyRoutes.Count != 0 || package.SignalRoutes.Count != 0 ||
             package.HasDeferredSignals || package.HasChildDeferredSignals || package.OnStartNodeId is not null ||
             package.OnDestroyNodeId is not null ||
             (!projected.Any(item => item.Descriptor.MaterialContract == ProceduralMaterialContract) &&
              !IsEmptyParent(package.ParentBytecode))))
            throw new InvalidDataException("A root-only CPU Ribbon effect cannot contain Spawnables or lifecycle nodes; place a Ribbon inside the Spawnable or remove it.");
        var descriptors = projected.Select(item => new EffectEntryDescriptor(item.Entry.TopologyId, item.Descriptor)).ToArray();
        var binary = SerializeEffect(package with
        {
            RootRenderConfiguration = EmptyScene,
            Templates = package.Templates.Select(item => item with { RenderConfiguration = EmptyScene }).ToArray()
        }, resolver.Project.ProjectId, descriptors);
        return (binary, CreateEffectManifest(binary, resolver.Project, projected));
    }

    internal const ushort MixedSchemaVersion = 19;
    private static readonly string[] MixedGpuSceneKeys =
    [
        "gpuDrawTransforms", "gpuEmitterTransforms", "gpuEmitterPositions", "gpuBurstTriggers", "gpuSpawnRates",
        "proceduralVersion", "proceduralResources"
    ];

    // LFRD 19 scope scene: exactly the compiled GPU bindings with every CPU
    // draw removed (the listed CPU Ribbons and Sprites are carried by the
    // section entries and must not be drawn twice). Ordinary draw nodes and
    // procedural resources are rejected; nothing is silently dropped.
    private static byte[] ToMixedScene(byte[] scene, int cpuDraws)
    {
        var root = JsonNode.Parse(scene)?.AsObject() ?? throw new InvalidDataException("Missing mixed Ribbon scene.");
        var draws = root["cpuParticles"] switch
        {
            null => 0,
            JsonArray array => array.Count,
            _ => -1
        };
        if (root.Any(property => property.Key is not ("type" or "programSequence" or "nodes" or "cpuParticles" or
                "cpuParticleVersion") && !MixedGpuSceneKeys.Contains(property.Key)) ||
            root["type"] is not JsonValue type || !type.TryGetValue<string>(out var typeName) ||
            typeName != "render_config" ||
            root["programSequence"] is not JsonValue sequence || !sequence.TryGetValue<long>(out var sequenceValue) ||
            sequenceValue != 0 || root["nodes"] is not JsonArray nodes || nodes.Count != 0 ||
            draws != cpuDraws)
            throw new InvalidDataException("A mixed CPU + GPU Ribbon effect allows only GPU particles besides its listed CPU Ribbons; ordinary draws and unlisted CPU draws are unsupported.");
        if (root["proceduralResources"] is { } resources && (resources is not JsonArray list || list.Count != 0))
            throw new InvalidDataException("A mixed CPU + GPU Ribbon effect does not support procedural resources yet.");
        var output = new JsonObject
        {
            ["type"] = "render_config",
            ["programSequence"] = 0,
            ["nodes"] = new JsonArray()
        };
        foreach (var key in MixedGpuSceneKeys)
        {
            if (root[key] is { } value)
                output[key] = value.DeepClone();
        }
        return JsonSerializer.SerializeToUtf8Bytes(output);
    }

    private static bool HasGpuPrograms(SpawnableGroupPackage package) =>
        package.RootGpuContainers.Count != 0 || package.Templates.Any(item => item.GpuContainers.Count != 0);

    // Experimental Unreal LFRD 19: the listed CPU Ribbons (as in LFRD 18) and
    // the effect's GPU systems in one package, advanced by one effect Host.
    // gpuReferences and gpuIndex come from ExperimentalGpuSpawnableRibbonPackage
    // (CompileReferences / CreateOutputPlan) for the same full graph. No I/O.
    internal static (byte[] Package, byte[] Manifest) CompileMixedDelivery(GraphSnapshot rootSnapshot,
        ResourceIdentityResolver resolver, IReadOnlyList<CpuRibbonEffectEntry> entries,
        IReadOnlyDictionary<Guid, GpuRibbonProgramReference> gpuReferences, byte[] gpuIndex)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        ArgumentNullException.ThrowIfNull(gpuReferences);
        ArgumentNullException.ThrowIfNull(gpuIndex);
        ValidateEffectList(rootSnapshot, entries, mixed: true);
        if (resolver.Project.Engine != "Unreal" || resolver.Project.ProjectId == Guid.Empty || gpuIndex.Length == 0)
            throw new InvalidDataException("A mixed CPU + GPU Ribbon effect is an experimental Unreal export.");
        if (rootSnapshot.ResourceIdentities is { } identities && !ResourceIdentityStore.ContentEquals(identities, resolver.Document))
            throw new InvalidDataException("Mixed Ribbon effect resource snapshot differs from the graph.");
        // The index hashed into the companion must list exactly the GPU
        // Ribbon references compiled into this package.
        using (var index = JsonDocument.Parse(gpuIndex))
        {
            var listed = index.RootElement.GetProperty("prototypes").EnumerateArray()
                .Select(item => (item.GetProperty("systemId").GetGuid(), item.GetProperty("carrierSha256").GetString(),
                    item.GetProperty("manifestSha256").GetString()))
                .OrderBy(item => item.Item1).ToArray();
            var expected = gpuReferences.Values.Select(item => (item.NodeId, (string?)item.CarrierSha256,
                (string?)item.ManifestSha256)).OrderBy(item => item.NodeId).ToArray();
            if (!listed.SequenceEqual(expected))
                throw new InvalidDataException("The GPU Ribbon index does not match this effect's GPU Ribbon references.");
        }
        var projected = new List<ProjectedEntry>(entries.Count);
        foreach (var entry in entries)
            projected.Add(CompileProjectedEntry(rootSnapshot, resolver, entry, entries, mixed: true));
        var full = ParticleEmission.StaticCpuExport(BuildEffectRibbonGraph(rootSnapshot, entries));
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: full);
        var package = SpawnableGroupPackage.CompileWithPrivateGpuRibbons(full, context, gpuReferences);
        if (package.GameIoPorts.Count != 0)
            throw new InvalidDataException("A mixed Ribbon effect does not support Game I/O; pass per-instance values through Spawnable inputs.");
        if (!HasGpuPrograms(package))
            throw new InvalidDataException("This effect has no GPU system; export it as a CPU Ribbon effect.");
        var rootEntries = projected.Where(item => item.Entry.ScopePath.Count == 0).ToArray();
        ValidateOwner(package.RootRenderConfiguration, package.CpuPrograms, rootEntries, context, mixed: true);
        foreach (var template in package.Templates)
        {
            var owned = projected.Where(item => item.Entry.ScopePath.Count != 0 &&
                item.Entry.ScopePath[^1] == template.ContainerId).ToArray();
            foreach (var item in owned)
            {
                var parentId = item.Entry.ScopePath.Count > 1 ? item.Entry.ScopePath[^2] : (Guid?)null;
                if (template.ParentContainerId != parentId)
                    throw new InvalidDataException("A CPU Ribbon's Spawnable chain differs from its compiled template.");
            }
            ValidateOwner(template.RenderConfiguration, template.CpuPrograms, owned, context, mixed: true);
        }
        foreach (var item in projected.Where(item => item.Entry.ScopePath.Count != 0))
        {
            if (package.Templates.Count(template => template.ContainerId == item.Entry.ScopePath[^1]) != 1)
                throw new InvalidDataException("A CPU Ribbon's Spawnable was not compiled exactly once.");
        }
        var rootDraws = rootEntries.Length;
        var descriptors = projected.Select(item => new EffectEntryDescriptor(item.Entry.TopologyId, item.Descriptor)).ToArray();
        var binary = SerializeEffect(package with
        {
            RootRenderConfiguration = ToMixedScene(package.RootRenderConfiguration, rootDraws),
            Templates = package.Templates.Select(item => item with
            {
                RenderConfiguration = ToMixedScene(item.RenderConfiguration, projected.Count(entry =>
                    entry.Entry.ScopePath.Count != 0 && entry.Entry.ScopePath[^1] == item.ContainerId))
            }).ToArray()
        }, resolver.Project.ProjectId, descriptors, MixedSchemaVersion);
        return (binary, CreateEffectManifest(binary, resolver.Project, projected, gpuIndex));
    }

    internal static void SaveEffectDelivery(string path, GraphSnapshot rootSnapshot, ResourceIdentityResolver resolver,
        IReadOnlyList<CpuRibbonEffectEntry> entries)
    {
        var (package, manifest) = CompileEffectDelivery(rootSnapshot, resolver, entries);
        PrivateRibbonResourceDelivery.WritePair(path, ".lfxp", package, manifest);
    }
    private static void ValidateEffectList(GraphSnapshot rootSnapshot, IReadOnlyList<CpuRibbonEffectEntry> entries,
        bool mixed = false)
    {
        ArgumentNullException.ThrowIfNull(rootSnapshot);
        ArgumentNullException.ThrowIfNull(entries);
        GraphValidator.ValidateDocument(rootSnapshot);
        if (entries.Count is < 1 or > EffectMaxEntries)
            throw new InvalidDataException($"A CPU Ribbon effect needs 1..{EffectMaxEntries} Ribbon systems.");
        var identities = new List<Guid>();
        var systemIds = new HashSet<Guid>();
        foreach (var entry in entries)
        {
            if (entry is null || entry.ScopePath is null || entry.TopologyId == Guid.Empty ||
                entry.SystemId == Guid.Empty || entry.RibbonRendererId == Guid.Empty ||
                entry.ScopePath.Any(id => id == Guid.Empty))
                throw new InvalidDataException("Every CPU Ribbon needs its Topology, system and Ribbon renderer UUIDs.");
            identities.Add(entry.TopologyId);
            systemIds.Add(entry.SystemId);
            identities.Add(entry.RibbonRendererId);
            if (entry.SpriteRendererId != Guid.Empty)
                identities.Add(entry.SpriteRendererId);
        }
        if (identities.Distinct().Count() != identities.Count ||
            entries.SelectMany(entry => entry.ScopePath).Any(id => identities.Contains(id) || systemIds.Contains(id)) ||
            systemIds.Any(identities.Contains))
            throw new InvalidDataException("Topology, system, renderer and Spawnable UUIDs must all be distinct in a CPU Ribbon effect.");
        // LFRD 19 keeps GPU systems (and their own GPU Ribbon drafts); every
        // CPU topology must still be listed.
        var drafts = ParticleTopology.DescribeDrafts(rootSnapshot)
            .Where(draft => !mixed || draft.Backend == ParticleTopologyBackend.CPU).ToArray();
        if (drafts.Any(draft => !systemIds.Contains(draft.NodeId)) ||
            systemIds.Any(id => drafts.All(draft => draft.NodeId != id)))
            throw new InvalidDataException("Every enabled particle topology must be listed in the CPU Ribbon effect, and only those.");
        foreach (var entry in entries)
        {
            var matches = drafts.Where(draft => draft.NodeId == entry.SystemId).ToArray();
            if (matches.Length != 1 || matches[0].Backend != ParticleTopologyBackend.CPU ||
                !matches[0].ContainerPath.SequenceEqual(entry.ScopePath) ||
                !HasAuthoredMaterialSource(matches[0].Settings))
                throw new InvalidDataException("A listed CPU Ribbon does not match its system's enabled topology, Topology UUID or Spawnable path.");
        }
        // Nothing may simulate outside the list: no Graph Groups or group
        // assets, no unlisted particle system, no Game I/O, in any scope.
        foreach (var (scope, containerId) in SpawnableScopes(rootSnapshot))
        {
            foreach (var node in scope.Nodes)
            {
                var listed = entries.Any(entry => entry.SystemId == node.Id &&
                    (entry.ScopePath.Count == 0 ? containerId is null : entry.ScopePath[^1] == containerId)) ||
                    mixed && node.KindDomain == "GpuParticle";
                if (node.GroupAsset is not null ||
                    node.ChildGraph is not null && node.Kind != GraphNodeKind.SpawnableGroup && !listed ||
                    ParticleTopology.IsContainer(node.Kind) && !listed)
                    throw new InvalidDataException("A CPU Ribbon effect allows only Spawnables as groups and only its listed CPU Ribbon systems as particle systems; remove or list the others.");
                if (GameIoSchema.IsNode(node.Kind))
                    throw new InvalidDataException("A CPU Ribbon effect does not support Game I/O; pass per-instance values through Spawnable inputs (Capture or Live).");
                // Fluids (and future Fields) stay separate systems; a mixed
                // Ribbon effect never embeds them.
                if (mixed && GpuParticleEditorService.IsGpu(node.Kind) &&
                    GpuParticleEditorService.ReadState(node) is var gpuState &&
                    (gpuState.Fluid2D is not null || gpuState.FluidRenderer is not null ||
                     gpuState.FluidAutomaticPlane is not null))
                    throw new InvalidDataException("A mixed CPU + GPU Ribbon effect does not support Fluid2D systems; export the fluid separately.");
            }
        }
    }

    // The single-system view of one entry. A root entry keeps only its system
    // and the nodes wired directly into it; a Spawnable entry keeps every
    // Spawnable but drops the other listed systems and the Engine Materials
    // used only by them.
    private static GraphSnapshot IsolateSystemForEntry(GraphSnapshot scope, CpuRibbonEffectEntry entry,
        IReadOnlyList<CpuRibbonEffectEntry> entries, out HashSet<string> keptInputPorts)
    {
        var ports = new HashSet<string>(StringComparer.Ordinal);
        var updatedNodes = scope.Nodes.Select(node =>
        {
            if (node.Id != entry.SystemId || node.ChildGraph is not { } child)
                return node;
            var keepDrawIds = new HashSet<Guid> { entry.RibbonRendererId };
            if (entry.SpriteRendererId != Guid.Empty)
                keepDrawIds.Add(entry.SpriteRendererId);
            var keepInputIds = child.Connections
                .Where(e => keepDrawIds.Contains(e.TargetNodeId) && e.TargetPortId == "material")
                .Select(e => e.SourceNodeId)
                .ToHashSet();
            foreach (var inputId in keepInputIds)
                ports.Add(CpuParticleSchema.PortId(inputId));
            var keepChildIds = child.Nodes
                .Where(n => !CpuParticleSchema.IsRenderer(n.Kind) && CpuParticleSchema.Name(n.Kind) != "CpuParticleInputMaterial" ||
                            keepDrawIds.Contains(n.Id) || keepInputIds.Contains(n.Id))
                .Select(n => n.Id)
                .ToHashSet();
            var filteredChild = child with
            {
                Nodes = child.Nodes.Where(n => keepChildIds.Contains(n.Id)).ToArray(),
                Connections = child.Connections.Where(e =>
                    keepChildIds.Contains(e.SourceNodeId) && keepChildIds.Contains(e.TargetNodeId)).ToArray()
            };
            var parameters = node.Parameters?.Where(p => p.Id != ParticleTopologyGraph.ParameterId).ToList() ?? [];
            var topoGraph = ParticleTopologyGraph.Read(node.Parameters);
            if (topoGraph is not null)
            {
                var topoNode = topoGraph.Nodes.FirstOrDefault(n => n.TopologyId == entry.TopologyId);
                var settings = topoNode?.Settings ?? new ParticleTopologySettings(
                    ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
                    ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = entry.TopologyId,
                    TopologyName = topoNode?.Name
                };
                if (settings.Version == ParticleTopology.CurrentVersion)
                {
                    settings = settings with
                    {
                        Version = ParticleTopology.DiagnosticVersion,
                        Topology = ParticleTopologyMode.SequentialDiagnostic,
                        Ribbon = ParticleRibbonMode.Single,
                        Width = 1.0,
                        TopologyId = entry.TopologyId,
                        TopologyName = topoNode?.Name
                    };
                }
                var idx = parameters.FindIndex(p => p.Id == ParticleTopology.ParameterId);
                var encoded = new NodeParameterSnapshot(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                    ParticleTopology.Encode(settings));
                if (idx >= 0) parameters[idx] = encoded;
                else parameters.Add(encoded);
            }
            return node with { ChildGraph = filteredChild, Parameters = parameters.ToArray() };
        }).ToArray();

        keptInputPorts = ports;
        return scope with
        {
            Nodes = updatedNodes,
            Connections = scope.Connections.Where(edge =>
                edge.TargetNodeId != entry.SystemId ||
                edge.TargetPortId is null ||
                !edge.TargetPortId.StartsWith("cpu:", StringComparison.Ordinal) ||
                ports.Contains(edge.TargetPortId)).ToArray()
        };
    }

    private static GraphSnapshot ProjectEntry(GraphSnapshot rootSnapshot, CpuRibbonEffectEntry entry,
        IReadOnlyList<CpuRibbonEffectEntry> entries, bool mixed = false)
    {
        if (entry.ScopePath.Count == 0)
        {
            var isolated = IsolateSystemForEntry(rootSnapshot, entry, entries, out _);
            var keep = new HashSet<Guid> { entry.SystemId };
            var queue = new Queue<Guid>();
            queue.Enqueue(entry.SystemId);
            while (queue.Count > 0)
            {
                var target = queue.Dequeue();
                foreach (var edge in isolated.Connections)
                {
                    if (edge.TargetNodeId == target && keep.Add(edge.SourceNodeId))
                        queue.Enqueue(edge.SourceNodeId);
                }
            }
            return isolated with
            {
                Nodes = isolated.Nodes.Where(node => keep.Contains(node.Id)).ToArray(),
                Connections = isolated.Connections.Where(edge =>
                    keep.Contains(edge.SourceNodeId) && keep.Contains(edge.TargetNodeId)).ToArray()
            };
        }
        var removed = entries.Where(item => item.SystemId != entry.SystemId).Select(item => item.SystemId).ToHashSet();
        if (mixed)
        {
            // GPU systems are compiled by the GPU path; the single-system CPU
            // writer sees the effect without them (and their own materials).
            void CollectGpu(GraphSnapshot scope)
            {
                foreach (var node in scope.Nodes)
                {
                    if (node.KindDomain == "GpuParticle")
                        removed.Add(node.Id);
                    else if (node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child)
                        CollectGpu(child);
                }
            }
            CollectGpu(rootSnapshot);
        }
        GraphSnapshot Project(GraphSnapshot scope)
        {
            var orphanMaterials = scope.Nodes.Where(node =>
                GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial" &&
                scope.Connections.Any(edge => edge.SourceNodeId == node.Id) &&
                scope.Connections.Where(edge => edge.SourceNodeId == node.Id || edge.TargetNodeId == node.Id)
                    .All(edge => edge.SourceNodeId == node.Id && removed.Contains(edge.TargetNodeId)))
                .Select(node => node.Id).ToHashSet();
            bool Dropped(Guid id) => removed.Contains(id) || orphanMaterials.Contains(id);
            return scope with
            {
                Nodes = scope.Nodes.Where(node => !Dropped(node.Id)).Select(node =>
                    node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child
                        ? node with { ChildGraph = Project(child) }
                        : node).ToArray(),
                Connections = scope.Connections.Where(edge =>
                    !Dropped(edge.SourceNodeId) && !Dropped(edge.TargetNodeId)).ToArray()
            };
        }
        return Project(rootSnapshot);
    }

    private static ProjectedEntry CompileProjectedEntry(GraphSnapshot rootSnapshot, ResourceIdentityResolver resolver,
        CpuRibbonEffectEntry entry, IReadOnlyList<CpuRibbonEffectEntry> entries, bool mixed = false)
    {
        var projection = ProjectEntry(rootSnapshot, entry, entries, mixed);
        var shared = entry.SpriteRendererId != Guid.Empty;
        var (bytes, manifest) = entry.ScopePath.Count == 0
            ? shared
                ? CompileSharedSpriteDelivery(projection, resolver, entry.SystemId, entry.RibbonRendererId, entry.SpriteRendererId)
                : CompileAuthoredMaterialDelivery(projection, resolver, entry.SystemId, entry.RibbonRendererId)
            : shared
                ? CompileChildSharedSpriteDelivery(projection, resolver, entry.ScopePath[^1], entry.SystemId,
                    entry.RibbonRendererId, entry.SpriteRendererId)
                : CompileChildAuthoredMaterialDelivery(projection, resolver, entry.ScopePath[^1], entry.SystemId);
        var descriptor = DeserializeProjection(bytes, resolver.Project);
        if (descriptor.SystemId != entry.SystemId || descriptor.RendererId != entry.RibbonRendererId ||
            descriptor.SpriteRendererId != entry.SpriteRendererId ||
            descriptor.MaterialContract is not (DirectMaterialContract or ProceduralMaterialContract) || descriptor.Relation != 1 ||
            descriptor.TemplateContainerId != (entry.ScopePath.Count == 0 ? Guid.Empty : entry.ScopePath[^1]))
            throw new InvalidDataException("A CPU Ribbon effect entry does not match its single-system export.");
        using var document = JsonDocument.Parse(manifest);
        var use = document.RootElement.GetProperty("uses")[0].Clone();
        return new(entry, descriptor, use.GetProperty("nodeId").GetGuid(), use);
    }

    // Reads back a single-system projection with the reader of its own schema.
    private static Descriptor DeserializeProjection(byte[] bytes, EngineProjectIdentity project)
    {
        var baseLength = BitConverter.ToInt32(bytes, 24);
        var sectionStart = 24 + 4 + baseLength + 4;
        var schema = BitConverter.ToUInt16(bytes, sectionStart + 4);
        var profile = schema switch
        {
            2 => Profile.DirectMaterial,
            4 => Profile.CrossMaterial,
            6 => Profile.WidthMaterial,
            8 => Profile.WaveMaterial,
            10 => Profile.TrailMaterial,
            16 => Profile.SharedSpriteMaterial,
            17 => Profile.ChildMaterial,
            _ => throw new InvalidDataException("A CPU Ribbon effect entry uses an unsupported single-system schema.")
        };
        return DeserializeCore(bytes, project, "unreal.object-path", profile).Descriptor;
    }
    // The whole effect as the Ribbon sees it: topology drafts removed from
    // every listed system, and every shared Sprite renderer, its material
    // boundary and its own Engine Material removed (the Sprite is carried by
    // the descriptor and reads the same CPU particles).
    private static GraphSnapshot BuildEffectRibbonGraph(GraphSnapshot rootSnapshot, IReadOnlyList<CpuRibbonEffectEntry> entries)
    {
        GraphSnapshot Transform(GraphSnapshot scope, Guid? containerId)
        {
            scope = scope with
            {
                Nodes = scope.Nodes.Select(node => node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child
                    ? node with { ChildGraph = Transform(child, node.Id) }
                    : node).ToArray()
            };
            foreach (var entry in entries.Where(entry =>
                entry.ScopePath.Count == 0 ? containerId is null : entry.ScopePath[^1] == containerId))
            {
                scope = scope with
                {
                    Nodes = scope.Nodes.Select(node => node.Id == entry.SystemId
                        ? node with { Parameters = node.Parameters?.Where(parameter =>
                            parameter.Id != ParticleTopology.ParameterId &&
                            parameter.Id != ParticleTopologyGraph.ParameterId).ToArray() }
                        : node).ToArray()
                };
                if (entry.SpriteRendererId == Guid.Empty)
                    continue;
                var system = scope.Nodes.Single(node => node.Id == entry.SystemId);
                var child = system.ChildGraph ?? throw new InvalidDataException("Ribbon + Sprite requires the selected CPU system.");
                var (spriteEdges, spriteBoundaryId, spriteMaterialEdge) =
                    ValidateSpriteRole(scope, system, entry.RibbonRendererId, entry.SpriteRendererId);
                var spriteMaterialId = spriteMaterialEdge?.SourceNodeId;
                scope = scope with
                {
                    Nodes = scope.Nodes.Where(node => node.Id != spriteMaterialId).Select(node => node.Id == entry.SystemId
                        ? node with
                        {
                            ChildGraph = child with
                            {
                                Nodes = child.Nodes.Where(item => item.Id != entry.SpriteRendererId &&
                                    item.Id != spriteBoundaryId).ToArray(),
                                Connections = child.Connections.Except(spriteEdges).ToArray()
                            }
                        }
                        : node).ToArray(),
                    Connections = scope.Connections.Where(edge => edge != spriteMaterialEdge).ToArray()
                };
            }
            if (containerId is null && entries.All(entry => entry.ScopePath.Count == 0))
            {
                scope = scope with
                {
                    Nodes = scope.Nodes.Where(node =>
                        !(node.Kind.Value == "OnStart" &&
                          !scope.Connections.Any(edge => edge.SourceNodeId == node.Id || edge.TargetNodeId == node.Id))).ToArray()
                };
            }
            return scope;
        }
        return Transform(rootSnapshot, null);
    }

    // One owner (root or one Spawnable template): its scene draws exactly its
    // entries' Ribbons with their verified materials, or nothing at all.
    private static void ValidateOwner(byte[] scene, byte[] cpuPrograms, IReadOnlyList<ProjectedEntry> owned,
        ResourceIdentityRenderContext context, bool mixed = false)
    {
        if (owned.Count == 0)
        {
            if (cpuPrograms.Length != 0)
                throw new InvalidDataException("A CPU Ribbon effect cannot export because an unlisted scope simulates CPU particles.");
            if (mixed)
                _ = ToMixedScene(scene, 0);
            else
                ValidateNoRootRender(scene);
            return;
        }
        if (cpuPrograms.Length == 0)
            throw new InvalidDataException("A listed CPU Ribbon system was not compiled.");
        var root = JsonNode.Parse(scene)?.AsObject() ?? throw new InvalidDataException("Missing CPU Ribbon scene.");
        if (mixed)
            _ = ToMixedScene(scene, owned.Count);
        var hasProc = owned.Any(candidate => candidate.Descriptor.MaterialContract == ProceduralMaterialContract);
        if (root.Any(property => property.Key is not
                ("type" or "programSequence" or "nodes" or "cpuParticles" or "cpuParticleVersion") &&
                !(hasProc && property.Key is "proceduralVersion" or "proceduralResources") &&
                !(mixed && MixedGpuSceneKeys.Contains(property.Key))) ||
            root["cpuParticles"] is not JsonArray draws || draws.Count < owned.Count)
            throw new InvalidDataException("A CPU Ribbon effect cannot discard other render features or unlisted CPU draws.");
        var unmatched = owned.ToList();
        foreach (var draw in draws)
        {
            if (draw is not JsonObject item || !Guid.TryParse(item["nodeId"]?.GetValue<string>(), out var systemId))
                throw new InvalidDataException("A CPU Ribbon effect scene draws an unlisted CPU system.");
            Guid.TryParse(item["rendererId"]?.GetValue<string>(), out var rendererId);
            var matchIndex = unmatched.FindIndex(candidate =>
                candidate.Entry.SystemId == systemId &&
                (rendererId == Guid.Empty || candidate.Entry.RibbonRendererId == rendererId));
            if (matchIndex < 0)
                continue;
            var entry = unmatched[matchIndex];
            unmatched.RemoveAt(matchIndex);
            var single = new JsonObject
            {
                ["type"] = root["type"]?.DeepClone(),
                ["programSequence"] = root["programSequence"]?.DeepClone(),
                ["nodes"] = root["nodes"]?.DeepClone(),
                ["cpuParticles"] = new JsonArray(item.DeepClone()),
                ["cpuParticleVersion"] = root["cpuParticleVersion"]?.DeepClone()
            };
            if (entry.Descriptor.MaterialContract == ProceduralMaterialContract)
                continue;
            var binding = entry.Entry.ScopePath.Count == 0
                ? context.ResolvePath(entry.MaterialNodeId, "material:0", "material", "")
                : context.ResolvePath(entry.MaterialNodeId, "material:0", "material", "", entry.Entry.ScopePath.ToArray());
            if (binding != entry.Descriptor.MaterialBinding)
                throw new InvalidDataException("A CPU Ribbon material differs between the effect and its single-system export.");
            ValidateScene(JsonSerializer.SerializeToUtf8Bytes(single), systemId, binding);
        }
        if (unmatched.Count != 0)
            throw new InvalidDataException("A CPU Ribbon effect scene is missing a listed Ribbon draw.");
    }

    // Version 2 (LFRD 18). Version 3 (LFRD 19) adds gpu.indexSha256, binding
    // the exact GPU prototype index written beside the package.
    private static byte[] CreateEffectManifest(byte[] package, EngineProjectIdentity project,
        IReadOnlyList<ProjectedEntry> entries, byte[]? gpuIndex = null) =>
        gpuIndex is null
            ? CreateEffectManifestCore(package, project, entries)
            : AddGpuIndex(CreateEffectManifestCore(package, project, entries), gpuIndex);

    private static byte[] AddGpuIndex(byte[] manifest, byte[] gpuIndex)
    {
        var root = JsonNode.Parse(manifest)!.AsObject();
        root["version"] = 3;
        root["gpu"] = new JsonObject
        {
            ["indexSha256"] = Convert.ToHexString(SHA256.HashData(gpuIndex)).ToLowerInvariant()
        };
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    private static byte[] CreateEffectManifestCore(byte[] package, EngineProjectIdentity project,
        IReadOnlyList<ProjectedEntry> entries) =>
        JsonSerializer.SerializeToUtf8Bytes(new
        {
            version = 2,
            project,
            evidence = "caller-supplied-snapshot-not-live",
            packageSha256 = Convert.ToHexString(SHA256.HashData(package)).ToLowerInvariant(),
            materialContract = DirectMaterialContract,
            resources = entries.Select(item => item.Descriptor.MaterialResourceId).Distinct()
                .Select(id => new { id, kind = "material" }).ToArray(),
            entries = entries.Select(item => new
            {
                topologyId = item.Entry.TopologyId,
                systemId = item.Entry.SystemId,
                rendererId = item.Entry.RibbonRendererId,
                use = item.MaterialUse
            }).ToArray()
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
    internal static byte[] SerializeEffect(SpawnableGroupPackage package, Guid projectId,
        IReadOnlyList<EffectEntryDescriptor> entries, ushort schema = EffectSchemaVersion)
    {
        ArgumentNullException.ThrowIfNull(package);
        ArgumentNullException.ThrowIfNull(entries);
        bool SceneValid(byte[] scene) => schema == MixedSchemaVersion
            ? scene.AsSpan().SequenceEqual(ToMixedScene(scene, 0))
            : scene.AsSpan().SequenceEqual(EmptyScene);
        if (entries.Count is < 1 or > EffectMaxEntries || projectId == Guid.Empty ||
            schema is not (EffectSchemaVersion or MixedSchemaVersion) ||
            (schema == MixedSchemaVersion) != HasGpuPrograms(package) || package.GameIoPorts.Count != 0 ||
            !SceneValid(package.RootRenderConfiguration) ||
            package.Templates.Any(item => !SceneValid(item.RenderConfiguration)))
            throw new InvalidDataException("Invalid CPU Ribbon effect package.");
        foreach (var item in entries)
        {
            var d = item.Descriptor;
            if (item.TopologyId == Guid.Empty || d.ProjectId != projectId || d.Engine != "Unreal" ||
                !(d.BindingFormat == "unreal.object-path" && d.MaterialContract == DirectMaterialContract ||
                  d.BindingFormat == "libera.procedural-material" && d.MaterialContract == ProceduralMaterialContract) ||
                d.Relation != 1 || d.WidthWave is not null && d.WidthCurve is null ||
                d.SpriteScene is null != (d.SpriteRendererId == Guid.Empty) ||
                d.SystemId == Guid.Empty || d.RendererId == Guid.Empty || d.MaterialResourceId == Guid.Empty ||
                !double.IsFinite(d.WidthScale) || d.WidthScale < 0 || d.WidthScale > 10000)
                throw new InvalidDataException("Invalid CPU Ribbon effect entry.");
            if (d.SpriteScene is not null)
                ValidateSharedSpriteScene(d.SpriteScene, d.SystemId, d.SpriteRendererId);
            if (d.WidthCurve is not null)
                CpuRibbonWidthProfile.Validate(new(d.WidthScale, d.WidthCurve));
            if (d.WidthWave is not null)
                CpuRibbonWidthProfile.ValidateWave(d.WidthWave);
            if (d.TrailSettings is not null)
                CpuRibbonTrailSettings.Validate(d.TrailSettings);
        }
        var baseBytes = SpawnableGroupPackageBinary.Serialize(package);
        using var section = new MemoryStream();
        using (var writer = new BinaryWriter(section, Utf8, leaveOpen: true))
        {
            writer.Write("LFRD"u8);
            writer.Write(schema);
            writer.Write((ushort)0);
            writer.Write(projectId.ToByteArray(bigEndian: true));
            WriteText(writer, "Unreal", 32);
            WriteText(writer, "unreal.object-path", 128);
            writer.Write((uint)entries.Count);
            foreach (var item in entries)
            {
                var d = item.Descriptor;
                writer.Write(item.TopologyId.ToByteArray(bigEndian: true));
                writer.Write(d.NeighborPropagationSettings is not null ? 5u : d.ShortestPathSettings is not null ? 4u : d.SpatialSettings is not null ? 3u : d.TrailSettings is null ? 1u : 2u);
                writer.Write((d.Cross ? 1u : 0u) | (d.WidthCurve is not null ? 2u : 0u) |
                    (d.WidthWave is not null ? 4u : 0u) | (d.SpriteScene is not null ? 8u : 0u) |
                    (d.TemplateContainerId != Guid.Empty ? 16u : 0u) |
                    (d.MaterialCustomSlots is { Length: 16 } ? 32u : 0u));
                foreach (var id in new[] { d.SystemId, d.RendererId, d.MaterialResourceId })
                    writer.Write(id.ToByteArray(bigEndian: true));
                writer.Write(d.Relation);
                writer.Write(d.WidthScale);
                WriteText(writer, d.MaterialBinding, 512);
                WriteText(writer, d.MaterialContract!, 128);
                if (d.WidthCurve is { } curve)
                {
                    writer.Write((uint)curve.Keys.Count);
                    foreach (var key in curve.Keys)
                    {
                        writer.Write(key.TimeSeconds);
                        writer.Write(key.Value);
                        writer.Write(key.InSlope);
                        writer.Write(key.OutSlope);
                        writer.Write(key.InWeight);
                        writer.Write(key.OutWeight);
                        writer.Write((uint)key.Interpolation);
                    }
                }
                if (d.WidthWave is { } wave)
                {
                    writer.Write(wave.Amplitude);
                    writer.Write(wave.DistanceCycles);
                    writer.Write(wave.CyclesPerSecond);
                    writer.Write(wave.PhaseCycles);
                }
                if (d.TrailSettings is { } trail)
                {
                    writer.Write((uint)trail.MaxParticles);
                    writer.Write((uint)trail.MaxPoints);
                    writer.Write(trail.MinDistance);
                }
                if (d.SpriteScene is { } spriteScene)
                {
                    writer.Write(d.SpriteRendererId.ToByteArray(bigEndian: true));
                    writer.Write(spriteScene.Length);
                    writer.Write(spriteScene);
                }
                if (d.TemplateContainerId != Guid.Empty)
                    writer.Write(d.TemplateContainerId.ToByteArray(bigEndian: true));
                if (d.SpatialSettings is { } spatial)
                {
                    writer.Write(spatial.Radius);
                    writer.Write((uint)spatial.MaxNeighbors);
                    writer.Write((uint)spatial.Budget);
                }
                if (d.ShortestPathSettings is { } sp)
                {
                    writer.Write(sp.Radius);
                    writer.Write((uint)sp.MaxNeighbors);
                    writer.Write((uint)sp.Budget);
                    writer.Write(sp.MaxDistance);
                    writer.Write((uint)sp.Metric);
                    writer.Write((uint)sp.Falloff);
                }
                if (d.NeighborPropagationSettings is { } np)
                {
                    writer.Write(np.Radius);
                    writer.Write((uint)np.MaxNeighbors);
                    writer.Write((uint)np.Budget);
                    writer.Write((uint)np.Aggregate);
                    writer.Write(np.IncludeSelf ? 1u : 0u);
                    writer.Write((uint)np.Passes);
                    writer.Write(np.BlendWeight);
                }
                if (d.MaterialCustomSlots is { Length: 16 } customSlots)
                {
                    foreach (var slot in customSlots)
                        writer.Write((uint)slot);
                }
            }
        }
        var sectionBytes = section.ToArray();
        if (sectionBytes.Length > EffectSectionMaxBytes || baseBytes.Length > MaxBlob ||
            (long)baseBytes.Length + sectionBytes.Length + 32 > MaxPackage)
            throw new InvalidDataException("CPU Ribbon effect package is too large.");
        using var output = new MemoryStream();
        using var binary = new BinaryWriter(output, Utf8, leaveOpen: true);
        binary.Write("LFXP"u8);
        binary.Write((ushort)7);
        binary.Write((ushort)24);
        binary.Write((long)(32 + baseBytes.Length + sectionBytes.Length));
        binary.Write(SpawnableGroupPackage.FormatVersion);
        binary.Write(0u);
        binary.Write(baseBytes.Length);
        binary.Write(baseBytes);
        binary.Write(sectionBytes.Length);
        binary.Write(sectionBytes);
        return output.ToArray();
    }
    // Round-trip reader for tests and tooling. Canonical: the bytes must equal
    // a re-serialization of what was read.
    internal static (SpawnableGroupPackage Package, IReadOnlyList<EffectEntryDescriptor> Entries) DeserializeEffect(
        byte[] bytes, EngineProjectIdentity target)
    {
        ArgumentNullException.ThrowIfNull(bytes);
        ArgumentNullException.ThrowIfNull(target);
        try
        {
            using var stream = new MemoryStream(bytes, writable: false);
            using var reader = new BinaryReader(stream, Utf8);
            if (bytes.Length < 32 || !reader.ReadBytes(4).AsSpan().SequenceEqual("LFXP"u8) ||
                reader.ReadUInt16() != 7 || reader.ReadUInt16() != 24 || reader.ReadInt64() != bytes.Length ||
                reader.ReadInt32() != SpawnableGroupPackage.FormatVersion || reader.ReadUInt32() != 0)
                throw new InvalidDataException("Unsupported or malformed CPU Ribbon effect package.");
            var package = SpawnableGroupPackageBinary.Deserialize(ReadBlob(reader));
            using var sectionStream = new MemoryStream(ReadBlob(reader, EffectSectionMaxBytes), writable: false);
            using var fields = new BinaryReader(sectionStream, Utf8);
            Guid Id() => new(ReadExact(fields, 16), bigEndian: true);
            if (!fields.ReadBytes(4).AsSpan().SequenceEqual("LFRD"u8))
                throw new InvalidDataException("Unsupported CPU Ribbon effect section.");
            var schema = fields.ReadUInt16();
            if (schema is not (EffectSchemaVersion or MixedSchemaVersion) || fields.ReadUInt16() != 0)
                throw new InvalidDataException("Unsupported CPU Ribbon effect section.");
            var projectId = Id();
            var engine = ReadText(fields, 32);
            var bindingFormat = ReadText(fields, 128);
            var count = fields.ReadUInt32();
            if (projectId != target.ProjectId || engine != target.Engine || bindingFormat != "unreal.object-path" ||
                count is < 1 or > EffectMaxEntries)
                throw new InvalidDataException("CPU Ribbon effect target mismatch.");
            var entries = new List<EffectEntryDescriptor>((int)count);
            for (var index = 0u; index < count; index++)
            {
                var topologyId = Id();
                var policy = fields.ReadUInt32();
                var flags = fields.ReadUInt32();
                if (policy is not (1 or 2) || (flags & ~31u) != 0)
                    throw new InvalidDataException("Unsupported CPU Ribbon effect entry.");
                var d = new Descriptor(Id(), Id(), Id(), projectId, fields.ReadUInt32(), fields.ReadDouble(),
                    engine, bindingFormat, ReadText(fields, 512), ReadText(fields, 128), (flags & 1u) != 0);
                if ((flags & 2u) != 0)
                {
                    var keyCount = fields.ReadUInt32();
                    if (keyCount is < 1 or > CpuRibbonWidthProfile.MaximumKeys)
                        throw new InvalidDataException("Invalid CPU Ribbon effect width key count.");
                    var keys = new List<FCurveKey>((int)keyCount);
                    for (var key = 0u; key < keyCount; key++)
                    {
                        var distance = fields.ReadDouble();
                        var value = fields.ReadDouble();
                        var inSlope = fields.ReadDouble();
                        var outSlope = fields.ReadDouble();
                        var inWeight = fields.ReadDouble();
                        var outWeight = fields.ReadDouble();
                        var interpolation = fields.ReadUInt32();
                        if (interpolation > 2)
                            throw new InvalidDataException("Invalid CPU Ribbon effect width interpolation.");
                        keys.Add(new(Guid.NewGuid(), distance, value, inSlope, outSlope,
                            (CurveInterpolation)interpolation, inWeight, outWeight));
                    }
                    d = d with { WidthCurve = new(keys) };
                }
                if ((flags & 4u) != 0)
                    d = d with { WidthWave = new(fields.ReadDouble(), fields.ReadDouble(), fields.ReadDouble(), fields.ReadDouble()) };
                if (policy == 2)
                {
                    var maxParticles = fields.ReadUInt32();
                    var maxPoints = fields.ReadUInt32();
                    if (maxParticles > 64 || maxPoints > 8)
                        throw new InvalidDataException("Invalid CPU Ribbon effect Trail limits.");
                    d = d with { TrailSettings = new((int)maxParticles, (int)maxPoints, fields.ReadDouble()) };
                }
                if ((flags & 8u) != 0)
                {
                    var spriteRendererId = Id();
                    var sceneLength = fields.ReadInt32();
                    if (sceneLength is < 1 or > SharedSpriteSceneMaxBytes ||
                        sceneLength > sectionStream.Length - sectionStream.Position)
                        throw new InvalidDataException("Invalid CPU Ribbon effect Sprite scene.");
                    d = d with { SpriteRendererId = spriteRendererId, SpriteScene = fields.ReadBytes(sceneLength) };
                }
                if ((flags & 16u) != 0)
                    d = d with { TemplateContainerId = Id() };
                entries.Add(new(topologyId, d));
            }
            if (sectionStream.Position != sectionStream.Length || stream.Position != stream.Length ||
                !SerializeEffect(package, projectId, entries, schema).AsSpan().SequenceEqual(bytes))
                throw new InvalidDataException("Noncanonical CPU Ribbon effect package.");
            return (package, entries);
        }
        catch (Exception error) when (error is EndOfStreamException or DecoderFallbackException or ArgumentException)
        {
            throw new InvalidDataException("Truncated or invalid CPU Ribbon effect package.", error);
        }
    }
}
