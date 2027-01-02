using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #562 (docs/design/cpu-gpu-parity.md §4): what does not run in a Particle card that runs on the GPU. The node is grey with the sentence and
// a mark, the card says the first sentence, and a click goes to the node. Nothing is taken out of the graph.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The sentence of one node, in the language of the editor.</summary>
    internal static string RunsOnMessage(NodeAvailabilityProblem problem, RunsOnReason reason, GraphSnapshot? root = null) =>
        LocalizationService.Shared.Get("RunsOn.DoesNotRun", CodeText.Find(root, problem.Node.Id) is { } line ? LocalizationService.Shared.Get("Code.LineOf", line.Card.Name, line.Place.Line) : problem.Node.Name, Why(reason));

    // What the step that makes the kernels says comes as its English sentence.
    private static string Why(RunsOnReason reason) => reason is { Key: "Kernel", Names: [var said] } ? FormulaMessages.InCode(said) : LocalizationService.Shared.Get(reason.TextKey, [.. reason.Names]);

    /// <summary>#612: the lines of an open text that the GPU cannot calculate. Nothing else in the editor finds them wrong, as on the CPU they are right.</summary>
    internal IReadOnlyList<EffectProblem> CodeProblemsOnGpu(IReadOnlyList<Guid> path)
    {
        if (ReadCode(path) is not { HasMistakes: false } read) return [];
        return [.. _notOnGpu.Where(item => item.Fails && item.Path.Count == path.Count + 1 && item.Path.Take(path.Count).SequenceEqual(path) && read.Places.ContainsKey(item.Path[^1]))
            .Select(item => read.Places[item.Path[^1]] is var place ? new EffectProblem(EffectFile.Main, place.Line, place.Column, LocalizationService.Shared.Get("Code.OnGpu", item.Why), EffectProblemKind.Wrong) : null!)
            .OrderBy(problem => problem.Line).ThenBy(problem => problem.Column)];
    }

    private IReadOnlyList<NotOnGpu> _notOnGpu = [];

    /// <summary>What does not run on the GPU in the whole effect. Only the cards that run there are looked at, and nothing is compiled.</summary>
    private void FindNotOnGpu(GraphSnapshot level)
    {
        if (!RunsOnSetting.Uses(_document._rootSnapshot) && !RunsOnSetting.Uses(level))
        {
            _notOnGpu = [];
            return;
        }
        var root = _document.CreateSnapshot();
        _notOnGpu = [.. RunsOnProblems.All(root).Select(item => new NotOnGpu([.. item.Problem.Path, item.Problem.Node.Id], RunsOnMessage(item.Problem, item.Reason, root), !item.Problem.Plays) { Why = Why(item.Reason) })];
    }

    /// <summary>Whether the sentence of the GPU says this problem already.</summary>
    private bool SaysNotOnGpu(NodeAvailabilityProblem problem) => RunsOnProblems.Reason(problem) is not null ||
        _notOnGpu.Any(item => item.Path.Count == problem.Path.Count + 1 && item.Path[^1] == problem.Node.Id && item.Path.Take(problem.Path.Count).SequenceEqual(problem.Path));

    /// <summary>What the node of the open graph says of the GPU: itself, and what is inside it. Null when all of it runs.</summary>
    private NotOnGpuState? NotOnGpuAt(Guid node)
    {
        if (_notOnGpu.Count == 0) return null;
        var depth = _graphPath.Count;
        var here = _notOnGpu.Where(item => item.Path.Count > depth && item.Path[depth] == node && item.Path.Take(depth).SequenceEqual(_graphPath)).ToArray();
        return here.Length == 0 ? null : new([.. here.Where(item => item.Path.Count == depth + 1)], [.. here.Where(item => item.Path.Count > depth + 1)]);
    }
}

/// <summary>One node that does not run on the GPU. <paramref name="Path"/> ends with the node; <paramref name="Fails"/>: the effect cannot be built with it.</summary>
public sealed record NotOnGpu(IReadOnlyList<Guid> Path, string Message, bool Fails)
{
    /// <summary>The reason alone, for where the node is seen.</summary>
    public string Why { get; init; } = "";
}

/// <summary>What a card says of the GPU: about itself, and about the nodes inside it.</summary>
public sealed record NotOnGpuState(IReadOnlyList<NotOnGpu> Own, IReadOnlyList<NotOnGpu> Inside)
{
    /// <summary>The first sentence, and how many more there are.</summary>
    public string Sentence => (Own.Concat(Inside).ToArray() switch
    {
        [var only] => only.Message,
        var all => all[0].Message + " " + LocalizationService.Shared.Get("RunsOn.AndMore", all.Length - 1)
    });
}
