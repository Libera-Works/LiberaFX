using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The parameters the definition loader adds to every definition with renderer cards (project renderers included):
/// the Target (post-process.md §1.2), the slot-blend override (§4), the place in the Draw Stack (sort-order.md §3),
/// the quality and LOD membership (quality-lod.md §3.2) and the bounds (bounds.md §1).
/// </summary>
internal static class RendererParameters
{
    private static readonly string[] Reserved =
        [RenderTargets.ParameterId, RenderTargets.BlendParameterId, DrawOrder.GroupParameterId, DrawOrder.OrderParameterId,
            DrawLevels.RendererParameterId, DrawLevels.OffAtParameterId,
            .. RendererBounds.ParameterIds];

    public static bool IsReserved(string id) => Reserved.Contains(id, StringComparer.Ordinal);

    public static void Add(List<NodeParameterDefinition> parameters, IReadOnlyDictionary<string, RendererCard> cards)
    {
        foreach (var reserved in Reserved)
            if (parameters.Any(parameter => parameter.Id == reserved))
                throw new InvalidDataException($"Renderer definitions must not declare the reserved parameter '{reserved}'.");
        // The Target: "" = Framebuffer, else a render target slot name.
        parameters.Add(new NodeParameterDefinition(RenderTargets.ParameterId, "Render target", "string",
            JsonSerializer.SerializeToElement("")) { Hidden = true });
        // The slot-blend override: shown in the Inspector, enabled only under a Render Texture target.
        parameters.Add(new NodeParameterDefinition(RenderTargets.BlendParameterId, "Slot blend", "string",
            JsonSerializer.SerializeToElement(""))
        {
            DisplayNameKey = "RenderTarget.Parameter.SlotBlend",
            Advanced = true,
            EnabledWhen = new NodeParameterCondition(RenderTargets.ParameterId, JsonSerializer.SerializeToElement(""), Negate: true),
            Editor = new NodeParameterEditorDefinition("choices", null, null, null,
            [
                new NodeParameterChoice("", "Slot", "RenderTarget.Blend.Slot"),
                .. RenderTargetSlot.Blends.Select(blend => new NodeParameterChoice(blend, blend, "RenderTarget.Blend." + blend))
            ])
        });
        // #130 the place in the Draw Stack: the Sort Group ("" = the scope's first) and the order inside the section.
        // The Draw Stack edits them; a new renderer gets max + 1 of its section.
        parameters.Add(new NodeParameterDefinition(DrawOrder.GroupParameterId, "Sort group", "string",
            JsonSerializer.SerializeToElement("")) { Hidden = true });
        parameters.Add(new NodeParameterDefinition(DrawOrder.OrderParameterId, "Sort order", "int",
            JsonSerializer.SerializeToElement(0)) { Hidden = true });
        // #146/#185 the card's membership per quality tier and LOD band ("" = every tier and distance). The Quality and
        // LOD screen edits it.
        parameters.Add(new NodeParameterDefinition(DrawLevels.RendererParameterId, "Quality and LOD", "string",
            JsonSerializer.SerializeToElement("")) { Hidden = true });
        // #391 the Feature Levels the card is off at ("" = none).
        parameters.Add(new NodeParameterDefinition(DrawLevels.OffAtParameterId, "Off at Feature Levels", "string",
            JsonSerializer.SerializeToElement("")) { Hidden = true });
        AddBounds(parameters, RendererBounds.IsGpuOnly(cards));
    }

    /// <summary>
    /// #133 the Bounds settings (Advanced): Auto, Fixed or Camera (#128; GPU renderers offer Fixed and Camera), the padding, and the
    /// box (centre, half size; from the owner for Fixed, from the camera for Camera), enabled unless Auto. CPU / Direct default Auto + 0.5 m, GPU Fixed 5 m + 0.
    /// </summary>
    private static void AddBounds(List<NodeParameterDefinition> parameters, bool gpu)
    {
        // The box is used by Fixed and Camera (#128), i.e. whenever the mode is not Auto.
        var fixedOnly = new NodeParameterCondition(RendererBounds.ModeParameterId, JsonSerializer.SerializeToElement(RendererBounds.Auto), Negate: true);
        NodeParameterChoice Choice(string mode) => new(mode, mode, "Bounds.Mode." + mode);
        parameters.Add(new NodeParameterDefinition(RendererBounds.ModeParameterId, "Bounds mode", "string",
            JsonSerializer.SerializeToElement(gpu ? RendererBounds.Fixed : RendererBounds.Auto))
        {
            DisplayNameKey = "Bounds.Parameter.Mode",
            Advanced = true,
            Editor = new NodeParameterEditorDefinition("choices", null, null, null,
                gpu ? [.. RendererBounds.GpuModes.Select(Choice)] : [.. RendererBounds.Modes.Select(Choice)])
        });
        parameters.Add(new NodeParameterDefinition(RendererBounds.PaddingParameterId, "Bounds padding", "float",
            JsonSerializer.SerializeToElement(gpu ? RendererBounds.GpuPadding : RendererBounds.CpuPadding))
        { DisplayNameKey = "Bounds.Parameter.Padding", Advanced = true });
        parameters.Add(new NodeParameterDefinition(RendererBounds.CenterParameterId, "Bounds center", "vector3",
            JsonSerializer.SerializeToElement(new double[] { 0, 0, 0 }))
        { DisplayNameKey = "Bounds.Parameter.Center", Advanced = true, EnabledWhen = fixedOnly });
        parameters.Add(new NodeParameterDefinition(RendererBounds.ExtentParameterId, "Bounds extent", "vector3",
            JsonSerializer.SerializeToElement(new[] { RendererBounds.GpuExtent, RendererBounds.GpuExtent, RendererBounds.GpuExtent }))
        { DisplayNameKey = "Bounds.Parameter.Extent", Advanced = true, EnabledWhen = fixedOnly });
    }
}
