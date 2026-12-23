using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#359: a variable of a CPU particle's Update stage becomes a custom attribute, and back. The cards and their wires stay.</summary>
public static class ParticleAttributeConversion
{
    /// <summary>Why a conversion is not possible: a text key and its values.</summary>
    public sealed class RefusedException(string key, params object[] values) : InvalidOperationException
    {
        public string Key { get; } = key;
        public object[] Values { get; } = values;
    }

    /// <summary>The variable that the Variable card <paramref name="card"/> declares, as an attribute. <paramref name="path"/> leads from the particle to its graph.</summary>
    public static GraphNodeSnapshot ToAttribute(GraphNodeSnapshot particle, IReadOnlyList<Guid> path, Guid card)
    {
        var attributes = ParticleAttributeSchema.Read(particle.Parameters);
        GraphNodeSnapshot? variable = null;
        var name = "";
        particle = At(particle, path, graph =>
        {
            variable = graph.Nodes.Single(node => node.Id == card);
            var before = VariableSchema.NameOf(variable.Parameters, variable.Kind);
            if (before.Trim().Length == 0 || graph.Nodes.Count(node => VariableSchema.IsDeclaration(node.Kind) && VariableSchema.NameOf(node.Parameters, node.Kind) == before) > 1)
                throw new RefusedException("ParticleAttribute.Convert.Name");
            name = Free(before.Trim(), attributes.Select(attribute => attribute.Name));
            var type = VariableSchema.TypeOf(variable.Parameters);
            return graph with { Nodes = [.. graph.Nodes.Where(node => node.Id != card).Select(node =>
                VariableSchema.IsUse(node.Kind) && VariableSchema.NameOf(node.Parameters, node.Kind) == before
                    ? Become(node, VariableSchema.IsSet(node.Kind) ? ParticleAttributeSchema.SetKind : ParticleAttributeSchema.ReadKind,
                        ParticleAttributeSchema.Choose([.. (node.Parameters ?? []).Where(item => item.Id != VariableSchema.Name)], name, type)) : node)] };
        });
        var kind = VariableSchema.TypeOf(variable!.Parameters);
        // An attribute is 0 at birth; another initial value is written in Spawn.
        if (VariableSchema.Numbers(variable, VariableSchema.Initial).Any(number => number != 0))
            particle = InSpawn(particle, spawn =>
            {
                var after = spawn.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput") ??
                    spawn.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent") ?? throw new RefusedException("ParticleAttribute.Convert.NoSpawn");
                var set = Become(variable with { Id = Guid.NewGuid(), X = after.X + 320, Y = after.Y + 80 }, ParticleAttributeSchema.SetKind, ParticleAttributeSchema.Choose(
                    variable.Parameters?.Where(item => item.Id == VariableSchema.Initial).Select(item => item with { Id = ParticleAttributeSchema.Value }).ToArray(), name, kind));
                return spawn with { Nodes = [.. spawn.Nodes, set], Connections = [.. spawn.Connections, new(after.Id, set.Id, "signal", "then")] };
            });
        return ParticleAttributeSchema.Synchronize(particle, [.. attributes, new(name, kind)]);
    }

    /// <summary>
    /// The attribute as a variable of one graph of the Update stage. Nothing else may use it, except one Set in Spawn that writes a
    /// constant for every new particle: it is the initial value.
    /// </summary>
    public static GraphNodeSnapshot ToVariable(GraphNodeSnapshot particle, IReadOnlyList<Guid> path, string attribute)
    {
        var attributes = ParticleAttributeSchema.Read(particle.Parameters);
        var type = attributes.FirstOrDefault(item => item.Name == attribute)?.Type ?? throw new RefusedException("ParticleAttribute.Convert.Name");
        JsonElement? initial = null;
        particle = InSpawn(particle, spawn =>
        {
            var writes = spawn.Nodes.Where(node => Names(node, attribute) && ParticleAttributeSchema.IsSet(node.Kind)).ToArray();
            if (writes.Length != 1) return spawn;
            var (write, wires) = (writes[0], spawn.Connections.Where(edge => edge.TargetNodeId == writes[0].Id || edge.SourceNodeId == writes[0].Id).ToArray());
            if (wires is not [{ SourcePortId: "then", TargetPortId: "signal" } wire] || wire.TargetNodeId != write.Id ||
                CpuParticleSchema.Name(spawn.Nodes.Single(node => node.Id == wire.SourceNodeId).Kind) is not ("CpuParticleAttributesOutput" or "CpuParticleStageEvent")) return spawn;
            initial = write.Parameters?.FirstOrDefault(item => item.Id == ParticleAttributeSchema.Value)?.Value;
            return spawn with { Nodes = [.. spawn.Nodes.Where(node => node.Id != write.Id)], Connections = [.. spawn.Connections.Where(edge => edge != wire)] };
        });
        var name = attribute;
        particle = At(particle, path, graph =>
        {
            var cards = graph.Nodes.Where(node => ParticleAttributeSchema.IsUse(node.Kind) && Names(node, attribute)).ToArray();
            name = Free(attribute, graph.Nodes.Where(node => VariableSchema.IsDeclaration(node.Kind)).Select(node => VariableSchema.NameOf(node.Parameters, node.Kind)));
            var definition = GraphNodeDefinition.Find(new(VariableSchema.DeclarationKind))!;
            var variable = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, cards.Min(node => node.X), cards.Min(node => node.Y) - 260,
                definition.PortType, definition.PortCategory, Parameters: VariableSchema.With(initial is { } value ? [new(VariableSchema.Initial, VariableSchema.ParameterType(type), value)] : [], name, type));
            return graph with { Nodes = [variable, .. graph.Nodes.Select(node => !cards.Contains(node) ? node
                : Become(node, ParticleAttributeSchema.IsSet(node.Kind) ? VariableSchema.SetKind : VariableSchema.ReadKind,
                    VariableSchema.With([.. (node.Parameters ?? []).Where(item => item.Id != ParticleAttributeSchema.Attribute)], name, type)))] };
        });
        if (particle.ChildGraph is { } inside && User(inside, attribute) is { } user) throw new RefusedException("ParticleAttribute.Convert.Used", attribute, user);
        return ParticleAttributeSchema.Synchronize(particle, [.. attributes.Where(item => item.Name != attribute)]);
    }

    private static bool Names(GraphNodeSnapshot node, string attribute) => ParticleAttributeSchema.NameOf(node.Parameters) == attribute;

    // A card in the stages that still uses the attribute.
    private static string? User(GraphSnapshot graph, string attribute)
    {
        foreach (var node in graph.Nodes)
            if (ParticleAttributeSchema.IsUse(node.Kind) && Names(node, attribute) || ParticleAttributeSchema.IsStageCard(node.Kind) && graph.Connections.Any(edge =>
                    edge.SourceNodeId == node.Id && edge.SourcePortId == ParticleAttributeSchema.PinId(attribute) || edge.TargetNodeId == node.Id && edge.TargetPortId == ParticleAttributeSchema.PinId(attribute)))
                return node.Name;
            else if (node.ChildGraph is { } child && User(child, attribute) is { } inner) return inner;
        return null;
    }

    private static string Free(string name, IEnumerable<string> taken)
    {
        var names = taken.ToHashSet(StringComparer.Ordinal);
        for (var number = 1; ; number++)
            if ((number == 1 ? name : $"{name} {number}") is var free && !names.Contains(free)) return free;
    }

    private static GraphNodeSnapshot Become(GraphNodeSnapshot node, string kind, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        var (before, now) = (GraphNodeDefinition.Find(node.Kind)!, GraphNodeDefinition.All.Single(item => item.TypeName == kind && item.Namespace == "LiberaFx"));
        return node with { Kind = now.Kind, Name = node.Name == before.Name ? now.Name : node.Name, PortType = now.PortType, PortCategory = now.PortCategory, Parameters = parameters };
    }

    private static GraphNodeSnapshot InSpawn(GraphNodeSnapshot particle, Func<GraphSnapshot, GraphSnapshot> edit) =>
        At(particle, [particle.ChildGraph?.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn")?.Id ?? throw new RefusedException("ParticleAttribute.Convert.NoSpawn")], edit);

    private static GraphNodeSnapshot At(GraphNodeSnapshot owner, IReadOnlyList<Guid> path, Func<GraphSnapshot, GraphSnapshot> edit) => owner with { ChildGraph = path.Count == 0 ? edit(owner.ChildGraph!)
        : owner.ChildGraph! with { Nodes = [.. owner.ChildGraph.Nodes.Select(node => node.Id == path[0] ? At(node, [.. path.Skip(1)], edit) : node)] } };
}
