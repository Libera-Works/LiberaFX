using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// #205 Compose Vector2 / Compose Vector3 and #206 Transform Between Points (docs/design/two-point-transform.md):
/// definitions, authoring and save/load, lowering into existing nodes (no node of the three survives, idempotent),
/// the root VM program, CPU and GPU Render Graphs, and a native fixture whose matrix rows are compared with an
/// independent double-precision reference of the documented rule (start/end, Up, fallbacks, Start = End, pivots,
/// every Length axis).
/// </summary>
internal static class TwoPointTransformTests
{
    private sealed record Case(string Name, double[] Start, double[] End, double[] Up, double Width, int Axis, int Pivot);

    private static readonly Case[] Cases =
    [
        new("beam along +Z, Length Y", [1, 2, 3], [1, 2, 7], [0, 1, 0], .5, 1, 0),
        new("diagonal, Length Z, pivot Start", [0, 0, 0], [3, 4, 0], [0, 1, 0], 2, 2, 1),
        new("vertical: Up parallel, falls back to +Z", [0, 0, 0], [0, 5, 0], [0, 1, 0], 1, 2, 0),
        new("along -Z with Up +Z: falls back to +X", [0, 0, 0], [0, 0, -2], [0, 0, 1], 1, 0, 0),
        new("Start = End: no rotation, length 0", [2, 2, 2], [2, 2, 2], [0, 1, 0], 1, 0, 0),
        new("tilted Up, Length X", [-1, 0, 2], [2, 1, -2], [.3, 1, .2], 1.5, 0, 1)
    ];

    public static void Run(string? fixtureDirectory)
    {
        VerifyDefinitions();
        VerifyAuthoring();
        VerifyReferenceRule();
        var (graph, checks) = BuildRootGraph();
        GraphValidator.Validate(graph);
        Require(GraphTypeDiagnostics.Analyze(graph).Count == 0, "Compose Vector and Transform Between Points must keep typed wires.");
        var lowered = GraphPolymorphism.Lower(graph);
        Require(!Contains(lowered), "Lowering must leave no Compose Vector2/3 or Transform Between Points node.");
        Require(GraphSnapshot.ContentEquals(TwoPointTransformLowering.Lower(TwoPointTransformLowering.Lower(graph)),
                TwoPointTransformLowering.Lower(graph)), "The lowering must be idempotent and deterministic.");
        var program = VfxProgram.Compile(graph);
        _ = EffectBinary.Compile(graph);
        VerifyRenderGraphs();
        VerifyCpuStage();
        if (fixtureDirectory is null) return;
        Directory.CreateDirectory(fixtureDirectory);
        File.WriteAllBytes(Path.Combine(fixtureDirectory, "program.lfxp"), EffectBinary.Compile(graph));
        using var writer = new StreamWriter(Path.Combine(fixtureDirectory, "checks.txt"));
        foreach (var (node, expected) in checks)
            foreach (var (nodeId, _, values) in TypedOutputChecks.Resolve(graph, program, node, null, expected))
                writer.WriteLine($"0 {nodeId:N} {values.Length} {string.Join(" ",
                    values.Select(value => value.ToString("R", CultureInfo.InvariantCulture)))}");
    }

    private static void VerifyDefinitions()
    {
        foreach (var (kind, port, typeName) in new[]
                 {
                     ("ComposeVector2", "FloatX2", "Vectors"), ("ComposeVector3", "FloatX3", "Vectors"),
                     ("TwoPointTransform", "Matrix3x4", "Matrices")
                 })
        {
            var definition = GraphNodeDefinition.Find(new(kind)) ?? throw new InvalidOperationException($"{kind} is not defined.");
            Require(definition.PortType == port && definition.Group == typeName && definition.Namespace == "LiberaFx",
                $"{kind} must be a {typeName} node with a {port} result.");
            Require(LocalizationService.Shared.Get(definition.DisplayNameKey!) != definition.DisplayNameKey &&
                    LocalizationService.Shared.Get(definition.DescriptionKey!) != definition.DescriptionKey,
                $"{kind} must have a translated name and help.");
        }
        var transform = GraphNodeDefinition.Find(new("TwoPointTransform"))!;
        Require(transform.OutputPorts!.Select(port => port.Id).SequenceEqual(["value", "length", "direction"]),
            "Transform Between Points outputs Matrix, Length and Direction.");
        Require(transform.InputPorts!.Select(port => port.Id).SequenceEqual(["start", "end", "up", "width"]),
            "Transform Between Points takes Start, End, Up and Width.");
        Require(GraphNodeDefinition.Find(new("BreakVector2")) is not null && GraphNodeDefinition.Find(new("BreakVector3")) is not null,
            "Break Vector2/3 are the opposites of Compose Vector2/3.");
    }

    private static void VerifyAuthoring()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var x = workspace.CreateNode(new("Float"));
        var compose = workspace.CreateNode(new("ComposeVector3"));
        var transform = workspace.CreateNode(new("TwoPointTransform"));
        workspace.SetParameter(transform, "end", JsonSerializer.SerializeToElement(new[] { 0d, 0, 10 }));
        Require(workspace.TryConnectNodes(x, compose, out _, "x") &&
                workspace.TryConnectNodes(compose, transform, out _, "start", "value"),
            "Float → Compose Vector3 → Transform Between Points must connect.");
        Require(workspace.History.Undo() && workspace.Connections.Count == 1 && workspace.History.Redo() &&
                workspace.Connections.Count == 2, "Connections must undo and redo.");
        var graph = workspace.CreateSnapshot();
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Require(GraphSnapshot.ContentEquals(graph, loaded), "The nodes and their parameters must survive save/load.");
    }

    // The documented rule, written independently of the lowering (double precision).
    private static (double[][] Columns, double[] Translation, double Length, double[] Direction) Reference(Case c)
    {
        var delta = Sub(c.End, c.Start);
        var length = Len(delta);
        var direction = length > 0 ? Scale(delta, 1 / length) : [0, 0, 0];
        var along = length >= TwoPointTransformLowering.SamePointDistance ? direction : Axis(c.Axis);
        var up = Len(c.Up) > 0 ? Scale(c.Up, 1 / Len(c.Up)) : [0, 0, 0];
        var side = Cross(up, along);
        if (Len(side) < TwoPointTransformLowering.ParallelTolerance) side = Cross(Axis(2), along);
        if (Len(side) < TwoPointTransformLowering.ParallelTolerance) side = Cross(Axis(0), along);
        side = Scale(side, 1 / Len(side));
        var toward = Cross(along, side);
        // Length axis = along; the next axis (Y for X and Z, Z for Y) = Up projected; the last completes a
        // right-handed frame (u_i = u_{i+1} × u_{i+2}).
        var units = new double[3][];
        var next = c.Axis == 1 ? 2 : 1;
        var last = 3 - c.Axis - next;
        units[c.Axis] = along;
        units[next] = toward;
        units[last] = Cross(units[(last + 1) % 3], units[(last + 2) % 3]);
        var columns = units.Select((unit, index) => Scale(unit, index == c.Axis ? length : c.Width)).ToArray();
        var translation = c.Pivot == 0 ? Scale(Add(c.Start, c.End), .5) : c.Start;
        return (columns, translation, length, direction);
    }

    private static void VerifyReferenceRule()
    {
        foreach (var c in Cases)
        {
            var (columns, _, length, _) = Reference(c);
            var unit = columns.Select((column, index) => index == c.Axis
                ? (length > 0 ? Scale(column, 1 / length) : Axis(c.Axis)) : Scale(column, 1 / c.Width)).ToArray();
            Require(Math.Abs(Dot(Cross(unit[0], unit[1]), unit[2]) - 1) < 1e-9, $"{c.Name}: the frame must be right-handed.");
            if (length == 0)
                Require(unit.Select((axis, index) => Close(axis, Axis(index), 1e-12)).All(item => item),
                    $"{c.Name}: Start = End means no rotation.");
            var upAxis = c.Axis == 1 ? 2 : 1;
            Require(Dot(unit[upAxis], c.Up) >= -1e-12, $"{c.Name}: the axis after the Length axis must lean toward Up.");
        }
    }

    private static (GraphSnapshot Graph, List<(Guid Node, double[] Expected)> Checks) BuildRootGraph()
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var checks = new List<(Guid, double[])>();
        foreach (var (c, index) in Cases.Select((c, index) => (c, index)))
        {
            var transform = Node("TwoPointTransform", c.Name,
                ("up", "vector3", c.Up), ("width", "float", c.Width),
                ("lengthAxis", "enum:b0af61d2-29f6-4cc9-a71e-000000000205", c.Axis),
                ("pivot", "enum:b0af61d2-29f6-4cc9-a71e-000000000206", c.Pivot));
            nodes.Add(transform);
            // Odd cases feed Start through Compose Vector3 (connected lanes) and End by parameter; even ones the reverse.
            var lanes = new[] { "x", "y", "z" }.Select((lane, i) => Node("Float", $"{c.Name} {lane}",
                ("value", "float", (index % 2 == 0 ? c.End : c.Start)[i]))).ToArray();
            var compose = Node("ComposeVector3", c.Name + " composed");
            nodes.AddRange(lanes);
            nodes.Add(compose);
            for (var i = 0; i < 3; i++) edges.Add(new(lanes[i].Id, compose.Id, new[] { "x", "y", "z" }[i]));
            edges.Add(new(compose.Id, transform.Id, index % 2 == 0 ? "end" : "start", "value"));
            nodes[nodes.IndexOf(transform)] = transform with
            {
                Parameters = [.. transform.Parameters!, Parameter(index % 2 == 0 ? "start" : "end", "vector3",
                    index % 2 == 0 ? c.Start : c.End)]
            };
            var (columns, translation, length, direction) = Reference(c);
            for (var row = 0; row < 3; row++)
                checks.Add((TwoPointTransformLowering.LoweredId(transform.Id, "row" + row),
                    [columns[0][row], columns[1][row], columns[2][row], translation[row]]));
            checks.Add((TwoPointTransformLowering.LoweredId(transform.Id, "length"), [length]));
            checks.Add((TwoPointTransformLowering.LoweredId(transform.Id, "direction"), direction));
        }
        // Compose Vector2 with one lane connected and one by parameter, and Compose Vector3 by parameters only.
        var y = Node("Float", "y lane", ("value", "float", -4.5));
        var two = Node("ComposeVector2", "two", ("x", "float", 1.25));
        var three = Node("ComposeVector3", "three", ("x", "float", 1d), ("y", "float", 2d), ("z", "float", 3d));
        nodes.AddRange([y, two, three]);
        edges.Add(new(y.Id, two.Id, "y"));
        checks.Add((TwoPointTransformLowering.LoweredId(two.Id, "vector"), [1.25, -4.5]));
        checks.Add((TwoPointTransformLowering.LoweredId(three.Id, "vector"), [1, 2, 3]));
        return (new GraphSnapshot(nodes, edges), checks);
    }

    private static void VerifyRenderGraphs()
    {
        foreach (var rendererType in new[] { "CpuParticleSpriteDraw", "GpuParticleSpriteRenderer" })
        {
            var renderer = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == rendererType);
            var graph = RenderGraphSchema.CreateDefault(renderer.Kind);
            var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
            var transform = Node("TwoPointTransform", "beam", ("end", "vector3", new[] { 0d, 2, 0 }));
            var axes = Node("MatrixAxes", "axes");
            var size = Node("ComposeVector2", "size", ("y", "float", .5));
            var lift = Node("ComposeVector3", "lift", ("y", "float", 1d));
            var add = Node("AddVector3", "position");
            graph = graph with
            {
                Nodes = [.. graph.Nodes, transform, axes, size, lift, add],
                Connections =
                [
                    .. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("position" or "size")),
                    new(particle.Id, transform.Id, "start", "position"), new(transform.Id, axes.Id, "matrix", "value"),
                    new(axes.Id, add.Id, "a", "translation"), new(lift.Id, add.Id, "b", "value"), new(add.Id, output.Id, "position"),
                    new(transform.Id, size.Id, "x", "length"), new(size.Id, output.Id, "size", "value")
                ]
            };
            var node = new GraphNodeSnapshot(Guid.NewGuid(), renderer.Kind, rendererType, 0, 0, renderer.PortType,
                renderer.PortCategory, ChildGraph: graph);
            if (rendererType.StartsWith("Gpu", StringComparison.Ordinal))
                Require(GpuRenderGraph.Compile(node, new GpuEditorState()).Outputs.Count > 0,
                    "A GPU Render Graph with the new nodes must compile to GPU bytecode.");
            else
                _ = RenderGraphCompilation.Compile(node);
        }
    }

    // A CPU Update stage: each particle's position becomes the midpoint between it and a point 2 m above it, composed
    // by Compose Vector3 (the translation of Transform Between Points).
    private static void VerifyCpuStage()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var system = workspace.CreateNode(new("CpuParticle"));
        Require(workspace.EnterGraph(system), "CPU container must open.");
        var update = workspace.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate");
        Require(workspace.EnterGraph(update), "CPU Update must open.");
        var attributes = workspace.Nodes.Single(node => node.Definition.TypeName == "CpuParticleAttributesOutput");
        var input = workspace.Nodes.Single(node => node.Definition.TypeName == "CpuParticleAttributesInput");
        var lift = workspace.CreateNode(new("ComposeVector3"));
        workspace.SetParameter(lift, "y", JsonSerializer.SerializeToElement(2.0));
        var add = workspace.CreateNode(new("AddVector3"));
        var transform = workspace.CreateNode(new("TwoPointTransform"));
        var axes = workspace.CreateNode(new("MatrixAxes"));
        workspace.DisconnectConnection(workspace.Connections.Single(edge =>
            edge.Target.Id == attributes.Id && edge.TargetPortId == "position"));
        Require(workspace.TryConnectNodes(input, add, out _, "a", "position") &&
                workspace.TryConnectNodes(lift, add, out _, "b", "value") &&
                workspace.TryConnectNodes(input, transform, out _, "start", "position") &&
                workspace.TryConnectNodes(add, transform, out _, "end") &&
                workspace.TryConnectNodes(transform, axes, out _, "matrix", "value") &&
                workspace.TryConnectNodes(axes, attributes, out _, "position", "translation"),
            "Transform Between Points must wire into a CPU Update stage.");
        workspace.NavigateToGraph(0);
        _ = SpawnableGroupPackage.Compile(workspace.CreateSnapshot());
    }

    private static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        TwoPointTransformLowering.IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static GraphNodeSnapshot Node(string kind, string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Select(parameter => Parameter(parameter.Id, parameter.Type, parameter.Value)).ToArray());
    }

    private static NodeParameterSnapshot Parameter(string id, string type, object value) =>
        new(id, type, JsonSerializer.SerializeToElement(value));

    private static double[] Axis(int lane) => [lane == 0 ? 1 : 0, lane == 1 ? 1 : 0, lane == 2 ? 1 : 0];
    private static double[] Add(double[] a, double[] b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
    private static double[] Sub(double[] a, double[] b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
    private static double[] Scale(double[] a, double s) => [a[0] * s, a[1] * s, a[2] * s];
    private static double Dot(double[] a, double[] b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    private static double Len(double[] a) => Math.Sqrt(Dot(a, a));
    private static double[] Cross(double[] a, double[] b) =>
        [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
    private static bool Close(double[] a, double[] b, double tolerance) => a.Zip(b).All(pair => Math.Abs(pair.First - pair.Second) <= tolerance);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
