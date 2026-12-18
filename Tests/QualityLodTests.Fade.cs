using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #249 LOD transition window (docs/design/quality-lod.md §8.2): the LOD Fade node lowers to one host-sampled Float4
// (CPU) or render uniform 25 (GPU), a graph without it samples nothing, the effect's transition reaches the package,
// and (native) the evaluator reads what the engine sets.
public static partial class QualityLodTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FadeGraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FadeGraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FadeGraphSet(IntPtr graph, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FadeGraphReads(IntPtr graph, out byte reads);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FadeGraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);

    /// <summary>A renderer whose sprite size is (LOD Fade's port, the same).</summary>
    internal static GraphNodeSnapshot FadeRenderer(GraphNodeKind? rendererKind = null, string port = "fade")
    {
        var kind = rendererKind ?? GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpriteDraw").Kind;
        var definition = GraphNodeDefinition.Find(kind)!;
        var graph = RenderGraphSchema.CreateDefault(kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        GraphNodeSnapshot Node(string typeName)
        {
            var node = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == typeName);
            return new GraphNodeSnapshot(Guid.NewGuid(), node.Kind, node.Name, 0, 0, node.PortType, node.PortCategory);
        }
        var fade = Node(RenderGraphSchema.LodFadeKind);
        var vector = Node("ScalarToVector2");
        var child = graph with
        {
            Nodes = [.. graph.Nodes, fade, vector],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                new(fade.Id, vector.Id, "a", port), new(vector.Id, output.Id, "size", null)]
        };
        return new GraphNodeSnapshot(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    private static void Fade()
    {
        var cpu = RenderGraphCompilation.Compile(FadeRenderer());
        Require(cpu.Inputs.Count(item => item.Source == RenderGraphInputSource.LodFade && item.Width == 4 && item.Index == 0) == 1,
            "LOD Fade samples one Float4.");
        var both = RenderGraphCompilation.Compile(FadeRenderer(port: "direction"));
        Require(both.Inputs.Count(item => item.Source == RenderGraphInputSource.LodFade) == 1, "Direction reads the same Float4.");
        var plain = RenderGraphCompilation.Compile(ScalabilityTests.ScalableRenderer(
            GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpriteDraw").Kind));
        Require(plain.Inputs.All(item => item.Source != RenderGraphInputSource.LodFade),
            "A Render Graph without LOD Fade samples none (it switches at once).");
        var gpu = GpuRenderGraph.Compile(FadeRenderer(GpuRenderGraph.SpriteRendererKind), new GpuEditorState());
        Require(LiberaFx.Converter.Gpu.GpuPacketReader.Instructions(Convert.FromBase64String(gpu.Base64)).Count(instruction =>
                instruction.Opcode == LiberaFx.Converter.Gpu.GpuInstructionOpcode.ReadUniform &&
                instruction.Aux == (uint)LiberaFx.Converter.Gpu.GpuUniformSlot.LodFade) == 1,
            "A GPU Render Graph reads LOD Fade from render uniform 25.");

        // The effect's transition: stored, validated, and in the package only when not the default.
        QualityLevels.Presets = [];
        var c = Particle("C", "[false,false,[0],true,true]");
        var graph = new GraphSnapshot([c], [])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(null, [20, 60]))
        };
        Require(!Render(graph).GetProperty(DrawLevelsLowering.Property).TryGetProperty("transition", out _),
            "The default transition (0.5 s) is not written.");
        var quick = DrawLevelsEdits.SetTransition(graph, 0.25);
        Require(quick.LodLevels!.Transition == 0.25 &&
            Render(quick).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 0.25,
            "A changed transition reaches the package.");
        Require(DrawLevels.ParseScope(DrawLevels.SerializeScope(quick.LodLevels))!.Transition == 0.25 &&
            DrawLevels.ParseScope("{\"hysteresis\":0.1,\"tiers\":[{\"bands\":[]},{\"bands\":[]},{\"bands\":[20]},{\"bands\":[]},{\"bands\":[]}]}")!
                .Transition is null,
            "The transition round-trips; a file without one uses the project's value.");
        Rejected(() => DrawLevelsEdits.SetTransition(graph, 11), "transition", "A transition over 10 s");

        // The project's window: effects without their own use it; an effect's own value overrides it.
        var saved = QualityLevels.CurrentTransition;
        try
        {
            QualityLevels.CurrentTransition = 2;
            Require(Render(graph).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 2,
                "An effect without its own transition uses the project's.");
            Require(Render(quick).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 0.25,
                "An effect's own transition overrides the project's.");
            Require(DrawLevelsEdits.SetTransition(quick, null).LodLevels is not { Transition: not null },
                "Clearing the effect's transition goes back to the project's.");
        }
        finally { QualityLevels.CurrentTransition = saved; }
        var file = Path.Combine(Path.GetTempPath(), $"libera-lod-transition-{Guid.NewGuid():N}.lfxsettings");
        try
        {
            ProjectSettingsFile.Save(file, ProjectSettings.Empty with { LodTransition = 1.5 });
            Require(ProjectSettingsFile.Load(file).EffectiveLodTransition == 1.5 &&
                ProjectSettings.Empty.EffectiveLodTransition == DrawLevels.DefaultTransition,
                "The project file keeps the LOD transition; unset reads 0.5.");
            Rejected(() => ProjectSettingsFile.Save(file, ProjectSettings.Empty with { LodTransition = 12 }), "transition",
                "A project transition over 10 s");
        }
        finally { File.Delete(file); }
    }

    private static void NativeFade()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<FadeGraphCreate>("libera_render_graph_create");
            var destroy = Export<FadeGraphDestroy>("libera_render_graph_destroy");
            var set = Export<FadeGraphSet>("libera_render_graph_set_lod_fade");
            var reads = Export<FadeGraphReads>("libera_render_graph_reads_lod_fade");
            var evaluate = Export<FadeGraphEvaluate>("libera_render_graph_evaluate");
            foreach (var (port, lane, expectedDefault) in new[] { ("fade", 0, 1.0), ("progress", 1, 1.0), ("direction", 2, 0.0) })
            {
                var compiled = RenderGraphCompilation.Compile(FadeRenderer(port: port));
                var size = compiled.Outputs.Single(output => output.Id == "size").Offset;
                Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The LOD Fade Render Graph loads.");
                try
                {
                    Require(reads(graph, out var flag) == 0 && flag == 1, "The program says it reads LOD Fade.");
                    var particle = new byte[160];
                    var output = new double[compiled.Stride];
                    double Size() => evaluate(graph, particle, 1, IntPtr.Zero, 0, output) == 0 ? output[size]
                        : throw new InvalidOperationException("Render Graph evaluation failed.");
                    Require(Size() == expectedDefault, $"Before the engine sets it, {port} reads {expectedDefault} (fully shown).");
                    var values = new[] { 0.25, 0.75, -1.0, 0 };
                    Require(set(graph, values) == 0 && Size() == values[lane], $"{port} reads what the engine set.");
                    Require(set(graph, [2, 0, 0, 0]) != 0 && set(graph, [double.NaN, 0, 0, 0]) != 0, "Out-of-range LOD Fade is rejected.");
                }
                finally { destroy(graph); }
            }
            var plain = RenderGraphCompilation.Compile(ScalabilityTests.ScalableRenderer(
                GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "CpuParticleSpriteDraw").Kind));
            Require(create(plain.Binary, (ulong)plain.Binary.Length, out var other) == 0, "A plain Render Graph loads.");
            try { Require(reads(other, out var none) == 0 && none == 0, "A graph without LOD Fade says it does not read it."); }
            finally { destroy(other); }
        }
        finally { NativeLibrary.Free(library); }
    }
}
