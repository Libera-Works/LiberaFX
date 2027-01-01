using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Main;

internal static partial class PreviewProtocolTests
{
    public static void Run()
    {
        VerifyLoopbackChoice();
        VerifyOtherComputersSetting();
        RunWithDispatcher(VerifyPreviewAccessChangeAsync());
        VerifyPackageParameterDelta();
        VerifyDeltaReachesProgram();
        RunWithDispatcher(VerifyUnrealPackagePreviewDoesNotResendProgramAsync());
        RunWithDispatcher(VerifyQualityBeforeProgramAsync());
        VerifyAutoPlayOnFirstEngine();
    }

    // #113: the first engine that says hello starts the timeline once; a pause stays a pause until every engine has left.
    private static void VerifyAutoPlayOnFirstEngine()
    {
        var previous = MainViewModel.AutoPlayOnEngineConnect;
        MainViewModel.AutoPlayOnEngineConnect = true;
        try
        {
            var model = new MainViewModel();
            model.PreviewClientCount = 1;
            model.OnPreviewEngineGreeted();
            if (!model.Playback.IsPlaying) throw new InvalidOperationException("The first engine did not start the timeline.");
            model.Playback.Pause();
            model.PreviewClientCount = 2;
            model.OnPreviewEngineGreeted();
            if (model.Playback.IsPlaying) throw new InvalidOperationException("A second engine restarted a paused timeline.");
            model.PreviewClientCount = 0;
            model.PreviewClientCount = 1;
            model.OnPreviewEngineGreeted();
            if (!model.Playback.IsPlaying) throw new InvalidOperationException("Reconnecting after all engines left did not start the timeline.");
            model.Playback.Pause();
        }
        finally { MainViewModel.AutoPlayOnEngineConnect = previous; }
    }

    private static void RunWithDispatcher(Task task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(35));
            using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("The isolated preview protocol check did not stop.");
        task.GetAwaiter().GetResult();
    }

    /// <summary>
    /// A model lists its connected blocks and no other: the packet holds every other number, and Core refuses an input
    /// without a source or one for a step that the packet does not mark as animated (LbDrawDescriptionProcedural.cpp).
    /// </summary>
    private static void VerifyModelInputs(GraphSnapshot snapshot, JsonElement resource, int count)
    {
        var model = snapshot.Nodes.Single(node => node.Id == resource.GetProperty("nodeId").GetGuid());
        var modifiers = ProceduralResourceSchema.ReadEffective(model).Modifiers;
        var connected = snapshot.Connections.Where(edge => edge.TargetNodeId == model.Id)
            .Select(edge => ProceduralResourceSchema.TryParseScalarPort(edge.TargetPortId!, out var stage, out var index)
                ? (Step: System.Array.FindIndex(modifiers, modifier => modifier.Id == stage) + 1, Block: index / 4) : default).Where(item => item.Step > 0).Distinct().Order().ToArray();
        var listed = resource.GetProperty("inputs").EnumerateArray()
            .Select(input => (Step: input.GetProperty("step").GetInt32(), Block: input.GetProperty("block").GetInt32())).Order().ToArray();
        if (connected.Length != count || !listed.SequenceEqual(connected))
            throw new InvalidOperationException($"A Procedural Model must list its {count} connected blocks; it lists {listed.Length}.");
        // The packet: a step for the shape and for each modifier; those with an input, and no other, are marked as animated.
        var plan = LiberaFx.Converter.Cpu.GeometryPlanWriter.Encode(LiberaFx.Converter.Cpu.GeometryPlanWriter.Steps(
            ProceduralGeometryGraph.Read(model.ChildGraph!), id => listed.Any(input => modifiers[input.Step - 1].Id == id) ? 1u : 0));
        if (!plan.SequenceEqual(resource.GetProperty("definition").GetBytesFromBase64()) || BitConverter.ToInt32(plan, 8) != modifiers.Length + 1)
            throw new InvalidOperationException("The inputs of a Procedural Model do not fit the steps of its geometry plan.");
    }

    private static void VerifyPackageParameterDelta()
    {
        var fountainPath = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuFountain.lfxproj");
        if (!File.Exists(fountainPath))
            fountainPath = Path.GetFullPath(Path.Combine("Editor", "Assets", "Samples", "CpuFountain.lfxproj"));
        using var stream = File.OpenRead(fountainPath);
        var snapshot = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
        var package = LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(snapshot, includePreviewSignalKeys: true);
        var bytes = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(package);
        if (bytes.Length < 16 || !bytes.AsSpan(0, 4).SequenceEqual("LFXP"u8))
            throw new InvalidOperationException("CpuFountain did not compile to a valid LFXP package.");

        var beamSnapshot = LiberaFx.Services.Samples.ProceduralSamples.Create("Beam");
        var beamPackage = LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(beamSnapshot, includePreviewSignalKeys: true);
        var beamBytes = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(beamPackage);
        if (beamBytes.Length < 16 || !beamBytes.AsSpan(0, 4).SequenceEqual("LFXP"u8))
            throw new InvalidOperationException("The procedural beam did not compile to a valid LFXP package.");
        using (var beamScene = JsonDocument.Parse(beamPackage.RootRenderConfiguration))
        {
            foreach (var proc in beamScene.RootElement.GetProperty("proceduralResources").EnumerateArray())
            {
                var procKind = proc.GetProperty("kind").GetString();
                if (procKind == "ProceduralModel") { VerifyModelInputs(beamSnapshot, proc, 0); continue; }
                if (proc.GetProperty("inputs").EnumerateArray().Any(input => input.GetProperty("sourceNodeId").ValueKind != JsonValueKind.String || input.GetProperty("lanes").GetArrayLength() != 4))
                    throw new InvalidOperationException($"Procedural resource {procKind} lists an input without a wire, or without lanes.");
            }
        }
        // The same with two values of one modifier exposed and wired: they are one block of its step.
        var beamModel = beamSnapshot.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var wiredStage = ProceduralResourceSchema.ReadEffective(beamModel).Modifiers[^1].Id;
        var wiredNode = beamModel.ChildGraph!.Nodes.Single(node => node.Id == wiredStage);
        foreach (var index in new[] { 0, 1 })
        {
            var value = ProceduralGraph.ParameterId(ProceduralResourceSchema.ModelParameterName(ProceduralGeometryGraph.Modifier(wiredNode.Kind)!.Value, index)!);
            wiredNode = wiredNode with { Parameters = [.. (wiredNode.Parameters ?? []).Where(item => item.Id != ProceduralGraph.ExposedParameter),
                new(ProceduralGraph.ExposedParameter, "string", ProceduralGraph.WithExposed(wiredNode.Kind, wiredNode.Parameters, value, true))] };
        }
        var pinnedModel = beamModel with { ChildGraph = beamModel.ChildGraph with {
            Nodes = [.. beamModel.ChildGraph.Nodes.Select(node => node.Id == wiredStage ? wiredNode : node)] } };
        var ageDefinition = GraphNodeDefinition.Find(new GraphNodeKind("EffectAge"))!;
        var age = new GraphNodeSnapshot(Guid.NewGuid(), ageDefinition.Kind, ageDefinition.Name, 0, 0, ageDefinition.PortType, ageDefinition.PortCategory);
        var wiredSnapshot = beamSnapshot with
        {
            Nodes = [.. beamSnapshot.Nodes.Select(node => node.Id == beamModel.Id ? pinnedModel : node), age],
            Connections = [.. beamSnapshot.Connections, .. new[] { 0, 1 }.Select(index =>
                new GraphConnectionSnapshot(age.Id, beamModel.Id, ProceduralResourceSchema.ScalarPort(wiredStage, index), "value"))]
        };
        using (var wiredScene = JsonDocument.Parse(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(wiredSnapshot).RootRenderConfiguration))
            VerifyModelInputs(wiredSnapshot, wiredScene.RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Single(proc => proc.GetProperty("kind").GetString() == "ProceduralModel"), 1);

        var floatDef = LiberaFx.Models.Graph.GraphNodeDefinition.Find(new LiberaFx.Models.Graph.GraphNodeKind("Float"))!;
        var floatNode = new LiberaFx.Models.Graph.GraphNodeSnapshot(
            Guid.NewGuid(),
            floatDef.Kind,
            "Speed",
            0,
            0,
            floatDef.PortType,
            floatDef.PortCategory,
            null,
            null,
            [new LiberaFx.Models.Graph.NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(10.0))]);
        var baseGraph = new LiberaFx.Models.Graph.GraphSnapshot([floatNode], []);
        var editedGraph = new LiberaFx.Models.Graph.GraphSnapshot(
            [floatNode with { Parameters = [new LiberaFx.Models.Graph.NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(42.0))] }],
            []);
        if (!PackageParameterDelta.TryCreatePayload(baseGraph, editedGraph, 123, out var deltaBytes) || deltaBytes is null)
            throw new InvalidOperationException("PackageParameterDelta did not emit a delta payload for Float value.");
        if (System.Buffers.Binary.BinaryPrimitives.ReadUInt64LittleEndian(deltaBytes.AsSpan(8)) != 123)
        {
            throw new InvalidOperationException("Parameter delta frame sequence was not preserved.");
        }
        var resetGraph = new LiberaFx.Models.Graph.GraphSnapshot([floatNode with { Parameters = [] }], []);
        if (!PackageParameterDelta.TryCreatePayload(editedGraph, resetGraph, 124, out var resetBytes) || resetBytes is null)
        {
            throw new InvalidOperationException("Removing a parameter did not restore its authoring default.");
        }
        using (var reset = JsonDocument.Parse(resetBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            var value = reset.RootElement.GetProperty("updates")[0].GetProperty("floatValue").GetDouble();
            if (value != floatDef.Parameters.Single(item => item.Id == "value").DefaultValue.GetDouble())
            {
                throw new InvalidOperationException("Parameter removal did not transmit the definition default.");
            }
        }
        var groupDef = LiberaFx.Models.Graph.GraphNodeDefinition.Find(LiberaFx.Models.Graph.GraphNodeKind.GraphGroup)!;
        var group = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), groupDef.Kind, "Group", 0, 0,
            groupDef.PortType, groupDef.PortCategory, ChildGraph: baseGraph);
        var nestedOld = new LiberaFx.Models.Graph.GraphSnapshot([group], []);
        var nestedNew = new LiberaFx.Models.Graph.GraphSnapshot([group with { ChildGraph = editedGraph }], []);
        if (!PackageParameterDelta.TryCreatePayload(nestedOld, nestedNew, 125, out var nestedBytes) || nestedBytes is null)
        {
            throw new InvalidOperationException("Nested group delta was not generated.");
        }
        using (var nested = JsonDocument.Parse(nestedBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            if (nested.RootElement.GetProperty("updates")[0].GetProperty("containerId").GetString() != Guid.Empty.ToString("D"))
            {
                throw new InvalidOperationException("Flattened group used the wrong runtime container.");
            }
        }
        var spawnDef = LiberaFx.Models.Graph.GraphNodeDefinition.Find(LiberaFx.Models.Graph.GraphNodeKind.SpawnableGroup)!;
        var spawn = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), spawnDef.Kind, "Spawn", 0, 0,
            spawnDef.PortType, spawnDef.PortCategory, ChildGraph: nestedOld);
        var spawnOld = new LiberaFx.Models.Graph.GraphSnapshot([spawn], []);
        var spawnNew = new LiberaFx.Models.Graph.GraphSnapshot([spawn with { ChildGraph = nestedNew }], []);
        if (!PackageParameterDelta.TryCreatePayload(spawnOld, spawnNew, 126, out var spawnBytes) || spawnBytes is null)
        {
            throw new InvalidOperationException("Nested Spawnable delta was not generated.");
        }
        using (var spawnDelta = JsonDocument.Parse(spawnBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            if (spawnDelta.RootElement.GetProperty("updates")[0].GetProperty("containerId").GetGuid() != spawn.Id)
            {
                throw new InvalidOperationException("Nested graph did not use its owning Spawnable container.");
            }
        }
        // #369: a Game I/O card inside a group is lifted to the root by the compile, so its change needs one.
        var cardDef = LiberaFx.Models.Graph.GraphNodeDefinition.Find(new LiberaFx.Models.Graph.GraphNodeKind("InputProperty"))!;
        var card = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), cardDef.Kind, "Power", 0, 0, cardDef.PortType, cardDef.PortCategory,
            Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Power")), new("value", "float", JsonSerializer.SerializeToElement(1d))]);
        LiberaFx.Models.Graph.GraphSnapshot CardGraph(double value) => new([card with { Parameters =
            [card.Parameters![0], card.Parameters[1] with { Value = JsonSerializer.SerializeToElement(value) }] }], []);
        if (PackageParameterDelta.TryCreatePayload(new([spawn with { ChildGraph = CardGraph(1) }], []),
            new([spawn with { ChildGraph = CardGraph(2) }], []), 127, out _))
            throw new InvalidOperationException("A Game I/O card inside a group must be compiled again, not updated in place.");
        var itemId = Guid.NewGuid();
        var exposed = new LiberaFx.Models.Graph.GroupExposedItem(itemId, "Speed", "", "", 0, "parameter",
            [new(floatNode.Id, "value")]);
        var childWithExposure = baseGraph with { ExposedItems = [exposed] };
        var groupWithOverride = group with { ChildGraph = childWithExposure, GroupOverrides =
            [new(itemId, [new(JsonSerializer.SerializeToElement(13d))])] };
        var groupChanged = groupWithOverride with { GroupOverrides =
            [new(itemId, [new(JsonSerializer.SerializeToElement(27d))])] };
        var groupOld = new LiberaFx.Models.Graph.GraphSnapshot([groupWithOverride], []);
        var groupNew = new LiberaFx.Models.Graph.GraphSnapshot([groupChanged], []);
        if (!PackageParameterDelta.TryCreatePayload(groupOld, groupNew, 126, out var groupBytes) || groupBytes is null)
        {
            throw new InvalidOperationException("Exposed group override did not produce a delta.");
        }
        using (var groupDelta = JsonDocument.Parse(groupBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            var update = groupDelta.RootElement.GetProperty("updates")[0];
            if (update.GetProperty("nodeId").GetGuid() != floatNode.Id || update.GetProperty("floatValue").GetDouble() != 27)
            {
                throw new InvalidOperationException("Exposed override did not resolve to the underlying node.");
            }
        }
        var groupReset = new LiberaFx.Models.Graph.GraphSnapshot([groupWithOverride with { GroupOverrides = null }], []);
        if (!PackageParameterDelta.TryCreatePayload(groupOld, groupReset, 127, out var groupResetBytes) || groupResetBytes is null)
        {
            throw new InvalidOperationException("Removing a group override did not produce a delta.");
        }
        using (var groupDelta = JsonDocument.Parse(groupResetBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            if (groupDelta.RootElement.GetProperty("updates")[0].GetProperty("floatValue").GetDouble() != 10)
            {
                throw new InvalidOperationException("Removing a group override did not restore the authored child value.");
            }
        }
        var enumeration = LiberaFx.Models.Graph.GraphEnumDefinition.All.Values.First(item => item.Values.Count > 1);
        var enumDefinition = LiberaFx.Models.Graph.GraphNodeDefinition.Find(new LiberaFx.Models.Graph.GraphNodeKind(
            LiberaFx.Models.Graph.GraphEnumBranchSchema.ValueKind(enumeration.TypeId)))!;
        var enumNode = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), enumDefinition.Kind, "Enum", 0, 0,
            enumDefinition.PortType, enumDefinition.PortCategory);
        var enumType = $"enum:{enumeration.TypeId:D}";
        var enumOld = new LiberaFx.Models.Graph.GraphSnapshot([enumNode], []);
        var enumNew = new LiberaFx.Models.Graph.GraphSnapshot([enumNode with { Parameters =
            [new("value", enumType, JsonSerializer.SerializeToElement(enumeration.Values[1].Value))] }], []);
        if (!PackageParameterDelta.TryCreatePayload(enumOld, enumNew, 128, out var enumBytes) || enumBytes is null)
        {
            throw new InvalidOperationException("Enum value did not produce a delta.");
        }
        using (var enumDelta = JsonDocument.Parse(enumBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            var update = enumDelta.RootElement.GetProperty("updates")[0];
            if (!update.GetProperty("isInt32").GetBoolean() || update.GetProperty("intValue").GetInt32() != enumeration.Values[1].Value)
            {
                throw new InvalidOperationException("Enum delta must preserve its Int32 value.");
            }
        }
        var compose = LiberaFx.Models.Graph.GraphNodeDefinition.Find(new LiberaFx.Models.Graph.GraphNodeKind("MatrixCompose"))!;
        var matrixNode = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), compose.Kind, "Matrix", 0, 0,
            compose.PortType, compose.PortCategory);
        var matrixOld = new LiberaFx.Models.Graph.GraphSnapshot([matrixNode], []);
        var matrixNew = new LiberaFx.Models.Graph.GraphSnapshot([matrixNode with { Parameters =
            [new("row1", "vector4", JsonSerializer.SerializeToElement(new[] { 4d, 5d, 6d, 7d }))] }], []);
        if (!PackageParameterDelta.TryCreatePayload(matrixOld, matrixNew, 127, out var matrixBytes) || matrixBytes is null)
        {
            throw new InvalidOperationException("Matrix edit did not produce a delta.");
        }
        using (var matrixDelta = JsonDocument.Parse(matrixBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            // #144: a Compose Matrix row edit addresses the compose node's own PMAP slot, one update per lane.
            var updates = matrixDelta.RootElement.GetProperty("updates").EnumerateArray().ToArray();
            if (updates.Length != 4 || updates.Any(update => update.GetProperty("nodeId").GetGuid() != matrixNode.Id ||
                    update.GetProperty("inputSlot").GetInt32() != 1) ||
                !updates.Select(update => update.GetProperty("floatValue").GetDouble()).SequenceEqual([4d, 5d, 6d, 7d]) ||
                !updates.Select(update => update.GetProperty("component").GetInt32()).SequenceEqual([0, 1, 2, 3]))
            {
                throw new InvalidOperationException("Matrix delta must address the compose node's row slot per lane.");
            }
        }
        var pointDefinition = LiberaFx.Models.Graph.GraphNodeDefinition.Find(new LiberaFx.Models.Graph.GraphNodeKind("TransformPoint"))!;
        var point = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), pointDefinition.Kind, "Point", 0, 0,
            pointDefinition.PortType, pointDefinition.PortCategory);
        var pointOld = new LiberaFx.Models.Graph.GraphSnapshot([point], []);
        var pointNew = new LiberaFx.Models.Graph.GraphSnapshot([point with { Parameters =
            [new("point", "vector3", JsonSerializer.SerializeToElement(new[] { 1d, 2d, 3d }))] }], []);
        if (!PackageParameterDelta.TryCreatePayload(pointOld, pointNew, 129, out var pointBytes) || pointBytes is null)
        {
            throw new InvalidOperationException("Lowered matrix numeric input did not produce a delta.");
        }
        using (var pointDelta = JsonDocument.Parse(pointBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            var update = pointDelta.RootElement.GetProperty("updates")[0];
            var runtimeId = update.GetProperty("nodeId").GetGuid();
            if (runtimeId != point.Id || update.GetProperty("inputSlot").GetInt32() != 1)
            {
                throw new InvalidOperationException("Matrix input delta must target the typed node's point slot.");
            }
        }
        var curveDefinition = LiberaFx.Models.Graph.GraphNodeDefinition.Find(LiberaFx.Models.Graph.GraphNodeKind.FloatFCurve)!;
        // #270: a curve that runs as a table (the default) recompiles; one set to exact keys sends its keys.
        var tableCurve = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), curveDefinition.Kind, "Curve", 0, 0,
            curveDefinition.PortType, curveDefinition.PortCategory, Curve: new LiberaFx.Models.Graph.FCurveSnapshot([]));
        if (PackageParameterDelta.TryCreatePayload(new LiberaFx.Models.Graph.GraphSnapshot([tableCurve], []),
                new LiberaFx.Models.Graph.GraphSnapshot([tableCurve with { Curve = new LiberaFx.Models.Graph.FCurveSnapshot(
                    [new(Guid.NewGuid(), 0, 1, 0, 0, LiberaFx.Models.Graph.CurveInterpolation.Linear)]) }], []),
                130, out _, supportsCurveDelta: true))
        {
            throw new InvalidOperationException("A table F-Curve edit must recompile, not send its keys.");
        }
        var curve = tableCurve with
        {
            Id = Guid.NewGuid(),
            Parameters = [new(LiberaFx.Models.Graph.CurveLutSettings.ModeParameterId, "string", JsonSerializer.SerializeToElement("off"))]
        };
        var curveBefore = new LiberaFx.Models.Graph.GraphSnapshot([curve], []);
        var curveAfter = new LiberaFx.Models.Graph.GraphSnapshot([curve with { Curve = new LiberaFx.Models.Graph.FCurveSnapshot(
            [new(Guid.NewGuid(), 0, 1, 0, 0, LiberaFx.Models.Graph.CurveInterpolation.Linear)]) }], []);
        if (PackageParameterDelta.TryCreatePayload(curveBefore, curveAfter, 130, out _))
        {
            throw new InvalidOperationException("Clients without FCurve support must receive a full package.");
        }
        if (!PackageParameterDelta.TryCreatePayload(curveBefore, curveAfter, 130, out var curveBytes, supportsCurveDelta: true) || curveBytes is null)
        {
            throw new InvalidOperationException("An FCurve edit must produce a parameter delta.");
        }
        using (var curveDelta = JsonDocument.Parse(curveBytes.AsMemory(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize)))
        {
            var update = curveDelta.RootElement.GetProperty("updates")[0];
            var key = update.GetProperty("keys")[0];
            if (update.GetProperty("kind").GetString() != "fcurve" ||
                update.GetProperty("nodeId").GetGuid() != curve.Id ||
                key.GetProperty("time").GetDouble() != 0 || key.GetProperty("value").GetDouble() != 1 ||
                key.GetProperty("interpolation").GetInt32() != 1)
            {
                throw new InvalidOperationException("FCurve delta does not match the Core wire contract.");
            }
        }
        var curveSender = new PackagePreviewSender();
        var curveInitial = new PreviewPublication(1, "curve", curveBefore, GraphNodeDefinition.All);
        var curveFirst = curveSender.Prepare(curveInitial, false)!;
        curveSender.Sent(curveFirst);
        var curvePublication = new PreviewPublication(2, "curve", curveAfter, GraphNodeDefinition.All);
        if (curveSender.Prepare(curvePublication, false)!.Kind != CompiledPreviewKind.Program ||
            curveSender.Prepare(curvePublication, false, supportsCurveDelta: true)!.Kind != CompiledPreviewKind.Scene)
        {
            throw new InvalidOperationException("FCurve live updates must require an explicit engine capability.");
        }
        var signalDefinition = LiberaFx.Models.Graph.GraphNodeDefinition.Find(LiberaFx.Models.Graph.GraphNodeKind.Signal)!;
        var signal = new LiberaFx.Models.Graph.GraphNodeSnapshot(Guid.NewGuid(), signalDefinition.Kind, "Signal", 0, 0,
            signalDefinition.PortType, signalDefinition.PortCategory);
        var signalBefore = new LiberaFx.Models.Graph.GraphSnapshot([signal], []);
        var signalAfter = new LiberaFx.Models.Graph.GraphSnapshot([signal with
        {
            SignalKeys = [new(Guid.NewGuid(), 1, LiberaFx.Models.Graph.SignalTimelineMode.Runtime)]
        }], []);
        if (PackageParameterDelta.TryCreatePayload(signalBefore, signalAfter, 131, out _))
        {
            throw new InvalidOperationException("SignalKeys edits must use full-package fallback until Core supports them.");
        }
        var frameText = Encoding.UTF8.GetString(deltaBytes.AsSpan(LiberaFx.Services.Preview.CompiledPreviewProtocol.HeaderSize));
        using var doc = JsonDocument.Parse(frameText);
        if (doc.RootElement.GetProperty("type").GetString() != "parameter_delta" ||
            doc.RootElement.GetProperty("updates").GetArrayLength() == 0)
            throw new InvalidOperationException("PackageParameterDelta payload did not contain parameter_delta updates.");
    }

    private static async Task VerifyUnrealPackagePreviewDoesNotResendProgramAsync()
    {
        var probe = new TcpListener(IPAddress.Loopback, 0);
        probe.Start();
        var port = ((IPEndPoint)probe.LocalEndpoint).Port;
        probe.Stop();
        using var host = new PreviewHost(port);
        var model = new MainViewModel();
        using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(25));
        var token = cancellation.Token;
        try
        {
            await host.StartAsync(model);
            var fingerprint = Convert.FromHexString(host.Fingerprint);
            foreach (var legacy in new[] { "1", "2" })
            {
                using var rejected = new ClientWebSocket();
                rejected.Options.SetRequestHeader("X-LiberaFx-Preview-Token", host.AccessToken);
                rejected.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) =>
                    certificate is not null && CryptographicOperations.FixedTimeEquals(
                        SHA256.HashData(certificate.GetRawCertData()), fingerprint);
                try
                {
                    await rejected.ConnectAsync(new Uri($"wss://localhost:{port}/preview?protocol={legacy}"), token);
                    throw new InvalidOperationException("Legacy preview protocol was accepted.");
                }
                catch (WebSocketException)
                {
                }
            }
            using var socket = new ClientWebSocket();
            socket.Options.SetRequestHeader("X-LiberaFx-Preview-Token", host.AccessToken);
            socket.Options.RemoteCertificateValidationCallback = (_, certificate, _, _) =>
                certificate is not null && CryptographicOperations.FixedTimeEquals(
                    SHA256.HashData(certificate.GetRawCertData()), fingerprint);
            await socket.ConnectAsync(new Uri($"wss://localhost:{port}/preview?protocol=3&unrealPackagePreview=1"), token);
            var hello = Encoding.UTF8.GetBytes("""
                {"type":"hello","engine":"Unreal","role":"editor","version":1,"capabilities":["unrealPackagePreview","parameterDeltaV1"]}
                """);
            await socket.SendAsync(hello, WebSocketMessageType.Text, true, token);

            static async Task<byte[]> ReceiveBinaryFrameAsync(ClientWebSocket ws, CancellationToken ct)
            {
                while (true)
                {
                    using var ms = new MemoryStream();
                    var buf = new byte[16384];
                    ValueWebSocketReceiveResult res;
                    do
                    {
                        res = await ws.ReceiveAsync(buf.AsMemory(), ct);
                        ms.Write(buf, 0, res.Count);
                    } while (!res.EndOfMessage);
                    var bytes = ms.ToArray();
                    if (bytes.Length >= CompiledPreviewProtocol.HeaderSize && bytes[6] != (byte)CompiledPreviewKind.Control)
                        return bytes;
                }
            }

            static CompiledPreviewKind Kind(byte[] frame) => (CompiledPreviewKind)frame[6];
            static long Sequence(byte[] frame) => System.Buffers.Binary.BinaryPrimitives.ReadInt64LittleEndian(frame.AsSpan(8));
            static double Time(byte[] frame) => System.Buffers.Binary.BinaryPrimitives.ReadDoubleLittleEndian(frame.AsSpan(24));
            // #640: the editor measures the effect's length beside everything else and sends the new range as Playback whenever it is ready. So a Playback
            // may stand between any two frames; only what it says of the effect counts: nothing.
            async Task<byte[]> NextChangeAsync(byte[] last)
            {
                while (true)
                {
                    var frame = await ReceiveBinaryFrameAsync(socket, token);
                    if (Kind(frame) != CompiledPreviewKind.Playback) return frame;
                    if (System.Buffers.Binary.BinaryPrimitives.ReadInt64LittleEndian(frame.AsSpan(16)) != Sequence(last) || Sequence(frame) <= Sequence(last))
                        throw new InvalidOperationException($"Playback {Sequence(frame)} does not build on the frame before it ({Sequence(last)}).");
                    last = frame;
                }
            }
            // On a busy machine the measurement ends at such a moment by itself.
            var length = 2.0;
            async Task LengthIsMeasuredAsync() => await Dispatcher.UIThread.InvokeAsync(() => model.Playback.SetAutoLength(new(EffectLengthKind.Ends, length += 1)));

            var first = await ReceiveBinaryFrameAsync(socket, token);
            if (Kind(first) != CompiledPreviewKind.Program)
                throw new InvalidOperationException("Initial unrealPackagePreview frame was not Program.");

            await LengthIsMeasuredAsync();
            await Dispatcher.UIThread.InvokeAsync(() => model.Playback.Frame = 5);
            var wanted = model.Playback.Snapshot is var state ? state.Frame / state.FramesPerSecond : 0;
            byte[] second;
            do
            {
                second = await ReceiveBinaryFrameAsync(socket, token);
                if (Kind(second) != CompiledPreviewKind.Playback)
                    throw new InvalidOperationException($"Playback update resent {Kind(second)} (seq1={Sequence(first)}, seq2={Sequence(second)}) instead of Playback for unrealPackagePreview.");
            } while (Time(second) != wanted);

            await LengthIsMeasuredAsync();
            var scalarId = await Dispatcher.UIThread.InvokeAsync(() => model.RequireGraph().CreateNode(GraphNodeKind.Float).Id);
            var added = await NextChangeAsync(second);
            if (Kind(added) != CompiledPreviewKind.Program)
            {
                throw new InvalidOperationException($"A structural edit must replace the package, and {Kind(added)} came (sequence {Sequence(added)} after {Sequence(second)}).");
            }
            await LengthIsMeasuredAsync();
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                for (var value = 1; value <= 40; value++)
                {
                    model.RequireGraph().SetParameter(model.RequireGraph().GetNode(scalarId), "value", JsonSerializer.SerializeToElement((double)value));
                }
            });
            var last = added;
            while (true)
            {
                var frame = await NextChangeAsync(last);
                if (Sequence(frame) <= Sequence(last) || Kind(frame) != CompiledPreviewKind.Scene)
                {
                    throw new InvalidOperationException($"A coalesced parameter delta lost its monotonic baseline: {Kind(frame)} {Sequence(frame)} after {Sequence(last)}.");
                }
                last = frame;
                using var command = JsonDocument.Parse(frame.AsMemory(CompiledPreviewProtocol.HeaderSize));
                if (command.RootElement.GetProperty("updates").EnumerateArray().Any(update =>
                    update.GetProperty("nodeId").GetGuid() == scalarId && update.GetProperty("floatValue").GetDouble() == 40))
                {
                    break;
                }
            }
            await LengthIsMeasuredAsync();
            await socket.SendAsync(Encoding.UTF8.GetBytes("{\"type\":\"resync\"}"), WebSocketMessageType.Text, true, token);
            var resync = await NextChangeAsync(last);
            if (Kind(resync) != CompiledPreviewKind.Program ||
                !resync.AsSpan(CompiledPreviewProtocol.HeaderSize, 4).SequenceEqual("LFXP"u8))
            {
                throw new InvalidOperationException("Resync must send a complete package.");
            }
            socket.Abort();
        }
        finally
        {
            await host.StopAsync();
            await Dispatcher.UIThread.InvokeAsync(model.DisposeStorageFiles);
        }
    }

    private static async Task<JsonDocument> ReceiveAsync(ClientWebSocket socket, CancellationToken cancellation)
    {
        using var stream = new MemoryStream();
        var buffer = new byte[8192];
        ValueWebSocketReceiveResult result;
        do
        {
            result = await socket.ReceiveAsync(buffer.AsMemory(), cancellation);
            if (result.MessageType != WebSocketMessageType.Text || stream.Length + result.Count > 16 * 1024 * 1024)
                throw new InvalidDataException("Invalid isolated preview response.");
            stream.Write(buffer, 0, result.Count);
        } while (!result.EndOfMessage);
        return JsonDocument.Parse(stream.ToArray());
    }
}
