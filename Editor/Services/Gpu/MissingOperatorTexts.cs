using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Gpu;

/// <summary>Why an operator of a node pack cannot be used, in the language of the editor. The converter, which the command line uses too, says it in English;
/// what it says of a refused file or a DLL stays as it is.</summary>
internal static class MissingOperatorTexts
{
    public static string Message(GpuDiagnostic diagnostic) => diagnostic.Code == "MissingOperator" ? Problem(diagnostic.Message) : diagnostic.Message;

    /// <param name="problem">What <see cref="GpuOperatorNames.MissingProblem"/> or <see cref="Models.Graph.UnknownNodes.PackProblem"/> says.</param>
    public static string Problem(string problem) => Translated(problem) ?? problem;

    private static string? Translated(string message)
    {
        if (!message.StartsWith('\'') || message.IndexOf('\'', 1) is not (> 1 and var end)) return null;
        var name = message[1..end];
        // Only what the converter says now: another message about the same operator stays.
        if (name.IndexOf('/') is not (> 0 and var slash) || GpuOperatorNames.TryParse(name, out _, out var problem) || problem != message) return null;
        return Pack(name, name[..slash]);
    }

    /// <summary>Why <paramref name="name"/>, which is of this pack, cannot be used: the pack is not there, refused or switched off. Null for every other reason.</summary>
    public static string? Pack(string name, string pack)
    {
        var text = LocalizationService.Shared;
        var refused = string.Concat(ProjectNodePacks.Found.Where(item => item.Error is not null).Select(item => " " + item.Error));
        if (ProjectNodePacks.Found.All(item => item.Pack?.Id != pack))
            return text.Get("NodePacks.Operator.NotInstalled", name, pack) + (refused.Length > 0 ? " " + text.Get("NodePacks.Operator.Refused") + refused : "");
        return ProjectNodePacks.IsUsed(pack) ? null : text.Get("NodePacks.Operator.Off", name, pack);
    }
}
