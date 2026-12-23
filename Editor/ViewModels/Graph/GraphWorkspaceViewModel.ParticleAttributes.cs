using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#359: the custom attributes of a CPU particle; every card that names one follows the particle's list in one undo step.</summary>
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The attributes of the CPU particle around the open graph.</summary>
    internal IReadOnlyList<ParticleAttribute> ParticleAttributes() =>
        ParticleAttributeSchema.Around(_document._rootSnapshot, _graphPath) is { } around ? ParticleAttributeSchema.Read(around.Particle.Parameters) : [];

    /// <summary>Whether the Inspector shows the list for a card: a CPU particle, or a stage card, which has a pin for each attribute.</summary>
    internal bool HasParticleAttributes(GraphNodeViewModel node) => ParticlePath(node) is not null;

    private IReadOnlyList<Guid>? ParticlePath(GraphNodeViewModel node) => CpuParticleSchema.IsContainer(node.BaseDefinition.Kind) ? [.. _graphPath, node.Id]
        : ParticleAttributeSchema.IsStageCard(node.BaseDefinition.Kind) ? ParticleAttributeSchema.Around(_document._rootSnapshot, _graphPath)?.Path : null;

    /// <summary>The particle whose list a card shows.</summary>
    internal GraphNodeSnapshot? AttributeParticle(GraphNodeViewModel node)
    {
        if (ParticlePath(node) is not { } path) return null;
        return GraphAt(_document.CreateSnapshot(), [.. path.Take(path.Count - 1)])?.Nodes.FirstOrDefault(item => item.Id == path[^1]);
    }

    internal void EditParticleAttributes(GraphNodeViewModel node, IReadOnlyList<ParticleAttribute> attributes, (string Before, string Now)? renamed = null)
    {
        if (IsReadOnly || ParticlePath(node) is not { } path) return;
        if (ParticleAttributeSchema.Problem(attributes) is { } problem) throw new ArgumentException(problem, nameof(attributes));
        var before = _document.CreateSnapshot();
        var owner = path.Take(path.Count - 1).ToArray();
        var graph = GraphAt(before, owner)!;
        var after = ReplaceGraph(before, owner, 0, graph with
        {
            Nodes = [.. graph.Nodes.Select(item => item.Id == path[^1] ? ParticleAttributeSchema.Synchronize(item, attributes, renamed) : item)]
        });
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("ParticleAttribute.History")));
    }

    // A new or pasted stage card has the pins of the particle it is in now.
    private void WithParticleAttributes(GraphNodeViewModel node)
    {
        if (ParticleAttributeSchema.IsStageCard(node.BaseDefinition.Kind) && ParticleAttributeSchema.WithList(node.Parameters, ParticleAttributes()) is var next &&
            !ReferenceEquals(next, node.Parameters)) node.SetParametersValue(next);
    }

    /// <summary>A card that names an attribute takes its type; the wires that the new type does not fit go (<paramref name="commands"/>).</summary>
    private IReadOnlyList<NodeParameterSnapshot> ChooseParticleAttribute(GraphNodeViewModel node, IReadOnlyList<NodeParameterSnapshot> parameters, List<IUndoableCommand> commands)
    {
        var render = RenderParticleCustomSchema.Is(node.BaseDefinition.Kind);
        if (!render && !ParticleAttributeSchema.IsUse(node.BaseDefinition.Kind)) return parameters;
        var name = ParticleAttributeSchema.NameOf(parameters);
        var type = ParticleAttributes().FirstOrDefault(attribute => attribute.Name == name)?.Type ?? ParticleAttributeSchema.TypeOf(parameters);
        var next = ParticleAttributeSchema.Choose(parameters, name, type);
        if (DynamicPinSchema.SchemaKey(node.BaseDefinition, next) != DynamicPinSchema.SchemaKey(node.BaseDefinition, node.Parameters))
            commands.AddRange(Connections.Where(edge => edge.Source == node && edge.SourcePortId is null or ParticleAttributeSchema.Value ||
                edge.Target == node && edge.TargetPortId == ParticleAttributeSchema.Value).Where(edge => edge.Source == node || edge.Target == node)
                .Select(edge => (IUndoableCommand)new RemoveGraphConnectionCommand(this, edge)));
        return next;
    }
}
