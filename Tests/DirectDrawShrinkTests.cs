using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// A Direct Draw whose Draw Matrix becomes singular (scale 0: a thing that shrinks away; one axis 0: a flattened one)
// goes on playing. Graph(): one Direct Draw per renderer and matrix; each scale falls from 1 to 0 in the first second
// and stays there. Here: the host and the Render Graphs of every renderer in Core. The engines play the same effect
// (direct-shrink.lfxp): Godot direct_shrink_smoke, Unreal and Unity beside their Direct Draw model checks.
internal static class DirectDrawShrinkTests
{
    private static readonly string[] Renderers =
        ["CpuParticleSpriteDraw", "CpuParticleModelDraw", "CpuParticleMetaballRenderer", DecalRenderer.TypeName, RibbonRendererSchema.CpuKindName];
    private static readonly (string Name, double[] Keep)[] Matrices = [("gone", [0, 0, 0]), ("flat", [1, 0, 1])];

    internal static GraphSnapshot Graph()
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        GraphNodeSnapshot Add(GraphNodeSnapshot node) { nodes.Add(node); return node; }
        void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string port) => edges.Add(new(source.Id, target.Id, port,
            GraphNodeDefinition.Find(source.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
        var age = Add(Node("EffectAge"));
        var left = Add(Node("Mad", ("b", "float", -1d), ("c", "float", 1d)));
        var scale = Add(Node("Saturate"));
        var scale3 = Add(Node("ScalarToVector3"));
        Wire(age, left, "a");
        Wire(left, scale, "a");
        Wire(scale, scale3, "a");
        var model = Add(Node("EngineModel", ("assetPath", "string", DirectDrawTests.Cube)));
        for (var matrix = 0; matrix < Matrices.Length; matrix++)
        {
            // Scale = max(keep, the falling value).
            var keep = Add(Node("FloatX3", ("value", "vector3", Matrices[matrix].Keep)));
            var size = Add(Node("MaxVector3"));
            Wire(keep, size, "a");
            Wire(scale3, size, "b");
            for (var index = 0; index < Renderers.Length; index++)
            {
                var place = Add(Node("Transform", ("position", "vector3", new double[] { index * 2 - 4, matrix * 2, 0 })));
                Wire(size, place, "scale");
                var kind = Renderers[index];
                string? modelPin = null;
                var child = kind switch
                {
                    "CpuParticleSpriteDraw" => CpuParticleSchema.CreateChild(DirectDrawSchema.Kind),
                    "CpuParticleModelDraw" => DirectDrawSchema.CreateModelChild(out modelPin, out _),
                    DecalRenderer.TypeName => DirectDrawSchema.CreateDecalChild(out _, out _),
                    _ => new GraphSnapshot([RenderGraphSchema.WithDefault(Node(kind))], [])
                };
                var draw = Add(Node(DirectDrawSchema.KindName) with { Name = $"{kind} {Matrices[matrix].Name}", ChildGraph = child });
                Wire(place, draw, "drawMatrix");
                if (modelPin is not null) Wire(model, draw, modelPin);
                if (kind == RibbonRendererSchema.CpuKindName)
                {
                    var points = Add(Node("RibbonPointList"));
                    Wire(points, draw, CpuParticleSchema.PortId(child.Nodes.Single().Id));
                }
            }
        }
        return new GraphSnapshot([.. nodes], [.. edges]) { AutoDestroyWhenIdle = false };
    }

    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var advance = Export<Advance>("libera_spawnable_host_advance");
            Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                for (var frame = 0; frame <= 90; ++frame)
                    Require(advance(host, frame / 30.0, frame == 0 ? 0 : 1 / 30.0) == 0, $"The effect goes on at {frame / 30.0:F2} s.");
            }
            finally { Check(Export<ReleaseHost>("libera_spawnable_host_release")(host)); }

            foreach (var kind in Renderers.Where(kind => kind != RibbonRendererSchema.CpuKindName)) // ribbons: RibbonTopologyDrawMatrixTests
                foreach (var (name, scale) in Matrices.Append(("turned", [0, 1, 1])).Select(item => (item.Item1, item.Item2)))
                    VerifyRenderGraph(kind, name, scale, Export<GraphCreate>("libera_render_graph_create"),
                        Export<GraphContext>("libera_render_graph_set_context"), Export<GraphEvaluate>("libera_render_graph_evaluate"),
                        Export<GraphDestroy>("libera_render_graph_destroy"));
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Direct Draw: a Draw Matrix of scale 0, or flat in one axis, plays on for every renderer.");
    }

    // The renderer's default Render Graph under a singular Draw Matrix at (1, 2, 3): it evaluates, every value is finite,
    // the item sits at the matrix's position, and a model keeps no size along an axis of scale 0.
    private static void VerifyRenderGraph(string kind, string name, double[] scale, GraphCreate create, GraphContext context,
        GraphEvaluate evaluate, GraphDestroy destroy)
    {
        var compiled = RenderGraphCompilation.Compile(RenderGraphSchema.WithDefault(Node(kind)));
        Check(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph));
        try
        {
            double[] matrix = [scale[0], 0, 0, 1, 0, scale[1], 0, 2, 0, 0, scale[2], 3, 0, 0, 0, 1];
            Require(context(graph, matrix, 1) == 0, $"{kind} {name}: the Render Graph takes the matrix.");
            var particle = new byte[160];
            BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
            var values = new double[compiled.Stride];
            Require(evaluate(graph, particle, 1, IntPtr.Zero, 0, values) == 0, $"{kind} {name}: the Render Graph evaluates.");
            Require(values.All(double.IsFinite), $"{kind} {name}: every output is finite.");
            int Slot(string id) => compiled.Outputs.Single(output => output.Id == id).Offset;
            for (var lane = 0; lane < 3; lane++)
                Require(values[Slot("position") + lane] == lane + 1, $"{kind} {name}: the item sits at the matrix's position.");
            if (kind != "CpuParticleModelDraw") return;
            string[] axes = ["xAxis", "yAxis", "zAxis"];
            for (var axis = 0; axis < 3; axis++)
            {
                var length = Math.Sqrt(Enumerable.Range(0, 3).Sum(lane => Math.Pow(values[Slot(axes[axis]) + lane], 2))) * values[Slot("scale") + axis];
                Require(Math.Abs(length - scale[axis]) < 1e-6, $"{kind} {name}: axis {axis} is {length} long, not {scale[axis]}.");
            }
        }
        finally { destroy(graph); }
    }

    private static GraphNodeSnapshot Node(string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : [.. parameters.Select(item =>
                new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseHost(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphContext(IntPtr graph, double[] drawMatrix, double drawScale);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);
}
