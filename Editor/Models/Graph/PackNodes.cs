using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #328: a project's node definition that is an operator of a node pack: the pack names it in <c>renderNodes</c>
/// (docs/design/node-pack-contract.md, section 1.2). Says which operator, whether the CPU can play it, and fits its ports to the inputs.
/// </summary>
public static class PackNodes
{
    /// <summary>
    /// The nodes of the packs in use: call it after <see cref="ProjectNodePacks.Use"/> with the definitions that the node folders gave. First those with a file in the pack's
    /// folder (#648). Then those of formulas that no definition file describes, made from the pack's file (#411): a written one wins, and nothing is saved, so the pack's file is the
    /// only place that says what the node has.
    /// </summary>
    public static IReadOnlyList<GraphNodeDefinition> Load(IEnumerable<GraphNodeDefinition> written, out IReadOnlyList<string> warnings)
    {
        var (known, loaded, errors) = (written.ToList(), new List<GraphNodeDefinition>(), new List<string>());
        // Not ProjectNodePacks.Usable: that may run a DLL, and no formula needs one.
        var packs = ProjectNodePacks.Found.Select(item => item.Pack).OfType<NodePackFile>().Where(pack => ProjectNodePacks.IsUsed(pack.Id)).ToArray();
        foreach (var pack in packs)
            foreach (var file in pack.Nodes)
                try { loaded.Add(FromFile(pack.Id, file, packs, known)); known.Add(loaded[^1]); }
                catch (Exception error) when (error is InvalidDataException or JsonException) { errors.Add($"{file.File} (node pack '{pack.Id}'): {error.Message}"); }
        // A file with a mistake has its name too: the formula must not take its place.
        var names = known.Select(item => item.QualifiedName).Concat(packs.SelectMany(pack => pack.Nodes, (_, file) => file.Name)).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var pack in packs)
            foreach (var item in pack.Operators)
                foreach (var node in item.RenderNodes)
                {
                    if (item.MadeNode is not { } result || !names.Add(node.Node)) continue;
                    try { loaded.Add(GraphNodeDefinition.RegisterProject(Make(pack.Id, item, node, result))); }
                    catch (InvalidDataException error) { errors.Add($"{pack.File}, operator '{item.Id}', node '{node.Node}': {error.Message}"); }
                }
        warnings = errors;
        return loaded;
    }

    private static GraphNodeDefinition FromFile(string pack, NodePackNodeFile file, IEnumerable<NodePackFile> packs, IEnumerable<GraphNodeDefinition> known)
    {
        var made = GraphNodeDefinition.ReadProjectFile(new MemoryStream(file.Bytes)) with { NodePack = pack, SourceFile = file.File };
        // The same file twice too: switching the pack off would take the node away for one of them only.
        if (known.FirstOrDefault(item => item.TypeId == made.TypeId || item.QualifiedName.Equals(made.QualifiedName, StringComparison.OrdinalIgnoreCase) ||
                made.Renderer is not null && item.Renderer == made.Renderer) is { } twin)
            throw new InvalidDataException($"The same {(twin.TypeId == made.TypeId ? "\"typeId\"" : twin.Renderer is not null && twin.Renderer == made.Renderer ? "\"renderer\"" : "name")} is in {twin.SourceFile}. Each node needs its own.");
        if (made.Content is not null && packs.Any(item => item.Operators.Any(own => own.RenderNodes.Any(node => node.Node.Equals(made.QualifiedName, StringComparison.OrdinalIgnoreCase)))))
            throw new InvalidDataException("The node has a \"content\", and a formula or another operator of a pack is the same node. Remove one of the two.");
        return GraphNodeDefinition.RegisterProject(made);
    }

    /// <summary>The id of a node made from a pack: of its name alone, so a saved graph finds it on every computer.</summary>
    internal static Guid MadeId(string node) => new(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.PackNode.v1:" + node)).AsSpan(0, 16), true);

    private static GraphNodeDefinition Make(string pack, NodePackOperator item, NodePackNode node, GpuType result)
    {
        static string Port(GpuType type) => type == GpuType.Float ? "Float" : "FloatX" + ParticleAbi.FloatComponentCount(type);
        var inputs = item.Descriptor.Inputs;
        var ports = node.Inputs ?? [.. inputs.Select(input => input.Id)];
        if (ports.Count != inputs.Count || ports.Distinct(StringComparer.Ordinal).Count() != ports.Count || !ports.All(GraphNodeDefinition.IsIdentifier))
            throw new InvalidDataException($"\"inputs\" must give each of the {inputs.Count} inputs of the operator a name of its own (letters, digits and _).");
        var dot = node.Node.LastIndexOf('.');
        var id = MadeId(node.Node);
        return new(new(id.ToString("D")), id, node.Node[..dot], item.Descriptor.DisplayName, Port(result), GraphPortCategory.Parameter, pack)
        {
            TypeName = node.Node[(dot + 1)..], NodePack = pack,
            Places = NodePlaces.DefaultAndGpu, // where the CPU computes, the operator's "cpu" decides (NodeAvailability)
            InputPorts = [.. ports.Zip(inputs, (port, input) => new GraphInputPortDefinition(port, port, Port(input.DefaultType), GraphPortCategory.Parameter))],
            OutputPorts = [new("value", "Value", Port(result), GraphPortCategory.Parameter)],
            Parameters = [.. ports.Zip(inputs, (port, input) => new NodeParameterDefinition(port, port,
                input.DefaultType == GpuType.Float ? "float" : "vector" + ParticleAbi.FloatComponentCount(input.DefaultType),
                input.DefaultType == GpuType.Float ? JsonSerializer.SerializeToElement(input.DefaultValue[0]) : JsonSerializer.SerializeToElement(input.DefaultValue)))]
        };
    }

    /// <summary>Why a node of a pack, made from it or written in a file of its own, does nothing now: its DLL is not allowed, or the pack is switched off or gone since.
    /// Null for every other node.</summary>
    internal static string? Unlinked(GraphNodeDefinition definition) => PackOf(definition) is { } pack && Link(definition) is null
        && !(ProjectNodePacks.IsUsed(pack) && Found(pack) is { } here && here.Nodes.Any(node => node.TypeId == definition.TypeId) && here.Operators.All(item => item.RenderNodes.All(node => node.Node != definition.QualifiedName)))
        ? Found(pack)?.Operators
            .FirstOrDefault(item => item.RenderNodes.Any(node => string.Equals(node.Node, definition.QualifiedName, StringComparison.OrdinalIgnoreCase))) is { } item &&
            !GpuOperatorNames.TryParse(item.Descriptor.FullName, out _, out var problem) ? problem
        : $"it is a node of the node pack '{pack}', which is {(ProjectNodePacks.IsUsed(pack) ? "not in the project's node folder now, or no longer has it" : "switched off in the project settings")}.{Refused(pack)}"
        : null;

    private static NodePackFile? Found(string pack) => ProjectNodePacks.Found.Select(item => item.Pack).FirstOrDefault(item => item?.Id == pack);

    /// <summary>The same where the CPU computes: the C++ version of a node with a file of its own runs without the pack.</summary>
    internal static string? UnlinkedOnCpu(GraphNodeDefinition definition) => definition is { NodePack: null, Runtime: not null } ? null : Unlinked(definition);

    /// <summary>The pack that made the node, or that names it in <c>renderNodes</c>; also one that is switched off or not allowed.</summary>
    public static string? PackOf(GraphNodeDefinition definition) => definition.NodePack ?? (definition.Namespace == "LiberaFx" || UnknownNodes.IsUnknown(definition) ? null
        : ProjectNodePacks.Found.Select(item => item.Pack).FirstOrDefault(pack => pack?.Operators.Any(item =>
            item.RenderNodes.Any(node => string.Equals(node.Node, definition.QualifiedName, StringComparison.OrdinalIgnoreCase))) == true)?.Id);

    /// <summary>A refused file may be the pack that is missed; its own message says what to repair.</summary>
    private static string Refused(string pack) => ProjectNodePacks.Found.Any(item => item.Pack?.Id == pack) ? ""
        : string.Concat(ProjectNodePacks.Found.Where(item => item.Error is not null).Select((item, at) => (at == 0 ? " A pack was refused: " : " ") + item.Error));

    public static PackNodeLink? Link(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } definition ? Link(definition) : null;

    /// <summary>The operator the node is; null for LIBERA FX's nodes and a project's own ones. Reads the packs only for a project's node.</summary>
    public static PackNodeLink? Link(GraphNodeDefinition definition) =>
        definition.Namespace == "LiberaFx" || UnknownNodes.IsUnknown(definition) ? null : ProjectNodePacks.Node(definition.QualifiedName);

    /// <summary>The places where the GPU computes. Everywhere else the CPU does.</summary>
    public static bool IsGpu(NodePlace place) => place is NodePlace.GpuSpawn or NodePlace.GpuUpdate or NodePlace.GpuRender;

    /// <summary>A project's node that runs C++ of the game when it is used at <paramref name="place"/>. The editor does not have that code.</summary>
    public static bool RunsGameCode(GraphNodeDefinition definition, NodePlace place)
    {
        if (definition.Runtime?.Kind != "custom" || definition.Namespace == "LiberaFx" || UnknownNodes.IsUnknown(definition)) return false;
        // On the GPU a pack's node is the operator, not its C++ version. A pack with a mistake has a message of its own.
        try { return Link(definition) is not { } link || !IsGpu(place) && CpuProblem(definition, link) is null; }
        catch (InvalidDataException) { return false; }
    }

    /// <summary>Why the CPU cannot play this node, with what to do about it; null when it can, or when the node is not a pack's.</summary>
    public static string? CpuProblem(GraphNodeDefinition definition)
    {
        try { return Link(definition) is { } link ? CpuProblem(definition, link) : UnlinkedOnCpu(definition); }
        catch (InvalidDataException error) { return error.Message; } // two packs name the node
    }

    internal static string? CpuProblem(GraphNodeDefinition definition, PackNodeLink link)
    {
        var runs = definition.Runtime is not null;
        var file = Path.GetFileName(definition.SourceFile) ?? definition.QualifiedName;
        var pack = link.File;
        var id = definition.TypeId.ToString("D");
        if (link.IsFormulaOnCpu)
            return runs ? $"'{link.Name}' plays its formula on the CPU, but {file} also says that the node is C++ (\"runtime\"). Remove one of the two." : null;
        if (link.Operator.Cpu is { } type)
            return !type.Equals(id, StringComparison.OrdinalIgnoreCase)
                ? $"the C++ version of '{link.Name}' is the node type {type}, not this one ({id}). Give \"cpu\" in {pack} this node's \"typeId\"."
                : runs ? null : $"'{link.Name}' has a C++ version, but {file} has no \"runtime\". Add \"runtime\": {{ \"kind\": \"custom\", \"abiVersion\": 1, \"execution\": \"parameter\" }}.";
        var problem = $"'{link.Name}' is GPU only: its pack gives it no CPU version. Use it in a GPU Particle, or ";
        return problem + (runs ? $"add \"cpu\": \"{id}\" to the operator in {pack}, because {file} says that the node is C++."
            : link.Operator is { Lsl: null, Handler: false } ? $"add \"cpu\": \"graph\" to the operator in {pack} to play its formula on the CPU."
            : $"write a C++ version as a custom node and name its type id in \"cpu\" of the operator in {pack}.");
    }

    /// <summary>The input ports in the operator's order with their types, and the output. Throws when the node does not fit the operator.</summary>
    internal static (IReadOnlyList<(string Port, GpuType Type)> Inputs, (string Port, GpuType Type) Output) Ports(GraphNodeDefinition definition, PackNodeLink link)
    {
        // A definition stays as it was made until the program starts again, like one from a file.
        var from = definition.SourceFile is not null ? Path.GetFileName(definition.SourceFile) : "made from the pack's file as it was before; start the editor again";
        InvalidDataException Wrong(string what) => new($"The node '{definition.QualifiedName}' ({from}) does not fit '{link.Name}' in {link.File}: {what}");
        GpuType Type(string port, string? type) => (type ?? definition.PortType) switch
        {
            "Float" => GpuType.Float, "FloatX2" => GpuType.Float2, "FloatX3" => GpuType.Float3, "FloatX4" => GpuType.Float4,
            var other => throw Wrong($"its port '{port}' is {other}. An operator's node has Float, FloatX2, FloatX3 or FloatX4.")
        };
        var ports = definition.InputPorts ?? [];
        var names = link.Node.Inputs ?? [.. ports.Select(port => port.Id)];
        if (names.Distinct(StringComparer.Ordinal).Count() != names.Count || names.FirstOrDefault(name => ports.All(port => port.Id != name)) is not null)
            throw Wrong($"\"inputs\" must name different ones of its input ports: {string.Join(", ", ports.Select(port => port.Id))}.");
        if (ports.FirstOrDefault(port => !names.Contains(port.Id)) is { } unused) throw Wrong($"its input port '{unused.Id}' is not an input of the operator.");
        var (least, most) = (link.Operator.Descriptor.MinInputs, link.Operator.Descriptor.MaxInputs);
        if (names.Count < least || names.Count > most)
            throw Wrong($"it has {names.Count} input ports, and the operator takes {(least == most ? $"{most}" : $"{least} to {most}")}.");
        var inputs = names.Select(name => (name, Type(name, ports.First(port => port.Id == name).PortType))).ToArray();
        if (definition.OutputPorts is not [{ } single]) throw Wrong("it needs one output port.");
        var output = Type(single.Id, single.PortType);
        var result = link.Result([.. inputs.Select(input => input.Item2)]);
        if (result != output)
            throw Wrong($"with {string.Join(", ", inputs.Select(input => $"{input.name} = {input.Item2}"))} the operator gives {result?.ToString() ?? "nothing"}, and the output port is {output}.");
        return (inputs, (single.Id, output));
    }

    /// <summary>What an input that nothing is wired to reads.</summary>
    internal static double[] Default(GraphNodeSnapshot node, GraphNodeDefinition definition, string port, int width)
    {
        var value = node.Parameters?.FirstOrDefault(parameter => parameter.Id == port)?.Value is { ValueKind: not JsonValueKind.Undefined } own ? own
            : definition.Parameters.FirstOrDefault(parameter => parameter.Id == port)?.DefaultValue;
        double[] numbers = value switch
        {
            { ValueKind: JsonValueKind.Number } one => [.. Enumerable.Repeat(one.GetDouble(), width)],
            { ValueKind: JsonValueKind.Array } many => [.. many.EnumerateArray().Select(item => item.GetDouble())],
            _ => new double[width]
        };
        return numbers.Length == width && numbers.All(double.IsFinite) ? numbers
            : throw new InvalidDataException($"'{node.Name}': '{port}' must be {width} finite number{(width == 1 ? "" : "s")}.");
    }
}
