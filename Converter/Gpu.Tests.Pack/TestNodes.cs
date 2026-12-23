using System.Runtime.CompilerServices;
using LiberaFx.Nodes;

namespace Studio;

/// <summary>Leaves a trace of every run, so that a test can prove that none happened. The trace says what the pack shall do wrong.</summary>
internal static class Trace
{
    public const string Runs = "liberafx.test.pack.runs", Mistake = "liberafx.test.pack.mistake";
    /// <summary>A converter that a test starts gets it from its environment.</summary>
    public static string? Do => AppContext.GetData(Mistake) as string ?? Environment.GetEnvironmentVariable("LIBERAFX_TEST_PACK");

    [ModuleInitializer]
    internal static void Ran()
    {
        AppContext.SetData(Runs, (AppContext.GetData(Runs) as int? ?? 0) + 1);
        // For a test that starts another process.
        if (Environment.GetEnvironmentVariable("LIBERAFX_TEST_PACK_RAN") is { Length: > 0 } file) File.WriteAllText(file, "ran");
    }
}

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry)
    {
        if (Trace.Do == "register") throw new InvalidOperationException("the licence server does not answer");
        if (Trace.Do == "pulse") { registry.Lower(new Last(), "Pulse"); return; }
        registry.Lower(new Ripples(), Trace.Do == "foreign" ? ["Ripple", "Other"] : ["Ripple", "RippleSoft"]);
        if (Trace.Do != "missing") registry.Lower(new Last(), "Last");
    }

    /// <summary>What a formula cannot do: a loop, a particle attribute read once for all nodes, a constant looked at.</summary>
    private sealed class Ripples : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            if (Trace.Do == "nothing") return;
            var age = kernel.Attribute("Age");
            foreach (var node in nodes)
            {
                if (kernel.ConstantOf(node.Inputs[1]) is not { } count || count[0] is < 1 or > 8) throw new GpuNodeException(node, "Waves must be a number from 1 to 8.");
                if (Trace.Do == "type") { kernel.Replace(node, kernel.Constant(GpuType.Float2, 1, 2)); continue; }
                if (Trace.Do == "operator") kernel.Add("libera.nodes.gpu/ReadAttribute");
                if (Trace.Do == "itself") { kernel.Replace(node, new(node.Id, node.Type)); continue; }
                // Constant(0), as on the page: 0 is also a GpuType, and the call must not be ambiguous.
                var sum = kernel.Add("libera.nodes.gpu/Add", kernel.Constant(0), kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], age));
                for (var wave = 1; wave < count[0]; wave++)
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave * 2))));
                kernel.Replace(node, node.Operator.EndsWith("Soft", StringComparison.Ordinal) ? kernel.Add(node.Operator.Replace("RippleSoft", "Half"), sum) : sum);
            }
        }
    }

    /// <summary>Gives its input as it is, which may be another node of the same handler.</summary>
    private sealed class Last : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes) kernel.Replace(node, node.Inputs[0]);
        }
    }
}
