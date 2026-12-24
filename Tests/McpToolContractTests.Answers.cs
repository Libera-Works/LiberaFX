using System.Text;
using System.Text.Json;
using LiberaFx.Services.Mcp;

/// <summary>#466: what an AI client pays for reading (tools/list, a new node).</summary>
internal static partial class McpToolContractTests
{
    // Bytes. A new tool may need more: then raise it knowingly, every conversation of every client pays for it.
    private const int LongestToolList = 105_000, LongestNewParticle = 4_000;

    private static async Task ShortAnswers(LocalPreviewMcpClient client, JsonElement tools)
    {
        var size = Encoding.UTF8.GetByteCount(Plain(tools));
        Console.WriteLine($"tools/list: {tools.GetArrayLength()} tools, {size} bytes.");
        Require(size <= LongestToolList, $"tools/list has {size} bytes, more than {LongestToolList}.");
        foreach (var tool in tools.EnumerateArray())
        {
            var (name, text) = (tool.GetProperty("name").GetString()!, tool.GetProperty("description").GetString()!);
            Require(text.Length <= McpToolHelp.LongestDescription + 30, $"{name}: a description of {text.Length} characters. Put the special cases into [McpToolHelp].");
            Require(!tool.GetProperty("inputSchema").GetRawText().Contains("\"default\":null", StringComparison.Ordinal), $"{name}: an argument that may be left out needs no default null.");
            if (!text.Contains("libera_tool_help", StringComparison.Ordinal)) continue;
            Require((await client.CallAsync("libera_tool_help", new { tool = name })).Length > text.Length, $"{name}: the help has more than the list.");
        }
        Require((await client.CallAsync("libera_tool_help", new { tool = "libera_quality_lod" })).Contains("the parent rule", StringComparison.Ordinal), "The help has the special cases.");
        await Refused(client, "libera_tool_help", new { tool = "libera_quality" }, "There is no tool 'libera_quality'", "libera_quality_lod");

        // A new particle: the graph inside by name only, and the way to the rest.
        var answer = await client.CallAsync("libera_graph_create_node", new { kind = "CpuParticle" });
        Console.WriteLine($"New CPU Particle: {Encoding.UTF8.GetByteCount(answer)} bytes.");
        Require(Encoding.UTF8.GetByteCount(answer) <= LongestNewParticle, $"The answer to a new CPU Particle has {answer.Length} characters.");
        using var particle = JsonDocument.Parse(answer);
        var id = particle.RootElement.GetProperty("id").GetString();
        var inside = particle.RootElement.GetProperty("childGraph");
        var spawn = inside.GetProperty("nodes").EnumerateArray().Single(node => node.GetProperty("kind").GetString() == "CpuParticleSpawn");
        Require(inside.GetProperty("short").GetBoolean() && spawn.GetProperty("childGraph").GetProperty("nodes").GetArrayLength() > 0 && !spawn.TryGetProperty("parameters", out _), "Inside: ID, kind and name at every level.");
        JsonElement Of(string graph) => JsonDocument.Parse(graph).RootElement.GetProperty("nodes").EnumerateArray().Single(node => node.GetProperty("id").GetString() == id).GetProperty("childGraph");
        Require(Of(await client.CallAsync("libera_graph_read", new { })).TryGetProperty("short", out _), "Reading a graph names what is in its child graphs.");
        var whole = Of(await client.CallAsync("libera_graph_read", new { childGraphs = true }));
        Require(!whole.TryGetProperty("short", out _) && whole.GetProperty("nodes")[0].TryGetProperty("parameters", out _) && whole.TryGetProperty("connections", out _), "childGraphs reads everything.");
        using var entered = JsonDocument.Parse(await client.CallAsync("libera_graph_enter", new { nodeId = id }));
        Require(entered.RootElement.GetProperty("nodes").EnumerateArray().Any(node => node.GetProperty("id").GetString() == spawn.GetProperty("id").GetString() && node.TryGetProperty("x", out _)), "Entering reads the graph inside.");
        await client.CallAsync("libera_graph_up", new { });
        await client.CallAsync("libera_graph_delete_node", new { nodeId = id });
    }

    private static string Plain(JsonElement json) => JsonSerializer.Serialize(json, new JsonSerializerOptions { Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping });
}
