using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>One old kernel as the nodes of a stage. Each operator becomes the node of the same meaning; a number goes on the pin itself.</summary>
internal sealed class StageGraph(Guid particle, string kernelId, JsonObject kernel, JsonObject program, Func<Guid, JsonObject?> groupCard, HashSet<string> jumps, bool turned)
{
    private const double ColumnWidth = 300, RowHeight = 170;
    private const int EaseWithSpeeds = 31;

    /// <summary>A value of the kernel: a number, or an output pin of a node.</summary>
    private readonly record struct Value(int Width, double[]? Number, JsonObject? Node, string? Pin, bool IsBool = false);

    private readonly Dictionary<string, JsonObject> _operators = kernel["nodes"]!.AsArray().ToDictionary(node => (string)node!["id"]!, node => node!.AsObject(), StringComparer.Ordinal);
    private readonly Dictionary<string, Value> _values = new(StringComparer.Ordinal);
    private readonly Dictionary<string, JsonObject> _shared = new(StringComparer.Ordinal);
    private readonly Dictionary<JsonObject, int> _column = [];
    private readonly Dictionary<int, int> _rows = [];
    private readonly HashSet<string> _open = new(StringComparer.Ordinal);
    private readonly List<JsonObject> _nodes = [];
    private readonly JsonArray _wires = [];
    private readonly HashSet<string> _moved = new(StringComparer.Ordinal);
    private int _made;
    private string? _place;

    private bool IsSpawn => kernelId == "spawn";

    /// <summary>The graph, and the Graph Groups that moved into it.</summary>
    public JsonObject Build()
    {
        var begin = Add("CpuParticleStageEvent", IsSpawn ? "Spawn" : "Update", "Signal", category: "Signal");
        var output = Add("CpuParticleAttributesOutput", IsSpawn ? "Spawn output" : "Update output", "Signal", OwnAttributes(), "Signal");
        Wire(new(1, null, begin, "then"), output, "signal");
        var writes = kernel["writes"]!.AsArray().Select(write => (Attribute: (string)write!["attribute"]!, From: (string)write["value"]!)).ToArray();
        if (writes.GroupBy(write => write.Attribute, StringComparer.Ordinal).FirstOrDefault(group => group.Count() > 1) is { } twice)
            throw new CouldNotConvertException($"the {kernelId} kernel writes '{twice.Key}' twice");
        foreach (var (attribute, from) in writes)
        {
            var value = Of(from);
            if (IsSpawn && attribute == "Position") value = Placed(value);
            var (pin, width) = Pin(attribute);
            if (attribute is "Seed" or "Alive") throw new CouldNotConvertException($"a kernel writes '{attribute}'");
            if (value.Width != width) throw new CouldNotConvertException($"the value of '{attribute}' has {value.Width} numbers, not {width}");
            Wire(value.Number is null ? value : Constant(value.Number), output, pin);
        }
        if (IsSpawn && writes.All(write => write.Attribute != "Position")) 
        {
            var place = Placed(new(3, [0, 0, 0], null, null));
            if (place.Number is null) Wire(place, output, "position");
        }
        foreach (var node in _operators.Values.Where(node => Op(node) == "EmitEvent"))
        {
            var compare = Compare("Emits an event", [KernelNodes.Parameter("operation", 5, KernelNodes.CompareOperation), KernelNodes.Parameter("mode", 1, KernelNodes.CompareMode)]);
            Give(Of(Input(node, 0)), compare, "a", 1, false);
            Wire(Constant([0.5]), compare, "b");
            Wire(new(1, null, compare, "event"), Add("CpuParticleEmitEvent", "Emit Event", "Signal", category: "Signal"), "signal");
        }
        var last = _column.Values.Max() + 1;
        Place(output, last);
        return new() { ["Nodes"] = new JsonArray([.. _nodes]), ["Connections"] = _wires };
    }

    public IReadOnlySet<string> MovedGroups => _moved;

    // What the Spawn step did with the position that the kernel wrote: it added a place of the shape, and then the matrix of the emitter
    // moved the sum when the card had a wire on it. The kernel's own "emitter position" was always 0.
    private Value Placed(Value position)
    {
        var shape = program["flow"]!.AsArray().FirstOrDefault(step => (string?)step!["kind"] == "Spawn")?["spawnShape"]?.AsObject();
        var set = (string?)shape?["pointSet"];
        var kind = (string?)shape?["kind"] ?? "Point";
        if (string.IsNullOrEmpty(set))
        {
            if (kind != "Point") throw new CouldNotConvertException($"particles come from the shape {kind} of the Spawn step");
            return !turned ? position : IsZero(position) ? EmitterPosition() : Moved(position);
        }
        var alone = IsZero(position);
        var emit = Add("EmitFromShape", "Emit from Shape", "FloatX3",
            [KernelNodes.Parameter("pointSet", set), KernelNodes.Parameter("pick", (string?)shape!["picked"] ?? "surface"), KernelNodes.Parameter("followEmitter", turned && alone)]);
        var place = new Value(3, null, emit, "position");
        if (alone) return place;
        place = Node(new("AddVector3", "Add", "FloatX3", ["a", "b"], null), 3, position, place);
        return turned ? Moved(place) : place;
    }

    private Value Moved(Value point)
    {
        var moved = Add("TransformPoint", "To the emitter", "FloatX3");
        Wire(EmitterMatrix(), moved, "matrix");
        Give(point, moved, "point", 3);
        return new(3, null, moved, "value");
    }

    private static bool IsZero(Value value) => value.Number?.All(number => number == 0) == true;

    private static string Op(JsonObject node) { var op = (string)node["op"]!; return op.StartsWith("libera.nodes.gpu/", StringComparison.Ordinal) ? op[17..] : op; }
    private static string Input(JsonObject node, int index) => (string)node["inputs"]![index]!;
    private static double[] Numbers(JsonObject node) => [.. node["value"]!.AsArray().Select(number => number!.GetValue<double>())];
    private string TypeOf(string id) => (string)_operators[id]["type"]!;

    private Value Of(string id)
    {
        if (_values.TryGetValue(id, out var known)) return known;
        if (!_operators.TryGetValue(id, out var node)) throw new CouldNotConvertException($"the {kernelId} kernel reads '{id}', which it does not have");
        if (!_open.Add(id)) throw new CouldNotConvertException($"the {kernelId} kernel goes round in a circle");
        var value = Make(node);
        _open.Remove(id);
        return _values[id] = value;
    }

    private Value Make(JsonObject node)
    {
        string op = Op(node), type = (string)node["type"]!;
        var inputs = node["inputs"]!.AsArray().Select(input => (string)input!).ToArray();
        switch (op)
        {
            case "Constant":
                var width = KernelNodes.Width(type);
                var numbers = Numbers(node);
                return new(width, numbers.Length == width ? numbers : numbers.Length == 1 ? [.. Enumerable.Repeat(numbers[0], width)] : throw new CouldNotConvertException("a constant has too few numbers"), null, null, type == "Bool");
            case "Reroute": return Of(inputs[0]);
            case "ReadAttribute": return Attribute((string)node["attribute"]!);
            case "ReadUniform": return Uniform((string)node["uniform"]!);
            case "Component":
                var whole = Of(inputs[0]);
                var lane = (int)node["componentIndex"]!;
                return Lane(whole, lane);
            case "Random": return Random(inputs);
            case "Add" when inputs.Select(Of).ToArray() is [var one, var two] && one.Width == two.Width && (IsZero(one) || IsZero(two)): return IsZero(one) ? two : one;
            case "LessThan" or "GreaterThan":
                var compare = Compare("Compare", [KernelNodes.Parameter("operation", op == "LessThan" ? 0 : 5, KernelNodes.CompareOperation)]);
                Give(Of(inputs[0]), compare, "a", 1, false);
                Give(Of(inputs[1]), compare, "b", 1, false);
                return new(1, null, compare, "condition", true);
            case "Select":
                var select = Add("Select", "Select", "Float", [KernelNodes.Parameter("inputCount", 2, "int")]);
                Wire(Of(inputs[0]), select, "index");
                Give(Of(inputs[1]), select, "in1", KernelNodes.Width(type), KernelNodes.Width(type) == 1);
                Give(Of(inputs[2]), select, "in0", KernelNodes.Width(type), KernelNodes.Width(type) == 1);
                return new(KernelNodes.Width(type), null, select, "value");
            case "PointSetSample": return Sample(node, inputs);
            case "PointSetRead":
                var from = Of(inputs[0]);
                if ((string?)node["resource"] is { Length: > 0 } named)
                {
                    var column = Add("PointSetReadAttribute", named, "FloatX4", [KernelNodes.Parameter("attribute", named), KernelNodes.Parameter("type", KernelNodes.PortType(KernelNodes.Width(type)))]);
                    Wire(from, column, "location");
                    return new(KernelNodes.Width(type), null, column, "value");
                }
                return new(KernelNodes.Width(type), null, Shared("read " + Key(from), () => { var made = Add("PointSetRead", "Read Point Attributes", "FloatX3"); Wire(from, made, "location"); return made; }),
                    KernelNodes.PointColumns[(int)node["componentIndex"]!]);
            case "WorldField":
                var own = TypeOf(inputs[0]) == "Float3" && (string?)_operators[inputs[0]]["attribute"] == "Position";
                var (pin, lanes) = KernelNodes.Field[(int)node["componentIndex"]!];
                var field = (string)node["resource"]!;
                return new(lanes, null, Shared("field " + field + (own ? "" : " at " + inputs[0]), () =>
                {
                    var read = Add("CpuParticleWorldField", field, "Float", [KernelNodes.Parameter("field", field)]);
                    if (!own) Wire(Of(inputs[0]), read, "position");
                    return read;
                }), pin);
            case "CollideShape": return Collide(node, inputs);
            case "Spring":
                var spring = Shared("spring " + string.Join(' ', inputs), () =>
                {
                    var made = Add("CpuParticleSpring", "Spring", "FloatX3");
                    Give(Of(inputs[0]), made, "position", 3, false); Give(Of(inputs[1]), made, "velocity", 3, false); Give(Of(inputs[2]), made, "target", 3, false);
                    Give(Of(inputs[3]), made, "stiffness", 1); Give(Of(inputs[4]), made, "dampingRatio", 1);
                    return made;
                });
                return new(3, null, spring, "acceleration");
            case "GroupOutput":
                return new(KernelNodes.Width(type), null, Group(_operators[inputs[0]]), (string)node["attribute"]!);
            case "EmitEvent": throw new CouldNotConvertException("a kernel uses the result of Emit Event");
            case "SceneCollide":
                var surface = (string)node["resource"]!;
                var bounced = Shared($"collide {surface} {node["radiusFromSize"]} {string.Join(' ', inputs.Select(Same))}", () => Settings(Add("CollideField", surface, "FloatX3", [KernelNodes.Parameter("field", surface)]), node, inputs));
                return Hit(node, bounced);
            case "PointSetCount":
                var count = Add("PointSetInfo", "Point Set Info", "Float", [KernelNodes.Parameter("pointSet", (string)node["resource"]!)]);
                return new(1, null, count, (int?)node["componentIndex"] is 1 ? "primitiveCount" : "pointCount");
            case "Scalability":
                string[] tiers = ["low", "medium", "high", "ultra", "cinematic"];
                return new(1, null, Add("Scalability", "Scalability", "Float", [.. Numbers(node).Select((number, index) => KernelNodes.Parameter(tiers[index], number))]), "value");
            case "FCurve": return ByLane(KernelNodes.Width(type), inputs, parts => Curve(node, parts[0]));
            case "Ease" or "EaseSpeeds": return ByLane(KernelNodes.Width(type), inputs, parts => Ease(op, parts));
            case "Arrive" or "ArriveProgress" or "ArriveColor": return Arrive(op, inputs);
            case "Mad":
                var product = Node(KernelNodes.Of("Mul", type, inputs.Select(TypeOf).ToArray())!, KernelNodes.Width(type), Of(inputs[0]), Of(inputs[1]));
                return Node(KernelNodes.Of("Add", type, inputs.Select(TypeOf).ToArray())!, KernelNodes.Width(type), product, Of(inputs[2]));
            case "Distance": return Distance(inputs);
            case "Remap":
                var (from2, to2) = (Of(inputs[1]), Of(inputs[2]));
                return ByLane(KernelNodes.Width(type), [inputs[0]], parts =>
                {
                    Value Sum(string kind, Value a, Value b) => Node(KernelNodes.Of(kind, "Float", ["Float", "Float"])!, 1, a, b);
                    var share = Sum("Div", Sum("Sub", parts[0], Lane(from2, 0)), Sum("Sub", Lane(from2, 1), Lane(from2, 0)));
                    return Sum("Add", Lane(to2, 0), Sum("Mul", share, Sum("Sub", Lane(to2, 1), Lane(to2, 0))));
                });
            case "Lerp" when Of(inputs[2]).Width > 1:
            case var _ when KernelNodes.IsByLane(op) && KernelNodes.Width(type) > 1:
                return ByLane(KernelNodes.Width(type), inputs, parts => Node(KernelNodes.Of(op, "Float", [.. inputs.Select(_ => "Float")])!, 1, parts));
        }
        var form = KernelNodes.Of(op, type, [.. inputs.Select(TypeOf)]) ?? throw new CouldNotConvertException(op.Contains('/') ? $"a kernel uses '{op}' of a node pack. Make the particle again and add the card of that operator to its Spawn or Update" : $"a kernel uses the operator {op} with {type}");
        return Node(form, KernelNodes.Width(type), [.. inputs.Select(Of)]);
    }

    /// <summary>What an operator does to each lane of a vector by itself, with a node that takes single numbers. An input of one number goes to every lane.</summary>
    private Value ByLane(int width, string[] inputs, Func<Value[], Value> one)
    {
        var values = inputs.Select(Of).ToArray();
        if (width == 1) return one(values);
        return Node(KernelNodes.Of("Compose", "Float" + width, [])!, width,
            [.. Enumerable.Range(0, width).Select(lane => one([.. values.Select(value => value.Width == 1 ? value : Lane(value, lane))]))]);
    }

    private Value Curve(JsonObject node, Value time)
    {
        var made = Add("FloatFCurve", "Curve", "Float");
        var keys = node["curve"]?["keys"] as JsonArray ?? [new JsonObject { ["time"] = 0, ["value"] = 0 }, new JsonObject { ["time"] = 1, ["value"] = 1 }];
        made["Curve"] = new JsonObject
        {
            ["Keys"] = new JsonArray([.. keys.Select((key, index) => (JsonNode)new JsonObject
            {
                ["Id"] = GraphLevel.NewId(GpuKernelsToNodesStep.StepId, Guid.Parse((string)made["Id"]!), "key" + index).ToString("D"), ["TimeSeconds"] = key!["time"]!.DeepClone(), ["Value"] = key["value"]!.DeepClone(),
                ["InSlope"] = key["inTangent"]?.DeepClone() ?? 0, ["OutSlope"] = key["outTangent"]?.DeepClone() ?? 0,
                ["Interpolation"] = ((int?)key["interpolation"] ?? 0) switch { 1 => "Linear", 2 => "Constant", _ => "Cubic" }
            })])
        };
        Wire(time.Number is { } number ? Constant(number) : time, made, "time");
        return new(1, null, made, null);
    }

    private Value Ease(string op, Value[] parts)
    {
        // The last kind of the Ease card has a speed at each end.
        var kind = op == "EaseSpeeds" ? EaseWithSpeeds : parts[1].Number is [var chosen] ? (int)Math.Round(chosen) : throw new CouldNotConvertException("a kernel works out which Ease it takes");
        var made = Add("Ease", "Ease", "Float", [KernelNodes.Parameter("type", kind, KernelNodes.EaseType)]);
        Give(parts[0], made, "t", 1);
        if (op == "EaseSpeeds") { Give(parts[1], made, "startSpeed", 1); Give(parts[2], made, "endSpeed", 1); }
        return new(1, null, made, "value");
    }

    private Value Arrive(string op, string[] inputs)
    {
        var goals = op == "ArriveProgress" ? 0 : 2;
        if (Of(inputs[^1]).Number is not [var ease]) throw new CouldNotConvertException("a kernel works out which Ease it takes");
        var made = Add("CpuParticleArrive", "Arrive", "FloatX3", [KernelNodes.Parameter("ease", (int)Math.Round(ease), KernelNodes.EaseType)]);
        if (goals > 0)
        {
            Give(Of(inputs[0]), made, op == "Arrive" ? "start" : "startColor", op == "Arrive" ? 3 : 4, false);
            Give(Of(inputs[1]), made, op == "Arrive" ? "target" : "targetColor", op == "Arrive" ? 3 : 4, false);
        }
        Give(Of(inputs[goals]), made, "time", 1, false);
        Give(Of(inputs[goals + 1]), made, "arrivalTime", 1);
        return op switch { "Arrive" => new(3, null, made, "position"), "ArriveColor" => new(4, null, made, "color"), _ => new(1, null, made, "progress") };
    }

    private Value Distance(string[] inputs)
    {
        var values = inputs.Select(Of).ToArray();
        var type = "Float" + (values[0].Width == 1 ? "" : values[0].Width);
        var between = Node(KernelNodes.Of("Sub", type, [type, type])!, values[0].Width, values);
        return Node(KernelNodes.Of(values[0].Width == 1 ? "Abs" : "Length", "Float", [type])!, 1, between);
    }

    private Value Node(KernelNodes.Form form, int width, params Value[] inputs)
    {
        var node = Add(form.Kind, form.Name, form.PortType);
        for (var index = 0; index < inputs.Length; index++)
        {
            var parts = form.Pins[index].Split(':');
            Give(inputs[index], node, parts[0], parts.Length > 1 ? int.Parse(parts[1], System.Globalization.CultureInfo.InvariantCulture) : width);
        }
        return new(width, null, node, form.Out);
    }

    private static string Key(Value value) => $"{(string)value.Node!["Id"]!}.{value.Pin}";

    private Value Attribute(string name)
    {
        if (!IsSpawn || name == "Seed")
        {
            var (pin, width) = Pin(name);
            return new(width, null, StageInput(), pin);
        }
        throw new CouldNotConvertException($"the Spawn kernel reads '{name}' of a particle that is not there yet");
    }

    private JsonObject StageInput() => Shared("input", () => Add("CpuParticleAttributesInput", "Particle attributes", "Float", OwnAttributes()));

    private (string Pin, int Width) Pin(string attribute)
    {
        if (KernelNodes.Attributes.TryGetValue(attribute, out var known)) return known;
        if (attribute == Place()) return ("location", 4);
        var type = Declared(attribute) ?? throw new CouldNotConvertException($"a kernel uses the attribute '{attribute}', which the particle does not have");
        return ("attribute:" + attribute, KernelNodes.Width(type));
    }

    /// <summary>The attribute that holds a place on a Point Set: four numbers in a kernel, and a Location, which every particle can keep, between nodes.</summary>
    private string? Place()
    {
        if (_place is { } known) return known.Length == 0 ? null : known;
        var spots = program["kernels"]!.AsArray().SelectMany(one =>
        {
            var operators = one!["nodes"]!.AsArray().ToDictionary(node => (string)node!["id"]!, node => node!.AsObject(), StringComparer.Ordinal);
            bool Spot(string id) => operators.TryGetValue(id, out var node) && Op(node) switch
            {
                "PointSetSample" => true, "Reroute" => Spot(Input(node, 0)), "Select" => Spot(Input(node, 1)) || Spot(Input(node, 2)), _ => false
            };
            return one["writes"]!.AsArray().Where(write => Spot((string)write!["value"]!)).Select(write => (string)write!["attribute"]!);
        }).Distinct(StringComparer.Ordinal).ToArray();
        if (spots.Length > 1) throw new CouldNotConvertException($"it keeps several places on Point Sets: {string.Join(", ", spots)}");
        _place = spots.FirstOrDefault() ?? "";
        return _place.Length == 0 ? null : _place;
    }

    private string? Declared(string attribute) => (string?)program["attributes"]!.AsArray().FirstOrDefault(item => (string?)item!["id"] == attribute)?["type"];

    // The attributes of the author, as the stage cards of the particle list them.
    private JsonObject[] OwnAttributes()
    {
        var list = new JsonArray();
        foreach (var item in program["attributes"]!.AsArray())
        {
            var (id, type) = ((string)item!["id"]!, (string)item["type"]!);
            if (KernelNodes.Attributes.ContainsKey(id) || id == "Alive" || id == Place() || !Uses(id)) continue;
            if (type is "Int" or "UInt") throw new CouldNotConvertException($"the attribute '{id}' is a whole number");
            list.Add(new JsonObject { ["name"] = id, ["type"] = type == "Bool" ? "Bool" : KernelNodes.PortType(KernelNodes.Width(type)) });
        }
        return list.Count == 0 ? [] : [KernelNodes.Parameter("attributes", list.ToJsonString())];
    }

    /// <summary>The list of the author's attributes, as the card of the particle has it too.</summary>
    public JsonObject[] Attributes => OwnAttributes();

    private bool Uses(string attribute) => program["kernels"]!.AsArray().Any(one => one!["writes"]!.AsArray().Any(write => (string?)write!["attribute"] == attribute)
        || one["nodes"]!.AsArray().Any(node => (string?)node!["attribute"] == attribute));

    private Value Uniform(string name)
    {
        switch (name)
        {
            case "deltaTime": return IsSpawn ? throw new CouldNotConvertException("the Spawn kernel reads Delta Time, which is 0 there now") : new(1, null, StageInput(), "stepDelta");
            case "time": return new(1, null, Shared("time", () => Add("Time", "Time", "Float")), null);
            case "spawnIndex": return new(1, null, Shared("spawnIndex", () => Add("CpuParticleSpawnIndex", "Spawn Index", "Float")), "value");
            case "birthNumber": return new(1, null, Shared("id", () => Add("CpuParticleId", "Particle ID", "Float")), "value");
            case "particleId": // the place in the buffer, which goes round as the births do
                return new(1, null, Shared("slot", () => Node(new("Modulo", "Slot", "Float", ["a", "b"]), 1,
                    Node(new("Subtract", "Births before", "Float", ["a", "b"], null), 1, Uniform("birthNumber"), new(1, [1], null, null)),
                    new(1, [program["capacity"]!.GetValue<double>()], null, null)).Node!), "value");
            case "emitterPosition": return new(3, [0, 0, 0], null, null);
            case "discontinuity" or "discontinuityKind" or "discontinuityDistance": return Jump(name, 1);
            case "discontinuityOffset": return Jump(name, 3);
            case "discontinuityDeltaRow0" or "discontinuityDeltaRow1" or "discontinuityDeltaRow2" or "discontinuityDeltaRow3": return Jump(name, 4);
            default: throw new CouldNotConvertException($"a kernel reads the engine's value '{name}', which has no node yet");
        }
    }

    // A value of the owner's jump is an ordinary input of the card; OwnerJump gives it its wire.
    private Value Jump(string name, int width) => new(width, null, Shared(name, () =>
    {
        jumps.Add(name);
        var made = Add(width switch { 1 => "CpuParticleInputFloat", 3 => "CpuParticleInputVector3", _ => "CpuParticleInputVector4" }, OwnerJump.Name(name), KernelNodes.PortType(width));
        made["Id"] = OwnerJump.Input(particle, kernelId, name).ToString("D");
        return made;
    }), null);

    private Value EmitterPosition() => new(3, null, Shared("emitterPosition", () =>
    {
        var axes = Add("MatrixAxes", "Emitter position", "FloatX3");
        Wire(EmitterMatrix(), axes, "matrix");
        return axes;
    }), "translation");

    private Value EmitterMatrix() => new(1, null, Shared("emitter", () => Add("CpuParticleEmitterInput", "Emitter Input", "Matrix")), "matrix");

    private Value Random(string[] inputs)
    {
        var made = Add("RandomFloat", "Random", "Float");
        // A Sample Index of 0 with a wire on Seed is the operator without a second input.
        string[] pins = ["seed", "sampleIndex", "nodeSeed"];
        for (var index = 0; index < inputs.Length; index++) Give(Of(inputs[index]), made, pins[index], 1);
        if (inputs.Length > 2) throw new CouldNotConvertException("a kernel uses Random with a stream");
        return new(1, null, made, "value");
    }

    private Value Sample(JsonObject node, string[] inputs)
    {
        var domain = (int)node["componentIndex"]!;
        var numbers = Numbers(node);
        List<JsonObject> parameters = [KernelNodes.Parameter("pointSet", (string)node["resource"]!), KernelNodes.Parameter("domain", KernelNodes.PointDomains[domain])];
        if (numbers.Length > 0) parameters.Add(KernelNodes.Parameter(domain == 3 ? "duration" : "stream", numbers[0], domain == 3 ? "float" : "int"));
        var made = Add("PointSetSample", (string)node["resource"]!, "Location", [.. parameters]);
        Give(Of(inputs[0]), made, "index", 1);
        if (inputs.Length > 1) Give(Of(inputs[1]), made, "curve", 1);
        return new(4, null, made, "location");
    }

    private Value Collide(JsonObject node, string[] inputs)
    {
        var numbers = Numbers(node);
        var shape = (int)numbers[0];
        var made = Shared($"collide {shape} {numbers.ElementAtOrDefault(1)} {node["radiusFromSize"]} {string.Join(' ', inputs.Select(Same))}", () =>
        {
            var collide = shape switch
            {
                0 => Add("CollidePlane", "Collide Plane", "FloatX3"),
                1 => Add("CollideSphere", "Collide Sphere", "FloatX3", [KernelNodes.Parameter("inside", numbers[1])]),
                _ => Add("CollideBox", "Collide Box", "FloatX3", [KernelNodes.Parameter("inside", numbers[1])])
            };
            Settings(collide, node, inputs);
            Give(Of(inputs[3]), collide, shape == 0 ? "point" : "center", 3);
            if (shape == 1) Give(Lane(Of(inputs[4]), 0), collide, "sphereRadius", 1);
            else Give(Of(inputs[4]), collide, shape == 0 ? "normal" : "halfSize", 3);
            return collide;
        });
        return Hit(node, made);
    }

    // What the collisions have in common: the particle, and the radius, the bounce and the friction.
    private JsonObject Settings(JsonObject collide, JsonObject node, string[] inputs)
    {
        Give(Of(inputs[0]), collide, "position", 3);
        Give(Of(inputs[1]), collide, "velocity", 3);
        var settings = _operators[inputs[2]];
        string[] pins = ["radius", "bounce", "friction"];
        for (var index = 0; index < 3; index++)
            Give(Op(settings) == "Compose" ? Of(Input(settings, index)) : Lane(Of(inputs[2]), index), collide, pins[index], 1);
        if (node["radiusFromSize"] is JsonValue factor)
        {
            var parameters = collide["Parameters"]!.AsArray();
            parameters.Add(KernelNodes.Parameter("radiusFromSize", true));
            parameters.Add(KernelNodes.Parameter("sizeFactor", factor.GetValue<double>()));
        }
        return collide;
    }

    private static Value Hit(JsonObject node, JsonObject collide) =>
        (int?)node["componentIndex"] switch { 1 => new(3, null, collide, "velocity"), 2 => new(1, null, collide, "hit"), _ => new(3, null, collide, "value") };

    // The text of a kernel makes the same operators again for each result: equal ones are one.
    private string Same(string id)
    {
        var node = _operators[id];
        return $"({Op(node)} {(string?)node["type"]} {node["value"]?.ToJsonString()} {(string?)node["attribute"]} {(string?)node["uniform"]} {node["componentIndex"]} {(string?)node["resource"]} "
            + string.Join(' ', node["inputs"]!.AsArray().Select(input => Same((string)input!))) + ")";
    }

    private Value Lane(Value whole, int lane)
    {
        if (whole.Number is { } parts) return new(1, [parts[lane]], null, null);
        return new(1, null, Shared("break " + Key(whole), () => { var made = Add("BreakVector" + whole.Width, "Break", "FloatX" + whole.Width); Wire(whole, made, "a"); return made; }), KernelNodes.Components[lane]);
    }

    private JsonObject Group(JsonObject card) => Shared("group " + (string)card["id"]!, () =>
    {
        var id = Guid.Parse((string)card["attribute"]!);
        var group = groupCard(id) ?? throw new CouldNotConvertException("a Graph Group of a kernel is missing");
        group = group.DeepClone().AsObject();
        if (!_moved.Add(id.ToString("D"))) group["Id"] = GraphLevel.NewId(GpuKernelsToNodesStep.StepId, id, $"{kernelId}:{(string)card["id"]!}").ToString("D");
        _nodes.Add(group);
        Place(group, 0);
        var pins = card["groupPins"]!.AsArray();
        for (var index = 0; index < pins.Count; index++)
        {
            var value = Of(Input(card, index));
            Wire(value.Number is null ? value : Constant(value.Number), group, (string)pins[index]!);
        }
        return group;
    });

    // ---- nodes and wires

    private JsonObject Shared(string key, Func<JsonObject> make)
    {
        if (_shared.TryGetValue(key, out var known)) return known;
        var made = make();
        _shared[key] = made;
        return made;
    }

    private JsonObject Add(string kind, string name, string portType, IReadOnlyList<JsonObject>? parameters = null, string category = "Parameter")
    {
        var node = KernelNodes.Card(GraphLevel.NewId(GpuKernelsToNodesStep.StepId, particle, $"{kernelId}:{_made++}"), kind, name, portType, category);
        node["Parameters"] = new JsonArray([.. parameters ?? []]);
        _nodes.Add(node);
        Place(node, 0);
        return node;
    }

    // Files name this card by its id.
    private JsonObject Compare(string name, IReadOnlyList<JsonObject> parameters) => Add(KernelNodes.CompareCard, name, "Float", parameters);

    // A number goes on the pin; a number for a wider pin is spread, as the operator did.
    private void Give(Value value, JsonObject node, string pin, int width, bool pinHasNumber = true)
    {
        if (value.Number is { } numbers)
        {
            if (numbers.Length != width) numbers = numbers.Length == 1 ? [.. Enumerable.Repeat(numbers[0], width)] : throw new CouldNotConvertException($"a value has {numbers.Length} numbers, not {width}");
            if (!pinHasNumber) { Wire(Constant(numbers), node, pin); return; }
            node["Parameters"]!.AsArray().Add(KernelNodes.Parameter(pin, width == 1 ? JsonValue.Create(numbers[0]) : List(numbers)));
            return;
        }
        if (value.Width != width)
        {
            if (value.Width != 1) throw new CouldNotConvertException($"a value has {value.Width} numbers, not {width}");
            var spread = Shared($"spread{width} {Key(value)}", () => { var made = Add("ScalarToVector" + width, "To Vector" + width, "FloatX" + width); Wire(value, made, "a"); return made; });
            value = new(width, null, spread, null);
        }
        Wire(value, node, pin);
    }

    private static JsonArray List(double[] numbers) => new([.. numbers.Select(number => (JsonNode?)JsonValue.Create(number))]);

    private Value Constant(double[] numbers) => new(numbers.Length, null, Add(numbers.Length == 1 ? "Float" : "FloatX" + numbers.Length, numbers.Length == 1 ? "Scalar" : "Vector" + numbers.Length,
        KernelNodes.PortType(numbers.Length), [KernelNodes.Parameter("value", numbers.Length == 1 ? JsonValue.Create(numbers[0]) : List(numbers))]), null);

    private void Wire(Value from, JsonObject to, string? pin)
    {
        if (from.Node is null) throw new CouldNotConvertException("a number stands where a wire is needed");
        var (gives, wants) = (IsColor(from.Node, from.Pin), IsColor(to, pin));
        if (gives != wants)
        {
            // A kernel had only four numbers; between nodes a color is a type of its own.
            var (kind, name, type) = wants ? ("Vector4ToColor", "To Color", "Color") : ("ColorToVector4", "To Vector4", "FloatX4");
            var source = from;
            from = new(4, null, Shared(kind + " " + Key(from), () =>
            {
                var made = Add(kind, name, type);
                Join(source, made, "a");
                return made;
            }), null);
        }
        Join(from, to, pin);
    }

    private static bool IsColor(JsonObject node, string? pin) => (string)node["Kind"]! switch
    {
        "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleWorldField" => pin is "color" or "targetColor" or "sourceColor",
        "PointSetRead" => pin == "Color",
        "CpuParticleArrive" => pin is "color" or "startColor" or "targetColor",
        // The pin of a group is named after the card inside that stands for it.
        _ => pin is ['p' or 'i' or 'o', '_', ..] && Guid.TryParse(pin[2..], out var id) && node["ChildGraph"]?["Nodes"] is JsonArray inside &&
            inside.Any(item => Guid.TryParse((string?)item!["Id"], out var one) && one == id && (string?)item["PortType"] == "Color")
    };

    private void Join(Value from, JsonObject to, string? pin)
    {
        _wires.Add(new JsonObject { ["SourceNodeId"] = (string)from.Node!["Id"]!, ["TargetNodeId"] = (string)to["Id"]!, ["TargetPortId"] = pin, ["SourcePortId"] = from.Pin });
        if (_column[to] <= _column[from.Node]) Place(to, _column[from.Node] + 1);
    }

    private void Place(JsonObject node, int column)
    {
        var row = _rows.GetValueOrDefault(column);
        _rows[column] = row + 1;
        _column[node] = column;
        node["X"] = column * ColumnWidth;
        node["Y"] = row * RowHeight;
    }
}
