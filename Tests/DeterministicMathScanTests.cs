using System.Text.RegularExpressions;

namespace LiberaFx.Tests;

/// <summary>#144: results must not depend on the C library or the GPU vendor. Core uses liberafx::math::deterministic
/// (or fast) instead of std::sin/cos/exp/log/pow/atan2/hypot/cbrt..., and every .lsl calls LiberaMath.lsl
/// (LiberaMathSin, LiberaMathFSin ...) instead of the hardware sin/cos/exp/log/pow/atan2. A new use fails here.</summary>
internal static partial class ShaderSdkTests
{
    private static readonly Regex CoreLibraryMath =
        new(@"\bstd::(sin|cos|tan|asin|acos|atan|atan2|sinh|cosh|tanh|exp|exp2|expm1|log|log2|log10|log1p|pow|hypot|cbrt)\s*\(|\b(sinf|cosf|tanf|expf|logf|powf|atan2f)\s*\(");
    private static readonly Regex ShaderHardwareMath =
        new(@"(^|[^A-Za-z0-9_.])(sin|cos|tan|asin|acos|atan|atan2|sinh|cosh|tanh|exp|exp2|log|log2|log10|pow|sincos)\s*\(");

    private static void DeterministicMathScan(string root)
    {
        var offenders = new List<string>();
        foreach (var file in Directory.EnumerateFiles(Path.Combine(root, "Runtime/Core"), "*.*", SearchOption.AllDirectories)
                     .Where(path => path.EndsWith(".cpp", StringComparison.Ordinal) || path.EndsWith(".h", StringComparison.Ordinal))
                     .Where(path => Path.GetFileName(path) is not ("LbDeterministicMath.cpp" or "LbFastMath.cpp")))
            Scan(file, CoreLibraryMath, offenders);
        foreach (var file in Directory.EnumerateFiles(Path.Combine(root, "Runtime/Shared/Shaders"), "*.lsl", SearchOption.AllDirectories)
                     .Where(path => Path.GetFileName(path) != "LiberaMath.lsl"))
            Scan(file, ShaderHardwareMath, offenders);
        Require(offenders.Count == 0, "Core and .lsl use the deterministic math only (#144):\n" + string.Join('\n', offenders));
    }

    private static void Scan(string file, Regex pattern, List<string> offenders)
    {
        var lines = File.ReadAllLines(file);
        for (var index = 0; index < lines.Length; index++)
        {
            var code = lines[index];
            var comment = code.IndexOf("//", StringComparison.Ordinal);
            if (comment >= 0) code = code[..comment];
            if (pattern.IsMatch(code)) offenders.Add($"{file}:{index + 1}: {lines[index].Trim()}");
        }
    }
}
