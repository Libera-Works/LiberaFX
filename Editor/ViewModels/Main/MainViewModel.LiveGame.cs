using LiberaFx.Services.Assets;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    internal LiveGameWindow CreateLiveGameView()
    {
        Dispatcher.UIThread.VerifyAccess();
        var model = new LiveGameWindowViewModel(() =>
        {
            Dispatcher.UIThread.VerifyAccess();
            var document = ActiveDocument ?? throw new InvalidOperationException(
                LocalizationService.Shared.Get("LiveGame.NoDocument"));
            // Full active document, including nested edits, not a stale or
            // currently navigated child graph. No history/settings mutation.
            return new LiveGameGraphSource(document.Workspace.CreateSnapshot(), document.FileName,
                TeamProfiles.Active.GroupDirectory, GroupAssets.Standard);
        }, resolveResources: (snapshot, engine, _) =>
            // #97: the assets recorded for the game's engine; slots without one keep their value.
            Task.FromResult(PreviewResourceBindings.HasMappings(snapshot) ? EnginePackageExport.PreviewContext(snapshot, engine, ConnectedEngineProject(engine)) : null),
            connectedProject: ConnectedEngineProject); // #141: Transfer exports for the connected engine project
        return new LiveGameWindow(model);
    }
}
