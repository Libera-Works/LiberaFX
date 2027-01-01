using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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
        var graphs = new List<GraphSnapshot>();
        foreach (var sample in new[] { "CpuFountain", "GpuCurl100k" })
        {
            // The sample as code makes it: a particle without its Emission stage.
            var bare = ParticleSamples.Create(sample);
            var system = bare.Nodes.Single(n => ParticleEmission.IsContainer(n.Kind));
            var onGpu = sample.StartsWith("Gpu", StringComparison.Ordinal);
            system = system with { Parameters = [.. system.Parameters?.Where(p => p.Id is not "rate" and not "burst") ?? [],
                    new("rate", "float", JsonSerializer.SerializeToElement(4d)), new("burst", "int", JsonSerializer.SerializeToElement(2))],
                ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph.Nodes.Where(n => !ParticleEmission.IsStage(n.Kind)).ToArray() } };
            bare = bare with { Nodes = bare.Nodes.Select(n => n.Id == system.Id ? system : n).ToArray() };
            var graph = ParticleEmission.Complete(bare);
            Require(ReferenceEquals(graph, ParticleEmission.Complete(graph)), "A graph with everything stays as it is.");
            Require(GraphSnapshot.ContentEquals(graph, ParticleEmission.Complete(bare)), "The ids follow from the particle.");
            GraphValidator.ValidateDocument(graph);
            var made = graph.Nodes.Single(n => n.Id == system.Id);
            graphs.Add(graph);
            var stage = ParticleEmission.Stage(made.ChildGraph)!;
            Require(stage.ChildGraph!.Nodes.Any(n => n.Kind.Value == "EmissionStart"), "Initial burst must be represented by a start event.");
            var package = SpawnableGroupPackage.Compile(graph);
            Require(package.OnStartNodeId is not null, "Emission Start must be registered in the package lifecycle.");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            SpawnableGroupPackageBinary.Deserialize(bytes);
            File.WriteAllBytes(Path.Combine(directory, sample + ".lfxp"), bytes);
            if (!onGpu)
            {
                var quietStage = stage with { ChildGraph = stage.ChildGraph with { Nodes = stage.ChildGraph.Nodes.Select(n =>
                    n.Kind.Value == "EmitterRate" ? n with { Parameters = [new("rate", "float", JsonSerializer.SerializeToElement(0d))] } : n).ToArray() } };
                var quietSystem = made with { ChildGraph = made.ChildGraph! with { Nodes = made.ChildGraph.Nodes.Select(n => n.Id == stage.Id ? quietStage : n).ToArray() } };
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
            if (onGpu)
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                Require(render.RootElement.GetProperty("gpuBurstTriggers").GetArrayLength() == 1, "GPU must consume emission total differences.");
                using var gpu = JsonDocument.Parse(package.RootGpuPrograms);
                var metadata = gpu.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("metadata");
                Require(metadata.GetProperty("spawnRate").GetDouble() == 0, "GPU internal rate must not duplicate graph emission.");
            }
            VerifyEditing(graph, system.Id);
        }
        var mixed = new GraphSnapshot(graphs.SelectMany(g => g.Nodes).ToArray(), graphs.SelectMany(g => g.Connections).ToArray());
        var mixedPackage = SpawnableGroupPackage.Compile(mixed);
        Require(mixedPackage.OnStartNodeId is not null, "CPU and GPU must share a valid scope start entry.");
        File.WriteAllBytes(Path.Combine(directory, "mixed.lfxp"), SpawnableGroupPackageBinary.Serialize(mixedPackage));
        Console.WriteLine("Emission graph: CPU/GPU compilation, completion, editing and persistence passed.");
    }

    private static void VerifyEditing(GraphSnapshot graph, Guid systemId)
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        workspace.InitializeFromSnapshot(graph);
        // Loading normalizes the document (a GPU Particle gets one renderer node per sprite step), so Undo
        // returns to the loaded graph, not to the graph that code made.
        var loaded = workspace.CreateSnapshot();
        var owner = workspace.Nodes.Single(n => n.Id == systemId);
        Require(owner.InlineParameters.All(p => p.Id is not "rate" and not "burst"), "What only code sets is not shown.");
        Require(workspace.EnterGraph(owner), "Particle overview must be navigable.");
        Require(workspace.EnterGraph(workspace.Nodes.Single(n => ParticleEmission.IsStage(n.Definition.Kind))), "Emission must be editable.");
        var burst = workspace.Nodes.Single(n => n.Name == "Initial Burst");
        workspace.SetParameter(burst, "value", JsonSerializer.SerializeToElement(7d));
        var changed = workspace.CreateSnapshot();
        Require(history.Undo(), "Emission edits must support Undo.");
        Require(SavedGraph.Same(workspace.CreateSnapshot(), loaded), "Undo must restore the emission graph.");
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
        Require(SavedGraph.Same(workspace.CreateSnapshot(), reloaded.Graph), "Emission must survive project save/load.");
        workspace.PasteDocument(reloaded.Graph, 400, 0);
        GraphValidator.ValidateDocument(workspace.CreateSnapshot());
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
