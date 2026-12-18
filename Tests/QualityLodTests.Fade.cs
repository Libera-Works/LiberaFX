using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #249 LOD transition window (docs/design/quality-lod.md §8.2): the effect's transition reaches the package.
public static partial class QualityLodTests
{
    private static void Fade()
    {
        // The effect's transition: stored, validated, and in the package only when not the default.
        QualityLevels.Presets = [];
        var c = Particle("C", "[false,false,[0],true,true]");
        var graph = new GraphSnapshot([c], [])
        {
            AutoDestroyWhenIdle = false,
            LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(null, [20, 60]))
        };
        Require(!Render(graph).GetProperty(DrawLevelsLowering.Property).TryGetProperty("transition", out _),
            "The default transition (0.5 s) is not written.");
        var quick = DrawLevelsEdits.SetTransition(graph, 0.25);
        Require(quick.LodLevels!.Transition == 0.25 &&
            Render(quick).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 0.25,
            "A changed transition reaches the package.");
        Require(DrawLevels.ParseScope(DrawLevels.SerializeScope(quick.LodLevels))!.Transition == 0.25 &&
            DrawLevels.ParseScope("{\"hysteresis\":0.1,\"tiers\":[{\"bands\":[]},{\"bands\":[]},{\"bands\":[20]},{\"bands\":[]},{\"bands\":[]}]}")!
                .Transition is null,
            "The transition round-trips; a file without one uses the project's value.");
        Rejected(() => DrawLevelsEdits.SetTransition(graph, 11), "transition", "A transition over 10 s");

        // The project's window: effects without their own use it; an effect's own value overrides it.
        var saved = QualityLevels.CurrentTransition;
        try
        {
            QualityLevels.CurrentTransition = 2;
            Require(Render(graph).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 2,
                "An effect without its own transition uses the project's.");
            Require(Render(quick).GetProperty(DrawLevelsLowering.Property).GetProperty("transition").GetDouble() == 0.25,
                "An effect's own transition overrides the project's.");
            Require(DrawLevelsEdits.SetTransition(quick, null).LodLevels is not { Transition: not null },
                "Clearing the effect's transition goes back to the project's.");
        }
        finally { QualityLevels.CurrentTransition = saved; }
        var file = Path.Combine(Path.GetTempPath(), $"libera-lod-transition-{Guid.NewGuid():N}.lfxsettings");
        try
        {
            ProjectSettingsFile.Save(file, ProjectSettings.Empty with { LodTransition = 1.5 });
            Require(ProjectSettingsFile.Load(file).EffectiveLodTransition == 1.5 &&
                ProjectSettings.Empty.EffectiveLodTransition == DrawLevels.DefaultTransition,
                "The project file keeps the LOD transition; unset reads 0.5.");
            Rejected(() => ProjectSettingsFile.Save(file, ProjectSettings.Empty with { LodTransition = 12 }), "transition",
                "A project transition over 10 s");
        }
        finally { File.Delete(file); }
    }
}
