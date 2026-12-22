using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

// #151: particle stages with Game I/O, for the batch test (Core/tests/Particles/CpuParticleBatchTests.cpp).
internal static class ParticleGameIoFixtures
{
    public static void Write(string directory, GraphSnapshot graph, GraphSnapshot shortLived, GraphSnapshot lateError,
        VfxCompileOptions options)
    {
        void Save(string name, GraphSnapshot value, VfxCompileOptions? compile = null) =>
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(value, options: compile)));
        Save("CpuGameIo-properties", Variant(shortLived, "properties"), options);
        Save("CpuGameIo-signals", Variant(shortLived, "signals"), options);
        Save("CpuGameIo-default-signals", Variant(shortLived, "signals"));
        // More outputs in a step than the queue holds.
        Save("CpuGameIo-dense", Variant(shortLived, "signals", queueCapacity: 100), options);
        // The first error is on particle 40; what the particles before it published stays.
        Save("CpuGameIo-late-error", Variant(lateError, "signals"), options);
        // Loop Clock keeps the time per particle: Update stays on the interpreter.
        Save("CpuBatch-fallback", Variant(graph, "clock"), options);
    }

    // "properties": two output Properties of values the Signals do not change. "signals": output Signals from a Compare node,
    // from the stage's flow and from an input Signal, which also sets the velocity and resets a count that an output Property
    // publishes; Spawn publishes too.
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
                    var pushed = Add("Sequence", (SequenceSchema.OutputCountParameter, "int", 2));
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
