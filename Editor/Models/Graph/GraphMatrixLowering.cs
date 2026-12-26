using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

public readonly record struct GraphRuntimeOutput(Guid NodeId, string? PortId);
public sealed record MatrixLoweringResult(GraphSnapshot Graph,
    IReadOnlyDictionary<(Guid NodeId, string? PortId), IReadOnlyList<GraphRuntimeOutput>> Outputs)
{
    /// <summary>#144 typed path: the concrete matrix type (Matrix3x3, Matrix3x4, Matrix4x4) each kept matrix node operates on.</summary>
    public IReadOnlyDictionary<Guid, string> MatrixTypes { get; init; } = new Dictionary<Guid, string>();
}

public static class GraphMatrixLowering
{
    private static readonly HashSet<string> Kinds =
        ["MatrixCompose", "MatrixBreak", "Transform", "MatrixMultiply", "TransformPoint",
            "TransformDirection", "MatrixInverse", "DecomposeTransform", "MatrixRuntimeBoundary",
            "OwnerMatrix", "ExtractTRMatrix", "MatrixAxes",
            "RenderView", "RenderContext", "ToMatrix4x4", "ToMatrix3x4", "ToMatrix3x3", "QuaternionToMatrix",
            SelectSchema.RuntimeMatrixKind];

    public static bool IsMatrixNode(GraphNodeKind kind) => Kinds.Contains(kind.Value);

    /// <summary>A renderer (CPU, GPU, Ribbon) whose child graph is its Render Graph, compiled by RenderGraphCompilation.</summary>
    private static bool OwnsRenderGraph(GraphNodeKind kind) =>
        GraphNodeDefinition.Find(kind) is { RenderGraph: not null, RendererTarget: "Cpu" or "Gpu" or "Both" };
    private static bool IsMatrixNode(GraphNodeSnapshot node) => IsMatrixNode(node.Kind) ||
        (node.Kind == GraphNodeKind.InputProperty || node.Kind == GraphNodeKind.OutputProperty) &&
        GameIoSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == node.Kind),
            node.Parameters).PortType == "Matrix";
    // An instance's own Game I/O exists only inside a Spawnable Group, and this lowering meets it only when it walks through the
    // group from outside: the group's own program lowers it before (GameIoSchema.Lower). So its Matrix just has to pass here.
    private static bool InstanceMatrix(GraphNodeSnapshot node, string? portType) =>
        GameIoSchema.IsInstanceNode(node.Kind) && GraphMatrixTypes.IsMatrix(portType);
    private static bool SameMatrix(string? actual, string expected) =>
        expected == "Matrix" ? GraphMatrixTypes.IsMatrix(actual) : actual == expected;

    public static MatrixLoweringResult Lower(GraphSnapshot graph)
    {
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        var byName = GraphNodeDefinition.All.ToDictionary(item => item.QualifiedName);
        GraphNodeDefinition Definition(GraphNodeSnapshot node) =>
            GroupBoundarySchema.Effective(
                DynamicPinSchema.Effective(
                    SequenceSchema.Effective(GameIoSchema.Effective(definitions[node.Kind], node.Parameters), node.Parameters),
                    node.Parameters),
                node.ChildGraph);
        var occupied = new HashSet<Guid>();
        var outputs = new Dictionary<(Guid, string?), IReadOnlyList<GraphRuntimeOutput>>();
        void Collect(GraphSnapshot current)
        {
            foreach (var node in current.Nodes)
            {
                if (!occupied.Add(node.Id)) throw new InvalidDataException("Duplicate graph node ID.");
                if (node.ChildGraph is not null) Collect(node.ChildGraph);
            }
        }
        Collect(graph);

        GraphSnapshot Rewrite(GraphSnapshot current)
        {
            // #127: a Render Graph's Orient Axes takes a Matrix (Draw Matrix by default). It becomes vector math
            // (Matrix Axes and friends) first, so the Matrix wire lands on a node this lowering understands.
            // #128: Camera Wrap first, so a Facing that reads the wrapped position sees the lowered math.
            current = LiberaFx.Converter.Cpu.RenderGraphCameraWrapLowering.Lower(current);
            current = LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.Lower(current);
            var original = current.Nodes.ToDictionary(node => node.Id);
            var incoming = current.Connections.ToLookup(edge => edge.TargetNodeId);
            var lowered = new List<GraphNodeSnapshot>();
            var edges = new List<GraphConnectionSnapshot>();
            var visiting = new HashSet<Guid>();
            var built = new HashSet<Guid>();

            void Build(GraphNodeSnapshot node)
            {
                if (built.Contains(node.Id)) return;
                if (!visiting.Add(node.Id)) throw new InvalidDataException("The graph contains a cycle.");
                var definition = Definition(node);
                if (!IsMatrixNode(node))
                {
                    // #128: a renderer's Render Graph is lowered by RenderGraphCompilation, which samples Render View
                    // and Render Context from the host; lowering it here would turn them into constant identity rows.
                    lowered.Add(node with { ChildGraph = node.ChildGraph is null || CpuParticleSchema.IsContainer(node.Kind) ||
                        OwnsRenderGraph(node.Kind) ? node.ChildGraph : Rewrite(node.ChildGraph) });
                    if (definition.OutputPorts is null)
                        outputs[(node.Id, null)] = [new(node.Id, null)];
                    else
                        foreach (var port in definition.OutputPorts)
                            outputs[(node.Id, port.Id)] = InstanceMatrix(node, port.PortType)
                                ? Enumerable.Repeat(new GraphRuntimeOutput(node.Id, port.Id), 4).ToArray() : [new(node.Id, port.Id)];
                    // #369: a Spawnable Group inside another one can send its Signals to a Group Output around it.
                    if (node.Kind == GraphNodeKind.SpawnableGroup)
                        foreach (var item in node.ChildGraph?.Nodes.Where(item => SpawnableGroupSchema.IsSignalOutput(item.Kind) || SpawnableGroupSchema.IsOutput(item.Kind)) ?? [])
                            outputs[(node.Id, SpawnableGroupSchema.OutputPortId(item.Id))] = [new(node.Id, SpawnableGroupSchema.OutputPortId(item.Id))];
                    // #402: what the particles of a CPU Particle inside a Spawnable Group send to the group's graph.
                    if (CpuParticleSchema.IsContainer(node.Kind))
                        foreach (var item in CpuParticleSchema.Boundaries(node.ChildGraph).Where(item => CpuParticleSchema.IsOutput(item.Kind)))
                            outputs[(node.Id, CpuParticleSchema.PortId(item.Id))] = [new(node.Id, CpuParticleSchema.PortId(item.Id))];
                }
                else
                {
                    GraphRuntimeOutput Emit(string kind, string key,
                        IEnumerable<(string Id, string Type, object Value)>? parameters = null,
                        IEnumerable<(string Port, GraphRuntimeOutput Source)>? inputs = null,
                        bool keepId = false)
                    {
                        var type = byName[$"LiberaFx.{kind}"];
                        var hash = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.matrix:{node.Id:D}:{key}"));
                        var id = keepId ? node.Id : new Guid(hash.AsSpan(0, 16));
                        if (!keepId && (id == Guid.Empty || !occupied.Add(id)))
                            throw new InvalidDataException($"Matrix expansion ID conflicts at node {node.Id}.");
                        lowered.Add(new(id, type.Kind, $"{node.Name}: {key}", node.X, node.Y,
                            type.PortType, type.PortCategory,
                            Parameters: parameters?.Select(parameter => new NodeParameterSnapshot(
                                parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
                        foreach (var (port, source) in inputs ?? [])
                            edges.Add(new(source.NodeId, id, port, source.PortId));
                        return new(id, type.OutputPorts is { Count: 1 } ports ? ports[0].Id : null);
                    }

                    IReadOnlyList<GraphRuntimeOutput>? Connected(string port, string expectedType)
                    {
                        var matches = incoming[node.Id].Where(edge => edge.TargetPortId == port).ToArray();
                        if (matches.Length > 1) throw new InvalidDataException("A matrix input has multiple sources.");
                        if (matches.Length == 0) return null;
                        var edge = matches[0];
                        var source = original[edge.SourceNodeId];
                        if (!SameMatrix(Definition(source).GetOutputPortType(edge.SourcePortId), expectedType))
                            throw new InvalidDataException($"Matrix input '{port}' expects {expectedType}.");
                        Build(source);
                        return outputs[(source.Id, edge.SourcePortId)];
                    }

                    GraphRuntimeOutput Numeric(string port, int width)
                    {
                        var connection = Connected(port, $"FloatX{width}");
                        if (connection is not null) return connection.Single();
                        var parameter = definition.Parameters.Single(item => item.Id == port && item.Type == $"vector{width}");
                        var saved = node.Parameters?.FirstOrDefault(item => item.Id == port);
                        var value = saved?.Value ?? parameter.DefaultValue;
                        if (saved is not null && saved.Type != parameter.Type ||
                            !NodeParameter.IsValidValue(parameter.Type, value))
                            throw new InvalidDataException($"Invalid matrix input default '{port}'.");
                        return Emit($"FloatX{width}", $"default-{port}",
                            [("value", parameter.Type, value)]);
                    }

                    GraphRuntimeOutput[] Matrix(string port)
                    {
                        var connection = Connected(port, "Matrix");
                        if (connection is not null)
                        {
                            if (connection.Count != 4) throw new InvalidDataException("A Matrix requires four row values.");
                            return connection.ToArray();
                        }
                        return Enumerable.Range(0, 4).Select(row => Emit("FloatX4", $"identity-{port}-{row}",
                            [("value", "vector4", Enumerable.Range(0, 4).Select(column => row == column ? 1d : 0d).ToArray())])).ToArray();
                    }

                    // A 3x3 or a 3x4 has the last row (0, 0, 0, 1); a 4x4 has any.
                    bool Affine(Guid id, string? port)
                    {
                        var source = original[id];
                        bool From(string input) => incoming[id].FirstOrDefault(edge => edge.TargetPortId == input) is not { } edge || Affine(edge.SourceNodeId, edge.SourcePortId);
                        return Definition(source).GetOutputPortType(port) switch
                        {
                            GraphMatrixTypes.Matrix3x3 or GraphMatrixTypes.Matrix3x4 => true,
                            GraphMatrixTypes.Matrix4x4 => false,
                            _ => source.Kind.Value switch
                            {
                                "MatrixCompose" => source.Parameters?.FirstOrDefault(item => item.Id == "type")?.Value is not { ValueKind: JsonValueKind.Number } type || type.GetDouble() != 2,
                                "MatrixMultiply" => From("parent") && From("local"),
                                "MatrixInverse" => From("matrix"),
                                SelectSchema.RuntimeMatrixKind => From("below") && From("reached"),
                                "RenderContext" or "OwnerMatrix" => true,
                                _ => false
                            }
                        };
                    }

                    GraphRuntimeOutput Lane(GraphRuntimeOutput source, int lane, string key)
                    {
                        var split = Emit("BreakVector4", key, inputs: [("a", source)]);
                        return split with { PortId = new[] { "x", "y", "z", "w" }[lane] };
                    }

                    GraphRuntimeOutput Compose(GraphRuntimeOutput[] lanes, string key) =>
                        Emit("ComposeVector4", key, inputs: lanes.Select((source, index) =>
                            (new[] { "r", "g", "b", "a" }[index], source)));

                    GraphRuntimeOutput[] MultiplyMatrices(GraphRuntimeOutput[] parent, GraphRuntimeOutput[] local, string prefix)
                    {
                        var columns = Enumerable.Range(0, 4).Select(column =>
                            Compose(local.Select((source, row) => Lane(source, column, $"{prefix}local-{row}-{column}")).ToArray(),
                                $"{prefix}column{column}")).ToArray();
                        return Enumerable.Range(0, 4).Select(row => Compose(
                            columns.Select((column, index) => Emit("DotVector4", $"{prefix}dot-{row}-{index}",
                                inputs: [("a", parent[row]), ("b", column)])).ToArray(), $"{prefix}row{row}")).ToArray();
                    }

                    void Output(string port, params GraphRuntimeOutput[] values) => outputs[(node.Id, port)] = values;
                    // #144: the row form keeps four rows for every matrix type. A 3x3 or 3x4 has the implied row
                    // (0, 0, 0, 1); a 3x3 row has w = 0. The VM path keeps typed matrices (GraphTypedMatrixLowering).
                    GraphRuntimeOutput AffineRow(string key) => Emit("FloatX4", key, [("value", "vector4", new[] { 0d, 0d, 0d, 1d })]);
                    GraphRuntimeOutput ZeroW(GraphRuntimeOutput row, string key) => Emit("Vector3ToVector4", key,
                        [("fill", "float", 0d)], [("a", Emit("Vector4ToVector3", key + "-xyz", inputs: [("a", row)]))]);
                    int TypeParameter() => node.Parameters?.FirstOrDefault(item => item.Id == "type")?.Value is
                        { ValueKind: JsonValueKind.Number } typeValue && typeValue.TryGetInt32(out var typeNumber) ? typeNumber : 1;
                    (string, GraphRuntimeOutput)[] RowInputs(GraphRuntimeOutput[] rows) =>
                        rows.Select((source, index) => ($"row{index}", source)).ToArray();

                    switch (node.Kind.Value)
                    {
                        case "MatrixRuntimeBoundary":
                            Output("value", Matrix("matrix"));
                            break;
                        case "OwnerMatrix":
                        case "InputProperty":
                            Output("value", Enumerable.Range(0, 4).Select(row =>
                                Emit("FloatX4", $"input-row{row}",
                                    [("value", "vector4", Enumerable.Range(0, 4)
                                        .Select(column => row == column ? 1d : 0d).ToArray())])).ToArray());
                            break;
                        case "RenderView":
                        case "RenderContext":
                            {
                                // Host-sampled Render Graph matrices: four identity rows whose IDs
                                // the Render Graph compiler derives with RenderGraphIds.MatrixRow.
                                var port = node.Kind.Value == "RenderView" ? "matrix" : "drawMatrix";
                                Output(port, Enumerable.Range(0, 4).Select(row =>
                                    Emit("FloatX4", $"render-{port}-row{row}",
                                        [("value", "vector4", Enumerable.Range(0, 4)
                                            .Select(column => row == column ? 1d : 0d).ToArray())])).ToArray());
                                break;
                            }
                        case "MatrixAxes":
                            {
                                var matrix = Matrix("matrix");
                                var ports = new[] { "xAxis", "yAxis", "zAxis", "translation" };
                                for (var column = 0; column < 4; column++)
                                {
                                    var lanes = Enumerable.Range(0, 3)
                                        .Select(row => Lane(matrix[row], column, $"axes-{column}-{row}"))
                                        .Append(Emit("Float", $"axes-{column}-w", [("value", "float", 0d)]))
                                        .ToArray();
                                    Output(ports[column], Emit("Vector4ToVector3", $"axes-{column}",
                                        inputs: [("a", Compose(lanes, $"axes-{column}-packed"))]));
                                }
                                break;
                            }
                        case "OutputProperty":
                            Output("value", Matrix("value"));
                            break;
                        case "MatrixCompose":
                            {
                                var type = TypeParameter();
                                Output("value", Enumerable.Range(0, 4).Select(row =>
                                    type == 2 ? Numeric($"row{row}", 4) : row == 3 ? AffineRow("affine-row3") :
                                    type == 0 ? ZeroW(Numeric($"row{row}", 4), $"rotation-row{row}") : Numeric($"row{row}", 4)).ToArray());
                                break;
                            }
                        case "ToMatrix4x4":
                        case "ToMatrix3x4":
                            {
                                // Approximation until the GPU typed path (stage 6): the last row becomes (0, 0, 0, 1)
                                // and Valid is 1; the VM computes Valid from the dropped 4x4 row.
                                var matrix = Matrix("matrix");
                                Output("value", matrix[0], matrix[1], matrix[2], AffineRow("affine-row3"));
                                if (node.Kind.Value == "ToMatrix3x4")
                                    Output("valid", Emit("Float", "valid", [("value", "float", 1d)]));
                                break;
                            }
                        case "ToMatrix3x3":
                            {
                                var matrix = Matrix("matrix");
                                Output("value", ZeroW(matrix[0], "rotation-row0"), ZeroW(matrix[1], "rotation-row1"),
                                    ZeroW(matrix[2], "rotation-row2"), AffineRow("affine-row3"));
                                break;
                            }
                        case "QuaternionToMatrix":
                            {
                                // #156 row form (GPU Render Graph): the same vector math as Orient Axes. The
                                // normalized quaternion turns each unit axis, v + 2w (u x v) + 2 u x (u x v); the turned
                                // axes are the columns, so row r takes lane r of each. The VM path uses the typed op.
                                var unit = Emit("NormalizeVector4", "quaternion-unit", inputs: [("a", Numeric("q", 4))]);
                                var u = Emit("Vector4ToVector3", "quaternion-xyz", inputs: [("a", unit)]);
                                var twoW = Emit("ScalarToVector3", "quaternion-two-w", inputs: [("a", Emit("Multiply",
                                    "quaternion-two-w-scalar", inputs: [("a", Lane(unit, 3, "quaternion-lanes")),
                                        ("b", Emit("Float", "quaternion-two", [("value", "float", 2d)]))]))]);
                                var two = Emit("FloatX3", "quaternion-two-vector", [("value", "vector3", new[] { 2d, 2d, 2d })]);
                                var columns = new[] { "x", "y", "z" }.Select((axis, index) =>
                                {
                                    var v = Emit("FloatX3", $"quaternion-{axis}-unit", [("value", "vector3",
                                        Enumerable.Range(0, 3).Select(lane => lane == index ? 1d : 0d).ToArray())]);
                                    var first = Emit("CrossVector3", $"quaternion-{axis}-cross", inputs: [("a", u), ("b", v)]);
                                    var second = Emit("CrossVector3", $"quaternion-{axis}-cross2", inputs: [("a", u), ("b", first)]);
                                    var twist = Emit("AddVector3", $"quaternion-{axis}-twist", inputs: [("a", v),
                                        ("b", Emit("MultiplyVector3", $"quaternion-{axis}-scaled", inputs: [("a", first), ("b", twoW)]))]);
                                    var rotated = Emit("AddVector3", $"quaternion-{axis}-rotated", inputs: [("a", twist),
                                        ("b", Emit("MultiplyVector3", $"quaternion-{axis}-second", inputs: [("a", second), ("b", two)]))]);
                                    return Emit("BreakVector3", $"quaternion-{axis}-lanes", inputs: [("a", rotated)]);
                                }).ToArray();
                                var zero = Emit("Float", "quaternion-zero", [("value", "float", 0d)]);
                                Output("value", Enumerable.Range(0, 3).Select(row => Compose(
                                    columns.Select(column => column with { PortId = new[] { "x", "y", "z" }[row] }).Append(zero).ToArray(),
                                    $"quaternion-row{row}")).Append(AffineRow("affine-row3")).ToArray());
                                break;
                            }
                        case SelectSchema.RuntimeMatrixKind:
                            {
                                var (below, reached) = (Matrix("below"), Matrix("reached"));
                                var number = Connected("number", "Float")!.Single();
                                Output("value", Enumerable.Range(0, 4).Select(row => Emit(SelectSchema.RuntimePrefix + "Vector4", $"select-row{row}",
                                    [("limit", "float", SelectSchema.Number(node, "limit"))],
                                    [("number", number), ("below", below[row]), ("reached", reached[row])])).ToArray());
                                break;
                            }
                        case "MatrixBreak":
                            {
                                var matrix = Matrix("matrix");
                                for (var row = 0; row < 4; row++) Output($"row{row}", matrix[row]);
                                break;
                            }
                        case "ExtractTRMatrix":
                            {
                                var inputs = RowInputs(Matrix("matrix"));
                                var pos = Emit("MatrixRuntimeDecomposePosition", "tr-pos", inputs: inputs);
                                var rot = Emit("MatrixRuntimeDecomposeRotation", "tr-rot", inputs: inputs);
                                var scale = Emit("FloatX3", "tr-scale", [("value", "vector3", new double[] { 1d, 1d, 1d })]);
                                Output("value", Enumerable.Range(0, 4).Select(row =>
                                    Emit($"MatrixRuntimeTransformRow{row}", $"tr-row{row}",
                                        inputs: [("position", pos), ("rotation", rot), ("scale", scale)])).ToArray());
                                break;
                            }
                        case "Transform":
                            {
                                var inputs = new List<(string, GraphRuntimeOutput)> { ("position", Numeric("position", 3)),
                                ("rotation", Numeric("rotation", 3)), ("scale", Numeric("scale", 3)) };
                                var order = node.Parameters?.FirstOrDefault(parameter => parameter.Id == "order");
                                if (order is not null && (order.Type != "enum:b0af61d2-29f6-4cc9-a71e-000000000201" ||
                                    order.Value.ValueKind != JsonValueKind.Number ||
                                    !order.Value.TryGetInt32(out _) || order.Value.GetInt32() is < 0 or > 5))
                                    throw new InvalidDataException("Transform order must be a declared TransformOrder value.");
                                var value = order?.Value.GetInt32() ?? 0;
                                if (value != 0)
                                    inputs.Add(("order", Emit("Float", "order", [("value", "float", (double)value)])));
                                var local = Enumerable.Range(0, 4).Select(row =>
                                    Emit(value == 0 ? $"MatrixRuntimeTransformRow{row}" : $"MatrixRuntimeOrderedTransformRow{row}",
                                        $"row{row}", inputs: inputs)).ToArray();
                                var parent = Connected("parent", "Matrix");
                                if (parent is not null && parent.Count != 4)
                                {
                                    throw new InvalidDataException("A Matrix requires four row values.");
                                }
                                Output("value", parent is null ? local : MultiplyMatrices(parent.ToArray(), local, "parented-"));
                                break;
                            }
                        case "MatrixMultiply":
                            {
                                var parent = Matrix("parent");
                                var local = Matrix("local");
                                Output("value", MultiplyMatrices(parent, local, ""));
                                break;
                            }
                        case "TransformPoint":
                        case "TransformDirection":
                            {
                                var point = node.Kind.Value == "TransformPoint";
                                var matrix = Matrix("matrix");
                                var vector = Numeric(point ? "point" : "direction", 3);
                                var homogeneous = Emit("Vector3ToVector4", "homogeneous",
                                    [("fill", "float", point ? 1d : 0d)], [("a", vector)]);
                                var components = matrix.Select((row, index) =>
                                    Emit("DotVector4", $"component{index}", inputs: [("a", row), ("b", homogeneous)])).ToArray();
                                var packed = Compose(components, "packed");
                                Output("value", Emit("Vector4ToVector3", "point-result", inputs: [("a", packed)], keepId: true));
                                Output("w", components[3]);
                                break;
                            }
                        case "MatrixInverse":
                            {
                                var rows = Matrix("matrix");
                                if (incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == "matrix") is { } from && Affine(from.SourceNodeId, from.SourcePortId))
                                    rows = [rows[0], rows[1], rows[2], AffineRow("affine-row3")];
                                var inputs = RowInputs(rows);
                                Output("value", Enumerable.Range(0, 4).Select(row =>
                                    Emit($"MatrixRuntimeInverseRow{row}", $"row{row}", inputs: inputs)).ToArray());
                                Output("valid", Emit("MatrixRuntimeInverseValid", "valid", inputs: inputs));
                                break;
                            }
                        case "DecomposeTransform":
                            {
                                var inputs = RowInputs(Matrix("matrix"));
                                // #182: the quaternion row form exists for the GPU Render Graph (opcode 66 output 4). Only
                                // the outputs in use are built (each is one opcode 66); position keeps the node's id.
                                foreach (var port in new[] { "position", "rotation", "scale", "valid", "quaternion" }.Where(port => port == "position" ||
                                             current.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == port)))
                                    Output(port, Emit($"MatrixRuntimeDecompose{char.ToUpperInvariant(port[0])}{port[1..]}",
                                        port, inputs: inputs, keepId: port == "position"));
                                break;
                            }
                    }
                }
                visiting.Remove(node.Id);
                built.Add(node.Id);
            }
            foreach (var node in current.Nodes) Build(node);
            foreach (var edge in current.Connections)
            {
                if (IsMatrixNode(original[edge.TargetNodeId])) continue;
                var source = outputs[(edge.SourceNodeId, edge.SourcePortId)];
                if (source.Count == 4 && GameIoSchema.IsInstanceNode(original[edge.TargetNodeId].Kind)) continue; // InstanceMatrix
                if (original[edge.TargetNodeId].Kind.Value is "DebugText" or "DebugModel" &&
                    edge.TargetPortId == "matrix")
                {
                    if (source.Count != 4) throw new InvalidDataException("Debug world Matrix requires four rows.");
                    for (var row = 0; row < 4; row++)
                        edges.Add(new(source[row].NodeId, edge.TargetNodeId, $"row{row}", source[row].PortId));
                    continue;
                }
                // CPU particles and Direct Draws bind their matrices in their own scope (CpuEmitterMatrixLowering); a copy
                // seen from a parent scope (inside a Spawnable Group) gets the same row form as the GPU nodes.
                if ((original[edge.TargetNodeId].Kind.Value is "GpuParticle" or "Fluid2D" or "Fluid3D" ||
                     CpuParticleSchema.IsContainer(original[edge.TargetNodeId].Kind) || DirectDrawSchema.IsNode(original[edge.TargetNodeId].Kind)) &&
                    edge.TargetPortId is "drawMatrix" or "emitterMatrix" ||
                    // #128: a GPU Particle's Owner Discontinuity Delta Matrix (GpuDiscontinuityLowering).
                    original[edge.TargetNodeId].Kind.Value == "GpuParticle" && edge.TargetPortId == "discontinuityDelta")
                {
                    var role = edge.TargetPortId switch { "emitterMatrix" => "emitter", "discontinuityDelta" => "discontinuityDelta", _ => "draw" };
                    if (source.Count != 4)
                    {
                        throw new InvalidDataException("A GPU Draw Matrix requires four rows.");
                    }
                    var target = original[edge.TargetNodeId];
                    var definition = byName["LiberaFx.FloatX4"];
                    for (var row = 0; row < 4; row++)
                    {
                        var hash = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.gpu-{role}.v1:{target.Id:D}:{row}"));
                        var rowId = new Guid(hash.AsSpan(0, 16));
                        if (rowId == Guid.Empty || !occupied.Add(rowId))
                        {
                            throw new InvalidDataException($"GPU Draw Matrix row ID conflicts at node {target.Id}.");
                        }
                        lowered.Add(new(rowId, definition.Kind, $"{target.Name}: draw row {row}",
                            target.X, target.Y, definition.PortType, definition.PortCategory));
                        edges.Add(new(source[row].NodeId, rowId, SourcePortId: source[row].PortId));
                        edges.Add(new(rowId, target.Id, $"{role}Row{row}"));
                    }
                    continue;
                }
                if (original[edge.TargetNodeId].Kind.Value == "GpuParticle" && edge.TargetPortId == "emitterPosition")
                {
                    if (source.Count != 1)
                        throw new InvalidDataException("A GPU emitter position requires one Vector3 value.");
                    var target = original[edge.TargetNodeId];
                    var definition = byName["LiberaFx.FloatX3"];
                    var hash = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.gpu-emitter-position.v1:{target.Id:D}"));
                    var positionId = new Guid(hash.AsSpan(0, 16));
                    if (edge.SourceNodeId == positionId && original[edge.SourceNodeId].Kind == definition.Kind &&
                        source[0].NodeId == positionId)
                    {
                        edges.Add(new(positionId, target.Id, "emitterPosition", source[0].PortId));
                        continue;
                    }
                    if (positionId == Guid.Empty || !occupied.Add(positionId))
                        throw new InvalidDataException($"GPU emitter position ID conflicts at node {target.Id}.");
                    lowered.Add(new(positionId, definition.Kind, $"{target.Name}: emitter position",
                        target.X, target.Y, definition.PortType, definition.PortCategory));
                    edges.Add(new(source[0].NodeId, positionId, SourcePortId: source[0].PortId));
                    edges.Add(new(positionId, target.Id, "emitterPosition"));
                    continue;
                }
                if (source.Count != 1)
                    throw new InvalidDataException($"A Matrix output requires a Matrix-aware input ({original[edge.SourceNodeId].Kind.Value}.{edge.SourcePortId} -> {original[edge.TargetNodeId].Kind.Value}.{edge.TargetPortId}).");
                edges.Add(new(source[0].NodeId, edge.TargetNodeId, edge.TargetPortId, source[0].PortId));
            }
            return new(lowered, edges);
        }
        return new(Rewrite(graph), outputs);
    }
}
