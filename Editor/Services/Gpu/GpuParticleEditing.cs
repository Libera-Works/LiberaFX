using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Services.Gpu.GpuParticleEditorService;

namespace LiberaFx.Services.Gpu;

/// <summary>What <see cref="GpuParticleEditorService"/> does with an open graph, which only the editor has: it reads the state of its cards and changes them, each change
/// one Undo step. Callers write <c>GpuParticleEditorService.Apply(...)</c>, as for the rest of it.</summary>
public static class GpuParticleEditing
{
    extension(GpuParticleEditorService)
    {
        public static GpuEditorState ReadState(GraphNodeViewModel node) => IsGpu(node.Definition.Kind)
            ? GpuParticleEditorService.ReadState(node.Parameters, node.Id, node.Definition.Kind) : throw new ArgumentException("Node is not a GPU Particle.");

        public static IReadOnlyList<NodeParameterSnapshot> InitialParameters(Guid id, GraphNodeKind? kind = null)
        {
            var state = InitialState(id, kind ?? Kind);
            var program = state.Program;
            var positions = program.Kernels.SelectMany(GpuGraphLayout.CreatePositions).ToDictionary();
            return [new(ParameterId, "gpuState", JsonSerializer.SerializeToElement(state with { Positions = positions }, Json))];
        }

        public static GpuProgram ReadProgram(GraphNodeViewModel node) => GpuParticleEditorService.ReadState(node).Program;

        public static GraphNodeViewModel Create(GraphWorkspaceViewModel graph, double x = 80, double y = 80)
        {
            if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("GPU node coordinates must be finite.");
            return graph.CreateNode(Kind, x, y);
        }

        /// <summary>Adds a Fluid 2D to the Local Field graph of the scope <paramref name="graph"/> shows (#183). Outside a Local
        /// Field graph the document opens that scope's Local Field graph first (adding it when the scope has none) and the node
        /// is created there: the returned node belongs to <c>graph.Document</c>.</summary>
        public static GraphNodeViewModel CreateFluid(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
            CreateLocalFieldProvider(graph, FluidKind, x, y);

        /// <summary>Adds a Fluid 3D the same way as <see cref="CreateFluid"/>.</summary>
        public static GraphNodeViewModel CreateFluid3D(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
            CreateLocalFieldProvider(graph, Fluid3DKind, x, y);

        public static void AssignTextureResource(GraphWorkspaceViewModel graph, GraphNodeViewModel node,
            EngineAsset asset, string resourceId)
        {
            if (!graph.Nodes.Contains(node)) throw new ArgumentException("Select a node in the active graph.");
            if (asset.AssetClass != "texture") throw new ArgumentException("Select a texture asset.");
            PreviewAssetStore.ValidateAssetPath(asset.Path);
            var resource = GpuParticleEditorService.ReadState(node).Program.Resources.SingleOrDefault(resource =>
                resource.Id == resourceId && resource.Kind == ResourceKind.Texture2D)
                ?? throw new ArgumentException("Select an existing texture resource.");
            Apply(graph, node.Id, [new() { Action = "resource", Resource = resource, AssetPath = asset.Path }]);
        }

        public static void SetRendererName(GraphWorkspaceViewModel graph, Guid container, string flowId, string? name)
        {
            var node = graph.GetNode(container);
            if (!IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(ParameterId))
                throw new InvalidOperationException("Select an unlocked GPU Particle.");
            if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
                throw new ArgumentException("Renderer name must contain 1..128 non-control characters.");
            var state = GpuParticleEditorService.ReadState(node);
            var flow = state.Program.Flow.SingleOrDefault(flow => flow.Id == flowId &&
                flow.Kind == FlowKind.RenderSprite)
                ?? throw new ArgumentException("Select a Sprite renderer.");
            if (RendererName(state, flow) == name) return;
            var settings = new Dictionary<string, GpuRendererSettings>(state.RendererSettings);
            settings[flowId] = (settings.GetValueOrDefault(flowId) ?? new GpuRendererSettings()) with { Name = name };
            var value = JsonSerializer.SerializeToElement(state with { RendererSettings = settings }, Json);
            if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU renderer name.");
            graph.SetParameter(node, ParameterId, value);
        }

        public static GpuEditorState Apply(GraphWorkspaceViewModel graph, Guid container, IReadOnlyList<GpuEdit> edits,
            bool requireValid = false)
        {
            var node = graph.GetNode(container);
            if (!IsGpu(node.Definition.Kind)) throw new ArgumentException("Select a GPU Particle container.");
            if (requireValid) ParticleTopology.RejectUnsupported(node.Parameters);
            if (edits.Count > 4096 || edits.Any(e => e is null)) throw new ArgumentException("GPU plan exceeds 4096 edits or contains a null edit.");
            var state = GpuKernelGroups.WithPins(GpuParticleEditorService.ReadState(node), node.ChildGraph);
            // Deep-copy before staging: failed plans never mutate the existing workspace.
            state = JsonSerializer.Deserialize<GpuEditorState>(JsonSerializer.Serialize(state, Json), Json)!;
            var child = node.ChildGraph;
            foreach (var edit in edits)
            {
                if (edit.Action != "group-add") { state = Stage(state, edit); continue; }
                (state, child) = GpuKernelGroups.Add(graph, node, state, child!, edit);
            }
            if (IsFluid3D(node.Definition.Kind) != state.Fluid3D is not null ||
                (IsFluid(node.Definition.Kind) && !IsFluid3D(node.Definition.Kind)) != state.Fluid2D is not null)
                throw new ArgumentException(IsFluid3D(node.Definition.Kind) ? "A Fluid 3D node always simulates a 3D fluid."
                    : IsFluid(node.Definition.Kind) ? "A Fluid 2D node always simulates a fluid."
                    : "Add a Fluid 2D or Fluid 3D node to simulate a fluid; GPU Particles read it as a field.");
            var value = JsonSerializer.SerializeToElement(state, Json);
            if (!IsStateValue(value)) throw new ArgumentException("GPU state exceeds authoring limits.");
            if (requireValid && Diagnostics(state, child) is { Count: > 0 } errors) throw new GpuValidationException(errors);
            if (ParticleEmission.Stage(node.ChildGraph) is { ChildGraph: { } emission } stage &&
                edits.Any(e => e.Action is "spawn-rate" or "initial-burst"))
            {
                var defaultGraph = ParticleEmission.TryStaticDefaults(node.ChildGraph, out _, out _);
                var rateId = defaultGraph ? emission.Nodes.Single(n => n.Kind.Value == "EmitterRate").Id : ParticleEmission.DerivedId(node.Id, "rate");
                var burstId = defaultGraph ? emission.Nodes.Single(n => n.Kind.Value == "EmissionBurst").Id : ParticleEmission.DerivedId(node.Id, "initial");
                if (edits.Any(e => e.Action == "spawn-rate") && !emission.Nodes.Any(n => n.Id == rateId) ||
                    edits.Any(e => e.Action == "initial-burst") && !emission.Nodes.Any(n => n.Id == burstId))
                    throw new InvalidOperationException("The default emission module was removed. Edit the Emission graph directly.");
                var updated = stage with { ChildGraph = emission with { Nodes = emission.Nodes.Select(n =>
                {
                    var parameter = n.Id == rateId && edits.Any(e => e.Action == "spawn-rate") ? "rate" :
                        n.Id == burstId && edits.Any(e => e.Action == "initial-burst") ? "value" : null;
                    if (parameter is null) return n;
                    var number = parameter == "rate" ? state.Program.SpawnRate ?? 0 : state.Program.InitialBurst ?? 0;
                    return n with { Parameters = [.. n.Parameters?.Where(p => p.Id != parameter) ?? [],
                        new(parameter, "float", JsonSerializer.SerializeToElement(number))] };
                }).ToArray() } };
                graph.SetGpuStateAndEmission(node, value, child! with
                    { Nodes = child.Nodes.Select(n => n.Id == stage.Id ? updated : n).ToArray() });
            }
            else if (!ReferenceEquals(child, node.ChildGraph)) graph.SetGpuStateAndEmission(node, value, child!);
            else graph.SetParameter(node, ParameterId, value);
            return state;
        }
    }

    private static GraphNodeViewModel CreateLocalFieldProvider(GraphWorkspaceViewModel graph, GraphNodeKind kind, double x, double y)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("Fluid node coordinates must be finite.");
        if (graph.IsLocalFieldLayer) return graph.CreateNode(kind, x, y);
        var document = graph.Document;
        var scope = LocalFieldScopes.ScopeOfPath(document.LocalFieldScopeTree(), graph.GraphPath);
        if (!document.EnterLocalFieldGraph(scope.GraphPath))
            throw new InvalidOperationException("A fluid belongs in a Local Field graph; this scope's Local Field graph could not be opened.");
        return document.CreateNode(kind, x, y);
    }
}
