using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

// #138 Preview Value of an Input Property: the preview's package starts with it, a changed one reaches a playing host as a
// parameter delta, the game's value replaces it, and an exported package never has it.
internal static class PreviewValueTests
{
    private static readonly (int Type, string ValueType, object Value, double[] Lanes, object Other, double[] OtherLanes)[] Cases =
    [
        (0, "float", .25, [.25], 1.5, [1.5]),
        (1, "vector2", new[] { 1d, 2 }, [1, 2], new[] { 3d, 4 }, [3, 4]),
        (2, "vector3", new[] { 1d, 2, 3 }, [1, 2, 3], new[] { 4d, 5, 6 }, [4, 5, 6]),
        (3, "vector4", new[] { 1d, 2, 3, 4 }, [1, 2, 3, 4], new[] { 5d, 6, 7, 8 }, [5, 6, 7, 8]),
        (4, "color", new[] { .1, .2, .3, 1 }, [.1, .2, .3, 1], new[] { .5, .6, .7, 1 }, [.5, .6, .7, 1]),
        (6, "bool", true, [1], false, [0]),
        (7, "vector3", new[] { 1d, 2, 3 }, [1, 2, 3], new[] { 4d, 5, 6 }, [4, 5, 6])
    ];

    public static void Run()
    {
        VerifyAuthoring();
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try { foreach (var item in Cases) VerifyPreview(library, item.Type, item.ValueType, item.Value, item.Lanes, item.Other, item.OtherLanes); }
        finally { NativeLibrary.Free(library); }
        VerifyBoolNode();
        Console.WriteLine($"  Preview Value: {Cases.Length} types in the package, as a delta, and never exported");
    }

    private static void VerifyPreview(nint library, int type, string valueType, object value, double[] lanes, object other, double[] otherLanes)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var definition = GraphNodeDefinition.Find(GraphNodeKind.InputProperty)!;
        var plain = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Progress", 0, 0, definition.PortType, definition.PortCategory, Parameters:
            [new("name", "string", JsonSerializer.SerializeToElement("progress")), new("valueType", definition.Parameters.Single(item => item.Id == "valueType").Type, JsonSerializer.SerializeToElement(type))]);
        GraphSnapshot With(object shown) => new([plain with { Parameters = [.. plain.Parameters!, new("previewValue", valueType, JsonSerializer.SerializeToElement(shown))] }], [])
            { AutoDestroyWhenIdle = false };
        byte[] Bytes(GraphSnapshot graph, bool preview) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph, includePreviewSignalKeys: preview));

        var graph = With(value);
        var bare = new GraphSnapshot([plain], []) { AutoDestroyWhenIdle = false };
        Require(Bytes(graph, false).AsSpan().SequenceEqual(Bytes(bare, false)), $"{valueType}: an exported package must not know the Preview Value.");

        var package = Bytes(graph, true);
        Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try
        {
            var read = Export<GetProperty>("libera_spawnable_host_get_game_property");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            void Expect(double[] wanted, string message)
            {
                var values = new double[16];
                Check(read(host, "progress", values, out var width));
                Require(width == wanted.Length && wanted.Select((lane, index) => Math.Abs(lane - values[index]) < 1e-6).All(same => same),
                    $"{valueType} (type {type}): {message}: {string.Join(", ", values.Take((int)width))} instead of {string.Join(", ", wanted)}.");
            }
            Check(advance(host, 0, 0));
            Expect(lanes, "the preview starts with the Preview Value");
            Require(PackageParameterDelta.TryCreatePayload(graph, With(other), 2, out var payload), $"{valueType}: a changed Preview Value must not need a new package.");
            var json = payload!.AsSpan(CompiledPreviewProtocol.HeaderSize).ToArray();
            Check(Export<ApplyDelta>("libera_spawnable_host_apply_parameter_delta")(host, json, (ulong)json.Length));
            Check(advance(host, 1 / 60d, 1 / 60d));
            Expect(otherLanes, "a changed Preview Value reaches the playing effect");
            Check(Export<SetProperty>("libera_spawnable_host_set_game_property")(host, "progress", lanes, (uint)lanes.Length));
            Check(advance(host, 2 / 60d, 1 / 60d));
            Expect(lanes, "the game's value replaces it");
            // Taking the edit back (Undo to the default) is a delta, too.
            Require(PackageParameterDelta.TryCreatePayload(graph, bare, 3, out _), $"{valueType}: the default comes back without a new package.");
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
    }

    // Core keeps a Bool as a Float and refuses a whole number for it, so a Bool node's edit is sent as one, too.
    private static void VerifyBoolNode()
    {
        var definition = GraphNodeDefinition.Find(new("Bool"))!;
        GraphSnapshot With(bool value) => new([new GraphNodeSnapshot(Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5cb0"), definition.Kind, "Bool", 0, 0,
            definition.PortType, definition.PortCategory, Parameters: [new("value", "bool", JsonSerializer.SerializeToElement(value))])], []);
        Require(PackageParameterDelta.TryCreatePayload(With(false), With(true), 1, out var payload), "A Bool node's edit must not need a new package.");
        using var json = JsonDocument.Parse(payload!.AsMemory(CompiledPreviewProtocol.HeaderSize));
        var update = json.RootElement.GetProperty("updates")[0];
        Require(!update.GetProperty("isInt32").GetBoolean() && update.GetProperty("floatValue").GetDouble() == 1, "A Bool node's edit is a Float.");
    }

    // The Inspector: a slider for a Float, the property's own type otherwise, none for a Matrix.
    private static void VerifyAuthoring()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        foreach (var kind in new[] { "InputProperty", "InstanceInputProperty" })
        {
            var declared = GraphNodeDefinition.Find(new(kind))!;
            NodeParameterDefinition? Shown(int type) => GameIoSchema.Effective(declared, [new("valueType", declared.Parameters.Single(item => item.Id == "valueType").Type,
                JsonSerializer.SerializeToElement(type))]).Parameters.SingleOrDefault(item => item.Id == "previewValue");
            Require(Shown(0) is { Type: "float", Editor.Kind: "slider" }, kind + ": a Float has a slider.");
            foreach (var item in Cases) Require(Shown(item.Type)?.Type == item.ValueType, $"{kind}: type {item.Type} shows a {item.ValueType}.");
            Require(Shown(5) is null, kind + ": a Matrix has no Preview Value.");
        }
        var node = graph.CreateNode(GraphNodeKind.InputProperty);
        graph.SetParameter(node, "previewValue", JsonSerializer.SerializeToElement(.5));
        graph.SetParameter(node, "valueType", JsonSerializer.SerializeToElement(2));
        graph.SetParameter(node, "previewValue", JsonSerializer.SerializeToElement(new[] { 1d, 2, 3 }));
        Require(node.Parameters!.Single(item => item.Id == "previewValue").Type == "vector3", "Another type starts a Preview Value of that type.");
        GraphValidator.ValidateDocument(graph.CreateSnapshot());
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ApplyDelta(ulong host, byte[] json, ulong length);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [Out] double[] values, out uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
}
