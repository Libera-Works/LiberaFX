using Avalonia;
using Avalonia.Media;
using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.ViewModels.Graph;

// Ports: effective input and output ports, renderer labels.
public sealed partial class GraphNodeViewModel
{
    public IReadOnlyList<GraphInputPortDefinition> InputPorts
    {
        get
        {
            IReadOnlyList<GraphInputPortDefinition> ports = Definition.InputPorts ?? [];
            if (ports.Any(port => port.DisplayNameKey is not null))
                ports = ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name), Hint = LocalizationService.Shared.GetNodeHint(port.DisplayNameKey, port.Hint) }).ToArray();
            if (Definition.PixelOperator is not null || BaseDefinition.Kind.Value == "ImageResult")
                return ports.Select(port => port with { Hint = WithType(port.Hint, port.PortType) }).ToArray();
            if (CpuParticleSchema.IsContainer(BaseDefinition.Kind) && ChildGraph is { } child)
            {
                ports = ports.Select(port =>
                {
                    var boundary = child.Nodes.FirstOrDefault(node =>
                        CpuParticleSchema.IsRendererInput(node.Kind) &&
                        CpuParticleSchema.PortId(node.Id) == port.Id);
                    var edge = boundary is null ? null : child.Connections.FirstOrDefault(item =>
                        item.SourceNodeId == boundary.Id);
                    var draw = edge is null ? null : child.Nodes.FirstOrDefault(node =>
                        node.Id == edge.TargetNodeId && CpuParticleSchema.IsRenderer(node.Kind));
                    if (draw is null || edge!.TargetPortId is not ("material" or "model")) return port;
                    var pin = edge.TargetPortId == "model" ? "Model" : LocalizationService.Shared.Get("SharedRibbon.Material");
                    return port with { Name = $"{CpuRendererLabel(child, draw)}: {pin}" };
                }).ToArray();
            }
            if (BaseDefinition.Kind == GraphNodeKind.GraphGroup && ChildGraph is { } group && group.Connections.Count > 0)
            {
                // #360: a pin without a wire says which card inside gives its value.
                ports = ports.Select(port =>
                {
                    var input = group.Nodes.FirstOrDefault(node => GroupBoundarySchema.IsInput(node.Kind) && GroupBoundarySchema.InputPortId(node.Id) == port.Id);
                    var source = input is null || IsWired(port.Id) || HasOwnValue(group, input.Id) ? null
                        : group.Connections.FirstOrDefault(edge => edge.TargetNodeId == input.Id) is { } edge ? group.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId) : null;
                    if (source is null) return port;
                    var definition = GraphNodeDefinition.Find(source.Kind);
                    var name = definition is not null && source.Name == definition.Name ? LocalizationService.Shared.GetNodeLabel(definition.DisplayNameKey, definition.Name) : source.Name;
                    return port with { Name = $"{port.Name} = {name}", ToolTip = LocalizationService.Shared.Get("Inline.PinDefault", port.Name, name) };
                }).ToArray();
            }
            if (Definition.Kind.Value == "Transform")
            {
                return ports.Select(port => port.Id == "parent" ? port with
                {
                    Name = LocalizationService.Shared.Get("TransformOrder.Parent"),
                    ToolTip = LocalizationService.Shared.Get("TransformOrder.ParentHelp")
                } : port).ToArray();
            }
            if (IsPreviewDebugDraw) return ports.Select(port => (port, Key: port.Id == "matrix" ? "DebugDraw.Matrix" : "DebugDraw.Visible"))
                .Select(item => item.port with { Name = LocalizationService.Shared.Get(item.Key), Hint = LocalizationService.Shared.GetHint(item.Key) }).ToArray();
            if (!ProceduralResourceSchema.IsMetadata(Definition.Kind)) return ports;
            var model = ProceduralResourceSchema.Name(Definition.Kind) == "ProceduralModel";
            var names = model ? ProceduralResourceSchema.ModelStageNames : ProceduralResourceSchema.PixelNames;
            string? LocalizeHeader(string? header)
            {
                if (string.IsNullOrEmpty(header)) return header;
                var label = names.FirstOrDefault(name => header.EndsWith(". " + name, StringComparison.Ordinal));
                return label is null ? header : header[..^label.Length] +
                    (model ? LocalizationService.Shared.Get("Procedural.Modifier." + label) : ImageNodeText.Title(label));
            }
            return ports.Select(port =>
            {
                if (!ProceduralResourceSchema.TryParseScalarPort(port.Id, out var stage, out _)) return port;
                var kind = model ? null : ChildGraph?.Nodes.FirstOrDefault(node => node.Id == stage) is { } image ? ProceduralPixelGraph.Operator(image.Kind) : null;
                var localizedName = LocalizationService.Shared.GetOrDefault(kind is { } pixel ? ProceduralResourceSchema.PixelLabelKey(pixel, port.Name)
                    : ProceduralResourceSchema.ParameterLabelKey(model, port.Name), kind is { } named ? ProceduralResourceSchema.PixelLabelName(named, port.Name) : port.Name);
                var localizedHeader = LocalizeHeader(port.GroupHeader);
                var hintKey = kind is { } hinted ? ProceduralResourceSchema.PixelLabelKey(hinted, port.Name) : ProceduralResourceSchema.ParameterLabelKey(model, port.Name);
                return port with { Name = localizedName, Hint = LocalizationService.Shared.GetHint(hintKey, port.Hint), GroupHeader = localizedHeader };
            }).ToArray();
        }
    }
    /// <summary>#464: what a pin of a picture's node takes or gives stands in its tooltip.</summary>
    private static string? WithType(string? hint, string? type) => type is null ? hint :
        string.IsNullOrEmpty(hint) ? GraphNodeDefinition.DisplayPortType(type) : $"{GraphNodeDefinition.DisplayPortType(type)}, {hint}";
    private bool HasOwnValue(GraphSnapshot group, Guid input) => GroupOverrides?.Any(value =>
        group.ExposedItems?.FirstOrDefault(item => item.Id == value.ItemId)?.Targets.Any(target => target.NodeId == input) == true) == true;
    public bool HasUnnamedOutput => HasPorts && Definition.OutputPorts is null;
    public bool HasCustomOutputs => HasPorts && Definition.OutputPorts is not null && OutputPorts.Count > 0;
    public int OutputColumn => HasVisibleUnnamedInput || VisibleInputPorts.Count > 0 ? 2 : 0;
    public int OutputColumnSpan => HasVisibleUnnamedInput || VisibleInputPorts.Count > 0 ? 1 : 3;
    public IReadOnlyList<GraphOutputPortDefinition> OutputPorts
    {
        get
        {
            var ports = Definition.OutputPorts ?? [];
            if (BaseDefinition.Kind.Value is "EffectAge" or "InstanceAge")
                return ports.Select(port => port with { Name = LocalizationService.Shared.Get(
                    port.Id == "real" ? "Editor.Time.Real" : "Editor.Time.Scaled") }).ToArray();

            ports = ports.Any(port => port.DisplayNameKey is not null)
                ? ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name), Hint = LocalizationService.Shared.GetNodeHint(port.DisplayNameKey, port.Hint) }).ToArray()
                : ports;
            return Definition.PixelOperator is null ? ports : ports.Select(port => port with { Hint = WithType(port.Hint, port.PortType) }).ToArray();
        }
    }
    private static string CpuRendererLabel(GraphSnapshot child, GraphNodeSnapshot draw)
    {
        var draws = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        var index = Array.FindIndex(draws, node => node.Id == draw.Id);
        var definition = GraphNodeDefinition.Find(draw.Kind);
        var typeName = definition is null ? draw.Name :
            LocalizationService.Shared.GetNodeLabel(definition.DisplayNameKey, definition.Name);
        var name = definition is not null && !string.IsNullOrWhiteSpace(draw.Name) && draw.Name != definition.Name
            ? LocalizationService.Shared.Get("SharedRibbon.NamedRenderer", draw.Name, typeName) : typeName;
        return draws.Length > 1 && index >= 0 ? $"{name} #{index + 1}" : name;
    }
}
