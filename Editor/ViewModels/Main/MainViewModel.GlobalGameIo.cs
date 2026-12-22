using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Main;

// #290: the project's Global Game I/O list and the open effects that use it.
public partial class MainViewModel
{
    private IReadOnlyList<GlobalGameIoEntry>? _shownGlobalGameIo;

    // Register in project, from a card.
    private GlobalGameIoEntry RegisterGlobalGameIo(GlobalGameIoEntry entry)
    {
        if (!TeamProfiles.SaveGlobalGameIo(TeamProfiles.Active.Id, settings =>
            {
                var list = settings.EffectiveGlobalGameIo;
                // Another person may have registered the name since this editor read the file: then it is that entry.
                if (GlobalGameIo.FindName(list, entry.IsOutput, entry.Name) is { } present)
                    return present.Kind == entry.Kind && present.Type == entry.Type ? settings
                        : throw new InvalidDataException($"'{present.Name}' is in the project's list already, as {present.Kind} {present.Type}.");
                return settings with { GlobalGameIo = [.. list, entry] };
            })) throw new InvalidDataException(TeamProfiles.Status);
        return GlobalGameIo.FindName(entry.IsOutput, entry.Name)!;
    }

    private void OnGlobalGameIoListChanged(object? sender, EventArgs e)
    {
        var list = GlobalGameIo.Current;
        if (_shownGlobalGameIo is { } shown && shown.Select(Compared).SequenceEqual(list.Select(Compared))) return;
        _shownGlobalGameIo = list;
        foreach (var document in Documents)
            foreach (var problem in document.RefreshGlobals()) Log.Add("Project", $"{document.FileName}: {problem}");
        ScheduleEffectLength(force: false, reset: false); // measured again when the effect has changed

        static (Guid, string, string, string?, string) Compared(GlobalGameIoEntry entry) =>
            (entry.Id, entry.Name, entry.Kind, entry.Type, entry.Initial?.GetRawText() ?? "");
    }
}
