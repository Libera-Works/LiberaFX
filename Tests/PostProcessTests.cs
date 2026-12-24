using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #112 Post Process Screen (docs/design/post-process.md): the node lowers to two PostProcess Game I/O ports, the
// runtime evaluates its inputs every frame, applies the distance and screen falloffs for one camera and the C ABI
// merges several Screens by priority and mode.
internal static class PostProcessTests
{
    public static void Run()
    {
        var graph = Screens();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        var ports = package.GameIoPorts.Where(port => port.Kind == GameIoPortKind.PostProcess).ToArray();
        Require(ports.Length == 4 && ports.All(port => port.Width == 16 && port.RuntimeNodeIds?.Count == 4) &&
            ports[0].Name == PostProcessLowering.PortPrefix + "0.values" && ports[1].Name == PostProcessLowering.PortPrefix + "0.control",
            $"Two Screens lower to values and control ports: {string.Join(", ", ports.Select(port => port.Name))}.");
        Expect(() => SpawnableGroupPackage.Compile(new GraphSnapshot([Node("OutputProperty", Text("name", PostProcessLowering.PortPrefix + "x"))], [])),
            "reserved for Post Process");
        var particle = Node("CpuParticle");
        Expect(() => PostProcessLowering.Validate(new GraphSnapshot([particle with { ChildGraph = new GraphSnapshot([Node(PostProcessLowering.KindName)], []) }], [])),
            "top of the Effect Graph");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var owner = Export<SetOwner>("libera_spawnable_host_set_owner_matrix");
            var entries = Export<Entries>("libera_spawnable_host_post_process_entries");
            var merge = Export<Merge>("libera_post_process_merge");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                double[] camera = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
                // #124: (mode, vertical FOV or orthographic height, aspect, near); 90 degrees perspective by default.
                double[] projection = [0, Math.PI / 2, 16 / 9.0, .1];
                Entry[] Read(double[] position)
                {
                    // No node reads the Owner Matrix (NODE_NOT_FOUND), but the host keeps it for the falloffs.
                    var placed = owner(host, [1, 0, 0, position[0], 0, 1, 0, position[1], 0, 0, 1, position[2], 0, 0, 0, 1]);
                    Require(placed is 0 or 8, "The host takes the Owner Matrix: " + placed);
                    Check(advance(host, .5, .5));
                    var items = new Entry[4];
                    Check(entries(host, camera, projection, items, 4, out var count));
                    Require(count == 2, $"Both Screens are read ({count}).");
                    return items[..2];
                }
                // Exactly one axis direction is in front of the camera; there the effect is on screen, at the centre.
                var directions = new[] { new[] { 10d, 0, 0 }, [-10d, 0, 0], [0, 10d, 0], [0, -10d, 0], [0, 0, 10d], [0, 0, -10d] };
                var seen = directions.Select(Read).ToArray();
                var front = Enumerable.Range(0, 6).Where(index => seen[index][0].weight > 0).ToArray();
                Require(front.Length == 1, $"One direction is on screen: {string.Join(", ", seen.Select(item => item[0].weight))}.");
                var screen = seen[front[0]];
                Require(Close(screen[0].values[0], 1) && Close(screen[0].values[8], .5) && Close(screen[0].weight, .5) &&
                    Close(screen[0].values[12], .5) && Close(screen[0].values[13], .5) && screen[0].priority == 2 && screen[0].mode == 0,
                    $"The Screen reads exposure 1, flash = time, weight .5 at 10 of 5…15 and the blur centre on the effect: {Describe(screen[0])}.");
                Require(Close(screen[1].values[6], .5) && Close(screen[1].weight, 1) && screen[1].priority == 1 && screen[1].mode == 1,
                    $"The second Screen is an Override at priority 1: {Describe(screen[1])}.");
                var far = Read(directions[front[0]].Select(value => value * 2).ToArray());
                Require(far[0].weight == 0 && Close(far[1].weight, 1), "Past Falloff End the Screen fades out; without falloff it stays.");

                var block = new float[16];
                Check(merge(screen, 2, block, out var active));
                Require(active == 2 && Close(block[0], .5) && Close(block[6], .5) && Close(block[8], .25),
                    $"Override at priority 1 and the Blend above it add: {string.Join(", ", block)} ({active}).");
                Check(merge([], 0, block, out active));
                Require(active == 0 && block[0] == 0 && Close(block[12], .5), "No Screen gives the neutral block.");
                Require(entries(host, camera, projection, new Entry[1], 1, out var needed) != 0 && needed == 2,
                    "Too small a buffer reports the count.");

                // #124: an orthographic camera (4 units high) keeps an effect 5 units to the side of the view axis off
                // screen at any depth, where the 90 degree perspective still sees it; 1 unit to the side stays on screen.
                var ahead = directions[front[0]];
                var sides = directions.Where(direction => direction.Zip(ahead, (a, b) => a * b).Sum() == 0).ToArray();
                foreach (var side in sides)
                {
                    double[] At(double scale) => ahead.Zip(side, (a, b) => a + b * scale / 10).ToArray();
                    Require(Read(At(5))[0].weight > 0, "The perspective camera sees the effect 5 units to the side.");
                    projection = [1, 4, 16 / 9.0, .1];
                    var outside = Read(At(5))[0].weight;
                    var inside = Read(At(1))[0];
                    projection = [0, Math.PI / 2, 16 / 9.0, .1];
                    Require(outside == 0 && inside.weight > 0, $"Orthographic screen falloff: {outside} at 5, {inside.weight} at 1.");
                    var centre = Math.Abs(inside.values[12] - .5) + Math.Abs(inside.values[13] - .5);
                    Require(centre > .1, "The orthographic blur centre moves with the side offset, not the depth: " + Describe(inside));
                }
                projection = [2, 1, 1, .1];
                Require(entries(host, camera, projection, new Entry[4], 4, out _) != 0, "An invalid projection is rejected.");
            }
            finally { Check(release(host)); }
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Post Process: Screen lowering, reserved names, placement, native entries (values, falloffs, blur centre) and merge passed.");
    }

    // Engine acceptance (Unreal Libera.Runtime.PostProcess): the same two Screens as post-process.lfxp.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "post-process.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Screens())));
        // #404: only the bloom of the engine itself, for an engine that has one that LIBERA FX can reach (Unity's URP).
        File.WriteAllBytes(Path.Combine(directory, "post-process-bloom.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("bloom", 2))], []) { AutoDestroyWhenIdle = false })));
        // #387: the same bloom, gone at 15 m from the camera; and an effect without a Screen, which must not touch a camera.
        File.WriteAllBytes(Path.Combine(directory, "post-process-bloom-near.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("bloom", 2), Number("falloffStart", 5), Number("falloffEnd", 15))], []) { AutoDestroyWhenIdle = false })));
        File.WriteAllBytes(Path.Combine(directory, "no-screen.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node("Time")], []) { AutoDestroyWhenIdle = false })));
        // #404: the whole radial blur and nothing else, its centre where the effect is.
        File.WriteAllBytes(Path.Combine(directory, "post-process-blur.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            new GraphSnapshot([Node(PostProcessLowering.KindName, Number("radialBlur", 1))], []) { AutoDestroyWhenIdle = false })));
    }

    // A flash Screen (exposure 1, flash red = time, falloff 5…15 m, fades off screen, priority 2) and an Override
    // vignette .5 at priority 1.
    private static GraphSnapshot Screens()
    {
        var time = Node("Time");
        var flash = Node(PostProcessLowering.KindName, Number("exposure", 1), Number("falloffStart", 5), Number("falloffEnd", 15),
            Flag("screenFalloff", true), Number("priority", 2));
        var cover = Node(PostProcessLowering.KindName, Number("vignette", .5), Number("priority", 1), Number("mode", 1));
        return new GraphSnapshot([time, flash, cover], [new(time.Id, flash.Id, "flashR")]);
    }

    private static bool Close(double value, double expected) => Math.Abs(value - expected) < 1e-4;
    private static string Describe(Entry entry) => $"[{string.Join(", ", entry.values)}] w {entry.weight} p {entry.priority} m {entry.mode}";

    private static void Expect(Action action, string fragment)
    {
        try { action(); }
        catch (Exception error) when (error.Message.Contains(fragment, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error containing '{fragment}'.");
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
    private static NodeParameterSnapshot Flag(string id, bool value) => new(id, "bool", JsonSerializer.SerializeToElement(value));
    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native Post Process operation failed: " + result);

    [StructLayout(LayoutKind.Sequential)]
    private struct Entry
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public float[] values;
        public float weight;
        public int priority;
        public uint mode, reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Entries(ulong host, double[] camera, double[] projection,
        [In, Out] Entry[] entries, uint capacity, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Merge([In] Entry[] entries, uint count, [Out] float[] block, out uint active);
}
