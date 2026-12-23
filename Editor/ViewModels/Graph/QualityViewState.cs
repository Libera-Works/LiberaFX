using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// #391 (docs/design/target-renderers.md §15): the quality levels checked in the Outliner. It belongs to the window: no file, no export and no
/// undo step knows it. All levels are checked at first; with nothing checked the view is as with all. A node that is off at every level is half
/// transparent in both cases.
/// </summary>
public sealed class QualityViewState
{
    // By tier slot. What was switched off, so that a level the project adds later is checked.
    private int _unchecked;
    private string _shown = "";

    public event EventHandler? Changed;

    public QualityViewState() => _shown = Shown();

    /// <summary>The tier slots the project uses.</summary>
    public IReadOnlyList<int> Levels => QualityLevels.UsedTiers();
    public bool IsChecked(int level) => (_unchecked & 1 << level) == 0;
    /// <summary>True: every level is checked; false: none; null: some.</summary>
    public bool? AllChecked => Levels.Count(IsChecked) is var count && count == Levels.Count ? true : count == 0 ? false : null;
    /// <summary>Some levels are left out: the drop-down looks pressed.</summary>
    public bool IsActive => AllChecked is null;
    /// <summary>The checked levels as bits; every level of the project when none is checked.</summary>
    public int Mask => IsActive ? Bits(Levels.Where(IsChecked)) : EveryLevel;
    /// <summary>Every level the project uses, as bits.</summary>
    public int EveryLevel => Bits(Levels);
    /// <summary>The names of the checked levels while the view is active.</summary>
    public IReadOnlyList<string> Names => IsActive ? [.. Levels.Where(IsChecked).Select(level => QualityLevels.Tiers[level].Name)] : [];

    public void SetChecked(int level, bool value) => Set(value ? _unchecked & ~(1 << level) : _unchecked | 1 << level);
    public void SetAll(bool value) => Set(value ? 0 : (1 << QualityLevels.TierCount) - 1);
    public void ShowOnly(int level) => Set((1 << QualityLevels.TierCount) - 1 & ~(1 << level));

    /// <summary>The project may have renamed its levels, or use others.</summary>
    internal void RefreshLevels()
    {
        if (_shown == Shown()) return;
        Raise();
    }

    private static int Bits(IEnumerable<int> levels) => levels.Aggregate(0, (mask, level) => mask | 1 << level);

    private void Set(int value)
    {
        if (value == _unchecked) return;
        _unchecked = value;
        Raise();
    }

    private void Raise()
    {
        _shown = Shown();
        Changed?.Invoke(this, EventArgs.Empty);
    }

    private static string Shown() => string.Join('\n', QualityLevels.UsedTiers().Select(level => level + QualityLevels.Tiers[level].Name));
}
