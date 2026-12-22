using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #144 VM path: matrix nodes stay single typed operations (Matrix3x3, Matrix3x4 or Matrix4x4). Only the boundaries
/// change: host-written matrices (Owner Matrix, a Matrix Input Property, Render View and Render Context) become four
/// Float4 row nodes with the same hashed ids as the row form plus a Compose Matrix; consumers outside the VM (GPU and
/// CPU draw/emitter rows, Debug draw matrices, a Matrix Output Property) read a Break Matrix and, where a binding needs
/// a node per row, Float4 copies. Transform with a parent, Extract TR, Rotate Point and Translate Point become the
/// typed nodes they are made of. Each kept matrix node gets one concrete type (<see cref="MatrixLoweringResult.MatrixTypes"/>);
/// mixed types are a compile diagnostic that names a conversion node.
/// </summary>
public static class GraphTypedMatrixLowering
{
    /// <summary>The node that holds row <paramref name="row"/> of a Matrix Output Property.</summary>
    public static Guid OutputRowId(Guid output, int row) => Hashed(output, $"output-row{row}");

    private static Guid Hashed(Guid owner, string key) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.matrix:{owner:D}:{key}")).AsSpan(0, 16));

    /// <summary>Matrix node kinds the VM compiles as typed operations.</summary>
    public static readonly IReadOnlySet<string> TypedKinds = new HashSet<string>(StringComparer.Ordinal)
    {
        "MatrixCompose", "MatrixBreak", "MatrixMultiply", "MatrixInverse", "TransformPoint", "TransformDirection",
        "DecomposeTransform", "MatrixAxes", "Transform", "ToMatrix4x4", "ToMatrix3x4", "ToMatrix3x3", "MatrixRuntimeBoundary",
        "QuaternionToMatrix", SelectSchema.RuntimeMatrixKind
    };

    private static readonly string[] MatrixInputs = ["matrix", "parent", "local"];

    public static MatrixLoweringResult Lower(GraphSnapshot graph)
    {
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        var byName = GraphNodeDefinition.All.ToDictionary(item => item.QualifiedName);
        GraphNodeDefinition Definition(GraphNodeSnapshot node) =>
            GroupBoundarySchema.Effective(DynamicPinSchema.Effective(SequenceSchema.Effective(
                GameIoSchema.Effective(definitions[node.Kind], node.Parameters), node.Parameters), node.Parameters), node.ChildGraph);
        var occupied = new HashSet<Guid>();
        void Collect(GraphSnapshot current)
        {
            foreach (var node in current.Nodes)
            {
                if (!occupied.Add(node.Id)) throw new InvalidDataException("Duplicate graph node ID.");
                if (node.ChildGraph is not null) Collect(node.ChildGraph);
            }
        }
        Collect(graph);
        var outputs = new Dictionary<(Guid, string?), IReadOnlyList<GraphRuntimeOutput>>();
        var types = new Dictionary<Guid, string>();
        var diagnostics = new List<GraphTypeDiagnostic>();
        var rules = new GraphConversionRegistry(GraphNodeDefinition.All).Rules;

        GraphSnapshot Rewrite(GraphSnapshot current)
        {
            current = LiberaFx.Converter.Cpu.RenderGraphCameraWrapLowering.Lower(current);
            current = LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.Lower(current);
            var original = current.Nodes.ToDictionary(node => node.Id);
            var incoming = current.Connections.ToLookup(edge => edge.TargetNodeId);
            var nodes = new List<GraphNodeSnapshot>();
            var edges = new List<GraphConnectionSnapshot>();
            // Sources of rewritten outputs: (old node, port) -> (new node, port).
            var redirect = new Dictionary<(Guid, string?), (Guid NodeId, string? PortId)>();
            var removed = new HashSet<Guid>();
            var resolving = new HashSet<Guid>();

            bool IsGameIoMatrix(GraphNodeSnapshot node) =>
                (node.Kind == GraphNodeKind.InputProperty || node.Kind == GraphNodeKind.OutputProperty) &&
                Definition(node).PortType == GraphMatrixTypes.Family;

            GraphConnectionSnapshot? Edge(Guid node, string port) =>
                incoming[node].SingleOrDefault(edge => edge.TargetPortId == port);

            int TypeParameter(GraphNodeSnapshot node) =>
                node.Parameters?.FirstOrDefault(item => item.Id == "type")?.Value is { ValueKind: JsonValueKind.Number } value &&
                value.TryGetInt32(out var number) && number is >= 0 and <= 2 ? number : 1;

            // The concrete type a source output carries, or null when it is not a matrix.
            string? SourceType(Guid nodeId, string? port)
            {
                var node = original[nodeId];
                if (TypedKinds.Contains(node.Kind.Value))
                    return node.Kind.Value is "MatrixBreak" or "TransformPoint" or "TransformDirection" or "DecomposeTransform" or "MatrixAxes" ||
                        port == "valid" ? null : node.Kind.Value switch
                        {
                            "ToMatrix4x4" => GraphMatrixTypes.Matrix4x4,
                            "ToMatrix3x4" => GraphMatrixTypes.Matrix3x4,
                            "ToMatrix3x3" or "QuaternionToMatrix" => GraphMatrixTypes.Matrix3x3,
                            _ => Domain(node)
                        };
                if (IsGameIoMatrix(node)) return GraphMatrixTypes.Matrix4x4;
                var type = Definition(node).GetOutputPortType(port);
                return !GraphMatrixTypes.IsMatrix(type) ? null :
                    node.Kind.Value == "RenderView" ? GraphMatrixTypes.Matrix4x4 :
                    type == GraphMatrixTypes.Family ? GraphMatrixTypes.Matrix3x4 : type;
            }

            string? InputType(GraphNodeSnapshot node, string port) =>
                Edge(node.Id, port) is { } edge ? SourceType(edge.SourceNodeId, edge.SourcePortId) : null;

            // The one matrix type a typed node operates on.
            string Domain(GraphNodeSnapshot node)
            {
                if (types.TryGetValue(node.Id, out var known)) return known;
                if (!resolving.Add(node.Id)) throw new InvalidDataException("The graph contains a cycle.");
                var type = node.Kind.Value switch
                {
                    "MatrixCompose" => GraphMatrixTypes.FromTypeValue(TypeParameter(node)),
                    "Transform" => GraphMatrixTypes.Matrix3x4,
                    "ToMatrix4x4" or "ToMatrix3x3" => GraphMatrixTypes.Matrix3x4,
                    "QuaternionToMatrix" => GraphMatrixTypes.Matrix3x3,
                    "ToMatrix3x4" => InputType(node, "matrix") ?? GraphMatrixTypes.Matrix4x4,
                    "MatrixMultiply" => InputType(node, "parent") ?? InputType(node, "local") ?? GraphMatrixTypes.Matrix3x4,
                    SelectSchema.RuntimeMatrixKind => InputType(node, "below") ?? InputType(node, "reached") ?? GraphMatrixTypes.Matrix3x4,
                    "MatrixBreak" => InputType(node, "matrix") ?? GraphMatrixTypes.FromTypeValue(TypeParameter(node)),
                    _ => InputType(node, "matrix") ?? GraphMatrixTypes.Matrix3x4
                };
                resolving.Remove(node.Id);
                types[node.Id] = type;
                return type;
            }

            void Expect(GraphNodeSnapshot node, string port, params string[] accepted)
            {
                if (Edge(node.Id, port) is not { } edge || SourceType(edge.SourceNodeId, edge.SourcePortId) is not { } actual ||
                    accepted.Contains(actual)) return;
                var expected = accepted[0];
                diagnostics.Add(new(node.Id, port, edge.SourceNodeId, actual, expected)
                {
                    Conversion = new(rules.Where(rule => rule.TargetType == expected &&
                        (rule.SourceType == actual || rule.SourceType == GraphMatrixTypes.Family)).ToArray())
                });
            }

            Guid Derived(Guid owner, string key)
            {
                var id = Hashed(owner, key);
                if (id == Guid.Empty || !occupied.Add(id))
                    throw new InvalidDataException($"Matrix expansion ID conflicts at node {owner}.");
                return id;
            }

            GraphNodeSnapshot Create(string kind, Guid id, string name, GraphNodeSnapshot at,
                params (string Id, string Type, object Value)[] parameters)
            {
                var type = byName[$"LiberaFx.{kind}"];
                var created = new GraphNodeSnapshot(id, type.Kind, name, at.X, at.Y, type.PortType, type.PortCategory,
                    Parameters: parameters.Length == 0 ? null : parameters.Select(parameter => new NodeParameterSnapshot(
                        parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
                nodes.Add(created);
                return created;
            }

            double[] Vector(GraphNodeSnapshot node, string id)
            {
                var parameter = node.Parameters?.FirstOrDefault(item => item.Id == id && item.Type == "vector3")?.Value
                    ?? Definition(node).Parameters.Single(item => item.Id == id).DefaultValue;
                return parameter.EnumerateArray().Select(item => item.GetDouble()).ToArray();
            }

            void Move(GraphNodeSnapshot node, string fromPort, Guid target, string toPort)
            {
                if (Edge(node.Id, fromPort) is { } edge) edges.Add(edge with { TargetNodeId = target, TargetPortId = toPort });
            }

            // Host-written matrix: four rows (the binding ids of the row form) composed into one typed value.
            void HostMatrix(GraphNodeSnapshot node, string port, string rowKey, string type, Guid composeId)
            {
                var compose = Create("MatrixCompose", composeId, node.Name, node,
                    ("type", GraphMatrixTypes.TypeEnum, GraphMatrixTypes.TypeValue(type)));
                types[compose.Id] = type;
                var rows = new GraphRuntimeOutput[4];
                // Identity until the host writes it; a global input (#290) starts at the project's initial value.
                var initial = GlobalGameIoCard.Read(node)?.Initial ?? GlobalGameIo.Lanes(GlobalGameIo.MatrixType, null);
                for (var row = 0; row < 4; row++)
                {
                    var rowNode = Create("FloatX4", Derived(node.Id, $"{rowKey}{row}"), $"{node.Name}: {rowKey}{row}", node,
                        ("value", "vector4", initial.Skip(row * 4).Take(4).ToArray()));
                    edges.Add(new(rowNode.Id, compose.Id, $"row{row}"));
                    rows[row] = new(rowNode.Id, null);
                }
                outputs[(node.Id, port)] = rows;
                redirect[(node.Id, port)] = (compose.Id, "value");
            }

            foreach (var node in current.Nodes)
            {
                var kind = node.Kind.Value;
                if (kind is "OwnerMatrix" || IsGameIoMatrix(node) && node.Kind == GraphNodeKind.InputProperty)
                {
                    removed.Add(node.Id);
                    HostMatrix(node, "value", "input-row", kind == "OwnerMatrix" ? GraphMatrixTypes.Matrix3x4 : GraphMatrixTypes.Matrix4x4, node.Id);
                }
                else if (kind is "RenderView" or "RenderContext")
                {
                    removed.Add(node.Id);
                    var port = kind == "RenderView" ? "matrix" : "drawMatrix";
                    HostMatrix(node, port, $"render-{port}-row", kind == "RenderView" ? GraphMatrixTypes.Matrix4x4 :
                        GraphMatrixTypes.Matrix3x4, Derived(node.Id, $"render-{port}"));
                }
                else if (IsGameIoMatrix(node))
                {
                    // Output Property: a Break keeps the node id; Game I/O names four Float4 copies. The host reads
                    // four rows, so a 3x4 or 3x3 source arrives as its 4x4 equivalent (implied rows).
                    removed.Add(node.Id);
                    if (InnerGameIoLowering.IsWritten(node))
                    {
                        // #369: the runtime writes the rows (a Spawnable Group's value), so nothing computes them here.
                        outputs[(node.Id, "value")] = Enumerable.Range(0, 4).Select(row =>
                        {
                            var written = Create("FloatX4", Derived(node.Id, $"output-row{row}"), $"{node.Name}: row {row}", node,
                                ("value", "vector4", Enumerable.Range(0, 4).Select(column => row == column ? 1d : 0d).ToArray()));
                            return new GraphRuntimeOutput(written.Id, null);
                        }).ToArray();
                        continue;
                    }
                    var outputType = InputType(node, "value") ?? GraphMatrixTypes.Matrix4x4;
                    var split = Create("MatrixBreak", node.Id, node.Name, node,
                        ("type", GraphMatrixTypes.TypeEnum, GraphMatrixTypes.TypeValue(outputType)));
                    types[split.Id] = outputType;
                    Move(node, "value", split.Id, "matrix");
                    var rows = new GraphRuntimeOutput[4];
                    for (var row = 0; row < 4; row++)
                    {
                        var copy = Create("FloatX4", Derived(node.Id, $"output-row{row}"), $"{node.Name}: row {row}", node);
                        edges.Add(new(split.Id, copy.Id, null, $"row{row}"));
                        rows[row] = new(copy.Id, null);
                    }
                    outputs[(node.Id, "value")] = rows;
                }
                else if (kind == "Transform" && Edge(node.Id, "parent") is { } parent)
                {
                    removed.Add(node.Id);
                    Expect(node, "parent", GraphMatrixTypes.Matrix3x4);
                    var local = Create("Transform", Derived(node.Id, "local"), $"{node.Name}: local", node) with { Parameters = node.Parameters };
                    nodes[^1] = local;
                    types[local.Id] = GraphMatrixTypes.Matrix3x4;
                    foreach (var port in new[] { "position", "rotation", "scale" }) Move(node, port, local.Id, port);
                    var multiply = Create("MatrixMultiply", node.Id, node.Name, node);
                    types[multiply.Id] = GraphMatrixTypes.Matrix3x4;
                    edges.Add(parent with { TargetNodeId = multiply.Id, TargetPortId = "parent" });
                    edges.Add(new(local.Id, multiply.Id, "local", "value"));
                }
                else if (kind == "ExtractTRMatrix")
                {
                    removed.Add(node.Id);
                    var decompose = Create("DecomposeTransform", Derived(node.Id, "tr-decompose"), $"{node.Name}: decompose", node);
                    Move(node, "matrix", decompose.Id, "matrix");
                    var transform = Create("Transform", node.Id, node.Name, node);
                    types[transform.Id] = GraphMatrixTypes.Matrix3x4;
                    edges.Add(new(decompose.Id, transform.Id, "position", "position"));
                    edges.Add(new(decompose.Id, transform.Id, "rotation", "rotation"));
                    redirect[(node.Id, "value")] = (transform.Id, "value");
                }
                else if (kind == "RotatePoint")
                {
                    removed.Add(node.Id);
                    var rotation = Create("Transform", Derived(node.Id, "rotation"), $"{node.Name}: rotation", node,
                        ("rotation", "vector3", Vector(node, "rotation")));
                    types[rotation.Id] = GraphMatrixTypes.Matrix3x4;
                    Move(node, "rotation", rotation.Id, "rotation");
                    var point = Create("TransformPoint", node.Id, node.Name, node, ("point", "vector3", Vector(node, "point")));
                    types[point.Id] = GraphMatrixTypes.Matrix3x4;
                    edges.Add(new(rotation.Id, point.Id, "matrix", "value"));
                    Move(node, "point", point.Id, "point");
                }
                else if (kind == "TranslatePoint")
                {
                    removed.Add(node.Id);
                    var add = Create("AddVector3", node.Id, node.Name, node,
                        ("a", "vector3", Vector(node, "point")), ("b", "vector3", Vector(node, "translation")));
                    Move(node, "point", add.Id, "a");
                    Move(node, "translation", add.Id, "b");
                    redirect[(node.Id, "value")] = (add.Id, null);
                }
                else
                {
                    nodes.Add(node with
                    {
                        ChildGraph = node.ChildGraph is null || CpuParticleSchema.IsContainer(node.Kind) ||
                            GraphNodeDefinition.Find(node.Kind) is { RenderGraph: not null, RendererTarget: "Cpu" or "Gpu" or "Both" }
                            ? node.ChildGraph : Rewrite(node.ChildGraph)
                    });
                    if (TypedKinds.Contains(kind))
                    {
                        var domain = Domain(node);
                        switch (kind)
                        {
                            case "MatrixMultiply":
                                Expect(node, "parent", domain);
                                Expect(node, "local", domain);
                                break;
                            case SelectSchema.RuntimeMatrixKind:
                                Expect(node, "below", domain);
                                Expect(node, "reached", domain);
                                break;
                            case "ToMatrix4x4" or "ToMatrix3x3":
                                Expect(node, "matrix", GraphMatrixTypes.Matrix3x4);
                                break;
                            case "ToMatrix3x4":
                                Expect(node, "matrix", GraphMatrixTypes.Matrix4x4, GraphMatrixTypes.Matrix3x3, GraphMatrixTypes.Matrix3x4);
                                break;
                            case "DecomposeTransform":
                                Expect(node, "matrix", GraphMatrixTypes.Matrix3x4, GraphMatrixTypes.Matrix4x4);
                                // #182: the quaternion output is Quaternion From Euler of the decomposed rotation (the VM
                                // operation has position, rotation, scale and valid); a failure gives the identity.
                                if (current.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "quaternion"))
                                {
                                    var quaternion = Create("QuaternionFromEuler", Derived(node.Id, "quaternionFromEuler"), $"{node.Name}: quaternion", node);
                                    edges.Add(new(node.Id, quaternion.Id, "euler", "rotation"));
                                    redirect[(node.Id, "quaternion")] = (quaternion.Id, "value");
                                }
                                break;
                        }
                    }
                }
            }

            (Guid NodeId, string? PortId) Source(GraphConnectionSnapshot edge) =>
                redirect.TryGetValue((edge.SourceNodeId, edge.SourcePortId), out var moved) ? moved : (edge.SourceNodeId, edge.SourcePortId);

            // Edges collected while rewriting already point at new targets; their sources may still be redirected.
            var rewritten = edges.Select(edge =>
            {
                var (id, port) = redirect.TryGetValue((edge.SourceNodeId, edge.SourcePortId), out var moved) ? moved :
                    (edge.SourceNodeId, edge.SourcePortId);
                return edge with { SourceNodeId = id, SourcePortId = port };
            }).ToList();
            edges = rewritten;

            foreach (var edge in current.Connections)
            {
                if (removed.Contains(edge.TargetNodeId)) continue;
                var target = original[edge.TargetNodeId];
                var (sourceId, sourcePort) = Source(edge);
                var matrixType = SourceType(edge.SourceNodeId, edge.SourcePortId);
                if (matrixType is null || TypedKinds.Contains(target.Kind.Value) ||
                    Definition(target).GetInputPortType(edge.TargetPortId) is { } inputType && GraphMatrixTypes.IsConcrete(inputType) &&
                    Definition(target).Runtime is not null)
                {
                    if (target.Kind.Value == "GpuParticle" && edge.TargetPortId == "emitterPosition")
                    {
                        EmitterPosition(target, edge, sourceId, sourcePort);
                        continue;
                    }
                    edges.Add(edge with { SourceNodeId = sourceId, SourcePortId = sourcePort });
                    continue;
                }
                var leavesVm = target.Kind.Value is "DebugText" or "DebugModel" && edge.TargetPortId == "matrix" ||
                    (target.Kind.Value is "GpuParticle" or "Fluid2D" or "Fluid3D" || CpuParticleSchema.IsContainer(target.Kind) ||
                     DirectDrawSchema.IsNode(target.Kind)) && edge.TargetPortId is "drawMatrix" or "emitterMatrix" ||
                    target.Kind.Value == "GpuParticle" && edge.TargetPortId == "discontinuityDelta";
                if (!leavesVm)
                {
                    // Other matrix pins (instance Game I/O, typed custom ports) carry the value as it is.
                    edges.Add(edge with { SourceNodeId = sourceId, SourcePortId = sourcePort });
                    continue;
                }
                // A matrix leaves the VM: a Break of its type, then rows.
                var key = $"break-{edge.TargetPortId}";
                var split = Create("MatrixBreak", Derived(target.Id, key), $"{target.Name}: {edge.TargetPortId}", target,
                    ("type", GraphMatrixTypes.TypeEnum, GraphMatrixTypes.TypeValue(matrixType)));
                types[split.Id] = matrixType;
                edges.Add(new(sourceId, split.Id, "matrix", sourcePort));
                if (target.Kind.Value is "DebugText" or "DebugModel" && edge.TargetPortId == "matrix")
                {
                    // The draw description reads the first value of a node, so each row is its own Float4 copy.
                    var copy = byName["LiberaFx.FloatX4"];
                    for (var row = 0; row < 4; row++)
                    {
                        var rowId = Derived(target.Id, $"{key}-row{row}");
                        nodes.Add(new(rowId, copy.Kind, $"{target.Name}: row {row}", target.X, target.Y, copy.PortType, copy.PortCategory));
                        edges.Add(new(split.Id, rowId, null, $"row{row}"));
                        edges.Add(new(rowId, target.Id, $"row{row}"));
                    }
                    continue;
                }
                if ((target.Kind.Value is "GpuParticle" or "Fluid2D" or "Fluid3D" || CpuParticleSchema.IsContainer(target.Kind) ||
                     DirectDrawSchema.IsNode(target.Kind)) && edge.TargetPortId is "drawMatrix" or "emitterMatrix" ||
                    target.Kind.Value == "GpuParticle" && edge.TargetPortId == "discontinuityDelta")
                {
                    var role = edge.TargetPortId switch { "emitterMatrix" => "emitter", "discontinuityDelta" => "discontinuityDelta", _ => "draw" };
                    var definition = byName["LiberaFx.FloatX4"];
                    for (var row = 0; row < 4; row++)
                    {
                        var rowId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.gpu-{role}.v1:{target.Id:D}:{row}")).AsSpan(0, 16));
                        if (rowId == Guid.Empty || !occupied.Add(rowId))
                            throw new InvalidDataException($"GPU Draw Matrix row ID conflicts at node {target.Id}.");
                        nodes.Add(new(rowId, definition.Kind, $"{target.Name}: draw row {row}", target.X, target.Y,
                            definition.PortType, definition.PortCategory));
                        edges.Add(new(split.Id, rowId, null, $"row{row}"));
                        edges.Add(new(rowId, target.Id, $"{role}Row{row}"));
                    }
                    continue;
                }
            }
            return new(nodes, edges);

            void EmitterPosition(GraphNodeSnapshot target, GraphConnectionSnapshot edge, Guid sourceId, string? sourcePort)
            {
                var definition = byName["LiberaFx.FloatX3"];
                var positionId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.gpu-emitter-position.v1:{target.Id:D}")).AsSpan(0, 16));
                if (edge.SourceNodeId == positionId && original[edge.SourceNodeId].Kind == definition.Kind)
                {
                    edges.Add(edge with { SourceNodeId = sourceId, SourcePortId = sourcePort });
                    return;
                }
                if (positionId == Guid.Empty || !occupied.Add(positionId))
                    throw new InvalidDataException($"GPU emitter position ID conflicts at node {target.Id}.");
                nodes.Add(new(positionId, definition.Kind, $"{target.Name}: emitter position", target.X, target.Y,
                    definition.PortType, definition.PortCategory));
                edges.Add(new(sourceId, positionId, SourcePortId: sourcePort));
                edges.Add(new(positionId, target.Id, "emitterPosition"));
            }
        }

        var lowered = Rewrite(graph);
        if (diagnostics.Count != 0)
        {
            var exception = new InvalidDataException(GraphTypeDiagnostics.Presenter is { } presenter
                ? presenter(diagnostics) : GraphTypeDiagnostics.Describe(diagnostics));
            exception.Data[GraphTypeDiagnostics.ExceptionDataKey] = diagnostics;
            throw exception;
        }
        return new(lowered, outputs) { MatrixTypes = types };
    }
}
