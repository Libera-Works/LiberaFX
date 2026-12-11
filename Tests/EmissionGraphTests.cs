using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

internal static class EmissionGraphTests
{
    public static void Run(string directory)
    {
        Directory.CreateDirectory(directory);
        var migratedGraphs = new List<GraphSnapshot>();
        foreach (var sample in new[] { "CpuFountain", "GpuCurl100k" })
        {
            var legacy = ParticleSamples.Create(sample);
            var system = legacy.Nodes.Single(n => ParticleEmission.IsContainer(n.Kind));
            if (CpuParticleSchema.IsContainer(system.Kind))
            {
                system = system with { Parameters = [.. system.Parameters?.Where(p => p.Id is not "rate" and not "burst") ?? [],
                    new("rate", "float", JsonSerializer.SerializeToElement(4d)), new("burst", "int", JsonSerializer.SerializeToElement(2))] };
                legacy = legacy with { Nodes = legacy.Nodes.Select(n => n.Id == system.Id ? system : n).ToArray() };
            }
            else
            {
                var state = GpuParticleEditorService.ReadState(system);
                state = state with { Program = state.Program with { SpawnRate = 4, InitialBurst = 2 } };
                system = system with { Parameters = [.. system.Parameters?.Where(p => p.Id != GpuParticleEditorService.ParameterId) ?? [],
                    new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } }))] };
                legacy = legacy with { Nodes = legacy.Nodes.Select(n => n.Id == system.Id ? system : n).ToArray() };
            }
            var graph = ParticleEmission.Migrate(legacy);
            Require(GraphSnapshot.ContentEquals(graph, ParticleEmission.Migrate(graph)), "Migration must be idempotent.");
            Require(GraphSnapshot.ContentEquals(graph, ParticleEmission.Migrate(legacy)), "Migration must preserve deterministic IDs.");
            GraphValidator.ValidateDocument(graph);
            var migrated = graph.Nodes.Single(n => n.Id == system.Id);
            migratedGraphs.Add(graph);
            var stage = ParticleEmission.Stage(migrated.ChildGraph)!;
            Require(stage.ChildGraph!.Nodes.Any(n => n.Kind.Value == "EmissionStart"), "Initial burst must be represented by a start event.");
            var package = SpawnableGroupPackage.Compile(graph);
            Require(package.OnStartNodeId is not null, "Emission Start must be registered in the package lifecycle.");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            SpawnableGroupPackageBinary.Deserialize(bytes);
            File.WriteAllBytes(Path.Combine(directory, sample + ".lfxp"), bytes);
            if (CpuParticleSchema.IsContainer(system.Kind))
            {
                var quietStage = stage with { ChildGraph = stage.ChildGraph with { Nodes = stage.ChildGraph.Nodes.Select(n =>
                    n.Kind.Value == "EmitterRate" ? n with { Parameters = [new("rate", "float", JsonSerializer.SerializeToElement(0d))] } : n).ToArray() } };
                var quietSystem = migrated with { ChildGraph = migrated.ChildGraph! with { Nodes = migrated.ChildGraph.Nodes.Select(n => n.Id == stage.Id ? quietStage : n).ToArray() } };
                var quietGraph = graph with { Nodes = graph.Nodes.Select(n => n.Id == system.Id ? quietSystem : n).ToArray() };
                var quietPackage = SpawnableGroupPackage.Compile(quietGraph);
                Require(!quietPackage.DynamicEmissionKeepAlive, "Initial-only emission must be allowed to finish naturally.");
                File.WriteAllBytes(Path.Combine(directory, "initial-only.lfxp"), SpawnableGroupPackageBinary.Serialize(quietPackage));
            }
            var output = stage.ChildGraph.Nodes.Single(n => GroupBoundarySchema.IsOutput(n.Kind));
            File.WriteAllBytes(Path.Combine(directory, sample + ".ids"), [.. system.Id.ToByteArray(true), .. output.Id.ToByteArray(true)]);
            var savedWorkspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            savedWorkspace.InitializeFromSnapshot(graph);
            using (var saved = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(saved, savedWorkspace).GetAwaiter().GetResult();
                File.WriteAllBytes(Path.Combine(directory, sample + ".lfxproj"), saved.ToArray());
            }
            if (GpuParticleEditorService.IsGpu(system.Kind))
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                Require(render.RootElement.GetProperty("gpuBurstTriggers").GetArrayLength() == 1, "GPU must consume emission total differences.");
                using var gpu = JsonDocument.Parse(package.RootGpuPrograms);
                var metadata = gpu.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("metadata");
                Require(metadata.GetProperty("spawnRate").GetDouble() == 0, "GPU internal rate must not duplicate graph emission.");
            }
            VerifyEditing(graph, system.Id);
            VerifyLegacyBurst(legacy, system.Id);
        }
        var mixed = new GraphSnapshot(migratedGraphs.SelectMany(g => g.Nodes).ToArray(), migratedGraphs.SelectMany(g => g.Connections).ToArray());
        var mixedPackage = SpawnableGroupPackage.Compile(mixed);
        Require(mixedPackage.OnStartNodeId is not null, "CPU and GPU must share a valid scope start entry.");
        File.WriteAllBytes(Path.Combine(directory, "mixed.lfxp"), SpawnableGroupPackageBinary.Serialize(mixedPackage));
        Console.WriteLine("Emission graph: CPU/GPU compilation, migration, editing and persistence passed.");
    }

    private static void VerifyEditing(GraphSnapshot graph, Guid systemId)
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        workspace.InitializeFromSnapshot(graph);
        // Loading normalizes the document (a GPU Particle gets one renderer node per sprite step), so Undo
        // returns to the loaded graph, not to the raw migration result.
        var loaded = workspace.CreateSnapshot();
        var owner = workspace.Nodes.Single(n => n.Id == systemId);
        Require(owner.Definition.InputPorts!.All(p => p.Id is not "burstTrigger" and not "burstCount"), "Legacy Burst pins must be removed.");
        Require(owner.InlineParameters.All(p => p.Id is not "rate" and not "burst" and not "burstCount"), "Legacy parameters must be hidden.");
        Require(workspace.EnterGraph(owner), "Particle overview must be navigable.");
        Require(workspace.EnterGraph(workspace.Nodes.Single(n => ParticleEmission.IsStage(n.Definition.Kind))), "Emission must be editable.");
        var burst = workspace.Nodes.Single(n => n.Name == "Initial Burst");
        workspace.SetParameter(burst, "value", JsonSerializer.SerializeToElement(7d));
        var changed = workspace.CreateSnapshot();
        Require(history.Undo(), "Emission edits must support Undo.");
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), loaded), "Undo must restore the emission graph.");
        Require(history.Redo() && GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), changed), "Redo must restore the edit.");
        var input = workspace.CreateNode(new GraphNodeKind("GroupInputFloat"));
        input.Name = "Game intensity";
        var inputId = input.Id;
        workspace.NavigateToGraph(0);
        owner = workspace.Nodes.Single(n => n.Id == systemId);
        Require(owner.Definition.InputPorts!.Any(p => p.Id == ParticleEmission.PortId(inputId)), "Emission inputs must appear on the parent.");
        var source = workspace.CreateNode(GraphNodeKind.Float);
        Require(workspace.TryConnectNodes(source, owner, out _, ParticleEmission.PortId(inputId)), "External numeric input must connect.");
        using var stream = new MemoryStream();
        var files = new ProjectFileService();
        files.SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        var reloaded = files.LoadAsync(stream).GetAwaiter().GetResult();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), reloaded.Graph), "Emission must survive project save/load.");
        workspace.PasteSnapshot(reloaded.Graph, 400, 0);
        GraphValidator.ValidateDocument(workspace.CreateSnapshot());
    }

    private static void VerifyLegacyBurst(GraphSnapshot legacy, Guid systemId)
    {
        var signal = ParticleEmission.Node("Signal", Guid.NewGuid(), 0, 0);
        var count = ParticleEmission.Node("Float", Guid.NewGuid(), 0, 0, ("value", 3));
        legacy = legacy with { Nodes = [.. legacy.Nodes, signal, count], Connections = [.. legacy.Connections,
            new(signal.Id, systemId, "burstTrigger"), new(count.Id, systemId, "burstCount")] };
        var migrated = ParticleEmission.Migrate(legacy);
        GraphValidator.ValidateDocument(migrated);
        Require(migrated.Connections.All(e => e.TargetPortId is not "burstTrigger" and not "burstCount"), "Old burst connections must be migrated.");
        SpawnableGroupPackage.Compile(migrated);
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
