using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>What the dialog of a Text card asks for (#116).</summary>
public sealed record TextChoice(string Text, string Font, string SecondFont, int Weight, bool Vertical = false, bool Pairs = false);

/// <summary>#116 Text cards: the text and its font change together with the letters that the card holds, in one undo step.</summary>
public sealed partial class GraphWorkspaceViewModel
{
    public static bool IsText(GraphNodeKind kind) => kind.Value == TextPointSource.TextKind;

    /// <summary>A setting that the letters depend on.</summary>
    private static bool IsTextChoice(string parameter) => parameter is TextPointSource.TextParameter or TextPointSource.FontParameter or
        TextPointSource.SecondFontParameter or TextPointSource.WeightParameter or
        TextPointSource.VerticalParameter or TextPointSource.PairsParameter;

    /// <summary>The text, fonts and weight of a card.</summary>
    public static TextChoice TextOf(GraphNodeViewModel node) => TextOf(Card(node));

    private static TextChoice TextOf(GraphNodeSnapshot card) =>
        new(TextPointSource.Choice(card, TextPointSource.TextParameter), TextPointSource.Choice(card, TextPointSource.FontParameter),
            TextPointSource.Choice(card, TextPointSource.SecondFontParameter),
            PointSetTable.EffectiveValue(card, TextPointSource.WeightParameter).TryGetInt32(out var weight) ? weight : 700,
            TextPointSource.IsOn(card, TextPointSource.VerticalParameter), TextPointSource.IsOn(card, TextPointSource.PairsParameter));

    private TextCurves LettersFor(TextChoice choice, TextCurves? before) =>
        TextFonts.Read(choice.Text, choice.Font, choice.SecondFont, choice.Weight, before, ProjectFilePath, choice.Vertical, choice.Pairs);

    /// <summary>The letters that a card holds, or null when it has none that can be read.</summary>
    public static TextCurves? LettersOf(GraphNodeViewModel node) => TextPointSource.Curves(Card(node));

    private static GraphNodeSnapshot Card(GraphNodeViewModel node) =>
        new(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.Definition.PortType, node.Definition.PortCategory, Parameters: node.Parameters);

    /// <summary>A new Text card with its letters.</summary>
    public GraphNodeViewModel AddText(TextChoice choice, double x, double y)
    {
        var letters = LettersFor(choice, null);
        return CreateNodeCore(new(TextPointSource.TextKind), x, y, false, WithLetters([], choice, letters));
    }

    /// <summary>Another text or font for a card. Letters that it already holds from the same font stay as they are.</summary>
    public void SetText(GraphNodeViewModel node, TextChoice choice)
    {
        if (!Nodes.Contains(node) || !IsText(node.BaseDefinition.Kind)) throw new InvalidOperationException("The Text card is not in this graph.");
        if (IsReadOnly || node.IsLocked) throw new InvalidOperationException(LocalizationService.Shared.Get("Text.Locked"));
        var letters = LettersFor(choice, LettersOf(node));
        var before = node.Parameters ?? [];
        var after = WithLetters(before, choice, letters);
        if (TextOf(node) == choice && Convert.ToBase64String(letters.Encode()) == TextPointSource.Choice(Card(node), TextPointSource.CurvesParameter)) return;
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, after, LocalizationService.Shared.Get("Text.History")));
    }

    /// <summary>The text of a card was set like any other parameter: the letters follow in the same step.</summary>
    private List<NodeParameterSnapshot> WithTextLetters(GraphNodeViewModel node, List<NodeParameterSnapshot> parameters)
    {
        var choice = TextOf(Card(node) with { Parameters = parameters });
        return WithLetters(parameters, choice, LettersFor(choice, LettersOf(node)));
    }

    private static List<NodeParameterSnapshot> WithLetters(IReadOnlyList<NodeParameterSnapshot> parameters, TextChoice choice, TextCurves letters)
    {
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        NodeParameterSnapshot[] own =
        [
            Value(TextPointSource.TextParameter, "string", choice.Text), Value(TextPointSource.FontParameter, "string", choice.Font),
            Value(TextPointSource.SecondFontParameter, "string", choice.SecondFont), Value(TextPointSource.WeightParameter, "int", choice.Weight),
            Value(TextPointSource.VerticalParameter, "bool", choice.Vertical), Value(TextPointSource.PairsParameter, "bool", choice.Pairs),
            Value(TextPointSource.CurvesParameter, NodeParameter.BakedDataType, Convert.ToBase64String(letters.Encode()))
        ];
        return [.. parameters.Where(value => own.All(item => item.Id != value.Id)), .. own];
    }
}
