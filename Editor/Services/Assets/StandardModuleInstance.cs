using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>
/// A placed standard module (#170): the group node to add to a stage graph, with its settings as Group instance
/// values, and the pin ids of its inputs and outputs by name.
/// </summary>
public sealed record StandardModuleInstance(GraphNodeSnapshot Node, GroupAsset Asset)
{
    public string In(string name) => GroupBoundarySchema.InputPortId(Node.ChildGraph!.Nodes.Single(node =>
        GroupBoundarySchema.IsInput(node.Kind) && node.Name == name).Id);

    public string Out(string name) => GroupBoundarySchema.OutputPortId(Node.ChildGraph!.Nodes.Single(node =>
        GroupBoundarySchema.IsOutput(node.Kind) && node.Name == name).Id);

    /// <summary>
    /// Places a standard module. Settings name exposed items (a module's setting inputs and curves); a curve takes
    /// (time, value) keys. Inner node ids derive from the instance id, so the same module can be placed many times.
    /// </summary>
    public static StandardModuleInstance Create(Guid moduleId, Guid instanceId, string? name, double x, double y,
        params (string Setting, object Value)[] settings) =>
        Create(new StandardGroupAssetLibrary().Load(moduleId), instanceId, name, x, y, settings);

    /// <summary>The same for any asset.</summary>
    public static StandardModuleInstance Create(GroupAsset asset, Guid instanceId, string? name, double x, double y, params (string Setting, object Value)[] settings)
    {
        var ids = asset.Graph.Nodes.ToDictionary(node => node.Id, node => new Guid(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"{instanceId:N}.{node.Id:N}")).AsSpan(0, 16), true));
        var child = asset.Graph with
        {
            Nodes = asset.Graph.Nodes.Select(node => node with { Id = ids[node.Id] }).ToArray(),
            Connections = asset.Graph.Connections.Select(edge => edge with
            {
                SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId]
            }).ToArray(),
            ExposedItems = GroupExposedItems.Remap(asset.Graph.ExposedItems, ids)
        };
        var values = settings.Select(setting =>
        {
            var item = child.ExposedItems?.SingleOrDefault(candidate => candidate.Name == setting.Setting)
                ?? throw new ArgumentException($"Module '{asset.Name}' has no setting '{setting.Setting}'.", nameof(settings));
            var component = setting.Value is (double Time, double Value)[] keys
                ? new GroupInstanceComponent(Curve: new FCurveSnapshot(keys.Select((key, index) => new FCurveKey(
                    new Guid(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(
                        $"{instanceId:N}.{item.Id:N}.{index}")).AsSpan(0, 16), true),
                    key.Time, key.Value, 0, 0, CurveInterpolation.Linear)).ToArray()))
                : new GroupInstanceComponent(System.Text.Json.JsonSerializer.SerializeToElement(setting.Value));
            return new GroupInstanceValue(item.Id, [component]);
        }).ToArray();
        var definition = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
        var node = new GraphNodeSnapshot(instanceId, definition.Kind, name ?? asset.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, GroupAsset: new GroupAssetReference(asset.Id, asset.Revision, asset.Locked),
            GroupOverrides: values.Length == 0 ? null : values);
        return new(node, asset);
    }
}
