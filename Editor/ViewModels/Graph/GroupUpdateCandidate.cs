using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

/// <param name="HasLocalChanges">The update would lose something of this use, so it is kept: its inside was changed, a group
/// in it is kept, or one of its own values has no place in the new version.</param>
/// <param name="LostValues">The names of those own values.</param>
public sealed record GroupUpdateCandidate(
    Guid NodeId,
    Guid AssetId,
    string Name,
    long CurrentRevision,
    long LatestRevision,
    bool HasLocalChanges,
    string LostValues = "");

public sealed record PreparedGroupUpdates(GraphSnapshot Before, GraphSnapshot After, int Count);
