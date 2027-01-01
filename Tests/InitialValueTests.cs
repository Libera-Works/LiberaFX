using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

// #424 Initial value of an Input Property: the preview and the exported package start with it, a changed one reaches a playing
// host as a parameter delta, what a placed effect gives (its start value) counts before it, and the game's value before both.
internal static class InitialValueTests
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
        try
        {
            foreach (var item in Cases) VerifyPreview(library, item.Type, item.ValueType, item.Value, item.Lanes, item.Other, item.OtherLanes);
            VerifyCompare(library);
        }
        finally { NativeLibrary.Free(library); }
        VerifyBoolNode();
        VerifyOneStart();
        Console.WriteLine($"  Initial value: {Cases.Length} types in the package, as a delta, on a placed effect, one per name");
    }

    private static void VerifyPreview(nint library, int type, string valueType, object value, double[] lanes, object other, double[] otherLanes)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var definition = GraphNodeDefinition.Find(GraphNodeKind.InputProperty)!;
        var plain = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Progress", 0, 0, definition.PortType, definition.PortCategory, Parameters:
            [new("name", "string", JsonSerializer.SerializeToElement("progress")), new("valueType", definition.Parameters.Single(item => item.Id == "valueType").Type, JsonSerializer.SerializeToElement(type))]);
        GraphSnapshot With(object shown) => new([plain with { Parameters = [.. plain.Parameters!, new("initialValue", valueType, JsonSerializer.SerializeToElement(shown))] }], [])
            { AutoDestroyWhenIdle = false };
        byte[] Bytes(GraphSnapshot graph, bool preview) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph, includePreviewSignalKeys: preview));

        var graph = With(value);
        var bare = new GraphSnapshot([plain], []) { AutoDestroyWhenIdle = false };
        var package = Bytes(graph, false);
        Require(package.AsSpan().SequenceEqual(Bytes(graph, true)), $"{valueType}: the preview and the game must start with the same value.");
        Require(!package.AsSpan().SequenceEqual(Bytes(bare, false)), $"{valueType}: an exported package must have the Initial value.");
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
            Expect(lanes, "the effect starts with the Initial value");
            Require(PackageParameterDelta.TryCreatePayload(graph, With(other), 2, out var payload), $"{valueType}: a changed Initial value must not need a new package.");
            var json = payload!.AsSpan(CompiledPreviewProtocol.HeaderSize).ToArray();
            Check(Export<ApplyDelta>("libera_spawnable_host_apply_parameter_delta")(host, json, (ulong)json.Length));
            Check(advance(host, 1 / 60d, 1 / 60d));
            Expect(otherLanes, "a changed Initial value reaches the playing effect");
            Check(Export<SetProperty>("libera_spawnable_host_set_game_property")(host, "progress", lanes, (uint)lanes.Length));
            Check(advance(host, 2 / 60d, 1 / 60d));
            Expect(lanes, "the game's value replaces it");
            var start = Export<SetProperty>("libera_spawnable_host_set_start_game_property");
            var clear = Export<ClearProperty>("libera_spawnable_host_clear_game_property");
            void Step(int index) => Check(advance(host, index / 60d, 1 / 60d));
            // A World Position is a place in the world, which only the game knows: a placed effect has none of its own.
            const int invalidValueType = 11;
            var world = type == 7;
            var given = start(host, "progress", lanes, (uint)lanes.Length);
            Require(world ? given == invalidValueType : given == 0, $"{valueType} (type {type}): the placed effect's own value: {given}.");
            Check(clear(host, "progress"));
            Step(3);
            Expect(world ? otherLanes : lanes, "cleared, it has the placed effect's value, or else the package's");
            if (!world)
            {
                Check(start(host, "progress", null, 0));
                Step(4);
                Expect(otherLanes, "taken back, the package's value holds again");
                Check(Export<SetProperty>("libera_spawnable_host_set_game_property")(host, "progress", lanes, (uint)lanes.Length));
                Check(start(host, "progress", otherLanes, (uint)otherLanes.Length));
                Step(5);
                Expect(lanes, "the game's value counts before the placed effect's");
            }
            if (!world)
            {
                // An edit of the package does not replace what the placed effect has of its own.
                Check(clear(host, "progress"));
                Check(Export<ApplyDelta>("libera_spawnable_host_apply_parameter_delta")(host, json, (ulong)json.Length));
                Check(start(host, "progress", lanes, (uint)lanes.Length));
                Check(Export<ApplyDelta>("libera_spawnable_host_apply_parameter_delta")(host, json, (ulong)json.Length));
                Step(6);
                Expect(lanes, "the placed effect's value stays when the package's is edited");
            }
            // Taking the edit back (Undo to the default) is a delta, too.
            Require(PackageParameterDelta.TryCreatePayload(graph, bare, 3, out _), $"{valueType}: the default comes back without a new package.");
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
    }

    // #346: a changed B on the card of a Compare reaches the playing effect; without one it is 0.
    private static void VerifyCompare(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var (half, compare, above) = (ValueLogicTests.Node("Float", ("value", "float", .5)), ValueLogicTests.Node("Compare"), Property("Above", 6, null, "OutputProperty"));
        var greater = new NodeParameterSnapshot("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), JsonSerializer.SerializeToElement(5));
        GraphSnapshot With(double? number) => new([half, above, compare with { Parameters = number is { } b ? [greater, new("b", "float", JsonSerializer.SerializeToElement(b))] : [greater] }],
            [new(half.Id, compare.Id, "a"), new(compare.Id, above.Id, "value", "condition")]) { AutoDestroyWhenIdle = false };
        var graph = With(.75);
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        try
        {
            var step = 0;
            foreach (var (number, wanted) in new (double?, double)[] { (.75, 0), (.25, 1), (.5, 0), (null, 1) })
            {
                var next = With(number);
                if (step > 0)
                {
                    Require(PackageParameterDelta.TryCreatePayload(graph, next, step, out var payload), "A changed B must not need a new package.");
                    var json = payload!.AsSpan(CompiledPreviewProtocol.HeaderSize).ToArray();
                    Check(Export<ApplyDelta>("libera_spawnable_host_apply_parameter_delta")(host, json, (ulong)json.Length));
                }
                graph = next;
                Check(Export<Advance>("libera_spawnable_host_advance")(host, step / 60d, step == 0 ? 0 : 1 / 60d));
                step++;
                var values = new double[16];
                Check(Export<GetProperty>("libera_spawnable_host_get_game_property")(host, "Above", values, out _));
                Require(values[0] == wanted, $"0.5 > {number?.ToString() ?? "(nothing)"} is {values[0]}.");
            }
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
    }

    // One name is one property for the game, so its cards in and out of groups start with one value.
    private static void VerifyOneStart()
    {
        GraphNodeSnapshot Card(object? value) => Property("Power", 0, value);
        GraphSnapshot Two(object? inside) => new([Card(.5), LiberaFx.Tests.InnerGameIoTests.Group([Card(inside)])], []);
        _ = SpawnableGroupPackage.Compile(Two(.5));
        foreach (var other in new object?[] { .75, null })
            try
            {
                _ = SpawnableGroupPackage.Compile(Two(other));
                Require(false, "Cards of one name with two Initial values must be refused.");
            }
            catch (InvalidDataException error) { Require(error.Message.Contains("'Power' starts at 0.5"), "The message must name the property: " + error.Message); }
    }

    private static GraphNodeSnapshot Property(string name, int type, object? initial, string kind = "InputProperty")
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        List<NodeParameterSnapshot> parameters = [new("name", "string", JsonSerializer.SerializeToElement(name)),
            new("valueType", definition.Parameters.Single(item => item.Id == "valueType").Type, JsonSerializer.SerializeToElement(type))];
        var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
        if (initial is null) return node;
        var value = GameIoSchema.Effective(definition, parameters).Parameters.Single(item => item.Id == "initialValue");
        return node with { Parameters = [.. parameters, new(value.Id, value.Type, JsonSerializer.SerializeToElement(initial))] };
    }

    /// <summary>What a component shows: an Input Property of each type with its Initial value, one without, and two places in the
    /// world, which it does not show. Heard is what the effect reads of Rate.</summary>
    internal static void WriteFixture(string folder)
    {
        var rate = Property("Rate", 0, .25);
        var heard = Property("Heard", 0, null, "OutputProperty");
        var graph = new GraphSnapshot([rate, Property("Lit", 6, true), Property("Tint", 4, new[] { 1, .5, .25, 1 }), Property("Size", 1, new[] { 2d, 3 }),
            Property("Offset", 2, new[] { 1d, 2, 3 }), Property("Weights", 3, new[] { 1d, 2, 3, 4 }), Property("Plain", 0, null),
            Property("Target", 7, new[] { 4d, 5, 6 }), Property("Frame", 5, null), heard], [new(rate.Id, heard.Id, "value", "value")]) { AutoDestroyWhenIdle = false };
        GraphValidator.Validate(graph);
        File.WriteAllBytes(Path.Combine(folder, "InitialValues.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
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
                JsonSerializer.SerializeToElement(type))]).Parameters.SingleOrDefault(item => item.Id == "initialValue");
            Require(Shown(0) is { Type: "float", Editor.Kind: "slider" }, kind + ": a Float has a slider.");
            foreach (var item in Cases) Require(Shown(item.Type)?.Type == item.ValueType, $"{kind}: type {item.Type} shows a {item.ValueType}.");
            Require(Shown(5) is null, kind + ": a Matrix has no Preview Value.");
        }
        var node = graph.CreateNode(GraphNodeKind.InputProperty);
        graph.SetParameter(node, "initialValue", JsonSerializer.SerializeToElement(.5));
        graph.SetParameter(node, "valueType", JsonSerializer.SerializeToElement(2));
        graph.SetParameter(node, "initialValue", JsonSerializer.SerializeToElement(new[] { 1d, 2, 3 }));
        Require(node.Parameters!.Single(item => item.Id == "initialValue").Type == "vector3", "Another type starts a Preview Value of that type.");
        GraphValidator.ValidateDocument(graph.CreateSnapshot());
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ApplyDelta(ulong host, byte[] json, ulong length);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [Out] double[] values, out uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[]? values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ClearProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
}
