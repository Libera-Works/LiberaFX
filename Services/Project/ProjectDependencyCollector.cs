using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Project;

/// <summary>#117: builds the dependency list saved with a project and compares a saved list with what is installed.</summary>
public static class ProjectDependencyCollector
{
    public static ProjectDependencies Collect(GraphSnapshot graph, IEnumerable<GraphSnapshot> historyStates,
        ProjectDependencies? previous = null)
    {
        var custom = new Dictionary<string, CustomNodeDependency>(StringComparer.Ordinal);
        var groups = new Dictionary<Guid, long>();
        var core = GraphNodeDefinition.Core.Select(item => item.Kind).ToHashSet();
        void Walk(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (node.GroupAsset is { } group)
                    groups[group.Id] = Math.Max(groups.GetValueOrDefault(group.Id), group.Revision);
                if (!core.Contains(node.Kind) && !custom.ContainsKey(node.Kind.Value))
                {
                    var definition = GraphNodeDefinition.Find(node.Kind);
                    custom[node.Kind.Value] = definition is null || UnknownNodes.IsUnknown(definition)
                        // A node whose definition is missing keeps what an earlier save knew about it.
                        ? previous?.CustomNodes.FirstOrDefault(item => item.Kind == node.Kind.Value)
                          ?? new CustomNodeDependency(Guid.TryParse(node.Kind.Value, out var id) ? id : Guid.Empty, node.Kind.Value, node.Kind.Value)
                        : new CustomNodeDependency(definition.TypeId, definition.QualifiedName, definition.Kind.Value)
                        {
                            RuntimeKind = definition.Runtime?.Kind,
                            RuntimeAbiVersion = definition.Runtime?.AbiVersion,
                            Execution = definition.Runtime?.Execution,
                            DefinitionFile = definition.SourceFile is { } file ? Path.GetFileName(file) : null
                        };
                }
                if (node.ChildGraph is { } child) Walk(child);
            }
        }
        Walk(graph);
        _ = historyStates;
        return new ProjectDependencies
        {
            ToolVersion = AppUpdateService.GetCurrentVersion(),
            ProjectFormatVersion = ProjectDocumentReader.CurrentFormatVersion,
            PackageFormatVersion = SpawnableGroupPackage.FormatVersion,
            CustomNodes = custom.Values.OrderBy(item => item.QualifiedName, StringComparer.Ordinal).ToList(),
            Groups = groups.OrderBy(item => item.Key).Select(item => new GroupDependency(item.Key, item.Value)).ToList(),
            EngineAssets = (graph.ResourceIdentities?.ResourceBindings ?? [])
                .Select(binding => new EngineAssetDependency(binding.Project.Engine, binding.Binding.Value))
                .Distinct().OrderBy(item => item.Engine, StringComparer.Ordinal).ThenBy(item => item.Path, StringComparer.Ordinal)
                .ToList()
        };
    }

    /// <summary>
    /// What a saved list needs that this installation does not have, as readable lines: missing or changed custom
    /// nodes, missing or older groups, and a project saved by a newer format. Empty when everything is here.
    /// </summary>
    public static IReadOnlyList<string> Check(ProjectDependencies? saved, Func<Guid, long?>? groupRevision = null)
    {
        if (saved is null) return [];
        var issues = new List<string>();
        foreach (var node in saved.CustomNodes)
        {
            if (!GraphNodeDefinition.TryFind(node.Kind, out var definition) || UnknownNodes.IsUnknown(definition!))
                issues.Add($"Missing custom node {node.QualifiedName}" +
                           (node.DefinitionFile is { } file ? $" (definition file {file})" : "") + ".");
            else if (node.RuntimeAbiVersion is { } abi && definition!.Runtime?.AbiVersion is { } installed && abi != installed)
                issues.Add($"Custom node {node.QualifiedName} was saved with runtime ABI {abi}; the installed one is {installed}.");
        }
        if (groupRevision is not null)
            foreach (var group in saved.Groups)
            {
                var revision = groupRevision(group.Id);
                if (revision is null) issues.Add($"Missing group asset {group.Id:D} (revision {group.Revision}).");
                else if (revision < group.Revision)
                    issues.Add($"Group asset {group.Id:D} is at revision {revision}; the project used revision {group.Revision}.");
            }
        if (saved.ProjectFormatVersion > ProjectDocumentReader.CurrentFormatVersion)
            issues.Add($"Saved by a newer project format ({saved.ProjectFormatVersion}); this editor reads {ProjectDocumentReader.CurrentFormatVersion}.");
        return issues;
    }
}
