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
        }, resolveResources: async (snapshot, engine, token) =>
        {
            var hasRibbon = ParticleTopology.DescribeDrafts(snapshot)
                .Any(draft => draft.Settings.Kind != ParticleTopologySettingsKind.Draft);
            if (!hasRibbon && !PreviewResourceBindings.HasMappings(snapshot)) return null;
            // #97: the assets recorded for the game's engine; slots without one keep their value.
            if (!hasRibbon) return EnginePackageExport.PreviewContext(snapshot, engine, ConnectedEngineProject(engine));
            var peers = PreviewTelemetry.Clients()
                .Where(peer => peer.Engine == engine && PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1) return null;
            return await PreviewResourceBindings.ResolveUnrealRibbonEffectAsync(snapshot, PreviewAssets, peers[0].ClientId, token);
        }, connectedProject: ConnectedEngineProject); // #141: Transfer exports for the connected engine project
        return new LiveGameWindow(model);
    }
}
