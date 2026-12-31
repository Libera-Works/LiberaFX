using System.Text.RegularExpressions;
using LiberaFx.Converter.Language;

namespace LiberaFx.Services.Settings;

/// <summary>#621: what is wrong with a formula, in the language of the editor. The compiler says it in English, as it does for a line of an effect.</summary>
internal static class FormulaMessages
{
    // The first one that fits the whole message is it, so the narrow ones stand first.
    private static readonly (string Key, Regex Said)[] Known =
    [
        ("Formula.Mistake.Empty", Of(@"The expression is empty\.")),
        ("Formula.Mistake.TooMuch", Of(@"(.+) is too much here\.")),
        ("Formula.Mistake.Brackets", Of(@"There are too many brackets inside each other\.")),
        ("Formula.Mistake.PinOrder", Of(@"A value without a name of its pin stands before those that have one\.")),
        ("Formula.Mistake.Comma", Of(@"',' or '\)' is missing; here is (.+)\.")),
        ("Formula.Mistake.Sign", Of(@"'(.)' is missing .*; here is (.+)\.")),
        ("Formula.Mistake.Missing", Of(@"(?:A value|A number|.*) is missing; here is (.+)\.")),
        ("Formula.Mistake.NoSignal", Of(@"A Signal input cannot .*")),
        ("Formula.Mistake.NoNumber", Of(@"'(.+)' has no number: a wire or a formula gives its value\.")),
        ("Formula.Mistake.NotHere", Of(@"'(.+)' cannot be used in an expression\.")),
        ("Formula.Mistake.NoValue", Of(@"'(.+)' gives no value\.")),
        ("Formula.Mistake.Taken", Of(@"This pin has a wire already\.")),
        ("Formula.Mistake.Twice", Of(@"'?(.+?)'? has two values\.")),
        ("Formula.Mistake.Itself", Of(@"A line cannot use its own value\.")),
        ("Formula.Mistake.Cycle", Of(@"The wires would make a cycle\.")),
        ("Formula.Mistake.TakesValue", Of(@"This pin takes a value, and '(.+)' gives a Signal\.")),
        ("Formula.Mistake.NoLine", Of(@"There is no line '(.+)'\.")),
        ("Formula.Mistake.NoCall", Of(@"There is no call '(.+?)'\.(?: This node is called (.+)\.)?")),
        ("Formula.Mistake.NoOutput", Of(@"'(.+)' has no output (.+?)\. It has: (.+)\.")),
        ("Formula.Mistake.NoPin", Of(@"This node has no pin (.+?)\. It has: (.+)\.")),
        ("Formula.Mistake.NoPin", Of(@"This node has no (.+?)\. It has: (.+)\.")),
        ("Formula.Mistake.NeedsPin", Of(@"This value needs the name of its pin\. There are: (.+)\.")),
        ("Formula.Mistake.NeedsName", Of(@"A value needs the name of its pin here: 'pin: value'\.")),
        ("Formula.Mistake.OnePin", Of(@"This node has one pin without a name\.")),
        ("Formula.Mistake.Type", Of(@"This pin takes (.+), and '(.+)' gives (.+)\.")),
        ("Formula.Mistake.FieldType", Of(@"This field takes (.+), and the formula gives (.+)\.")),
        ("Formula.Mistake.Literal", Of(@"(\S+) takes (.+), not (.+)\.")),
        ("Formula.Mistake.NoNumberText", Of(@"'(.+)' is no number\.")),
        ("Formula.Mistake.TooLarge", Of(@"The number is too large\.")),
        ("Formula.Mistake.OnlyNumbers", Of(@"Only numbers, vectors, true and false can be a line of their own\.")),
        ("Formula.Mistake.Letter", Of(@"'(.+)' does not belong to the language\.")),
        ("Formula.Mistake.Data", Of(@"Data values \('@'\) cannot be written inside an expression\.")),
        ("Formula.Mistake.NoChoice", Of(@"(\S+) is no choice\.")),
        ("Formula.Mistake.Quote", Of(@"The closing (.) is missing\.")),
        ("Formula.Mistake.Exposed", Of(@"Others set this value from outside of the group, so it takes no formula\.")),
        ("Formula.Mistake.Locked", Of(@"The node or input is locked\."))
    ];

    private static Regex Of(string pattern) => new("^(?:" + pattern + ")$", RegexOptions.CultureInvariant);

    public static string Of(Exception error)
    {
        var message = error.Message;
        foreach (var (key, said) in Known)
            if (said.Match(message) is { Success: true } match)
                return LocalizationService.Shared.Get(key, [.. match.Groups.Values.Skip(1).Select(group => (object)Said(group.Value))]);
        return MessageLocalization.Error(message);
    }

    /// <summary>The word that nobody knows, when that is the mistake.</summary>
    public static string? Unknown(Exception error) => UnknownWord.Match(error.Message) is { Success: true } match ? match.Groups[1].Value : null;
    private static readonly Regex UnknownWord = new("^There is no (?:line|call) '(.+?)'", RegexOptions.CultureInvariant);

    // The end of the text is said in words.
    private static string Said(string part) => part == "the end of the line" ? LocalizationService.Shared.Get("Formula.End") : part;
}
