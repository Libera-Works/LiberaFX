using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Compilation;

internal static class SolarSystemSampleTests
{
    public static void Run(string? fixtureDirectory = null)
    {
        using var saved = new MemoryStream();
        SolarSystemSample.SaveAsync(saved).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult();
        var graph = loaded.Graph;
        var program = DrawJson.Program(graph);
        using var bundled = File.OpenRead(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "SolarSystem.lfxproj"));
        var bundledGraph = Task.Run(() => ProjectDocumentReader.LoadAsync(bundled)).GetAwaiter().GetResult().Graph;
        Require(DrawJson.Program(bundledGraph).TypedInstructions.Count == program.TypedInstructions.Count,
            "The delivered sample must load and compile, not only the in-memory factory.");
        Require(loaded.History is not null && program.BinaryVersion >= 3,
            "The saved sample must load with its history and compile with portable math.");
        // Each body is an Engine Model drawn by a Direct Draw placed by its world matrix (rows computed by the program).
        var draws = DrawJson.Draws(graph);
        Require(draws.Length == 7, "Sun, four planets, Moon and a visible Earth self-spin marker must render.");
        foreach (var draw in draws)
        {
            var model = draw.GetProperty("model");
            Require(model.GetProperty("materials")[0].GetProperty("path").GetString() == "builtin:unlit-color",
                "Sample colors require the explicit real builtin unlit material override.");
            Require(model.GetProperty("assetPath").GetString()!.StartsWith("/Engine/BasicShapes/"),
                "The sample must not depend on external project content.");
            Require(draw.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4, "Every body follows its world matrix.");
            Require(model.GetProperty("inputs").EnumerateArray().Any(input => input.TryGetProperty("materialParameter", out var material) &&
                material.ValueKind == JsonValueKind.Object && material.GetProperty("name").GetString() == "Color"),
                "Builtin shape colors must bind an actual material parameter.");
        }
        var spin = graph.Nodes.Single(node => node.Name == "Earth independent self-spin radians");
        var changed = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != spin.Id ? node : node with
            {
                Parameters = [new("b", "float", JsonSerializer.SerializeToElement(-3d))]
            }).ToArray()
        };
        var changedProgram = DrawJson.Program(changed);
        var ancestors = Ancestors(graph, graph.Nodes.Single(node => node.Name == "Moon world matrix").Id);
        Require(!ancestors.Contains(spin.Id), "Moon must not inherit Earth's independent display rotation.");
        Require(ancestors.Contains(graph.Nodes.Single(node => node.Name == "Earth orbit radians").Id),
            "Moon must inherit Earth's animated orbital position.");

        // A translated, rotated parent catches reversed multiplication and lost homogeneous W.
        var matrixGraph = new MatrixGraphAuthoring();
        var parent = matrixGraph.Multiply(matrixGraph.Translation(10, 20, 30, "parent translation"),
            matrixGraph.RotationZ(matrixGraph.Scalar(Math.PI / 2, "quarter turn"), "parent rotation"), "parent");
        var child = matrixGraph.Multiply(parent, matrixGraph.Translation(3, 0, 0, "child offset"), "child");
        var position = matrixGraph.Position(child, "child");
        var matrixProgram = VfxProgram.Compile(matrixGraph.Snapshot);
        if (fixtureDirectory is null) return;
        Directory.CreateDirectory(fixtureDirectory);
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "SolarSystem.lfxproj"), saved.ToArray());
        Export("solar-bundled", bundledGraph, DrawJson.Program(bundledGraph), 2.4);
        Export("solar", graph, program, 2.4);
        Export("solar-spin-changed", changed, changedProgram, -3);
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "matrix.lfxp"), EffectBinary.Compile(matrixGraph.Snapshot));
        if (!matrixProgram.TypedInstructions.Any(item => item.NodeId == position.NodeId))
            throw new InvalidOperationException("The matrix output must remain addressable in the compiled program.");
        File.WriteAllText(Path.Combine(fixtureDirectory, "matrix.checks"), $"0 {position.NodeId:N} 3 10 23 30\n");

        void Export(string name, GraphSnapshot snapshot, VfxProgram compiled, double earthSpin)
        {
            File.WriteAllBytes(Path.Combine(fixtureDirectory, name + ".lfxp"), EffectBinary.Compile(snapshot));
            var nativeFixture = Path.Combine(fixtureDirectory, name);
            Directory.CreateDirectory(nativeFixture);
            File.WriteAllBytes(Path.Combine(nativeFixture, "program.lfxp"), EffectBinary.Compile(snapshot));
            // The package carries the Direct Draws; engine checks of the old standalone Model Draws are gone.
            File.WriteAllBytes(Path.Combine(nativeFixture, "render-config.json"), SpawnableGroupPackage.Compile(snapshot).RootRenderConfiguration);
            _ = compiled;
            _ = earthSpin;
        }
    }

    private static HashSet<Guid> Ancestors(GraphSnapshot graph, Guid target)
    {
        var result = new HashSet<Guid>();
        void Visit(Guid node)
        {
            foreach (var connection in graph.Connections.Where(connection => connection.TargetNodeId == node))
                if (result.Add(connection.SourceNodeId)) Visit(connection.SourceNodeId);
        }
        Visit(target);
        return result;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
