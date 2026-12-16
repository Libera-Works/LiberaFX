using System.Globalization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>A budget group's totals against its limits (ulong.MaxValue = unlimited) at the frame the row describes.</summary>
public sealed record StatisticsBudgetGroup(string Name, ulong[] Used, ulong[] Limits, uint Hidden, uint Stopped);

/// <summary>
/// #233 (docs/design/quality-lod.md §8.3): the effect's budget settings and its costs, and, when the measurement ran with
/// a runtime profile, what the budget made of the instance: the frames it ran, was hidden or stopped, the limit behind
/// it, and the world's and its group's totals against their limits (at the first reduced frame, else the last frame).
/// Budgets are opt-in: without a profile, or with one that sets no numbers, nothing is limited.
/// </summary>
public sealed record StatisticsBudget(EffectBudget Settings, ulong PeakCpuParticles, bool ProfileUsed, int Tier,
    int RunFrames, int HiddenFrames, int StoppedFrames, double FirstReducedSeconds, string Reason, ulong[] Costs,
    ulong[] WorldUsed, ulong[] WorldLimits, StatisticsBudgetGroup? Group)
{
    public static readonly string[] CostNames = ["effects", "cpuParticles", "gpuParticles"];
    public static readonly string[] Reasons =
        ["none", "worldEffects", "worldCpuParticles", "worldGpuParticles", "groupEffects", "groupCpuParticles", "groupGpuParticles"];
    private static readonly string[] TierNames = ["Low", "Medium", "High", "Ultra", "Cinematic"];

    public bool Limited => WorldLimits.Any(limit => limit != ulong.MaxValue) ||
                           Group?.Limits.Any(limit => limit != ulong.MaxValue) == true;
    public bool Reduced => HiddenFrames + StoppedFrames > 0;

    public static string Limit(ulong value) => value == ulong.MaxValue ? "unlimited" : value.ToString(CultureInfo.InvariantCulture);

    /// <summary>Plain text lines for the Preview panel.</summary>
    public IEnumerable<string> Lines()
    {
        // Opt-in: an effect with default settings measured without a profile adds no budget lines.
        if (!ProfileUsed && Settings.IsDefault) yield break;
        var settings = $"Budget: group {(string.IsNullOrEmpty(Settings.Group) ? "(none)" : Settings.Group)}, priority " +
                       $"{Settings.Priority.ToString(CultureInfo.InvariantCulture)}, when over {Settings.WhenOver}; costs 1 effect, " +
                       $"peak {PeakCpuParticles.ToString(CultureInfo.InvariantCulture)} CPU particles (GPU slots: engines)";
        yield return settings;
        if (!ProfileUsed)
        {
            yield return "  No runtime profile: every limit is unlimited, nothing is hidden or stopped.";
            yield break;
        }
        var tier = Tier is >= 0 and < 5 ? TierNames[Tier] : Tier.ToString(CultureInfo.InvariantCulture);
        if (!Limited)
        {
            yield return "  Profile: no budget numbers, every limit is unlimited; it ran every frame.";
            yield break;
        }
        yield return Reduced
            ? string.Format(CultureInfo.InvariantCulture, "  Profile ({0}): ran {1}, hidden {2}, stopped {3} frames; reduced from {4:0.00} s: over {5}",
                tier, RunFrames, HiddenFrames, StoppedFrames, FirstReducedSeconds, ReasonText())
            : $"  Profile ({tier}): ran all {RunFrames} frames within the budget.";
        yield return "  World: " + Totals(WorldUsed, WorldLimits);
        if (Group is { } group)
            yield return $"  Group {group.Name}: " + Totals(group.Used, group.Limits) +
                         (group.Hidden + group.Stopped > 0 ? $" (hidden {group.Hidden}, stopped {group.Stopped})" : "");
        else if (!string.IsNullOrEmpty(Settings.Group))
            yield return $"  Group {Settings.Group}: the profile sets no limits for it (unlimited).";
    }

    /// <summary>"group Ambient cpuParticles (812 of 500)": the limit and the instance's count against it.</summary>
    public string ReasonText()
    {
        var index = Array.IndexOf(Reasons, Reason);
        if (index <= 0) return Reason;
        var cost = (index - 1) % 3;
        var limits = index <= 3 ? WorldLimits : Group?.Limits;
        var scope = index <= 3 ? "world" : "group " + (Group?.Name ?? Settings.Group);
        return $"{scope} {CostNames[cost]} ({Costs[cost].ToString(CultureInfo.InvariantCulture)} of " +
               (limits is null ? "?" : Limit(limits[cost])) + ")";
    }

    private static string Totals(ulong[] used, ulong[] limits) => string.Join(", ", CostNames.Select((name, k) =>
        $"{name} {used[k].ToString(CultureInfo.InvariantCulture)} of {Limit(limits[k])}"));

    /// <summary>The JSON shape of libera_statistics' "budget".</summary>
    public object Describe() => new
    {
        group = Settings.Group, priority = Settings.Priority, whenOver = Settings.WhenOver,
        costs = new { effects = 1, peakCpuParticles = PeakCpuParticles },
        profileUsed = ProfileUsed, limited = Limited, tier = Tier,
        runFrames = RunFrames, hiddenFrames = HiddenFrames, stoppedFrames = StoppedFrames,
        firstReducedSeconds = Reduced ? FirstReducedSeconds : (double?)null,
        reason = Reason, reasonText = Reduced ? ReasonText() : null,
        world = ProfileUsed ? Usage(WorldUsed, WorldLimits) : null,
        budgetGroup = Group is null ? null : new { name = Group.Name, usage = Usage(Group.Used, Group.Limits), hidden = Group.Hidden, stopped = Group.Stopped }
    };

    private static object Usage(ulong[] used, ulong[] limits) => CostNames.Select((name, k) => new
    {
        cost = name, used = used[k], limit = limits[k] == ulong.MaxValue ? null : (ulong?)limits[k]
    }).ToArray();

    /// <summary>Folds the per-frame snapshots of a measurement into the row.</summary>
    internal sealed class Collector(EffectBudget settings, bool profileUsed)
    {
        private int _run, _hidden, _stopped;
        private double _first = -1;
        private NativeBudgetSnapshot? _shown;
        private ulong _peak;

        public void Add(NativeBudgetSnapshot? snapshot, double time, ulong cpuParticles)
        {
            _peak = Math.Max(_peak, cpuParticles);
            if (snapshot is null) { ++_run; return; }
            if (snapshot.State == 0) ++_run;
            else if (snapshot.State == 1) ++_hidden;
            else ++_stopped;
            if (snapshot.State != 0 && _first < 0)
            {
                _first = time;
                _shown = snapshot;
            }
            else if (_first < 0) _shown = snapshot;
        }

        public StatisticsBudget Build()
        {
            var shown = _shown;
            var unlimited = new[] { ulong.MaxValue, ulong.MaxValue, ulong.MaxValue };
            var group = shown?.Groups.FirstOrDefault(item => item.Name == settings.Group);
            return new(settings, _peak, profileUsed, (int)(shown?.Tier ?? 2), _run, _hidden, _stopped, Math.Max(_first, 0),
                Reasons[Math.Min((int)(shown?.Reason ?? 0), Reasons.Length - 1)], shown?.Costs ?? [1, _peak, 0],
                shown?.WorldUsed ?? [0, 0, 0], shown?.WorldLimits ?? unlimited,
                group is null ? null : new(group.Name, group.Used, group.Limits, group.Hidden, group.Stopped));
        }
    }
}
