using System.Text;
using System.Text.Json;
using LiberaFx.Services.Mcp;

/// <summary>#466: what an AI client pays for reading (tools/list, a new node), and values in a plan: all of them, or none.</summary>
internal static partial class McpToolContractTests
{
    // Bytes. A new tool may need more: then raise it knowingly, every conversation of every client pays for it.
    private const int LongestToolList = 108_000, LongestNewParticle = 4_000;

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

    // #603: an edit that replaces the graph on the canvas keeps the graphs that no canvas shows: the scope's layers, a particle's Connect.
    private static async Task HiddenGraphsStay(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        async Task<string> Create(string kind) => (await Call("libera_graph_create_node", new { kind })).GetProperty("id").GetString()!;
        object Plan(string name) => new { nodes = new object[] { new { key = "a", kind = "Float", name, parameters = new { value = 3 } } }, connections = Array.Empty<object>(), layout = "flow" };
        await client.CallAsync("libera_graph_enter", new { nodeId = "localTopology" });
        var source = await Create("TopologySource");
        await client.CallAsync("libera_graph_up", new { });
        var particle = await Create("CpuParticle");
        var card = (await Call("libera_graph_particle_connect", new { action = "add", kind = "topology", nodeId = particle })).GetProperty("cards")[0].GetProperty("cardId").GetString()!;
        async Task Stay(string edit)
        {
            Require(Plain(await Call("libera_graph_particle_connect", new { nodeId = particle })).Contains(card, StringComparison.Ordinal), $"{edit} lost the Topology card of the particle.");
            Require(Plain(await Call("libera_graph_enter", new { nodeId = "localTopology" })).Contains(source, StringComparison.Ordinal), $"{edit} lost the Local Topology graph.");
            await client.CallAsync("libera_graph_up", new { });
        }
        await client.CallAsync("libera_graph_apply_plan", Plan("At the root"));
        await Stay("A plan with values at the root");
        await client.CallAsync("libera_graph_undo", new { });
        await Stay("Undo");
        await client.CallAsync("libera_graph_enter", new { nodeId = particle });
        await client.CallAsync("libera_graph_apply_plan", new { nodes = new object[] { new { key = "r", kind = "CpuParticleRibbonRenderer", name = "Trail", parameters = new { width = 0.7 } } }, connections = Array.Empty<object>(), layout = "flow" });
        await client.CallAsync("libera_graph_up", new { });
        await Stay("A plan with values inside the particle");
        var named = (await Call("libera_graph_create_node", new { kind = "Float", name = "Size", parameters = new { value = 2 } })).GetProperty("id").GetString();
        await Stay("A new node with values");
        await client.CallAsync("libera_graph_delete_node", new { nodeId = named });
        var group = await Create("GraphGroup");
        var number = await Create("Float");
        await client.CallAsync("libera_graph_move_into_group", new { nodeIds = new[] { number }, groupId = group });
        await Stay("Moving a node into a group");
        foreach (var node in new[] { group, particle }) await client.CallAsync("libera_graph_delete_node", new { nodeId = node });
    }

    private static async Task PlanValues(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        async Task<string> Graph() => Plain(await Call("libera_graph_read", new { childGraphs = true }));
        var old = (await Call("libera_graph_create_node", new { kind = "Float" })).GetProperty("id").GetString()!;
        var before = await Graph();

        // #600: one node with its name and values is one undo step; a wrong value creates nothing.
        await Refused(client, "libera_graph_create_node", new { kind = "FloatX3", name = "Speed", parameters = new { value = "fast", speed = 1 } },
            "Nothing was changed.", "'Speed', parameter 'value'", "has no parameter 'speed'. Its parameters: value");
        await Refused(client, "libera_graph_create_node", new { kind = "Float", name = " " }, "Node names must not be empty.");
        Require(await Graph() == before, "A refused node is not created.");
        var named = await Call("libera_graph_create_node", new { kind = "FloatX3", name = "Speed", parameters = new { value = new[] { 1, 2, 3 } }, x = 40, y = 900 });
        Require(named.GetProperty("name").GetString() == "Speed" && named.GetProperty("x").GetDouble() == 40 && Plain(named.GetProperty("parameters")).Contains("[1,2,3]", StringComparison.Ordinal),
            "A new node has its name, place and values: " + Plain(named));
        await client.CallAsync("libera_graph_undo", new { });
        Require(await Graph() == before, "One undo takes the named node back.");
        var filled = await Call("libera_graph_create_node", new { kind = "CpuParticle", name = "Sparks" });
        Require(filled.GetProperty("name").GetString() == "Sparks" && filled.GetProperty("childGraph").GetProperty("nodes").GetArrayLength() > 0, "A named particle has its graphs.");
        await client.CallAsync("libera_graph_undo", new { });
        Require(await Graph() == before, "One undo takes the named particle back.");

        object Plan(object outputs, object x, object value) => new
        {
            nodes = new object[]
            {
                new { key = "start", kind = "OnStart", name = "Start" }, new { key = "steps", kind = "Sequence", name = "Steps", parameters = new { outputs } },
                new { key = "last", kind = "Delay", name = "Last" }, new { key = "vector", kind = "FloatX3", name = "Vector", parameters = new { value = new[] { x, 2, 3 } } },
                new { key = "times", kind = "Multiply", name = "Times", parameters = new { b = 2 } }
            },
            connections = new object[]
            {
                new { sourceKey = "steps", targetKey = "last", sourcePortId = "then_3" }, new { sourceKey = "vector", targetKey = "times", targetPortId = "a" }
            },
            changes = new object[] { new { nodeId = old, parameters = new { value } } }, layout = "flow"
        };
        // One wrong value among right ones, a parameter that does not exist.
        await Refused(client, "libera_graph_apply_plan", Plan(5, 1, "warm"), "Nothing was changed.", "parameter 'value' (float), value \"warm\"");
        await Refused(client, "libera_graph_apply_plan", Plan("many", "one", 7), "'steps', parameter 'outputs'", "'vector', parameter 'value'");
        await Refused(client, "libera_graph_apply_plan", new { nodes = Array.Empty<object>(), connections = Array.Empty<object>(), changes = new object[] { new { nodeId = old, parameters = new { value = 3, speed = 1 } } } },
            "has no parameter 'speed'. Its parameters: value");
        Require(await Graph() == before, "A refused plan changes nothing, not even its right values.");

        var made = await Call("libera_graph_apply_plan", Plan(5, 1, 7));
        JsonElement Value(string key, string parameter) => made.GetProperty("nodes").EnumerateArray().Single(node => key == old ? node.GetProperty("id").GetString() == old : node.TryGetProperty("key", out var name) && name.GetString() == key)
            .GetProperty("parameters").EnumerateArray().Single(item => item.GetProperty("id").GetString() == parameter).GetProperty("value");
        Require(Value("steps", "outputs").GetInt32() == 5 && Value("vector", "value")[0].GetDouble() == 1 && Value("times", "b").GetDouble() == 2 && Value(old, "value").GetDouble() == 7,
            "The answer has the nodes with their keys and values, and the changed node.");
        Require(made.GetProperty("nodes").GetArrayLength() == 6 && made.GetProperty("connections").GetArrayLength() == 2, "The answer has what the plan made, not the whole graph.");
        Require((await Call("libera_graph_undo", new { })).GetProperty("changed").GetBoolean() && await Graph() == before, "One undo takes the plan back.");
        // With blocks: the frames and the named reroutes are part of the answer.
        made = await Call("libera_graph_apply_plan", new
        {
            nodes = new object[] { new { key = "a", kind = "Float", name = "Speed", block = "in", parameters = new { value = 4 } }, new { key = "b", kind = "Multiply", name = "Twice", block = "out", parameters = new { b = 2 } } },
            connections = new object[] { new { sourceKey = "a", targetKey = "b", targetPortId = "a" } },
            blocks = new object[] { new { key = "in", title = "Values" }, new { key = "out", title = "Result" } }
        });
        Require(made.GetProperty("nodes").GetArrayLength() == 6 && Value("a", "value").GetDouble() == 4 && Value("b", "b").GetDouble() == 2, "Values and blocks in one plan.");
        await client.CallAsync("libera_graph_undo", new { });
        await client.CallAsync("libera_graph_delete_node", new { nodeId = old });
    }
}
