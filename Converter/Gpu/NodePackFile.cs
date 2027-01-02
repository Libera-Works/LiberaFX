using System.Text.Json;
using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Gpu;

/// <summary>An operator of a project's pack: what a graph node of it has, and the formula that makes it (<see cref="NodePackFormula"/>).</summary>
public sealed record NodePackOperator(string Id, GpuOperationDescriptor Descriptor, string Comment, string Graph)
{
    /// <summary>#326: the shader function that computes it, instead of <see cref="Graph"/>.</summary>
    public string? Lsl { get; init; }
    /// <summary>#328: what plays it on the CPU: <see cref="NodePackCpu.Graph"/> (its formula), or the type id of a project's custom node in C++.
    /// Null: only the GPU has it.</summary>
    public string? Cpu { get; init; }
    /// <summary>
    /// #328: the project's nodes that are this operator, by their full name (<c>Namespace.Kind</c>). A formula that names none is the node
    /// <c>&lt;pack&gt;.&lt;id&gt;</c>; a node without a definition file is made from the operator (#411, PackNodes.Load).
    /// </summary>
    public IReadOnlyList<NodePackNode> RenderNodes { get; init; } = [];
    /// <summary>#325: the pack's DLL makes it (<see cref="NodePackFile.Assembly"/>), instead of <see cref="Graph"/>.</summary>
    public bool Handler { get; init; }
    /// <summary>#411: the type a node made from this operator gives; null when none can be made: its C++ version is a node of its own, or no wire carries a value of it.</summary>
    public GpuType? MadeNode => Cpu is null or NodePackCpu.Graph && Descriptor.Inputs.All(input => NodePackCpu.Carries(input.DefaultType)) &&
        GpuOperationRegistry.TryInferType(Descriptor, [.. Descriptor.Inputs.Select(input => input.DefaultType)], out var type) && NodePackCpu.Carries(type) ? type : null;
    internal DslExpression Formula { get; init; } = new DslLiteral(0, GpuType.Float, new(0, 0));
}

/// <summary>A node definition that is one operator. <paramref name="Inputs"/>: its input ports in the operator's order; null when that is their own.</summary>
public sealed record NodePackNode(string Node, IReadOnlyList<string>? Inputs);

/// <summary>#648: a node definition file in the pack's folder <see cref="NodePackFile.NodesFolder"/>, as it was read. PackNodes.Load makes the node of it.</summary>
/// <param name="Name">Its full name, which starts with the pack's id: an effect saves it, so a missing pack can be named.</param>
public sealed record NodePackNodeFile(string File, string Name, Guid TypeId, byte[] Bytes);

/// <summary>
/// #323: the definition file of a project's node pack (docs/design/node-pack-contract.md, section 1). It is read whole or refused
/// whole; the message names the file, the operator and the field.
/// </summary>
public sealed partial record NodePackFile(string Id, string Version, string File, IReadOnlyList<NodePackOperator> Operators)
{
    public string Comment { get; init; } = "";
    /// <summary>#326: the pack's shader files and their hash; null without an operator that has <c>lsl</c>.</summary>
    public IReadOnlyList<NodePackShaderFile> Shaders { get; init; } = [];
    public string? ShaderSource { get; init; }
    /// <summary>#325: the pack's DLL; null without one. Reading a pack never runs it.</summary>
    public NodePackAssembly? Assembly { get; init; }
    /// <summary>#648: the node definition files of the pack.</summary>
    public IReadOnlyList<NodePackNodeFile> Nodes { get; init; } = [];
    public const string FileName = "liberafx-node-pack.json", NodesFolder = "nodes";
    /// <summary>The hash of the pack as it was read, with its shaders, its DLL and its node files.</summary>
    public string ContentHash { get; init; } = "";
    private const int MaximumBytes = 4 * 1024 * 1024;
    private static readonly string[] PackKeys = ["schemaVersion", "id", "version", "comment", "assembly", "operators"];
    private static readonly string[] OperatorKeys = ["id", "displayName", "typePolicy", "inputs", "minInputs", "maxInputs", "comment", "graph", "lsl", "handler", "cpu", "renderNodes"];
    private static readonly string[] NodeKeys = ["node", "inputs"];
    private static readonly string[] InputKeys = ["id", "type", "default", "optional", "min", "max"];

    // The policies that look at the input types alone, with the inputs they need. The others belong to one built-in operator.
    private static readonly Dictionary<TypePolicy, (int Least, int Most)> Policies = new()
    {
        [TypePolicy.ArithmeticBroadcast] = (1, NodePackFormula.MaximumInputs), [TypePolicy.FloatBroadcast] = (1, NodePackFormula.MaximumInputs),
        [TypePolicy.ScalarComparison] = (1, NodePackFormula.MaximumInputs),
        [TypePolicy.FloatUnary] = (1, 1), [TypePolicy.NumericUnary] = (1, 1), [TypePolicy.VectorUnary] = (1, 1),
        [TypePolicy.Length] = (1, 1), [TypePolicy.Compose] = (2, 4), [TypePolicy.Select] = (3, 3), [TypePolicy.Dot] = (2, 2),
        [TypePolicy.Cross] = (2, 2), [TypePolicy.Distance] = (2, 2), [TypePolicy.Remap] = (3, 3)
    };

    [GeneratedRegex("^[a-z][a-z0-9]*(_[a-z0-9]+)*\\.nodes\\.[a-z][a-z0-9]*(_[a-z0-9]+)*$")]
    private static partial Regex IdPattern();
    [GeneratedRegex("^[0-9]+(\\.[0-9]+){0,3}([-+][0-9A-Za-z.+-]+)?$")]
    private static partial Regex VersionPattern();
    [GeneratedRegex("^[A-Za-z_][A-Za-z0-9_]*(\\.[A-Za-z_][A-Za-z0-9_]*)+$")]
    private static partial Regex NodePattern();
    [GeneratedRegex("^[A-Za-z][A-Za-z0-9]*$")]
    private static partial Regex NamePattern();

    public static bool IsVersion(string? version) => version is { Length: <= 64 } && VersionPattern().IsMatch(version);

    /// <summary>
    /// #324: the packs a project does not use (<c>nodePacksOff</c> in project.lfxsettings). A pack in the node folder is used unless it is
    /// listed here, so a new one works at once, and the same files give the same result on every computer and on the command line.
    /// </summary>
    public static void ValidateOff(IReadOnlyList<string>? packs)
    {
        // Not checked against the owner: an entry that fits no pack changes nothing, and must not lock the settings.
        if (packs?.FirstOrDefault(id => id is not { Length: <= 128 } || !IdPattern().IsMatch(id)) is { } bad)
            throw new InvalidDataException($"nodePacksOff: '{bad}' is not a pack id (<owner>.nodes.<area>, lower case).");
        if (packs?.Any(id => id is null) == true) throw new InvalidDataException("nodePacksOff: an entry is empty.");
        if (packs?.GroupBy(id => id, StringComparer.Ordinal).FirstOrDefault(group => group.Count() > 1) is { } twice)
            throw new InvalidDataException($"nodePacksOff: '{twice.Key}' is listed twice.");
    }

    /// <summary>A pack of a project is named <c>&lt;owner&gt;.nodes.&lt;area&gt;</c> after the project's one owner.</summary>
    public static void RequireId(string? id, string? owner, string where)
    {
        if (id is not { Length: <= 128 } || !IdPattern().IsMatch(id))
            throw new InvalidDataException($"{where}: '{id}' is not a pack id (<owner>.nodes.<area>, lower case).");
        var first = id[..id.IndexOf('.')];
        if (first == "libera") throw new InvalidDataException($"{where}: '{id}' starts with 'libera', which is LIBERA FX's own.");
        if (string.IsNullOrEmpty(owner)) throw new InvalidDataException($"{where}: '{id}' needs the project's \"owner\" in the project settings file ('{first}'; command line: --project <project.lfxsettings>).");
        if (first != owner) throw new InvalidDataException($"{where}: '{id}' starts with '{first}', but the project's owner is '{owner}'.");
    }

    /// <summary>Reads a pack. Throws InvalidDataException, or what reading the file throws.</summary>
    public static NodePackFile Read(string path, string? owner)
    {
        if (new FileInfo(path).Length > MaximumBytes) throw new InvalidDataException($"{path}: larger than {MaximumBytes / 1024 / 1024} MB.");
        try
        {
            var bytes = System.IO.File.ReadAllBytes(path);
            using var document = JsonDocument.Parse(bytes, new JsonDocumentOptions { AllowDuplicateProperties = false });
            var pack = Parse(document.RootElement, path, owner);
            return pack with { ContentHash = Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(bytes)) + pack.ShaderSource + pack.Assembly?.Hash +
                string.Concat(pack.Nodes.Select(node => Path.GetFileName(node.File) + Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(node.Bytes)))) };
        }
        catch (JsonException ex) { throw new InvalidDataException($"{path}: {ex.Message}", ex); }
    }

    private static NodePackFile Parse(JsonElement root, string path, string? owner)
    {
        Keys(root, PackKeys, path);
        if (!root.TryGetProperty("schemaVersion", out var schema) || schema.ValueKind != JsonValueKind.Number || !schema.TryGetInt32(out var number) || number != 1)
            throw new InvalidDataException($"{path}: \"schemaVersion\" must be 1.");
        var id = Text(root, "id", path);
        RequireId(id, owner, path);
        var version = Text(root, "version", path);
        if (!IsVersion(version)) throw new InvalidDataException($"{path}: \"version\" '{version}' is not a version (for example 1.2.0).");
        var comment = Text(root, "comment", path, optional: true) ?? "";
        var nodes = NodeFiles(path, id!);
        // A pack may have nodes only.
        var operators = (nodes.Count > 0 && !root.TryGetProperty("operators", out _) ? [] : List(root, "operators", path)).Select(item => Operator(item, path, id!)).ToArray();
        Unique(operators.Select(item => item.Id), "operators", path);
        if (operators.SelectMany(item => item.RenderNodes.Select(node => (node.Node, item.Id))).GroupBy(link => link.Node, StringComparer.OrdinalIgnoreCase)
                .FirstOrDefault(group => group.Count() > 1) is { } shared)
            throw new InvalidDataException($"{path}: the node '{shared.Key}' is in \"renderNodes\" of {string.Join(" and ", shared.Select(link => $"'{link.Id}'"))}; a node is one operator.");
        var pack = operators.ToDictionary(item => item.Id, StringComparer.Ordinal);
        foreach (var item in operators.Where(item => item is { Lsl: null, Handler: false })) NodePackFormula.Check(item, pack, $"{path}, operator '{item.Id}'");
        foreach (var item in operators.Where(item => item.Handler)) NodePackFormula.CheckTypes(item, $"{path}, operator '{item.Id}'");
        var dll = Text(root, "assembly", path, optional: true);
        if (dll is null && operators.FirstOrDefault(item => item.Handler) is { } alone)
            throw new InvalidDataException($"{path}, operator '{alone.Id}': \"handler\" needs the pack's \"assembly\", the name of its DLL.");
        // Nothing would ever call it, and the user would be asked to trust it all the same.
        if (dll is not null && operators.All(item => !item.Handler)) throw new InvalidDataException($"{path}: no operator has \"handler\": true, so \"assembly\" '{dll}' has nothing to do.");
        var assembly = dll is null ? null : NodePackAssembly.Read(path, dll);
        if (operators.All(item => item.Lsl is null)) return new(id!, version!, path, operators) { Comment = comment, Assembly = assembly, Nodes = nodes };
        var shaders = NodePackShader.Read(path);
        NodePackShader.Check(id!, path, operators, shaders);
        return new(id!, version!, path, operators) { Comment = comment, Assembly = assembly, Nodes = nodes, Shaders = shaders, ShaderSource = NodePackShader.Source(shaders) };
    }

    /// <summary>#648: the definitions in the folder "nodes" of the pack, by what tells them apart. What else a file says is read with the other definitions.</summary>
    private static List<NodePackNodeFile> NodeFiles(string path, string pack)
    {
        var (folder, nodes) = (Path.Combine(Path.GetDirectoryName(path)!, NodesFolder), new List<NodePackNodeFile>());
        if (!Directory.Exists(folder)) return nodes;
        foreach (var file in Directory.EnumerateFiles(folder, "*.json").Order(StringComparer.Ordinal))
        {
            var where = $"{file} (node pack '{pack}')";
            if (new FileInfo(file).Length > MaximumBytes) throw new InvalidDataException($"{where}: larger than {MaximumBytes / 1024 / 1024} MB.");
            var bytes = System.IO.File.ReadAllBytes(file);
            try
            {
                using var document = JsonDocument.Parse(bytes.AsMemory(bytes.AsSpan().StartsWith("\uFEFF"u8) ? 3 : 0));
                var root = document.RootElement;
                if (root.ValueKind != JsonValueKind.Object) throw new InvalidDataException($"{where}: an object is needed.");
                if (Text(root, "namespace", where) is var space && space != pack) throw new InvalidDataException($"{where}: \"namespace\" is '{space}'. A node of a pack has the pack's id there.");
                if (!Guid.TryParse(Text(root, "typeId", where), out var type)) throw new InvalidDataException($"{where}: \"typeId\" is not a UUID.");
                // An effect would save the node by this word, and then nothing says which pack is missing.
                if (root.TryGetProperty("call", out _)) throw new InvalidDataException($"{where}: a node of a pack has no \"call\" of its own; its name is its pack and its \"kind\".");
                var made = new NodePackNodeFile(file, $"{pack}.{Text(root, "kind", where)}", type, bytes);
                if (nodes.FirstOrDefault(node => node.TypeId == type || node.Name.Equals(made.Name, StringComparison.OrdinalIgnoreCase)) is { } twin)
                    throw new InvalidDataException($"{where}: {twin.File} has the same {(twin.TypeId == type ? "\"typeId\"" : "\"kind\"")}.");
                nodes.Add(made);
            }
            catch (JsonException error) { throw new InvalidDataException($"{where}: {error.Message}", error); }
        }
        return nodes;
    }

    private static NodePackOperator Operator(JsonElement item, string path, string pack)
    {
        var id = Name(item, "an operator", path);
        var where = $"{path}, operator '{id}'";
        Keys(item, OperatorKeys, where);
        if (NodePackFormula.IsFunction(id)) throw new InvalidDataException($"{where}: the name is a built-in function of the formulas.");
        var policyName = Text(item, "typePolicy", where);
        if (!Enum.TryParse<TypePolicy>(policyName, out var policy) || policy.ToString() != policyName || !Policies.TryGetValue(policy, out var count))
            throw new InvalidDataException($"{where}: \"typePolicy\" '{policyName}' is not one of {string.Join(", ", Policies.Keys)}.");
        var inputs = List(item, "inputs", where).Select(input => Input(input, where)).ToArray();
        Unique(inputs.Select(input => input.Id), "inputs", where);
        int least = Count(item, "minInputs", inputs.Length, where), most = Count(item, "maxInputs", inputs.Length, where);
        if (least > inputs.Length || most != inputs.Length)
            throw new InvalidDataException($"{where}: \"minInputs\" {least} and \"maxInputs\" {most} do not fit {inputs.Length} inputs.");
        if (inputs.Length > NodePackFormula.MaximumInputs) throw new InvalidDataException($"{where}: {inputs.Length} inputs; an operator has at most {NodePackFormula.MaximumInputs}.");
        if (least < count.Least || most > count.Most)
            throw new InvalidDataException($"{where}: {policy} takes {(count.Least == count.Most ? $"{count.Least}" : $"{count.Least} to {count.Most}")} inputs, not {(least == most ? $"{most}" : $"{least} to {most}")}.");
        var comment = Text(item, "comment", where, optional: true) ?? "";
        var lsl = Text(item, "lsl", where, optional: true);
        var handler = item.TryGetProperty("handler", out var made);
        if (handler && made.ValueKind != JsonValueKind.True) throw new InvalidDataException($"{where}: \"handler\" can only be true.");
        string[] ways = [.. new[] { "graph", "lsl", "handler" }.Where(way => item.TryGetProperty(way, out _))];
        if (ways.Length > 1) throw new InvalidDataException($"{where}: \"{ways[0]}\" and \"{ways[1]}\" cannot be used together.");
        var graph = lsl is null && !handler ? Text(item, "graph", where)! : "";
        if (graph.Length > NodePackFormula.MaximumLength) throw new InvalidDataException($"{where}: \"graph\" is longer than {NodePackFormula.MaximumLength} characters.");
        var formula = (DslExpression)new DslLiteral(0, GpuType.Float, new(0, 0));
        try { if (lsl is null && !handler) formula = GpuDsl.ParseFormula(graph); }
        catch (GpuValidationException error) { throw new InvalidDataException(NodePackFormula.Message(where, graph, error.Diagnostics[0]), error); }
        var nodes = item.TryGetProperty("renderNodes", out _) ? List(item, "renderNodes", where).Select(node => Node(node, where)).ToArray() : [];
        var cpu = Text(item, "cpu", where, optional: true);
        NodePackCpu.Require(cpu, lsl is not null ? "is a shader function (\"lsl\")" : handler ? "is made by the pack's DLL (\"handler\")" : null, nodes, where);
        var fullName = $"{pack}/{id}";
        var read = new NodePackOperator(id, new(GpuOperatorNames.Number(fullName), least, most, policy)
        {
            FullName = fullName, DisplayName = Text(item, "displayName", where, optional: true) ?? id, Inputs = inputs,
            Outputs = NodePackFormula.ResultType(policy) is { } result ? [new("result", result)] : []
        }, comment, graph) { Formula = formula, Lsl = lsl, Handler = handler, Cpu = cpu, RenderNodes = nodes };
        if (nodes.Length > 0) return read;
        if (read.MadeNode is not null) return read with { RenderNodes = [new($"{pack}.{id}", null)] };
        return cpu is null ? read : throw new InvalidDataException($"{where}: \"cpu\": \"{NodePackCpu.Graph}\" needs inputs and a result of Float, Float2, Float3 or Float4; the wires of a CPU graph carry nothing else.");
    }

    private static NodePackNode Node(JsonElement item, string where)
    {
        where = $"{where}, \"renderNodes\"";
        var alone = item.ValueKind == JsonValueKind.String;
        if (!alone) Keys(item, NodeKeys, where);
        var name = alone ? item.GetString() : Text(item, "node", where);
        if (name is not { Length: <= 256 } || !NodePattern().IsMatch(name) || name.StartsWith("LiberaFx.", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"{where}: '{name}' is not a node of the project (\"namespace\" and \"kind\" of its definition file, for example Studio.Pulse).");
        if (alone || !item.TryGetProperty("inputs", out _)) return new(name, null);
        var ports = List(item, "inputs", where).Select(port => port.ValueKind == JsonValueKind.String && port.GetString() is { Length: > 0 } id ? id
            : throw new InvalidDataException($"{where}: \"inputs\" of '{name}' are the ids of its input ports.")).ToArray();
        return new(name, ports);
    }

    private static GpuInputDescriptor Input(JsonElement item, string where)
    {
        var id = Name(item, "an input", where);
        if (NodePackFormula.IsReservedInput(id)) throw new InvalidDataException($"{where}: an input cannot be named '{id}'.");
        where = $"{where}, input '{id}'";
        Keys(item, InputKeys, where);
        var typeName = Text(item, "type", where);
        if (!Enum.TryParse<GpuType>(typeName, out var type) || type.ToString() != typeName || type is GpuType.Quaternion or GpuType.Matrix)
            throw new InvalidDataException($"{where}: \"type\" '{typeName}' is not one of Float, Float2, Float3, Float4, Int, UInt, Bool.");
        var width = GpuOperationRegistry.Components(type);
        double? low = Number(item, "min", where), high = Number(item, "max", where);
        double[] values = new double[width];
        if (item.TryGetProperty("default", out var given))
        {
            var parts = given.ValueKind == JsonValueKind.Array ? given.EnumerateArray().ToArray() : [.. Enumerable.Repeat(given, width)];
            if (parts.Length != width || parts.Any(part => part.ValueKind != JsonValueKind.Number || !double.IsFinite(part.GetDouble())))
                throw new InvalidDataException($"{where}: \"default\" needs one number{(width > 1 ? $" or {width}" : "")}.");
            values = [.. parts.Select(part => part.GetDouble())];
        }
        if (values.Any(value => value < low || value > high)) throw new InvalidDataException($"{where}: \"default\" is outside \"min\" and \"max\".");
        var optional = false;
        if (item.TryGetProperty("optional", out var flag))
            optional = flag.ValueKind is JsonValueKind.True or JsonValueKind.False ? flag.GetBoolean()
                : throw new InvalidDataException($"{where}: \"optional\" must be true or false.");
        return new(id, type, Array.AsReadOnly(values), optional, low, high);
    }

    private static void Keys(JsonElement item, string[] known, string where)
    {
        if (item.ValueKind != JsonValueKind.Object) throw new InvalidDataException($"{where}: an object is needed.");
        var unknown = item.EnumerateObject().Select(property => property.Name).Where(name => !known.Contains(name)).ToArray();
        if (unknown.Length > 0) throw new InvalidDataException($"{where}: unknown field \"{string.Join("\", \"", unknown)}\".");
    }

    private static string Name(JsonElement item, string what, string where) =>
        item.ValueKind == JsonValueKind.Object && item.TryGetProperty("id", out var id) && id.ValueKind == JsonValueKind.String &&
        id.GetString() is { Length: <= 64 } name && NamePattern().IsMatch(name) ? name
            : throw new InvalidDataException($"{where}: {what} has no valid \"id\" (letters and digits, starting with a letter).");

    private static string? Text(JsonElement item, string name, string where, bool optional = false)
    {
        if (!item.TryGetProperty(name, out var value)) return optional ? null : throw new InvalidDataException($"{where}: \"{name}\" is missing.");
        return value.ValueKind == JsonValueKind.String && value.GetString() is { Length: > 0 } text ? text
            : throw new InvalidDataException($"{where}: \"{name}\" must be a text.");
    }

    private static JsonElement[] List(JsonElement item, string name, string where) =>
        item.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.Array ? [.. value.EnumerateArray()]
            : throw new InvalidDataException($"{where}: \"{name}\" must be a list.");

    private static int Count(JsonElement item, string name, int otherwise, string where) =>
        !item.TryGetProperty(name, out var value) ? otherwise
            : value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out var count) && count >= 0 ? count
            : throw new InvalidDataException($"{where}: \"{name}\" must be a number of inputs.");

    private static double? Number(JsonElement item, string name, string where) =>
        !item.TryGetProperty(name, out var value) ? null
            : value.ValueKind == JsonValueKind.Number && double.IsFinite(value.GetDouble()) ? value.GetDouble()
            : throw new InvalidDataException($"{where}: \"{name}\" must be a number.");

    private static void Unique(IEnumerable<string> ids, string what, string where)
    {
        if (ids.GroupBy(id => id, StringComparer.Ordinal).FirstOrDefault(group => group.Count() > 1) is { } twice)
            throw new InvalidDataException($"{where}: two {what} have the id '{twice.Key}'.");
    }
}
