using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The parameters the definition loader adds to every definition with renderer cards (project renderers included):
/// the Target (post-process.md §1.2), the slot-blend override (§4) and the place in the Draw Stack (sort-order.md §3).
/// </summary>
internal static class RendererParameters
{
    private static readonly string[] Reserved =
        [RenderTargets.ParameterId, RenderTargets.BlendParameterId, DrawOrder.GroupParameterId, DrawOrder.OrderParameterId];

    public static void Add(List<NodeParameterDefinition> parameters)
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
    }
}
