using System.Collections.Concurrent;
using System.Runtime.CompilerServices;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #391: what a node needs from around it. <paramref name="FluidTargets"/>: the nodes of the effect that show a fluid's texture.
/// <paramref name="Materials"/>: by outer pin of the particle or Direct Draw whose graph is judged, the material on it.
/// <paramref name="OffAt"/>: the Feature Levels at which something around the graph is off, as a mask.
/// <paramref name="FluidsOff"/>: of the fluid targets, those whose fluid is off at some Feature Levels, with these as a mask.
/// <paramref name="OnGpu"/>: the graph is the one of a Particle card that runs on the GPU (#562).
/// <paramref name="Key"/> is the same for the same content: what is inside a graph is remembered for it.
/// </summary>
public sealed record RendererNeedsScope(IReadOnlySet<Guid> FluidTargets, IReadOnlyDictionary<string, GraphNodeSnapshot> Materials, string Key, int OffAt = 0,
    IReadOnlyDictionary<Guid, int>? FluidsOff = null, bool OnGpu = false)
{
    private static readonly IReadOnlyDictionary<string, GraphNodeSnapshot> NoMaterials = new Dictionary<string, GraphNodeSnapshot>();
    private static readonly ConditionalWeakTable<IReadOnlyList<NodeParameterSnapshot>, Guid[]> Consumers = [];
    private static readonly ConditionalWeakTable<GraphSnapshot, (Guid Id, int OffAt)[]> TargetsBelow = [];
    private static readonly ConditionalWeakTable<GraphSnapshot, StrongBox<bool>> ReadsMaterials = [];

    public static RendererNeedsScope Empty { get; } = new(new HashSet<Guid>(), NoMaterials, "");

    /// <summary>For the root graph of an effect.</summary>
    public static RendererNeedsScope Of(GraphSnapshot root)
    {
        var targets = FluidTargetsIn(root);
        return targets.Length == 0 ? Empty : new(targets.Select(target => target.Id).ToHashSet(), NoMaterials,
            string.Join(',', targets.Select(target => target.Id.ToString("N") + (target.OffAt == 0 ? "" : "!" + target.OffAt)).Order(StringComparer.Ordinal)) + ";",
            FluidsOff: targets.Where(target => target.OffAt != 0).ToDictionary(target => target.Id, target => target.OffAt));
    }

    /// <summary>For the graph at the end of <paramref name="path"/>.</summary>
    public static RendererNeedsScope At(GraphSnapshot root, IEnumerable<Guid> path)
    {
        var scope = Of(root);
        GraphSnapshot? level = root;
        foreach (var id in path)
        {
            if (level?.Nodes.FirstOrDefault(node => node.Id == id) is not { } owner) break;
            scope = scope.Enter(owner, level);
            level = owner.ChildGraph;
        }
        return scope;
    }

    /// <summary>For the graph inside <paramref name="owner"/>, which is a node of <paramref name="level"/>.</summary>
    public RendererNeedsScope Enter(GraphNodeSnapshot owner, GraphSnapshot level)
    {
        // The key: the levels ("1!") when there are some, the fluid targets, where the particles run, then the materials.
        var offAt = OffAt | FeatureLevelUse.OffAt(owner, level);
        var outside = this;
        var onGpu = RunsOnSetting.IsOnGpu(owner);
        if (Materials.Count != 0 || offAt != OffAt || onGpu != OnGpu)
        {
            var key = OffAt == 0 ? Key : Key[2..];
            outside = this with { Materials = NoMaterials, OffAt = offAt, OnGpu = onGpu, Key = (offAt == 0 ? "" : offAt + "!") + key[..(key.IndexOf(';') + 1)] + (onGpu ? "gpu" : "") };
        }
        if (owner.ChildGraph is not { } child || !RendererInputs.IsHolder(owner.Kind) ||
            !ReadsMaterials.GetValue(child, graph => new(graph.Nodes.Any(RendererNeeds.AsksForMaterial))).Value) return outside;
        var found = new SortedDictionary<string, GraphNodeSnapshot>(StringComparer.Ordinal);
        foreach (var edge in level.Connections)
            if (edge.TargetNodeId == owner.Id && edge.TargetPortId is { } pin && Reroutes.Source(level, edge) is { } source && RendererNeeds.IsMaterial(source)) found[pin] = source;
        return found.Count == 0 ? outside : outside with
        {
            Materials = found,
            Key = outside.Key + string.Concat(found.Select(item => $"{item.Key}={item.Value.Id:N}{(RendererNeeds.IsEngineMaterial(item.Value) ? "e" : "p")};"))
        };
    }

    /// <summary>The Feature Levels at which the node shows a fluid that is off: it is not drawn there.</summary>
    public int FluidOffAt(GraphNodeSnapshot node, GraphSnapshot level)
    {
        if (FluidsOff is not { Count: > 0 } off) return 0;
        var material = RendererInputs.OuterPin(level, node.Id, RendererInputs.MaterialPort) is { } pin ? Materials.GetValueOrDefault(pin) : null;
        return off.GetValueOrDefault(node.Id) | (material is null ? 0 : off.GetValueOrDefault(material.Id));
    }

    // A target of two fluids is off where one of them is.
    private static (Guid Id, int OffAt)[] FluidTargetsIn(GraphSnapshot graph) => TargetsBelow.GetValue(graph, static found =>
    {
        var targets = new List<(Guid Id, int OffAt)>();
        foreach (var node in found.Nodes)
        {
            if (GpuParticleEditorService.IsFluid(node.Kind) && node.Parameters is { } parameters)
            {
                var offAt = FeatureLevelUse.Own(node);
                targets.AddRange(Consumers.GetValue(parameters, _ => RendererNeeds.FluidConsumers(node)).Select(id => (id, offAt)));
            }
            if (node.ChildGraph is { } child) targets.AddRange(FluidTargetsIn(child));
        }
        return targets.Count == 0 ? [] : [.. targets.GroupBy(target => target.Id).Select(same => (same.Key, same.Aggregate(0, (mask, target) => mask | target.OffAt)))];
    });
}

/// <summary>
/// #391 (docs/design/target-renderers.md §4): the features a node needs that depend on its wires or settings, beside the "needs" of its
/// kind. No rule names an engine or a renderer.
/// </summary>
public static class RendererNeeds
{
    [Flags]
    private enum Extra
    {
        None = 0, MovingTexture = 1, DepthFade = 2, RenderTarget = 4, RenderTargetModel = 8, Distortion = 16, SurfaceMaterial = 32, Fluid = 64, DecalFluid = 128, SceneDepth = 256, PostProcess = 512
    }

    private const string StillTextures = "stillTextures";
    private static readonly (Extra Extra, string Feature)[] Features =
    [
        (Extra.MovingTexture, "movingTextures"), (Extra.DepthFade, "depthFade"), (Extra.RenderTarget, "renderTargets"), (Extra.RenderTargetModel, "renderTargetModels"),
        (Extra.Distortion, "distortion"), (Extra.SurfaceMaterial, "gpuSurfaceMaterials"), (Extra.Fluid, "fluids"), (Extra.DecalFluid, "decalFluidTextures"), (Extra.SceneDepth, "sceneDepth"),
        (Extra.PostProcess, "postProcess")
    ];
    private static readonly ConcurrentDictionary<(GraphNodeKind Kind, Extra Extra), IReadOnlyList<string>> Lists = [];
    private static readonly ConditionalWeakTable<IReadOnlyList<NodeParameterSnapshot>, StrongBox<bool>> ReadsSceneDepth = [];

    /// <summary>The features of a rule. For the test that all of them are in EngineFeatures.json.</summary>
    internal static IEnumerable<string> RuleFeatures => Features.Select(item => item.Feature);

    /// <summary>The features the node needs where it stands. The same features of a kind are the same list object.</summary>
    public static IReadOnlyList<string> Of(GraphNodeSnapshot node, GraphSnapshot level, RendererNeedsScope scope)
    {
        if (GraphNodeDefinition.Find(KindOf(node, scope)) is not { } definition) return [];
        var extra = Rules(node, definition, level, scope);
        return extra == Extra.None ? definition.Needs : Lists.GetOrAdd((definition.Kind, extra), _ =>
            [.. definition.Needs.Where(need => need != StillTextures || !extra.HasFlag(Extra.MovingTexture)),
                .. Features.Where(item => extra.HasFlag(item.Extra) && !definition.Needs.Contains(item.Feature)).Select(item => item.Feature)]);
    }

    // #562: a Particle card on the GPU needs what GPU particles need, and its renderers what the ones that draw GPU particles need.
    private static GraphNodeKind KindOf(GraphNodeSnapshot node, RendererNeedsScope scope) => RunsOnSetting.IsOnGpu(node) ? GpuParticleEditorService.Kind
        : scope.OnGpu && (CpuParticleSchema.IsRenderer(node.Kind) || CpuParticleSchema.IsRibbonRenderer(node.Kind)) ? LiberaFx.Converter.Cpu.RunsOnLowering.RendererKind(CpuParticleSchema.Name(node.Kind)) ?? node.Kind : node.Kind;

    private static Extra Rules(GraphNodeSnapshot node, GraphNodeDefinition definition, GraphSnapshot level, RendererNeedsScope scope)
    {
        if (definition.TypeName == "ProceduralTexture")
            return level.Connections.Any(edge => edge.TargetNodeId == node.Id) || TextureMotion.UsesTime(node) ? Extra.MovingTexture : Extra.None;
        if (definition.TypeName == "EngineMaterial") return scope.FluidTargets.Contains(node.Id) ? Extra.Fluid : Extra.None;
        if (GpuParticleEditorService.IsGpu(node.Kind) && !GpuParticleEditorService.IsFluid(node.Kind) && node.Parameters is { } parameters)
            return ReadsSceneDepth.GetValue(parameters, _ => new(Read(node, state => GpuSceneDepth.Uses(state.Program), false))).Value ? Extra.SceneDepth : Extra.None;
        if (definition.RendererCards.Count == 0) return PostProcessModules.Draws(node) ? Extra.PostProcess : Extra.None;

        var extra = Extra.None;
        if (RenderTargets.Slot(node) is { } slot)
        {
            extra |= IsSprite(definition) ? Extra.RenderTarget : Extra.RenderTargetModel;
            // What stands in this buffer distorts the picture itself.
            if (PostProcessModules.ReadsBuffer(slot)) extra |= Extra.Distortion;
        }
        var material = RendererInputs.OuterPin(level, node.Id, RendererInputs.MaterialPort) is { } pin ? scope.Materials.GetValueOrDefault(pin) : null;
        if (material is null && SoftDistance(node) > 0) extra |= Extra.DepthFade;
        if (scope.FluidTargets.Contains(node.Id)) extra |= Extra.Fluid;
        if (material is null || !IsEngineMaterial(material)) return extra;
        if (IsGpuSurface(definition)) extra |= Extra.SurfaceMaterial;
        if (IsDecal(definition) && scope.FluidTargets.Contains(material.Id)) extra |= Extra.DecalFluid;
        return extra;
    }

    internal static bool IsEngineMaterial(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial";
    internal static bool IsMaterial(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.TypeName is "EngineMaterial" or "ProceduralMaterial";

    /// <summary>A renderer whose rules look at the material on its pin.</summary>
    internal static bool AsksForMaterial(GraphNodeSnapshot node) =>
        GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 } definition && (IsGpuSurface(definition) || definition.TypeName is "CpuParticleMetaballRenderer" or "CpuParticleRibbonRenderer" || IsDecal(definition) || SoftDistance(node) > 0);

    private static bool IsSprite(GraphNodeDefinition definition) => definition.TypeName is "CpuParticleSpriteDraw" or "GpuParticleSpriteRenderer";
    private static bool IsGpuSurface(GraphNodeDefinition definition) => definition.TypeName is "GpuParticleMetaballRenderer" or "GpuParticleRibbonRenderer";
    private static bool IsDecal(GraphNodeDefinition definition) => definition.TypeName is "CpuParticleDecalRenderer" or "GpuParticleDecalRenderer";
    private static double SoftDistance(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "softDistance")?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : 0;

    /// <summary>
    /// The nodes that show the fluid's texture and nothing without it: renderer cards and materials. A Procedural Material that reads only the
    /// flow (#488) is not one: without the fluid it reads a flow of zero, so a flame whose wind is off is still a flame.
    /// </summary>
    internal static Guid[] FluidConsumers(GraphNodeSnapshot fluid) => Read(fluid, state => (state.GeneratedConsumers ?? [])
        .Where(consumer => consumer.OutputId != "FieldOutput" || ProceduralResourceSchema.TextureSlot(consumer.ParameterId) is null).Select(consumer => consumer.TargetNodeId).ToArray(), []);

    // A GPU state that cannot be read is told by the graph's own checks.
    internal static T Read<T>(GraphNodeSnapshot node, Func<GpuEditorState, T> read, T otherwise)
    {
        try { return read(GpuParticleEditorService.ReadState(node)); }
        catch (Exception error) when (error is JsonException or InvalidDataException or ArgumentException or InvalidOperationException or NotSupportedException) { return otherwise; }
    }
}

/// <summary>What a wire comes from, through the Reroute nodes of its graph.</summary>
internal static class Reroutes
{
    public static GraphNodeSnapshot? Source(GraphSnapshot level, GraphConnectionSnapshot wire)
    {
        for (var hops = 0; hops <= level.Nodes.Count; hops++)
        {
            if (level.Nodes.FirstOrDefault(node => node.Id == wire.SourceNodeId) is not { } source) return null;
            var kind = source.Kind.Value;
            if (kind is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage")) return source;
            var from = kind == "NamedRerouteUsage" ? level.Nodes.FirstOrDefault(node => node.Kind.Value == "NamedRerouteDeclaration" && Name(node).Length > 0 && Name(node) == Name(source)) : source;
            if (from is null || level.Connections.FirstOrDefault(edge => edge.TargetNodeId == from.Id) is not { } next) return null;
            wire = next;
        }
        return null;
    }

    /// <summary>The nodes that take what a Named Reroute declares, without a wire. None for another node.</summary>
    public static IEnumerable<GraphNodeSnapshot> Usages(GraphSnapshot level, GraphNodeSnapshot node) => node.Kind.Value != "NamedRerouteDeclaration" || Name(node).Length == 0 ? []
        : level.Nodes.Where(other => other.Kind.Value == "NamedRerouteUsage" && Name(other) == Name(node));

    private static string Name(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Trim() : "";
}
