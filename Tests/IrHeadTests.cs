using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>
/// The head of a program (docs/design/foundation-2.md, P3): it follows the instructions that are there, and for the Render Graphs of all samples the CPU's program, the GPU's
/// packet and the graph say the same of the camera.
/// </summary>
internal static class IrHeadTests
{
    public static void Run()
    {
        FollowsThePasses();
        RecordHasWhatIsRead();
        TargetsAgree();
    }

    private static GpuNode Node(string id, GpuOp op, GpuType type, params string[] inputs) => new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] };

    // Of three reads one is unread and two are the same.
    private static void FollowsThePasses()
    {
        var kernel = new KernelGraph
        {
            Id = "update", Stage = KernelStage.Update,
            Nodes = [Node("age", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "Age" }, Node("again", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "Age" },
                Node("unread", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "Rotation" }, Node("time", GpuOp.ReadUniform, GpuType.Float) with { Uniform = "time" },
                Node("sum", GpuOp.Add, GpuType.Float, "age", "again"), Node("all", GpuOp.Add, GpuType.Float, "sum", "time")],
            Writes = [new AttributeWrite("write", "Lifetime", "all")]
        };
        var before = GpuIr.Head(kernel);
        Require(before.Names(IrUseKind.ReadsAttribute).SequenceEqual(["Age", "Rotation"]), "before the passes the head names every read.");
        var compiled = new CompiledRegisterKernel(GpuIr.Lower(kernel), [], GpuParticleRecord.Fixed);
        Require(compiled.Head.Names(IrUseKind.ReadsAttribute).SequenceEqual(["Age"]) && compiled.Head.Names(IrUseKind.WritesAttribute).SequenceEqual(["Lifetime"]) &&
            compiled.Head.Names(IrUseKind.Uniform).SequenceEqual(["time"]) && !compiled.Remembers && compiled.AdvanceDefaultAge,
            "after them it names what an instruction still reads: " + string.Join(", ", compiled.Head.Uses));
    }

    // Uploaded CPU particles have the inputs that the packet reads, and only those.
    private static void RecordHasWhatIsRead()
    {
        var kernel = new KernelGraph
        {
            Id = "render", Stage = KernelStage.Render,
            Nodes = [Node("position", GpuOp.ReadAttribute, GpuType.Float3) with { Attribute = "Position" }, Node("read", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "CpuRead" },
                Node("unread", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "CpuUnread" }],
            Writes = [new AttributeWrite("place", GpuRenderKernel.OutputPrefix + "0", "position"), new AttributeWrite("number", GpuRenderKernel.OutputPrefix + "3", "read")]
        };
        var record = GpuRenderKernel.CompileUploaded(kernel, [new("CpuRead", GpuType.Float), new("CpuUnread", GpuType.Float)]).Record;
        Require(record.Named.Keys.SequenceEqual(["CpuRead"]), "the uploaded particle holds: " + string.Join(", ", record.Named.Keys));
    }

    private static void TargetsAgree()
    {
        var (graphs, reading, both, skipped) = (0, 0, 0, 0);
        var faults = new List<string>();
        var gate = new Lock();
        // Not on this thread, which is the user interface's: reading a project comes back to it.
        Task.Run(() => Parallel.ForEach(Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj", SearchOption.AllDirectories),
            new ParallelOptions { MaxDegreeOfParallelism = 6 }, path =>
        {
            using var stream = File.OpenRead(path);
            var project = ProjectDocumentReader.LoadAsync(stream, withHistory: false).GetAwaiter().GetResult();
            foreach (var renderer in Renderers(project.Graph))
            {
                RenderGraphCompilation.Result compiled;
                RenderGraphCompilation.LoweredGraph lowered;
                try { (lowered, compiled) = (RenderGraphCompilation.Lower(renderer), RenderGraphCompilation.Compile(renderer)); }
                // One that reads what only its particle gives it (an attribute by its name).
                catch (InvalidDataException) { lock (gate) skipped++; continue; }
                var (graph, cpu) = (ViewDependenceRules.Of(lowered.Inputs), ViewDependenceRules.Of(compiled.Results));
                var gpu = GpuRenderGraph.CompileCpuRenderer(renderer).Program?.Program.Results;
                var missing = compiled.Inputs.Select(input => input.Use).Where(use => !compiled.Head.Uses.Contains(use)).ToArray();
                lock (gate)
                {
                    graphs++;
                    if (graph != ViewDependence.None) reading++;
                    if (gpu is not null) both++;
                    if (graph != cpu) faults.Add($"{Path.GetFileName(path)}, {renderer.Name}: the graph reads {graph} of the camera, the CPU's program {cpu}");
                    if (gpu is not null && ViewDependenceRules.Of(gpu) != graph) faults.Add($"{Path.GetFileName(path)}, {renderer.Name}: the graph reads {graph} of the camera, the packet {ViewDependenceRules.Of(gpu)}");
                    if (missing.Length > 0) faults.Add($"{Path.GetFileName(path)}, {renderer.Name}: the head has no {string.Join(", ", missing)}");
                }
            }
        })).GetAwaiter().GetResult();
        Require(faults.Count == 0, $"{faults.Count} faults:\n  " + string.Join("\n  ", faults.Take(40)));
        Require(graphs > 100 && reading > 5 && both > 50, $"the samples have Render Graphs: {graphs}, {reading} read the camera, {both} on both targets, {skipped} skipped.");
        Console.WriteLine($"PASS heads of programs: {graphs} Render Graphs, {reading} read the camera, {both} on both targets, {skipped} only inside their effect");
    }

    private static IEnumerable<GraphNodeSnapshot> Renderers(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is not { } child ? []
        : GraphNodeDefinition.Find(node.Kind)?.RenderGraph is not null ? [node] : Renderers(child));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Heads of programs: " + message);
    }
}
