using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #562 (docs/design/cpu-gpu-parity.md §4): what does not run in a Particle card that runs on the GPU. The node is grey with the sentence and
// a mark, the card says the first sentence, and a click goes to the node. Nothing is taken out of the graph.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The sentence of one node, in the language of the editor.</summary>
    internal static string RunsOnMessage(NodeAvailabilityProblem problem, RunsOnReason reason) =>
        LocalizationService.Shared.Get("RunsOn.DoesNotRun", problem.Node.Name, LocalizationService.Shared.Get(reason.TextKey, [.. reason.Names]));

    private IReadOnlyList<NotOnGpu> _notOnGpu = [];

    /// <summary>What does not run on the GPU in the whole effect. Only the cards that run there are looked at, and nothing is compiled.</summary>
    private void FindNotOnGpu()
    {
        _notOnGpu = !RunsOnSetting.Uses(_document._rootSnapshot) && !RunsOnSetting.Uses(CreateCurrentSnapshot()) ? []
            : [.. RunsOnProblems.All(_document.CreateSnapshot()).Select(item => new NotOnGpu([.. item.Problem.Path, item.Problem.Node.Id], RunsOnMessage(item.Problem, item.Reason), !item.Problem.Plays))];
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
public sealed record NotOnGpu(IReadOnlyList<Guid> Path, string Message, bool Fails);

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
