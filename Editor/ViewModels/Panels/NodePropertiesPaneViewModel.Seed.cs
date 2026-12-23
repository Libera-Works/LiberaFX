using System.Globalization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #416: the effect's Use Seed (root only; docs/design/game-seed.md §3).
public sealed partial class NodePropertiesPaneViewModel
{
    public bool RootUseSeed
    {
        get => _graph.Seed.Source == SeedSource.Fixed;
        set
        {
            if (!CanEditRootWarmup || value == RootUseSeed) return;
            _graph.SetRootSeed(new(value ? SeedSource.Fixed : SeedSource.Shared));
            RaiseSeedChanged();
        }
    }

    public bool RootSeedIsRandom => !RootUseSeed;

    public string RootSeedNumber
    {
        get => _graph.Seed.Number.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootWarmup || !RootUseSeed) return;
            if (uint.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed)) _graph.SetRootSeed(new(SeedSource.Fixed, parsed));
            else _graph.ReportStatus(LocalizationService.Shared.Get("Seed.Invalid"));
            RaiseSeedChanged();
        }
    }

    public IReadOnlyList<string> RootSeedSourceOptions =>
        [LocalizationService.Shared.Get("Seed.Shared"), LocalizationService.Shared.Get("Seed.TrulyRandom")];

    /// <summary>0 Shared, 1 Truly Random; -1 while Use Seed is on.</summary>
    public int RootSeedSourceIndex
    {
        get => (int)_graph.Seed.Source - 1;
        set
        {
            if (!CanEditRootWarmup || RootUseSeed || value is not (0 or 1)) return;
            _graph.SetRootSeed(new((SeedSource)(value + 1)));
            RaiseSeedChanged();
        }
    }

    /// <summary>The Seed of a GPU Particle, which lives in its GPU state (a CPU Particle's is an ordinary parameter).</summary>
    public bool HasGpuSeed => _node is { } node && GpuParticleEditorService.IsGpu(node.Definition.Kind) && SystemSeedNumbers.IsSystem(node.Definition.Kind) &&
        _graph.Nodes.Contains(node);
    public bool CanEditGpuSeed => HasGpuSeed && !_graph.IsReadOnly && !_node!.IsLocked;

    public string GpuSeed
    {
        get => HasGpuSeed ? SystemSeedNumbers.Read(_node!.Parameters, _node.Id, _node.Definition.Kind).ToString(CultureInfo.InvariantCulture) : "";
        set
        {
            if (!CanEditGpuSeed || value == GpuSeed) return;
            if (uint.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var seed) && seed < 1u << 24)
                GpuParticleEditorService.Apply(_graph, _node!.Id, [new() { Action = "seed", Seed = seed }]);
            else _graph.ReportStatus(LocalizationService.Shared.Get("Seed.System.Invalid"));
            OnPropertyChanged(nameof(GpuSeed));
        }
    }

    private void RaiseSystemSeedChanged()
    {
        OnPropertyChanged(nameof(HasGpuSeed));
        OnPropertyChanged(nameof(CanEditGpuSeed));
        OnPropertyChanged(nameof(GpuSeed));
        OnPropertyChanged(nameof(SeedNote));
    }

    /// <summary>What a Truly Random particle system reaches: on the system the cards that read it, on such a card the system.
    /// Empty when nothing is to be said.</summary>
    public string SeedNote
    {
        get
        {
            if (_node is not { } node) return "";
            if (SystemSeedNumbers.IsSystem(node.Definition.Kind))
            {
                if (SystemSeedSetting.Of(node.Parameters) != SystemSeedSource.TrulyRandom) return "";
                var cards = SystemSeedReaders.Of(_graph.DocumentSnapshot(), node.Id);
                return cards.Count == 0 ? "" : LocalizationService.Shared.Get("Seed.System.Read", string.Join(", ", cards));
            }
            return node.Parameters?.Any(parameter => parameter.Id == "system") == true &&
                SystemSeedReaders.SourceOf(_graph.DocumentSnapshot(), node.Id) is { } system ? LocalizationService.Shared.Get("Seed.System.Reads", system) : "";
        }
    }

    private void RaiseSeedChanged()
    {
        OnPropertyChanged(nameof(RootUseSeed));
        OnPropertyChanged(nameof(RootSeedIsRandom));
        OnPropertyChanged(nameof(RootSeedNumber));
        OnPropertyChanged(nameof(RootSeedSourceIndex));
    }
}
