using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #146/#185 the Quality and LOD page (docs/design/quality-lod.md §5): DrawLevelsEdits (presets, custom bands, band
// insert / remove keeping each card's distances, membership, hysteresis), undo, the root card and the screen.
public static partial class QualityLodTests
{
    private static void Edits()
    {
        QualityLevels.Presets = [new LodPreset(PresetId, "Standard", [20, 60])];
        var root = Document(out var debris, out var chunks);
        var smoke = root.Nodes.Single(node => node.Name == "Smoke");
        var smokeRenderer = DrawLevelsEdits.Entries(root, null).Single(entry => entry.Owner?.Id == smoke.Id).Renderer;

        // Preset: its bands copied; back to Custom keeps them editable.
        var edited = DrawLevelsEdits.SetPreset(root, null, 2, PresetId, QualityLevels.Presets);
        Require(DrawLevelsEdits.Levels(edited, null).Tiers[2] == new LodTierBands(PresetId, [20, 60]) ||
                DrawLevelsEdits.Levels(edited, null).Tiers[2].Preset == PresetId &&
                DrawLevelsEdits.Levels(edited, null).Tiers[2].Bands.SequenceEqual([20.0, 60.0]), "A preset tier copies the preset's bands.");
        edited = DrawLevelsEdits.SetPreset(edited, null, 2, null, QualityLevels.Presets);
        Require(DrawLevelsEdits.Levels(edited, null).Tiers[2] is { Preset: null } custom && custom.Bands.SequenceEqual([20.0, 60.0]),
            "Custom keeps the preset's distances.");

        // Membership in band 1 (< 60 m) follows its distance when a band is inserted before it, and drops out when removed.
        edited = DrawLevelsEdits.SetMembership(edited, smokeRenderer.Id, 2, new TierMembership(false, [1]));
        edited = DrawLevelsEdits.AddBand(edited, null, 2, 10);
        Require(DrawLevels.Membership(DrawOrderEdits.Find(edited, smokeRenderer.Id)!)[2].Bands.SequenceEqual([2]),
            "Inserting a nearer band shifts the card's band index (60 m is now band 2).");
        edited = DrawLevelsEdits.RemoveBand(edited, null, 2, 2);
        Require(DrawLevels.Membership(DrawOrderEdits.Find(edited, smokeRenderer.Id)!)[2].IsNever,
            "Removing the card's only band leaves it not drawn at that tier.");
        Require(DrawLevelsEdits.Levels(edited, null).Tiers[2].Bands.SequenceEqual([10.0, 20.0]), "The band list follows the edits.");

        // A Spawnable scope edits its own settings; hysteresis is checked.
        edited = DrawLevelsEdits.SetBands(edited, debris.Id, 0, [5, 15]);
        Require(DrawLevelsEdits.Levels(edited, debris.Id).Tiers[0].Bands.SequenceEqual([5.0, 15.0]) &&
            DrawLevelsEdits.Levels(edited, null).Tiers[0].Bands.SequenceEqual([100.0]), "A Spawnable Group's bands are its own.");
        Require(DrawLevels.Membership(DrawOrderEdits.Find(edited, chunks.Id)!)[0].Bands.Count == 0 ||
            DrawLevels.Membership(DrawOrderEdits.Find(edited, chunks.Id)!)[0].Bands.SequenceEqual([0]), "Chunks keeps a valid membership.");
        edited = DrawLevelsEdits.SetHysteresis(edited, null, 0.25);
        Require(DrawLevelsEdits.Levels(edited, null).Hysteresis == 0.25, "Hysteresis is stored.");
        Rejected(() => DrawLevelsEdits.SetHysteresis(edited, null, 0.9), "hysteresis", "Hysteresis over 50 %");
        Rejected(() => DrawLevelsEdits.SetBands(edited, null, 1, [30, 10]), "increasing", "Decreasing bands");
        // Many bands work (64 is only Core's validation limit).
        var many = DrawLevelsEdits.SetBands(edited, null, 4, Enumerable.Range(1, 20).Select(index => index * 5.0).ToArray());
        Require(DrawLevelsEdits.Levels(many, null).Tiers[4].Bands.Count == 20, "Twenty bands are fine.");
    }

    private static void Screen()
    {
        QualityLevels.Presets = [new LodPreset(PresetId, "Standard", [20, 60])];
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(Document(out _, out _));
        var window = new Window { Width = 1400, Height = 900, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.StartAtRootOverview();
            Pump(window);
            var overview = window.GetLogicalDescendants().OfType<EffectOverviewView>().Single();
            var summary = overview.GetLogicalDescendants().OfType<TextBlock>().Single(block => block.Name == "QualityLodSummary");
            Require(summary.Text?.Contains("Effect Low 100 m", StringComparison.Ordinal) == true && summary.Text.Contains("2 limited", StringComparison.Ordinal),
                "The Quality and LOD card summarizes bands and limited draws: " + summary.Text);
            var edit = overview.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "EditQualityLod");
            edit.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(graph.IsQualityLodOverview && !graph.IsDrawOrderPage && graph.Breadcrumbs.Count == 3 && graph.Breadcrumbs[2].Name == "Quality and LOD",
                "The card opens the Draw Stack's Quality and LOD page: document › Draw Order › Quality and LOD.");
            var view = window.GetLogicalDescendants().OfType<QualityLodView>().Single();
            Require(view.IsEffectivelyVisible && !window.GetLogicalDescendants().OfType<DrawStackView>().Single().IsEffectivelyVisible,
                "The page replaces the draw order list.");
            var smoke = graph.DrawOrderScopes()[0].Entries.Single(entry => entry.Owner?.Name == "Smoke").Renderer;
            var key = smoke.Id.ToString("N");
            CheckBox Check(string name) => view.GetLogicalDescendants().OfType<CheckBox>().Single(box => box.Name == name);
            Require(Check($"LodAll_{key}_0").IsChecked == false && Check($"LodAll_{key}_2").IsChecked == true,
                "Smoke's cells show its membership (not drawn at Low, all distances at High).");
            Require(Check($"LodBand_{key}_0_0") is { IsChecked: false, IsEnabled: true }, "Low has the root's 100 m band to check.");
            Check($"LodBand_{key}_0_0").IsChecked = true;
            Pump(window);
            Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), smoke.Id)!)[0].Bands.SequenceEqual([0]),
                "Checking a band adds it to the card's membership.");
            Require(history.Undo(), "The membership change is one undo step.");
            Pump(window);
            Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), smoke.Id)!)[0].IsNever, "Undo restores it.");
            var picker = view.GetLogicalDescendants().OfType<ComboBox>().Single(box => box.Name == $"LodPreset_{Guid.Empty:N}_2");
            Require(picker.Items.Count == 2 && picker.SelectedIndex == 0, "The picker lists Custom and the project's presets.");
            picker.SelectedIndex = 1;
            Pump(window);
            Require(graph.QualityLodLevels(null).Tiers[2].Preset == PresetId, "Choosing a preset stores it for the tier.");
            Pump(window);
            Require(view.GetLogicalDescendants().OfType<TextBox>().Single(box => box.Name == $"LodBands_{Guid.Empty:N}_2") is { IsEnabled: false, Text: "20, 60" },
                "A preset's distances show read-only.");
            graph.SetQualityLodPage(false);
            Pump(window);
            Require(graph.IsDrawOrderPage && window.GetLogicalDescendants().OfType<DrawStackView>().Single().IsEffectivelyVisible,
                "The page switch returns to the draw order list.");
        }
        finally { window.Close(); }
    }

    private static void Mcp()
    {
        QualityLevels.Presets = [new LodPreset(PresetId, "Standard", [20, 60])];
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(Document(out _, out _));
        var provider = new ActiveGraphProvider(graph);
        string Wait(Task<string> task) { Dispatcher.UIThread.RunJobs(); return task.GetAwaiter().GetResult(); }
        using (var read = System.Text.Json.JsonDocument.Parse(Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider))))
        {
            var root = read.RootElement.GetProperty("scopes")[0];
            Require(read.RootElement.GetProperty("scopes").GetArrayLength() == 2 && root.GetProperty("tiers")[0].GetProperty("bands")[0].GetDouble() == 100 &&
                root.GetProperty("renderers")[0].GetProperty("membership")[0].GetString() == "never",
                "libera_quality_lod reads scopes, bands and memberships: " + read.RootElement.GetRawText());
        }
        Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "preset", tier: 2, presetId: PresetId.ToString()));
        Require(graph.QualityLodLevels(null).Tiers[2].Preset == PresetId, "action preset stores the preset.");
        var smoke = graph.DrawOrderScopes()[0].Entries.Single(entry => entry.Owner?.Name == "Smoke").Renderer.Id;
        Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "membership", tier: 2, rendererId: smoke.ToString(), membership: "0"));
        Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), smoke)!)[2].Bands.SequenceEqual([0]),
            "action membership sets band indices.");
        var failed = false;
        try { Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "bands", tier: 1, bands: "30, 10")); }
        catch (ModelContextProtocol.McpException) { failed = true; }
        Require(failed && graph.QualityLodLevels(null).Tiers[1].Bands.Count == 0, "Decreasing bands are an MCP error and change nothing.");
    }

    // Settings ▸ Quality and LOD: rename a tier, add a preset, save into the project settings file and read back.
    private static void SettingsTab()
    {
        var model = new LiberaFx.ViewModels.Main.MainViewModel();
        var settings = new LiberaFx.Views.Windows.SettingsWindow { DataContext = model };
        var before = model.TeamProfiles.Active.Settings;
        try
        {
            settings.Show();
            Dispatcher.UIThread.RunJobs();
            var tierName = settings.GetLogicalDescendants().OfType<TextBox>().Single(box => box.Name == "QualityTierName0");
            Require(tierName.Text == model.TeamProfiles.Active.Settings.EffectiveQualityTiers[0].Name, "The tab shows the project's tier names.");
            tierName.Text = "Mobile";
            settings.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "AddLodPresetButton")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            settings.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "SaveQualityLevelsButton")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            var saved = model.TeamProfiles.Active.Settings;
            Require(saved.EffectiveQualityTiers[0].Name == "Mobile" && saved.EffectiveLodPresets.Any(preset => preset.Bands.SequenceEqual([20.0, 60.0])),
                "Save writes the tier names and the new preset: " + model.TeamProfiles.Status);
            Require(QualityLevels.Tiers[0].Name == "Mobile", "The editor uses the saved tier names.");
        }
        finally
        {
            settings.Close();
            model.TeamProfiles.SaveQualityLevels(model.TeamProfiles.Active.Id, before.EffectiveQualityTiers, before.EffectiveDefaultQualityTier,
                before.EffectiveLodPresets);
            model.DisposeStorageFiles();
        }
    }

    private static void Pump(Window window) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
}
