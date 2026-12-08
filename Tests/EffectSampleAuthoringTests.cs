using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Compilation;

internal static class EffectSampleAuthoringTests
{
    public static void Run()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var existing = graph.CreateNode(GraphNodeKind.Float);
        var model = new EngineAsset("/Engine/BasicShapes/Cube.Cube", "Cube", "model", "Unreal",
            Materials: [new(0, "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial", "Basic",
                [new("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1, 1, 1, 1 }))])]);
        _ = EffectSampleAuthoring.Create(graph, model, new("Unreal", model.Path), "color-box");
        // The color box is an Engine Model whose colour material pin follows Time, drawn by a Direct Draw.
        var engineModel = graph.Nodes.Single(node => node.Definition.TypeName == "EngineModel");
        var pin = RenderNodeSchema.Read(engineModel.Definition, engineModel.Parameters).Single().Id;
        Require(graph.Connections.Any(connection => connection.Target.Id == engineModel.Id && connection.TargetPortId == pin),
            "The time-driven color must connect to the actual material pin.");
        Require(graph.Nodes.Count(node => DirectDrawSchema.IsNode(node.Definition.Kind)) == 1, "The color box is one Direct Draw.");
        var bytecode = SpawnableGroupPackage.Compile(graph.CreateSnapshot()).ParentBytecode;
        Require(bytecode.AsSpan().IndexOf(engineModel.Id.ToByteArray(bigEndian: true)) < 0 &&
            bytecode.AsSpan().IndexOf(existing.Id.ToByteArray(bigEndian: true)) >= 0,
            "Draw bindings must be separate from the portable CPU bytecode, preserving existing nodes.");
        var input = DrawJson.Model(graph.CreateSnapshot()).GetProperty("inputs").EnumerateArray()
            .Single(item => item.GetProperty("id").GetString() == pin);
        Require(input.GetProperty("sourceNodeId").ValueKind == JsonValueKind.String,
            "Compiled bindings must bind the material's computed source, not its default.");
        Require(graph.History.Undo() && graph.Nodes.Count == 1 && graph.Nodes.Single().Id == existing.Id,
            "Sample creation must be one undoable edit without removing pre-existing nodes.");
        Require(graph.History.Redo(), "Sample redo must restore the full graph.");
        _ = SpawnableGroupPackage.Compile(graph.CreateSnapshot());

        var sprite = new EngineAsset("/Game/Effects/Flash.Flash", "Flash", "texture", "Unreal", 256, 256);
        _ = EffectSampleAuthoring.Create(graph, sprite,
            new("Unreal", sprite.Path, AtlasColumns: 4, AtlasRows: 4, FramesPerSecond: 16), "hitmark", 0.5);
        // The hitmark plays the 16 cells once over 0.5 s and fades out in its Sprite renderer's Render Graph.
        var hit = graph.CreateSnapshot().Nodes.Last(node => DirectDrawSchema.IsNode(node.Kind));
        var data = DrawJson.SpriteData(hit)!;
        var card = hit.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
        Require(data.Frames.Count == 16 && data.Fps == 32 && !data.Loop &&
            card.ChildGraph!.Connections.Any(edge => edge.TargetPortId == "color" &&
                card.ChildGraph.Nodes.Single(node => node.Id == edge.SourceNodeId).Kind.Value == "Vector4ToColor"),
            "Hitmark playback and alpha fade must reach the sprite renderer.");
        _ = SpawnableGroupPackage.Compile(graph.CreateSnapshot());
    }

    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }
}
