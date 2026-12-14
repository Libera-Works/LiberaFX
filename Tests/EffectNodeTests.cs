using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;

// #180 Effect node (docs/design/effect-node.md): another effect file played inside this one as a Spawnable Group copy.
// Covers the copy (Game I/O pins, Matrix, end when idle), the file link (update, remap, missing file, lock), cycle
// refusal, the package (one template per Effect node, header flag 4) and, natively, that a played effect ends by itself.
internal static class EffectNodeTests
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() } };

    public static void Run()
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!;
        var folder = Path.Combine(root, "effect-node-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try
        {
            Copy(folder);
            Console.WriteLine("  Copy ok");
            Link(folder);
            Console.WriteLine("  Link ok");
            Cycles(folder);
            Console.WriteLine("  Cycles ok");
            Package(folder);
            Console.WriteLine("  Package ok");
            Playback(folder);
            Console.WriteLine("  Playback ok");
        }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("Effect node passed.");
    }

    // A child effect with Game I/O: Size (Float in), Go (Signal in), Done (Signal out), Heat (Float out).
    private static GraphSnapshot Child(Guid assetId, bool withHeat = true)
    {
        var size = Node("InputProperty", "Size", new("e0000000-0000-0000-0000-000000000001"),
            ("name", "string", "Size"));
        var go = Node("InputSignal", "Go", new("e0000000-0000-0000-0000-000000000002"), ("name", "string", "Go"));
        var done = Node("OutputSignal", "Done", new("e0000000-0000-0000-0000-000000000003"), ("name", "string", "Done"));
        var heat = Node("OutputProperty", "Heat", new("e0000000-0000-0000-0000-000000000004"), ("name", "string", "Heat"));
        var nodes = new List<GraphNodeSnapshot> { size, go, done };
        var edges = new List<GraphConnectionSnapshot> { new(go.Id, done.Id, "signal", "then") };
        if (withHeat) { nodes.Add(heat); edges.Add(new(size.Id, heat.Id, "value", "value")); }
        return new GraphSnapshot(nodes, edges) { AssetId = assetId };
    }

    private static void Copy(string folder)
    {
        var path = Write(folder, "child.lfxproj", Child(Guid.NewGuid()));
        var effect = EffectNodeAssets.Load(path);
        var node = EffectNodeAssets.CreateNode(effect, Path.Combine(folder, "parent.lfxproj"), Guid.NewGuid(), 0, 0);
        var link = EffectNodeSchema.Read(node) ?? throw Fail("The node carries its link.");
        Require(link.Path == "child.lfxproj" && !link.Locked && link.Revision == effect.Revision, "The link is relative and unlocked.");
        var child = node.ChildGraph!;
        Require(child.EndWhenIdle && child.Nodes.All(item => !GameIoSchema.IsNode(item.Kind) || GameIoSchema.IsInstanceNode(item.Kind)),
            "Game I/O became Spawn I/O and the copy ends when idle.");
        var definition = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!, child);
        var inputs = definition.InputPorts!.Select(port => port.Name).ToArray();
        var outputs = definition.OutputPorts!.Select(port => port.Name).ToArray();
        Require(inputs.Contains("Matrix") && inputs.Contains("Size") && inputs.Contains("Go") && inputs.Contains("Spawn"),
            "Game inputs, Matrix and Spawn are pins: " + string.Join(", ", inputs));
        Require(outputs.Contains("Done") && outputs.Contains("Heat") && outputs.Any(name => name.StartsWith("Destroy", StringComparison.Ordinal)),
            "Game outputs and Destroy are pins: " + string.Join(", ", outputs));
        Require(child.Nodes.Single(item => item.Name == "Size").Kind.Value == "SpawnInputFloat" &&
                SpawnableGroupSchema.IsLive(child.Nodes.Single(item => item.Name == "Size")), "A Float input is a Live Spawn Input.");
        var again = EffectNodeAssets.CreateNode(effect, null, null, 0, 0, node.Id);
        Require(GraphSnapshot.ContentEquals(again.ChildGraph!, child), "The same file gives the same copy for the same node.");
        var layered = Child(Guid.NewGuid()) with
        {
            Nodes = [.. Child(Guid.NewGuid()).Nodes, new GraphNodeSnapshot(Guid.NewGuid(), GraphLayers.FieldKind, "Field", 0, 0,
                GraphNodeDefinition.Find(GraphLayers.FieldKind)!.PortType, GraphNodeDefinition.Find(GraphLayers.FieldKind)!.PortCategory, ChildGraph: new GraphSnapshot([Node("Float", "x", Guid.NewGuid())], []))]
        };
        Require(Throws(() => EffectNodeAssets.ToTemplate(layered, Guid.NewGuid(), "layered"), "Field"), "A Field graph is refused clearly.");
    }

    private static void Link(string folder)
    {
        var path = Write(folder, "linked.lfxproj", Child(Guid.NewGuid()));
        var parentPath = Path.Combine(folder, "parent.lfxproj");
        var node = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), parentPath, Guid.NewGuid(), 0, 0);
        var source = Node("Float", "One", Guid.NewGuid());
        var size = SpawnableGroupSchema.PortId(node.ChildGraph!.Nodes.Single(item => item.Name == "Size").Id);
        var heat = SpawnableGroupSchema.OutputPortId(node.ChildGraph!.Nodes.Single(item => item.Name == "Heat").Id);
        var sink = Node("OutputProperty", "Out", Guid.NewGuid(), ("name", "string", "Out"));
        var parent = new GraphSnapshot([source, node, sink],
            [new(source.Id, node.Id, size, null), new(node.Id, sink.Id, "value", heat)]);
        Require(EffectNodeAssets.Statuses(parent, parentPath).Single() is { UpdateAvailable: false, Missing: false }, "A fresh copy is current.");

        // The file changes (a new input): the unlocked node follows and keeps its wires.
        var changed = Child(Guid.NewGuid()) with { Nodes = [.. Child(Guid.NewGuid()).Nodes, Node("InputProperty", "Speed", Guid.NewGuid(), ("name", "string", "Speed"))] };
        Write(folder, "linked.lfxproj", changed);
        Require(EffectNodeAssets.Statuses(parent, parentPath).Single().UpdateAvailable, "A changed file offers an update.");
        var refreshed = EffectNodeAssets.Refresh(parent, parentPath, null, out var notes);
        var updated = refreshed.Nodes.Single(item => item.Id == node.Id);
        Require(notes.Count == 0 && updated.ChildGraph!.Nodes.Any(item => item.Name == "Speed"), "The copy follows the file.");
        Require(refreshed.Connections.Count(edge => edge.TargetPortId == size || edge.SourcePortId == heat) == 2,
            "Wires keep their pins across the update (ids derive from the node).");

        // A locked node keeps its copy; Update (only) takes the file.
        var locked = refreshed with { Nodes = refreshed.Nodes.Select(item => item.Id == node.Id
            ? EffectNodeSchema.WithLink(item, EffectNodeSchema.Read(item)! with { Locked = true }) : item).ToArray() };
        Write(folder, "linked.lfxproj", Child(Guid.NewGuid(), withHeat: false));
        Require(ReferenceEquals(EffectNodeAssets.Refresh(locked, parentPath, null, out _), locked), "A locked node keeps its copy.");
        var taken = EffectNodeAssets.Refresh(locked, parentPath, null, out var dropped, node.Id);
        Require(dropped.Single().Contains("'Heat'", StringComparison.Ordinal) && taken.Connections.Count == 1,
            "A pin the file no longer has drops its wires with a note.");

        // A missing file keeps the copy (and says so).
        File.Delete(path);
        Require(EffectNodeAssets.Statuses(taken, parentPath).Single().Missing, "A missing file is reported.");
        var kept = EffectNodeAssets.Refresh(taken with { Nodes = taken.Nodes.Select(item => item.Id == node.Id
            ? EffectNodeSchema.WithLink(item, EffectNodeSchema.Read(item)! with { Locked = false, Revision = "0" }) : item).ToArray() },
            parentPath, null, out var missing);
        Require(missing.Count == 1 && kept.Nodes.Single(item => item.Id == node.Id).ChildGraph is not null, "The saved copy plays.");
        // The converter's resolver takes the file when given the project path (and the copy without it).
        Require(new GroupCompilationResolver([]).Resolve(kept, parentPath) is not null, "The resolver resolves with a missing file.");
    }

    private static void Cycles(string folder)
    {
        var parentId = Guid.NewGuid();
        var parentPath = Path.Combine(folder, "self.lfxproj");
        Write(folder, "self.lfxproj", Child(parentId));
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(parentPath), parentPath, parentId, 0, 0), "itself"),
            "An effect cannot contain itself.");
        // b plays a; placing b into a would make a cycle (found by path and by asset id).
        var aPath = Write(folder, "a.lfxproj", Child(parentId));
        var bInner = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(aPath), Path.Combine(folder, "b.lfxproj"), null, 0, 0);
        var bPath = Write(folder, "b.lfxproj", new GraphSnapshot([bInner], []) { AssetId = Guid.NewGuid() });
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(bPath), aPath, parentId, 0, 0), "itself"),
            "A child that plays the parent is refused.");
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(bPath), Path.Combine(folder, "moved-a.lfxproj"), parentId, 0, 0), "itself"),
            "A moved parent is still found by its asset id.");
    }

    private static void Package(string folder)
    {
        var path = Write(folder, "pkg.lfxproj", Burst());
        var effect = EffectNodeAssets.Load(path);
        var start = Node("OnStart", "On Start", Guid.NewGuid());
        var first = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var second = EffectNodeAssets.CreateNode(effect, null, null, 0, 300);
        var sequence = Node("Sequence", "Both", Guid.NewGuid());
        var graph = new GraphSnapshot([start, sequence, first, second], [new(start.Id, sequence.Id, "signal", "then"),
            new(sequence.Id, first.Id, "spawn", SequenceSchema.OutputId(0)), new(sequence.Id, second.Id, "spawn", SequenceSchema.OutputId(1))]);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.Templates.Count(item => item.EndWhenIdle) == 2, "Each Effect node is one template that ends when idle: " +
            string.Join(", ", package.Templates.Select(item => $"{item.ContainerId}:{item.EndWhenIdle}")) + $" first={first.Id} copy={first.ChildGraph!.EndWhenIdle}");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require((BitConverter.ToUInt32(bytes, 20) & 4) != 0, "Effect templates set header flag 4.");
        Require(SpawnableGroupPackageBinary.Deserialize(bytes).Templates.All(item => item.EndWhenIdle), "The flag round-trips.");
        var plain = SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child
            ? node with { ChildGraph = child with { EndWhenIdle = false } } : node).ToArray() });
        var plainBytes = SpawnableGroupPackageBinary.Serialize(plain);
        Require((BitConverter.ToUInt32(plainBytes, 20) & 4) == 0 && plainBytes.Length == bytes.Length - 2,
            "Without Effect nodes the package has no end-when-idle block.");
    }

    private static void Playback(string folder)
    {
        var effect = EffectNodeAssets.Load(Write(folder, "play.lfxproj", Burst()));
        var start = Node("OnStart", "On Start", Guid.NewGuid());
        var node = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var graph = new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]);
        var ending = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var endless = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with
        {
            Nodes = graph.Nodes.Select(item => item.ChildGraph is { } child ? item with { ChildGraph = child with { EndWhenIdle = false } } : item).ToArray()
        }));
        using var native = new Native();
        var (startCount, endCount, finished) = native.Run(ending, 6.0);
        Require(startCount == 1 && endCount == 0 && finished, $"The played effect ends by itself and so does the parent ({startCount}, {endCount}, {finished}).");
        (startCount, endCount, finished) = native.Run(endless, 6.0);
        Require(startCount == 1 && endCount == 1 && !finished, $"Without the flag a Spawnable instance lives on ({startCount}, {endCount}, {finished}).");
    }

    // A short burst: one CPU system that emits 8 particles at start, each living 0.5 s.
    private static GraphSnapshot Burst()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "ReferenceHitImpact.lfxproj");
        return EffectNodeAssets.Load(path).Root;
    }

    private static GraphNodeSnapshot Node(string kind, string name, Guid id, params (string Id, string Type, string Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null
                : parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());
    }

    private static string Write(string folder, string name, GraphSnapshot graph)
    {
        var path = Path.Combine(folder, name);
        var stateId = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            Nodes = graph.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name, node.Kind.ToString(), node.X, node.Y,
                node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic, node.GroupOverrides)).ToList(),
            Connections = graph.Connections.Select(edge => new LiberaFxProjectConnection(edge.SourceNodeId, edge.TargetNodeId,
                edge.TargetPortId, edge.SourcePortId)).ToList(),
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle,
            ResourceIdentities = graph.ResourceIdentities,
            AssetId = graph.AssetId,
            History = new(stateId, stateId, Guid.NewGuid(), 1, [new(stateId, null, null, name, "Main", false, graph)])
        };
        File.WriteAllText(path, JsonSerializer.Serialize(document, Options));
        return path;
    }

    private static bool Throws(Action action, string text)
    {
        try { action(); return false; }
        catch (InvalidDataException exception) { return exception.Message.Contains(text, StringComparison.Ordinal); }
    }

    private static Exception Fail(string message) => new InvalidOperationException(message);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Plays the package at 60 fps for <paramref name="seconds"/>: the active instance count after the first
        /// frames and at the end, and whether the root finished.</summary>
        public (ulong Start, ulong End, bool Finished) Run(byte[] package, double seconds)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var active = Export<Active>("libera_spawnable_host_active_count");
            var finished = Export<Finished>("libera_spawnable_host_root_finished");
            Check(create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            try
            {
                Check(advance(host, 0, 0), "first advance");
                Check(advance(host, 1 / 60.0, 1 / 60.0), "second advance");
                Check(active(host, out var start), "active count");
                var frames = (int)(seconds * 60);
                for (var frame = 2; frame <= frames; frame++)
                {
                    var status = advance(host, frame / 60.0, 1 / 60.0);
                    Check(finished(host, out var done), "finished");
                    if (done != 0) break;
                    Check(status, $"advance {frame}");
                }
                Check(active(host, out var end), "active count");
                Check(finished(host, out var rootFinished), "finished");
                return (start, end, rootFinished != 0);
            }
            finally { Check(release(host), "release"); }
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Active(ulong host, out ulong count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Finished(ulong host, out uint finished);
    }
}
