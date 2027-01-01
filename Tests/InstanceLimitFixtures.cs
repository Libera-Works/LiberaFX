using LiberaFx.Tests;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

// #376: a fast weapon for the three engines' tests. Every "fire" spawns one instance of the Spawnable Group "Shot",
// which lives for a quarter of a second; a living instance answers "report" with "here". The engines set a small limit,
// fire more than fits, and expect: the effect goes on, warns once, and spawns again when there is room.
internal static class InstanceLimitFixtures
{
    private const double ShotLife = 0.25;

    internal static void Write(string? folder)
    {
        var life = Node("LifeTime", ("seconds", ShotLife));
        var report = Node("InstanceInputSignal", ("name", "report"));
        var here = Node("InstanceOutputSignal", ("name", "here"));
        var shot = Node("SpawnableGroup") with
        {
            Name = "Shot",
            ChildGraph = new GraphSnapshot([life, report, here], [new(report.Id, here.Id, "signal", "then")])
        };
        var fire = Node("InputSignal", ("name", "fire"));
        var graph = new GraphSnapshot([fire, shot], [new(fire.Id, shot.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        if (package.Templates.Count != 1) throw new InvalidOperationException("The weapon has one Spawnable Group.");
        if (string.IsNullOrWhiteSpace(folder)) return;
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "InstanceLimit.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllBytes(Path.Combine(folder, "InstanceLimit.container"), shot.Id.ToByteArray(bigEndian: true));
        WriteSharedModel(folder);
        WriteSprites(folder, "SpriteShots", Sprite(RunsOnSetting.Cpu));
        WriteSprites(folder, "GpuSpriteShots", Sprite(RunsOnSetting.Gpu));
        // Every shot has fluids: ManyFluids.lfxp small ones, a flat one and a volume, of which many run at once; LargeFluid.lfxp one of
        // 144 MiB, of which an effect holds three (limit effect-gpu-memory).
        WriteFluids(folder, "ManyFluids", new GpuEditorState { Fluid2D = new Fluid2DSettings { Width = 16, Height = 16 } },
            new GpuEditorState { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke, 16) });
        WriteFluids(folder, "LargeFluid", new GpuEditorState { Fluid2D = new Fluid2DSettings { Width = 1024, Height = 1024, PressureIterations = 1 } });
    }

    private static void WriteFluids(string folder, string name, params GpuEditorState[] fluids)
    {
        var shot = Node("SpawnableGroup") with
        {
            Name = "Shot",
            ChildGraph = new GraphSnapshot([Node("LifeTime", ("seconds", ShotLife)), LocalFieldTestGraphs.Container([.. fluids.Select(state =>
                CardEmission.WithState(Node(state.Fluid3D is null ? "Fluid2D" : "Fluid3D"), state))])], [])
        };
        var fire = Node("InputSignal", ("name", "fire"));
        var graph = new GraphSnapshot([fire, shot], [new(fire.Id, shot.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(folder, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
    }

    /// <summary>#394: the same weapon, but every shot shows one fixed model with many triangles. The instances share the
    /// model, so more of them play than would fit in the engines' memory limit if each had its own.</summary>
    private static void WriteSharedModel(string folder)
    {
        var sample = TestGraphs.Open("SimpleSlash");
        var draw = sample.Nodes.Single(node => DirectDrawSchema.IsNode(node.Kind));
        var model = sample.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var wire = sample.Connections.Single(edge => edge.SourceNodeId == model.Id && edge.TargetNodeId == draw.Id);
        model = ProceduralGraph.WithRecipe(model with { ChildGraph = null }, new ProceduralRecipe
        {
            Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Sphere"), SegmentsU = 256, SegmentsV = 128
        });
        var shot = Node("SpawnableGroup") with
        {
            Name = "Shot",
            ChildGraph = new GraphSnapshot([Node("LifeTime", ("seconds", ShotLife)), model, draw], [wire])
        };
        var fire = Node("InputSignal", ("name", "fire"));
        var graph = new GraphSnapshot([fire, shot], [new(fire.Id, shot.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(folder, "SharedModel.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    /// <summary>The same weapon with one sprite per shot, at the place that comes with the Signal "hit".</summary>
    private static void WriteSprites(string folder, string name, GraphNodeSnapshot sprite)
    {
        var place = Node("InstanceMatrix");
        var shot = Node("SpawnableGroup") with
        {
            Name = "Shot",
            ChildGraph = new GraphSnapshot([Node("LifeTime", ("seconds", ShotLife)), place, sprite], [new(place.Id, sprite.Id, "emitterMatrix", "value")])
        };
        var hit = Node("InputSignal", ("name", "hit"), ("valueType", 7)); // World Position
        var at = Node("Transform");
        var graph = new GraphSnapshot([hit, at, shot], [new(hit.Id, shot.Id, "spawn", "then"), new(hit.Id, at.Id, "position", "value"),
            new(at.Id, shot.Id, InstanceMatrixLowering.PortId, "value")]) { AutoDestroyWhenIdle = false };
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(folder, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    // One particle of one metre that stands still where its Emitter Matrix is.
    private static GraphNodeSnapshot Sprite(int runsOn)
    {
        var card = Node("CpuParticle", ("rate", 0.0), ("burst", 1), ("capacity", 1), (RunsOnSetting.ParameterId, runsOn));
        var child = CpuParticleSchema.CreateChild(card.Kind);
        GraphNodeSnapshot With(GraphNodeSnapshot node, double[] value) =>
            node with { Parameters = [.. node.Parameters!.Select(item => item with { Value = JsonSerializer.SerializeToElement(value) })] };
        GraphNodeSnapshot Start(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) switch
        {
            "FloatX2" => With(node, [1, 1]),
            "FloatX3" => With(node, [0, 0, 0]),
            _ => node
        };
        return card with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node =>
            ParticleEmission.IsStage(node.Kind) ? ParticleEmission.Create(card.Id, 0, 1) :
            CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn" ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(Start)] } } : node)] } };
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        var parameters = values.Select(value => new NodeParameterSnapshot(value.Id,
            definition.Parameters.Single(parameter => parameter.Id == value.Id).Type, JsonSerializer.SerializeToElement(value.Value))).ToArray();
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }
}
