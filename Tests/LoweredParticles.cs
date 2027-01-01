using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// The node with a GPU program that RunsOnLowering makes of a Particle card on the GPU. No author has one: tests put it into a document themselves, to play a
/// program that they write, without the graphs it would come from.
/// </summary>
internal static class LoweredParticles
{
    extension(GpuParticleEditorService)
    {
        public static GraphNodeViewModel Create(GraphWorkspaceViewModel graph, double x = 80, double y = 80) => graph.CreateNode(GpuParticleEditorService.Kind, x, y);

        /// <summary>Writes the state of such a node, as one Undo step.</summary>
        public static GpuEditorState Change(GraphWorkspaceViewModel graph, Guid particle, Func<GpuEditorState, GpuEditorState> change)
        {
            var state = change(GpuParticleEditorService.ReadState(graph.GetNode(particle)));
            var value = JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json);
            if (!GpuParticleEditorService.IsStateValue(value)) throw new ArgumentException("This is no state of a GPU program.");
            graph.SetParameter(graph.GetNode(particle), GpuParticleEditorService.ParameterId, value);
            return state;
        }

        public static GpuEditorState ChangeProgram(GraphWorkspaceViewModel graph, Guid particle, Func<GpuProgram, GpuProgram> change) =>
            GpuParticleEditorService.Change(graph, particle, state => state with { Program = change(state.Program) });
    }

    /// <summary>The program with this kernel in the place of the one of the same name.</summary>
    public static GpuProgram With(this GpuProgram program, KernelGraph kernel) => program with { Kernels = [.. program.Kernels.Select(item => item.Id == kernel.Id ? kernel : item)] };

    /// <summary>The program with a kernel made of text.</summary>
    public static GpuProgram WithText(this GpuProgram program, string kernel, string text) => program.With(GpuDsl.Compile(text, kernel,
        program.Kernels.Single(item => item.Id == kernel).Stage, options: new() { AttributeDeclarations = program.Attributes }));

    /// <summary>The program with more nodes and writes in a kernel; a write of an attribute takes the place of the one before.</summary>
    public static GpuProgram WithNodes(this GpuProgram program, string kernel, IEnumerable<GpuNode> nodes, params AttributeWrite[] writes)
    {
        var old = program.Kernels.Single(item => item.Id == kernel);
        return program.With(old with { Nodes = [.. old.Nodes, .. nodes], Writes = [.. old.Writes.Where(write => writes.All(item => item.Attribute != write.Attribute)), .. writes] });
    }
}
