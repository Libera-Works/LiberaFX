namespace LiberaFx.Conversion;

/// <summary>The steps that this version of LIBERA FX has.</summary>
public static class ConversionSteps
{
    /// <summary>The first one turns version 1 into 2, the next one 2 into 3. The version of a file decides where to start.</summary>
    public static IReadOnlyList<IConversionStep> Numbered { get; } = [];

    /// <summary>Steps that find what they change by the content of a node, whatever version the file says. Until the first release there are none: every file says version 1.</summary>
    public static IReadOnlyList<IConversionStep> Practice { get; } = [];
}
