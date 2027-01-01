using System.Net;
using System.Net.Sockets;
using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol.Server;

/// <summary>What every MCP tool owes its caller, asked over the real server: a wrong argument is answered with the reason, and every
/// tool that the editor has or the guides name is in tools/list.</summary>
internal static partial class McpToolContractTests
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
            await ShortAnswers(client, listed.RootElement.GetProperty("result").GetProperty("tools"));
            await PlanValues(client);
            await HiddenGraphsStay(client);
            await WrongArguments(client);
            await RightArguments(client);
            await RefusedEdits(client);
            await ConnectStage(client);
            await WireLostOutside(client);
            await CodeNodes(client);
            await GroupSettings(client);
        }
        finally
        {
            await host.StopAsync();
            model.DisposeStorageFiles();
        }
        Console.WriteLine("MCP tool contract PASS: every tool is listed, wrong arguments are answered with the reason.");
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

    private static async Task WrongArguments(LocalPreviewMcpClient client)
    {
        // The name: a synonym, a part of it, a slip of the pen, another case, nothing like it.
        await Refused(client, "libera_graph_list_node_types", new { search = "CPU Particle" }, "Unknown argument 'search'", "Did you mean 'query'?", "limit (a whole number)");
        await Refused(client, "libera_graph_set_parameter", new { nodeId = "x", parameter = "rate", value = 1 },
            "Unknown argument 'parameter'", "Did you mean 'parameterId'?", "Missing argument 'parameterId': expected text");
        await Refused(client, "libera_docs_search", new { query = "a", langauge = "ja" }, "Did you mean 'language'?");
        await Refused(client, "libera_docs_search", new { Query = "a" }, "Did you mean 'query'?");
        await Refused(client, "libera_docs_search", new { query = "a", zzz = 1 }, "Unknown argument 'zzz'. Arguments of this tool: query (text, required), language (text)");
        await Refused(client, "libera_graph_status", new { path = "a" }, "This tool takes no arguments.");
        // Left out, or of another type.
        await Refused(client, "libera_docs_read", new { }, "Missing argument 'page': expected text");
        await Refused(client, "libera_docs_read", new { page = 5 }, "Argument 'page' must be text, but is 5");
        await Refused(client, "libera_docs_read", new { page = (string?)null }, "Argument 'page' must be text, but is null");
        await Refused(client, "libera_graph_list_node_types", new { limit = 1.5 }, "Argument 'limit' must be a whole number, but is 1.5");
        await Refused(client, "libera_graph_list_node_types", new { summaryOnly = "maybe" }, "'summaryOnly' must be true or false, but is the text \"maybe\"");
        await Refused(client, "libera_preview_pictures", new { times = 0.5 }, "'times' must be a list, each item a number, but is 0.5");
        await Refused(client, "libera_preview_pictures", new { times = new object[] { 0.5, true } }, "'times[1]' must be a number");
        await Refused(client, "libera_preview_pictures", new { seed = 99999999999L }, "A JSON value could not be read");
        // Inside a list of objects, and all faults at once.
        await Refused(client, "libera_graph_apply_plan", new { nodes = new object[] { new { key = "a", type = "Float", name = "A" } }, connections = Array.Empty<object>() },
            "Unknown argument 'nodes[0].type'", "Did you mean 'kind'?", "Missing argument 'nodes[0].kind'");
    }

    // What worked before goes on working: a number as text, null for an optional argument, names in another case inside an object.
    private static async Task RightArguments(LocalPreviewMcpClient client)
    {
        using var page = JsonDocument.Parse(await client.CallAsync("libera_graph_list_node_types", new { query = "Particle", limit = "2", summaryOnly = (bool?)null }));
        Require(page.RootElement.GetArrayLength() == 2, "limit \"2\" gives two rows.");
        await client.CallAsync("libera_docs_read", new { page = "index", section = (string?)null, language = (string?)null });
        await client.CallAsync("libera_graph_status", new { });
        await client.CallAsync("libera_graph_apply_plan", new { nodes = new object[] { new { Key = "a", Kind = "Float", Name = "A" } }, connections = Array.Empty<object>(), layout = "flow" });
        await client.CallAsync("libera_global_game_io", new { });
    }

    // A refused edit names the wire, the ports that exist, and what stands in the way.
    private static async Task RefusedEdits(LocalPreviewMcpClient client)
    {
        async Task<string> Create(string kind) => JsonDocument.Parse(await client.CallAsync("libera_graph_create_node", new { kind })).RootElement.GetProperty("id").GetString()!;
        var first = await Create("OwnerMatrix");
        var second = await Create("OwnerMatrix");
        var draw = await Create("DirectDraw");
        await client.CallAsync("libera_graph_rename_node", new { nodeId = first, name = "First" });
        await client.CallAsync("libera_graph_connect_nodes", new { sourceId = first, targetId = draw, targetPortId = "drawMatrix" }); // the only output by itself
        await Refused(client, "libera_graph_connect_nodes", new { sourceId = second, targetId = draw, targetPortId = "drawMatrix" },
            "The target input is already connected.", "wired from 'First' (" + first, "libera_graph_disconnect_nodes");
        await Refused(client, "libera_graph_connect_nodes", new { sourceId = first, targetId = draw, targetPortId = "nowhere" },
            "The target input port does not exist.", "-> 'Direct Draw' port 'nowhere'", "Input ports of 'Direct Draw': drawMatrix");
        var parts = await Create("BreakVector4");
        draw = await Create("DirectDraw");
        await Refused(client, "libera_graph_connect_nodes", new { sourceId = parts, targetId = draw, targetPortId = "drawMatrix" },
            "The source output port does not exist.", "(no port given)", ": x, y, z, w.");
        await Refused(client, "libera_graph_apply_plan", new
        {
            nodes = new object[] { new { key = "parts", kind = "BreakVector4", name = "Parts" }, new { key = "sum", kind = "Add", name = "Sum" } },
            connections = new object[] { new { sourceKey = "parts", targetKey = "sum", targetPortId = "a", sourcePortId = "value" } }, layout = "flow"
        }, "The source output port does not exist.", "Wire: 'parts' port 'value' -> 'sum' port 'a'", "Output ports of 'parts': x, y, z, w.");
        await Refused(client, "libera_graph_create_node", new { kind = "ImageNoise" }, "Noise");
        await Refused(client, "libera_graph_enter", new { nodeId = first }, "'First' (OwnerMatrix) cannot be entered", "no graph inside");
        await Refused(client, "libera_graph_enter", new { nodeId = await Create("Comment") }, "it is a comment");
        var declaration = await Create("NamedRerouteDeclaration");
        var usage = await Create("NamedRerouteUsage");
        foreach (var node in new[] { declaration, usage })
            await client.CallAsync("libera_graph_set_parameter", new { nodeId = node, parameterId = "name", value = "Colours" });
        await Refused(client, "libera_graph_delete_node", new { nodeId = declaration }, "Named Reroute 'Colours' is still read by 1 usage nodes: " + usage);
        await client.CallAsync("libera_graph_delete_node", new { nodeId = usage });
        await client.CallAsync("libera_graph_delete_node", new { nodeId = declaration });
    }

    // #469: the cards of a particle's Connect, in their order, with the way out of a Constraint without links.
    private static async Task ConnectStage(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        var particle = (await Call("libera_graph_create_node", new { kind = "CpuParticle" })).GetProperty("id").GetString()!;
        async Task<JsonElement[]> Cards(object arguments) => (await Call("libera_graph_particle_connect", arguments)).GetProperty("cards").EnumerateArray().ToArray();
        Require((await Cards(new { nodeId = particle })).Length == 0, "A new particle joins nothing.");
        var alone = await Cards(new { nodeId = particle, action = "add", kind = "constraint" });
        Require(alone.Single().GetProperty("problem").GetString() == "NoTopology", "A Constraint alone has no links.");
        var id = alone[0].GetProperty("cardId").GetString();
        var repaired = await Cards(new { nodeId = particle, action = "repair", cardId = id });
        Require(repaired.Length == 2 && repaired[0].GetProperty("topologies")[0].GetString() == "Links" && repaired[1].GetProperty("links")[0].GetString() == "Links" &&
            repaired[1].GetProperty("problem").ValueKind == JsonValueKind.Null, "repair puts a Topology above it.");
        var below = await Cards(new { nodeId = particle, action = "move", cardId = id, index = 0 });
        Require(below[0].GetProperty("problem").GetString() == "Below" && below[0].GetProperty("problemTopology").GetString() == "Links", "A Constraint above its Topology says so.");
        await Refused(client, "libera_graph_particle_connect", new { nodeId = particle, action = "remove", cardId = particle }, "cardId must be a card");
        await client.CallAsync("libera_graph_enter", new { nodeId = particle });
        Require((await Call("libera_graph_enter", new { nodeId = id })).GetProperty("nodes").EnumerateArray().Single().GetProperty("kind").GetString() == "CpuParticleConstraintSolver",
            "libera_graph_enter opens a card.");
        Require((await Cards(new { action = "remove", cardId = id })).Length == 1, "Without nodeId it is the particle of the open graph.");
        await client.CallAsync("libera_graph_up", new { }); // the open card is gone, so this is the particle's level
        await client.CallAsync("libera_graph_delete_node", new { nodeId = particle });
    }

    // #612: a Code node by its text: made, changed with the wires kept, refused with the line of each mistake, read, and as a part of a plan.
    private static async Task CodeNodes(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        string Id(JsonElement answer, string side, string name) => answer.GetProperty(side).EnumerateArray().Single(pin => pin.GetProperty("name").GetString() == name).GetProperty("id").GetString()!;
        var made = await Call("libera_graph_set_code", new { name = "Fade", code = "// out at the end\nAge : input Scalar = 0\noutput Left = Age > 1 ? 0 : 1 - Age" });
        var node = made.GetProperty("nodeId").GetString()!;
        var age = (await Call("libera_graph_create_node", new { kind = "Float" })).GetProperty("id").GetString()!;
        await client.CallAsync("libera_graph_connect_nodes", new { sourceId = age, targetId = node, targetPortId = Id(made, "inputs", "Age") });
        await Refused(client, "libera_graph_set_code", new { nodeId = node, code = "Age : input Scalar = 0\na = clmp(Age)\noutput Left = a + b" },
            "nothing was changed", "line 2, column 5", "clamp", "line 3, column 19");
        await Refused(client, "libera_graph_set_code", new { nodeId = age, code = "output a = 1" }, "is no Code node");
        var same = await Call("libera_graph_set_code", new { nodeId = node, code = "Age : input Scalar = 0\nLife : input Scalar = 2\noutput Left = 1 - Age / Life" });
        Require(!same.TryGetProperty("lostWires", out _) && Id(same, "inputs", "Age") == Id(made, "inputs", "Age"), "A pin with the same name keeps its ID and its wire.");
        var lost = await Call("libera_graph_set_code", new { nodeId = node, code = "output Left = 1" });
        Require(lost.GetProperty("lostWires").GetArrayLength() == 1, "The wire whose pin is gone is named.");
        await client.CallAsync("libera_graph_undo", new { });
        var read = (await Call("libera_graph_read", new { })).GetProperty("nodes").EnumerateArray().Single(item => item.GetProperty("id").GetString() == node).GetProperty("childGraph");
        Require(read.GetProperty("code").GetString()!.EndsWith("1 - Age / Life", StringComparison.Ordinal) && !read.TryGetProperty("nodes", out _), "Reading gives the text, not its nodes: " + read);
        await client.CallAsync("libera_graph_apply_plan", new
        {
            nodes = new object[] { new { key = "t", kind = "Float", name = "Now" }, new { key = "c", name = "Wave", kind = "GraphGroup", code = "T : input Scalar\noutput Up = sin(T)" }, new { key = "s", kind = "Add", name = "Sum" } },
            connections = new object[] { new { sourceKey = "t", targetKey = "c", targetPortId = "T" }, new { sourceKey = "c", sourcePortId = "Up", targetKey = "s", targetPortId = "a" } }, layout = "flow"
        });
        await Refused(client, "libera_graph_apply_plan", new
        {
            nodes = new object[] { new { key = "c", name = "Wave", kind = "GraphGroup", code = "output Up = sin(" } }, connections = Array.Empty<object>(), layout = "flow"
        }, "line 1, column");
        await client.CallAsync("libera_graph_undo", new { });
    }

    // Deleting the only sample of a texture inside a material removes the wire to it in the parent graph: the answer, the status and the compiler say so.
    private static async Task WireLostOutside(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        async Task<string> Create(string kind) => (await Call("libera_graph_create_node", new { kind })).GetProperty("id").GetString()!;
        await client.CallAsync("libera_graph_apply_plan", new
        {
            nodes = new object[] { new { key = "t", kind = "ProceduralTexture", name = "Flame picture" }, new { key = "m", kind = "ProceduralMaterial", name = "Flame look" },
                new { key = "d", kind = "DirectDraw", name = "Draw" } },
            connections = Array.Empty<object>(), layout = "flow"
        });
        var nodes = (await Call("libera_graph_read", new { })).GetProperty("nodes").EnumerateArray().ToArray();
        string Id(string name) => nodes.Last(node => node.GetProperty("name").GetString() == name).GetProperty("id").GetString()!;
        var (texture, material, draw) = (Id("Flame picture"), Id("Flame look"), Id("Draw"));
        var sample = (await Call("libera_graph_enter", new { nodeId = material })).GetProperty("nodes").EnumerateArray() // a new material brings one
            .Single(node => node.GetProperty("kind").GetString() == "ImageTextureSample").GetProperty("id").GetString()!;
        await client.CallAsync("libera_graph_up", new { });
        await client.CallAsync("libera_graph_connect_nodes", new { sourceId = texture, targetId = material, targetPortId = "texture0" });
        var pin = (await Call("libera_graph_describe_node_ports", new { nodeId = draw })).GetProperty("inputPorts").EnumerateArray()
            .First(port => port.GetProperty("name").GetString()!.Contains("Material", StringComparison.Ordinal)).GetProperty("id").GetString();
        await client.CallAsync("libera_graph_connect_nodes", new { sourceId = material, targetId = draw, targetPortId = pin });
        async Task<string> Problems() => (await Call("libera_graph_status", new { })).GetProperty("problems").GetRawText();
        Require(!(await Problems()).Contains("Flame look samples", StringComparison.Ordinal), "A wired texture is no problem.");
        await client.CallAsync("libera_graph_enter", new { nodeId = material });
        var lost = (await Call("libera_graph_delete_node", new { nodeId = sample })).GetProperty("removedOuterWires");
        Require(lost.GetArrayLength() == 1 && lost[0].GetProperty("sourceName").GetString() == "Flame picture" && lost[0].GetProperty("targetPortId").GetString() == "texture0",
            "The answer names the wire that went in the parent graph: " + lost.GetRawText());
        Require(!(await Call("libera_graph_delete_node", new { nodeId = await Create("ImageConstant") })).TryGetProperty("removedOuterWires", out _), "The next edit removed no wire outside.");
        await Create("ImageTextureSample");
        await client.CallAsync("libera_graph_up", new { });
        var problems = await Problems();
        Require(problems.Contains("Flame look samples texture 0", StringComparison.Ordinal), "The status names the material without a texture: " + problems);
    }

    // The settings of a locked module are read from describe_group and set without the internals of a curve key.
    private static async Task GroupSettings(LocalPreviewMcpClient client)
    {
        async Task<JsonElement> Call(string tool, object arguments) { using var answer = JsonDocument.Parse(await client.CallAsync(tool, arguments)); return answer.RootElement.Clone(); }
        async Task<(string Node, JsonElement[] Settings)> Insert(string moduleId)
        {
            var node = (await Call("libera_graph_insert_module", new { moduleId, x = 0, y = 0 })).GetProperty("id").GetString()!;
            return (node, (await Call("libera_graph_describe_group", new { nodeId = node })).GetProperty("settings").EnumerateArray().ToArray());
        }
        var (timeline, settings) = await Insert("37000000-0000-4000-8000-000000000001");
        var loops = settings.Single(item => item.GetProperty("name").GetString() == "Loop Count");
        Require(settings.Length == 5 && loops.GetProperty("editor").GetString() == "parameter" && loops.GetProperty("value").ValueKind == JsonValueKind.Number &&
            !loops.GetProperty("isOwnValue").GetBoolean(), "A module lists its settings with their values: " + loops.GetRawText());
        await client.CallAsync("libera_graph_set_group_instance_value", new { nodeId = timeline, exposedItemId = loops.GetProperty("exposedItemId").GetString(), value = 7 });
        loops = (await Call("libera_graph_describe_group", new { nodeId = timeline })).GetProperty("settings").EnumerateArray().Single(item => item.GetProperty("name").GetString() == "Loop Count");
        Require(loops.GetProperty("value").GetDouble() == 7 && loops.GetProperty("isOwnValue").GetBoolean(), "The present value is the own one: " + loops.GetRawText());
        await Refused(client, "libera_graph_enter", new { nodeId = timeline }, "locked", "libera_graph_describe_group");
        await Refused(client, "libera_graph_set_group_instance_value", new { nodeId = timeline, exposedItemId = Guid.NewGuid(), value = 1 }, "'Start / Loop / End' has no exposed item", "libera_graph_describe_group");
        var curve = new { keys = new object[] { new { timeSeconds = 0, value = 0, interpolation = "Linear" }, new { timeSeconds = 1, value = 2, interpolation = "Cubic", inSlope = 1 } } };
        foreach (var (module, value) in new (string, object)[] { ("29000000-0000-4000-8000-000000000004", curve), ("29000000-0000-4000-8000-000000000005", new[] { curve, curve }) })
        {
            var (node, items) = await Insert(module);
            await client.CallAsync("libera_graph_set_group_instance_value", new { nodeId = node, exposedItemId = items.Single().GetProperty("exposedItemId").GetString(), value });
            Require((await Call("libera_graph_describe_group", new { nodeId = node })).GetProperty("settings")[0].GetRawText().Replace(" ", "", StringComparison.Ordinal).Contains("\"TimeSeconds\":1", StringComparison.OrdinalIgnoreCase),
                "A curve without IDs is taken.");
        }
    }

    private static async Task Refused(LocalPreviewMcpClient client, string tool, object arguments, params string[] reasons)
    {
        string answer;
        try { answer = "It was accepted: " + (await client.CallAsync(tool, arguments))[..20]; }
        catch (InvalidOperationException ex) { answer = ex.Message; }
        foreach (var reason in reasons)
            Require(answer.Contains(reason, StringComparison.Ordinal), $"{tool} {JsonSerializer.Serialize(arguments)} should say \"{reason}\". It says: {answer}");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
