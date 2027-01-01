using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using static ValueLogicTests;

/// <summary>
/// #360 part E (docs/design/gpu-standard-modules.md): the standard modules are Graph Groups that give the same values in a kernel of a GPU
/// Particle as in a stage of a CPU Particle, with their numbers, with other settings, and the random ones for the same particle.
/// </summary>
internal static class StandardModuleKernelTests
{
    private const double Frame = 1 / 60.0;
    private static readonly Dictionary<string, (string Attribute, GpuType Type, double[] Value)> Pins = new()
    {
        ["Position"] = ("Position", GpuType.Float3, [0.4, -0.3, 0.2]), ["Velocity"] = ("Velocity", GpuType.Float3, [3, -4, 1.5]), ["Color"] = ("Color", GpuType.Float4, [0.9, 0.5, 0.25, 0.8]),
        ["Size"] = ("Size", GpuType.Float2, [0.5, 0.25]), ["Rotation"] = ("Rotation", GpuType.Float, [0.7]), ["Life"] = ("Lifetime", GpuType.Float, [100]),
        ["Time"] = ("Rotation", GpuType.Float, [0.7]), ["Number"] = ("Rotation", GpuType.Float, [0.7]), ["Amount"] = ("Rotation", GpuType.Float, [0.7]), // One by One
        ["Density"] = ("Rotation", GpuType.Float, [0.7]), // End in Water: more than Water From, so its particle ends
        ["Normal"] = ("Velocity", GpuType.Float3, [0, 0, 0]) // an output of the Location modules, seen through an attribute
    };

    public static void Run()
    {
        using var native = new GroupInputDefaultTests.NativeLibraryScope();
        var modules = CpuParticleModuleLibrary.CommonModuleIds.Except([CpuParticleModuleLibrary.SpawnPerUnitDistanceId, CpuParticleModuleLibrary.CameraOffsetId,
                CpuParticleModuleLibrary.FlatOnGroundId, CpuParticleModuleLibrary.StretchBySpeedId, CpuParticleModuleLibrary.ModelLookAtId, CpuParticleModuleLibrary.TwinkleId])
            .Concat([CpuParticleModuleLibrary.SphereLocationId, CpuParticleModuleLibrary.BoxLocationId, CpuParticleModuleLibrary.TorusLocationId, CpuParticleModuleLibrary.ConeLocationId, CpuParticleModuleLibrary.NoiseForceId]).ToArray();
        foreach (var id in modules)
        {
            CpuParticleModuleLibrary.TryCreate(id, out var asset);
            Require(GroupPlaces.IsUsable(asset.Graph, NodePlace.GpuSpawn) && GroupPlaces.IsUsable(asset.Graph, NodePlace.GpuUpdate), $"{asset.Name} is offered in both kernels.");
            foreach (var changed in new[] { false, true }) Compare(native.Handle, asset, changed);
        }
        VerifyMovedEmitter();
        Console.WriteLine($"  {modules.Length} standard modules give the CPU's values in a kernel, with their numbers and with other settings");
    }

    private static StandardModuleInstance Place(GroupAsset asset, bool changed)
    {
        var settings = new List<(string, object)>();
        foreach (var item in changed ? asset.Graph.ExposedItems!.Where(item => item.Targets[0].ParameterId is not null) : [])
        {
            if (item.Id == CpuParticleModuleLibrary.ColorKeysItemId || item.Id == CpuParticleModuleLibrary.ColorBetweenItemId)
            {
                // The particle is at 0 to 0.0007 of its life here, between the two keys from the second step on.
                settings.Add((item.Name, item.Id == CpuParticleModuleLibrary.ColorBetweenItemId ? "smooth" : new[] { new { position = .0001, color = new[] { 2, .5, 0, 1 } }, new { position = .001, color = new[] { 0, 1, 3, .5 } } }));
                continue;
            }
            var value = asset.Graph.Nodes.Single(node => node.Id == item.Targets[0].NodeId).Parameters!.Single(parameter => parameter.Id == "value").Value;
            settings.Add((item.Name, value.ValueKind == System.Text.Json.JsonValueKind.Array ? value.EnumerateArray().Select(number => number.GetDouble() + (item.Name.Contains("Color", StringComparison.Ordinal) && number.GetDouble() > 0.5 ? -0.3 : 0.3)).ToArray() : value.GetDouble() + (item.Name is "Octaves" or "Seed" ? 1 : 0.3)));
        }
        return StandardModuleInstance.Create(asset.Id, Guid.NewGuid(), null, 0, 0, [.. settings]);
    }

    /// <summary>The input pins that take a value of the particle, not a setting.</summary>
    private static IEnumerable<GraphNodeSnapshot> Wired(GraphSnapshot graph) =>
        graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind) && graph.ExposedItems!.All(item => item.Name != node.Name));

    private static void Compare(IntPtr library, GroupAsset asset, bool changed)
    {
        var module = Place(asset, changed);
        foreach (var output in module.Node.ChildGraph!.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind) && Pins.ContainsKey(node.Name)))
        {
            var label = $"{asset.Name}.{output.Name}{(changed ? " with other settings" : "")}";
            var graph = Cpu(module, output);
            var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var seed = CoreValues.ParticleSeed(CoreValues.InstanceSystemSeed(1, 0), GpuKernelGroupTests.FirstId(library, graph, system.Id));
            var kernel = Kernel(module, output);
            var lanes = ParticleAbi.FloatComponentCount(Pins[output.Name].Type);
            VariableTests.Steps(library, graph, label, 5, (frame, lane) =>
            {
                var gpu = GpuKernelGroupTests.Written(kernel, Pins[output.Name].Attribute, Attributes((float)(frame * Frame), seed), Uniforms([0, 0, 0]));
                for (var index = 0; index < lanes; index++)
                    Require(Math.Abs(gpu[index] - lane(index)) <= Math.Max(1, Math.Abs(lane(index))) * 1e-5, $"{label}, step {frame}, lane {index}: CPU {lane(index)}, GPU {gpu[index]}.");
            });
        }
    }

    // The particle of ParticleGoalTests.Container lives for 100 s.
    private static Dictionary<string, float[]> Attributes(float age, uint seed) => new(Pins.Values.DistinctBy(pin => pin.Attribute).ToDictionary(pin => pin.Attribute, pin => pin.Value.Select(value => (float)value).ToArray()))
    {
        ["Age"] = [age], ["Seed"] = [BitConverter.UInt32BitsToSingle(seed)]
    };

    private static Dictionary<string, float[]> Uniforms(float[] step)
    {
        Dictionary<string, float[]> result = new() { ["time"] = [0], ["deltaTime"] = [(float)Frame], ["particleId"] = [0] };
        float[] place = [1, 2, 3];
        for (var row = 0; row < 4; row++)
        {
            float[] Row(float last) => [row == 0 ? 1 : 0, row == 1 ? 1 : 0, row == 2 ? 1 : 0, last];
            result[$"emitterRow{row}"] = Row(row < 3 ? place[row] : 1);
            result[$"emitterDeltaRow{row}"] = Row(row < 3 ? step[row] : 1);
        }
        return result;
    }

    /// <summary>The module in the Update of a CPU particle; the color shows the output.</summary>
    private static GraphSnapshot Cpu(StandardModuleInstance module, GraphNodeSnapshot output) => ParticleGoalTests.Edit(ParticleGoalTests.Container(), update: stage =>
    {
        GraphNodeSnapshot Of(string kind) => stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == kind);
        var (entry, end) = (Of("CpuParticleStageEvent"), Of("CpuParticleAttributesOutput"));
        List<GraphNodeSnapshot> nodes = [entry, end, module.Node];
        List<GraphConnectionSnapshot> edges = [new(entry.Id, end.Id, "signal", "then")];
        foreach (var pin in Wired(module.Node.ChildGraph!))
        {
            var value = pin.Name switch
            {
                "Delta" => Node("CpuParticleStepDelta"),
                "Life" or "Rotation" or "Time" or "Number" or "Density" => Node("Float", ("value", "float", Pins[pin.Name].Value[0])),
                "Color" => Node("Color", ("value", "color", Pins[pin.Name].Value)),
                "Size" => Node("FloatX2", ("value", "vector2", Pins[pin.Name].Value)),
                _ => Node("FloatX3", ("value", "vector3", Pins[pin.Name].Value))
            };
            nodes.Add(value);
            edges.Add(new(value.Id, module.Node.Id, module.In(pin.Name), GraphNodeDefinition.Find(value.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
        }
        var (source, port) = (module.Node.Id, module.Out(output.Name));
        if (Pins[output.Name].Type != GpuType.Float4)
        {
            var (vector, color) = (Node("ComposeVector4"), Node("Vector4ToColor"));
            nodes.AddRange([vector, color]);
            var lanes = ParticleAbi.FloatComponentCount(Pins[output.Name].Type);
            if (lanes == 1) edges.Add(new(source, vector.Id, "r", port));
            else
            {
                var split = Node(lanes == 2 ? "BreakVector2" : "BreakVector3");
                nodes.Add(split);
                edges.Add(new(source, split.Id, "a", port));
                for (var lane = 0; lane < lanes; lane++) edges.Add(new(split.Id, vector.Id, "rgb"[lane].ToString(), "xyz"[lane].ToString()));
            }
            edges.Add(new(vector.Id, color.Id, "a", GraphNodeDefinition.Find(vector.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
            (source, port) = (color.Id, GraphNodeDefinition.Find(color.Kind)!.OutputPorts?.FirstOrDefault()?.Id!);
        }
        edges.Add(new(source, end.Id, "color", port));
        return new(nodes, edges);
    });

    /// <summary>The module's card in the Update kernel, its pins on the attributes.</summary>
    private static KernelGraph Kernel(StandardModuleInstance module, GraphNodeSnapshot output)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = GpuParticleEditorService.Create(graph).Id;
        var particle = graph.CreateSnapshot().Nodes.Single(node => node.Id == id);
        var state = GpuParticleEditorService.ReadState(particle);
        List<GpuNode> nodes = [];
        List<string> pins = [];
        foreach (var pin in Wired(module.Node.ChildGraph!))
        {
            nodes.Add(pin.Name == "Delta" ? new() { Id = "Delta", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "deltaTime" }
                : new() { Id = pin.Name, Op = GpuOp.ReadAttribute, Type = Pins[pin.Name].Type, Attribute = Pins[pin.Name].Attribute });
            pins.Add(module.In(pin.Name));
        }
        List<string> wires = [.. nodes.Select(node => node.Id)];
        nodes.Add(new() { Id = "card", Op = GpuOp.Group, Type = GpuType.Float, Attribute = module.Node.Id.ToString("D"), Inputs = wires, GroupPins = pins });
        nodes.Add(new() { Id = "out", Op = GpuOp.GroupOutput, Type = Pins[output.Name].Type, Inputs = ["card"], Attribute = module.Out(output.Name) });
        var placed = GpuParticleEditorService.WithState(particle, state with { Program = state.Program with { Kernels = [.. state.Program.Kernels.Select(kernel => kernel.Id != "update" ? kernel
            : new KernelGraph { Id = "update", Stage = KernelStage.Update, Nodes = nodes, Writes = [new("write", Pins[output.Name].Attribute, "out")] })] } })
            with { ChildGraph = new([.. particle.ChildGraph?.Nodes ?? [], module.Node], particle.ChildGraph?.Connections ?? []) };
        var program = GpuKernelGroupTests.Expanded(placed).Program;
        _ = GpuCompiler.Compile(program);
        return program.Kernels.Single(kernel => kernel.Id == "update");
    }

    // The emitter stands still in the particles above; here it moved by a step in this frame.
    private static void VerifyMovedEmitter()
    {
        CpuParticleModuleLibrary.TryCreate(CpuParticleModuleLibrary.InheritVelocityId, out var asset);
        var module = StandardModuleInstance.Create(asset.Id, Guid.NewGuid(), null, 0, 0, ("Amount", 0.5));
        var kernel = Kernel(module, module.Node.ChildGraph!.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind)));
        var velocity = GpuKernelGroupTests.Written(kernel, "Velocity", Attributes(0, 0), Uniforms([0.1f, 0, -0.2f]));
        foreach (var (lane, want) in new[] { (0, 3 + 0.1 * 60 * 0.5), (1, -4), (2, 1.5 - 0.2 * 60 * 0.5) })
            Require(Math.Abs(velocity[lane] - want) < 1e-4, $"Inherit Velocity, lane {lane}: {velocity[lane]}, not {want}.");
    }
}
