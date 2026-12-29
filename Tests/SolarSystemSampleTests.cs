using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Cpu;

/// <summary>
/// #230: a solar system (SolarSystemFixture) builds every frame with Transform nodes (Parent + Position / Rotation in
/// degrees / Scale), no row-built matrices. The fixture checks each drawn body's matrix in the production VM
/// against the analytic motion (Core/tests/Math/SolarSystemMatrixTests.cpp, ctest liberafx_solar_system_tests).
/// </summary>
internal static class SolarSystemSampleTests
{
    // Radians per second: orbit and spin of each body; the Sun root is turned by 0.25 rad.
    private static readonly (string Name, double Radius, double Orbit, double Spin, double Size)[] Planets =
    [
        ("Mercury", 170, 1.6, 1.1, 0.18), ("Venus", 270, 1.05, -0.35, 0.28),
        ("Earth", 400, 0.65, 2.4, 0.35), ("Mars", 600, 0.4, 1.8, 0.28)
    ];

    public static void Run(string? fixtureDirectory = null)
    {
        using var saved = new MemoryStream();
        SolarSystemFixture.SaveAsync(saved).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult();
        var graph = loaded.Graph;
        var program = DrawJson.Program(graph);
        Require(loaded.History is not null, "The saved sample must load with its history.");
        BundledSample();

        // Designer-facing: every frame is a Transform node, nothing builds a matrix from rows or vectors.
        foreach (var node in graph.Nodes)
            Require(node.Kind.Value is not ("MatrixCompose" or "MatrixMultiply" or "ComposeVector4" or "BreakVector4" or "DotVector4"),
                $"The sample must not build matrices from rows ({node.Name}).");
        var draws = DrawJson.Draws(graph);
        Require(draws.Length == 7, "Sun, four planets, Moon and a visible Earth self-spin marker must render.");
        foreach (var draw in draws)
        {
            var model = draw.GetProperty("model");
            Require(model.GetProperty("materials")[0].GetProperty("path").GetString() == "builtin:unlit-color",
                "Sample colors require the explicit real builtin unlit material override.");
            Require(model.GetProperty("assetPath").GetString()!.StartsWith("/Engine/BasicShapes/"),
                "The sample must not depend on external project content.");
            Require(model.GetProperty("inputs").EnumerateArray().Any(input => input.TryGetProperty("materialParameter", out var material) &&
                material.ValueKind == JsonValueKind.Object && material.GetProperty("name").GetString() == "Color"),
                "Builtin shape colors must bind an actual material parameter.");
        }
        foreach (var body in DrawnMatrices(graph))
            Require(graph.Nodes.Single(node => node.Id == body.Value).Kind.Value == "Transform",
                $"{body.Key} must be drawn at a Transform node.");

        // Moon follows Earth's orbit, not Earth's spin; changing Earth's spin moves only Earth's body and marker.
        var spin = graph.Nodes.Single(node => node.Name == "Earth spin (degrees)");
        var moonAncestors = Ancestors(GraphSnapshot.WithoutArrangement(graph), DrawnMatrices(graph)["Moon"]);
        Require(!moonAncestors.Contains(spin.Id), "Moon must not inherit Earth's spin.");
        Require(moonAncestors.Contains(graph.Nodes.Single(node => node.Name == "Earth orbit").Id),
            "Moon must inherit Earth's orbit.");

        // A translated, rotated parent catches reversed multiplication and lost homogeneous W (VM vector math).
        var matrixGraph = new MatrixGraphAuthoring();
        var parent = matrixGraph.Multiply(matrixGraph.Translation(10, 20, 30, "parent translation"),
            matrixGraph.RotationZ(matrixGraph.Scalar(Math.PI / 2, "quarter turn"), "parent rotation"), "parent");
        var child = matrixGraph.Multiply(parent, matrixGraph.Translation(3, 0, 0, "child offset"), "child");
        var position = matrixGraph.Position(child, "child");
        var matrixProgram = VfxProgram.Compile(matrixGraph.Snapshot);
        Require(matrixProgram.TypedInstructions.Any(item => item.NodeId == position.NodeId),
            "The matrix output must remain addressable in the compiled program.");
        if (fixtureDirectory is null) return;
        Directory.CreateDirectory(fixtureDirectory);
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "matrix.lfxp"), EffectBinary.Compile(matrixGraph.Snapshot));
        File.WriteAllText(Path.Combine(fixtureDirectory, "matrix.checks"), $"0 {position.NodeId:N} 3 10 23 30\n");
        ExportMotion(fixtureDirectory, "solar", graph, 2.4);
        var changed = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != spin.Id ? node : node with
            {
                Parameters = [new("b", "float", JsonSerializer.SerializeToElement(SolarSystemFixture.DegreesPerSecond(-3)))]
            }).ToArray()
        };
        ExportMotion(fixtureDirectory, "solar-spin-changed", changed, -3);
    }

    /// <summary>Each drawn body's name → the node wired to its Direct Draw's Draw Matrix.</summary>
    private static Dictionary<string, Guid> DrawnMatrices(GraphSnapshot graph) =>
        graph.Nodes.Where(node => node.Name.EndsWith(" mesh draw", StringComparison.Ordinal)).ToDictionary(
            node => node.Name[..^" mesh draw".Length],
            node => graph.Connections.Single(wire => wire.TargetNodeId == node.Id && wire.TargetPortId == "drawMatrix").SourceNodeId);

    /// <summary>
    /// Writes program.lfxp and checks.txt: for each body and time, the drawn matrix applied to the origin and to
    /// the X / Y / Z unit points (Transform Point nodes added for the check), against the analytic motion.
    /// </summary>
    private static void ExportMotion(string directory, string name, GraphSnapshot graph, double earthSpin)
    {
        var nodes = graph.Nodes.ToList();
        var wires = graph.Connections.ToList();
        var expected = new List<(Guid Node, Func<double, double[]> Value)>();
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "TransformPoint");
        foreach (var (body, matrix) in DrawnMatrices(graph))
        {
            var (origin, angle, scale) = Motion(body, earthSpin);
            double[][] points = [[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1]];
            foreach (var point in points)
            {
                var check = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, $"{body} check {string.Join(",", point)}", 0, 0,
                    definition.PortType, definition.PortCategory,
                    Parameters: [new("point", "vector3", JsonSerializer.SerializeToElement(point))]);
                nodes.Add(check);
                wires.Add(new(matrix, check.Id, "matrix", "value"));
                expected.Add((check.Id, time =>
                {
                    var (x, y, z) = (point[0] * scale(time)[0], point[1] * scale(time)[1], point[2] * scale(time)[2]);
                    var (cos, sin) = (Math.Cos(angle(time)), Math.Sin(angle(time)));
                    var at = origin(time);
                    return [at[0] + x * cos - y * sin, at[1] + x * sin + y * cos, at[2] + z];
                }));
            }
        }
        // The VM runner evaluates root values only: drop the Direct Draws and the Engine Models they draw.
        var drawn = graph.Nodes.Where(node => node.Name.EndsWith(" mesh draw", StringComparison.Ordinal) ||
            graph.Connections.Any(wire => wire.SourceNodeId == node.Id && graph.Nodes.Any(target => target.Id == wire.TargetNodeId &&
                target.Name.EndsWith(" mesh draw", StringComparison.Ordinal) && wire.TargetPortId != "drawMatrix")))
            .Select(node => node.Id).ToHashSet();
        var checkedGraph = graph with
        {
            Nodes = nodes.Where(node => !drawn.Contains(node.Id)).ToArray(),
            Connections = wires.Where(wire => !drawn.Contains(wire.SourceNodeId) && !drawn.Contains(wire.TargetNodeId)).ToArray()
        };
        var program = VfxProgram.Compile(checkedGraph);
        var fixture = Path.Combine(directory, name);
        Directory.CreateDirectory(fixture);
        File.WriteAllBytes(Path.Combine(fixture, "program.lfxp"), EffectBinary.Compile(checkedGraph));
        using var writer = new StreamWriter(Path.Combine(fixture, "checks.txt"));
        foreach (var time in new[] { 0, Math.PI / 2, 10 })
            foreach (var (node, value) in expected)
                foreach (var (nodeId, _, lanes) in TypedOutputChecks.Resolve(checkedGraph, program, node, "value", value(time)))
                    writer.WriteLine($"{time.ToString("R", CultureInfo.InvariantCulture)} {nodeId:N} {lanes.Length} " +
                        string.Join(" ", lanes.Select(lane => lane.ToString("R", CultureInfo.InvariantCulture))));
    }

    /// <summary>Where a body is drawn: origin, total Z rotation (radians) and size, as functions of time.</summary>
    private static (Func<double, double[]> Origin, Func<double, double> Angle, Func<double, double[]> Scale) Motion(
        string body, double earthSpin)
    {
        const double Root = 0.25;
        double[] Sun(double _) => [80, -40, 30];
        Func<double, double[]> Frame(Func<double, double[]> parent, Func<double, double> parentAngle, double radius, double orbit) =>
            time => [parent(time)[0] + radius * Math.Cos(parentAngle(time) + time * orbit),
                parent(time)[1] + radius * Math.Sin(parentAngle(time) + time * orbit), parent(time)[2]];
        Func<double, double[]> Uniform(double size) => _ => [size, size, size];
        if (body == "Sun") return (Sun, _ => Root, Uniform(0.75));
        var earth = Planets.Single(planet => planet.Name == "Earth");
        var earthFrame = Frame(Sun, _ => Root, earth.Radius, earth.Orbit);
        double EarthAngle(double time) => Root + time * earth.Orbit;
        switch (body)
        {
            case "Moon":
                return (Frame(earthFrame, EarthAngle, 100, 2), time => EarthAngle(time) + time * 2 + time * 0.3, Uniform(0.13));
            case "Earth spin marker":
                return (time =>
                {
                    var angle = EarthAngle(time) + time * earthSpin;
                    var at = earthFrame(time);
                    return [at[0] + 28 * Math.Cos(angle), at[1] + 28 * Math.Sin(angle), at[2] + 12];
                }, time => EarthAngle(time) + time * earthSpin, _ => [0.12, 0.06, 0.08]);
        }
        var planet = Planets.Single(item => item.Name == body);
        var spin = body == "Earth" ? earthSpin : planet.Spin;
        return (Frame(Sun, _ => Root, planet.Radius, planet.Orbit), time => Root + time * (planet.Orbit + spin), Uniform(planet.Size));
    }

    // The bundled sample is made in the same way: every body is drawn at a Transform, the Moon goes with the Earth but not with its spin, and the
    // night side of a planet does not spin.
    private static void BundledSample()
    {
        using var bundled = File.OpenRead(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", ParticleSamples.SolarSystemName + ".lfxproj"));
        var saved = Task.Run(() => ProjectDocumentReader.LoadAsync(bundled)).GetAwaiter().GetResult().Graph;
        Require(Normalize(LiberaFx.Converter.Language.EffectForm.Of(saved)) == Normalize(LiberaFx.Converter.Language.EffectForm.Of(ParticleSamples.Create(ParticleSamples.SolarSystemName))), "The bundled SolarSystem.lfxproj must match its code (--regenerate-samples).");
        var graph = GraphSnapshot.WithoutArrangement(saved);
        Guid Named(string name) => graph.Nodes.Single(node => node.Name == name).Id;
        var draws = graph.Nodes.Where(node => node.Kind.Value == DirectDrawSchema.KindName).ToArray();
        Require(draws.Length == 12, $"The Sun, its glow, the orbits, four planets with their nights and the Moon are drawn: {draws.Length}.");
        foreach (var draw in draws)
            Require(graph.Nodes.Single(node => node.Id == graph.Connections.Single(wire => wire.TargetNodeId == draw.Id && wire.TargetPortId == "drawMatrix").SourceNodeId).Kind.Value == "Transform",
                $"{draw.Name} must be drawn at a Transform node.");
        var spin = Named("Earth body rotation (Y)");
        Require(Ancestors(graph, Named("Earth")).Contains(spin), "The Earth spins.");
        foreach (var name in new[] { "Moon", "Earth night" })
        {
            var above = Ancestors(graph, Named(name));
            Require(above.Contains(Named("Earth orbit")) && !above.Contains(spin), $"{name} goes with the Earth's orbit and not with its spin.");
        }
    }

    /// <summary>Node ids and positions as saved (ids differ between two factory runs, so compare the shape).</summary>
    private static string Normalize(GraphSnapshot graph)
    {
        var order = graph.Nodes.Select((node, index) => (node.Id, index)).ToDictionary(item => item.Id, item => item.index);
        return string.Join("\n", graph.Nodes.Select(node => $"{node.Kind.Value}|{node.Name}|{node.X}|{node.Y}|" +
            string.Join(";", (node.Parameters ?? []).Select(parameter => $"{parameter.Id}={parameter.Value.GetRawText()}"))))
            + "\n" + string.Join("\n", graph.Connections.Select(wire =>
                $"{order[wire.SourceNodeId]}.{Port(wire.SourcePortId)}->{order[wire.TargetNodeId]}.{Port(wire.TargetPortId)}"));

        // A Direct Draw's renderer pins are named after the renderer node inside it ("cpu:<id>"), new on each run.
        static string? Port(string? port) => port is not null && port.StartsWith("cpu:", StringComparison.Ordinal) ? "cpu:*" : port;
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
