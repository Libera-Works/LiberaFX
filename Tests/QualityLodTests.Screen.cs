using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #146/#185/#247 the Quality and LOD page (docs/design/quality-lod.md §5): DrawLevelsEdits (presets, custom bands, band
// insert / remove keeping each row's distances, the parent rule, the LOD checks, hysteresis), undo, the root card, the
// page (one table, tier cards, the tier's Inspector) and MCP.
public static partial class QualityLodTests
{
    private static void Edits()
    {
        QualityLevels.Presets = [new LodPreset(PresetId, "Standard", [20, 60])];
        var root = Document(out var debris, out var chunks);
        var smoke = root.Nodes.Single(node => node.Name == "Smoke");
        var smokeRenderer = DrawLevelsEdits.Entries(root, null).Single(entry => entry.Owner?.Id == smoke.Id).Renderer;
        var chunksCard = DrawLevelsEdits.Entries(root, debris.Id).Single().Renderer;
        TierMembership Of(GraphSnapshot graph, Guid id, int tier) => DrawLevels.Membership(DrawOrderEdits.Find(graph, id)!)[tier];

        // Preset: its bands copied; back to Custom keeps them editable.
        var edited = DrawLevelsEdits.SetPreset(root, 4, PresetId, QualityLevels.Presets);
        Require(DrawLevelsEdits.Levels(edited).Tiers[4] is { Preset: var preset } chosen && preset == PresetId && chosen.Bands.SequenceEqual([20.0, 60.0]),
            "A preset tier copies the preset's bands.");
        edited = DrawLevelsEdits.SetPreset(edited, 4, null, QualityLevels.Presets);
        Require(DrawLevelsEdits.Levels(edited).Tiers[4] is { Preset: null } custom && custom.Bands.SequenceEqual([20.0, 60.0]),
            "Custom keeps the preset's distances.");

        // Rows in band 1 (< 60 m) of High follow their distance when a band is inserted before it: a card, a draw and a group.
        edited = DrawLevelsEdits.SetMembership(edited, smokeRenderer.Id, 2, new TierMembership(false, [1]));
        edited = DrawLevelsEdits.SetMembership(edited, smoke.Id, 2, new TierMembership(false, [0, 1]));
        edited = DrawLevelsEdits.SetMembership(edited, debris.Id, 2, new TierMembership(false, [1]));
        edited = DrawLevelsEdits.AddBand(edited, 2, 10);
        Require(Of(edited, smokeRenderer.Id, 2).Bands.SequenceEqual([2]) && Of(edited, smoke.Id, 2).Bands.SequenceEqual([1, 2]) &&
            Of(edited, debris.Id, 2).Bands.SequenceEqual([2]) && Of(edited, chunksCard.Id, 2).Bands.SequenceEqual([2]),
            "Inserting a nearer band shifts every row's band index (60 m is now band 2).");
        edited = DrawLevelsEdits.RemoveBand(edited, 2, 2);
        Require(Of(edited, smokeRenderer.Id, 2).IsNever && Of(edited, smoke.Id, 2).Bands.SequenceEqual([1]),
            "Removing a row's only band leaves it off at that tier; other rows keep theirs.");
        Require(DrawLevelsEdits.Levels(edited).Tiers[2].Bands.SequenceEqual([10.0, 20.0]), "The band list follows the edits.");
        // A tier left without bands draws its rows at every distance.
        var none = DrawLevelsEdits.SetBands(edited, 2, []);
        Require(Of(none, smoke.Id, 2).All && Of(none, smokeRenderer.Id, 2).IsNever, "No LOD left: limited rows draw at every distance, off rows stay off.");

        // The parent rule: a row under a row that is off at a tier is not edited there.
        var off = DrawLevelsEdits.SetTierOn(root, debris.Id, 1, false);
        Rejected(() => DrawLevelsEdits.SetTierOn(off, chunks.Id, 1, false), "'Debris' above", "Editing a row under an off parent");
        Require(Of(DrawLevelsEdits.SetTierOn(off, debris.Id, 1, true), debris.Id, 1).All, "The parent check turns back on.");

        // The LOD checks of High (20 / 60 m): Smoke draws everywhere.
        var lods = root;
        lods = DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 2, false);
        Require(Of(lods, smoke.Id, 2).Bands.SequenceEqual([0, 1]), "Unchecking beyond the last LOD keeps both LODs.");
        lods = DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 0, false);
        Require(Of(lods, smoke.Id, 2).Bands.SequenceEqual([1]), "Unchecking LOD 0 keeps LOD 1.");
        Rejected(() => DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 1, false), "at least one LOD", "Unchecking the last LOD");
        Rejected(() => DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 2, true), "every LOD", "Beyond without every LOD");
        lods = DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 0, true);
        lods = DrawLevelsEdits.SetLodOn(lods, smoke.Id, 2, 2, true);
        Require(Of(lods, smoke.Id, 2).All, "Every LOD and beyond = every distance.");
        Rejected(() => DrawLevelsEdits.SetLodOn(root, smokeRenderer.Id, 0, 0, true), "turn it on in Quality Profiles", "An LOD check of an off row");

        edited = DrawLevelsEdits.SetHysteresis(edited, 0.25);
        Require(DrawLevelsEdits.Levels(edited).Hysteresis == 0.25, "Hysteresis is stored.");
        Rejected(() => DrawLevelsEdits.SetHysteresis(edited, 0.9), "hysteresis", "Hysteresis over 50 %");
        Rejected(() => DrawLevelsEdits.SetBands(edited, 1, [30, 10]), "increasing", "Decreasing bands");
        Require(DrawLevelsEdits.NextBandDistance(root, 1) == 20 && DrawLevelsEdits.NextBandDistance(root, 2) == 120,
            "+ LOD adds 20 m first, then twice the last border.");
        // Many bands work (64 is only Core's validation limit).
        var many = DrawLevelsEdits.SetBands(edited, 4, Enumerable.Range(1, 20).Select(index => index * 5.0).ToArray());
        Require(DrawLevelsEdits.Levels(many).Tiers[4].Bands.Count == 20, "Twenty bands are fine.");
    }

    private static void Screen()
    {
        QualityLevels.Presets = [new LodPreset(PresetId, "Standard", [20, 60])];
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(Document(out var debris, out var chunks));
        var window = new Window { Width = 1400, Height = 900, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.StartAtRootOverview();
            Pump(window);
            var overview = window.GetLogicalDescendants().OfType<EffectOverviewView>().Single();
            var summary = overview.GetLogicalDescendants().OfType<TextBlock>().Single(block => block.Name == "QualityLodSummary");
            Require(summary.Text?.Contains("Low 100 m", StringComparison.Ordinal) == true && summary.Text.Contains("2 limited", StringComparison.Ordinal),
                "The Quality and LOD card summarizes the effect's bands and limited rows: " + summary.Text);
            var edit = overview.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "EditQualityLod");
            edit.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(graph.IsQualityLodOverview && !graph.IsDrawOrderPage && graph.Breadcrumbs.Count == 3 && graph.Breadcrumbs[2].Name == "Quality and LOD",
                "The card opens the Draw Stack's Quality and LOD page: document › Draw Order › Quality and LOD.");
            var view = window.GetLogicalDescendants().OfType<QualityLodView>().Single();
            Require(view.IsEffectivelyVisible && !window.GetLogicalDescendants().OfType<DrawStackView>().Single().IsEffectivelyVisible,
                "The page replaces the draw order list.");
            CheckBox Check(string name) => view.GetLogicalDescendants().OfType<CheckBox>().Single(box => box.Name == name);
            bool Has(string name) => view.GetLogicalDescendants().OfType<Control>().Any(control => control.Name == name);
            var smoke = graph.Document.CreateSnapshot().Nodes.Single(node => node.Name == "Smoke");
            var smokeCard = graph.DrawOrderScopes()[0].Entries.Single(entry => entry.Owner?.Name == "Smoke").Renderer;
            Require(Check($"Quality_{smokeCard.Id:N}_0").IsChecked == false && Check($"Quality_{smoke.Id:N}_0").IsChecked == true &&
                Check($"Quality_{smoke.Id:N}_2").IsChecked == true &&
                Check($"Quality_{debris.Id:N}_1").IsChecked == true && Has($"Quality_{chunks.Id:N}_1"),
                "One table: the draw Smoke, the group Debris and Chunks below it, one check per tier.");
            Require(!view.GetLogicalDescendants().OfType<TextBlock>().Any(block => block.Text is "not drawn" or "描画しない"),
                "An unchecked box shows no 'not drawn' text.");

            // #231 When off: Hide or Stop on Spawnable Groups and CPU / GPU Particles, not on cards; one undo step.
            ComboBox WhenOff(Guid id) => view.GetLogicalDescendants().OfType<ComboBox>().Single(box => box.Name == $"WhenOff_{id:N}");
            Require(WhenOff(debris.Id).SelectedIndex == 0 && WhenOff(smoke.Id).SelectedIndex == 0 && Has($"WhenOff_{chunks.Id:N}") &&
                !Has($"WhenOff_{smokeCard.Id:N}"), "Groups and particles show When off (Hide by default); cards do not.");
            WhenOff(debris.Id).SelectedIndex = 1;
            Pump(window);
            Require(DrawLevels.Stops(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!) && WhenOff(debris.Id).SelectedIndex == 1,
                "Choosing Stop stores it.");
            Require(history.Undo() && !DrawLevels.Stops(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!),
                "When off is one undo step.");
            Pump(window);

            // The group is the parent: off on Medium, Chunks cannot be checked there.
            Check($"Quality_{debris.Id:N}_1").IsChecked = false;
            Pump(window);
            Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!)[1].IsNever &&
                Check($"Quality_{chunks.Id:N}_1") is { IsEnabled: false }, "Unchecking a group disables the rows below it at that tier.");
            Require(history.Undo(), "The check is one undo step.");
            Pump(window);
            Require(Check($"Quality_{chunks.Id:N}_1").IsEnabled, "Undo restores it.");

            // Collapsing a row hides the rows below it.
            view.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == $"QualityExpand_{debris.Id:N}")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(!Has($"Quality_{chunks.Id:N}_1"), "A collapsed group hides its rows.");

            // Tier cards: High has 2 LODs; + LOD on Medium adds one at 20 m and selects it; its Inspector edits the LODs.
            Require(Has("LodTier_2") && Has("LodTier_1"), "One card per used tier.");
            view.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "LodAdd_1")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(graph.QualityLodLevels().Tiers[1].Bands.SequenceEqual([20.0]) && graph.SelectedQualityLodTier == 1,
                "+ LOD adds an LOD at 20 m and selects the tier.");
            var inspector = view.Inspector;
            Require(inspector.Tier == 1 && inspector.IsEffectivelyVisible, "Without a main window the tier's Inspector shows on the page.");
            CheckBox Lod(string name) => inspector.GetLogicalDescendants().OfType<CheckBox>().Single(box => box.Name == name);
            Require(Lod($"LodOn_{smoke.Id:N}_1_0") is { IsChecked: true, IsEnabled: false } && Lod($"LodOn_{smoke.Id:N}_1_1") is { IsChecked: true, IsEnabled: true },
                "Smoke is on in its only LOD (kept) and beyond (free).");
            Lod($"LodOn_{smoke.Id:N}_1_1").IsChecked = false;
            Pump(window);
            Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), smoke.Id)!)[1].Bands.SequenceEqual([0]),
                "Unchecking beyond keeps the draw in LOD 0 only.");
            Require(Lod($"LodOn_{smoke.Id:N}_1_0") is { IsEnabled: false } && Lod($"LodOn_{smokeCard.Id:N}_1_1") is { IsEnabled: false },
                "Its last LOD cannot be unchecked, and its card cannot draw beyond where its draw does not.");
            var picker = inspector.GetLogicalDescendants().OfType<ComboBox>().Single(box => box.Name == "LodPreset_1");
            Require(picker.Items.Count == 2 && picker.SelectedIndex == 0, "The picker lists Custom and the project's presets.");
            picker.SelectedIndex = 1;
            Pump(window);
            Require(graph.QualityLodLevels().Tiers[1].Preset == PresetId, "Choosing a preset stores it for the tier.");
            Require(view.Inspector.GetLogicalDescendants().OfType<TextBox>().Single(box => box.Name == "LodDistance_1_1") is { IsEnabled: false, Text: "60.0" },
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
        graph.InitializeFromSnapshot(Document(out var debris, out _));
        var provider = new ActiveGraphProvider(graph);
        string Wait(Task<string> task) { Dispatcher.UIThread.RunJobs(); return task.GetAwaiter().GetResult(); }
        using (var read = System.Text.Json.JsonDocument.Parse(Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider))))
        {
            var rows = read.RootElement.GetProperty("rows");
            Require(read.RootElement.GetProperty("bands")[0].GetProperty("bands")[0].GetDouble() == 100 && rows.GetArrayLength() == 2 &&
                rows[0].GetProperty("kind").GetString() == "draw" && rows[0].GetProperty("membership")[0].GetString() == "all" &&
                rows[0].GetProperty("children")[0].GetProperty("membership")[0].GetString() == "never" &&
                rows[1].GetProperty("kind").GetString() == "spawnableGroup" && rows[1].GetProperty("children")[0].GetProperty("name").GetString() == "Chunks",
                "libera_quality_lod reads the bands and the table's rows: " + read.RootElement.GetRawText());
        }
        Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "preset", tier: 4, presetId: PresetId.ToString()));
        Require(graph.QualityLodLevels().Tiers[4].Preset == PresetId, "action preset stores the preset.");
        Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "membership", tier: 2, nodeId: debris.Id.ToString(), membership: "0"));
        Require(DrawLevels.Membership(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!)[2].Bands.SequenceEqual([0]),
            "action membership sets a group row's LOD indices.");
        // #231: whenOff stop / hide on a group; read reports it, cards have none.
        var stopped = Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "whenOff", nodeId: debris.Id.ToString(), membership: "stop"));
        Require(DrawLevels.Stops(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!) && stopped.Contains("\"whenOff\":\"stop\""),
            "action whenOff stores Stop and read reports it: " + stopped);
        Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "whenOff", nodeId: debris.Id.ToString(), membership: "hide"));
        Require(!DrawLevels.Stops(DrawOrderEdits.Find(graph.Document.CreateSnapshot(), debris.Id)!), "action whenOff hide restores Hide.");
        var failed = false;
        try { Wait(LiberaFx.Services.Mcp.QualityLodMcpTools.QualityLod(provider, "bands", tier: 1, bands: "30, 10")); }
        catch (ModelContextProtocol.McpException) { failed = true; }
        Require(failed && graph.QualityLodLevels().Tiers[1].Bands.Count == 0, "Decreasing bands are an MCP error and change nothing.");
    }

    // Settings ▸ Project ▸ Quality and LOD: rename a tier, add a preset, save into the project settings file and read back.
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
                before.EffectiveLodPresets, before.LodTransition);
            model.DisposeStorageFiles();
        }
    }

    private static void Pump(Window window) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
}
