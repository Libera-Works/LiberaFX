using System.IO;
using System.Text.Json;
using LiberaFx.Converter.Language;

namespace LiberaFx.Models.Graph;

/// <summary>What a node does, as lines of Carina (#648, docs/design/carina-grammar.md). They are not read while the definitions load: the first graph with such a card reads them.</summary>
/// <param name="ResultLine">The line that gets the id of the card, or null.</param>
public sealed record NodeContentText(IReadOnlyList<string> Lines, string? ResultLine);

public sealed partial record GraphNodeDefinition
{
    /// <summary>Null for a node that a program of its own calculates.</summary>
    public NodeContentText? Content { get; init; }

    /// <summary>The pins with the type <c>Any</c>: they are numbers or vectors, as their wires say. An output stands here as <see cref="ContentText.AnyOutput"/>. Only a node with a content has them.</summary>
    public IReadOnlySet<string> AnyPins { get; init; } = new HashSet<string>();

    /// <summary>With the type that the first vector on a wire gives to the <c>Any</c> pins.</summary>
    internal GraphNodeDefinition Widened(string? type)
    {
        if (type is null || !ContentText.Widths.Contains(type)) return this;
        return this with
        {
            InputPorts = InputPorts?.Select(port => AnyPins.Contains(port.Id) ? port with { PortType = type } : port).ToArray(),
            OutputPorts = OutputPorts?.Select(port => AnyPins.Contains(ContentText.AnyOutput(port.Id)) ? port with { PortType = type } : port).ToArray(),
            PortType = OutputPorts is null && AnyPins.Contains(ContentText.AnyOutput("value")) ? type : PortType
        };
    }

    /// <summary>Looks only at the form. What the lines say is read at the first use (<see cref="Converter.Cpu.NodeContent"/>).</summary>
    private static (NodeContentText? Content, IReadOnlySet<string> Any) ReadContent(NodeFile node)
    {
        var any = new HashSet<string>(StringComparer.Ordinal);
        bool IsAny(string? type) => (type ?? node.PortType) == ContentText.Any;
        foreach (var port in node.InputPorts ?? [])
            if (port?.Id is { } id && IsAny(port.PortType)) any.Add(id);
        foreach (var port in node.OutputPorts ?? [])
            if (port?.Id is { } id && IsAny(port.PortType)) any.Add(ContentText.AnyOutput(id));
        if (node.OutputPorts is null && IsAny(null)) any.Add(ContentText.AnyOutput("value"));
        if (node.Content is null)
        {
            if (node.ResultLine is not null) throw new InvalidDataException("\"resultLine\" names a line of \"content\", and there is none.");
            if (any.Count > 0) throw new InvalidDataException("Only a node with a \"content\" has pins of the type Any.");
            return (null, any);
        }
        if (node.Content.Count is 0 or > 256 || node.Content.Any(line => line is null || line.Length > CodeText.MaxLetters))
            throw new InvalidDataException($"\"content\" has 1 to 256 lines of at most {CodeText.MaxLetters} letters.");
        if (node.ResultLine is { } result && (string.IsNullOrWhiteSpace(result) || !node.Content.Any(line => line.TrimStart() is var text && text.StartsWith(result, StringComparison.Ordinal) && text[result.Length..].TrimStart().StartsWith('='))))
            throw new InvalidDataException($"\"resultLine\" names a line of \"content\", and none is called '{node.ResultLine}'.");
        var beside = new (string Word, bool Has)[]
        {
            ("runtime", node.Runtime is not null), ("rendererTarget", node.RendererTarget is not null), ("pixelOperator", node.PixelOperator is not null), ("geometryOperator", node.GeometryOperator is not null),
            ("dynamicPins", node.DynamicPins is not null), ("sink", node.Sink)
        }.FirstOrDefault(item => item.Has).Word;
        if (beside is not null) throw new InvalidDataException($"A node has a \"content\" or a \"{beside}\", not both.");
        if (node.PortCategory != nameof(GraphPortCategory.Parameter) || (node.InputPorts ?? []).Any(port => port?.Category is not (null or nameof(GraphPortCategory.Parameter))) ||
            (node.OutputPorts ?? []).Any(port => port?.Category is not (null or nameof(GraphPortCategory.Parameter))))
            throw new InvalidDataException("A content calculates values. It has no Signals yet.");
        if (node.InputPorts is null) throw new InvalidDataException("A node with a \"content\" writes its \"inputPorts\", also when they are [].");
        if (any.Count > 0 && any.All(pin => node.InputPorts.All(port => port?.Id != pin))) throw new InvalidDataException("An output of the type Any needs an input of that type, which says what it is.");
        // Two names that the text could not tell apart.
        foreach (var same in node.InputPorts.Select(port => port?.Id).Union((node.Parameters ?? []).Where(item => item?.Hidden == false).Select(item => item.Id)).OfType<string>().Where(id => id.Length > 0).GroupBy(ContentText.Name).Where(group => group.Count() > 1)
            .Concat((node.OutputPorts ?? []).Select(port => port?.Id).OfType<string>().Where(id => id.Length > 0).GroupBy(ContentText.Name).Where(group => group.Count() > 1)))
            throw new InvalidDataException($"The content calls both '{same.First()}' and '{same.Last()}' {same.Key}. Give one of them another id.");
        foreach (var port in node.InputPorts.Where(port => port?.PortType == ContentText.Any)) port.PortType = GraphPolymorphism.ScalarTypeName;
        foreach (var port in (node.OutputPorts ?? []).Where(port => port?.PortType == ContentText.Any)) port.PortType = GraphPolymorphism.ScalarTypeName;
        if (node.PortType == ContentText.Any) node.PortType = GraphPolymorphism.ScalarTypeName;
        foreach (var box in (node.Parameters ?? []).Where(item => item?.Id is { } id && any.Contains(id)))
            if (box.Type != "float") throw new InvalidDataException($"The number '{box.Id}' of a pin of the type Any is a \"float\".");
        return (new(node.Content.ToArray(), node.ResultLine), any);
    }

    private static string CopyWarning(string name, Exception ex) => $"{name}.json: {ex.Message} (using built-in definition)";

    /// <summary>What the list of warnings says about this file of a standard node, or null when it is used.</summary>
    internal static string? StandardWarning(string path, string name)
    {
        try
        {
            ReadStandard(path, name);
            return null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException) { return CopyWarning(name, ex); }
    }

    /// <summary>The file of a standard node. It may be changed, but it stays the same node: saved graphs and packages hold its id.</summary>
    private static NodeFile ReadStandard(string path, string name)
    {
        var bytes = File.ReadAllBytes(path);
        using var file = new MemoryStream(bytes);
        var node = ReadFile(file);
        using var stream = BuiltInAssets.Open("Nodes", name);
        using var copy = new MemoryStream();
        stream.CopyTo(copy);
        if (bytes.AsSpan().SequenceEqual(copy.GetBuffer().AsSpan(0, (int)copy.Length))) return node;
        copy.Position = 0;
        var own = ReadFile(copy);
        if ((node.TypeId, node.Namespace, node.Kind) != (own.TypeId, own.Namespace, own.Kind)) throw new InvalidDataException("The file holds another node.");
        // What a standard node does is the same everywhere. A node of a project can do something else.
        return node.ResultLine == own.ResultLine && (node.Content ?? []).SequenceEqual(own.Content ?? []) ? node
            : throw new InvalidDataException("The \"content\" of a standard node cannot be changed. Write a node of the project.");
    }
}
