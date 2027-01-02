using LiberaFx.Converter.Language;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>
/// How large a card is in the graph view, from its definition and its wires, for a layout made without the view (#358).
/// It follows GraphNodeViewModel.RenderedWidth and the rows of GraphNodeView; GraphFlowLayoutTests compares it with real cards.
/// What a card shows besides its pins and fields, such as buttons, a hint or long names, stands in its definition: "size", the least
/// width and the extra height (#648). A node of a picture or of a model shows a picture, so it needs no word for that.
/// </summary>
internal static class CardSize
{
    private const double Header = 84, Row = 24, Field = InputSize.Height + 4, Advanced = 18, Picture = 84, ModelPicture = 108;
    internal const double CodeWidth = 300;

    internal readonly record struct Card(double Width, double Height, IReadOnlyDictionary<string, double> Inputs, IReadOnlyDictionary<string, double> Outputs)
    {
        public double Input(string? id) => Inputs.GetValueOrDefault(id ?? "", 58);
        public double Output(string? id) => Outputs.GetValueOrDefault(id ?? "", 58);
    }

    /// <param name="pictures">The height of the row with the pictures of what the card refers to (#363), 0 when it is folded; null without one.</param>
    public static Card Of(GraphNodeSnapshot node, IReadOnlySet<string> wiredInputs, IReadOnlySet<string> wiredOutputs, double? pictures = null)
    {
        if (GraphNodeDefinition.Find(node.Kind) is not { } found) return new(300, 200, new Dictionary<string, double>(), new Dictionary<string, double>());
        var definition = GroupBoundarySchema.Effective(SpawnableGroupSchema.Effective(
            DynamicPinSchema.Effective(SequenceSchema.Effective(GameIoSchema.Effective(
                RenderNodeSchema.Effective(found, node.Parameters), node.Parameters), node.Parameters), node.Parameters), node.ChildGraph), node.ChildGraph);
        var inputs = (definition.InputPorts ?? []).Where(port => wiredInputs.Contains(port.Id) || Enabled(port) &&
            !port.Hidden && !port.Advanced && !definition.IsAdvancedInput(port.Id) && (port.After is not { } before || wiredInputs.Contains(before))).ToArray();
        var outputs = (definition.OutputPorts ?? []).Where(port => !port.Advanced || wiredOutputs.Contains(port.Id)).ToArray();
        var parameters = definition.Parameters.Where(parameter => !parameter.Hidden && !SharedPointCard.HasNoField(definition.Kind, parameter.Id)).ToArray();
        var constant = ConstantFormula.Is(node.Kind);
        var advanced = parameters.Any(parameter => parameter.Advanced) || (definition.InputPorts ?? []).Any(port => definition.IsAdvancedInput(port.Id)) ||
            (definition.OutputPorts ?? []).Any(port => port.Advanced);

        var top = 58 + (advanced ? Advanced : 0) + (GlobalGameIoCard.IsGlobal(node) ? Row : 0);
        var inputPins = new Dictionary<string, double>();
        var y = top;
        var field = 0d;
        var fields = false;
        string? heading = null;
        foreach (var port in inputs)
        {
            if (port.HasGroupHeader) y += Row;
            // The pins of a group have the names the user gives: "Ring: bend" stands below a line "Ring", which following pins share.
            if (node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup)
            {
                var (prefix, _) = port.SplitName();
                if (prefix is not null && prefix != heading) y += Row;
                heading = prefix;
            }
            inputPins[port.Id] = y;
            y += Row;
            if (GroupBoundarySchema.IsInput(node.Kind) || parameters.FirstOrDefault(parameter => parameter.Id == port.Id) is not { } parameter) continue;
            fields = true;
            if (wiredInputs.Contains(port.Id)) continue;
            y += Field;
            field = Math.Max(field, parameter.Type switch { "vector4" or "color" => 360, "vector3" => 280, "vector2" => 210, _ => 0 });
        }
        foreach (var parameter in parameters.Where(parameter => !parameter.Advanced))
            field = Math.Max(field, parameter.Type switch { "vector4" => 340, "vector3" => 260, "vector2" => 190, _ => 0 });
        var outputPins = new Dictionary<string, double>();
        for (var i = 0; i < outputs.Length; i++) outputPins[outputs[i].Id] = top + i * Row;
        var (minWidth, extra) = found.Roles.Size ?? (0, found.PixelOperator is not null ? Picture : found.GeometryOperator is not null ? ModelPicture : 0);
        // A CPU particle is that wide and high because of its pins for a Material or a Model: each has the name of its renderer in a line above it.
        // One that only draws lights, or nothing, has no such pin.
        if (node.Kind.Value == "CpuParticle" && node.ChildGraph?.Nodes.Any(item => CpuParticleSchema.IsRendererInput(item.Kind)) != true) (minWidth, extra) = (0, 0);
        if (node.Kind.Value == "CpuParticle" && outputs.Length > 0) minWidth = 620; // the pins of its outputs get as much room as its long inputs
        // A Code node has the first lines of its text in the place of the line of a group (#612).
        if (node.ChildGraph?.Code is { } code) (minWidth, extra) = (CodeWidth, CodeText.OnCard(code) is var (first, more) ? (first.Count + Math.Min(more, 1)) * 15 + 9 : 0);
        // The rows of a particle's renderers are a little taller, those of its numbers are not: seen from the third one on.
        extra += 10 * Math.Max(0, inputs.Count(port => port.Id.StartsWith("cpu:", StringComparison.Ordinal) && !(port.PortType ?? "").StartsWith("Float", StringComparison.Ordinal)) - 2);
        // An image node with a name of its own shows its kind below it (20), and may have the mark that says how often it runs (16).
        if (found.PixelOperator is not null && node.Name != definition.Name) extra += 36;
        var height = Math.Max(y, top + Math.Max(1, outputs.Length) * Row) + Header - 58 + (constant ? 50 : 0) + extra + (pictures ?? 0);

        // A pin that a setting switches off is not on the card, unless it has a wire.
        bool Enabled(GraphInputPortDefinition port) => port.EnabledWhen is not { } condition ||
            condition.IsMet(node.Parameters?.FirstOrDefault(value => value.Id == condition.Parameter)?.Value ?? definition.Parameters.First(parameter => parameter.Id == condition.Parameter).DefaultValue);
        static double Names(IEnumerable<string> names) => names.Select(name => name.Length * 7.5 + 32).DefaultIfEmpty(0).Max();
        var left = definition.InputPorts is null ? 77 : Names(inputs.Select(port => Label(node, port)));
        var right = definition.OutputPorts is null ? 77 : Names(outputs.Select(port => port.Name));
        var needed = left > 0 && right > 0 ? Math.Max(left, right) * 2 + 28 : left + right + 28;
        if (field > 0 && right > 0) field += right + 20;
        var header = 16 + Math.Clamp(node.Name.Length * 7.8 + 12, 64, 180) + 58 + 56 + (parameters.Length > 0 && !constant ? 30 : 0) + (advanced ? 76 : 0) + (pictures is null ? 0 : CardPictures.PictureRow.Button);
        if (node.ChildGraph is null) header -= 58 + 56;
        var width = Math.Clamp(Math.Ceiling(Math.Max(needed, field)), Math.Max(!constant && fields ? 280 : 240, Math.Max(minWidth, Math.Max(field, header))), 620);
        return new(width, height, inputPins, outputPins);
    }

    // The pin of an exposed value shows the value's label, with its spaces ("Direction U"), not the id that the pin is made with. English in
    // every language: a layout must not depend on the language of the editor that makes it.
    private static string Label(GraphNodeSnapshot node, GraphInputPortDefinition port)
    {
        if (!ProceduralGraph.IsOwner(node.Kind) || !ProceduralResourceSchema.TryParseScalarPort(port.Id, out var stage, out _)) return port.Name;
        return node.ChildGraph?.Nodes.FirstOrDefault(item => item.Id == stage) is { } image && ProceduralPixelGraph.Operator(image.Kind) is { } kind
            ? ProceduralResourceSchema.PixelLabelName(kind, port.Name)
            : string.Concat(port.Name.Select((letter, index) => index > 0 && char.IsUpper(letter) && char.IsLower(port.Name[index - 1]) ? " " + letter : letter.ToString()));
    }
}
