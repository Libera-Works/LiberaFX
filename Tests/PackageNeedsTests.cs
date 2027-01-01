using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §6): libera_package_read_needs, which the importers of the engines ask. It reads the package; the
// editor reads the graph. For every sample both say the same.
internal static class PackageNeedsTests
{
    private static readonly string[] Bits = ["gpuParticles", "fluids", "movingTextures", "depthFade", "decals", "postProcess", "renderTargets", "sceneDepth"];

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadNeeds(byte[] bytes, ulong count, byte[]? renderer, out uint needs);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Package needs: " + message);
    }

    public static void Run()
    {
        var read = Marshal.GetDelegateForFunctionPointer<ReadNeeds>(NativeLibrary.GetExport(NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath()), "libera_package_read_needs"));
        string Needs(byte[] package, string? renderer)
        {
            Require(read(package, (ulong)package.Length, renderer is null ? null : Encoding.UTF8.GetBytes(renderer + "\0"), out var needs) == 0, "a package is not read.");
            return string.Join(", ", Bits.Where((_, index) => (needs >> index & 1) != 0));
        }

        var seen = new HashSet<string>(StringComparer.Ordinal);
        var wrong = new List<string>();
        foreach (var name in BundledSamples.Names)
        {
            var graph = BundledSamples.Open(name);
            var wanted = NeedsOf(graph);
            seen.UnionWith(wanted);
            var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            var expected = string.Join(", ", Bits.Where(wanted.Contains));
            if (Needs(package, null) is var found && found != expected) wrong.Add($"{name}: the package says '{found}', the editor '{expected}'");
        }
        Require(wrong.Count == 0, string.Join("\n", wrong));
        Require(seen.SetEquals(Bits), $"no sample needs {string.Join(", ", Bits.Except(seen))}.");

        // What is off at a renderer's Feature Level is not needed there.
        var before = TargetRenderers.Current;
        try
        {
            TargetRenderers.Current = [new("Unity/builtin", 1), new("Unity/urp", 3)];
            foreach (var (name, need) in new[] { ("GpuCurl100k", "gpuParticles"), ("Fluid3DFire", "fluids") })
            {
                var graph = BundledSamples.Open(name);
                foreach (var node in DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Select(place => place.Row.Node).Where(node => GraphNodeDefinition.Find(node.Kind)?.Needs.Contains(need) == true || need == "gpuParticles" && RunsOnSetting.IsOnGpu(node)).Reverse().ToArray())   // the cards before their particle
                    graph = DrawLevelsEdits.SetFeatureLevelOn(graph, node.Id, 1, false);
                var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph).For("Unity"));
                Require(!Needs(package, "builtin").Contains(need, StringComparison.Ordinal), $"{name}: {need} is off at Feature Level 1 and counts.");
                Require(Needs(package, "urp").Contains(need, StringComparison.Ordinal) && Needs(package, null).Contains(need, StringComparison.Ordinal), $"{name}: {need} is on at Feature Level 3 and does not count.");
            }

            // CPU particles that collide with the Scene Depth: off with Stop and with Hide, and a second one beside them that stays on.
            foreach (var stop in new[] { true, false })
                foreach (var second in new[] { false, true })
                {
                    var graph = CollideFixtures.SceneDepth();
                    var sparks = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
                    if (second)
                    {
                        var other = GroupCompilationResolver.Clone(graph, Guid.NewGuid(), out _);
                        graph = graph with
                        {
                            Nodes = [.. graph.Nodes, .. other.Nodes.Select(node => node with { Name = node.Name + " that stay" })],
                            Connections = [.. graph.Connections, .. other.Connections]
                        };
                    }
                    graph = DrawLevelsEdits.SetFeatureLevelOn(DrawLevelsEdits.SetStop(graph, sparks.Id, stop), sparks.Id, 1, false);
                    var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph).For("Unity"));
                    var text = $"Scene Depth of CPU particles that are off with {(stop ? "Stop" : "Hide")}{(second ? ", beside some that are on" : "")}";
                    Require(Needs(package, "builtin").Contains("sceneDepth", StringComparison.Ordinal) == second, $"{text}: {(second ? "does not count" : "counts")} at Feature Level 1.");
                    Require(Needs(package, "urp").Contains("sceneDepth", StringComparison.Ordinal), $"{text}: does not count at Feature Level 3.");
                }
        }
        finally { TargetRenderers.Current = before; }

        Require(read([1, 2, 3], 3, null, out var none) != 0 && none == 0, "three bytes are not a package.");
        Console.WriteLine("Package needs tests passed.");
    }

    /// <summary>A sample that needs this and nothing else of what a quality level of an engine can lack ("": nothing).</summary>
    internal static GraphSnapshot SampleWith(string need)
    {
        var graph = BundledSamples.Open(need switch
        {
            "depthFade" => "FieldVortexPuff", "decals" => "GpuDecalLights", "postProcess" => "HitFlash", "renderTargets" => "CpuWaterMagic", _ => "CpuRadial"
        });
        var needs = string.Join(',', NeedsOf(graph).Intersect(["depthFade", "decals", "postProcess", "renderTargets"]));
        return needs == need ? graph : throw new InvalidOperationException($"The sample for '{need}' needs '{needs}': take another one.");
    }

    private static HashSet<string> NeedsOf(GraphSnapshot graph)
    {
        var wanted = new HashSet<string>(StringComparer.Ordinal);
        Collect(graph, RendererNeedsScope.Of(graph), wanted);
        // A renderer of models on a slot needs the slot too; Core has one bit for both.
        if (wanted.Contains("renderTargetModels")) wanted.Add("renderTargets");
        wanted.IntersectWith(Bits);
        return wanted;
    }

    private static void Collect(GraphSnapshot graph, RendererNeedsScope scope, HashSet<string> wanted)
    {
        foreach (var node in graph.Nodes)
        {
            if (GraphNodeDefinition.Find(node.Kind)?.TypeName == "ProceduralTexture") TextureMotion.Check(node);   // the open editor asks this on its own
            wanted.UnionWith(RendererNeeds.Of(node, graph, scope));
            if (node.ChildGraph is { } child) Collect(child, scope.Enter(node, graph), wanted);
        }
    }
}
