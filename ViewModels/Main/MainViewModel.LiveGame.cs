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
                TeamProfiles.Active.GroupDirectory);
        }, resolveResources: async (snapshot, token) =>
        {
            var hasRibbon = ParticleTopology.DescribeDrafts(snapshot)
                .Any(draft => draft.Settings.Version != ParticleTopology.CurrentVersion);
            if (!hasRibbon && !PreviewResourceBindings.HasMappings(snapshot)) return null;
            var peers = PreviewTelemetry.Clients()
                .Where(peer => PreviewAssets.Supports(peer.ClientId, "resourceIdentity")).ToArray();
            if (peers.Length != 1) return null;
            return hasRibbon
                ? await PreviewResourceBindings.ResolveUnrealRibbonEffectAsync(snapshot, PreviewAssets, peers[0].ClientId, token)
                : await PreviewResourceBindings.ResolveAsync(snapshot, PreviewAssets, peers[0].ClientId, token);
        });
        return new LiveGameWindow(model);
    }
}
