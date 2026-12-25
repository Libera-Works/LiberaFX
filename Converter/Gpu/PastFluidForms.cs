using System.Text.Json;

namespace LiberaFx.Converter.Gpu;

/// <summary>#455: what a saved GPU state of an older preview can still have. Fluids, Flow Maps and Fields are now read by their names
/// (docs/design/past-assets.md). A member that was saved empty is passed over; one that was used is told with what to do.</summary>
public static class PastFluidForms
{
    /// <summary>For a member that is gone: nothing was lost if it was empty.</summary>
    internal static void RequireEmpty(JsonElement? value)
    {
        if (value is { } used && !(used.ValueKind == JsonValueKind.Null || used.ValueKind == JsonValueKind.Array && used.GetArrayLength() == 0))
            throw new JsonException("This member of an older preview is gone.");
    }

    /// <summary>What the state uses that is gone, or null.</summary>
    public static string? Problem(JsonElement state)
    {
        foreach (var settings in new[] { "fluid2D", "fluid3D" })
            if (Items(Member(state, settings), "worldForces").FirstOrDefault() is { ValueKind: JsonValueKind.Object } force)
                return $"an older preview saved that the Field '{Text(force, "field")}' pushes this fluid. A fluid now takes one Field in Pushed by. " +
                    Again("take the Field out of the fluid", "choose the Field in Pushed by (several Fields: add them with Composite Fields first)");
        var program = Member(state, "program");
        foreach (var resource in Items(program, "resources"))
            if (Text(resource, "kind") is "FlowMap2D" or "Field2D" || Member(resource, "flowMap").ValueKind == JsonValueKind.Object)
                return $"an older preview saved the Flow Map '{Text(resource, "id")}' in this particle. A Flow Map is now a Field. " +
                    Again("take the Flow Map and its Sample Flow Map nodes out", "add a Flow Map Field with the texture and read it by its name with the World Field node");
        foreach (var field in Items(program, "fields"))
            return $"an older preview saved that this particle samples the Field '{Text(field, "name")}'. Particles now read every Field by its name. " +
                Again("take the Sample Field and Field Inside nodes out", "read the Field by its name with the World Field node");
        return null;
    }

    private static string Again(string before, string then) => $"Open the project in the version that saved it, {before} and save. Then open it here and {then}.";
    private static JsonElement Member(JsonElement of, string name) => of.ValueKind == JsonValueKind.Object && of.TryGetProperty(name, out var value) ? value : default;
    private static IEnumerable<JsonElement> Items(JsonElement of, string name) => Member(of, name) is { ValueKind: JsonValueKind.Array } list ? list.EnumerateArray() : [];
    private static string Text(JsonElement of, string name) => Member(of, name) is { ValueKind: JsonValueKind.String } text ? text.GetString()! : "?";
}
