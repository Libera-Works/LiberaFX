using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #121 (docs/design/node-availability.md): which nodes are usable where comes from the node definitions'
// places. Menus offer only usable nodes; a node that arrives by paste or load where it is not usable is kept
// and shown with a red frame and the reason (tooltip, Inspector, Problems).
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The place of the graph this workspace shows.</summary>
    public NodePlace CurrentPlace => NodeAvailability.PlaceOf(_rootSnapshot, _graphPath);

    /// <summary>The names of the graph around that this graph may use: those of a Field graph, null for every other.</summary>
    internal OuterNames? CurrentOuterNames()
    {
        if (CurrentOwnerKind() is not { } owner || owner != GraphLayers.FieldKind && owner != GraphLayers.LocalFieldKind ||
            _graphPath.Count == 0 || GraphAt(_rootSnapshot, [.. _graphPath.Take(_graphPath.Count - 1)]) is not { } around) return null;
        if (!ReferenceEquals(_outerNames.Around, around)) _outerNames = (around, OuterNames.Of(around, owner));
        return _outerNames.Names;
    }
    private (GraphSnapshot? Around, OuterNames? Names) _outerNames;

    /// <summary>Checks a state of the open graph by itself; a Field graph may use the names of the graph around.</summary>
    internal void ValidateLevel(GraphSnapshot level)
    {
        if (CurrentOuterNames() is { } names) GraphValidator.Validate(level, [], 0, CurrentOwnerKind(), names);
        else GraphValidator.Validate(level);
    }

    public static string PlaceLabel(NodePlace place) => LocalizationService.Shared.Get("NodeAvailability.Place." + place);

    public static string AvailabilityMessage(NodeAvailabilityProblem problem) => problem.PortType is { } type
        ? LocalizationService.Shared.Get("NodeAvailability.UnusableType", problem.Node.Name,
            GraphNodeDefinition.DisplayPortType(type), PlaceLabel(problem.Place))
        : problem.Node is { ChildGraph: { GroupPlaces: not null } limited } && problem.Node.Kind == GraphNodeKind.GraphGroup && !GroupPlaces.Allows(limited, problem.Place)
            ? LocalizationService.Shared.Get("NodeAvailability.GroupLimit", problem.Node.Name, PlaceLabel(problem.Place))
        // To move the node does not help when its pack is missing.
        : problem.Why is { } why && GraphNodeDefinition.Find(problem.Node.Kind) is { } definition && PackNodes.PackOf(definition) is { } pack && PackNodes.Link(definition) is null
            ? LiberaFx.Services.Gpu.MissingOperatorTexts.Pack(problem.Node.Name, pack) ?? $"'{problem.Node.Name}': {why}"
        : LocalizationService.Shared.Get("NodeAvailability.Unusable", problem.Node.Name, PlaceLabel(problem.Place));

    /// <summary>Why <paramref name="kind"/> cannot be added to a graph at <paramref name="place"/> (localized), or null.</summary>
    private static string? PlacementMessage(GraphNodeKind kind, NodePlace place)
    {
        if (RenderGraphSchema.PlacementError(kind, place) is not { } error) return null;
        if (GraphNodeDefinition.Find(kind) is not { } definition || definition.RendererTarget == "Gpu") return error;
        var name = string.IsNullOrEmpty(definition.DisplayNameKey)
            ? definition.Name
            : LocalizationService.Shared.GetOrDefault(definition.DisplayNameKey, definition.Name);
        var missing = NodeAvailability.UncarriedType(definition, place);
        // #562: in a card that runs on the GPU the sentence says that, and why.
        if (RunsOnProblems.Reason(new(new GraphNodeSnapshot(Guid.Empty, kind, name, 0, 0, definition.PortType, definition.PortCategory), [], place, definition.Places.IsUsable(place) ? missing : null)) is { } reason)
            return LocalizationService.Shared.Get("RunsOn.DoesNotRun", name, LocalizationService.Shared.Get(reason.TextKey, [.. reason.Names]));
        return missing is { } type && definition.Places.IsUsable(place)
            ? LocalizationService.Shared.Get("NodeAvailability.UnusableType", name, GraphNodeDefinition.DisplayPortType(type), PlaceLabel(place))
            : LocalizationService.Shared.Get("NodeAvailability.NotHere", name, PlaceLabel(place));
    }

    /// <summary>
    /// Availability problems of the nodes of <paramref name="level"/> (this workspace's graph): the nodes that are
    /// not usable here, and the owners whose graphs hold such nodes, so the way to them is visible.
    /// </summary>
    internal IEnumerable<(Guid NodeId, string Message)> AvailabilityProblems(GraphSnapshot level, IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolved = null)
    {
        var place = CurrentPlace;
        foreach (var problem in NodeAvailability.Problems(level, place, _graphPath, recursive: false, resolved).Where(problem => !SaysNotOnGpu(problem)))
        {
            yield return (problem.Node.Id, AvailabilityMessage(problem));
        }
        foreach (var owner in level.Nodes.Where(node => node.ChildGraph is not null && !GraphLayers.IsHidden(node.Kind)))
        {
            var nested = NodeAvailability.Problems(owner.ChildGraph!, NodeAvailability.ChildPlace(owner, place),
                [.. _graphPath, owner.Id]).Where(problem => !SaysNotOnGpu(problem)).ToArray();
            if (nested.Length > 0)
            {
                yield return (owner.Id, LocalizationService.Shared.Get("NodeAvailability.Contains", nested.Length,
                    AvailabilityMessage(nested[0])));
            }
        }
    }

    /// <summary>
    /// #285 (camera-views.md, Per-view evaluation): the CPU renderers of <paramref name="level"/> that read the camera
    /// but whose Render Graph cannot run on the GPU, where each camera evaluates it; the compile error says the same.
    /// </summary>
    internal static IEnumerable<(Guid NodeId, string Message)> CameraProblems(GraphSnapshot level)
    {
        foreach (var node in level.Nodes)
        {
            if (LiberaFx.Converter.Cpu.CpuParticleCompilation.CameraProblem(node) is not { } problem) continue;
            yield return (node.Id, LocalizationService.Shared.Get("Camera.PerView.NotOnGpu", node.Name,
                CameraReads(problem.Bits), problem.Reason));
        }
    }

    private static string CameraReads(LiberaFx.Converter.Cpu.ViewDependence bits)
    {
        var reads = new List<string>();
        foreach (var (bit, key) in new[] { (LiberaFx.Converter.Cpu.ViewDependence.ViewRows, "ViewRows"),
                     (LiberaFx.Converter.Cpu.ViewDependence.Projection, "Projection"), (LiberaFx.Converter.Cpu.ViewDependence.Sort, "Sort") })
            if (bits.HasFlag(bit)) reads.Add(LocalizationService.Shared.Get("Camera.PerView.Reads." + key));
        return string.Join(LocalizationService.Shared.Get("Camera.PerView.ReadsSeparator"), reads);
    }

    /// <summary>#302: the project's own renderers of <paramref name="level"/> that cannot be converted; the compile error says the same.</summary>
    internal static IEnumerable<(Guid NodeId, string Message)> ProjectRendererProblems(GraphSnapshot level)
    {
        foreach (var node in level.Nodes)
            if (GraphNodeDefinition.Find(node.Kind) is { } definition && ProjectRenderers.Is(definition) &&
                ProjectRenderers.Problem(definition, LiberaFx.Converter.Gpu.ProjectNodePacks.Owner) is { } problem)
                yield return (node.Id, LocalizationService.Shared.Get("ProjectRenderer.Problem", node.Name, problem));
    }

    /// <summary>#285: the note on the card of a CPU or GPU Decal Renderer, a Light Renderer (#150), or a project's own renderer (#302), that reads the camera,
    /// or empty. Not a problem: it is drawn, but it follows one camera.</summary>
    internal static string OneCameraNote(GraphNodeSnapshot renderer) =>
        LiberaFx.Converter.Cpu.CpuParticleCompilation.OneCamera(renderer) is var bits and not LiberaFx.Converter.Cpu.ViewDependence.None
            ? LocalizationService.Shared.Get(ProjectRenderers.Is(renderer.Kind) ? "Camera.PerView.ProjectOneCamera"
                : LightRenderer.Is(renderer.Kind) ? "Camera.PerView.LightOneCamera" : "Camera.PerView.DecalOneCamera", renderer.Name, CameraReads(bits)) : string.Empty;

    /// <summary>The notes of the nodes of a graph level: a renderer's own, and on a particle node those of its renderers.</summary>
    internal static IEnumerable<(Guid NodeId, string Note)> CardNotes(GraphSnapshot level)
    {
        foreach (var node in NormalSlot.SeeTheSurface(level)) yield return (node, LocalizationService.Shared.Get(NormalSlot.FeedsKey));
        foreach (var (node, renderer, material) in CastShadows.WithBlendedMaterial(level)) yield return (node, LocalizationService.Shared.Get(CastShadows.BlendedKey, renderer, material));
        // #562: an axis of 0 is no rotation, on the CPU and the GPU. Set by hand and without a wire, it is a mistake.
        foreach (var node in level.Nodes)
            if (node.Kind.Value == "QuaternionAxisAngle" && node.Parameters?.FirstOrDefault(item => item.Id == "axis")?.Value is { ValueKind: System.Text.Json.JsonValueKind.Array } axis &&
                axis.EnumerateArray().All(lane => lane.GetDouble() == 0) && !level.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "axis"))
                yield return (node.Id, LocalizationService.Shared.Get("QuaternionRandom.AxisOfZero"));
        foreach (var node in level.Nodes)
        {
            var notes = string.Join(Environment.NewLine, (node.ChildGraph?.Nodes ?? []).Prepend(node)
                .Select(OneCameraNote).Where(note => note.Length != 0));
            if (notes.Length != 0) yield return (node.Id, notes);
        }
    }

    /// <summary>#328: nodes that run C++ of the game, which the editor does not have, and the owners whose graphs hold them.</summary>
    internal static IEnumerable<(Guid NodeId, string Note, bool Itself)> GameCodeNotes(GraphSnapshot level, NodePlace place)
    {
        var kinds = GraphNodeDefinition.All.Where(definition => definition.Runtime is not null && definition.Namespace != "LiberaFx")
            .Select(definition => definition.Kind).ToHashSet();
        if (kinds.Count == 0) yield break;
        foreach (var node in level.Nodes)
        {
            if (Runs(node, place)) yield return (node.Id, LocalizationService.Shared.Get("Editor.GameCode.Note"), true);
            else if (First(node, place) is { } inside) yield return (node.Id, LocalizationService.Shared.Get("Editor.GameCode.Contains", inside.Name), false);
        }

        bool Runs(GraphNodeSnapshot node, NodePlace at) => kinds.Contains(node.Kind) && PackNodes.RunsGameCode(GraphNodeDefinition.Find(node.Kind)!, at);

        GraphNodeSnapshot? First(GraphNodeSnapshot owner, NodePlace at)
        {
            if (owner.ChildGraph is not { } graph) return null;
            var inside = NodeAvailability.ChildPlace(owner, at);
            return graph.Nodes.Select(node => Runs(node, inside) ? node : First(node, inside)).FirstOrDefault(node => node is not null);
        }
    }

    /// <summary>#409: how many points an Interpolate node of this particle's Topology Graph makes at most.</summary>
    private IEnumerable<(Guid NodeId, string Note)> InterpolateNotes(GraphSnapshot level)
    {
        if (!IsParticleTopologyGraph || _graphPath.Count < 3 || level.Nodes.All(node => node.Kind != TopologyLayer.InterpolateKind) ||
            GraphAt(_document._rootSnapshot, _graphPath.Take(_graphPath.Count - 3).ToArray())?.Nodes
                .FirstOrDefault(node => node.Id == _graphPath[^3]) is not { } particle)
            return [];
        return TopologyLayer.Interpolations(particle, level).Select(item => (item.NodeId, item.Gpu
            ? LocalizationService.Shared.Get("Topology.InterpolateNote.Gpu", item.Built, item.Pieces, item.Points, ProceduralResourceSchema.MemoryText(item.GpuBytes))
            : LocalizationService.Shared.Get("Topology.InterpolateNote.Cpu", item.Built, item.Pieces, item.Points)));
    }

    /// <summary>
    /// A pasted node may stay where it is not usable (red frame, compile error) when the document stays valid:
    /// not for containers, stage-bound or boundary nodes, Game I/O or nodes of another graph layer.
    /// </summary>
    private static bool MayStayUnusable(GraphNodeKind kind, NodePlace place)
    {
        if (GraphNodeDefinition.Find(kind) is not { } definition) return false;
        var layer = place switch
        {
            NodePlace.Field => GraphLayer.Field,
            NodePlace.Topology => GraphLayer.Topology,
            NodePlace.Attribute => GraphLayer.Attribute,
            NodePlace.LocalField => GraphLayer.LocalField,
            NodePlace.Constraint => GraphLayer.Constraint,
            _ => GraphLayer.Effect
        };
        return GraphLayers.Allows(definition, layer) && IsLeafNode(kind);
    }

    /// <summary>
    /// A node that only the places decide about: no container, stage-bound, boundary, renderer, Game I/O or
    /// spawn-lane node (those also follow structural rules, GraphWorkspaceViewModel.Navigation SpawnPlacementError).
    /// </summary>
    internal static bool IsLeafNode(GraphNodeKind kind)
    {
        if (GraphNodeDefinition.Find(kind) is not { } definition) return false;
        return definition.RenderGraph is null &&
            !CpuParticleSchema.HasChild(kind) && kind != GraphNodeKind.GraphGroup && kind != GraphNodeKind.SpawnableGroup &&
            !GraphLayers.IsHidden(kind) && !CpuParticleSchema.IsStageOnly(kind) && !CpuParticleSchema.IsBoundary(kind) &&
            !CpuParticleSchema.IsRendererInput(kind) && !CpuParticleSchema.IsRenderer(kind) && !GameIoSchema.IsNode(kind) &&
            !SpawnableGroupSchema.IsInput(kind) && !SpawnableGroupSchema.IsOutput(kind) &&
            !SpawnableGroupSchema.IsSignalInput(kind) && !SpawnableGroupSchema.IsSignalOutput(kind) &&
            kind.Value is not ("EmitterContext" or "LifeTime" or "OnStart" or "OnDestroy" or "OwnerDestroy");
    }
}
