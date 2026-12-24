using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Describes new nodes and their connections as one validated, undoable graph edit.
/// </summary>
public sealed record LiberaGraphEditPlan(
    IReadOnlyList<LiberaGraphNodeSpec> Nodes,
    IReadOnlyList<LiberaGraphConnectionSpec> Connections,
    GraphLayoutMode Layout = GraphLayoutMode.Manual,
    IReadOnlyList<LiberaGraphBlockSpec>? Blocks = null,
    IReadOnlyList<LiberaGraphNodeValues>? Changes = null);

/// <summary>New values for a node that the graph has already, by parameter ID (#466).</summary>
public sealed record LiberaGraphNodeValues(Guid NodeId, IReadOnlyDictionary<string, JsonElement> Values);

/// <summary>A part of the graph with one task: a comment frame with a title and a text around its nodes (#358).</summary>
public sealed record LiberaGraphBlockSpec(string Key, string Title, string? Text = null);

public enum GraphLayoutMode { Manual, Flow, Compact }

public sealed record LiberaGraphNodeSpec(
    string Key,
    GraphNodeKind Kind,
    string Name,
    double X,
    double Y,
    IReadOnlyList<NodeParameterSnapshot>? Parameters = null,
    bool IsPolymorphic = false,
    bool IsPositionFixed = false,
    GraphSnapshot? ChildGraph = null,
    string? Block = null,
    Guid? Id = null)
{
    /// <summary>Values that are checked and set like those of the inspector, by parameter ID (#466).</summary>
    public IReadOnlyDictionary<string, JsonElement>? Values { get; init; }
}

/// <summary>Connects two node keys declared in the same graph plan.</summary>
public sealed record LiberaGraphConnectionSpec(
    string SourceKey, string TargetKey, string? TargetPortId = null, string? SourcePortId = null);
