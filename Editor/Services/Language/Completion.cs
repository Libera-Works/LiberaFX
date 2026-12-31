namespace LiberaFx.Services.Language;

/// <summary>#621: one thing that can be typed at the caret. <paramref name="Insert"/> is what stands in the text after it is taken, with the caret <paramref name="CaretBack"/> letters before its end.</summary>
public sealed record CompletionEntry(string Label, string Insert, string Type, string About, string Help, bool Fits = true, int CaretBack = 0);

/// <summary>What can stand in the place of the letters from <paramref name="Start"/> on, the best first.</summary>
public sealed record CompletionOffer(int Start, int Length, IReadOnlyList<CompletionEntry> Entries);

/// <param name="Name">What is written before the colon.</param>
/// <param name="Shown">What the pin of the card is called, for an argument that needs no name.</param>
public sealed record CallArgument(string Name, string Shown, string Type, string? Default);

/// <summary>The call that the caret is in, with the argument that is being typed.</summary>
public sealed record CallHint(string Name, string Help, IReadOnlyList<CallArgument> Arguments, int Current);

/// <summary>What the list of <see cref="Views.Controls.CompletionPopup"/> takes its entries from: a formula now, the text of a kernel or of an effect later.</summary>
public interface ICompletionSource
{
    /// <param name="asked">Somebody pressed Ctrl+Space, so there is a list without a letter too.</param>
    CompletionOffer? Offer(string text, int caret, bool asked);
    CallHint? Hint(string text, int caret);
}
