using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #399 spray and foam (docs/design/fluid-spray.md): Event Points of a Fluid 3D's water, from the card to the package that Core loads, and
// the graphs that are refused. The points themselves: Core/tests/Gpu/Fluid3DEventsTests.cpp and the engines' checks.
internal static class FluidSprayTests
{
    public static void Run()
    {
        var graph = TestGraphs.FluidSpray();
        var table = PointSetTable.Extract(graph);
        var index = table.IndexOf(TestGraphs.FluidSprayPoints);
        Require(index >= 0 && table.Sets[index] is { Events: PointSetTable.SprayEvents, CpuRead: false, Spray: { Amount: 5000, FromSpeed: 1.25 } },
            "The card gives spray of the water, and nothing on the CPU reads it.");

        var package = SpawnableGroupPackage.Compile(graph);
        var programs = JsonNode.Parse(package.RootGpuPrograms)!;
        var water = programs["fluid3DPrograms"]![0]!;
        var events = water["surfaceEvents"]!.AsArray().Single()!;
        Require((int)events["set"]! == index && (int)events["points"]! == 8 * 8 * 8 && (double)events["amount"]! == 5000 && (double)events["fromSpeed"]! == 1.25,
            "The water publishes one point for each block: " + events);
        Require(programs.ToJsonString().Contains($"\"eventSpawn\":{{\"set\":{index},\"perEvent\":2}}", StringComparison.Ordinal), "Two drops for each point.");
        Require(events["foam"] is null, "Spray writes no key for foam: " + events);
        // The foam of the same water: the same point and the same reader, and one key more.
        var foam = TestGraphs.FluidSpray(foam: true);
        Require(PointSetTable.Extract(foam).Sets[index] is { Events: PointSetTable.SprayEvents, Spray: { Foam: true, FromSpeed: .3 } }, "The card gives foam of the water.");
        var foamPackage = SpawnableGroupPackage.Compile(foam);
        var made = JsonNode.Parse(foamPackage.RootGpuPrograms)!["fluid3DPrograms"]![0]!["surfaceEvents"]!.AsArray().Single()!;
        Require((bool?)made["foam"] == true && (double)made["fromSpeed"]! == .3, "The package says foam: " + made);
        Require(Load(SpawnableGroupPackageBinary.Serialize(foamPackage)).Length == 0, "Foam needs no message.");
        Expect(() => Compile(Card(foam, "system", "")), "whose foam");
        // Every engine makes it, so Core has nothing to say.
        Require(Load(SpawnableGroupPackageBinary.Serialize(package)).Length == 0, "Spray needs no message.");

        Require(GpuPointSetSources.ScopeWaters(graph).Single().Name == TestGraphs.FluidSprayWater, "The card finds the water in the Local Field graph.");
        // A water that nothing reads costs nothing and gives the package of before.
        var alone = graph with { Nodes = [GraphLayers.LocalField(graph)!] };
        Require(Load(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(alone))).Length == 0, "Without a reader there is nothing to say.");
        Require(JsonNode.Parse(SpawnableGroupPackage.Compile(alone).RootGpuPrograms)!["fluid3DPrograms"]![0]!["surfaceEvents"] is null, "No reader, no surface events.");

        // The effect for looking at it: drops that fall and end in the water, which they read as a field.
        Require(Load(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(TestGraphs.FluidSprayLook()))).Length == 0, "The look effect compiles, and Core loads it.");

        // Core refuses numbers that do not belong to this water.
        Refuse(package, node => node["points"] = 511, "one point for each block");
        Refuse(package, node => node["fromSpeed"] = 0, "within their limits");
        Refuse(package, node => node["set"] = 64, "needs a set below 64");
        Refuse(package, node => node["set"] = index + 1, "no GPU program of the scope publishes");

        // The compiler says what is wrong with the card.
        Expect(() => Compile(Card(graph, "system", "")), "choose the Fluid 3D");
        Expect(() => Compile(Card(graph, "system", "Drops")), "not a Fluid 3D with water");
        Expect(() => Compile(Card(graph, "amount", -1d)), "Amount");
        Expect(() => Compile(Card(graph, "fromSpeed", 0d)), "From speed");
        var smoke = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind != GraphLayers.LocalFieldKind ? node : node with { ChildGraph = node.ChildGraph! with { Nodes =
                node.ChildGraph.Nodes.Select(water => With(water, GpuParticleEditorService.ParameterId, "gpuState",
                    new GpuEditorState { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke, 32) })).ToArray() } }).ToArray()
        };
        Expect(() => Compile(smoke), "not a Fluid 3D with water");
        var tagged = graph with { Nodes = graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
        {
            ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(item => item.Kind.Value != PointSetTable.OutputKind ? item
                : item with { Parameters = TestGraphs.WritingToWorldField(item.Parameters, ["Libera.Spray"]) }).ToArray() }
        }).ToArray() };
        Expect(() => Compile(tagged), "only GPU particles can read it");
        Console.WriteLine("Fluid spray and foam: card, package, Core load, Local Field and the refused graphs passed.");
    }

    public static void WriteFixture(string directory)
    {
        foreach (var (name, graph) in new[]
        {
            ("fluid-spray", TestGraphs.FluidSpray()), ("fluid-spray-still", TestGraphs.FluidSpray(pour: false)),
            ("fluid-spray-foam", TestGraphs.FluidSpray(foam: true)), ("fluid-spray-foam-still", TestGraphs.FluidSpray(pour: false, foam: true)),
            ("fluid-spray-full", TestGraphs.FluidSpray(capacity: 1)), // no room for the second drop of a point: the statistics say so
            ("fluid-spray-stop", OffOnLow(TestGraphs.FluidSpray()))
        })
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            File.WriteAllLines(Path.Combine(directory, name + ".nodes.txt"),
                graph.Nodes.Where(node => node.Name == TestGraphs.FluidSprayDrops).Select(node => $"{node.Name} {node.Id:D}"));
        }
    }

    // The water is off on Low, and its drops are not.
    private static GraphSnapshot OffOnLow(GraphSnapshot graph) => DrawLevelsEdits.SetTierOn(graph,
        DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Single(place => place.Row.Kind == DrawLevelsRowKind.Fluid).Row.Node.Id, 0, false);

    private static void Compile(GraphSnapshot graph) => SpawnableGroupPackage.Compile(graph);

    private static GraphSnapshot Card(GraphSnapshot graph, string id, object value) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(item => item.Kind.Value == PointSetTable.EventsKind ? With(item, id, value is string ? "string" : "float", value) : item).ToArray()
            }
        }).ToArray()
    };

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, string type, object value) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != id),
            new(id, type, value is GpuEditorState ? JsonSerializer.SerializeToElement(value, GpuParticleEditorService.Json) : JsonSerializer.SerializeToElement(value))]
    };

    private static T Export<T>(string name) where T : Delegate =>
        Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath()), name));

    // What the host tells the engine's log after the load.
    internal static string Load(byte[] bytes)
    {
        var result = Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host);
        Require(result == 0, $"Core loads the effect: {result}.");
        var text = new byte[4096];
        result = Export<Message>("libera_spawnable_host_point_set_message")(host, text, (uint)text.Length, out var written);
        Require(result == 0, $"The host gives its message: {result}.");
        Export<Release>("libera_spawnable_host_release")(host);
        return System.Text.Encoding.UTF8.GetString(text, 0, (int)written);
    }

    private static void Refuse(SpawnableGroupPackage package, Action<JsonNode> change, string reason)
    {
        var programs = JsonNode.Parse(package.RootGpuPrograms)!;
        change(programs["fluid3DPrograms"]![0]!["surfaceEvents"]![0]!);
        var bytes = System.Text.Encoding.UTF8.GetBytes(programs.ToJsonString());
        var block = SpawnableGroupPackageBinary.GpuBlock(package.RootGpuContainers, bytes);
        var message = new byte[512];
        var render = SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration);
        var result = Export<Read>("libera_gpu_payload_read")(block, (ulong)block.Length, render, (ulong)render.Length, 0, out _, message, (ulong)message.Length);
        var text = System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0');
        Require(result != 0 && text.Contains(reason, StringComparison.Ordinal), $"Core refuses it with '{reason}': {result} {text}");
    }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Expected a compile error containing: " + message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Message(ulong host, byte[] text, uint capacity, out uint written);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Read(byte[] gpu, ulong gpuBytes,
        byte[] render, ulong renderBytes, uint featureLevel, out nint payload, byte[] message, ulong messageCapacity);
}
