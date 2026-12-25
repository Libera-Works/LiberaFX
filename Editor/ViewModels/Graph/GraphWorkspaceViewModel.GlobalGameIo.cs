using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#290: Game I/O cards with scope Global (docs/design/global-game-io.md §2).</summary>
public sealed partial class GraphWorkspaceViewModel
{
    private Func<GlobalGameIoEntry, GlobalGameIoEntry>? _registerGlobalGameIo;
    private bool _registeringGlobal;
    internal bool IsRegisteringGlobal => _document._registeringGlobal;

    /// <summary>Adds an entry to the project's list and returns it as saved. The main window sets it; it throws InvalidDataException with the reason.</summary>
    public Func<GlobalGameIoEntry, GlobalGameIoEntry>? RegisterGlobalGameIo
    {
        get => _document._registerGlobalGameIo;
        set => _document._registerGlobalGameIo = value;
    }

    /// <summary>The card uses an entry of the project's list.</summary>
    public void UseGlobal(GraphNodeViewModel node, GlobalGameIoEntry entry)
    {
        if (entry.Kind != GlobalGameIoCard.KindOf(node.BaseDefinition.Kind)) throw new InvalidDataException($"Global '{entry.Name}' is an {entry.Kind}; this card cannot use it.");
        if (entry.Id != Guid.Empty)
        {
            SetGlobal(node, GlobalGameIoCard.Use(node.Parameters, entry));
            return;
        }
        entry = Register(entry); // written by hand without an id: saving the list gives it one
        SetGlobal(node, GlobalGameIoCard.Use(node.Parameters, entry));
        RefreshGlobals();
    }

    /// <summary>The card uses a name: the entry of the list that has it, else a provisional one.</summary>
    public void UseGlobalName(GraphNodeViewModel node, string name)
    {
        name = name.Trim();
        GlobalGameIo.RequireName(name);
        var kind = GlobalGameIoCard.KindOf(node.BaseDefinition.Kind) ?? throw new InvalidDataException("This card cannot be global.");
        if (GlobalGameIo.FindName(kind == GlobalGameIo.OutputSignal, name) is { } entry) UseGlobal(node, entry);
        else SetGlobal(node, GlobalGameIoCard.UseName(node.BaseDefinition.Kind, node.Parameters, name));
    }

    /// <summary>
    /// Register in project: the card's provisional name becomes an entry of the list, and every card of this effect with that name
    /// takes its id. A name the list no longer has comes back with the id the card knows. Other effects take the id when they are opened.
    /// </summary>
    public void RegisterGlobal(GraphNodeViewModel node)
    {
        var card = GlobalGameIoCard.Read(node.BaseDefinition.Kind, node.Parameters);
        if (card is not { Name.Length: > 0 }) throw new InvalidDataException(LocalizationService.Shared.Get("GlobalGameIo.NameFirst"));
        if (card.Entry is null)
            Register(new(card.Id, card.Name, card.Kind, card.Type is { } type ? GlobalGameIo.TypeNames[type] : null,
                card.Initial.Any(lane => lane != 0) && card.Type is { } valued ? GlobalGameIo.Value(valued, card.Initial) : null));
        var entry = GlobalGameIo.FindName(card.IsOutput, card.Name)!;
        var commands = Nodes.Where(item => GlobalGameIoCard.Read(item.BaseDefinition.Kind, item.Parameters) is { } other && other.IsProvisional &&
                other.Kind == card.Kind && other.Type == card.Type && other.Name.Equals(card.Name, StringComparison.OrdinalIgnoreCase))
            .Select(item => (IUndoableCommand)new SetNodeParametersCommand(item, item.Parameters, GlobalGameIoCard.Use(item.Parameters, entry), RegisterText)).ToArray();
        if (commands.Length > 0) ExecuteEdit(new CompositeUndoableCommand(RegisterText, commands));
        RefreshGlobals(); // the cards in the effect's other graphs
    }

    private static string RegisterText => LocalizationService.Shared.Get("GlobalGameIo.Register");

    // The saved list reaches every open effect at once, which may build the cards again; this effect waits for its own edit.
    private GlobalGameIoEntry Register(GlobalGameIoEntry entry)
    {
        var register = RegisterGlobalGameIo ?? throw new InvalidDataException(LocalizationService.Shared.Get("GlobalGameIo.NoProject"));
        _document._registeringGlobal = true;
        try { return register(entry); }
        finally { _document._registeringGlobal = false; }
    }

    // The value pin's wires go when the new type does not fit them, in the same undo step.
    private void SetGlobal(GraphNodeViewModel node, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked || node.IsParameterLocked("name")) throw new InvalidDataException(LocalizationService.Shared.Get("GlobalGameIo.Locked"));
        if (ReferenceEquals(parameters, node.Parameters)) return;
        var text = LocalizationService.Shared.Get("GlobalGameIo.Pick");
        var commands = new List<IUndoableCommand>();
        var wires = Connections.Where(edge => edge.Source == node && edge.SourcePortId == "value" || edge.Target == node && edge.TargetPortId == "value").ToArray();
        if (wires.Length > 0 && GlobalGameIoCard.Read(node.BaseDefinition.Kind, parameters)?.Type != GlobalGameIoCard.Read(node.BaseDefinition.Kind, GlobalGameIoCard.UseName(node.BaseDefinition.Kind, node.Parameters, "x"))?.Type)
        {
            var graph = CreateCurrentSnapshot();
            graph = graph with { Nodes = graph.Nodes.Select(item => item.Id == node.Id ? item with { Parameters = parameters } : item).ToArray() };
            try
            {
                GraphValidator.Validate(graph);
                GraphTypeDiagnostics.Validate(graph);
            }
            catch (InvalidDataException)
            {
                commands.AddRange(wires.Select(edge => (IUndoableCommand)new RemoveGraphConnectionCommand(this, edge)));
                SetConnectionStatus("GlobalGameIo.WiresRemoved", node.Name);
            }
        }
        commands.Add(new SetNodeParametersCommand(node, node.Parameters, parameters, text));
        ExecuteEdit(commands.Count == 1 ? commands[0] : new CompositeUndoableCommand(text, commands));
    }

    /// <summary>
    /// After the project's list changed: the cards take its names, types and initial values. Not an edit of this effect; the
    /// file keeps them at its next save. Returns what does not fit.
    /// </summary>
    public IReadOnlyList<string> RefreshGlobals()
    {
        Avalonia.Threading.Dispatcher.UIThread.VerifyAccess();
        var before = _document.CreateSnapshot(); // every level: a card may sit in any group (#369)
        if (!GlobalGameIoLowering.HasGlobals(before)) return [];
        var after = GlobalGameIoLowering.Refresh(before, out var problems, names => LocalizationService.Shared.Get("GlobalGameIo.Misfit", names));
        if (!ReferenceEquals(before, after))
        {
            RestoreSnapshotForCommand(after);
            RequestPreviewRefresh(); // no edit, so the history does not tell the preview
        }
        RefreshOnEveryLevel(static node => node.RefreshGlobalGameIo());
        return problems;
    }
}
