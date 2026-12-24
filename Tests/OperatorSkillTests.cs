using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Windows;
using ModelContextProtocol.Server;

internal static class OperatorSkillTests
{
    public static void Run()
    {
        var source = File.ReadAllBytes(OperatorSkillPackage.BundledSkillPath);
        var text = System.Text.Encoding.UTF8.GetString(source);
        var tools = typeof(LiberaFxMcpTools).Assembly.GetTypes()
            .SelectMany(type => type.GetMethods(BindingFlags.Public | BindingFlags.Static | BindingFlags.Instance))
            .Select(method => method.GetCustomAttribute<McpServerToolAttribute>()?.Name)
            .Where(name => name is not null).ToHashSet(StringComparer.Ordinal);
        foreach (Match match in Regex.Matches(text, @"`((?:libera_|gpu_)[a-z0-9_]+)`"))
            Require(tools.Contains(match.Groups[1].Value), $"Bundled skill documents a missing MCP tool: {match.Value}");
        VerifyBundledDocumentation();
        var root = Path.Combine(Path.GetTempPath(), "liberafx-skill-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        var localization = LocalizationService.Shared;
        var originalLanguage = localization.SelectedLanguage;
        var window = new McpWindow();
        var host = new Window { Content = window, Width = 680, Height = 670 };
        host.Show();
        try
        {
            var destination = window.FindControl<TextBox>("OperatorSkillsDirectoryBox")!;
            var replace = window.FindControl<CheckBox>("ReplaceOperatorSkillBox")!;
            var status = window.FindControl<TextBlock>("OperatorSkillStatus")!;
            var settings = JsonDocument.Parse(McpHost.ClientSettings("http://127.0.0.1:8765/mcp", "SECRET")).RootElement.GetProperty("mcpServers").GetProperty("liberafx");
            Require(settings.GetProperty("url").GetString() == "http://127.0.0.1:8765/mcp" && settings.GetProperty("headers").GetProperty("X-LiberaFx-Token").GetString() == "SECRET" &&
                window.FindControl<Button>("CopySettingsButton") is { IsVisible: true }, "The settings for a client hold the endpoint and the token.");
            destination.Text = root;
            Install(window);
            var path = Path.Combine(root, OperatorSkillPackage.SkillName, "SKILL.md");
            Require(File.ReadAllBytes(path).SequenceEqual(source), "MCP window did not install the bundled skill.");
            Install(window);
            Require(status.Text == localization.Get("OperatorSkill.Current", path) &&
                Directory.GetFiles(Path.GetDirectoryName(path)!, "SKILL.md.backup-*").Length == 0,
                "Identical installs should be idempotent and create no backups.");
            File.WriteAllText(path, "User-customized operator instructions.");
            var customized = File.ReadAllBytes(path);
            Install(window);
            Require(File.ReadAllBytes(path).SequenceEqual(customized) &&
                status.Text!.StartsWith(localization.Get("OperatorSkill.Failed", "")),
                "An update replaced customized instructions without explicit permission.");
            replace.IsChecked = true;
            Install(window);
            var backup = Directory.GetFiles(Path.GetDirectoryName(path)!, "SKILL.md.backup-*").Single();
            Require(File.ReadAllBytes(path).SequenceEqual(source) && File.ReadAllBytes(backup).SequenceEqual(customized) &&
                status.Text == localization.Get("OperatorSkill.Updated", path, backup),
                "An explicit update must install the bundled version and preserve the previous instructions.");
            var sentinel = Path.Combine(root, "unrelated.txt");
            File.WriteAllText(sentinel, "Retain unrelated files.");
            destination.Text = "relative-directory";
            Install(window);
            Require(File.ReadAllText(sentinel) == "Retain unrelated files." &&
                Directory.GetFiles(root, "*.tmp", SearchOption.AllDirectories).Length == 0,
                "Rejected installation changed unrelated files or left temporary files.");
            localization.SelectedLanguage = localization.Languages.Single(language => language.Id == "ja");
            Dispatcher.UIThread.RunJobs();
            Require(window.FindControl<Button>("InstallOperatorSkillButton")!.Content?.ToString() ==
                    localization.Get("OperatorSkill.Install") &&
                AutomationProperties.GetName(window.FindControl<IconButton>("CopyOperatorSkillPathButton")!) ==
                    localization.Get("OperatorSkill.CopyPath"),
                "Operator installation controls must update their labels and accessibility names in Japanese.");
            Console.WriteLine("Bundled operator skill tool references, UI installation, protected updates and backups passed.");
        }
        finally
        {
            host.Close();
            localization.SelectedLanguage = originalLanguage;
            Directory.Delete(root, recursive: true);
        }
    }

    // The user guides ship in Docs/ and the libera_docs_* tools list, search and read them in both languages.
    private static void VerifyBundledDocumentation()
    {
        foreach (var language in new[] { "en", "ja" })
        {
            using var list = System.Text.Json.JsonDocument.Parse(DocumentationMcpTools.List(language));
            var pages = list.RootElement.GetProperty("pages").EnumerateArray().Select(page => page.GetProperty("page").GetString()).ToArray();
            Require(pages.Contains("index") && pages.Contains("point-sets") && pages.Contains("mcp-guide") &&
                pages.All(page => page is not null && !page.StartsWith("ja/", StringComparison.Ordinal)),
                $"Bundled {language} documentation pages are missing or mixed with another language.");
            using var read = System.Text.Json.JsonDocument.Parse(DocumentationMcpTools.Read("point-sets", language));
            Require(read.RootElement.GetProperty("markdown").GetString()!.Contains("Point Set", StringComparison.Ordinal),
                $"libera_docs_read did not return the {language} Point Sets page.");
        }
        // The pictures ship too: a page that is opened from the Docs folder shows them, also without a network.
        var docs = Path.Combine(AppContext.BaseDirectory, "Docs");
        var pictures = Directory.GetFiles(docs, "*.md", SearchOption.AllDirectories).SelectMany(page =>
            Regex.Matches(File.ReadAllText(page), @"!\[[^\]]*\]\(([^)\s]+)").Select(match => (Page: page, Link: match.Groups[1].Value))).ToArray();
        var missing = pictures.Where(picture => !picture.Link.Contains("://", StringComparison.Ordinal) &&
            !File.Exists(Path.Combine(Path.GetDirectoryName(picture.Page)!, picture.Link))).Select(picture => $"{Path.GetRelativePath(docs, picture.Page)}: {picture.Link}").ToArray();
        Require(pictures.Length > 100 && missing.Length == 0, $"The bundled guides miss {missing.Length} of {pictures.Length} pictures: {string.Join(", ", missing.Take(5))}");
        using var search = System.Text.Json.JsonDocument.Parse(DocumentationMcpTools.Search("Owner Matrix"));
        Require(search.RootElement.GetProperty("results").GetArrayLength() > 0, "libera_docs_search found no Owner Matrix section.");
        foreach (var page in new[] { "../README", "..\\LiberaFx", "C:/Windows/win", "_layouts/bilingual" })
        {
            try
            {
                DocumentationMcpTools.Read(page);
                throw new InvalidOperationException($"libera_docs_read accepted a page outside the bundled list: {page}");
            }
            catch (ModelContextProtocol.McpException)
            {
            }
        }
    }

    private static void Install(McpWindow window)
    {
        var button = window.FindControl<Button>("InstallOperatorSkillButton")!;
        button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (button.IsEnabled) return;
        var frame = new DispatcherFrame();
        using var poll = DispatcherTimer.Run(() =>
        {
            if (button.IsEnabled) frame.Continue = false;
            return !button.IsEnabled;
        }, TimeSpan.FromMilliseconds(10));
        using var timeout = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromSeconds(10));
        Dispatcher.UIThread.PushFrame(frame);
        Require(button.IsEnabled, "Operator skill installation timed out.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
