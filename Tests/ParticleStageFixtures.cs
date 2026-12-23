using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

// #151: particle stages with Game I/O and with branches that the owner's phase chooses, for the batch test (Core/tests/Particles/CpuParticleBatchTests.cpp).
internal static class ParticleStageFixtures
{
    public static void Write(string directory, GraphSnapshot graph, GraphSnapshot shortLived, GraphSnapshot lateError,
        VfxCompileOptions options)
    {
        void Save(string name, GraphSnapshot value, VfxCompileOptions? compile = null) =>
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(value, options: compile)));
        Save("CpuGameIo-properties", Heard(Variant(shortLived, "properties")), options);
        Save("CpuGameIo-signals", Heard(Variant(shortLived, "signals")), options);
        Save("CpuGameIo-default-signals", Heard(Variant(shortLived, "signals")));
        // More Signals in a step than there is room for at the start: the list grows (#402).
        Save("CpuGameIo-dense", Heard(Variant(shortLived, "signals", queueCapacity: 100)), options);
        // Nothing in the graph reads the outputs.
        Save("CpuGameIo-unheard", Variant(shortLived, "signals"), options);
        // The first error is on particle 40; what the particles before it published stays.
        Save("CpuGameIo-late-error", Heard(Variant(lateError, "signals")), options);
        // The same in the instances of a Spawnable Group, which share the VM that replays the block.
        Save("CpuGameIo-group-late-error", InGroup(Heard(Variant(lateError, "signals"))), options);
        // The game signals "loop" and "end" enter the phases.
        Save("CpuPhase-branches", PhaseVariant(shortLived), options);
        // Loop Clock keeps the time per particle: Update stays on the interpreter.
        Save("CpuBatch-fallback", Variant(graph, "clock"), options);
    }

    // Each output Signal of a stage into an Output Signal, with two output Properties of the stage as its value and place;
    // each other output Property into an Output Property.
    private static GraphSnapshot Heard(GraphSnapshot graph)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var (nodes, edges) = (graph.Nodes.ToList(), graph.Connections.ToList());
        GraphNodeSnapshot Card(string kind, int valueType)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            var card = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters:
                [new("name", "string", JsonSerializer.SerializeToElement("Heard" + nodes.Count)),
                 new("valueType", definition.Parameters.Single(item => item.Id == "valueType").Type, JsonSerializer.SerializeToElement(valueType))]);
            nodes.Add(card);
            return card;
        }
        foreach (var stage in system.ChildGraph!.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) is "CpuParticleSpawn" or "CpuParticleUpdate"))
        {
            GraphNodeSnapshot[] Outputs(string kind) => stage.ChildGraph!.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == kind).ToArray();
            foreach (var signal in Outputs("CpuParticleOutputSignal"))
            {
                var card = Card("OutputSignal", 1);
                edges.Add(new(system.Id, card.Id, "signal", CpuParticleSchema.PortId(signal.Id)));
                edges.Add(new(system.Id, card.Id, "value", CpuParticleSchema.PortId(Outputs("CpuParticleOutputFloat")[0].Id)));
                edges.Add(new(system.Id, card.Id, "position", CpuParticleSchema.PortId(Outputs("CpuParticleOutputVector3")[0].Id)));
            }
            var used = Outputs("CpuParticleOutputSignal").Length == 0 ? 0 : 1;
            foreach (var (kind, valueType) in new[] { ("CpuParticleOutputFloat", 0), ("CpuParticleOutputVector3", 2), ("CpuParticleOutputBool", 6) })
                foreach (var output in Outputs(kind).Skip(valueType == 6 ? 0 : used))
                    edges.Add(new(system.Id, Card("OutputProperty", valueType).Id, "value", CpuParticleSchema.PortId(output.Id)));
        }
        return graph with { Nodes = [.. nodes], Connections = [.. edges] };
    }

    // The effect as a Spawnable Group: the game signal "start" starts an instance, "trigger" reaches every instance.
    private static GraphSnapshot InGroup(GraphSnapshot graph)
    {
        static GraphNodeSnapshot Create(string kind, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
        }
        static GraphNodeSnapshot Game(string name) =>
            Create("InputSignal", new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement(name)));
        var trigger = graph.Nodes.Single(node => node.Name == "trigger");
        var input = Create("SpawnInputSignal") with { Id = trigger.Id, Name = "trigger" };
        var group = Create("SpawnableGroup") with
        {
            ChildGraph = graph with { Nodes = graph.Nodes.Select(node => node.Id == trigger.Id ? input : node).ToArray() }
        };
        var start = Game("start");
        var send = Game("trigger");
        return new GraphSnapshot([group, start, send], [new(start.Id, group.Id, "spawn", "then"),
            new(send.Id, group.Id, SpawnableGroupSchema.PortId(input.Id), "then")]) with { AutoDestroyWhenIdle = false };
    }

    // Current Phase chooses one of three values in both stages, each with nodes of its own: a Compare node whose Signal sets
    // the velocity, a count of the stage's Signals (which waits while its branch does not run), Branch Time and
    // Previous Value.
    private static GraphSnapshot PhaseVariant(GraphSnapshot graph)
    {
        var phases = Guid.Parse("4a94e882-39e8-4efb-92c7-180000000030");
        GraphNodeSnapshot Create(GraphNodeDefinition definition, params (string Id, string Type, object Value)[] parameters) =>
            new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Select(parameter =>
                    new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
        GraphNodeSnapshot Transform(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.IsContainer(stage.Kind))
                return stage with { ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(Transform).ToArray() } };
            if (CpuParticleSchema.Name(stage.Kind) is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
            {
                var node = Create(GraphNodeDefinition.All.Single(item => item.TypeName == kind), parameters);
                nodes.Add(node); return node;
            }
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string? input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var select = Create(GraphEnumBranchSchema.NodeDefinitions.Single(item => item.PortType == "Float" &&
                GraphEnumBranchSchema.TryGetSelector(item.Kind, out var type, out _, out _) && type == phases));
            nodes.Add(select);
            Wire(Add("CurrentPhase"), select, "selector", "phase");
            GraphNodeSnapshot Case(int index, double scale, GraphNodeSnapshot added, string? output = null)
            {
                var number = Add("Multiply", ("b", "float", scale)); Wire(Add("CpuParticleId"), number, "a");
                var value = Add("Add"); Wire(number, value, "a"); Wire(added, value, "b", output);
                Wire(value, select, GraphEnumBranchSchema.CasePortId(index));
                return value;
            }
            var first = Case(0, .01, Add("EnumBranchTime"));
            var compare = Add(GraphLogicalSchema.CompareKind,
                ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5),
                ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), 0));
            Wire(first, compare, "a"); Wire(Add("Float", ("value", "float", .3)), compare, "b");
            var kick = Add("CpuParticleSetVelocity", ("value", "vector3", new double[] { 1, 2, -.5 }));
            Wire(compare, kick, "signal", GraphLogicalSchema.EventOutput);
            var count = Add(GraphLogicalSchema.SignalToNumberKind, ("mode", $"enum:{GraphLogicalSchema.SignalToNumberModeTypeId:D}", 2));
            Case(1, -.02, count, "value");
            var earlier = Add("PreviousValue", ("valueType", TemporalValueSchema.TypeParameter, 0));
            Wire(Add("CpuParticleAge"), earlier, "value");
            var sum = Add("Add"); Wire(Add("EnumBranchTime"), sum, "a"); Wire(earlier, sum, "b", "value");
            Case(2, .5, sum);
            var position = Add("ComposeVector3"); Wire(select, position, "x"); Wire(Add("CpuParticleAge"), position, "y");
            var setPosition = Add("CpuParticleSetPosition"); Wire(position, setPosition, "value");
            var flow = Add("Sequence", (SequenceSchema.OutputCountParameter, "int", 2));
            Wire(last, flow, "signal", "then");
            Wire(flow, count, "signal", SequenceSchema.OutputId(0));
            Wire(flow, setPosition, "signal", SequenceSchema.OutputId(1));
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        GraphNodeSnapshot Root(string kind, params (string Id, string Type, object Value)[] parameters) =>
            Create(GraphNodeDefinition.All.Single(item => item.TypeName == kind), parameters);
        var (loop, end) = (Root("InputSignal", ("name", "string", "loop")), Root("InputSignal", ("name", "string", "end")));
        var (enterLoop, enterEnd) = (Root("EnterLoop"), Root("EnterEnd"));
        return graph with { Nodes = [.. graph.Nodes.Select(Transform), loop, end, enterLoop, enterEnd],
            Connections = [.. graph.Connections, new(loop.Id, enterLoop.Id, "signal", "then"), new(end.Id, enterEnd.Id, "signal", "then")] };
    }

    // "properties": two output Properties of values the Signals do not change. "signals": output Signals from a Compare node,
    // from the stage's flow and from an input Signal, which also sets the velocity and resets a count that an output Property
    // publishes; Spawn publishes too. Both stages publish what Previous Value gives for the velocity and the age.
    private static GraphSnapshot Variant(GraphSnapshot graph, string mode, int? queueCapacity = null)
    {
        Guid? received = null;
        GraphNodeSnapshot Transform(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.IsContainer(stage.Kind))
            {
                var settings = stage.Parameters?.ToList() ?? [];
                if (queueCapacity is { } capacity)
                {
                    settings.RemoveAll(parameter => parameter.Id == "queueCapacity");
                    settings.Add(new("queueCapacity", "int", JsonSerializer.SerializeToElement(capacity)));
                }
                return stage with { Parameters = settings.ToArray(),
                    ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(Transform).ToArray() } };
            }
            var name = CpuParticleSchema.Name(stage.Kind);
            var spawn = name == "CpuParticleSpawn";
            if (name != "CpuParticleUpdate" && !(spawn && mode == "signals")) return stage;
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
            {
                var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
                var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                    definition.PortType, definition.PortCategory, Parameters: parameters.Select(parameter =>
                        new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
                nodes.Add(node); return node;
            }
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string? input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            if (mode == "clock")
            {
                Add("LoopClock");
                return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
            }
            var id = Add("CpuParticleId");
            Wire(id, Add("CpuParticleOutputFloat"), null);
            Wire(Add("CpuParticleVelocity"), Add("CpuParticleOutputVector3"), null);
            if (mode == "signals")
            {
                // The flow after the stage's last command: two output Signals, around a count in Update.
                var after = nodes.Where(node => edges.Any(edge => edge.SourceNodeId == last.Id && edge.TargetNodeId == node.Id &&
                    edge.SourcePortId == "then")).ToArray();
                var from = after.Length == 0 ? last : after[0];
                if (after.Length != 0 && edges.Any(edge => edge.SourceNodeId == from.Id && edge.SourcePortId == "then"))
                    throw new InvalidDataException("The fixture expects one command after the attributes.");
                var flow = Add("Sequence", (SequenceSchema.OutputCountParameter, "int", spawn ? 2 : 3));
                Wire(from, flow, "signal", "then");
                Wire(flow, Add("CpuParticleOutputSignal"), null, SequenceSchema.OutputId(0));
                Wire(flow, Add("CpuParticleOutputSignal"), null, SequenceSchema.OutputId(spawn ? 1 : 2));
                var before = Add("PreviousValue", ("valueType", TemporalValueSchema.TypeParameter, 2));
                Wire(Add("CpuParticleVelocity"), before, "value");
                Wire(before, Add("CpuParticleOutputVector3"), null, "value");
                Wire(before, Add("CpuParticleOutputVector3"), null, "current");
                Wire(before, Add("CpuParticleOutputBool"), null, "hasPrevious");
                var earlier = Add("PreviousValue", ("valueType", TemporalValueSchema.TypeParameter, 0));
                Wire(Add("CpuParticleAge"), earlier, "value");
                Wire(earlier, Add("CpuParticleOutputFloat"), null, "value");
                if (!spawn)
                {
                    var compare = Add(GraphLogicalSchema.CompareKind,
                        ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5),
                        ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), 0));
                    Wire(Add("CpuParticleAge"), compare, "a"); Wire(Add("Float", ("value", "float", .2)), compare, "b");
                    var kick = Add("CpuParticleSetVelocity", ("value", "vector3", new double[] { 1, 2, -.5 }));
                    Wire(compare, kick, "signal", GraphLogicalSchema.EventOutput);
                    Wire(kick, Add("CpuParticleOutputSignal"), null, "then");
                    var count = Add(GraphLogicalSchema.SignalToNumberKind,
                        ("mode", $"enum:{GraphLogicalSchema.SignalToNumberModeTypeId:D}", 2));
                    Wire(flow, count, "signal", SequenceSchema.OutputId(1));
                    var scaled = Add("Multiply", ("b", "float", .125)); Wire(count, scaled, "a", "value");
                    Wire(scaled, Add("CpuParticleOutputFloat"), null);
                    var input = Add("CpuParticleInputSignal");
                    received = input.Id;
                    var push = Add("CpuParticleSetVelocity", ("value", "vector3", new double[] { 0, 5, 0 }));
                    Wire(input, push, "signal");
                    var pushed = Add("Sequence", (SequenceSchema.OutputCountParameter, "int", 3));
                    Wire(pushed, earlier, "reset", SequenceSchema.OutputId(2));
                    Wire(push, pushed, "signal", "then");
                    Wire(pushed, Add("CpuParticleOutputSignal"), null, SequenceSchema.OutputId(0));
                    Wire(pushed, count, "reset", SequenceSchema.OutputId(1));
                }
            }
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        var changed = graph with { Nodes = graph.Nodes.Select(Transform).ToArray() };
        if (received is not { } port) return changed;
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "InputSignal");
        var trigger = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "trigger", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new("name", "string", JsonSerializer.SerializeToElement("trigger"))]);
        var system = changed.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        return changed with { Nodes = [.. changed.Nodes, trigger],
            Connections = [.. changed.Connections, new(trigger.Id, system.Id, CpuParticleSchema.PortId(port), "then")] };
    }
}
