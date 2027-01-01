using System;
using System.Diagnostics;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Dock.Model.Controls;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Procedural;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

internal static class LanguageSwitchTests
{
    public static void Run()
    {
        var localization = LocalizationService.Shared;
        var en = localization.Languages.Single(l => l.Id == "en");
        var ja = localization.Languages.Single(l => l.Id == "ja");
        var originalLanguage = localization.SelectedLanguage;
        var originalNodeLanguage = localization.SelectedNodeLanguage;

        localization.SelectedLanguage = en;
        localization.SelectedNodeLanguage = en;

        var main = new MainViewModel();
        var window = new MainWindow { DataContext = main, Width = 1440, Height = 900 };
        var factory = (DockFactory)main.Layout!.Factory!;

        Window? fluidHost = null;
        Window? procHost = null;
        FluidWorkspaceView? fluidView = null;

        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();

            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(ParticleSamples.CreateAuthored("CpuFountain"));
            var fluidNode = GpuParticleEditorService.CreateFluid(graph);
            var doc = new GraphDocumentViewModel(graph) { Id = Guid.NewGuid().ToString("N") };
            main.Documents.Add(doc);
            factory.DocumentsDock.AddDocument(doc);
            main.ActivateDocument(doc);

            var procGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
            procGraph.InitializeFromSnapshot(ProceduralSamples.Create("Slash"));
            var procNode = procGraph.Nodes.First(n => ProceduralResourceSchema.Name(n.Definition.Kind) == "ProceduralMaterial");

            factory.ShowTool("Properties");
            factory.ShowTool("Outliner");
            factory.ShowTool("History");
            factory.ShowTool("NodeList");
            Dispatcher.UIThread.RunJobs();

            graph.SelectNode(fluidNode);
            fluidView = new FluidWorkspaceView();
            fluidHost = new Window { Width = 1000, Height = 700, Content = fluidView };
            fluidHost.Show();
            fluidView.Open(graph, fluidNode.Id);

            var procView = new ProceduralWorkspaceView();
            procHost = new Window { Width = 1000, Height = 700, Content = procView };
            procHost.Show();
            procView.Open(procGraph, procNode.Id);

            Dispatcher.UIThread.RunJobs();

            var historyPane = factory.Tools.OfType<HistoryPaneViewModel>().First();
            var outlinerPane = factory.Tools.OfType<OutlinerViewModel>().First();

            // Capture English baselines across MainWindow, DynamicResource, Inspector, Outliner, fluid, Procedural.
            var enMenuTitle = window.GetVisualDescendants().OfType<MenuItem>().First().Header?.ToString();
            var enHistoryHeader = historyPane.Title;
            var enOutlinerTitle = outlinerPane.Title;
            // Fluid 2D and Procedural Material have the same name in both languages (#460): the titles are read from a comment in each graph.
            var fluidGraphNote = graph.CreateNode(GraphNodeKind.Comment);
            var procGraphNote = procGraph.CreateNode(GraphNodeKind.Comment);
            var enFluidNodeTitle = fluidGraphNote.OriginalNodeName;
            var enProcNodeTitle = procGraphNote.OriginalNodeName;
            var enSettingsResource = Application.Current!.Resources.TryGetResource("Text.Editor.SettingsTitle", null, out var resEn)
                ? resEn?.ToString()
                : null;

            Require(enSettingsResource == localization.Get("Editor.SettingsTitle"),
                "Initial English resource did not match LocalizationService.");

            // Measure EN -> JA
            localization.TrackSubscriberTimings = true;
            var sw = Stopwatch.StartNew();
            localization.SelectedLanguage = ja;
            var afterSetMs = sw.Elapsed.TotalMilliseconds;
            Dispatcher.UIThread.RunJobs();
            var totalEnToJaMs = sw.Elapsed.TotalMilliseconds;
            var timingsJa = localization.LastSwitchTimings!;
            Console.WriteLine(
                $"[LangBench EN->JA] save={timingsJa.SaveMs:F2}ms apply={timingsJa.ApplyResourcesMs:F2}ms notify={timingsJa.NotifyHandlersMs:F2}ms flush={totalEnToJaMs - afterSetMs:F2}ms total={totalEnToJaMs:F2}ms | top: {localization.LastSlowHandlersSummary}");

            var jaMenuTitle = window.GetVisualDescendants().OfType<MenuItem>().First().Header?.ToString();
            var jaSettingsResource = Application.Current!.Resources.TryGetResource("Text.Editor.SettingsTitle", null, out var resJa)
                ? resJa?.ToString()
                : null;
            var enNodeOutputSignal = localization.GetEnglishOrDefault("Editor.Node.OutputSignal", "");
            var sentSignalsBeforeNodeSwitch = localization.Get("SentSignals.None");
            var sentSignalsResBeforeNodeSwitch = Application.Current!.Resources.TryGetResource("Text.SentSignals.None", null, out var resSigBefore)
                ? resSigBefore?.ToString()
                : null;
            Require(sentSignalsBeforeNodeSwitch.Contains(enNodeOutputSignal, StringComparison.Ordinal)
                    && sentSignalsResBeforeNodeSwitch == sentSignalsBeforeNodeSwitch,
                $"Referenced node name did not follow English SelectedNodeLanguage under Japanese UI: '{sentSignalsBeforeNodeSwitch}' / resource '{sentSignalsResBeforeNodeSwitch}'");
            Require(jaSettingsResource == localization.Get("Editor.SettingsTitle") && jaSettingsResource != enSettingsResource,
                $"DynamicResource Text.Editor.SettingsTitle did not update to Japanese: '{jaSettingsResource}'");
            Require(jaMenuTitle != enMenuTitle && !string.IsNullOrWhiteSpace(jaMenuTitle),
                $"MainWindow MenuItem header did not update to Japanese: '{jaMenuTitle}'");
            Require(historyPane.Title != enHistoryHeader && outlinerPane.Title != enOutlinerTitle,
                "Dock pane titles did not update to Japanese.");

            // Measure SelectedNodeLanguage EN -> JA -> EN
            sw.Restart();
            localization.SelectedNodeLanguage = ja;
            var afterNodeSetMs = sw.Elapsed.TotalMilliseconds;
            Dispatcher.UIThread.RunJobs();
            var totalNodeJaMs = sw.Elapsed.TotalMilliseconds;
            var timingsNodeJa = localization.LastSwitchTimings!;
            Console.WriteLine(
                $"[NodeLangBench EN->JA] save={timingsNodeJa.SaveMs:F2}ms apply={timingsNodeJa.ApplyResourcesMs:F2}ms notify={timingsNodeJa.NotifyHandlersMs:F2}ms flush={totalNodeJaMs - afterNodeSetMs:F2}ms total={totalNodeJaMs:F2}ms | top: {localization.LastSlowHandlersSummary}");

            Require(fluidGraphNote.OriginalNodeName != enFluidNodeTitle && procGraphNote.OriginalNodeName != enProcNodeTitle,
                $"Node titles did not update to Japanese: fluid='{fluidGraphNote.OriginalNodeName}', proc='{procGraphNote.OriginalNodeName}'");
            var jaNodeOutputSignal = localization.GetNodeLabel("Editor.Node.OutputSignal", "");
            var sentSignalsAfterNodeSwitch = localization.Get("SentSignals.None");
            var sentSignalsResAfterNodeSwitch = Application.Current!.Resources.TryGetResource("Text.SentSignals.None", null, out var resSigAfter)
                ? resSigAfter?.ToString()
                : null;
            Require(jaNodeOutputSignal != enNodeOutputSignal
                    && sentSignalsAfterNodeSwitch.Contains(jaNodeOutputSignal, StringComparison.Ordinal)
                    && sentSignalsResAfterNodeSwitch == sentSignalsAfterNodeSwitch,
                $"Referenced node name did not update live to Japanese SelectedNodeLanguage: '{sentSignalsAfterNodeSwitch}' / resource '{sentSignalsResAfterNodeSwitch}'");

            localization.SelectedNodeLanguage = en;
            Dispatcher.UIThread.RunJobs();
            Require(fluidGraphNote.OriginalNodeName == enFluidNodeTitle && procGraphNote.OriginalNodeName == enProcNodeTitle,
                $"Node titles did not restore to English: fluid='{fluidGraphNote.OriginalNodeName}', proc='{procGraphNote.OriginalNodeName}'");
            var sentSignalsRestored = Application.Current!.Resources.TryGetResource("Text.SentSignals.None", null, out var resSigRestored)
                ? resSigRestored?.ToString()
                : null;
            Require(sentSignalsRestored == sentSignalsBeforeNodeSwitch,
                $"Referenced node name resource did not restore to English SelectedNodeLanguage: '{sentSignalsRestored}'");

            // Measure JA -> EN
            sw.Restart();
            localization.SelectedLanguage = en;
            var afterBackMs = sw.Elapsed.TotalMilliseconds;
            Dispatcher.UIThread.RunJobs();
            var totalJaToEnMs = sw.Elapsed.TotalMilliseconds;
            var timingsEn = localization.LastSwitchTimings!;
            Console.WriteLine(
                $"[LangBench JA->EN] save={timingsEn.SaveMs:F2}ms apply={timingsEn.ApplyResourcesMs:F2}ms notify={timingsEn.NotifyHandlersMs:F2}ms flush={totalJaToEnMs - afterBackMs:F2}ms total={totalJaToEnMs:F2}ms");

            var backMenuTitle = window.GetVisualDescendants().OfType<MenuItem>().First().Header?.ToString();
            var backSettingsResource = Application.Current!.Resources.TryGetResource("Text.Editor.SettingsTitle", null, out var resBack)
                ? resBack?.ToString()
                : null;
            Require(backSettingsResource == enSettingsResource,
                $"Resource did not restore to English: '{backSettingsResource}' vs '{enSettingsResource}'");
            Require(backMenuTitle == enMenuTitle,
                $"MenuItem header did not restore to English: '{backMenuTitle}' vs '{enMenuTitle}'");
            Require(historyPane.Title == enHistoryHeader && outlinerPane.Title == enOutlinerTitle,
                "Dock pane titles did not restore to English.");

            Console.WriteLine("Language switch correctness and benchmark checks passed.");
        }
        finally
        {
            if (procHost?.IsVisible == true) procHost.Close();
            if (fluidHost?.IsVisible == true) fluidHost.Close();
            fluidView?.CloseWorkspace();
            if (window.IsVisible) window.Close();
            localization.SelectedLanguage = originalLanguage;
            localization.SelectedNodeLanguage = originalNodeLanguage;
            main.DisposeStorageFiles();
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
