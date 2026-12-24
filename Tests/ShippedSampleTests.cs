/// <summary>#437: the two effects that every plugin ships in its sample of effects in animations (docs/design/clips.md) are
/// what the converter makes of their projects today. Unreal's lie inside an asset, byte by byte.</summary>
internal static class ShippedSampleTests
{
    public static void Run()
    {
        var root = GodotPackagePreviewTests.FindRepositoryRoot();
        var work = Directory.CreateTempSubdirectory("shipped-samples-").FullName;
        try
        {
            var old = new List<string>();
            var projects = Directory.CreateDirectory(Path.Combine(work, "projects")).FullName;
            string[] effects = ["SwordTrail", "FootstepDust"];
            foreach (var effect in effects)
                File.Copy(Path.Combine(root, "Editor/Assets/Samples", effect + ".lfxproj"), Path.Combine(projects, effect + ".lfxproj"));
            NodePackSampleTests.Converter(0, "batch", projects, Path.Combine(work, "packages"));
            foreach (var effect in effects)
                foreach (var (engine, shipped) in new[]
                {
                    ("godot", $"Plugins/Godot/samples/animations/{effect}.lfxp"),
                    ("unity", $"Plugins/Unity/Samples~/EffectsInAnimations/{effect}.lfxp"),
                    ("unreal", $"Plugins/Unreal/LiberaRuntimeForUnreal/Content/Samples/Animations/FX_{effect}.uasset"),
                })
                {
                    var package = File.ReadAllBytes(Path.Combine(work, "packages", $"{effect}.{engine}.lfxp"));
                    var file = File.ReadAllBytes(Path.Combine(root, shipped));
                    if (engine == "unreal" ? file.AsSpan().IndexOf(package) < 0 : !file.AsSpan().SequenceEqual(package)) old.Add(shipped);
                }
            if (old.Count > 0)
                throw new InvalidOperationException($"Older than their projects: {string.Join(", ", old)}. Write them again: Unreal with " +
                    "Tools/Write-UnrealClipSample.py; for Godot and Unity copy the converted package there (docs/design/clips.md).");
            Console.WriteLine("PASS shipped samples: the effects in the plugins are what their projects convert to");
        }
        finally { Directory.Delete(work, recursive: true); }
    }
}
