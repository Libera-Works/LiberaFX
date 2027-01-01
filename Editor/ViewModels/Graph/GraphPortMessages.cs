using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

/// <summary>Adds to the reason why a wire is refused which wire it is, which ports the node has, and what the input is wired to: a
/// caller that cannot see the graph (MCP, a graph plan) repairs the call with that. The reason itself stays as it is.</summary>
internal static class GraphPortMessages
{
    private const int MostPorts = 40;

    /// <summary>A node with one output needs no name for it.</summary>
    public static string? OnlyOutput(GraphNodeDefinition definition) => definition.OutputPorts is { Count: 1 } ports ? ports[0].Id : null;

    public static string Explain(string reason, GraphNodeViewModel source, string? sourcePort, GraphNodeViewModel target, string? targetPort,
        string? wiredFrom = null, string? sourceKey = null, string? targetKey = null)
    {
        var from = sourceKey ?? source.Name;
        var to = targetKey ?? target.Name;
        var text = $"{reason} Wire: '{from}' {Port(sourcePort)} -> '{to}' {Port(targetPort)}.";
        if (reason.StartsWith("The source output port", StringComparison.Ordinal))
            text += $" Output ports of '{from}': {Ports(source.Definition.OutputPorts?.Select(port => port.Id).ToArray())}.";
        if (reason.StartsWith("The target input port", StringComparison.Ordinal))
            text += (LiberaFx.Converter.Cpu.WorldFieldTable.FixedNumber(target.Definition.Kind.Value, targetPort) is { } why ? $" No node can give {targetPort}: {why}" : "") +
                $" Input ports of '{to}': {Ports(target.Definition.InputPorts?.Select(port => port.Id).ToArray())}.";
        if (wiredFrom is not null) text += $" The input is wired from {wiredFrom}.";
        return text;
    }

    public static string Port(string? id) => id is null ? "(no port given)" : $"port '{id}'";

    private static string Ports(string[]? ports) => ports is not { Length: > 0 } ? "one without a name (give no port id)"
        : string.Join(", ", ports.Take(MostPorts)) + (ports.Length > MostPorts ? $" and {ports.Length - MostPorts} more" : "");
}
