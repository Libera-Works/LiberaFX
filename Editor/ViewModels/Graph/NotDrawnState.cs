using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// #391: what a card, a tile and the Inspector say about the project's checked renderers: the node's own answers, and how many nodes
/// inside it are not drawn. The text is made when somebody reads it, so it is always in the current language.
/// </summary>
public sealed record NotDrawnState(RendererJudge Judge, RendererVerdict? Own, NotDrawnInside Inside, bool OpensFile = false)
{
    /// <summary>Null when there is nothing to say.</summary>
    internal static NotDrawnState? Of(RendererJudge judge, GraphNodeKind kind, GraphSnapshot? child, bool opensFile = false) =>
        Create(judge, judge.Of(kind), judge.Inside(kind, child), opensFile);

    internal static NotDrawnState? Create(RendererJudge judge, RendererVerdict? own, NotDrawnInside inside, bool opensFile = false) =>
        inside.Count == 0 && own is not { IsNotDrawn: true } and not { Notes.Count: > 0 } ? null : new(judge, own, inside, opensFile);

    public bool IsNotDrawn => Inside.Count > 0 || Own is { IsNotDrawn: true };

    /// <summary>Where it is not drawn and what happens there; empty when every checked renderer draws it.</summary>
    public string Text => string.Join(Environment.NewLine, Lines());

    /// <summary>The tooltip of the mark: also what a click on the number does.</summary>
    public string MarkTip => Inside.Count == 0 ? Text : Text + Environment.NewLine + Get(OpensFile ? "NotDrawn.OpenFile" : "NotDrawn.Next");

    /// <summary>Limits, and what nobody has checked: for the Inspector, never a reason for grey.</summary>
    public string Notes => string.Join(Environment.NewLine, (Own?.Notes ?? []).Select(answer => answer.Support.Is == EngineFeatureSupport.NotKnown
        ? Get("NotDrawn.NotChecked", Name(answer.Feature), Names(answer.Renderers))
        : Get("NotDrawn.Limited", Names(answer.Renderers), answer.Support.Why is { } why ? Sentence(why) : Name(answer.Feature))));

    private IEnumerable<string> Lines()
    {
        // The node's own reason first.
        foreach (var answer in Own?.NotDrawn ?? [])
        {
            yield return Get("NotDrawn.Own", Names(answer.Renderers));
            yield return Get("EngineThen." + answer.Support.Then);
            if (answer.Support.Why is { } why) yield return Sentence(why);
        }
        if (Inside.Count == 0) yield break;
        yield return Inside.Count == 1 ? Get("NotDrawn.InsideOne", Names(Judge.In(Inside.Missing))) : Get("NotDrawn.Inside", Inside.Count, Names(Judge.In(Inside.Missing)));
        if (!Inside.Stops.IsZero) yield return Get("NotDrawn.InsideStops", Names(Judge.In(Inside.Stops)));
    }

    private static string Get(string key, params object[] values) => LocalizationService.Shared.Get(key, values);
    // "why" is a text key, or in an engine definition of one's own the sentence itself.
    private static string Sentence(string why) => LocalizationService.Shared.GetOrDefault(why, why);
    private static string Name(EngineFeature feature) => LocalizationService.Shared.Get(feature.NameKey);
    private static string Names(IEnumerable<TargetRendererChoice> renderers) => string.Join(Get("NotDrawn.Separator"), renderers.Select(renderer => renderer.Name));
}
