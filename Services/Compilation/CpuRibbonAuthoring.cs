using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Compilation;

internal static class CpuRibbonAuthoring
{
    internal static bool EffectExportAvailable => true;
    internal static bool MixedExportAvailable => true;
    internal sealed record Selection(GraphSnapshot Projected, IReadOnlyList<CpuRibbonEffectEntry> Entries);
    internal sealed record MixedSelection(Selection Cpu,
        IReadOnlyList<ExperimentalGpuSpawnableRibbonPackage.Prototype> GpuPrototypes,
        IReadOnlyDictionary<Guid, GpuRibbonProgramReference> GpuReferences);
    internal sealed record MixedDelivery(ExperimentalGpuSpawnableRibbonPackage.OutputPlan Plan,
        byte[] Package, byte[] Manifest, IReadOnlyList<ExperimentalGpuSpawnableRibbonPackage.Prototype> Prototypes);

    internal static bool ContainsGpu(GraphSnapshot scope) => scope.Nodes.Any(node =>
        GpuParticleEditorService.IsGpu(node.Kind) ||
        node.ChildGraph is { } child && ContainsGpu(child));
    internal static bool ContainsGpuFluid(GraphSnapshot scope) => scope.Nodes.Any(node =>
        GpuParticleEditorService.IsGpu(node.Kind) && GpuParticleEditorService.ReadState(node).Fluid2D is not null ||
        node.ChildGraph is { } child && ContainsGpuFluid(child));

    // Preparation only: no mixed package or export is enabled here.
    internal static MixedSelection CollectMixed(GraphSnapshot root, ResourceIdentityResolver resolver)
    {
        ArgumentNullException.ThrowIfNull(resolver);
        if (ContainsGpuFluid(root))
            throw new InvalidDataException("Mixed CPU/GPU Ribbon effects do not support Fluid systems.");
        var cpu = Collect(root);
        var context = new ResourceIdentityRenderContext(resolver, requireMappings: true, graph: cpu.Projected);
        var (prototypes, references) = ExperimentalGpuSpawnableRibbonPackage.CompileReferences(cpu.Projected, context);
        return new(cpu, prototypes, references);
    }

    // Kept off the export path until the Unreal mixed component is connected.
    internal static MixedDelivery PrepareMixedDelivery(string path, GraphSnapshot root, ResourceIdentityResolver resolver)
    {
        var selection = CollectMixed(root, resolver);
        var plan = ExperimentalGpuSpawnableRibbonPackage.CreateOutputPlan(path, selection.GpuPrototypes,
            includeCpuCompanion: true);
        var (package, manifest) = CpuRibbonPackage.CompileMixedDelivery(selection.Cpu.Projected,
            resolver, selection.Cpu.Entries, selection.GpuReferences, plan.Index);
        return new(plan, package, manifest, selection.GpuPrototypes);
    }

    internal static Selection Collect(GraphSnapshot root)
    {
        ArgumentNullException.ThrowIfNull(root);
        GraphValidator.ValidateDocument(root);
        var drafts = ParticleTopology.DescribeDrafts(root);
        var incomplete = drafts.FirstOrDefault(draft => draft.Settings.Version == ParticleTopology.CurrentVersion);
        if (incomplete is not null)
            throw new InvalidDataException($"Particle system {incomplete.NodeId:D} has a topology draft. Attach its renderer or delete the draft before export.");
        if (drafts.Count is < 1 or > CpuRibbonPackage.EffectMaxEntries)
            throw new InvalidDataException("A CPU Ribbon effect needs 1..8 Ribbon systems.");
        var entries = new List<CpuRibbonEffectEntry>();
        var projected = root;
        foreach (var draft in drafts)
        {
            if (draft.Backend != ParticleTopologyBackend.CPU || draft.Settings.TopologyId == Guid.Empty ||
                !CpuRibbonPackage.HasAuthoredMaterialSource(draft.Settings))
                throw new InvalidDataException("Every CPU Ribbon effect entry requires a saved topology identity and an authored CPU Ribbon.");
            var scope = root;
            foreach (var id in draft.ContainerPath)
            {
                var container = scope.Nodes.SingleOrDefault(node => node.Id == id && node.Kind == GraphNodeKind.SpawnableGroup);
                scope = container?.ChildGraph ?? throw new InvalidDataException("CPU Ribbon effect paths must contain only Spawnables.");
            }
            var system = scope.Nodes.Single(node => node.Id == draft.NodeId && CpuParticleSchema.IsContainer(node.Kind));
            var renderers = system.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
            var topologyGraph = ParticleTopologyGraph.Read(system.Parameters);
            if (topologyGraph is { Nodes.Count: > 1 })
            {
                var usedRenderers = new HashSet<Guid>();
                foreach (var topoNode in ParticleTopologyGraph.Schedule(topologyGraph))
                {
                    var bound = renderers
                        .Where(node => ParticleTopology.ReadRendererTopologyId(node.Parameters) == topoNode.TopologyId)
                        .ToArray();
                    if (bound.Length == 0) continue;
                    if (bound.Length > 1 || !usedRenderers.Add(bound[0].Id))
                        throw new InvalidDataException("Each topology node can bind at most one distinct Ribbon renderer.");
                    entries.Add(new(topoNode.TopologyId, draft.ContainerPath.ToArray(), system.Id, bound[0].Id, Guid.Empty));
                }
                if (entries.All(e => e.SystemId != system.Id))
                    throw new InvalidDataException("A multi-topology CPU system requires at least one bound Ribbon renderer.");
                continue;
            }
            var boundRibbons = renderers
                .Where(node => ParticleTopology.ReadRendererTopologyId(node.Parameters) == draft.Settings.TopologyId)
                .ToArray();
            Guid ribbon, sprite = Guid.Empty;
            if (boundRibbons.Length == 1 && renderers.Length == 1)
            {
                ribbon = boundRibbons[0].Id;
            }
            else if (boundRibbons.Length == 1 && renderers.Length == 2 &&
                     renderers.All(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw"))
            {
                ribbon = boundRibbons[0].Id;
                sprite = renderers.First(node => node.Id != ribbon).Id;
            }
            else if (boundRibbons.Length == 1 &&
                     renderers.All(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw"))
            {
                ribbon = boundRibbons[0].Id;
            }
            else if (renderers.Length == 1 && CpuParticleSchema.Name(renderers[0].Kind) == "CpuParticleSpriteDraw")
                ribbon = renderers[0].Id;
            else
            {
                if (!CpuParticleSchema.TryResolveSharedRendererRoles(scope, system.Id, out ribbon, out sprite, out _))
                    throw new InvalidDataException("Each shared CPU Ribbon requires complete renderer role connections.");
                projected = draft.ContainerPath.Count == 0
                    ? CpuParticleSchema.RemoveSharedRendererRoles(projected, system.Id, out _, out _)
                    : CpuParticleSchema.RemoveChildSharedRendererRoles(projected, draft.ContainerPath, system.Id, out _, out _);
            }
            entries.Add(new(draft.Settings.TopologyId, draft.ContainerPath.ToArray(), system.Id, ribbon, sprite));
        }
        if (CpuParticleSchema.ContainsSharedRendererRoles(projected))
            throw new InvalidDataException("An unassigned or incomplete CPU renderer role remains in the effect.");
        return new(projected, entries.AsReadOnly());
    }
}
