using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #469 the stage Connect of a particle: its cards (ParticleConnect) for the Flow, the edits (one undo step each) and the way
// into a card's graph.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The cards of a particle's Connect, top to bottom, with what is wrong with each Constraint.</summary>
    public IReadOnlyList<(GraphNodeSnapshot Card, ParticleConnect.Problem Problem, string Topology)> ConnectCards(Guid particleId) =>
        FindSnapshotNode(_document.CreateSnapshot(), particleId) is { } particle
            ? ParticleConnect.Cards(particle).Select(card =>
            {
                var (problem, topology) = card.Kind == GraphLayers.ParticleConstraintKind ? ParticleConnect.Check(particle, card) : default;
                return (card, problem, topology);
            }).ToArray() : [];

    /// <summary>A particle in the graph at <paramref name="parentPath"/>, with its whole content.</summary>
    public GraphNodeSnapshot? ParticleAt(IReadOnlyList<Guid> parentPath, Guid particleId) =>
        GraphAt(_document.CreateSnapshot(), parentPath)?.Nodes.FirstOrDefault(node => node.Id == particleId);

    /// <summary>The ◆ a Constraint card may choose: those above it in its Connect that join pairs, the nearest first. Null when
    /// <paramref name="path"/> does not end in a Constraint card.</summary>
    public IReadOnlyList<string>? ConstraintChoices(IReadOnlyList<Guid> path)
    {
        if (path.Count < 3 || GraphAt(_document.CreateSnapshot(), path.Take(path.Count - 3).ToArray())?.Nodes.FirstOrDefault(node => node.Id == path[^3]) is not { } particle ||
            ParticleConnect.Constraints(particle).All(card => card.Id != path[^1])) return null;
        return ParticleConnect.Choices(particle, path[^1]);
    }

    /// <summary>Adds a card and returns its id; <paramref name="index"/> is its place (at the end by default).</summary>
    public Guid AddConnectCard(IReadOnlyList<Guid> parentPath, Guid particleId, GraphNodeKind kind, int index = int.MaxValue)
    {
        var added = Guid.Empty;
        EditConnect(parentPath, particleId, kind == GraphLayers.ParticleTopologyKind ? HostTexts.Get("History.AddTopology", "Add Topology") : HostTexts.Get("History.AddConstraint", "Add Constraint"), particle =>
        {
            var result = ParticleConnect.Add(particle, kind, out var card, index);
            added = card.Id;
            return result;
        });
        return added;
    }

    public void MoveConnectCard(IReadOnlyList<Guid> parentPath, Guid particleId, Guid card, int index) =>
        EditConnect(parentPath, particleId, HostTexts.Get("History.MoveInConnect", "Move in Connect"), particle => ParticleConnect.Move(particle, card, index));

    public void RemoveConnectCard(IReadOnlyList<Guid> parentPath, Guid particleId, Guid card) =>
        EditConnect(parentPath, particleId, HostTexts.Get("History.RemoveFromConnect", "Remove from Connect"), particle => ParticleConnect.Remove(particle, card),
            particle =>
            {
                var cards = ParticleConnect.Cards(particle);
                if (cards.All(item => item.Id != card)) return null;
                var allowed = new HashSet<Guid> { card };
                if (cards.Count == 1 && ParticleConnect.Stage(particle) is { } stage) allowed.Add(stage.Id);
                return allowed;
            });

    /// <summary>The way out of a Constraint card's problem, where there is one: a Topology above it, or its Topology moved up.</summary>
    public void RepairConstraint(IReadOnlyList<Guid> parentPath, Guid particleId, Guid card) =>
        EditConnect(parentPath, particleId, HostTexts.Get("History.RepairConstraint", "Repair Constraint"), particle => ParticleConnect.Cards(particle).FirstOrDefault(item => item.Id == card) is not { } constraint ? particle
            : ParticleConnect.Check(particle, constraint).Problem switch
            {
                ParticleConnect.Problem.NoTopology => ParticleConnect.AddTopologyAbove(particle, card, TopologyLayer.Names(_rootSnapshot).ToHashSet(StringComparer.Ordinal)),
                ParticleConnect.Problem.Below => ParticleConnect.MoveTopologyUp(particle, card),
                _ => particle
            });

    private void EditConnect(IReadOnlyList<Guid> parentPath, Guid particleId, string label, Func<GraphNodeSnapshot, GraphNodeSnapshot> edit,
        Func<GraphNodeSnapshot, IReadOnlySet<Guid>?>? allowRemovingHidden = null)
    {
        if (!ReferenceEquals(_document, this)) { _document.EditConnect(parentPath, particleId, label, edit, allowRemovingHidden); return; }
        if (IsReadOnly) throw new InvalidOperationException("This document cannot be edited now.");
        var before = CreateSnapshot();
        var particle = GraphAt(before, parentPath)?.Nodes.FirstOrDefault(node => node.Id == particleId)
            ?? throw new ArgumentException("The particle is not in that graph.", nameof(particleId));
        var allowed = allowRemovingHidden?.Invoke(particle);
        var after = edit(particle);
        if (!ReferenceEquals(after, particle))
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, MapNode(before, particleId, _ => after), $"{Nodes.FirstOrDefault(node => node.Id == particleId)?.DisplayName ?? particle.Name}: {label}", allowed) { Canvas = [.. parentPath] });
    }

    /// <summary>Opens the graph of one card.</summary>
    public bool EnterConnectCard(IReadOnlyList<Guid> parentPath, Guid particleId, Guid card)
    {
        if (!ReferenceEquals(_document, this)) return _document.EnterConnectCard(parentPath, particleId, card);
        var particle = GraphAt(CreateSnapshot(), parentPath)?.Nodes.FirstOrDefault(node => node.Id == particleId);
        if (particle is null || ParticleConnect.Stage(particle) is not { } stage || ParticleConnect.Cards(particle).All(item => item.Id != card))
            throw new ArgumentException("The particle has no such card in its Connect.", nameof(card));
        LeaveRootOverview();
        NavigateToNode([.. parentPath, particleId, stage.Id, card], Guid.Empty, frameSelection: false);
        RaiseLayerChanged();
        return _graphPath.Count == parentPath.Count + 3 && _graphPath[^1] == card;
    }

    /// <summary>Opens the first Topology card of a particle, or a new one.</summary>
    public bool EnterParticleTopology(IReadOnlyList<Guid> parentPath, Guid particleId) =>
        EnterFirstCard(parentPath, particleId, GraphLayers.ParticleTopologyKind, 0);

    /// <summary>Opens the first Constraint card of a particle, or a new one below its Topologies.</summary>
    public bool EnterParticleConstraint(IReadOnlyList<Guid> parentPath, Guid particleId) =>
        EnterFirstCard(parentPath, particleId, GraphLayers.ParticleConstraintKind, int.MaxValue);

    private bool EnterFirstCard(IReadOnlyList<Guid> parentPath, Guid particleId, GraphNodeKind kind, int index)
    {
        var card = ConnectCards(particleId).Select(item => item.Card).FirstOrDefault(item => item.Kind == kind)?.Id;
        if (card is null && IsReadOnly) return false;
        return EnterConnectCard(parentPath, particleId, card ?? AddConnectCard(parentPath, particleId, kind, index));
    }

    /// <summary>The particle that the open graph is in or belongs to, with the path of the graph that holds it.</summary>
    public (IReadOnlyList<Guid> ParentPath, GraphNodeSnapshot Particle)? CurrentParticle()
    {
        var root = _document.CreateSnapshot();
        var path = _document._graphPath;
        for (var depth = path.Count; depth > 0; --depth)
            if (GraphAt(root, [.. path.Take(depth - 1)])?.Nodes.FirstOrDefault(node => node.Id == path[depth - 1]) is { } owner && GraphLayers.IsParticle(owner.Kind))
                return ([.. path.Take(depth - 1)], owner);
        return null;
    }

    /// <summary>Opens the first Constraint card of the particle the open graph belongs to (MCP "constraint").</summary>
    public bool EnterCurrentParticleConstraint() => CurrentParticle() is { } current
        ? EnterParticleConstraint(current.ParentPath, current.Particle.Id)
        : throw new InvalidOperationException("Open a CPU or GPU Particle first: a Constraint belongs to one particle system.");
}
