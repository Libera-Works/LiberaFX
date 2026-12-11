using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

internal static class TemporalGraphTests
{
    internal static void Run(string directory)
    {
        var editor = new GraphWorkspaceViewModel(new UndoRedoManager());
        var editable = editor.CreateNode(new GraphNodeKind("PreviousValue"));
        editor.SetParameter(editable, "valueType", JsonSerializer.SerializeToElement(2));
        Require(editable.Definition.GetInputPortType("value") == "FloatX3" && editable.Definition.GetOutputPortType("current") == "FloatX3", "Previous Value type selector must update both pins.");
        Require(editor.History.Undo() && editor.Nodes.Single().Definition.GetInputPortType("value") == "Float", "History type changes must support Undo.");
        foreach (var type in TemporalValueSchema.Types)
        {
            var history = Node("PreviousValue") with { Parameters = [new("valueType", TemporalValueSchema.TypeParameter, JsonSerializer.SerializeToElement(Array.IndexOf(TemporalValueSchema.Types, type)))] };
            var source = Node(type == "Matrix" ? "MatrixCompose" : type);
            var graph = new GraphSnapshot([source, history], [new(source.Id, history.Id, "value", type == "Matrix" ? "value" : null)]);
            GraphValidator.ValidateDocument(graph);
            _ = VfxProgram.Compile(graph).ToBinary();
        }
        foreach (var sample in new[] { "CpuFountain", "GpuCurl100k" })
        {
            var graph = ParticleEmission.Migrate(ParticleSamples.Create(sample));
            var system = graph.Nodes.Single(n => ParticleEmission.IsContainer(n.Kind));
            var stage = ParticleEmission.Stage(system.ChildGraph)!;
            var context = Node("EmitterContext");
            var reset = Node("GroupInputSignal") with { Name = "Reset history" };
            var outputs = new List<GraphNodeSnapshot>();
            var edges = new List<GraphConnectionSnapshot>();
            var observed = new List<Guid>();
            foreach (var port in new[] { "time", "previousTime", "deltaTime", "matrix", "previousMatrix" })
            {
                var matrixPort = port.Contains("Matrix", StringComparison.OrdinalIgnoreCase);
                var output = Node(matrixPort ? "AddVector3" : "Add");
                observed.Add(output.Id); outputs.Add(output);
                if (matrixPort)
                {
                    var split = Node("DecomposeTransform"); outputs.Add(split);
                    edges.Add(new(context.Id, split.Id, "matrix", port));
                    edges.Add(new(split.Id, output.Id, "a", "position"));
                }
                else edges.Add(new(context.Id, output.Id, "a", port));
            }
            stage = stage with { ChildGraph = stage.ChildGraph! with
            { Nodes = [.. stage.ChildGraph.Nodes, context, reset, .. outputs], Connections = [.. stage.ChildGraph.Connections, .. edges, new(reset.Id, context.Id, "reset")] } };
            // Bundled samples already feed the system's Emitter Matrix from their Owner Matrix (#92).
            Require(graph.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "emitterMatrix" &&
                graph.Nodes.Any(n => n.Id == e.SourceNodeId && OwnerMatrixLowering.IsNode(n.Kind))), "The sample emits from its Owner Matrix.");
            var resetInput = Node("InputSignal") with { Parameters = [new("name", "string", JsonSerializer.SerializeToElement("Reset"))] };
            system = system with { ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph.Nodes.Select(n => n.Id == stage.Id ? stage : n).ToArray() } };
            graph = graph with { Nodes = [.. graph.Nodes.Select(n => n.Id == system.Id ? system : n), resetInput], Connections = [.. graph.Connections, new(resetInput.Id, system.Id, ParticleEmission.PortId(reset.Id), "then")] };
            GraphValidator.ValidateDocument(graph);
            var package = SpawnableGroupPackage.Compile(graph);
            File.WriteAllBytes(Path.Combine(directory, sample + "-context.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
            File.WriteAllBytes(Path.Combine(directory, sample + "-context.ids"), observed.SelectMany(id => id.ToByteArray(true)).ToArray());
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager()); workspace.InitializeFromSnapshot(graph);
            using var stream = new MemoryStream(); var files = new ProjectFileService();
            files.SaveAsync(stream, workspace).GetAwaiter().GetResult();
            Require(JsonDocument.Parse(stream.ToArray()).RootElement.GetProperty("FormatVersion").GetInt32() == LiberaFx.Models.FormatVersions.Project, "Temporal graphs save as format 1.");
            stream.Position = 0; Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), files.LoadAsync(stream).GetAwaiter().GetResult().Graph), "Context must survive save/load.");
            File.WriteAllBytes(Path.Combine(directory, sample + "-context.lfxproj"), stream.ToArray());
            var outdated = System.Text.Json.Nodes.JsonNode.Parse(stream.ToArray())!; outdated["FormatVersion"] = 2;
            using var oldStream = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(outdated.ToJsonString()));
            try { files.LoadAsync(oldStream).GetAwaiter().GetResult(); throw new Exception("A project of an unsupported format version was accepted."); }
            catch (InvalidDataException) { }
        }
        try { GraphValidator.ValidateDocument(new([Node("EmitterContext")], [])); throw new Exception("Context accepted outside emission."); }
        catch (InvalidDataException) { }
        Console.WriteLine("Temporal graph compilation, shared CPU/GPU context, type validation and persistence passed.");
    }
    private static GraphNodeSnapshot Node(string name) => ParticleEmission.Node(name, Guid.NewGuid(), 0, 0);
    private static void Require(bool value, string message) { if (!value) throw new Exception(message); }
}
