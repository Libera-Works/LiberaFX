using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #257 (docs/site/emit-without-new-effects.md): the launcher samples keep End automatically when idle off, and the root
// page's Effect card shows that the effect waits for signals without opening the inspector.
internal static class EmitPatternEditorTests
{
    public static void Run()
    {
        foreach (var name in new[] { ParticleSamples.ElementHitsName, ParticleSamples.BulletHellName })
            Require(!ParticleSamples.Create(name).AutoDestroyWhenIdle, name + " must keep End automatically when idle off.");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(ParticleSamples.Create("CpuPointSetFieldTopology"));
        graph.ShowRootOverview();
        var overview = new EffectOverviewView { DataContext = graph };
        var window = new Window { Width = 1200, Height = 900, Content = overview };
        window.Show();
        try
        {
            Control Badge()
            {
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                return overview.GetVisualDescendants().OfType<Control>().Single(item => item.Name == "EffectWaitsBadge");
            }
            Require(graph.AutoDestroyWhenIdle && !Badge().IsVisible, "An effect that ends by itself shows no waiting badge.");
            graph.AutoDestroyWhenIdle = false;
            Require(Badge().IsVisible, "With End automatically when idle off the Effect card says the effect waits for signals.");
            graph.AutoDestroyWhenIdle = true;
            Require(!Badge().IsVisible, "Turning it back on hides the badge.");
        }
        finally { window.Close(); }
        Console.WriteLine("Emit patterns: launcher samples wait for signals, the root Effect card shows it.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
