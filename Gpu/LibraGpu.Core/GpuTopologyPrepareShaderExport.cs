namespace LibraGpu.Core;

/// <summary>
/// Converts the internal Unity preparation source to the equivalent Unreal
/// HLSL source. This does not enable topology, supply engine bindings, or
/// represent a supported runtime capability.
/// </summary>
public static class GpuTopologyPrepareShaderExport
{
    private static readonly string[] UnityPragmas =
    [
        "#pragma kernel LibraTopologyClear",
        "#pragma kernel LibraTopologyScan",
        "#pragma kernel LibraTopologyReserve",
        "#pragma kernel LibraTopologyPlan",
        "#pragma kernel LibraTopologySeal"
    ];

    public static string EmitUnreal(string unitySource)
    {
        ArgumentNullException.ThrowIfNull(unitySource);
        var lines = unitySource.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n');
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var output = new List<string>(lines.Length);
        foreach (var line in lines)
        {
            if (line.StartsWith("#pragma kernel ", StringComparison.Ordinal))
            {
                if (!UnityPragmas.Contains(line, StringComparer.Ordinal) || !seen.Add(line))
                    throw new ArgumentException("Unexpected or duplicate topology preparation kernel.", nameof(unitySource));
            }
            else output.Add(line);
        }
        if (seen.Count != UnityPragmas.Length)
            throw new ArgumentException("Missing topology preparation kernel.", nameof(unitySource));
        return "#include \"/Engine/Public/Platform.ush\"\n" + string.Join("\n", output);
    }
}
