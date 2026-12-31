namespace LiberaFx.Conversion;

/// <summary>The steps that this version of LIBERA FX has.</summary>
public static class ConversionSteps
{
    /// <summary>The first one turns version 1 into 2, the next one 2 into 3. The version of a file decides where to start.</summary>
    public static IReadOnlyList<IConversionStep> Numbered { get; } = [];

    /// <summary>Until the RC every file says version 1: these find the old form by the content of a node. Deleted at the RC.</summary>
    public static IReadOnlyList<IConversionStep> Practice { get; } = []; // GpuKernelsToNodesStep (#562) comes in when the graphs that it makes are compiled
}
