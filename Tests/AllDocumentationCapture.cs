/// <summary>
/// Runs all headless documentation screenshot captures into a single output directory.
/// </summary>
internal static class AllDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var staging = Path.Combine(directory, ".staging");
        Directory.CreateDirectory(staging);
        try
        {
            var suites = new (string Name, Action<string> Run)[]
            {
                ("editor", EditorDocumentationCapture.Capture),
                ("cpu-particle", CpuParticleDocumentationCapture.Capture),
                ("gpu", GpuDocumentationCapture.Capture),
                ("ribbon", RibbonDocumentationCapture.Capture),
                ("point-set", PointSetDocumentationCapture.Capture),
                ("fluid-2d", LiberaFx.Tests.Fluid2DAuthoringTests.Capture),
                ("procedural", ProceduralDocumentationCapture.Capture),
                ("noise", NoiseDocumentationCapture.Capture),
                ("feature", FeatureDocumentationCapture.Capture)
            };

            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var (name, run) in suites)
            {
                var suiteDir = Path.Combine(staging, name);
                run(suiteDir);
                foreach (var file in Directory.GetFiles(suiteDir, "*.png", SearchOption.TopDirectoryOnly))
                {
                    var fileName = Path.GetFileName(file);
                    if (!seen.Add(fileName))
                        throw new InvalidOperationException($"Duplicate documentation screenshot '{fileName}' produced by '{name}'.");
                    File.Move(file, Path.Combine(directory, fileName), overwrite: true);
                }
            }
        }
        finally
        {
            if (Directory.Exists(staging))
                Directory.Delete(staging, recursive: true);
        }
    }
}
