using System.Text;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter;

/// <summary>The Spawn or the Update of a GPU Particle, and Vela for it.</summary>
/// <param name="Name">Its stage and its scope.</param>
/// <param name="Node">The line of Carina of a node.</param>
public sealed record VelaProgram(string Name, CompiledRegisterKernel Kernel, GpuVela Vela, Func<IrNode, string> Node);

public static partial class PyxisText
{
    /// <summary>The programs of a file's GPU Particles as Vela (docs/design/foundation-2.md, P7). No package has them yet: the interpreter runs every effect.</summary>
    public static async Task<IReadOnlyList<VelaProgram>> VelaOfFileAsync(string path, string? engine = null)
    {
        var (graph, authored, target) = await ReadAsync(path, engine).ConfigureAwait(false);
        var lines = Lines(authored);
        var kernels = new List<CompiledRegisterKernel>();
        var before = GpuVela.Listener;
        GpuVela.Listener = kernels.Add;
        try { EnginePackageExport.CompileFor(graph, target); }
        finally { GpuVela.Listener = before; }
        // The kernels of one GPU Particle share its record. The same particle is written for several places of a package.
        return [.. kernels.Where(kernel => kernel.Stage != KernelStage.Render).GroupBy(kernel => kernel.Record)
            .DistinctBy(particle => string.Concat(particle.Select(kernel => kernel.KernelId + Convert.ToBase64String(kernel.SerializeLittleEndian()))))
            .SelectMany(particle => particle).Where(kernel => kernel.Encoded.Program.Instructions.Count > 0)
            .Select(kernel => new VelaProgram($"{kernel.Stage} {Known(kernel.KernelId, lines)}", kernel, new GpuVela(kernel), node => Find(node, lines)))];
    }

    /// <summary>Those programs for a reader.</summary>
    public static string Vela(IReadOnlyList<VelaProgram> programs) => string.Join('\n', programs.Select(program => new StringBuilder("GPU ").Append(program.Name)
        .Append(program.Vela.Missing.Count > 0 ? $": the interpreter runs it; Vela is not written yet for {string.Join(", ", program.Vela.Missing)}\n"
            : $": {program.Vela.Statements.Count} statements\n{program.Vela.Text(program.Node)}")));
}
