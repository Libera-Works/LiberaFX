namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Scene Depth (world-layers.md W7c): GPU particles read the engine's depth of what the camera
/// sees through one SceneDepth texture slot after the authored textures. The engine binds a linear view
/// depth texture there and fills the slot's four field-mapping rows: effect-to-view rows 0..2
/// (x right, y up, z forward, effect units) and (P00, P11, depth scale, 1 / width); a depth
/// scale of 0 means no depth this frame, and nothing collides.
/// </summary>
public static class GpuSceneDepth
{
    public const string SlotId = "liberafx.sceneDepth";
    public const double DefaultThickness = 0.5;

    /// <summary>Scene Depth outputs, numbered like the World Field outputs they stand in for.</summary>
    public static IReadOnlyDictionary<string, int> Outputs { get; } = new Dictionary<string, int>(StringComparer.Ordinal)
    {
        ["inside"] = 1, ["distance"] = 2, ["direction"] = 4, ["nearest"] = 7
    };

    public static IReadOnlyDictionary<string, int> CollideOutputs { get; } = new Dictionary<string, int>(StringComparer.Ordinal)
    {
        ["position"] = 0, ["velocity"] = 1, ["hit"] = 2
    };

    public static bool Valid(GpuOp op, int selector) =>
        op == GpuOp.SceneDepth ? Outputs.Values.Contains(selector) : op == GpuOp.SceneCollide && selector is >= 0 and <= 2;

    public static GpuType Type(GpuOp op, int selector) =>
        op == GpuOp.SceneDepth ? GpuWorldFields.Type(selector) : selector == 2 ? GpuType.Float : GpuType.Float3;

    public static bool Uses(GpuProgram program) =>
        program.Kernels.Any(kernel => kernel.Nodes.Any(node => node.Op is GpuOp.SceneDepth or GpuOp.SceneCollide));

    /// <summary>The texture slots of a program: its authored resources, then Scene Depth when a kernel reads it.</summary>
    public static IReadOnlyList<ResourceDeclaration> Resources(GpuProgram p) => Uses(p) ? p.Resources.Append(Slot).ToList() : p.Resources;

    public static ResourceDeclaration Slot { get; } = new() { Id = SlotId, Kind = ResourceKind.SceneDepth };

    private static IReadOnlyDictionary<string, int> Table(GpuOp op) => op == GpuOp.SceneDepth ? Outputs : CollideOutputs;

    /// <summary>"Field:output" of a Scene Depth or Collide node (DSL and node labels).</summary>
    public static string Format(GpuOp op, string field, int selector) =>
        field + ":" + (Table(op).FirstOrDefault(pair => pair.Value == selector).Key ?? selector.ToString(System.Globalization.CultureInfo.InvariantCulture));

    public static bool TryParse(GpuOp op, string text, out string field, out int selector)
    {
        var colon = text.LastIndexOf(':');
        field = (colon < 0 ? text : text[..colon]).Trim();
        var output = colon < 0 ? (op == GpuOp.SceneDepth ? "distance" : "position") : text[(colon + 1)..].Trim();
        selector = Table(op).TryGetValue(output, out var found) ? found : -1;
        return field.Length > 0 && selector >= 0;
    }
}
