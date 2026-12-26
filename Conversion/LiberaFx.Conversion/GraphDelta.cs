using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>What turns one state of a graph in the Undo history into the next one, as raw JSON: settings, nodes and wires (#417). The
/// editor's own type for it, GraphChange, knows only today's nodes.</summary>
internal static class GraphDelta
{
    /// <summary>Turns <paramref name="graph"/> into the next state, in place: nodes that stay are moved, not copied.</summary>
    public static JsonObject Apply(JsonObject graph, JsonObject change)
    {
        var next = change["settings"] is JsonObject settings ? settings.DeepClone().AsObject() : graph;
        var (nodes, wires) = (Taken(graph, "Nodes"), Taken(graph, "Connections"));
        next["Nodes"] = change["nodes"] is JsonArray nodeSteps ? new JsonArray(Steps(nodes, nodeSteps, "node").ToArray()) : new JsonArray(nodes);
        next["Connections"] = change["wires"] is JsonArray wireSteps ? new JsonArray(Steps(wires, wireSteps, "wire").ToArray()) : new JsonArray(wires);
        return next;
    }

    /// <summary>All nodes of a whole state, or those that a change brings.</summary>
    public static IEnumerable<JsonObject> NodesIn(JsonObject state, bool whole)
    {
        if (whole) return RawGraph.Nodes(state).SelectMany(RawGraph.AllNodes);
        return (state["nodes"] as JsonArray)?.OfType<JsonObject>().SelectMany(step =>
            (step["node"] is JsonObject node ? RawGraph.AllNodes(node) : []).Concat(step["child"] is JsonObject child ? NodesIn(child, false) : [])) ?? [];
    }

    private static JsonNode?[] Taken(JsonObject graph, string name)
    {
        if (graph[name] is not JsonArray items) return [];
        var taken = items.ToArray();
        items.Clear();
        return taken;
    }

    private static IEnumerable<JsonNode?> Steps(JsonNode?[] before, JsonArray steps, string name)
    {
        var used = new bool[before.Length];
        JsonNode? Old(int place)
        {
            if (used[place]) return before[place]?.DeepClone();
            used[place] = true;
            return before[place];
        }
        // All of them now: a node that is taken twice has to be copied before the first one gets a parent.
        var result = new List<JsonNode?>(before.Length + steps.Count);
        foreach (var step in steps.OfType<JsonObject>())
        {
            var from = (int?)step["from"] ?? 0;
            var item = step[name]?.DeepClone();
            if ((bool?)step["keepChild"] == true)
            {
                var old = Old(from)!.AsObject();
                var child = old["ChildGraph"]!.AsObject();
                old.Remove("ChildGraph");
                var node = item?.AsObject() ?? old;
                node["ChildGraph"] = step["child"] is JsonObject change ? Apply(child, change) : child;
                result.Add(node);
            }
            else if (item is not null) result.Add(item);
            else for (var index = 0; index < ((int?)step["count"] ?? 0); index++) result.Add(Old(from + index));
        }
        return result;
    }
}
