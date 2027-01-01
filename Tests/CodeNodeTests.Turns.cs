using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.VisualTree;
using LiberaFx.Services.Language;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using static LiberaFx.Tests.FormulaFieldTests;

namespace LiberaFx.Tests;

// #612, section 2.2 of docs/design/code-node.md: sum, average, min and max with their turns, in the open text, in the list of words and on the card.
internal static partial class CodeNodeTests
{
    private static void WordsOfTheTurns() => CodeTurnsTests.Messages();

    private static void Turns() => With(shown =>
    {
        const string text = "Age : input Scalar = 2\n\n// Three waves\nwaves = sum 3 {\n    n = index + 1\n    Age * n\n}\nlargest = max 4 { index * 3 }\n\noutput Height = waves + largest";
        var graph = shown.Graph;
        shown.Open(Wired(shown, text));
        string Values()
        {
            for (var turn = 0; turn < 200 && !(Part<TextBlock>(shown.Code, "CodeValues").Text ?? "").Contains("0: ", StringComparison.Ordinal); turn++) { Thread.Sleep(5); Wait(shown.Window); }
            return Part<TextBlock>(shown.Code, "CodeValues").Text!;
        }
        Require(Values().Split('\n') is [_, "", "", "12.0", "0: 1.00", "0: 2.00", "", "9.00", "", "21.0"], "The values beside the turns: " + string.Join(" | ", Values().Split('\n')));
        Require(shown.Say("CodeOutputs").Contains("21", StringComparison.Ordinal), "The Inspector shows another value: " + shown.Say("CodeOutputs"));
        foreach (var language in new[] { "ja", "en" }) { Speak(language); Wait(shown.Window); Values(); Picture(shown, "turns-" + language); }

        // The list of words: the four words with their brackets, and what counts between them.
        CompletionOffer? Offered(string said)
        {
            var at = said.IndexOf('|', StringComparison.Ordinal);
            return new CodeCompletion(graph, () => graph.CodeAt(graph.GraphPath)).Offer(said.Remove(at, 1), at, true);
        }
        string[] Words(string said) => [.. (Offered(said)?.Entries ?? []).Select(entry => entry.Label)];
        var sum = Offered("z = su|")?.Entries.FirstOrDefault(entry => entry.Label == "sum 8 { … }");
        Require(sum is { Insert: "sum 8 {\n    \n}", CaretBack: 2 }, $"'su' offers {string.Join(", ", Words("z = su|"))}.");
        Require(Words("z = ma|").Contains("max") && Words("z = ma|").Contains("max 8 { … }"), $"'ma' offers {string.Join(", ", Words("z = ma|"))}.");
        foreach (var said in new[] { "z = sum 4 {\n  n = index + 1\n  |\n}", "z = sum 4 {\n  n = index + 1\n  sin(|\n}", "z = sum 4 { n = index; 2 * | }", "z = sum 4 {\n  n = index + 1\n  m = |\n  m\n}" })
            Require(Words(said).Contains("index") && Words(said).Contains("n") && Words(said).Contains("Age") && !Words(said).Contains("sum 8 { … }"), $"'{said}' offers {string.Join(", ", Words(said))}.");
        Require(!Words("z = sum 4 {\n  n = |\n  n\n}").Contains("n"), "A line is offered its own value.");
        Require(!Words("z = sum 4 {\n  n = index\n  n\n} + |").Contains("index") && !Words("z = ind|").Contains("index"), "index is offered outside of the brackets.");
        Require(new CodeCompletion(graph, () => graph.CodeAt(graph.GraphPath)).Hint("z = sum 4 {\n  clamp(1, ", 23) is not null, "A call in the brackets has no hint.");

        // Typed with the list: the caret stands between the brackets.
        var box = shown.Box;
        Put(box, "Age : input Scalar = 2\noutput Height = sum");
        box.CaretIndex = box.Text!.Length;
        Wait(shown.Window);
        shown.Code.Completion.Update(asked: true);
        Require(shown.Code.Completion.Offer?.Entries[0].Label == "sum 8 { … }", $"'sum' offers {shown.Code.Completion.Offer?.Entries[0].Label ?? "nothing"} first.");
        Press(box, Key.Tab);
        Type(box, "index * Age");
        Wait(shown.Window);
        Require(Code(shown) == "Age : input Scalar = 2\noutput Height = sum 8 {\n    index * Age\n}" && !graph.ReadCode(graph.GraphPath)!.HasMistakes, "Typed with the list: " + Code(shown));

        // A mistake stands in its own line.
        foreach (var (language, said) in new[] { ("en", "Line 3: "), ("ja", "3 行目：") })
        {
            Speak(language);
            Put(box, "Age : input Scalar = 2\noutput Height = sum 8 {\n    output x = 3\n    Age\n}");
            Wait(shown.Window);
            var rows = shown.Code.GetVisualDescendants().OfType<TextBlock>().Where(row => row.Name == "CodeMistake").Select(row => row.Text).ToArray();
            Require(rows is [{ } one] && one.StartsWith(said, StringComparison.Ordinal), "The mistake is said as: " + string.Join("; ", rows));
            Picture(shown, "turns-mistake-" + language);
        }
        Speak("en");

        // The card, and the way to cards: one step back gives the text again.
        Put(box, text);
        Wait(shown.Window);
        graph.NavigateToGraph(0);
        Wait(shown.Window);
        Require(Wires(graph) == 2, "The turns take a wire away.");
        graph.SelectNode(Card(graph));
        Wait(shown.Window);
        Picture(shown, "turns-card");
        graph.TurnIntoCards(Card(graph));
        Wait(shown.Window);
        Require(graph.Nodes.All(node => !node.IsCode), "The turns do not become cards.");
        graph.History.Undo();
        Wait(shown.Window);
        Require(Code(shown) == text, "One step back gives another text.");
    });
}
