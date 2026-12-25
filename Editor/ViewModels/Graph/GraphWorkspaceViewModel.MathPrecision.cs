using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #361: a card of Sin, Pow and the like says which formula it uses, and where that is set.
public sealed partial class GraphWorkspaceViewModel
{
    internal void RefreshMathPrecision()
    {
        RefreshOnEveryLevel(static node => node.RefreshMathPrecision());
    }
}

public sealed partial class GraphNodeViewModel
{
    internal void RefreshMathPrecision()
    {
        if (!MathPrecision.IsNode(BaseDefinition.Kind)) return;
        foreach (var parameter in InlineParameters) parameter.Refresh();
        OnPropertyChanged(nameof(AdvancedSummary));
    }

    /// <summary>"Precision: Fast (project setting)", or null for another node.</summary>
    private string? MathPrecisionSummary()
    {
        if (!MathPrecision.IsNode(BaseDefinition.Kind)) return null;
        var own = GetParameterValue(Definition.Parameters.First(parameter => parameter.Id == MathPrecision.ParameterId)).GetString() ?? "";
        return LocalizationService.Shared.Get(own.Length == 0 ? "ScalarMath.Precision.FromProject" : "ScalarMath.Precision.OnNode",
            MathPrecisionName(own.Length == 0 ? MathPrecision.Current : own));
    }

    internal static string MathPrecisionName(string precision) =>
        LocalizationService.Shared.Get(precision == MathPrecision.Exact ? "ScalarMath.Precision.Exact" : "ScalarMath.Precision.Fast");
}
