using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// #391: what a card, a tile and the Inspector say about the project's checked renderers: the node's own answers, and how many nodes
/// inside it are not drawn. The text is made when somebody reads it, so it is always in the current language.
/// </summary>
public sealed record NotDrawnState(RendererJudge? Judge, RendererVerdict? Own, NotDrawnInside Inside, bool OpensFile = false, string StillUsed = "")
{
    /// <summary>#562: what does not run on the GPU here, in a Particle card that runs there.</summary>
    public NotOnGpuState? OnGpu { get; init; }

    internal static NotDrawnState? Of(NotDrawnState? drawn, NotOnGpuState? onGpu) =>
        onGpu is null ? drawn : (drawn ?? new(null, null, NotDrawnInside.None)) with { OnGpu = onGpu };

    /// <summary>Null when there is nothing to say.</summary>
    internal static NotDrawnState? Of(RendererJudge judge, GraphNodeSnapshot node, GraphSnapshot level, RendererNeedsScope scope, bool opensFile = false) =>
        judge.Of(node, level, scope) is var own && Create(judge, own, judge.Inside(node, level, scope), opensFile) is { } state
            ? state with { StillUsed = UsersAt(own, node, level) } : null;

    internal static NotDrawnState? Create(RendererJudge judge, RendererVerdict? own, NotDrawnInside inside, bool opensFile = false) =>
        inside.Count == 0 && own is not { IsNotDrawn: true } and not { Notes.Count: > 0 } ? null : new(judge, own, inside, opensFile);

    public bool IsNotDrawn => IsGrey || OnGpu is not null;

    /// <summary>The card is grey. A Particle card with something inside that does not run on the GPU is not: the rest of it runs.</summary>
    public bool IsGrey => Inside.Count > 0 || Own is { IsNotDrawn: true } || OnGpu is { Own.Count: > 0 };

    /// <summary>The number on the mark: the nodes inside that it leads to.</summary>
    public int Count => OnGpu is { Inside.Count: > 0 } ? OnGpu.Inside.Count : Inside.Count;

    /// <summary>Where it is not drawn and what happens there; empty when every checked renderer draws it.</summary>
    public string Text => string.Join(Environment.NewLine, Lines());

    /// <summary>Only where.</summary>
    internal string Summary => Lines().FirstOrDefault() ?? "";

    /// <summary>The tooltip of the mark: also what a click on the number does.</summary>
    public string MarkTip => Count == 0 ? Text : Text + Environment.NewLine + Get(OpensFile ? "NotDrawn.OpenFile" : "NotDrawn.Next");

    /// <summary>Limits, and what nobody has checked: for the Inspector, never a reason for grey.</summary>
    public string Notes => string.Join(Environment.NewLine, (Own?.Notes ?? []).Select(answer => answer.Support.Is == EngineFeatureSupport.NotKnown
        ? Get("NotDrawn.NotChecked", Name(answer.Feature), Names(answer.Renderers))
        : Get("NotDrawn.Limited", Names(answer.Renderers), answer.Support.Why is { } why ? Sentence(why) : Name(answer.Feature))));

    private IEnumerable<string> Lines()
    {
        if (OnGpu is not null) yield return OnGpu.Sentence;
        // The node's own reason first.
        foreach (var answer in Own?.NotDrawn ?? [])
        {
            yield return Get("NotDrawn.Own", Names(answer.Renderers));
            yield return Get("EngineThen." + answer.Support.Then);
            if (answer.Support.Why is { } why) yield return Sentence(why);
        }
        if (StillUsed.Length > 0) yield return StillUsed;
        if (Inside.Count == 0) yield break;
        yield return Inside.Count == 1 ? Get("NotDrawn.InsideOne", Names(Judge!.In(Inside.Missing))) : Get("NotDrawn.Inside", Inside.Count, Names(Judge!.In(Inside.Missing)));
        if (!Inside.Stops.IsZero) yield return Get("NotDrawn.InsideStops", Names(Judge!.In(Inside.Stops)));
    }

    // A node that rows share: switched off in some of them, it is still missing for the others. Which ones, for each level.
    private static string UsersAt(RendererVerdict? own, GraphNodeSnapshot node, GraphSnapshot level) => string.Join(Environment.NewLine,
        (own?.NotDrawn ?? []).SelectMany(answer => answer.Renderers).Select(renderer => renderer.LiberaFeatureLevel).OfType<int>().Distinct().Order()
            .Select(number => (Level: number, Users: FeatureLevelUse.StillUsedBy(node, level, number))).Where(item => item.Users.Count > 0)
            .Select(item => Get("NotDrawn.StillUsed", item.Level, string.Join(Get("NotDrawn.Separator"), item.Users.Select(user => user.Name)))));

    /// <summary>A line of the export and of the log.</summary>
    internal static string Report(RendererReportLine line) =>
        (line.Count == 1 ? Get("NotDrawn.ReportOne", line.Renderer.Name, line.NameList) : Get("NotDrawn.Report", line.Renderer.Name, line.Count, line.NameList)) +
        (line.Stops ? " " + Get("EngineThen.effectDoesNotStart") : "");

    private static string Get(string key, params object[] values) => LocalizationService.Shared.Get(key, values);
    // "why" is a text key, or in an engine definition of one's own the sentence itself.
    private static string Sentence(string why) => LocalizationService.Shared.GetOrDefault(why, why);
    private static string Name(EngineFeature feature) => LocalizationService.Shared.Get(feature.NameKey);
    private static string Names(IEnumerable<TargetRendererChoice> renderers) => string.Join(Get("NotDrawn.Separator"), renderers.Select(renderer => renderer.Name));
}
