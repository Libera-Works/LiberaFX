using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol.Server;

/// <summary>What every MCP tool owes its caller, asked over the real server: every tool that the
/// editor has or the guides name is in tools/list.</summary>
internal static class McpToolContractTests
{
    public static void Run() => GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(), TimeSpan.FromMinutes(2));

    private static async Task VerifyAsync()
    {
        var model = new MainViewModel();
        var reservation = new TcpListener(IPAddress.Loopback, 0);
        reservation.Start();
        var port = ((IPEndPoint)reservation.LocalEndpoint).Port;
        reservation.Stop();
        var host = new McpHost(port);
        await host.StartAsync(model.ActiveGraphProvider, model.PreviewTelemetry, model.PreviewAssets, null, model.Playback, model);
        try
        {
            using var client = new LocalPreviewMcpClient(host);
            using var listed = await client.SendAsync("tools/list");
            var tools = listed.RootElement.GetProperty("result").GetProperty("tools").EnumerateArray()
                .ToDictionary(tool => tool.GetProperty("name").GetString()!, tool => tool.Clone());
            EveryToolIsListed(tools.Keys);
        }
        finally
        {
            await host.StopAsync();
            model.DisposeStorageFiles();
        }
        Console.WriteLine("MCP tool contract PASS: every tool is listed.");
    }

    private static void EveryToolIsListed(IReadOnlyCollection<string> listed)
    {
        var written = typeof(McpHost).Assembly.GetTypes().SelectMany(type => type.GetMethods(
                BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Instance | BindingFlags.DeclaredOnly)
            .Select(method => (Class: type.Name, method.GetCustomAttribute<McpServerToolAttribute>()?.Name))).Where(tool => tool.Name is not null);
        var forgotten = written.Where(tool => !listed.Contains(tool.Name!)).Select(tool => $"{tool.Name} ({tool.Class})").ToArray();
        Require(forgotten.Length == 0, "McpHost does not register: " + string.Join(", ", forgotten));
        // Only this page: the others also name functions of the C interface, which begin with libera_ too. The operator skill has its own check.
        foreach (var page in new[] { "mcp-guide.md", "ja/mcp-guide.md" })
        {
            var text = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "Docs", page));
            var named = Regex.Matches(text, @"`((?:libera|gpu)_[a-z0-9_]+)`").Select(match => match.Groups[1].Value).Distinct().ToArray();
            Require(named.Length > 50, $"{page} names only {named.Length} tools.");
            var missing = named.Where(name => !listed.Contains(name)).ToArray();
            Require(missing.Length == 0, $"{page} names tools that are not in tools/list: {string.Join(", ", missing)}");
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
