using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #612: cards into the text of a Code node, and a text into cards again. Each is one undo step and changes nothing that the effect does.
public sealed partial class GraphWorkspaceViewModel
{
    public bool CanTurnIntoCode => CanCreateCode && _selectedNodes.Any(node => !node.IsComment && !node.IsCode);

    /// <summary>Makes a Code node of the selected cards. Wires to the other cards become its inputs and outputs. One Graph Group alone stays the card that it is, and what is inside becomes the text.</summary>
    public GraphNodeViewModel TurnIntoCode()
    {
        if (!CanTurnIntoCode) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.NothingToTurn"));
        if (_selectedNodes.FirstOrDefault(node => node.IsLocked) is { } locked) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.CardLocked", locked.Name));
        var level = CreateCurrentSnapshot();
        var isGroup = _selectedNodes is [{ IsGraphGroup: true, IsEffectNode: false, ChildGraph: not null }];
        var chosen = ExpandWithOwnedExpressions(_selectedNodes.Select(node => node.Id));
        // The new card would need its own value, by way of this one.
        if (!isGroup && SelectedCards.Between(level, chosen) is { } between) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.CardBetween", between.Name));
        var (card, inside, pins) = isGroup ? Group(level, level.Nodes.First(node => node.Id == _selectedNodes[0].Id)) : SelectedCards.Gather(level, chosen, GraphPolymorphism.Resolve(level, CurrentOuterNames()), true);

        var written = CodeText.Write(inside);
        if (written.Text is not { } text)
            throw new InvalidOperationException(LocalizationService.Shared.Get("Code.CannotHold", string.Join("\n", written.Refused.Take(5)
                .Select(item => $"{inside.Nodes.First(node => node.Id == item.Node).Name}: {FormulaMessages.InCode(item.Reason)}"))));
        // A value that is a pin of the picture's card is known there by the id of its node.
        GraphNodeSnapshot[] outside = [.. inside.Nodes.Where(node => ProceduralGraph.HasExposed(node.Parameters) && written.Names.ContainsKey(node.Id)).Select(node => node with { Name = written.Names[node.Id] })];
        var read = CodeText.Read(text, card.Id, outside.Length == 0 ? null : new(outside, []), CodePlaceOf([.. _graphPath, card.Id]) is var place && isGroup ? place : CurrentPlace);
        if (read.HasMistakes) throw new InvalidOperationException(CodeProblem(read));

        // The wires outside end at the pins of the same names.
        string? Pin(string? port, Func<Guid, string> portOf, Func<GraphNodeKind, bool> isPin) => pins.TryGetValue(port ?? "", out var node) && written.Names.TryGetValue(node, out var name) &&
            read.Graph.Nodes.FirstOrDefault(item => isPin(item.Kind) && item.Name == name) is { } now ? portOf(now.Id) : throw new InvalidOperationException(LocalizationService.Shared.Get("Code.PinLost", port ?? ""));
        var gone = isGroup ? [card.Id] : inside.Nodes.Select(node => node.Id).ToHashSet();
        var wires = new List<GraphConnectionSnapshot>();
        foreach (var wire in level.Connections)
        {
            var (from, to) = (gone.Contains(wire.SourceNodeId), gone.Contains(wire.TargetNodeId));
            if (from && to) continue;
            wires.Add(!from && !to ? wire
                : to ? wire with { TargetNodeId = card.Id, TargetPortId = Pin(isGroup ? wire.TargetPortId : SelectedCards.In(wire), GroupBoundarySchema.InputPortId, GroupBoundarySchema.IsInput) }
                : wire with { SourceNodeId = card.Id, SourcePortId = Pin(isGroup ? wire.SourcePortId : SelectedCards.Out(wire), GroupBoundarySchema.OutputPortId, GroupBoundarySchema.IsOutput) });
        }
        var made = card with { ChildGraph = read.Graph };
        ApplyLevel(level with
        {
            Nodes = isGroup ? [.. level.Nodes.Select(node => node.Id == card.Id ? made : node)] : [.. level.Nodes.Where(node => !gone.Contains(node.Id)), made],
            Connections = [.. wires.Distinct()]
        }, "Code.History.FromCards", card.Id);
        return Nodes.First(node => node.Id == card.Id);
    }

    private (GraphNodeSnapshot Card, GraphSnapshot Inside, Dictionary<string, Guid> Pins) Group(GraphSnapshot level, GraphNodeSnapshot card)
    {
        var inside = card.ChildGraph!;
        if (card.GroupAsset is not null) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.LinkedGroup"));
        if (inside.ExposedItems is { Count: > 0 } || card.GroupOverrides is { Count: > 0 }) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.ExposedValues"));
        var pins = inside.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind)).ToDictionary(node => GroupBoundarySchema.InputPortId(node.Id), node => node.Id);
        foreach (var node in inside.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind))) pins[GroupBoundarySchema.OutputPortId(node.Id)] = node.Id;
        return (card, inside, pins);
    }

    public bool CanTurnIntoCards(GraphNodeViewModel node) => CodePath(node) is { } path && !IsCodeLocked(path);

    /// <summary>Makes a Graph Group with ordinary cards of a Code node. Its pins and wires stay, and what the comments say stands on one comment card.</summary>
    public void TurnIntoCards(GraphNodeViewModel node) => TurnIntoCards(CodePath(node) ?? throw new InvalidOperationException("This is no Code node."));

    internal void TurnIntoCards(Guid[] path)
    {
        if (CodeAt(path) is not { Code: { } text } graph) throw new InvalidOperationException("This is no Code node.");
        if (IsCodeLocked(path)) throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.Locked"));
        EndCodeTyping(leaves: true);
        if (ReadCode(path) is { HasMistakes: true } read) throw new InvalidOperationException(LocalizationService.Shared.Get("Code.RepairFirst", CodeProblem(read)!));
        var cards = Services.Project.SnapshotLayout.ArrangeAll(graph with
        {
            Code = null,
            Nodes = [.. graph.Nodes.Select(item => item with { ExpressionOwner = null, ReadsParameter = null, Name = item.Name.Contains('#') ? GraphNodeDefinition.Find(item.Kind)!.Name : item.Name })]
        });
        if (CodePins.Comments(text) is { Count: > 0 } comments)
        {
            var definition = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
            var height = Math.Clamp(80 + comments.Count * 22, 100, 600);
            cards = cards with
            {
                Nodes = [.. cards.Nodes, new(Guid.NewGuid(), definition.Kind, definition.Name, cards.Nodes.Select(item => item.X).DefaultIfEmpty(80).Min(), cards.Nodes.Select(item => item.Y).DefaultIfEmpty(80).Min() - height - 40,
                    definition.PortType, definition.PortCategory, Parameters:
                    [
                        new("text", "string", JsonSerializer.SerializeToElement(string.Join('\n', comments))),
                        new("width", "float", JsonSerializer.SerializeToElement(420)), new("height", "float", JsonSerializer.SerializeToElement(height))
                    ])]
            };
        }
        var before = _document.CreateSnapshot();
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, ReplaceGraph(before, path, 0, cards), LocalizationService.Shared.Get("Code.History.ToCards")) { Canvas = [.. _graphPath] });
        if (Nodes.FirstOrDefault(item => item.Id == path[^1]) is { } card) KeepSelected(card);
    }

    /// <summary>Whether somebody changed the cards behind a text, which only the text can do. The places of the group are no part of the text.</summary>
    private static bool IsBesideItsText(GraphSnapshot? before, GraphSnapshot? after) => before?.Code is { } text && after?.Code == text && !ReferenceEquals(before, after) &&
        (!before.Nodes.Select(node => node.Id).SequenceEqual(after.Nodes.Select(node => node.Id)) || !before.Connections.SequenceEqual(after.Connections) ||
         !GraphSnapshot.ContentEquals(before with { Connections = [] }, after with { Connections = [], GroupPlaces = before.GroupPlaces }));
}
