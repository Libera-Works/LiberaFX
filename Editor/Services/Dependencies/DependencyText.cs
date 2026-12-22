using LiberaFx.Models.Dependencies;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Dependencies;

/// <summary>#203: the words for dependency issues and edges (Problems window, the Dependencies window, export, MCP).</summary>
public static class DependencyText
{
    public static string Describe(DependencyIssue issue)
    {
        var text = LocalizationService.Shared;
        return issue.Kind switch
        {
            DependencyIssueKind.DanglingRead => text.Get("Dependencies.Problem.Dangling", issue.Edge.NodeName, issue.Tag, issue.Detail),
            DependencyIssueKind.CategoryMismatch => text.Get("Dependencies.Problem.Category", issue.Edge.NodeName, issue.Tag, issue.Detail),
            DependencyIssueKind.UnregisteredName => text.Get("Dependencies.Problem.Unregistered", issue.Edge.NodeName, issue.Tag),
            DependencyIssueKind.SimilarName => text.Get("Dependencies.Problem.Similar", issue.Edge.NodeName, issue.Tag, issue.Detail),
            _ => text.Get("Dependencies.Problem.Loop", issue.Edge.NodeName, issue.Tag, issue.Detail)
        };
    }

    public static string Kind(DependencyEdge edge) => LocalizationService.Shared.Get(edge.Kind switch
    {
        DependencyEdgeKind.Read => "Dependencies.Edge.Read",
        DependencyEdgeKind.Publish => "Dependencies.Edge.Publish",
        _ => edge.Strength == DependencyStrength.Copy ? "Dependencies.Edge.Copy" : "Dependencies.Edge.Reference"
    });

    public static string Vertex(DependencyVertex? vertex) => vertex is null ? "" : vertex.Kind switch
    {
        DependencyVertexKind.Channel => LocalizationService.Shared.Get("Dependencies.Channel", vertex.Tag,
            DependencyChecks.Category(vertex.Category)),
        DependencyVertexKind.Effect => LocalizationService.Shared.Get("Dependencies.Vertex.Effect", vertex.Name),
        DependencyVertexKind.Group => LocalizationService.Shared.Get("Dependencies.Vertex.Group", vertex.Name),
        DependencyVertexKind.Library => LocalizationService.Shared.Get(vertex.Tag == DependencyKeys.Global
            ? "Dependencies.Vertex.Global" : vertex.Tag == DependencyKeys.SpriteLibrary
            ? "Dependencies.Vertex.SpriteLibrary" : "Dependencies.Vertex.PointsLibrary", vertex.Name),
        _ => LocalizationService.Shared.Get("Dependencies.Vertex.Resource", vertex.Name)
    };
}
