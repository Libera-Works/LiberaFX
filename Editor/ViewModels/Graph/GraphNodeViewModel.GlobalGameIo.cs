using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #290: the line of a global Game I/O card: which global it is, or that its name is not in the project's list.
public sealed partial class GraphNodeViewModel
{
    public bool IsGlobalGameIo => GlobalGameIoCard.IsGlobal(BaseDefinition.Kind, Parameters);

    /// <summary>The card's global, or null (not global, or it cannot be read).</summary>
    public GlobalGameIoCard? GlobalCard
    {
        get
        {
            try { return GlobalGameIoCard.Read(BaseDefinition.Kind, Parameters); }
            catch (InvalidDataException) { return null; } // the compile reports it
        }
    }

    /// <summary>The name is not one the game can use: provisional, not chosen yet, or in the list as something else.</summary>
    public bool IsGlobalProvisional => IsGlobalGameIo && GlobalCard is not { IsProvisional: false, Name.Length: > 0 };

    public string GlobalGameIoText => !IsGlobalGameIo ? "" : GlobalCard is not { Name.Length: > 0 } card ? Text("GlobalGameIo.Card.Empty")
        : Text(card.IsProvisional ? "GlobalGameIo.Card.Provisional" : "GlobalGameIo.Card", card.Entry?.Name ?? card.Name);

    public string GlobalGameIoHelp => !IsGlobalGameIo ? "" : GlobalCard is { } card && GlobalGameIoLowering.Problem(card) is { } problem ? problem
        : Text(IsGlobalProvisional ? "GlobalGameIo.Card.ProvisionalHelp" : "GlobalGameIo.Card.Help");

    public IBrush GlobalGameIoBrush => ThemeSettingsService.EditorBrush(IsGlobalProvisional ? "GraphSignal" : "GraphParameter");

    internal void RefreshGlobalGameIo()
    {
        if (GlobalGameIoCard.KindOf(BaseDefinition.Kind) is null) return;
        foreach (var name in new[] { nameof(IsGlobalGameIo), nameof(GlobalGameIoText), nameof(GlobalGameIoHelp), nameof(GlobalGameIoBrush), nameof(GlobalCard) })
            OnPropertyChanged(name);
    }

    private static string Text(string key, params object?[] values) => LocalizationService.Shared.Get(key, values);
}
