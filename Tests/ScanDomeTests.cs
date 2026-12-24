using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

/// <summary>#476 CpuScanDome: when it ends, with and without its two Input Properties, and that lines and joints move alike.</summary>
internal static class ScanDomeTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostFinish(ulong host, double seconds);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostProperty(ulong host, byte[] name, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);

    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.ScanDomeName);
        SameMovement(graph);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var play = new Play(library, graph);
            Require(Near(play.JointsGone(20), 7), "The dome is gone after 7 seconds.");
            Require(Near(play.JointsGone(20, at: 1, ParticleSamples.ScanDomeExtra, 3), 10), "Extra Seconds, set while it plays, keeps it longer.");
            Require(Near(play.JointsGone(20, at: 1, ParticleSamples.ScanDomeExtra, -9), 3), "A time that is over already begins the end at once.");
            Require(Near(play.JointsGone(20, at: 3, finish: true), 5), "Finish lets it go dark in 2 seconds.");
            Require(double.IsInfinity(play.JointsGone(60, at: 0, ParticleSamples.ScanDomeStay, 1)), "Stay Until Finished: it goes on.");
            // An hour: every joint is still there, though none lives longer than 2 seconds. Then the two ways to end it.
            Require(Near(play.JointsGone(3700, at: 3600, finish: true, stay: true, step: .25), 3602, .3), "After an hour Finish ends it in 2 seconds.");
            Require(Near(play.JointsGone(200, at: 100, ParticleSamples.ScanDomeStay, 0, stay: true), 102), "Stay Until Finished, turned off: it goes dark in 2 seconds.");
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Scan dome: 7 seconds, Extra Seconds, Stay Until Finished for an hour, Finish, and one movement for lines and joints.");
    }

    // A line leaves its joint when the two Render Graphs move a point differently: the blocks Opens and Sways hold the same nodes.
    private static void SameMovement(GraphSnapshot graph)
    {
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
        static string[] Moves(GraphSnapshot drawn)
        {
            var output = drawn.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
            string Of(Guid id, string? port)
            {
                var node = drawn.Nodes.Single(item => item.Id == id);
                return $"{node.Kind.Value}.{port}[{string.Join(",", (node.Parameters ?? []).OrderBy(item => item.Id, StringComparer.Ordinal).Select(item => item.Id + "=" + item.Value.GetRawText()))}](" +
                    string.Join(";", drawn.Connections.Where(edge => edge.TargetNodeId == id).OrderBy(edge => edge.TargetPortId, StringComparer.Ordinal).Select(edge => edge.TargetPortId + "<" + Of(edge.SourceNodeId, edge.SourcePortId))) + ")";
            }
            return [.. drawn.Connections.Where(edge => edge.TargetNodeId == output && edge.TargetPortId == "position").Select(edge => Of(edge.SourceNodeId, edge.SourcePortId))];
        }
        var moves = All(graph).Where(node => node.Kind == GraphNodeDefinition.All.Single(item => item.TypeName == RibbonRendererSchema.CpuKindName).Kind || node.Kind == GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind)
            .Select(node => Moves(node.ChildGraph!)).ToArray();
        Require(moves.Length == 2 && moves.All(move => move.Length == 1) && moves[0][0] == moves[1][0], "Lines and joints must take their place from the same nodes.");
    }

    private sealed class Play(nint library, GraphSnapshot graph)
    {
        private readonly byte[] _package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        private readonly byte[] _joints = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToByteArray(true);
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));

        /// <summary>The second at which no joint is left, or infinity. At <paramref name="at"/> seconds the game sets a property or calls Finish.</summary>
        public double JointsGone(double until, double at = -1, string? property = null, double value = 0, bool finish = false, bool stay = false, double step = 1 / 60d)
        {
            Check(Export<HostCreate>("libera_spawnable_host_create")(_package, (ulong)_package.Length, 16, 4 << 20, 256, 10000, out var host));
            void Set(string name, double to) => Check(Export<HostProperty>("libera_spawnable_host_set_game_property")(host, Encoding.UTF8.GetBytes(name + "\0"), [to], 1));
            try
            {
                var advance = Export<HostAdvance>("libera_spawnable_host_advance");
                var count = Export<HostCount>("libera_spawnable_host_scoped_cpu_particle_count");
                Check(advance(host, 0, 0)); // as the engines: Play runs the start step before the game can set anything
                if (stay) Set(ParticleSamples.ScanDomeStay, 1);
                var acted = at < 0;
                for (var frame = 1; frame * step <= until + 1e-9; ++frame)
                {
                    if (!acted && (frame - 1) * step >= at - 1e-9)
                    {
                        acted = true;
                        if (property is not null) Set(property, value);
                        if (finish) Check(Export<HostFinish>("libera_spawnable_host_finish")(host, -1));
                    }
                    Check(advance(host, frame * step, step));
                    if (count(host, new byte[16], 0, _joints, out var alive) != 0 || alive == 0) return frame * step;
                    Require(alive == 1014, $"All joints live until the end, not {alive}.");
                }
                return double.PositiveInfinity;
            }
            finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
        }
    }

    private static bool Near(double a, double b, double by = .05) => Math.Abs(a - b) <= by;
    private static void Check(int result) => Require(result == 0, $"The native library answered {result}.");
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException("Scan dome: " + message); }
}
