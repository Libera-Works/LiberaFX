using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>
/// #222: THIRD-PARTY-NOTICES.txt names every shipped NuGet package of the release projects with an allowed
/// license (no unknown, no GPL/LGPL/AGPL), is not stale against the restored packages, the Godot runtime's
/// notices name godot-cpp, the editor build carries the file and About > Licenses shows it.
/// </summary>
internal static class ThirdPartyNoticesTests
{
    public static void Run()
    {
        var root = RepositoryRoot();
        var manifest = JsonDocument.Parse(File.ReadAllText(Path.Combine(root, "Tools", "ThirdParty", "manifest.json"))).RootElement;
        var allowed = manifest.GetProperty("allowed").EnumerateArray().Select(item => item.GetString()!).ToHashSet();
        var excluded = manifest.GetProperty("excluded").EnumerateObject().Select(item => item.Name.ToLowerInvariant()).ToHashSet();
        foreach (var refused in new[] { "GPL", "LGPL", "AGPL" })
            Require(!allowed.Any(id => id.Contains(refused, StringComparison.OrdinalIgnoreCase)),
                $"Tools/ThirdParty/manifest.json allows a copyleft license ({refused}).");

        var restored = new SortedDictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var project in manifest.GetProperty("projects").EnumerateArray().Select(item => item.GetString()!))
        {
            var assets = Path.Combine(root, Path.GetDirectoryName(project)!, "obj", "project.assets.json");
            Require(File.Exists(assets), $"{assets} is missing (restore {project}).");
            using var document = JsonDocument.Parse(File.ReadAllText(assets));
            foreach (var target in document.RootElement.GetProperty("targets").EnumerateObject())
            foreach (var entry in target.Value.EnumerateObject())
            {
                if (entry.Value.GetProperty("type").GetString() != "package") continue;
                var parts = entry.Name.Split('/', 2);
                if (!excluded.Contains(parts[0].ToLowerInvariant())) restored[parts[0]] = parts[1];
            }
        }
        Require(restored.Count > 10, $"Only {restored.Count} restored packages were found.");

        var notices = File.ReadAllText(Path.Combine(root, "THIRD-PARTY-NOTICES.txt")).Replace("\r\n", "\n");
        var summary = SummaryLines(notices);
        foreach (var (name, version) in restored)
        {
            var line = summary.FirstOrDefault(item => item.Name.Equals(name, StringComparison.OrdinalIgnoreCase));
            Require(line.Name is not null,
                $"THIRD-PARTY-NOTICES.txt does not name {name} {version} (python Tools/Write-ThirdPartyNotices.py).");
            Require(line.Version == version,
                $"THIRD-PARTY-NOTICES.txt names {name} {line.Version}, the build restores {version} (stale; regenerate).");
            Require(allowed.Contains(line.License), $"{name} uses '{line.License}', which is not an allowed license.");
        }
        var packageLines = summary.Where(item => item.Version.Length > 0).Select(item => item.Name).ToList();
        var extra = packageLines.Where(name => !restored.ContainsKey(name)).ToList();
        Require(extra.Count == 0, "THIRD-PARTY-NOTICES.txt names packages the build no longer restores: " + string.Join(", ", extra));
        foreach (var component in new[] { "Inter font", ".NET runtime and ASP.NET Core runtime" })
            Require(summary.Any(item => item.Name == component), $"THIRD-PARTY-NOTICES.txt misses the component '{component}'.");
        Require(notices.Contains("SIL OPEN FONT LICENSE Version 1.1", StringComparison.Ordinal), "The OFL text of the Inter font is missing.");
        Require(notices.Contains("Apache License", StringComparison.Ordinal), "The Apache-2.0 text (ModelContextProtocol) is missing.");

        var godot = File.ReadAllText(Path.Combine(root, "Runtime", "Integrations", "Godot", "THIRD-PARTY-NOTICES.txt"));
        Require(godot.Contains("godot-cpp", StringComparison.Ordinal) && godot.Contains("Godot Engine contributors", StringComparison.Ordinal),
            "The Godot runtime notices must name godot-cpp with its copyright.");

        // The editor build carries the file (LiberaFx.csproj copies it), and About > Licenses shows it.
        var built = ThirdPartyNotices.Load();
        Require(built is not null && built.Contains("Avalonia", StringComparison.Ordinal),
            "THIRD-PARTY-NOTICES.txt is not next to the editor build (LiberaFx.csproj item).");
        var withRuntime = Path.Combine(Path.GetTempPath(), "liberafx-notices-" + Guid.NewGuid().ToString("N"));
        var editor = Path.Combine(withRuntime, "Editor");
        Directory.CreateDirectory(editor);
        try
        {
            File.WriteAllText(Path.Combine(editor, ThirdPartyNotices.FileName), "main notices\n");
            File.WriteAllText(Path.Combine(withRuntime, "dotnet-runtime-THIRD-PARTY-NOTICES.txt"), "runtime notices\n");
            var combined = ThirdPartyNotices.Load(editor)!;
            Require(combined.Contains("main notices") && combined.Contains("runtime notices"),
                "The release layout's runtime notices (beside LICENSE) are not appended.");
            Require(ThirdPartyNotices.Load(Path.Combine(withRuntime, "missing")) is null, "A missing file must load as null.");
        }
        finally
        {
            Directory.Delete(withRuntime, true);
        }
        VerifyAboutLicenses();
        Console.WriteLine($"Third-party notices: {restored.Count} packages, licenses {string.Join(", ", summary.Select(item => item.License).Distinct().Order())}.");
    }

    private static void VerifyAboutLicenses()
    {
        var about = new AboutWindow();
        try
        {
            about.Show();
            Dispatcher.UIThread.RunJobs();
            var button = about.FindControl<Button>("LicensesButton");
            Require(button is not null, "About has no Licenses button.");
            var licenses = new LicensesWindow();
            try
            {
                licenses.Show();
                Dispatcher.UIThread.RunJobs();
                var text = licenses.FindControl<TextBox>("NoticesText")?.Text ?? "";
                Require(text.Contains("ModelContextProtocol", StringComparison.Ordinal), "The Licenses window does not show the notices.");
                var close = licenses.GetVisualDescendants().OfType<LiberaFx.Views.Controls.IconButton>().Single();
                close.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Dispatcher.UIThread.RunJobs();
                Require(!licenses.IsVisible, "The Licenses window close button did not close it.");
            }
            finally
            {
                if (licenses.IsVisible) licenses.Close();
            }
        }
        finally
        {
            if (about.IsVisible) about.Close();
        }
    }

    private static List<(string Name, string Version, string License)> SummaryLines(string notices)
    {
        var lines = notices.Split('\n');
        var start = Array.IndexOf(lines, "Summary");
        Require(start >= 0, "THIRD-PARTY-NOTICES.txt has no Summary.");
        var result = new List<(string, string, string)>();
        var pattern = new Regex(@"^  (?<label>.+?)\s{2,}(?<license>\S+)$");
        foreach (var line in lines.Skip(start + 2))
        {
            if (line.Length == 0) break;
            var match = pattern.Match(line);
            Require(match.Success, $"Unreadable summary line: '{line}'.");
            var label = match.Groups["label"].Value.Trim();
            var space = label.LastIndexOf(' ');
            var looksVersioned = space > 0 && char.IsDigit(label[space + 1]) && !label.Contains(" runtime", StringComparison.Ordinal);
            result.Add(looksVersioned
                ? (label[..space], label[(space + 1)..], match.Groups["license"].Value)
                : (label, "", match.Groups["license"].Value));
        }
        return result;
    }

    private static string RepositoryRoot()
    {
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new DirectoryNotFoundException("LiberaFx.slnx was not found above the working directory or the test output.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
