using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Models.Graph;

public enum GameIoPortKind : byte
{
    InputProperty,
    InputSignal,
    OutputProperty,
    OutputSignal,
    OwnerMatrix,
    // #112: a Post Process Screen's values or control rows (compiler-made, read by the runtime, not the game).
    PostProcess
}

/// <param name="IsWorld">#144 stage 5: a World Position (Float3) or a world transform (the reserved camera and
/// discontinuity matrices). The runtime subtracts the instance origin on input and adds it back on output.</param>
/// <param name="IsSignalValue">#196: the value of the signal port with the same name, written right after it (an
/// Input Property for an Input Signal, an Output Property for an Output Signal).</param>
/// <param name="IsBool">#424: a number that is 0 or 1, so the engines show a tick.</param>
/// <param name="SignalPosition">#290: the World Position an Output Signal is sent with, after its value.</param>
public sealed record GameIoPort(Guid NodeId, string Name, GameIoPortKind Kind, int Width, bool IsColor,
    IReadOnlyList<Guid>? RuntimeNodeIds = null, bool IsWorld = false, bool IsSignalValue = false,
    SignalPosition SignalPosition = SignalPosition.None, bool IsBool = false);

/// <summary>None: the port is no position. Always: every Signal has it. Travelling: only Signals out of a Spawnable Group
/// that bring one; the others are sent from the effect's place.</summary>
public enum SignalPosition : byte { None, Always, Travelling }

public static class GameIoSchema
{
    /// <summary>Host camera world transform (Matrix, effect space; columns Right, Up, Forward, Position).</summary>
    public const string CurrentCameraProperty = "__LFX_CAMERA";
    /// <summary>1 when the host supplied a camera for this frame, otherwise 0.</summary>
    public const string CurrentCameraValidProperty = "__LFX_CAMERA_VALID";
    /// <summary>Host camera projection (Float4: mode 0 perspective / 1 orthographic, FOV or height, aspect, near).</summary>
    public const string CurrentCameraProjectionProperty = "__LFX_CAMERA_PROJECTION";
    /// <summary>1 on the frame the host camera jumped (cut or teleport), otherwise 0.</summary>
    public const string CurrentCameraCutProperty = "__LFX_CAMERA_CUT";
    /// <summary>#128 Owner Discontinuity: 1 on the frame the owner jumped (reported by the game or detected by the
    /// engine glue), otherwise 0. The three properties below keep the last report.</summary>
    public const string DiscontinuityProperty = "__LFX_DISCONTINUITY";
    /// <summary>The report's kind: the game's own value (0 or more), or -1 re-attached, -2 teleport, -3 camera cut.</summary>
    public const string DiscontinuityKindProperty = "__LFX_DISCONTINUITY_KIND";
    /// <summary>The owner's transform before the jump (Matrix, effect space).</summary>
    public const string DiscontinuityPreviousProperty = "__LFX_DISCONTINUITY_PREVIOUS";
    /// <summary>The owner's transform after the jump (Matrix, effect space).</summary>
    public const string DiscontinuityNextProperty = "__LFX_DISCONTINUITY_NEXT";
    /// <summary>The view a Current Camera reads when it names none (#94 named views, docs/design/camera-views.md).</summary>
    public const string DefaultCameraView = "Game";
    private static readonly GraphNodeKind CurrentCameraKind = new("CurrentCamera");

    /// <summary>A view's reserved property name: the Game view uses the base name, others append ".View".</summary>
    public static string CameraPropertyName(string baseName, string view) =>
        view == DefaultCameraView ? baseName : baseName + "." + view;

    /// <summary>The view a Current Camera node reads (validated: letters, digits, '_', 1..32).</summary>
    public static string CameraView(GraphNodeSnapshot camera)
    {
        var value = camera.Parameters?.FirstOrDefault(item => item.Id == "view")?.Value;
        var view = value is { ValueKind: JsonValueKind.String } text ? text.GetString()! : DefaultCameraView;
        if (view.Length is 0 or > 32 || !view.All(c => c is >= 'A' and <= 'Z' or >= 'a' and <= 'z' or >= '0' and <= '9' or '_'))
            throw new InvalidDataException($"Current Camera view '{view}' must be 1 to 32 letters, digits or '_'.");
        return view;
    }
    private const string TypeParameterId = "valueType";
    private const string NameParameterId = "name";
    private const string PropertyTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000001";
    private const string SignalValueTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000002";
    private const string PreviewValueParameterId = "previewValue"; // of an Input Signal with a value
    private const string InitialValueParameterId = "initialValue"; // #424: of an Input Property
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    public static bool IsInstanceNode(GraphNodeKind kind) => kind.Value is
        "InstanceInputProperty" or "InstanceInputSignal" or "InstanceOutputProperty" or "InstanceOutputSignal";

    public static GraphNodeKind SharedKind(GraphNodeKind kind) => IsInstanceNode(kind)
        ? new GraphNodeKind(kind.Value["Instance".Length..]) : kind;

    public static bool IsNode(GraphNodeKind kind) => IsInstanceNode(kind) || kind.Value is
        "InputProperty" or "InputSignal" or "OutputProperty" or "OutputSignal" or "OwnerMatrix" or "CurrentCamera";

    public static bool IsInternalOutputSignal(GraphNodeKind kind) =>
        kind.Value == "GameIoRuntimeOutputSignal";

    public static bool HasCurrentCamera(GraphSnapshot graph) =>
        graph.Nodes.Any(node => node.Kind == CurrentCameraKind);

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        var kind = SharedKind(definition.Kind);
        if (kind == GraphNodeKind.InputSignal || kind == GraphNodeKind.OutputSignal)
        {
            // #196: a signal with a Value type gets a Value pin beside its Signal pin.
            if (SignalValueType(definition, nodeParameters) is not { } signalType) return definition;
            return kind == GraphNodeKind.InputSignal
                ? definition with
                {
                    OutputPorts = [.. definition.OutputPorts!.Where(port => port.Id != "value"),
                        new GraphOutputPortDefinition("value", "Value", signalType, GraphPortCategory.Parameter)]
                }
                : definition with
                {
                    // After the Signal; the position of an Output Signal is last.
                    InputPorts = [.. definition.InputPorts!.Where(port => port.Id == "signal"),
                        new GraphInputPortDefinition("value", "Value", signalType, GraphPortCategory.Parameter),
                        .. definition.InputPorts!.Where(port => port.Id is not ("signal" or "value"))]
                };
        }
        if (kind != GraphNodeKind.InputProperty && kind != GraphNodeKind.OutputProperty)
            return definition;

        var type = PropertyType(definition, nodeParameters);
        var port = new GraphInputPortDefinition("value", "Value", type, GraphPortCategory.Parameter);
        return kind == GraphNodeKind.InputProperty
            ? definition with
            {
                PortType = type,
                OutputPorts = [new GraphOutputPortDefinition("value", "Value", type, GraphPortCategory.Parameter)],
                Parameters = WithInitialValue(definition.Parameters, type)
            }
            : definition with { PortType = type, InputPorts = [port] };
    }

    // #424: an Input Property's Initial value has the property's own type; a Matrix has none. The node file declares the Float.
    private static IReadOnlyList<NodeParameterDefinition> WithInitialValue(IReadOnlyList<NodeParameterDefinition> parameters, string type) =>
        type == "Float" ? parameters :
        ValueParameterType(type) is not { } valueType ? [.. parameters.Where(item => item.Id != InitialValueParameterId)] :
        [.. parameters.Select(item => item.Id != InitialValueParameterId ? item
            : new NodeParameterDefinition(item.Id, item.Name, valueType, GraphNodeDefinition.All.Single(node => node.Namespace == "LiberaFx" && node.TypeName == type).Parameters.Single().DefaultValue)
                { DisplayNameKey = item.DisplayNameKey, EnabledWhen = item.EnabledWhen })];

    private static string? ValueParameterType(string portType) => portType switch
    {
        "Float" => "float",
        "Bool" => "bool",
        "FloatX2" => "vector2",
        "FloatX3" => "vector3",
        "FloatX4" => "vector4",
        "Color" => "color",
        _ => null
    };

    /// <summary>#424: whether a parameter of an Input Property is the value it has until the game sets one.</summary>
    public static bool IsInitialValue(GraphNodeKind kind, string parameterId) =>
        parameterId == InitialValueParameterId && SharedKind(kind) == GraphNodeKind.InputProperty;

    /// <summary>#424: what an Input Property starts with, or null: no value of its own (its type's default), a Matrix, a global
    /// card (the project's list has its value).</summary>
    public static JsonElement? InitialValue(GraphNodeSnapshot node)
    {
        if (SharedKind(node.Kind) != GraphNodeKind.InputProperty || GlobalGameIoCard.IsGlobal(node)) return null;
        var type = ValueParameterType(PropertyType(GraphNodeDefinition.Find(node.Kind)!, node.Parameters));
        return node.Parameters?.FirstOrDefault(item => item.Id == InitialValueParameterId && item.Type == type)?.Value;
    }

    public static JsonElement? ValueTypeValue(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        var kind = SharedKind(definition.Kind);
        if (kind != GraphNodeKind.InputProperty && kind != GraphNodeKind.OutputProperty)
            return null;
        var parameter = definition.Parameters.Single(item => item.Id == TypeParameterId);
        return nodeParameters?.FirstOrDefault(item =>
            item.Id == parameter.Id && item.Type == parameter.Type)?.Value ?? parameter.DefaultValue;
    }

    public static void ValidateNodeParameters(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        if (definition.Kind.Value is "OwnerMatrix" or "CurrentCamera") return;
        if (!IsNode(definition.Kind)) return;
        var nameDefinition = definition.Parameters.Single(item => item.Id == NameParameterId);
        var name = nodeParameters?.FirstOrDefault(item => item.Id == NameParameterId)?.Value
            ?? nameDefinition.DefaultValue;
        if (name.ValueKind != JsonValueKind.String)
            throw new InvalidDataException("A Game I/O port name must be a string.");
        var nameText = name.GetString()!;
        if (nameText.Length != 0) ValidateName(nameText);
        // #290: a global card's id can be read, and its name becomes code.
        if (GlobalGameIoCard.Read(definition.Kind, nodeParameters) is { Name.Length: > 0 } card) GlobalGameIo.RequireName(card.Name);

        var kind = SharedKind(definition.Kind);
        if (kind == GraphNodeKind.InputProperty || kind == GraphNodeKind.OutputProperty)
            _ = PropertyType(definition, nodeParameters);
        if (kind == GraphNodeKind.InputSignal || kind == GraphNodeKind.OutputSignal)
            _ = SignalValuePropertyIndex(definition, nodeParameters);
    }

    /// <summary>#196: the Value type of a signal node as a Property Value Type index (Float 0 … Matrix 5, World
    /// Position 7), or null when the signal carries no value (or the node is not a signal).</summary>
    public static int? SignalValuePropertyIndex(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        var kind = SharedKind(definition.Kind);
        if (kind != GraphNodeKind.InputSignal && kind != GraphNodeKind.OutputSignal) return null;
        var parameter = definition.Parameters.FirstOrDefault(item => item.Id == TypeParameterId);
        if (parameter is null) return null;
        var value = nodeParameters?.FirstOrDefault(item => item.Id == parameter.Id && item.Type == parameter.Type)?.Value
            ?? parameter.DefaultValue;
        if (!value.TryGetInt32(out var selected))
            throw new InvalidDataException("A Signal node has an invalid value type.");
        return selected switch
        {
            0 => null,
            >= 1 and <= 6 => selected - 1,
            7 => 7,
            _ => throw new InvalidDataException("A Signal node has an unsupported value type.")
        };
    }

    /// <summary>#196: the port type of a signal's Value pin, or null when it carries no value.</summary>
    public static string? SignalValueType(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters) =>
        SignalValuePropertyIndex(definition, nodeParameters) switch
        {
            null => null,
            0 => "Float",
            1 => "FloatX2",
            2 or 7 => "FloatX3",
            3 => "FloatX4",
            4 => "Color",
            5 => "Matrix",
            _ => throw new InvalidDataException("A Signal node has an unsupported value type.")
        };

    /// <summary>#257: whether an edge leaves the Value pin of a valued (Instance) Input Signal.</summary>
    public static bool IsSignalValueSource(GraphNodeSnapshot source, string? portId) =>
        portId == "value" && IsNode(source.Kind) && SharedKind(source.Kind) == GraphNodeKind.InputSignal;

    /// <summary>#196: the hidden property node that holds a signal's value (an id derived from the signal node).</summary>
    public static Guid SignalValueNodeId(Guid signalNodeId) => new(
        SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.SignalValue.v1:{signalNodeId:D}")).AsSpan(0, 16), bigEndian: true);

    /// <summary>#290: the hidden Output Property that holds an Output Signal's wired position.</summary>
    public static Guid SignalPositionNodeId(Guid signalNodeId) => new(
        SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.SignalPosition.v1:{signalNodeId:D}")).AsSpan(0, 16), bigEndian: true);

    // #290: an Output Signal with a wired position gets a World Position property node for it. Without one the runtime sends
    // the effect's place, and the package has no record for it.
    private static GraphSnapshot ExpandSignalPositions(GraphSnapshot graph, Dictionary<Guid, (Guid Node, SignalPosition Kind)> positions)
    {
        var wired = graph.Connections.Where(edge => edge.TargetPortId == InnerGameIoLowering.PositionPort).Select(edge => edge.TargetNodeId).ToHashSet();
        var nodes = graph.Nodes.ToList();
        foreach (var node in graph.Nodes.Where(node => node.Kind == GraphNodeKind.OutputSignal))
        {
            var kind = wired.Contains(node.Id) ? SignalPosition.Always : InnerGameIoLowering.PositionOf(node);
            if (kind == SignalPosition.None) continue;
            var property = GraphNodeDefinition.Find(GraphNodeKind.OutputProperty)!;
            var name = node.Parameters?.FirstOrDefault(item => item.Id == NameParameterId)?.Value ?? JsonSerializer.SerializeToElement("");
            var position = new GraphNodeSnapshot(SignalPositionNodeId(node.Id), property.Kind, node.Name + ": position", node.X, node.Y,
                property.PortType, property.PortCategory, Parameters:
                [
                    new(NameParameterId, "string", name.Clone()),
                    new(TypeParameterId, PropertyTypeEnum, JsonSerializer.SerializeToElement(GlobalGameIo.WorldPositionType))
                ]);
            if (nodes.Any(item => item.Id == position.Id)) throw new InvalidDataException("A Signal position ID collides with a graph node.");
            nodes.Add(position);
            positions[node.Id] = (position.Id, kind);
        }
        return positions.Count == 0 ? graph : graph with
        {
            Nodes = nodes,
            Connections = graph.Connections.Select(edge => edge.TargetPortId == InnerGameIoLowering.PositionPort && positions.TryGetValue(edge.TargetNodeId, out var position)
                ? edge with { TargetNodeId = position.Node, TargetPortId = "value" } : edge).ToArray()
        };
    }

    // #196: every signal with a Value type gets a property node of the same name beside it (Input Property for an
    // input signal, Output Property for an output signal) that holds the firing's value. The Value pin's edges move to
    // it, so the rest of the lowering treats it as an ordinary property. With previewValues, an input signal's value
    // starts at its Preview Value (the editor preview's Preview Signal keys bypass the signal node).
    private static GraphSnapshot ExpandSignalValues(GraphSnapshot graph, bool previewValues,
        Dictionary<Guid, GraphNodeSnapshot> derived)
    {
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        var nodes = graph.Nodes.ToList();
        foreach (var node in graph.Nodes)
        {
            if (!IsNode(node.Kind) || !definitions.TryGetValue(node.Kind, out var definition)) continue;
            var sharedKind = SharedKind(node.Kind);
            if (sharedKind != GraphNodeKind.InputSignal && sharedKind != GraphNodeKind.OutputSignal) continue;
            if (SignalValuePropertyIndex(definition, node.Parameters) is not { } index) continue;
            var input = sharedKind == GraphNodeKind.InputSignal;
            var propertyKind = new GraphNodeKind((IsInstanceNode(node.Kind) ? "Instance" : "") +
                (input ? "InputProperty" : "OutputProperty"));
            var property = definitions[propertyKind];
            var name = node.Parameters?.FirstOrDefault(item => item.Id == NameParameterId)?.Value
                ?? definition.Parameters.Single(item => item.Id == NameParameterId).DefaultValue;
            var value = new GraphNodeSnapshot(SignalValueNodeId(node.Id), property.Kind, node.Name + ": value",
                node.X, node.Y, property.PortType, property.PortCategory,
                Parameters:
                [
                    new(NameParameterId, "string", name.Clone()),
                    new(TypeParameterId, PropertyTypeEnum, JsonSerializer.SerializeToElement(index))
                ]);
            if (input && previewValues && index != 5)
                value = value with { Parameters = [.. value.Parameters!, PreviewParameter(definition, node.Parameters, SignalValueType(definition, node.Parameters)!)] };
            if (InnerGameIoLowering.IsWritten(node)) value = value with { Parameters = [.. value.Parameters!, InnerGameIoLowering.WrittenMark] };
            if (nodes.Any(item => item.Id == value.Id))
                throw new InvalidDataException("A Signal value ID collides with a graph node.");
            nodes.Add(value);
            derived[node.Id] = value;
        }
        if (derived.Count == 0) return graph;
        var connections = graph.Connections.Select(edge =>
        {
            if (edge.SourcePortId == "value" && derived.TryGetValue(edge.SourceNodeId, out var source))
                edge = edge with { SourceNodeId = source.Id, SourcePortId = "value" };
            if (edge.TargetPortId == "value" && derived.TryGetValue(edge.TargetNodeId, out var target))
                edge = edge with { TargetNodeId = target.Id };
            return edge;
        }).ToList();
        return graph with { Nodes = nodes, Connections = connections };
    }

    private static NodeParameterSnapshot PreviewParameter(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters, string valueType)
    {
        var parameter = definition.Parameters.Single(item => item.Id == PreviewValueParameterId);
        var value = nodeParameters?.FirstOrDefault(item => item.Id == parameter.Id)?.Value ?? parameter.DefaultValue;
        return new(InitialValueParameterId, ValueParameterType(valueType)!, PreviewComponents(value, valueType));
    }

    public static (GraphSnapshot Graph, IReadOnlyList<GameIoPort> Ports) Lower(GraphSnapshot graph,
        bool previewValues = false)
    {
        ValidateLocations(graph, true);
        var signalValues = new Dictionary<Guid, GraphNodeSnapshot>();
        graph = ExpandSignalValues(graph, previewValues, signalValues);
        var signalPositions = new Dictionary<Guid, (Guid Node, SignalPosition Kind)>();
        graph = ExpandSignalPositions(graph, signalPositions);
        var ports = CreatePorts(graph, signalValues, signalPositions);
        if (ports.Count == 0) return (graph, ports);

        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        var cameras = graph.Nodes.Where(node => node.Kind == CurrentCameraKind).ToDictionary(node => node.Id);

        var loweredNodes = graph.Nodes.Select(node =>
        {
            if (!IsNode(node.Kind)) return node;
            if (node.Kind.Value == "OwnerMatrix") return node;
            if (node.Kind == CurrentCameraKind)
            {
                // The camera Matrix is an ordinary host-sampled Matrix input (four rows after
                // Matrix lowering); Valid is a separate host-sampled Float.
                var input = definitions[GraphNodeKind.InputProperty];
                return node with
                {
                    Kind = input.Kind,
                    PortType = "Matrix",
                    PortCategory = GraphPortCategory.Parameter,
                    Parameters =
                    [
                        new(NameParameterId, "string", JsonSerializer.SerializeToElement(CameraPropertyName(CurrentCameraProperty, CameraView(node)))),
                        new(TypeParameterId, PropertyTypeEnum, JsonSerializer.SerializeToElement(5))
                    ]
                };
            }
            var sharedKind = SharedKind(node.Kind);
            if (sharedKind == GraphNodeKind.InputSignal)
                return node with { Kind = GraphNodeKind.Signal, PortType = "Signal", PortCategory = GraphPortCategory.Signal };
            if (sharedKind == GraphNodeKind.OutputSignal)
                return node with
                {
                    Kind = new GraphNodeKind("GameIoRuntimeOutputSignal"),
                    PortType = "Signal",
                    PortCategory = GraphPortCategory.Signal
                };

            var valueType = PropertyType(definitions[node.Kind], node.Parameters);
            if (valueType == "Matrix") return node with { Kind = sharedKind };
            var typeName = valueType switch
            {
                "Float" => "Float",
                "Bool" => "Bool",
                "FloatX2" => "FloatX2",
                "FloatX3" => "FloatX3",
                "FloatX4" => "FloatX4",
                "Color" => "Color",
                _ => throw new InvalidDataException("Unsupported Game I/O property type.")
            };
            var valueDefinition = definitions.Values.Single(item =>
                item.Namespace == "LiberaFx" && item.TypeName == typeName);
            var parameters = valueDefinition.Parameters.Select(item =>
                new NodeParameterSnapshot(item.Id, item.Type, item.DefaultValue.Clone())).ToArray();
            // #290: a global input holds the initial value of the project's list until the game sets it.
            if (sharedKind == GraphNodeKind.InputProperty && GlobalGameIoCard.Read(node) is { Type: { } globalType } global &&
                parameters.Length == 1 && parameters[0].Id == "value")
                parameters = [parameters[0] with { Value = GlobalGameIo.Value(globalType, global.Initial) }];
            // #424: an input property starts at its Initial value (#196: in the editor preview, a Signal's value at its Preview Value).
            else if (parameters.Length == 1 && parameters[0].Id == "value" && InitialValue(node) is { } initial)
                parameters = [parameters[0] with { Value = initial.Clone() }];
            return node with
            {
                Kind = valueDefinition.Kind,
                PortType = valueDefinition.PortType,
                PortCategory = valueDefinition.PortCategory,
                Parameters = parameters
            };
        }).ToList();
        var originals = graph.Nodes.ToDictionary(item => item.Id);
        var connections = graph.Connections.Select(edge =>
        {
            var sourceKind = SharedKind(originals[edge.SourceNodeId].Kind);
            var targetKind = SharedKind(originals[edge.TargetNodeId].Kind);
            var sourcePort = sourceKind == GraphNodeKind.InputSignal ||
                sourceKind == GraphNodeKind.InputProperty &&
                PropertyType(definitions[sourceKind], originals[edge.SourceNodeId].Parameters) != "Matrix" ||
                sourceKind == GraphNodeKind.OutputProperty ? null : edge.SourcePortId;
            var targetPort = targetKind == GraphNodeKind.OutputProperty &&
                PropertyType(definitions[targetKind], originals[edge.TargetNodeId].Parameters) != "Matrix" ? null :
                targetKind == GraphNodeKind.OutputSignal ? "signal" : edge.TargetPortId;
            if (sourceKind == CurrentCameraKind)
            {
                var camera = cameras[edge.SourceNodeId];
                return edge.SourcePortId switch
                {
                    "matrix" => edge with { SourcePortId = "value", TargetPortId = targetPort },
                    "valid" => edge with { SourceNodeId = CameraValidNode(camera).Id, SourcePortId = null, TargetPortId = targetPort },
                    "projection" => edge with { SourceNodeId = CameraAuxNode(camera, "projection").Id, SourcePortId = null, TargetPortId = targetPort },
                    "cut" => edge with { SourceNodeId = CameraAuxNode(camera, "cut").Id, SourcePortId = null, TargetPortId = targetPort },
                    _ => throw new InvalidDataException("Unknown Current Camera output.")
                };
            }
            return edge with { SourcePortId = sourcePort, TargetPortId = targetPort };
        }).ToList();
        foreach (var camera in cameras.Values)
        {
            loweredNodes.Add(CameraValidNode(camera));
            loweredNodes.Add(CameraAuxNode(camera, "projection"));
            loweredNodes.Add(CameraAuxNode(camera, "cut"));
        }
        return (new GraphSnapshot(loweredNodes, connections)
        {
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle
        }, ports);
    }

    private static JsonElement PreviewComponents(JsonElement preview, string valueType)
    {
        var lanes = preview.ValueKind == JsonValueKind.Array
            ? preview.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [];
        var width = valueType switch { "Float" => 1, "FloatX2" => 2, "FloatX3" => 3, _ => 4 };
        var values = Enumerable.Range(0, width).Select(lane => lane < lanes.Length ? lanes[lane] : 0.0).ToArray();
        if (valueType == "Bool") return JsonSerializer.SerializeToElement(false); // no Signal carries one
        return width == 1 ? JsonSerializer.SerializeToElement(values[0]) : JsonSerializer.SerializeToElement(values);
    }

    private static GraphNodeSnapshot CameraValidNode(GraphNodeSnapshot camera)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.Float);
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.camera.v2:{camera.Id:D}:valid"));
        return new(new Guid(hash.AsSpan(0, 16)), definition.Kind, $"{camera.Name}: valid",
            camera.X, camera.Y, definition.PortType, definition.PortCategory);
    }

    // Projection (Float4) and Cut (Float) are host-sampled values beside the camera Matrix, like Valid.
    private static GraphNodeSnapshot CameraAuxNode(GraphNodeSnapshot camera, string role)
    {
        var typeName = role == "projection" ? "FloatX4" : "Float";
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.camera.v2:{camera.Id:D}:{role}"));
        return new(new Guid(hash.AsSpan(0, 16)), definition.Kind, $"{camera.Name}: {role}", camera.X, camera.Y,
            definition.PortType, definition.PortCategory,
            Parameters: definition.Parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, item.DefaultValue.Clone())).ToArray());
    }

    private static IReadOnlyList<GameIoPort> CreatePorts(GraphSnapshot graph,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> signalValues, IReadOnlyDictionary<Guid, (Guid Node, SignalPosition Kind)> signalPositions)
    {
        var valueNodes = signalValues.Values.Select(node => node.Id).Concat(signalPositions.Values.Select(item => item.Node)).ToHashSet();
        var ports = new List<GameIoPort>();
        var names = new HashSet<string>(StringComparer.Ordinal);
        var ownerMatrices = graph.Nodes.Count(node => node.Kind.Value == "OwnerMatrix");
        if (ownerMatrices > 1)
            throw new InvalidDataException("An effect can contain only one Owner Matrix node.");
        if (ownerMatrices == 1) names.Add("OwnerMatrix");
        var views = graph.Nodes.Where(node => node.Kind == CurrentCameraKind).Select(CameraView).ToArray();
        if (views.Length != views.Distinct(StringComparer.Ordinal).Count())
        {
            throw new InvalidDataException("An effect can contain only one Current Camera node per view.");
        }
        foreach (var node in graph.Nodes.Where(node => IsNode(node.Kind) && !valueNodes.Contains(node.Id)))
        {
            if (node.Kind.Value == "OwnerMatrix")
            {
                ports.Add(new(node.Id, "OwnerMatrix", GameIoPortKind.OwnerMatrix, 16, false));
                continue;
            }
            if (node.Kind == CurrentCameraKind)
            {
                var view = CameraView(node);
                ports.Add(new(node.Id, CameraPropertyName(CurrentCameraProperty, view), GameIoPortKind.InputProperty, 16, false,
                    IsWorld: true));
                ports.Add(new(CameraValidNode(node).Id, CameraPropertyName(CurrentCameraValidProperty, view), GameIoPortKind.InputProperty, 1, false));
                ports.Add(new(CameraAuxNode(node, "projection").Id, CameraPropertyName(CurrentCameraProjectionProperty, view), GameIoPortKind.InputProperty, 4, false));
                ports.Add(new(CameraAuxNode(node, "cut").Id, CameraPropertyName(CurrentCameraCutProperty, view), GameIoPortKind.InputProperty, 1, false));
                continue;
            }
            var definition = GraphNodeDefinition.All.Single(item => item.Kind == node.Kind);
            ValidateNodeParameters(definition, node.Parameters);
            var nameParameter = definition.Parameters.Single(item => item.Id == NameParameterId);
            var name = node.Parameters?.FirstOrDefault(item => item.Id == nameParameter.Id)?.Value
                ?? nameParameter.DefaultValue;
            var text = name.GetString()!;
            ValidateName(text);
            if (GlobalGameIoCard.Read(node) is { } global)
            {
                // Folded before (GlobalGameIoLowering): only Output Signals with a value of their own share an id.
                text = global.PortName;
                for (var number = 2; global.IsOutput && names.Contains(text); number++) text = $"{global.PortName}/{number}";
            }
            PostProcessModules.Check(text, node.Kind == GraphNodeKind.OutputProperty,
                ValueTypeValue(definition, node.Parameters) is { } typed && typed.TryGetInt32(out var typeNumber) ? typeNumber : null);
            if (!names.Add(text))
                throw new InvalidDataException($"Game I/O port name '{text}' must be unique.");
            var kind = SharedKind(node.Kind).Value switch
            {
                "InputProperty" => GameIoPortKind.InputProperty,
                "InputSignal" => GameIoPortKind.InputSignal,
                "OutputProperty" => GameIoPortKind.OutputProperty,
                "OutputSignal" => GameIoPortKind.OutputSignal,
                _ => throw new InvalidDataException("Unknown Game I/O node.")
            };
            var type = kind is GameIoPortKind.InputProperty or GameIoPortKind.OutputProperty
                ? PropertyType(definition, node.Parameters) : "Signal";
            var width = type switch
            {
                "Float" or "Bool" => 1,
                "FloatX2" => 2,
                "FloatX3" => 3,
                "FloatX4" or "Color" => 4,
                "Matrix" => 16,
                _ => 0
            };
            // World Position (#144 stage 5) and the owner's transforms around a discontinuity are absolute.
            var isWorld = kind is GameIoPortKind.InputProperty or GameIoPortKind.OutputProperty &&
                (IsWorldPosition(definition, node.Parameters) ||
                 type == "Matrix" && text is DiscontinuityPreviousProperty or DiscontinuityNextProperty or
                     WorldOriginLowering.PortName);
            ports.Add(new(node.Id, text, kind, width, type == "Color", IsWorld: isWorld, IsBool: type == "Bool"));
            // #196: a signal's value port follows it, with the same name.
            if (signalValues.TryGetValue(node.Id, out var valueNode))
            {
                var valueDefinition = GraphNodeDefinition.All.Single(item => item.Kind == valueNode.Kind);
                var valueType = PropertyType(valueDefinition, valueNode.Parameters);
                var valueWidth = valueType switch
                {
                    "Float" => 1, "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, "Matrix" => 16,
                    _ => throw new InvalidDataException("Unsupported Signal value type.")
                };
                ports.Add(new(valueNode.Id, text,
                    kind == GameIoPortKind.InputSignal ? GameIoPortKind.InputProperty : GameIoPortKind.OutputProperty,
                    valueWidth, valueType == "Color", IsWorld: IsWorldPosition(valueDefinition, valueNode.Parameters),
                    IsSignalValue: true));
            }
            if (signalPositions.TryGetValue(node.Id, out var position))
                ports.Add(new(position.Node, text, GameIoPortKind.OutputProperty, 3, false, IsWorld: true, SignalPosition: position.Kind));
        }
        if (ports.Count > 256)
            throw new InvalidDataException("An effect supports at most 256 Game I/O ports.");
        return ports.AsReadOnly();
    }

    private static string PropertyType(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        var value = ValueTypeValue(definition, nodeParameters)
            ?? throw new InvalidDataException("A Property node is missing its value type.");
        if (!value.TryGetInt32(out var selected))
            throw new InvalidDataException("A Property node has an invalid value type.");
        return selected switch
        {
            0 => "Float",
            1 => "FloatX2",
            2 => "FloatX3",
            3 => "FloatX4",
            4 => "Color",
            5 => "Matrix",
            6 => "Bool",
            // World Position (#144 stage 5): a Float3 in absolute world coordinates at the game boundary.
            7 => "FloatX3",
            _ => throw new InvalidDataException("A Property node has an unsupported value type.")
        };
    }

    /// <summary>#144 stage 5: the property is a World Position (value type 7): a Float3 the runtime keeps relative to
    /// the instance origin, so the game reads and writes absolute world coordinates.</summary>
    public static bool IsWorldPosition(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? nodeParameters)
    {
        var kind = SharedKind(definition.Kind);
        if (kind != GraphNodeKind.InputProperty && kind != GraphNodeKind.OutputProperty) return false;
        return ValueTypeValue(definition, nodeParameters) is { } value && value.TryGetInt32(out var selected) && selected == 7;
    }

    /// <summary>Whether a Game I/O card's value is a World Position: that of a Property, or the value of a Signal.</summary>
    internal static bool HoldsWorldPosition(GraphNodeSnapshot card)
    {
        var definition = GraphNodeDefinition.Find(card.Kind)!;
        return SharedKind(card.Kind).Value is "InputSignal" or "OutputSignal"
            ? SignalValuePropertyIndex(definition, card.Parameters) == GlobalGameIo.WorldPositionType : IsWorldPosition(definition, card.Parameters);
    }

    private static void ValidateLocations(GraphSnapshot graph, bool isRoot)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsNode(node.Kind) && !IsInstanceNode(node.Kind) && !isRoot)
                throw new InvalidDataException($"Game I/O node '{node.Name}' was not brought to the root. Place it in the effect graph, a Graph Group or a Spawnable Group.");
            if (node.ChildGraph is { } child) ValidateLocations(child, false);
        }
    }

    private static void ValidateName(string name)
    {
        int byteCount;
        try { byteCount = StrictUtf8.GetByteCount(name); }
        catch (EncoderFallbackException ex)
        {
            throw new InvalidDataException("A Game I/O port name is not valid UTF-8.", ex);
        }
        if (name.StartsWith("__LFX_POST_PROCESS", StringComparison.Ordinal))
            throw new InvalidDataException("The Game I/O name is reserved for Post Process Screen.");
        if (name.StartsWith("__LFX_CAMERA", StringComparison.Ordinal))
        {
            throw new InvalidDataException("The Game I/O name is reserved for Current Camera.");
        }
        if (name.StartsWith(GlobalGameIoCard.ReservedPrefix, StringComparison.Ordinal))
            throw new InvalidDataException("The Game I/O name is reserved for Global Game I/O.");
        if (string.IsNullOrWhiteSpace(name) || byteCount > 128 || name[0] == ' ' || name[^1] == ' ' ||
            name.Any(char.IsControl))
            throw new InvalidDataException("A Game I/O port name must be 1..128 UTF-8 bytes without control characters or edge spaces.");
    }
}
