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
        ("Formula.Mistake.NoLine", Of(@"There is no line '(.+?)'\.(?: For .+)?")),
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

    // #612: what only the text of a Code node can have. Asked first there.
    private static readonly (string Key, Regex Said)[] KnownInCode =
    [
        ("Code.Mistake.Turns.Call", Of(@"There is no call '(.+)'\. 'a \+ b' adds two values, and .*")),
        ("Code.Mistake.Turns.Count", Of(@"How many turns\? Write '(.+)'\.")),
        ("Code.Mistake.Turns.Number", Of(@"The number of turns is a plain number from 1 to (\d+)\.")),
        ("Code.Mistake.Turns.Brackets", Of(@"The turns stand in curly brackets: '(.+)'\.")),
        ("Code.Mistake.Turns.Inside", Of(@"One of these cannot stand inside another yet\.")),
        ("Code.Mistake.Turns.Bool", Of(@"The value of a turn is true or false\..*")),
        ("Code.Mistake.Turns.Type", Of(@"'(.+)' takes numbers, vectors and colours, not (.+)\.")),
        ("Code.Mistake.Turns.Open", Of(@"This '\{' is not closed: .*")),
        ("Code.Mistake.Turns.Empty", Of(@"The curly brackets are empty\..*")),
        ("Code.Mistake.Turns.Pins", Of(@"Inputs and outputs stand outside of the curly brackets\.")),
        ("Code.Mistake.Turns.Nameless", Of(@"Only the last line in the curly brackets has no name: .*")),
        ("Code.Mistake.Turns.Last", Of(@"The last line in the curly brackets is the value of the turn\. Write '(.+)' below it\.")),
        ("Code.Mistake.Turns.IndexName", Of(@"'index' is the number of the turn\. Take another name\.")),
        ("Code.Mistake.Turns.Twice", Of(@"The name '(.+)' stands twice in the curly brackets\.")),
        ("Code.Mistake.Turns.IndexTaken", Of(@"The name 'index' is taken by line (\d+), and .*")),
        ("Code.Mistake.Turns.IndexPart", Of(@"'index' is one number and has no parts\.")),
        ("Code.Mistake.Turns.FixedPart", Of(@"'(.+)' is a fixed value here and has no parts\.")),
        ("Code.Mistake.Turns.IndexOutside", Of(@"'index' counts only in the curly brackets of .*")),
        ("Code.Mistake.Turns.NameOutside", Of(@"'(.+)' stands in the curly brackets of line (\d+) and counts only there\.")),
        ("Code.Mistake.GpuNumber", Of(@"'.+' takes a number (?:or the particle's Seed )?on '(.+)' in a GPU kernel, not a computed value\.")),
        ("Code.Mistake.GpuWhole", Of(@"'.+': '(.+)' must be a whole number from 0 to (\d+)\.")),
        ("Code.Mistake.GpuSeed", Of(@"In a GPU kernel the particle's Seed goes only to the Seed of a Random node\.")),
        ("Code.Mistake.PictureCondition", Of(@"The graph of a picture has no conditions\..*")),
        ("Code.Mistake.PictureNode", Of(@"The graph of a picture has no node '(.+)'\.")),
        ("Code.Mistake.PictureCall", Of(@"There is no call '(.+)'\. In the graph of a picture it is (.+)\.")),
        ("Code.Mistake.PictureBool", Of(@"A picture calculates with numbers\..*")),
        ("Code.Mistake.PictureMix", Of(@"'(.+)' takes a fixed number in a picture, not a calculated one\. .+")),
        ("Code.Mistake.PictureFixed", Of(@"'(.+)' takes a fixed number in a picture, not a calculated one\.")),
        ("Code.Mistake.PicturePart", Of(@"'(.+)' has no part '(.+)'\. The parts of a value are [^.]+\.")),
        ("Code.Mistake.PicturePartOr", Of(@"'(.+)' has no part '(.+)'\. The parts of a value are [^.]+\. It also has: (.+)\.")),
        ("Code.Mistake.Lines", Of(@"A Code node has at most (\d+) lines\.")),
        ("Code.Mistake.Letters", Of(@"A line has at most (\d+) letters\.")),
        ("Code.Mistake.Calculations", Of(@"A Code node has at most (\d+) calculations\.")),
        ("Code.Mistake.NoName", Of(@"The name of the line is empty\.")),
        ("Code.Mistake.Hash", Of(@"The name of a line has no # here\.")),
        ("Code.Mistake.NameTaken", Of(@"The name '(.+)' is taken by line (\d+)\.")),
        ("Code.Mistake.NoNumber", Of(@"'(.+)' has no number: a calculation gives its value\.")),
        ("Code.Mistake.Signals", Of(@"The text of a Code node has no Signals\..*")),
        ("Code.Mistake.Let", Of(@"'let' is not needed\..*")),
        ("Code.Mistake.Capture", Of(@"A Code node has no 'capture'\..*")),
        ("Code.Mistake.NoLineForm", Of(@"This is no line of a Code node: .*")),
        ("Code.Mistake.Curve", Of(@"(?:A curve or a table|A curve) cannot stand in a Code node\..*")),
        ("Code.Mistake.InputValue", Of(@"(?:The value of an input is a plain number, a vector, true or false|An input starts with a fixed value, not with that of another line)\.")),
        ("Code.Mistake.InputType", Of(@"There is no input of the type '(.+)' here\. There are: (.+)\.")),
        ("Code.Mistake.Circle", Of(@"These lines need each other's values: (.+)\. One of them has to begin\.")),
        ("Code.Mistake.Itself", Of(@"A line cannot use its own value\.")),
        ("Code.Mistake.WriteInput", Of(@"An input is written 'name : input Type'\.")),
        ("Code.Mistake.WriteOutput", Of(@"An output is written 'output name = value'\.")),
        ("Code.Mistake.NoGraphInside", Of(@"A node with a graph inside cannot be called in a Code node\..*")),
        ("Code.Mistake.OnlyArranges", Of(@"This card only arranges a graph\..*")),
        ("Code.Mistake.Outside", Of(@"This node belongs to the graph around the Code node\..*")),
        ("Code.Mistake.SignalNode", Of(@"This node works with a Signal, which a Code node does not have\..*")),
        ("Code.Mistake.GivesNothing", Of(@"This node gives no value\.")),
        ("Code.Mistake.Condition", Of(@"The condition before '\?' is true or false, .*")),
        ("Code.Mistake.TwoComparisons", Of(@"Two comparisons are joined by 'and': .*")),
        ("Code.Mistake.ChoiceColon", Of(@"':' is missing between the two values of a choice; .*")),
        ("Code.Mistake.WordSign", Of(@"'(.+)' is written '(.+)' here\.")),
        ("Code.Refused.Closed", Of(@"This line could not be read\.")),
        ("Code.Refused.NoDefinition", Of(@"The definition of this node is missing\.")),
        ("Code.Refused.Data", Of(@"This node has a value that no text can say, .*")),
        ("Code.Refused.Input", Of(@"This input has more to it than .*")),
        ("Code.Refused.Output", Of(@"An output of a Code node needs a value\."))
    ];
    private static readonly Regex Near = new(@"^(.+) Did you mean (.+)\?$", RegexOptions.CultureInvariant);

    private static readonly Regex Turn = new(@"^Turn (\d+): (.+)$", RegexOptions.CultureInvariant | RegexOptions.Singleline);

    /// <summary>A mistake in the text of a Code node, with the name that was probably meant.</summary>
    public static string InCode(string message)
    {
        if (Turn.Match(message) is { Success: true } turn) return LocalizationService.Shared.Get("Code.Mistake.Turn", turn.Groups[1].Value, InCode(turn.Groups[2].Value));
        var near = Near.Match(message);
        if (near.Success) message = near.Groups[1].Value;
        return (Find(KnownInCode, message) ?? Find(Known, message) ?? MessageLocalization.Error(message)) + (near.Success ? LocalizationService.Shared.Get("Formula.Suggest", near.Groups[2].Value) : "");
    }

    private static string? Find((string Key, Regex Said)[] known, string message)
    {
        foreach (var (key, said) in known)
            if (said.Match(message) is { Success: true } match)
                return LocalizationService.Shared.Get(key, [.. match.Groups.Values.Skip(1).Select(group => (object)Said(group.Value))]);
        return null;
    }

    public static string Of(Exception error) => Find(Known, error.Message) ?? MessageLocalization.Error(error.Message);

    /// <summary>The word that nobody knows, when that is the mistake.</summary>
    public static string? Unknown(Exception error) => UnknownWord.Match(error.Message) is { Success: true } match ? match.Groups[1].Value : null;
    private static readonly Regex UnknownWord = new("^There is no (?:line|call) '(.+?)'", RegexOptions.CultureInvariant);

    // The end of the text is said in words.
    private static string Said(string part) => part == "the end of the line" ? LocalizationService.Shared.Get("Formula.End") : part;
}
