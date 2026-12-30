using System.Diagnostics;
using System.Reflection;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Globals;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #290 (docs/design/global-game-io.md §8, the C# part): the project's list, cards with scope Global, one port per id, Effect
// nodes, the package block, the converter's command and that the files it writes compile.
internal static class GlobalGameIoTests
{
    private static readonly Guid Wind = Guid.Parse("a1b2c3d4-e5f6-4789-8abc-def012345678");
    private static readonly Guid Strike = Guid.Parse("b1b2c3d4-e5f6-4789-8abc-def012345678");
    private static readonly Guid Sound = Guid.Parse("c1b2c3d4-e5f6-4789-8abc-def012345678");

    private static GlobalGameIoEntry[] List() =>
    [
        new(Wind, "WindDirection", GlobalGameIo.InputProperty, "Vector3", GlobalGameIo.Value(2, [1, 2, 3]), "Where the wind blows"),
        new(Strike, "Lightning", GlobalGameIo.InputSignal),
        new(Sound, "PlaySound", GlobalGameIo.OutputSignal, "Float")
    ];

    public static void Run()
    {
        var root = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "globals-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(root);
        try
        {
            Checks();
            ToolSaysWhatIsTrue();
            SettingsFile(root);
            Cards();
            Folding();
            Package();
            EffectNodes(root);
            Command(root);
            Compiles(Path.Combine(root, "code"));
            WriteFixtures(Path.Combine(root, "fixtures"));
            WriteEngineFixture(Path.Combine(root, "fixtures"));
        }
        finally
        {
            GlobalGameIo.ResetCurrent();
            Directory.Delete(root, true);
        }
        Console.WriteLine("PASS Global Game I/O (list, cards, folding, Effect nodes, package, generated files)");
    }

    // An export with globals works (Package below), so the tool that assistants read must not say that it is refused.
    private static void ToolSaysWhatIsTrue()
    {
        var tool = typeof(LiberaFx.Services.Mcp.GlobalGameIoMcpTools).GetMethod("Globals")!;
        var text = tool.GetCustomAttribute<System.ComponentModel.DescriptionAttribute>()!.Description + tool.GetCustomAttribute<LiberaFx.Services.Mcp.McpToolHelpAttribute>()!.Text;
        Require(!text.Contains("refused", StringComparison.Ordinal) && text.Contains("LiberaFxConverter globals", StringComparison.Ordinal), "the tool does not call an export refused: " + text);
    }

    internal static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Global Game I/O: " + message);
    }

    private static void Refuses(string label, string part, Action action)
    {
        try { action(); }
        catch (InvalidDataException ex)
        {
            Require(ex.Message.Contains(part, StringComparison.Ordinal), $"{label}: the message names '{part}': {ex.Message}");
            return;
        }
        throw new InvalidOperationException("Global Game I/O: " + label + " must be refused.");
    }

    private static void Checks()
    {
        var list = List();
        GlobalGameIo.Validate(list);
        GlobalGameIo.Validate([.. list, new(Guid.NewGuid(), "WindDirection", GlobalGameIo.OutputSignal)]); // an input and an output may share a name
        Refuses("a name used twice, ignoring case", "winddirection", () => GlobalGameIo.Validate([.. list, new(Guid.NewGuid(), "winddirection", GlobalGameIo.InputSignal)]));
        try { GlobalGameIo.Validate([.. list, new(Wind, "Other", GlobalGameIo.InputSignal)]); throw new InvalidOperationException("A duplicate id must be refused."); }
        catch (InvalidDataException ex) { Require(ex.Message.Contains("WindDirection") && ex.Message.Contains("Other"), "a duplicate id names both entries: " + ex.Message); }
        foreach (var bad in new[] { "", "1a", "a b", "a-b", "class", "func", new string('a', 65), "Outputs" })
            Refuses($"the name '{bad}'", "name of a global", () => GlobalGameIo.Validate([new(Guid.NewGuid(), bad, GlobalGameIo.InputSignal)]));
        Refuses("an unknown kind", "outputProperty", () => GlobalGameIo.Validate([new(Guid.NewGuid(), "A", "outputProperty", "Float")]));
        Refuses("an unknown type", "Quaternion", () => GlobalGameIo.Validate([new(Guid.NewGuid(), "A", GlobalGameIo.InputProperty, "Quaternion")]));
        Refuses("an initial value of another width", "A", () => GlobalGameIo.Validate([new(Guid.NewGuid(), "A", GlobalGameIo.InputProperty, "Vector3", GlobalGameIo.Value(1, [1, 2]))]));
        for (var type = 0; type < GlobalGameIo.TypeNames.Count; type++)
        {
            var lanes = Enumerable.Range(1, GlobalGameIo.WidthOf(type)).Select(lane => type == GlobalGameIo.BoolType ? 1 : lane * 0.25).ToArray();
            var entry = new GlobalGameIoEntry(Guid.NewGuid(), "A", GlobalGameIo.InputProperty, GlobalGameIo.TypeNames[type], GlobalGameIo.Value(type, lanes));
            Require(entry.InitialLanes().SequenceEqual(lanes) && (entry with { Initial = GlobalGameIo.ParseInitial(type, GlobalGameIo.InitialText(entry)) }).InitialLanes().SequenceEqual(lanes),
                "the initial value survives as JSON and as text: " + entry.Type);
        }
        GlobalGameIo.Current = list;
        Require(GlobalGameIo.Close("WindDirecton", GlobalGameIo.InputProperty) is [{ Name: "WindDirection" }] &&
            GlobalGameIo.Close("Lightnin", GlobalGameIo.InputProperty).Count == 0, "close names are of the same kind");
    }

    private static void SettingsFile(string root)
    {
        var path = Path.Combine(root, "list.lfxsettings");
        ProjectSettingsFile.Save(path, ProjectSettings.Empty);
        Require(!File.ReadAllText(path).Contains("globalGameIo", StringComparison.Ordinal) && ProjectSettingsFile.Load(path).EffectiveGlobalGameIo.Count == 0,
            "a project without globals has no key, and no key is an empty list");
        ProjectSettingsFile.Save(path, ProjectSettings.Empty with { GlobalGameIo = List() });
        var loaded = ProjectSettingsFile.Load(path).EffectiveGlobalGameIo;
        Require(loaded.Count == 3 && loaded[0].InitialLanes().SequenceEqual([1, 2, 3]) && loaded[0].Note == "Where the wind blows" && loaded[2] is { Type: "Float", IsOutput: true },
            "the list survives the file");
        // Written by hand, without an id: the next save gives one, the command line refuses it.
        File.WriteAllText(path, File.ReadAllText(path).Replace($"\"{Wind:D}\"", "\"\"", StringComparison.Ordinal).Replace("\"id\": \"\",", "", StringComparison.Ordinal));
        var without = ProjectSettingsFile.Load(path).EffectiveGlobalGameIo;
        Require(without.Single(entry => entry.Id == Guid.Empty).Name == "WindDirection", "an entry without an id loads");
        Refuses("an entry without an id on the command line", "WindDirection", () => GlobalGameIo.RequireIds(without, path));
        Require(GlobalGameIo.WithIds(without) is var named && named.All(entry => entry.Id != Guid.Empty) && named[1].Id == Strike, "a save gives the id");
    }

    private static NodeParameterSnapshot Text(string id, string value) => new(id, "string", JsonSerializer.SerializeToElement(value));

    internal static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
    }

    internal static GraphNodeSnapshot Global(string kind, GlobalGameIoEntry entry)
    {
        var node = Node(kind);
        return node with { Parameters = GlobalGameIoCard.Use(node.Parameters, entry) };
    }

    internal static GraphNodeSnapshot Named(string kind, string name, int type = 0)
    {
        var node = Node(kind, new NodeParameterSnapshot("valueType", "enum:1e309707-1fa0-4d38-aed9-42d00000000" + (kind == "InputProperty" ? "1" : "2"), JsonSerializer.SerializeToElement(type)));
        return node with { Parameters = GlobalGameIoCard.UseName(node.Kind, node.Parameters, name) };
    }

    private static void Cards()
    {
        GlobalGameIo.Current = [];
        var card = Named("InputProperty", "WindDirection", 2);
        var graph = new GraphSnapshot([card], []);
        Require(GlobalGameIoCard.Read(card) is { IsProvisional: true, Type: 2 } provisional && provisional.EffectiveId == GlobalGameIo.ProvisionalId(false, "winddirection"),
            "a name that is not in the list is provisional, the same in every effect");
        Require(GlobalGameIoLowering.Notes(graph) is [var note] && note.Contains("WindDirection"), "exporting it warns");
        // Registered elsewhere: the effect finds it by its name and takes the id.
        GlobalGameIo.Current = List();
        var resolved = GlobalGameIoLowering.Refresh(graph, out var problems);
        Require(problems.Count == 0 && GlobalGameIoCard.Read(resolved.Nodes[0]) is { Id: var id } read && id == Wind && read.Initial.SequenceEqual([1, 2, 3]) &&
            GlobalGameIoLowering.Notes(graph).Count == 0, "a registered name is found when the effect is opened");
        // Renamed in the list: the effect follows without being saved.
        GlobalGameIo.Current = [List()[0] with { Name = "WindVelocity" }, .. List()[1..]];
        Require(ReferenceEquals(GlobalGameIoLowering.Refresh(resolved, out _), resolved) is false && GlobalGameIoCard.Read(GlobalGameIoLowering.Refresh(resolved, out _).Nodes[0]) is { Name: "WindVelocity", Id: var same } && same == Wind,
            "a rename reaches the effect through the id");
        var before = SpawnableGroupPackage.Compile(resolved);
        Require(before.GlobalGameIo.Single() is { Name: "WindVelocity" } renamed && renamed.Id == Wind, "and the package, though the file has the old name");
        GlobalGameIo.Current = List();
        Require(ReferenceEquals(GlobalGameIoLowering.Refresh(resolved, out _), resolved), "a card that is up to date is not touched");
        // No list at all: what the card knows is enough.
        GlobalGameIo.Current = [];
        Require(SpawnableGroupPackage.Compile(resolved).GlobalGameIo.Single() is { Name: "WindDirection" } kept && kept.Id == Wind && kept.Initial.SequenceEqual([1, 2, 3]), "an effect compiles without the list");
        Refuses("one provisional name with two types", "WindDirection", () => SpawnableGroupPackage.Compile(new GraphSnapshot([card, Named("InputProperty", "WindDirection", 0)], [])));
        GlobalGameIo.Current = List();
        Refuses("a name the list has with another type", "WindDirection", () => SpawnableGroupPackage.Compile(new GraphSnapshot([Named("InputProperty", "WindDirection", 0)], [])));
        // A new type that the wires of one card do not fit holds back that card only.
        GlobalGameIoEntry[] two = [List()[0], new(Strike, "Gust", GlobalGameIo.InputProperty, "Vector3"), new(Sound, "Fog", GlobalGameIo.InputProperty, "Float")];
        GlobalGameIo.Current = two;
        var (wired, free, renamedCard, sink) = (Global("InputProperty", two[0]), Global("InputProperty", two[1]), Global("InputProperty", two[2]), Node("OutputProperty", Text("name", "One"), Type(2)));
        var connected = new GraphSnapshot([wired, free, renamedCard, sink], [new(wired.Id, sink.Id, "value", "value")]);
        GlobalGameIo.Current = [two[0] with { Type = "Matrix", Initial = null }, two[1] with { Type = "Float" }, two[2] with { Name = "FogDepth", Initial = GlobalGameIo.Value(0, [7]) }];
        var partly = GlobalGameIoLowering.Refresh(connected, out var misfits);
        GlobalGameIoCard Now(int index) => GlobalGameIoCard.Read(partly.Nodes[index])!;
        Require(Now(0).Type == 2 && Now(1).Type == 0 && Now(2) is { Name: "FogDepth" } fog && fog.Initial.SequenceEqual([7]), "only the card whose wire does not fit keeps its type: " + string.Join(" ", misfits));
        Require(misfits is [var misfit] && misfit.Contains("WindDirection") && !misfit.Contains("Gust") && misfit.Contains("Pick the global again"), "the message names it and what to do: " + string.Join(" ", misfits));
        Refuses("a compile with a card that does not fit", "Pick the global again", () => GlobalGameIoLowering.Refresh(connected));
        GlobalGameIo.Current = List();
        // The user's edits.
        var kind = new GraphNodeKind("InputProperty");
        var effect = Node("InputProperty", Text("name", "Wind Direction"), Text("scope", "Global"));
        Require(GlobalGameIoCard.Read(kind, GlobalGameIoCard.Edited(kind, effect.Parameters!, "scope")) is { Name: "Wind_Direction", IsProvisional: true }, "scope Global keeps the name in a form a global can have");
        Require(GlobalGameIoCard.Edited(kind, [.. Global("InputProperty", List()[0]).Parameters!.Where(item => item.Id != "scope"), Text("scope", "Effect")], "scope")
            .All(item => item.Id is not ("globalId" or "globalInitial")), "scope Effect forgets the global");
        Refuses("the type of a registered global", "project's list", () => GlobalGameIoCard.Edited(kind, Global("InputProperty", List()[0]).Parameters!, "valueType"));
        Refuses("the reserved prefix as an effect's own name", "reserved for Global", () => SpawnableGroupPackage.Compile(new GraphSnapshot([Node("InputSignal", Text("name", "__LFX_GLOBAL_IN/x"))], [])));
    }

    private static GraphSnapshot Both()
    {
        // Two cards of each input, one valued output twice.
        var (first, second, signal, again) = (Global("InputProperty", List()[0]), Global("InputProperty", List()[0]), Global("InputSignal", List()[1]), Global("InputSignal", List()[1]));
        var (one, two) = (Node("OutputProperty", Text("name", "One"), Type(2)), Node("OutputProperty", Text("name", "Two"), Type(2)));
        var (played, played2) = (Global("OutputSignal", List()[2]), Global("OutputSignal", List()[2]));
        return new([first, one, second, two, signal, played, again, played2],
            [new(first.Id, one.Id, "value", "value"), new(second.Id, two.Id, "value", "value"), new(signal.Id, played.Id, "signal", "then"), new(again.Id, played2.Id, "signal", "then")]);
    }

    private static NodeParameterSnapshot Type(int type) => new("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", JsonSerializer.SerializeToElement(type));

    private static void Folding()
    {
        GlobalGameIo.Current = List();
        var graph = Both();
        GraphValidator.Validate(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        string[] names = [.. package.GameIoPorts.Select(port => port.Name)];
        Require(names.Count(name => name == $"__LFX_GLOBAL_IN/{Wind:D}") == 1 && names.Count(name => name == $"__LFX_GLOBAL_IN/{Strike:D}") == 1,
            "all cards of one id are one port: " + string.Join(", ", names));
        Require(package.GlobalGameIo.Count(item => item.Id == Sound) == 2 && package.GlobalGameIo.Where(item => item.Id == Sound).All(item => item.Type == 0),
            "Output Signals with a value stay apart and share the id: " + string.Join(", ", package.GlobalGameIo));
        var plain = List()[2] with { Type = null };
        GlobalGameIo.Current = [.. List()[..2], plain];
        var (left, right, start, both) = (Global("OutputSignal", plain), Global("OutputSignal", plain), Node("OnStart"), Node("Sequence"));
        var merged = SpawnableGroupPackage.Compile(new GraphSnapshot([start, both, left, right], [new(start.Id, both.Id, "signal", "then"),
            new(both.Id, left.Id, "signal", SequenceSchema.OutputId(0)), new(both.Id, right.Id, "signal", SequenceSchema.OutputId(1))]));
        Require(merged.GlobalGameIo.Count == 1 && merged.GameIoPorts.Count == 1, "plain Output Signals are one port");
    }

    private static void Package()
    {
        GlobalGameIo.Current = List();
        var package = SpawnableGroupPackage.Compile(Both());
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require((BitConverter.ToUInt32(bytes, 20) & 1024) != 0, "globals set header flag 1024");
        var read = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(read.GlobalGameIo.Count == package.GlobalGameIo.Count && read.GlobalGameIo.Zip(package.GlobalGameIo).All(pair =>
                pair.First with { Initial = [] } == pair.Second with { Initial = [] } && pair.First.Initial.SequenceEqual(pair.Second.Initial)) &&
            SpawnableGroupPackageBinary.Serialize(read).AsSpan().SequenceEqual(bytes), "the block round-trips");
        Require(read.GlobalGameIo.Single(item => item.Id == Wind).Initial.SequenceEqual([1, 2, 3]), "with the initial value");
        // An effect without globals gives the same bytes whatever the project's list holds.
        var sample = EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "HitMarkBasic.lfxproj")).Root;
        var with = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(sample));
        Require((BitConverter.ToUInt32(with, 20) & 1024) == 0, "no globals, no block");
        GlobalGameIo.ResetCurrent();
        Require(with.AsSpan().SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(sample))), "a package without globals does not change by a byte");
        foreach (var length in new[] { bytes.Length - 1, bytes.Length / 2 })
            try { SpawnableGroupPackageBinary.Deserialize(bytes[..length]); throw new InvalidOperationException("A cut package must be refused."); }
            catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException) { }
    }

    // A child's globals are the parent's: no pin on the node, one port in the package however many children use them.
    private static void EffectNodes(string root)
    {
        GlobalGameIo.Current = List();
        var plain = List()[2] with { Type = null };
        GlobalGameIo.Current = [.. List()[..2], plain];
        var (wind, strike, done) = (Global("InputProperty", List()[0]), Global("InputSignal", List()[1]), Global("OutputSignal", plain));
        var heat = Node("OutputProperty", Text("name", "Heat"), Type(2));
        var path = Path.Combine(root, "child.lfxproj");
        WriteProject(path, new([wind, heat, strike, done], [new(wind.Id, heat.Id, "value", "value"), new(strike.Id, done.Id, "signal", "then")]));
        var effect = EffectNodeAssets.Load(path);
        var (start, both) = (Node("OnStart"), Node("Sequence"));
        var (first, second) = (EffectNodeAssets.CreateNode(effect, null, null, 0, 0), EffectNodeAssets.CreateNode(effect, null, null, 0, 300));
        var definition = SpawnableGroupSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == first.Kind), first.ChildGraph);
        string[] pins = [.. definition.InputPorts!.Select(port => port.Name), .. definition.OutputPorts!.Select(port => port.Name)];
        Require(pins.Contains("Heat") && !pins.Any(pin => pin.Contains("Wind") || pin.Contains("Lightning") || pin.Contains("PlaySound") || pin.Contains("LFX_GLOBAL")),
            "a global is no pin of the Effect node: " + string.Join(", ", pins));
        var graph = new GraphSnapshot([start, both, first, second], [new(start.Id, both.Id, "signal", "then"),
            new(both.Id, first.Id, "spawn", SequenceSchema.OutputId(0)), new(both.Id, second.Id, "spawn", SequenceSchema.OutputId(1))]);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.GlobalGameIo.Select(item => item.Id).Order().SequenceEqual(new[] { Wind, Strike, Sound }.Order()),
            "two children give the parent one port per global: " + string.Join(", ", package.GlobalGameIo.Select(item => item.Name)));
        GlobalGameIo.Current = List();
        var valued = Global("OutputSignal", List()[2]);
        var other = Global("InputSignal", List()[1]);
        var strength = Node("Float");
        WriteProject(path, new([other, valued, strength], [new(other.Id, valued.Id, "signal", "then"), new(strength.Id, valued.Id, "value")]));
        // #369 R4: a global Output Signal brings its value out of an Effect node, also from a Spawnable Group.
        var child = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
        var group = Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([Global("InputProperty", List()[0]), child], []) };
        var inner = SpawnableGroupPackage.Compile(new GraphSnapshot([group], []));
        Require(inner.GlobalGameIo.Select(item => item.Id).Order().SequenceEqual(new[] { Wind, Strike, Sound }.Order()) && inner.ValueRoutes.Count == 2 &&
            inner.ValueRoutes[^1].TargetNodeId == inner.GameIoPorts.Single(port => port is { IsSignalValue: true, Kind: GameIoPortKind.OutputProperty }).NodeId,
            "globals inside a Spawnable Group are ports of the effect, and the value has a way up");
    }

    internal static void WriteProject(string path, GraphSnapshot graph) => File.WriteAllBytes(path, SavedGraph.Bytes(graph));

    private static (int Code, string Text) Start(string program, string directory, params string[] arguments)
    {
        var start = new ProcessStartInfo(program) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true, WorkingDirectory = directory };
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        // A compiler finds its DLLs in its own folder first: another program's older libstdc++-6.dll, earlier on the PATH,
        // makes g++ end with 1 and no text.
        if (Path.IsPathFullyQualified(program))
            start.Environment["PATH"] = Path.GetDirectoryName(program) + Path.PathSeparator + Environment.GetEnvironmentVariable("PATH");
        using var process = Process.Start(start)!;
        var error = process.StandardError.ReadToEndAsync();
        var text = process.StandardOutput.ReadToEnd();
        process.WaitForExit();
        return (process.ExitCode, text + error.Result);
    }

    // For Core/tests/Host/GlobalGameIoTests.cpp, which knows these ids and names.
    // --global-game-io-fixtures DIR writes them alone: that needs no converter and no C++ compiler.
    public static void WriteFixtures(string folder)
    {
        Directory.CreateDirectory(folder);
        GlobalGameIoEntry[] list =
        [
            .. List(),
            new(Guid.Parse("d1b2c3d4-e5f6-4789-8abc-def012345678"), "Hit", GlobalGameIo.InputSignal, "Float"),
            new(Guid.Parse("e1b2c3d4-e5f6-4789-8abc-def012345678"), "Target", GlobalGameIo.InputProperty, "WorldPosition")
        ];
        GlobalGameIo.Current = list;
        ProjectSettingsFile.Save(Path.Combine(folder, "list.lfxsettings"), ProjectSettings.Empty with { GlobalGameIo = list });
        static NodeParameterSnapshot Carried(int type) => new("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000002", JsonSerializer.SerializeToElement(type));
        void Write(string name, params GraphNodeSnapshot[] inputs)
        {
            var (wind, target, strike, hit) = (inputs[0], inputs[1], inputs[2], inputs[3]);
            var (windOut, targetOut) = (Node("OutputProperty", Text("name", "WindNow"), Type(2)), Node("OutputProperty", Text("name", "TargetNow"), Type(7)));
            var (start, both) = (Node("OnStart"), Node("Sequence"));
            var (born, struck, echo) = (Node("OutputSignal", Text("name", "Born"), Carried(3)), Node("OutputSignal", Text("name", "Struck")), Node("OutputSignal", Text("name", "HitEcho"), Carried(1)));
            var sound = Global("OutputSignal", list[2]);
            var graph = new GraphSnapshot([wind, target, strike, hit, windOut, targetOut, start, both, born, struck, echo, sound],
            [
                new(wind.Id, windOut.Id, "value", "value"), new(target.Id, targetOut.Id, "value", "value"),
                new(start.Id, born.Id, "signal", "then"), new(wind.Id, born.Id, "value", "value"),
                new(strike.Id, struck.Id, "signal", "then"), new(hit.Id, both.Id, "signal", "then"),
                new(both.Id, echo.Id, "signal", SequenceSchema.OutputId(0)), new(hit.Id, echo.Id, "value", "value"),
                new(both.Id, sound.Id, "signal", SequenceSchema.OutputId(1)), new(hit.Id, sound.Id, "value", "value")
            ]) { AutoDestroyWhenIdle = false };
            File.WriteAllBytes(Path.Combine(folder, name), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
        Write("Globals.lfxp", Global("InputProperty", list[0]), Global("InputProperty", list[4]), Global("InputSignal", list[1]), Global("InputSignal", list[3]));
        // Where Signals are sent: from the effect, from a place in its graph, and a global one from a place.
        {
            GraphNodeSnapshot At(double x, double y, double z) => Node("FloatX3", new NodeParameterSnapshot("value", "vector3", JsonSerializer.SerializeToElement(new[] { x, y, z })));
            var (fire, all, volume) = (Global("InputSignal", list[1]), Node("Sequence", new NodeParameterSnapshot("outputs", "int", JsonSerializer.SerializeToElement(3))), Node("Float", new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(5.0))));
            var (here, there, sound) = (Node("OutputSignal", Text("name", "Here")), Node("OutputSignal", Text("name", "There")), Global("OutputSignal", list[2]));
            var (near, far) = (At(1, 2, 3), At(4, 5, 6));
            var (owner, at, shown) = (Node("OwnerMatrix"), Node("TransformPoint"), Node("OutputProperty", Text("name", "Owner"), Type(2))); // the graph's origin is where the effect starts
            File.WriteAllBytes(Path.Combine(folder, "Positions.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                new GraphSnapshot([fire, all, volume, here, there, sound, near, far, owner, at, shown],
                [
                    new(fire.Id, all.Id, "signal", "then"), new(all.Id, here.Id, "signal", SequenceSchema.OutputId(0)),
                    new(all.Id, there.Id, "signal", SequenceSchema.OutputId(1)), new(all.Id, sound.Id, "signal", SequenceSchema.OutputId(2)),
                    new(near.Id, there.Id, "position"), new(far.Id, sound.Id, "position"), new(volume.Id, sound.Id, "value"), new(owner.Id, at.Id, "matrix", "value"), new(at.Id, shown.Id, "value", "value")
                ]) { AutoDestroyWhenIdle = false })));
        }
        // A Signal that is sent, and then the effect ends itself: by a global Signal and by one of its own.
        {
            var (wind, shown, strike, go) = (Global("InputProperty", list[0]), Node("OutputProperty", Text("name", "WindNow"), Type(2)), Global("InputSignal", list[1]), Node("InputSignal", Text("name", "Go")));
            var nodes = new List<GraphNodeSnapshot> { wind, shown, strike, go };
            var wires = new List<GraphConnectionSnapshot> { new(wind.Id, shown.Id, "value", "value") };
            foreach (var trigger in new[] { strike, go })
            {
                var (all, last, sound, end) = (Node("Sequence", new NodeParameterSnapshot("outputs", "int", JsonSerializer.SerializeToElement(3))), Node("OutputSignal", Text("name", trigger == go ? "LastOwn" : "Last")), Global("OutputSignal", list[2]), Node("ForceEffect"));
                nodes.AddRange([all, last, sound, end]);
                wires.AddRange([new(trigger.Id, all.Id, "signal", "then"), new(all.Id, last.Id, "signal", SequenceSchema.OutputId(0)),
                    new(all.Id, sound.Id, "signal", SequenceSchema.OutputId(1)), new(all.Id, end.Id, "signal", SequenceSchema.OutputId(2))]);
            }
            File.WriteAllBytes(Path.Combine(folder, "Forced.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                new GraphSnapshot([.. nodes], [.. wires]) { AutoDestroyWhenIdle = false })));
        }
        // Core/tests/Host/GlobalGameIoReentryTests.cpp: a custom node runs while the effect takes "Strike", and again a step later.
        {
            var examples = GraphNodeDefinition.LoadDirectory(CustomNodeCompilationTests.FindExampleDirectory(), out _);
            var route = examples.Single(item => item.Runtime?.Execution == "signal").Kind.Value;
            var (strike, both, wait) = (Global("InputSignal", list[1]), Node("Sequence"), Node("Delay", new NodeParameterSnapshot("seconds", "float", JsonSerializer.SerializeToElement(0.05))));
            var (taken, later, struck) = (Node(route), Node(route), Node("OutputSignal", Text("name", "Struck")));
            File.WriteAllBytes(Path.Combine(folder, "Called.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GraphSnapshot([strike, both, wait, taken, later, struck],
            [
                new(strike.Id, both.Id, "signal", "then"), new(both.Id, taken.Id, "enter", SequenceSchema.OutputId(0)), new(both.Id, wait.Id, "signal", SequenceSchema.OutputId(1)),
                new(wait.Id, later.Id, "enter", "then"), new(taken.Id, struck.Id, "signal", "next")
            ]) { AutoDestroyWhenIdle = false })));
        }
        // For the benchmark: one value in an Output Property, of the effect or global.
        void Small(string name, GraphNodeSnapshot wind)
        {
            var shown = Node("OutputProperty", Text("name", "WindNow"), Type(2));
            File.WriteAllBytes(Path.Combine(folder, name), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                new GraphSnapshot([wind, shown], [new(wind.Id, shown.Id, "value", "value")]) { AutoDestroyWhenIdle = false })));
        }
        Small("SmallGlobal.lfxp", Global("InputProperty", list[0]));
        Small("SmallOwn.lfxp", Node("InputProperty", Text("name", "Wind"), Type(2)));
        WriteEngineFixture(folder);
    }

    /// <summary>GlobalSignals.lfxp and its list, GlobalSignals.lfxsettings, for the engines' tests of the global object: 120 steps a second.
    /// Each global Input Property is shown as an Output Property "...Now". "Tick" comes in the first two steps, and "Age" is another
    /// number in each. "Hit" with a number -> "Boom" with it, "Lightning" -> the effect's own "Struck", its own "Go" and its end -> "Done".</summary>
    public static void WriteEngineFixture(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder)) return;
        static Guid Id(int first) => Guid.Parse($"{first:x2}b2c3d4-e5f6-4789-8abc-def012345678");
        GlobalGameIoEntry[] list =
        [
            new(Id(0x11), "Wind", GlobalGameIo.InputProperty, "Vector3", GlobalGameIo.Value(2, [1, 2, 3])),
            new(Id(0x12), "Place", GlobalGameIo.InputProperty, "WorldPosition"), new(Id(0x13), "Tint", GlobalGameIo.InputProperty, "Color"),
            new(Id(0x14), "Frame", GlobalGameIo.InputProperty, "Matrix"), new(Id(0x15), "Level", GlobalGameIo.InputProperty, "Float", GlobalGameIo.Value(0, [0.5])),
            new(Id(0x16), "On", GlobalGameIo.InputProperty, "Bool"), new(Id(0x17), "Turn", GlobalGameIo.InputProperty, "Vector4"),
            new(Id(0x21), "Lightning", GlobalGameIo.InputSignal), new(Id(0x22), "Hit", GlobalGameIo.InputSignal, "Float"),
            new(Id(0x23), "Land", GlobalGameIo.InputSignal, "WorldPosition"), new(Id(0x34), "Landed", GlobalGameIo.OutputSignal, "WorldPosition"),
            new(Id(0x31), "Boom", GlobalGameIo.OutputSignal, "Float"), new(Id(0x32), "Tick", GlobalGameIo.OutputSignal), new(Id(0x33), "Done", GlobalGameIo.OutputSignal)
        ];
        var before = GlobalGameIo.Current;
        GlobalGameIo.Current = list;
        try
        {
            GraphNodeSnapshot Card(string kind, string name) => Global(kind, list.Single(item => item.Name == name));
            var values = list[..7].Select(item => (In: Global("InputProperty", item), Out: Node("OutputProperty", Text("name", item.Name + "Now"), Type(item.TypeIndex!.Value)))).ToArray();
            var (start, both, age, shown) = (Node("OnStart"), Node("Sequence"), Node("EffectAge"), Node("OutputProperty", Text("name", "Age"), Type(0)));
            var waits = new[] { 1, 2 }.Select(steps => Node("Delay", new NodeParameterSnapshot("seconds", "float", JsonSerializer.SerializeToElement(steps / 120.0)))).ToArray();
            var ticks = waits.Select(_ => Card("OutputSignal", "Tick")).ToArray();
            var (hit, boom, strike, struck) = (Card("InputSignal", "Hit"), Card("OutputSignal", "Boom"), Card("InputSignal", "Lightning"), Node("OutputSignal", Text("name", "Struck")));
            var (land, landed) = (Card("InputSignal", "Land"), Card("OutputSignal", "Landed"));
            var (go, went, destroy, gone) = (Node("InputSignal", Text("name", "Go")), Card("OutputSignal", "Done"), Node("OnDestroy"), Card("OutputSignal", "Done"));
            var graph = new GraphSnapshot([.. values.SelectMany(item => new[] { item.In, item.Out }), start, both, age, shown, .. waits, .. ticks, hit, boom, strike, struck, land, landed, go, went, destroy, gone],
            [
                .. values.Select(item => new GraphConnectionSnapshot(item.In.Id, item.Out.Id, "value", "value")), new(start.Id, both.Id, "signal", "then"), new(age.Id, shown.Id, "value", "value"),
                .. waits.Select((wait, index) => new GraphConnectionSnapshot(both.Id, wait.Id, "signal", SequenceSchema.OutputId(index))),
                .. waits.Select((wait, index) => new GraphConnectionSnapshot(wait.Id, ticks[index].Id, "signal", "then")),
                new(hit.Id, boom.Id, "signal", "then"), new(hit.Id, boom.Id, "value", "value"), new(strike.Id, struck.Id, "signal", "then"),
                new(land.Id, landed.Id, "signal", "then"), new(land.Id, landed.Id, "value", "value"),
                new(go.Id, went.Id, "signal", "then"), new(destroy.Id, gone.Id, "signal", "then")
            ]) { FixedStepRate = 120, AutoDestroyWhenIdle = false };
            Directory.CreateDirectory(folder);
            ProjectSettingsFile.Save(Path.Combine(folder, "GlobalSignals.lfxsettings"), ProjectSettings.Empty with { GlobalGameIo = list });
            File.WriteAllBytes(Path.Combine(folder, "GlobalSignals.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        }
        finally { GlobalGameIo.Current = before; }
    }

    /// <summary>#589: the list as the block that a game reads; the file has an entry without an id. Core's tests check what is in a block.</summary>
    private static void ListForAGame(string converter, string root, string settings, string block)
    {
        string Exits(int code, string label, params string[] more)
        {
            var (actual, text) = Start(converter, root, ["globals-list", "--project", settings, "--output", block, .. more]);
            Require(actual == code, $"globals-list, {label}: exit code {actual}, expected {code}. {text}");
            return text;
        }
        Require(Exits(1, "an entry without an id").Contains("Wind") && !File.Exists(block), "a wrong entry is named, and nothing is written");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { GlobalGameIo = List() });
        Exits(1, "--verify without a file", "--verify");
        Exits(0, "write");
        using var written = JsonDocument.Parse(PackageBlock.Read(PackageBlocks.GlobalBlock, File.ReadAllBytes(block)));
        Require(written.RootElement.GetProperty("globalGameIo").EnumerateArray().Select(item => item.GetProperty("name").GetString()).SequenceEqual(List().Select(item => item.Name)),
            "the block has the globals of the project, in their order");
        Exits(0, "--verify", "--verify");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty);
        Exits(1, "--verify after a change", "--verify");
        Exits(0, "a project without globals");
    }

    private static void Command(string root)
    {
        var converter = TestEnvironment.ConverterExecutable();
        var settings = Path.Combine(root, "project.lfxsettings");
        var output = Path.Combine(root, "generated");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { GlobalGameIo = List() });
        string Exits(int code, string label, params string[] arguments)
        {
            var (actual, text) = Start(converter, root, ["globals", .. arguments]);
            Require(actual == code, $"{label}: exit code {actual}, expected {code}. {text}");
            return text;
        }
        string[] Arguments(string plugin, params string[] more) => ["--project", settings, "--plugin", plugin, "--outdir", output, .. more];
        Exits(1, "--verify without files", Arguments("unity", "--verify"));
        Require(!Directory.Exists(output), "--verify writes nothing");
        foreach (var plugin in GlobalGameIoFiles.Plugins)
        {
            Exits(0, "write " + plugin, Arguments(plugin));
            var (name, text) = GlobalGameIoFiles.Generate(List(), plugin).Single();
            Require(File.ReadAllText(Path.Combine(output, name)) == text && GlobalGameIoFiles.Generate(List().Reverse().ToArray(), plugin).Single().Text == text,
                "the command and the editor write the same bytes, whatever the order of the list: " + plugin);
            Exits(0, "--verify " + plugin, Arguments(plugin, "--verify"));
        }
        var file = Path.Combine(output, "LiberaGlobals.cs");
        var old = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(file, old);
        Exits(0, "nothing to do", Arguments("unity"));
        Require(File.GetLastWriteTimeUtc(file) == old, "an unchanged file is not written again");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { GlobalGameIo = [List()[0] with { Name = "WindVelocity" }, .. List()[1..]] });
        Require(Exits(1, "--verify after a rename", Arguments("unity", "--verify")).Contains("LiberaGlobals.cs"), "a stale file is named");
        Exits(0, "write after a rename", Arguments("unity"));
        Require(!File.ReadAllText(file).Contains("WindDirection") && File.ReadAllText(file).Contains(Wind.ToString("D")), "the old name is gone, the id stays");
        Exits(2, "no plugin", "--project", settings, "--outdir", output);
        Exits(2, "an unknown plugin", Arguments("other"));
        Exits(1, "a missing project", "--project", settings + "x", "--plugin", "c", "--outdir", output);
        File.WriteAllText(settings, """{ "globalGameIo": [ { "name": "Wind", "kind": "inputProperty", "type": "Float" } ] }""");
        Exits(1, "an entry without an id", Arguments("c"));
        ListForAGame(converter, root, settings, Path.Combine(root, "game", "globals.bytes"));
        // An effect with globals converts for every engine, and its packages name them.
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { GlobalGameIo = List() });
        var effect = Path.Combine(root, "storm.lfxproj");
        var package = Path.Combine(root, "storm.lfxp");
        GlobalGameIo.Current = List();
        WriteProject(effect, Both() with { AssetId = Guid.NewGuid() });
        var (stopped, told) = Start(converter, root, "convert", effect, package, "--project", settings);
        var converted = Directory.GetFiles(root, "storm*.lfxp");
        Require(stopped == 0 && converted.Length == 3 && converted.All(path => SpawnableGroupPackageBinary.Deserialize(File.ReadAllBytes(path)).GlobalGameIo.Any(global => global.Name == "WindDirection")), $"convert writes the globals of an effect ({stopped}): {told}");
        foreach (var path in converted) File.Delete(path);
        WriteProject(effect, new GraphSnapshot([Node("InputSignal", Text("name", "Go"))], []) { AssetId = Guid.NewGuid() });
        (stopped, told) = Start(converter, root, "convert", effect, package, "--project", settings);
        Require(stopped == 0 && Directory.GetFiles(root, "storm*.lfxp").Length > 0, $"and still converts one without ({stopped}): {told}");
        // The editor's side: the folders the project names, relative to the settings file.
        var project = ProjectSettings.Empty with { GlobalGameIo = List(), GlobalGameIoFiles = [new("godot", "game/scripts")] };
        ProjectSettingsFile.Save(settings, project);
        Require(GlobalGameIoFiles.WriteOutputs(ProjectSettingsFile.Load(settings), settings).Count == 1 && File.Exists(Path.Combine(root, "game", "scripts", "libera_globals.gd")) &&
            GlobalGameIoFiles.WriteOutputs(project, settings).Count == 0, "the editor writes to the project's folder, once");
    }

    // The declarations stand in for the plugins; each engine's own test compiles or runs its file with the plugin.
    private static void Compiles(string root)
    {
        var list = GlobalGameIo.TypeNames.SelectMany((type, index) => new GlobalGameIoEntry[]
        {
            new(Guid.NewGuid(), "In" + type, GlobalGameIo.InputProperty, type, null, "a note with */ and <b> and \\"),
            new(Guid.NewGuid(), "Fired" + type, GlobalGameIo.InputSignal, index == GlobalGameIo.BoolType ? null : type),
            new(Guid.NewGuid(), "Out" + type, GlobalGameIo.OutputSignal, index == GlobalGameIo.BoolType ? null : type)
        }).Append(new(Guid.NewGuid(), "Color", GlobalGameIo.InputProperty, "Color")).ToArray();
        GlobalGameIo.Validate(list);
        Directory.CreateDirectory(root);
        foreach (var plugin in GlobalGameIoFiles.Plugins) GlobalGameIoFiles.Write(list, plugin, root, verify: false);
        File.WriteAllText(Path.Combine(root, "LiberaGlobalGameIo.h"), """
            #pragma once
            #include <stdint.h>
            struct FGuid { constexpr FGuid(uint32_t, uint32_t, uint32_t, uint32_t) {} };
            struct FLiberaGlobalId { FGuid Id; };
            #include <initializer_list>
            struct FVector2D { double X, Y; }; struct FVector { double X, Y, Z; }; struct FVector4 { double X, Y, Z, W; };
            struct FLinearColor {}; struct FTransform {}; struct UObject {};
            template<class T> struct TArray { TArray(std::initializer_list<T>) {} };
            enum class ELiberaRuntimeResult { Ok, NotReady };
            struct ULiberaGlobals
            {
                static ULiberaGlobals* Get(const UObject*) { return nullptr; }
                ELiberaRuntimeResult SendSignal(FLiberaGlobalId) { return {}; }
                ELiberaRuntimeResult SetPropertyFloat(FLiberaGlobalId, double) { return {}; }
                ELiberaRuntimeResult SetPropertyBool(FLiberaGlobalId, bool) { return {}; }
                ELiberaRuntimeResult SetPropertyColor(FLiberaGlobalId, FLinearColor) { return {}; }
                ELiberaRuntimeResult SetPropertyLocation(FLiberaGlobalId, FVector) { return {}; }
                ELiberaRuntimeResult SetPropertyTransform(FLiberaGlobalId, const FTransform&) { return {}; }
                ELiberaRuntimeResult SetPropertyValues(FLiberaGlobalId, const TArray<double>&) { return {}; }
                ELiberaRuntimeResult SendSignalFloat(FLiberaGlobalId, double) { return {}; }
                ELiberaRuntimeResult SendSignalColor(FLiberaGlobalId, FLinearColor) { return {}; }
                ELiberaRuntimeResult SendSignalLocation(FLiberaGlobalId, FVector) { return {}; }
                ELiberaRuntimeResult SendSignalTransform(FLiberaGlobalId, const FTransform&) { return {}; }
                ELiberaRuntimeResult SendSignalValues(FLiberaGlobalId, const TArray<double>&) { return {}; }
            };
            """);
        File.WriteAllText(Path.Combine(root, "a.cpp"), "#include \"LiberaGlobals.generated.h\"\n#include \"libera_globals.h\"\nauto Use(const UObject* World) { LiberaGlobals::SetInFloat(World, 1.0); (void)LiberaGlobals::Outputs::OutFloat; return LiberaGlobals::SetInWorldPosition(World, FVector{}); }\n");
        File.WriteAllText(Path.Combine(root, "b.c"), "#include \"libera_globals.h\"\nLiberaResult use(LiberaGlobalIoHandle g) { LiberaGlobalFire_FiredBool(g); return LiberaGlobalSet_InFloat(g, 1.0); }\n");
        var sdk = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core", "include"); // the C ABI itself, not a stand-in
        if (Find("g++", "clang++") is { } cpp && Find("gcc", "clang") is { } c)
        {
            var (code, text) = Start(cpp, root, "-std=c++17", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-unused-const-variable", "-Wno-unused-variable", "-fsyntax-only", "-I.", "-I" + sdk, "a.cpp");
            Require(code == 0, "the C++ files compile: " + text);
            (code, text) = Start(c, root, "-std=c99", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-unused-const-variable", "-Wno-unused-variable", "-fsyntax-only", "-I.", "-I" + sdk, "b.c");
            Require(code == 0, "the C file compiles: " + text);
        }
        else TestEnvironment.Skip("cpp-compiler", "no g++/gcc or clang on PATH: the generated C and C++ files were not compiled");

        var project = Path.Combine(root, "cs");
        Directory.CreateDirectory(project);
        File.Move(Path.Combine(root, "LiberaGlobals.cs"), Path.Combine(project, "LiberaGlobals.cs"));
        File.WriteAllText(Path.Combine(project, "Globals.csproj"), """
            <Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><TargetFramework>net10.0</TargetFramework><LangVersion>9.0</LangVersion>
            <TreatWarningsAsErrors>true</TreatWarningsAsErrors><GenerateDocumentationFile>true</GenerateDocumentationFile><NoWarn>CS1591</NoWarn></PropertyGroup></Project>
            """);
        File.WriteAllText(Path.Combine(project, "Stubs.cs"), """
            namespace UnityEngine { public struct Vector2 { public float x, y; } public struct Vector3 { public float x, y, z; } public struct Vector4 { public float x, y, z, w; } public struct Color { } public struct Matrix4x4 { } }
            namespace LiberaFx.Unity
            {
                using UnityEngine;
                public enum NativeResult { Success }
                public readonly struct LiberaFxGlobalId { public LiberaFxGlobalId(string id) { System.Guid.Parse(id); } }
                public static class LiberaFxGlobals
                {
                    public static NativeResult SendSignal(LiberaFxGlobalId id) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, float value) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, bool value) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, Color value) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, Vector3 value) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, Matrix4x4 value) => default;
                    public static NativeResult SetProperty(LiberaFxGlobalId id, double[] value) => default;
                    public static NativeResult SendSignal(LiberaFxGlobalId id, float value) => default;
                    public static NativeResult SendSignal(LiberaFxGlobalId id, Color value) => default;
                    public static NativeResult SendSignal(LiberaFxGlobalId id, Vector3 value) => default;
                    public static NativeResult SendSignal(LiberaFxGlobalId id, Matrix4x4 value) => default;
                    public static NativeResult SendSignal(LiberaFxGlobalId id, double[] value) => default;
                }
            }
            """);
        var (result, output) = Start("dotnet", project, "build", "-nologo", "-nodeReuse:false", "-m:2");
        Require(result == 0, "the C# file compiles: " + output);
        // Which call each type of value takes.
        string Line(string plugin, string start) => GlobalGameIoFiles.Generate(list, plugin).Single().Text.Split('\n').SkipWhile(line => !line.Contains(start)).Skip(plugin switch { "unity" => 0, "godot" => 1, "c" => 2, _ => 3 }).First();
        Require(Line("unreal", "SetInVector3(").Contains("SetPropertyValues(InVector3, {Value.X, Value.Y, Value.Z})") && Line("unreal", "SetInWorldPosition(").Contains("SetPropertyLocation(InWorldPosition, Value)") &&
            Line("unreal", "SendFiredMatrix(").Contains("SendSignalTransform(FiredMatrix, Value)") && Line("unreal", "SendFiredBool(").Contains("SendSignal(FiredBool)") &&
            Line("unity", "SetInVector3(").Contains("SetProperty(InVector3, new double[] { value.x, value.y, value.z })") && Line("unity", "SetInWorldPosition(").Contains("SetProperty(InWorldPosition, value)") &&
            Line("godot", "func set_in_world_position(").Contains("LiberaFxGlobals.set_property(ID_InWorldPosition, value)") && Line("godot", "func send_fired_bool(").Contains("LiberaFxGlobals.send_signal(ID_FiredBool)") &&
            Line("c", "LiberaGlobalSet_InWorldPosition(").Contains(", 0u, value, 3u)") && Line("c", "LiberaGlobalFire_FiredMatrix(").Contains(", 5u, value, 16u)"),
            "a World Position and a Matrix are in the engine's world, other values are their numbers");
        string Named(string name) => GlobalGameIoFiles.Generate([new(Guid.NewGuid(), name, GlobalGameIo.InputProperty, "Float")], "godot").Single().Text;
        Require(Named("HDRColor").Contains("func set_hdr_color(") && Named("Wind_X2").Contains("func set_wind_x2(") && Named("Script").Contains("func set_script_("), "GDScript has snake_case functions, none with the name of an object's own");
        GlobalGameIoEntry[] twins = [new(Guid.NewGuid(), "WindX", GlobalGameIo.InputProperty, "Float"), new(Guid.NewGuid(), "Wind_X", GlobalGameIo.InputProperty, "Float")];
        Refuses("two names that are one in GDScript", "set_wind_x", () => GlobalGameIoFiles.Generate(twins, "godot"));
        Require(GlobalGameIoFiles.Generate(twins, "unity").Count == 1, "and two in the other languages");
        // A name that is gone stops the build.
        File.WriteAllText(Path.Combine(project, "Use.cs"), "class Use { static void Run() => LiberaGlobals.SetRenamed(1); }");
        (result, output) = Start("dotnet", project, "build", "-nologo", "-nodeReuse:false", "-m:2");
        Require(result != 0 && output.Contains("SetRenamed"), "code that uses a name that is gone does not compile");

        static string? Find(params string[] names) => names.SelectMany(name => (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator)
            .Where(directory => directory.Length > 0).Select(directory => Path.Combine(directory, OperatingSystem.IsWindows() ? name + ".exe" : name))).FirstOrDefault(File.Exists);
    }
}
