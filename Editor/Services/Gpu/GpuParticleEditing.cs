using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Services.Gpu.GpuParticleEditorService;

namespace LiberaFx.Services.Gpu;

/// <summary>What <see cref="GpuParticleEditorService"/> does with an open graph, which only the editor has: it reads the state of its cards and adds fluids.
/// Callers write <c>GpuParticleEditorService.ReadState(...)</c>, as for the rest of it.</summary>
public static class GpuParticleEditing
{
    extension(GpuParticleEditorService)
    {
        public static GpuEditorState ReadState(GraphNodeViewModel node) => IsGpu(node.Definition.Kind)
            ? GpuParticleEditorService.ReadState(node.Parameters, node.Id, node.Definition.Kind) : throw new ArgumentException("Node is not a GPU Particle.");

        public static IReadOnlyList<NodeParameterSnapshot> InitialParameters(Guid id, GraphNodeKind? kind = null)
        {
            return [new(ParameterId, "gpuState", JsonSerializer.SerializeToElement(InitialState(id, kind ?? Kind), Json))];
        }

        public static GpuProgram ReadProgram(GraphNodeViewModel node) => GpuParticleEditorService.ReadState(node).Program;

        /// <summary>Adds a Fluid 2D to the Local Field graph of the scope <paramref name="graph"/> shows (#183). Outside a Local
        /// Field graph the document opens that scope's Local Field graph first (adding it when the scope has none) and the node
        /// is created there: the returned node belongs to <c>graph.Document</c>.</summary>
        public static GraphNodeViewModel CreateFluid(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
            CreateLocalFieldProvider(graph, FluidKind, x, y);

        /// <summary>Adds a Fluid 3D the same way as <see cref="CreateFluid"/>.</summary>
        public static GraphNodeViewModel CreateFluid3D(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
            CreateLocalFieldProvider(graph, Fluid3DKind, x, y);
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
