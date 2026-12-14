using LiberaFx.Services.Dependencies;

namespace LiberaFx.ViewModels.Graph;

// #203 §5: the project dependency checks (reads nothing publishes, a tag published only in another category, a near
// miss of a published tag, read loops) on the nodes of this level: the reading node itself, or the owner on this
// level whose graph holds it.
public sealed partial class GraphWorkspaceViewModel
{
    internal IEnumerable<(Guid NodeId, string Message)> DependencyProblems(IReadOnlySet<Guid> levelNodes)
    {
        var self = ProjectFilePath is { } path ? EffectDependencies.EffectVertex(AssetId, path, "").Key : null;
        foreach (var issue in ProjectDependencyService.Shared.Issues)
        {
            if (self is not null && issue.Edge.From != self) continue;
            Guid? target = levelNodes.Contains(issue.Edge.NodeId) ? issue.Edge.NodeId
                : (issue.Edge.Scope ?? []).Where(levelNodes.Contains).Select(id => (Guid?)id).FirstOrDefault();
            if (target is { } id) yield return (id, DependencyText.Describe(issue));
        }
    }
}
