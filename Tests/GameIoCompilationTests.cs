using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

public static class GameIoCompilationTests
{
    public static void Run()
    {
        var authoringKinds = GraphNodeDefinition.AuthoringCore.Select(item => item.Kind).ToHashSet();
        Require(authoringKinds.IsSupersetOf([
                    GraphNodeKind.InputProperty, GraphNodeKind.InputSignal,
                    GraphNodeKind.OutputProperty, GraphNodeKind.OutputSignal,
                    new GraphNodeKind("OwnerMatrix")]) &&
                GraphNodeDefinition.AuthoringCore.All(item => !item.IsInternalRuntime),
            "The public Game I/O nodes must be discoverable without exposing runtime lowering nodes.");
        var inputProperty = Node(GraphNodeKind.InputProperty, ("name", "position"), ("valueType", 2));
        var inputSignal = Node(GraphNodeKind.InputSignal, ("name", "trigger"));
        var color = Node(GraphNodeDefinition.All.Single(item => item.TypeName == "Color"));
        var outputProperty = Node(GraphNodeKind.OutputProperty, ("name", "tint"), ("valueType", 4));
        var outputSignal = Node(GraphNodeKind.OutputSignal, ("name", "finished"));
        var graph = new GraphSnapshot(
            [inputProperty, inputSignal, color, outputProperty, outputSignal],
            [
                new(color.Id, outputProperty.Id, "value"),
                new(inputSignal.Id, outputSignal.Id, "signal", "then")
            ]);

        NameIdTests.Run(names => new([.. names.Select(name => Node(GraphNodeKind.InputSignal, ("name", name)))], []));

        GraphValidator.Validate(graph);
        var effectiveOutput = GameIoSchema.Effective(
            GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.OutputProperty),
            outputProperty.Parameters);
        Require(effectiveOutput.GetInputPortType("value") == "Color",
            "The selected property type must update the visible input port.");

        var program = VfxProgram.Compile(graph);
        Require(
                program.GameIoPorts.Select(port => port.Name).SequenceEqual(
                    ["position", "trigger", "tint", "finished"]) &&
                program.GameIoPorts[0].Width == 3 &&
                program.GameIoPorts[2].Width == 4 && program.GameIoPorts[2].IsColor,
            "Root Game I/O descriptors must preserve names, direction, width, and Color identity.");
        var binary = program.ToBinary();
        var metadataOffset = LfxbReader.TailOffset(binary);
        Require(BinaryPrimitives.ReadUInt16LittleEndian(binary.AsSpan(4)) == LiberaFx.Models.FormatVersions.VfxProgram &&
                binary.AsSpan(metadataOffset).IndexOf("LFIO"u8) >= 0,
            "Standalone Game I/O metadata follows the instruction records.");
        var jsonOptions = new JsonSerializerOptions(JsonSerializerDefaults.Web)
        {
            Converters = { new JsonStringEnumConverter() }
        };
        var compileMetadata = JsonSerializer.Serialize(new { gameIoPorts = program.GameIoPorts }, jsonOptions);
        Require(compileMetadata.Contains("\"kind\":\"OutputProperty\"", StringComparison.Ordinal) &&
                compileMetadata.Contains("\"name\":\"finished\"", StringComparison.Ordinal),
            "MCP compile metadata must expose named Game I/O descriptors.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_GAMEIO_BYTECODE") is { Length: > 0 } bytecodePath)
            File.WriteAllBytes(bytecodePath, binary);

        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.GameIoPorts.Select(PortShape).SequenceEqual(program.GameIoPorts.Select(PortShape)) &&
                BinaryPrimitives.ReadUInt16LittleEndian(package.ParentBytecode.AsSpan(4)) == LiberaFx.Models.FormatVersions.VfxProgram,
            "Spawnable package output must preserve root Game I/O metadata.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES") is { Length: > 0 } fixtureDirectory)
        {
            Directory.CreateDirectory(fixtureDirectory);
            var persistentPackage = package with { AutoDestroyWhenIdle = false };
            File.WriteAllBytes(Path.Combine(fixtureDirectory, "RootGameIo.lfxp"),
                SpawnableGroupPackageBinary.Serialize(persistentPackage));
            WriteScriptActionFixture(fixtureDirectory);
            WriteStartSignalFixture(fixtureDirectory, "StartSignal.lfxp", autoDestroy: false);
            WriteStartSignalFixture(fixtureDirectory, "StartSignalOver.lfxp", autoDestroy: true);
            WriteManyStartSignalsFixture(fixtureDirectory);
            WriteReattachFixture(fixtureDirectory);
        }
        var spawnableDefinition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.SpawnableGroup);
        var templateWithGameIo = new GraphNodeSnapshot(Guid.NewGuid(), spawnableDefinition.Kind,
            spawnableDefinition.Name, 0, 0, spawnableDefinition.PortType, spawnableDefinition.PortCategory,
            ChildGraph: new GraphSnapshot([inputProperty], []));
        // #369: InnerGameIoTests has the rest.
        Require(SpawnableGroupPackage.Compile(new GraphSnapshot([templateWithGameIo], [])).GameIoPorts.Count == 1,
            "Named Game I/O inside a Spawnable Group is a port of the effect.");
        VerifyMatrixPorts();
        VerifyWorldPosition();
        WritePlacesFixture(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        ParticleSignalTests.WriteFixture(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        SignalPropertyTests.WriteBindingFixture(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        SystemSeedTests.WriteFixture(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        GlobalGameIoTests.WriteEngineFixture(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        VerifyOwnerMatrixAnywhere();
        VerifySpawnInputMatrixNested();
        VerifyInstancePorts();
        VerifySignalValues();
        InstanceLimitFixtures.Write(Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES"));
        VerifyCurrentCamera();

        var duplicate = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == outputSignal.Id
                ? node with
                {
                    Parameters = node.Parameters!.Select(parameter => parameter.Id == "name"
                        ? parameter with { Value = JsonSerializer.SerializeToElement("trigger") }
                        : parameter).ToArray()
                }
                : node).ToArray()
        };
        RequireInvalid(() => _ = VfxProgram.Compile(duplicate),
            "Duplicate Game I/O port names must be rejected.");
        var groupDefinition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.GraphGroup);
        var nestedGroup = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.GraphGroup, "Group", 0, 0,
            groupDefinition.PortType, groupDefinition.PortCategory,
            ChildGraph: new GraphSnapshot([inputProperty], []));
        GraphValidator.Validate(new GraphSnapshot([nestedGroup], []));
        Require(VfxProgram.Compile(new GraphSnapshot([nestedGroup], [])).GameIoPorts.Count == 1, "Game I/O in a Graph Group is a port of the effect.");
    }

    private static void WriteScriptActionFixture(string fixtureDirectory)
    {
        var trigger = Node(GraphNodeKind.InputSignal, ("name", "trigger"));
        var action = Node(GraphNodeKind.OutputSignal, ("name", "action.sample"));
        var reply = Node(GraphNodeKind.InputProperty, ("name", "reply"), ("valueType", 0));
        var observed = Node(GraphNodeKind.OutputProperty, ("name", "observed"), ("valueType", 0));
        var graph = new GraphSnapshot([trigger, action, reply, observed],
        [
            new(trigger.Id, action.Id, "signal", "then"),
            new(reply.Id, observed.Id, "value", "value")
        ]) { AutoDestroyWhenIdle = false };
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "ScriptAction.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    // An Output Signal "born" sent at time 0, by the start step. With autoDestroy the effect is over with it.
    private static void WriteStartSignalFixture(string fixtureDirectory, string file, bool autoDestroy)
    {
        var start = Node(new GraphNodeKind("OnStart"));
        var born = Node(GraphNodeKind.OutputSignal, ("name", "born"));
        WriteFixture(fixtureDirectory, file, new GraphSnapshot([start, born], [new(start.Id, born.Id, "signal", "then")]) { AutoDestroyWhenIdle = autoDestroy });
    }

    // 150 Output Signals at time 0, more than the 128 unread events a host advances with. A Sequence has 32 places at most.
    private static void WriteManyStartSignalsFixture(string fixtureDirectory)
    {
        var start = Node(new GraphNodeKind("OnStart"));
        var all = Node(new GraphNodeKind("Sequence"), ("outputs", 5));
        var nodes = new List<GraphNodeSnapshot> { start, all };
        var connections = new List<GraphConnectionSnapshot> { new(start.Id, all.Id, "signal", "then") };
        for (var part = 0; part < 5; part++)
        {
            var branch = Node(new GraphNodeKind("Sequence"), ("outputs", 30));
            nodes.Add(branch);
            connections.Add(new(all.Id, branch.Id, "signal", SequenceSchema.OutputId(part)));
            for (var place = 0; place < 30; place++)
            {
                var signal = Node(GraphNodeKind.OutputSignal, ("name", $"born{part * 30 + place}"));
                nodes.Add(signal);
                connections.Add(new(branch.Id, signal.Id, "signal", SequenceSchema.OutputId(place)));
            }
        }
        WriteFixture(fixtureDirectory, "ManyStartSignals.lfxp", new GraphSnapshot([.. nodes], [.. connections]) { AutoDestroyWhenIdle = false });
    }

    // What the game hears of a jump of the owner: Signal "jumped" and Property "kind"; "trigger" answers "heard".
    private static void WriteReattachFixture(string fixtureDirectory)
    {
        var jump = Node(new GraphNodeKind("OwnerDiscontinuity"));
        var jumped = Node(GraphNodeKind.OutputSignal, ("name", "jumped"));
        var kind = Node(GraphNodeKind.OutputProperty, ("name", "kind"), ("valueType", 0));
        var trigger = Node(GraphNodeKind.InputSignal, ("name", "trigger"));
        var heard = Node(GraphNodeKind.OutputSignal, ("name", "heard"));
        WriteFixture(fixtureDirectory, "Reattach.lfxp", new GraphSnapshot([jump, jumped, kind, trigger, heard],
        [
            new(jump.Id, jumped.Id, "signal", "then"),
            new(jump.Id, kind.Id, "value", "kind"),
            new(trigger.Id, heard.Id, "signal", "then")
        ]) { AutoDestroyWhenIdle = false });
    }

    private static void WriteFixture(string fixtureDirectory, string file, GraphSnapshot graph) =>
        File.WriteAllBytes(Path.Combine(fixtureDirectory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));

    private static void VerifyCurrentCamera()
    {
        var camera = Node(new GraphNodeKind("CurrentCamera"));
        var axes = Node(new GraphNodeKind("MatrixAxes"));
        var position = Node(GraphNodeKind.OutputProperty, ("name", "cameraPosition"), ("valueType", 2));
        var forward = Node(GraphNodeKind.OutputProperty, ("name", "cameraForward"), ("valueType", 2));
        var valid = Node(GraphNodeKind.OutputProperty, ("name", "cameraValid"), ("valueType", 0));
        var graph = new GraphSnapshot([camera, axes, position, forward, valid],
        [
            new(camera.Id, axes.Id, "matrix", "matrix"),
            new(axes.Id, position.Id, "value", "translation"),
            new(axes.Id, forward.Id, "value", "zAxis"),
            new(camera.Id, valid.Id, "value", "valid")
        ]) { AutoDestroyWhenIdle = false };
        var package = SpawnableGroupPackage.Compile(graph);
        var input = package.GameIoPorts.Single(port => port.Name == GameIoSchema.CurrentCameraProperty);
        Require(input.NodeId == camera.Id && input.Kind == GameIoPortKind.InputProperty && input.Width == 16 &&
                input.RuntimeNodeIds?.Count == 4 && input.RuntimeNodeIds.Distinct().Count() == 4,
            "Current Camera must bind a host-sampled Matrix lowered to four rows.");
        var validPort = package.GameIoPorts.Single(port => port.Name == GameIoSchema.CurrentCameraValidProperty);
        Require(validPort.Kind == GameIoPortKind.InputProperty && validPort.Width == 1 &&
                validPort.RuntimeNodeIds?.Single() == validPort.NodeId && validPort.NodeId != camera.Id,
            "Current Camera Valid must be a separate host-sampled Float.");
        var lowered = GameIoSchema.Lower(graph).Graph;
        Require(lowered.Nodes.Single(node => node.Id == camera.Id).Kind == GraphNodeKind.InputProperty &&
                lowered.Connections.Single(edge => edge.TargetNodeId == valid.Id).SourceNodeId == validPort.NodeId,
            "Current Camera lowers to an ordinary Matrix input and a Valid value.");
        RequireInvalid(() => SpawnableGroupPackage.Compile(graph with { Nodes = [.. graph.Nodes, Node(camera.Kind)] }),
            "Current Camera cannot register two samplers.");
        // #94 named views: every camera also declares Projection (4) and Cut (1); another view appends ".View".
        Require(package.GameIoPorts.Single(port => port.Name == GameIoSchema.CurrentCameraProjectionProperty).Width == 4 &&
                package.GameIoPorts.Single(port => port.Name == GameIoSchema.CurrentCameraCutProperty).Width == 1,
            "Current Camera declares Projection and Cut.");
        var menu = Node(camera.Kind, ("view", "Menu")); // a name like any other
        var menuHeight = Node(GraphNodeKind.OutputProperty, ("name", "menuProjection"), ("valueType", 3));
        var withMenu = graph with
        {
            Nodes = [.. graph.Nodes, menu, menuHeight],
            Connections = [.. graph.Connections, new(menu.Id, menuHeight.Id, "value", "projection")]
        };
        var menuPorts = SpawnableGroupPackage.Compile(withMenu).GameIoPorts.Select(port => port.Name).ToHashSet();
        Require(menuPorts.SetEquals(new[] { "__LFX_CAMERA", "__LFX_CAMERA_VALID", "__LFX_CAMERA_PROJECTION", "__LFX_CAMERA_CUT",
                    "__LFX_CAMERA.Menu", "__LFX_CAMERA_VALID.Menu", "__LFX_CAMERA_PROJECTION.Menu", "__LFX_CAMERA_CUT.Menu",
                    "cameraPosition", "cameraForward", "cameraValid", "menuProjection" }),
            "A Menu camera beside the Game camera declares its own named view: " + string.Join(", ", menuPorts));
        RequireInvalid(() => SpawnableGroupPackage.Compile(graph with { Nodes = [.. graph.Nodes, Node(camera.Kind, ("view", "Bad view!"))] }),
            "A view name is letters, digits or '_'.");
        RequireInvalid(() => SpawnableGroupPackage.Compile(graph with { Nodes = [.. graph.Nodes, Node(GraphNodeKind.InputProperty, ("name", "__LFX_CAMERA_CUT.X"), ("valueType", 0))] }),
            "Camera property names are reserved.");
        var fixtureDirectory = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
        if (!string.IsNullOrEmpty(fixtureDirectory))
        {
            Directory.CreateDirectory(fixtureDirectory);
            File.WriteAllBytes(Path.Combine(fixtureDirectory, "CurrentCamera.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        }
    }

    private static void VerifyMatrixPorts()
    {
        var owner = Node(new GraphNodeKind("OwnerMatrix"));
        var local = Node(GraphNodeKind.InputProperty, ("name", "local"), ("valueType", 5));
        var multiply = Node(new GraphNodeKind("MatrixMultiply"));
        var world = Node(GraphNodeKind.OutputProperty, ("name", "world"), ("valueType", 5));
        // #144: a Matrix Input Property is 4x4 and Owner Matrix 3x4; To Matrix 3x4 makes the multiply 3x4.
        var affine = Node(new GraphNodeKind("ToMatrix3x4"));
        var graph = new GraphSnapshot([owner, local, affine, multiply, world],
        [
            new(owner.Id, multiply.Id, "parent", "value"),
            new(local.Id, affine.Id, "matrix", "value"),
            new(affine.Id, multiply.Id, "local", "value"),
            new(multiply.Id, world.Id, "value", "value")
        ]);
        GraphValidator.Validate(graph);
        var program = VfxProgram.Compile(graph);
        Require(program.GameIoPorts.Count == 3 &&
                program.GameIoPorts.All(port => port.Width == 16 &&
                    port.RuntimeNodeIds?.Count == 4) &&
                program.GameIoPorts.Select(port => port.Kind).SequenceEqual([
                    GameIoPortKind.OwnerMatrix, GameIoPortKind.InputProperty, GameIoPortKind.OutputProperty]),
            "Owner Matrix and Matrix Properties must each bind all four runtime rows.");
        var bytecodePath = Environment.GetEnvironmentVariable("LIBERAFX_GAMEIO_MATRIX_BYTECODE");
        if (!string.IsNullOrWhiteSpace(bytecodePath))
            File.WriteAllBytes(bytecodePath, program.ToBinary());
        var fixtureDirectory = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
        {
            Directory.CreateDirectory(fixtureDirectory);
            File.WriteAllBytes(Path.Combine(fixtureDirectory, "RootMatrixGameIo.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                    graph with { AutoDestroyWhenIdle = false })));
        }
    }

    // #290: places that the game sets and reads back, in an effect whose origin is its owner's place. "where" is a World
    // Position, "point" a plain Vector3 and "frame" a Matrix, each also given back as "...Out"; "relative" is "where" as the
    // effect sees it and "owner" its Owner Matrix, both relative to the origin.
    private static void WritePlacesFixture(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder)) return;
        GraphNodeSnapshot Port(GraphNodeKind kind, string name, int type) => Node(kind, ("name", name), ("valueType", type));
        var where = Port(GraphNodeKind.InputProperty, "where", 7);
        var whereOut = Port(GraphNodeKind.OutputProperty, "whereOut", 7);
        var relative = Port(GraphNodeKind.OutputProperty, "relative", 2);
        var point = Port(GraphNodeKind.InputProperty, "point", 2);
        var pointOut = Port(GraphNodeKind.OutputProperty, "pointOut", 2);
        var frame = Port(GraphNodeKind.InputProperty, "frame", 5);
        var frameOut = Port(GraphNodeKind.OutputProperty, "frameOut", 5);
        var owner = Node(new GraphNodeKind("OwnerMatrix"));
        var ownerOut = Port(GraphNodeKind.OutputProperty, "owner", 5);
        var graph = new GraphSnapshot([where, whereOut, relative, point, pointOut, frame, frameOut, owner, ownerOut],
        [
            new(where.Id, whereOut.Id, "value", "value"), new(where.Id, relative.Id, "value", "value"),
            new(point.Id, pointOut.Id, "value", "value"), new(frame.Id, frameOut.Id, "value", "value"),
            new(owner.Id, ownerOut.Id, "value", "value")
        ]) { AutoDestroyWhenIdle = false };
        GraphValidator.Validate(graph);
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "Places.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    // #144 stage 5: a World Position property is a Float3 the runtime keeps relative to the instance origin. The fixture
    // echoes it as World Position (absolute again) and as a plain Vector3 (the relative value inside the effect).
    private static void VerifyWorldPosition()
    {
        var target = Node(GraphNodeKind.InputProperty, ("name", "target"), ("valueType", 7));
        var echo = Node(GraphNodeKind.OutputProperty, ("name", "echo"), ("valueType", 7));
        var relative = Node(GraphNodeKind.OutputProperty, ("name", "relative"), ("valueType", 2));
        // The effect reads Owner Matrix, so its origin is the owner's position.
        var owner = Node(new GraphNodeKind("OwnerMatrix"));
        var ownerOut = Node(GraphNodeKind.OutputProperty, ("name", "ownerOut"), ("valueType", 5));
        var graph = new GraphSnapshot([target, echo, relative, owner, ownerOut],
        [
            new(target.Id, echo.Id, "value", "value"),
            new(target.Id, relative.Id, "value", "value"),
            new(owner.Id, ownerOut.Id, "value", "value")
        ]) { AutoDestroyWhenIdle = false };
        GraphValidator.Validate(graph);
        Require(GameIoSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.InputProperty),
                target.Parameters).GetOutputPortType("value") == "FloatX3",
            "A World Position property must show a Vector3 port.");
        var program = VfxProgram.Compile(graph);
        var vectors = program.GameIoPorts.Where(port => port.Width == 3).ToArray();
        Require(vectors.Length == 3 && vectors.Select(port => port.IsWorld).SequenceEqual([true, true, false]),
            "World Position ports must be Float3 ports flagged World; a Vector3 property is not.");
        var binary = program.ToBinary();
        var lfio = binary.AsSpan(LfxbReader.TailOffset(binary)).IndexOf("LFIO"u8) + LfxbReader.TailOffset(binary);
        Require(lfio >= LfxbReader.TailOffset(binary) && binary[lfio + 8 + 66] == 2,
            "The LFIO flags byte must carry bit 1 (World) for a World Position port.");
        var fixtureDirectory = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
        if (!string.IsNullOrWhiteSpace(fixtureDirectory))
        {
            Directory.CreateDirectory(fixtureDirectory);
            File.WriteAllBytes(Path.Combine(fixtureDirectory, "WorldPosition.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            InitialValueTests.WriteFixture(fixtureDirectory);
        }
        VerifyWorldAnchored(fixtureDirectory);
    }

    // #144 stage 5 / #92: an effect that reads Owner Matrix (so O is the owner) with a CPU system whose Emitter and Draw
    // Matrices are unconnected: the system stays at the world origin. Its Draw Matrix reads the reserved World property.
    private static void VerifyWorldAnchored(string? fixtureDirectory)
    {
        var fountain = LiberaFx.Services.Samples.ParticleSamples.Create("CpuFountain");
        var system = fountain.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        var owner = fountain.Nodes.Single(node => OwnerMatrixLowering.IsNode(node.Kind));
        var output = Node(GraphNodeKind.OutputProperty, ("name", "owner"), ("valueType", 5));
        var graph = fountain with
        {
            Nodes = fountain.Nodes.Append(output).ToArray(),
            Connections = fountain.Connections.Where(edge => edge.TargetNodeId != system.Id ||
                    edge.TargetPortId is not ("emitterMatrix" or "drawMatrix"))
                .Append(new(owner.Id, output.Id, "value", "value")).ToArray(),
            AutoDestroyWhenIdle = false
        };
        var lowered = OwnerMatrixLowering.Lower(graph);
        Require(lowered.Nodes.Any(node => node.Kind == GraphNodeKind.InputProperty && node.Name == WorldOriginLowering.PortName) &&
                lowered.Connections.Any(edge => edge.TargetNodeId == system.Id && edge.TargetPortId == "drawMatrix"),
            "An unconnected Draw Matrix in an effect that reads Owner Matrix must read the world identity.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.GameIoPorts.Any(port => port.Name == WorldOriginLowering.PortName && port.IsWorld && port.Width == 16),
            "The world identity is a reserved World matrix property.");
        // Without Owner Matrix nothing is rewritten (O stays at the world origin).
        var plain = LiberaFx.Services.Samples.ParticleSamples.Create("CpuFountain");
        var plainSystem = plain.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        plain = plain with { Connections = plain.Connections.Where(edge => edge.TargetNodeId != plainSystem.Id ||
                edge.TargetPortId is not ("emitterMatrix" or "drawMatrix")).ToArray(),
            Nodes = plain.Nodes.Where(node => !OwnerMatrixLowering.IsNode(node.Kind)).ToArray() };
        Require(!OwnerMatrixLowering.Lower(plain).Nodes.Any(node => node.Name == WorldOriginLowering.PortName),
            "An effect that reads no Owner Matrix keeps its placements.");
        if (string.IsNullOrWhiteSpace(fixtureDirectory)) return;
        Directory.CreateDirectory(fixtureDirectory);
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "WorldAnchored.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        // The system's Draw Matrix rows (CpuEmitterMatrixLowering ids), for the native test to read.
        var rows = Enumerable.Range(0, 4).SelectMany(row => new Guid(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"LiberaFx.cpu-emitter.v1:{system.Id:D}:draw-row{row}")).AsSpan(0, 16), true)
            .ToByteArray(bigEndian: true)).ToArray();
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "WorldAnchored.rows"), rows);
    }

    // Owner Matrix may be placed any number of times, in Graph Groups and Spawnable Groups (#92).
    private static void VerifyOwnerMatrixAnywhere()
    {
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
            graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
        var first = Node(new GraphNodeKind("OwnerMatrix"));
        var second = Node(new GraphNodeKind("OwnerMatrix"));
        var a = Node(GraphNodeKind.OutputProperty, ("name", "a"), ("valueType", 5));
        var b = Node(GraphNodeKind.OutputProperty, ("name", "b"), ("valueType", 5));
        var innerOwner = Node(new GraphNodeKind("OwnerMatrix"));
        var groupOutput = Node(new GraphNodeKind("GroupOutputMatrix"));
        var group = Node(GraphNodeKind.GraphGroup) with
        {
            ChildGraph = new([innerOwner, groupOutput], [new(innerOwner.Id, groupOutput.Id, null, "value")])
        };
        var graph = new GraphSnapshot([first, second, group, a, b],
        [
            new(second.Id, a.Id, "value", "value"),
            new(group.Id, b.Id, "value", GroupBoundarySchema.OutputPortId(groupOutput.Id))
        ]);
        GraphValidator.Validate(graph);
        var lowered = OwnerMatrixLowering.Lower(graph);
        Require(All(lowered).Count(node => OwnerMatrixLowering.IsNode(node.Kind)) == 1 &&
                lowered.Nodes.Any(node => node.Id == first.Id),
            "Owner Matrix nodes must lower to the first root node.");
        var program = VfxProgram.Compile(graph);
        Require(program.GameIoPorts.Count(port => port.Kind == GameIoPortKind.OwnerMatrix) == 1,
            "Several Owner Matrix nodes must share one runtime port.");

        // Inside a Spawnable Group the owner arrives through four Live rows.
        var start = Node(new GraphNodeKind("OnStart"));
        var spawnOwner = Node(new GraphNodeKind("OwnerMatrix"));
        var axes = Node(new GraphNodeKind("MatrixAxes"));
        var position = Node(new GraphNodeKind("SpawnOutputVector3"));
        var spawnable = Node(GraphNodeKind.SpawnableGroup) with
        {
            ChildGraph = new([spawnOwner, axes, position],
                [new(spawnOwner.Id, axes.Id, "matrix", "value"), new(axes.Id, position.Id, "a", "translation")])
        };
        var spawnGraph = new GraphSnapshot([start, spawnable], [new(start.Id, spawnable.Id, "spawn", "then")]);
        GraphValidator.Validate(spawnGraph);
        var loweredSpawn = OwnerMatrixLowering.Lower(spawnGraph);
        var rows = loweredSpawn.Nodes.Single(node => node.Id == spawnable.Id).ChildGraph!.Nodes
            .Where(node => SpawnableGroupSchema.IsInput(node.Kind)).ToArray();
        Require(rows.Length == 4 && rows.All(SpawnableGroupSchema.IsLive) &&
                loweredSpawn.Nodes.Count(node => OwnerMatrixLowering.IsNode(node.Kind)) == 1 &&
                All(loweredSpawn).Count(node => OwnerMatrixLowering.IsNode(node.Kind)) == 1,
            "A Spawnable Group's Owner Matrix must read the root port through four Live rows.");
        var package = SpawnableGroupPackage.Compile(spawnGraph);
        Require(package.GameIoPorts.Count(port => port.Kind == GameIoPortKind.OwnerMatrix) == 1,
            "The Spawnable Group package must expose one Owner Matrix port.");
    }

    private static void VerifySpawnInputMatrixNested()
    {
        // root -> Spawnable -> Spawnable: a Matrix wire on each group, four Vector4 rows underneath.
        var owner = Node(new GraphNodeKind("OwnerMatrix"));
        var start = Node(new GraphNodeKind("OnStart"));
        var outerInput = Node(new GraphNodeKind(SpawnInputMatrixLowering.KindName));
        var innerInput = Node(new GraphNodeKind(SpawnInputMatrixLowering.KindName), ("bindingMode", 1));
        var innerStart = Node(new GraphNodeKind("OnStart"));
        var axes = Node(new GraphNodeKind("MatrixAxes"));
        var position = Node(new GraphNodeKind("SpawnOutputVector3"));
        var inner = Node(GraphNodeKind.SpawnableGroup) with
        {
            ChildGraph = new([innerInput, axes, position],
                [new(innerInput.Id, axes.Id, "matrix"), new(axes.Id, position.Id, "a", "translation")])
        };
        var outer = Node(GraphNodeKind.SpawnableGroup) with
        {
            ChildGraph = new([outerInput, innerStart, inner],
                [new(innerStart.Id, inner.Id, "spawn", "then"),
                 new(outerInput.Id, inner.Id, SpawnableGroupSchema.PortId(innerInput.Id))])
        };
        var graph = new GraphSnapshot([owner, start, outer],
            [new(start.Id, outer.Id, "spawn", "then"), new(owner.Id, outer.Id, SpawnableGroupSchema.PortId(outerInput.Id), "value")]);
        GraphValidator.Validate(graph);
        var lowered = OwnerMatrixLowering.Lower(graph);
        var outerChild = lowered.Nodes.Single(node => node.Id == outer.Id).ChildGraph!;
        var innerChild = outerChild.Nodes.Single(node => node.Id == inner.Id).ChildGraph!;
        GraphNodeSnapshot[] Inputs(GraphSnapshot child) => child.Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Kind)).ToArray();
        Require(Inputs(outerChild) is { Length: 4 } outerRows && outerRows.All(row => row.PortType == "FloatX4" && !SpawnableGroupSchema.IsLive(row)) &&
                Inputs(innerChild) is { Length: 4 } innerRows && innerRows.All(row => row.PortType == "FloatX4" && SpawnableGroupSchema.IsLive(row)),
            "A Spawn Input (Matrix) must lower to four Vector4 rows that keep its binding mode, at every depth.");
        Require(!lowered.Nodes.Concat(outerChild.Nodes).Concat(innerChild.Nodes).Any(node => SpawnInputMatrixLowering.IsNode(node.Kind)),
            "No Spawn Input (Matrix) may reach the compiler.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.Templates.Count == 2, "Both nested Spawnable Groups must compile.");

        // Unconnected, the rows are identity and the graph still compiles.
        var loose = new GraphSnapshot([start, outer with { ChildGraph = outer.ChildGraph! with
            { Connections = [new(innerStart.Id, inner.Id, "spawn", "then")] } }], [new(start.Id, outer.Id, "spawn", "then")]);
        GraphValidator.Validate(loose);
        Require(SpawnableGroupPackage.Compile(loose).Templates.Count == 2, "An unconnected Spawn Input (Matrix) must compile as identity.");
    }

    private static string PortShape(GameIoPort port) =>
        $"{port.NodeId:D}:{port.Name}:{port.Kind}:{port.Width}:{port.IsColor}:" +
        string.Join(",", port.RuntimeNodeIds ?? []);

    private static void VerifyInstancePorts()
    {
        var input = Node(new GraphNodeKind("InstanceInputProperty"), ("name", "speed"));
        var output = Node(new GraphNodeKind("InstanceOutputProperty"), ("name", "result"));
        var signal = Node(new GraphNodeKind("InstanceInputSignal"), ("name", "ping"));
        var response = Node(new GraphNodeKind("InstanceOutputSignal"), ("name", "pong"));
        var matrix = Node(new GraphNodeKind("InstanceInputProperty"), ("name", "matrix"), ("valueType", 5));
        var matrixOutput = Node(new GraphNodeKind("InstanceOutputProperty"), ("name", "matrixResult"), ("valueType", 5));
        var child = new GraphSnapshot([input, output, signal, response, matrix, matrixOutput],
            [new(input.Id, output.Id, "value", "value"), new(signal.Id, response.Id, "signal", "then"),
             new(matrix.Id, matrixOutput.Id, "value", "value")]);
        var spawnable = Node(GraphNodeKind.SpawnableGroup) with { ChildGraph = child };
        var spawn = Node(GraphNodeKind.InputSignal, ("name", "spawn"));
        var graph = new GraphSnapshot([spawn, spawnable], [new(spawn.Id, spawnable.Id, "spawn", "then")])
            { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.GameIoPorts.Count == 1 && package.GameIoPorts[0].Name == "spawn" &&
            package.Templates.Count == 1 && package.Templates[0].Bytecode.Length > 0,
            "Dedicated instance ports must compile inside a template without leaking into shared root I/O.");
        RequireInvalid(() => GraphValidator.ValidateDocument(new GraphSnapshot([input], [])),
            "Instance ports must not be accepted as shared document-root ports.");
        RequireInvalid(() => VfxProgram.Compile(new GraphSnapshot([input], [])),
            "The public standalone compiler must not bypass instance-only placement.");
        var nested = Node(GraphNodeKind.GraphGroup) with { ChildGraph = child };
        RequireInvalid(() => GraphValidator.ValidateDocument(new GraphSnapshot(
            [spawnable with { ChildGraph = new GraphSnapshot([nested], []) }], [])),
            "Instance I/O must remain directly inside its Spawnable scope.");
        var folder = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
        if (string.IsNullOrWhiteSpace(folder)) return;
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "InstanceGameIo.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllBytes(Path.Combine(folder, "InstanceGameIo.container"), spawnable.Id.ToByteArray(bigEndian: true));
    }

    // #196 (docs/design/signal-values.md): signals that carry a value per firing.
    private static void VerifySignalValues()
    {
        var hit = Node(GraphNodeKind.InputSignal, ("name", "hit"), ("valueType", 3));
        var ping = Node(GraphNodeKind.InputSignal, ("name", "ping"), ("valueType", 1));
        var pong = Node(GraphNodeKind.OutputSignal, ("name", "pong"), ("valueType", 1));
        var count = Node(GraphNodeKind.InputSignal, ("name", "count"), ("valueType", 1));
        var plain = Node(GraphNodeKind.InputSignal, ("name", "plain"));
        var at = Node(GraphNodeDefinition.All.Single(item => item.Kind.Value == "SpawnInputVector3"));
        var atOutput = Node(new GraphNodeKind("InstanceOutputProperty"), ("name", "at"), ("valueType", 2));
        var kick = Node(new GraphNodeKind("InstanceInputSignal"), ("name", "kick"), ("valueType", 1));
        var kicked = Node(new GraphNodeKind("InstanceOutputSignal"), ("name", "kicked"), ("valueType", 1));
        // report -> where hands the Spawn Input back as an Instance Output Signal value (engines without a getter).
        var report = Node(new GraphNodeKind("InstanceInputSignal"), ("name", "report"));
        var where = Node(new GraphNodeKind("InstanceOutputSignal"), ("name", "where"), ("valueType", 3));
        var child = new GraphSnapshot([at, atOutput, kick, kicked, report, where],
            [new(at.Id, atOutput.Id, "value"), new(kick.Id, kicked.Id, "signal", "then"),
             new(kick.Id, kicked.Id, "value", "value"), new(report.Id, where.Id, "signal", "then"),
             new(at.Id, where.Id, "value")]);
        var spawnable = Node(GraphNodeKind.SpawnableGroup) with { ChildGraph = child };
        var graph = new GraphSnapshot([hit, ping, pong, count, plain, spawnable],
            [new(hit.Id, spawnable.Id, "spawn", "then"),
             new(hit.Id, spawnable.Id, SpawnableGroupSchema.PortId(at.Id), "value"),
             new(ping.Id, pong.Id, "signal", "then"), new(ping.Id, pong.Id, "value", "value")])
            { AutoDestroyWhenIdle = false };

        var definition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.InputSignal);
        Require(GameIoSchema.Effective(definition, hit.Parameters).GetOutputPortType("value") == "FloatX3" &&
                GameIoSchema.Effective(definition, plain.Parameters).OutputPorts!.All(port => port.Id != "value") &&
                GameIoSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.OutputSignal),
                    pong.Parameters).GetInputPortType("value") == "Float",
            "A signal's Value type must add a Value pin of that type, and None none.");
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        var shape = package.GameIoPorts.Select(port => (port.Name, port.Kind, port.Width, port.IsSignalValue)).ToArray();
        Require(shape.SequenceEqual([
                ("hit", GameIoPortKind.InputSignal, 0, false), ("hit", GameIoPortKind.InputProperty, 3, true),
                ("ping", GameIoPortKind.InputSignal, 0, false), ("ping", GameIoPortKind.InputProperty, 1, true),
                ("pong", GameIoPortKind.OutputSignal, 0, false), ("pong", GameIoPortKind.OutputProperty, 1, true),
                ("count", GameIoPortKind.InputSignal, 0, false), ("count", GameIoPortKind.InputProperty, 1, true),
                ("plain", GameIoPortKind.InputSignal, 0, false)]),
            "Each valued signal must be followed by its value port with the same name: " + string.Join(", ", shape));
        var binary = package.ParentBytecode;
        var lfio = binary.AsSpan().IndexOf("LFIO"u8);
        Require(lfio >= 0 && binary[lfio + 8 + 72 + "hit\0".Length + 66] == 4 && binary[lfio + 8 + 66] == 0,
            "A signal value record must carry flag bit 2 and its signal none.");

        var world = Node(GraphNodeKind.InputSignal, ("name", "place"), ("valueType", 7));
        var worldPorts = VfxProgram.Compile(new GraphSnapshot([world], [])).GameIoPorts;
        Require(worldPorts is [{ Kind: GameIoPortKind.InputSignal }, { IsWorld: true, Width: 3, IsSignalValue: true }],
            "A World Position signal value must be a World port.");
        var matrix = Node(GraphNodeKind.InputSignal, ("name", "pose"), ("valueType", 6));
        var matrixPorts = VfxProgram.Compile(new GraphSnapshot([matrix], [])).GameIoPorts;
        Require(matrixPorts is [_, { Width: 16, IsSignalValue: true, RuntimeNodeIds.Count: 4 }],
            "A Matrix signal value must bind four runtime rows.");
        var clash = Node(GraphNodeKind.InputProperty, ("name", "ping"));
        RequireInvalid(() => VfxProgram.Compile(new GraphSnapshot([ping, clash], [])),
            "A property may not share a valued signal's name.");
        var preview = Node(GraphNodeKind.InputSignal, ("name", "aim"), ("valueType", 3), ("previewValue", new[] { 1.0, 2.0, 3.0, 0.0 }));
        var previewed = SpawnableGroupPackage.Compile(new GraphSnapshot([preview], []), includePreviewSignalKeys: true);
        Require(previewed.GameIoPorts.Count == 2, "A previewed valued signal must compile.");

        var folder = Environment.GetEnvironmentVariable("LIBERAFX_INSTANCE_GAMEIO_FIXTURES");
        if (string.IsNullOrWhiteSpace(folder)) return;
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "SignalValueGameIo.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllBytes(Path.Combine(folder, "SignalValueGameIo.container"), spawnable.Id.ToByteArray(bigEndian: true));
        PreviewReportTests.WriteFailing(folder); // the same engine tests play it
        var (nested, outer) = InnerGameIoFixtures.NestedReportsForEngines();
        File.WriteAllBytes(Path.Combine(folder, "NestedReports.lfxp"), nested);
        File.WriteAllBytes(Path.Combine(folder, "NestedReports.container"), outer);
    }

    private static GraphNodeSnapshot Node(GraphNodeKind kind, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind == kind)
            ?? throw new InvalidOperationException(
                $"Missing node definition '{kind}'. Loaded: {string.Join(", ", GraphNodeDefinition.All.Select(item => item.Kind.Value))}");
        return Node(definition, values);
    }

    private static GraphNodeSnapshot Node(GraphNodeDefinition definition, params (string Id, object Value)[] values)
    {
        var kind = definition.Kind;
        var parameters = values.Select(item =>
        {
            var parameter = definition.Parameters.FirstOrDefault(candidate => candidate.Id == item.Id)
                ?? throw new InvalidOperationException(
                    $"{kind} has no parameter '{item.Id}'. Found: {string.Join(", ", definition.Parameters.Select(candidate => candidate.Id))}");
            return new NodeParameterSnapshot(parameter.Id, parameter.Type,
                JsonSerializer.SerializeToElement(item.Value));
        }).ToArray();
        return new(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, Parameters: parameters);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void RequireInvalid(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }

    private static void RequireInvalidMessage(Action action, string expectedMessage, string failureMessage)
    {
        try { action(); }
        catch (InvalidDataException ex) when (ex.Message.Contains(expectedMessage, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException(failureMessage);
    }
}
