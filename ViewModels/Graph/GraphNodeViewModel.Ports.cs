using Avalonia;
using Avalonia.Media;
using System.Globalization;
using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// Ports: CPU particle custom pin names, effective input and output ports, renderer labels.
public sealed partial class GraphNodeViewModel
{
    public sealed class CpuCustomPinNameEntry(GraphNodeViewModel node, string portId, string defaultName)
    {
        private readonly string _portId = portId;
        public string PortId => _portId;
        public string DefaultName { get; } = defaultName;
        public string Name
        {
            get => node.GetCpuCustomPinName(_portId) ?? string.Empty;
            set => node.SetCpuCustomPinName(_portId, value);
        }
    }

    private Dictionary<string, string> ReadCpuCustomPinNames()
    {
        var raw = Parameters?.FirstOrDefault(p => p.Id == "customNames")?.Value;
        if (raw is { ValueKind: JsonValueKind.String } el && el.GetString() is { Length: > 0 } json)
        {
            try
            {
                return JsonSerializer.Deserialize<Dictionary<string, string>>(json) ?? [];
            }
            catch (JsonException) { }
        }
        return [];
    }

    public string? GetCpuCustomPinName(string portId) =>
        ReadCpuCustomPinNames().TryGetValue(portId, out var custom) && !string.IsNullOrWhiteSpace(custom)
            ? custom
            : null;

    public void SetCpuCustomPinName(string portId, string? name)
    {
        var map = ReadCpuCustomPinNames();
        var trimmed = name?.Trim() ?? string.Empty;
        if (string.IsNullOrEmpty(trimmed)) map.Remove(portId);
        else map[portId] = trimmed;
        _workspace.SetParameter(this, "customNames", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(map)));
        OnPropertyChanged(nameof(InputPorts));
        OnPropertyChanged(nameof(VisibleInputPortItems));
        OnPropertyChanged(nameof(OutputPorts));
        OnPropertyChanged(nameof(CpuCustomPinNames));
        RefreshAdvancedPresentation();
    }

    public IReadOnlyList<CpuCustomPinNameEntry> CpuCustomPinNames
    {
        get
        {
            if (!IsCpuParticleAttributeStage) return [];
            var group = DynamicInputGroup ?? DynamicOutputGroup;
            if (group is null) return [];
            var count = DynamicPinSchema.Count(group, Parameters);
            return Enumerable.Range(0, count)
                .Select(i => new CpuCustomPinNameEntry(this, DynamicPinSchema.PinId(group, i), DynamicPinSchema.PinName(group, i)))
                .ToArray();
        }
    }

    public IReadOnlyList<GraphInputPortDefinition> InputPorts
    {
        get
        {
            IReadOnlyList<GraphInputPortDefinition> ports = Definition.InputPorts ?? [];
            if (ports.Any(port => port.DisplayNameKey is not null))
                ports = ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) }).ToArray();
            if (CpuParticleSchema.SharedRendererRolesAvailable &&
                CpuParticleSchema.IsContainer(BaseDefinition.Kind) && ChildGraph is { } child)
            {
                ports = ports.Select(port =>
                {
                    var boundary = child.Nodes.FirstOrDefault(node =>
                        CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial" &&
                        CpuParticleSchema.PortId(node.Id) == port.Id);
                    var edge = boundary is null ? null : child.Connections.FirstOrDefault(item =>
                        item.SourceNodeId == boundary.Id);
                    var draw = edge is null ? null : child.Nodes.FirstOrDefault(node =>
                        node.Id == edge.TargetNodeId && CpuParticleSchema.IsRenderer(node.Kind));
                    if (draw is null || edge!.TargetPortId != "material") return port;
                    return port with { Name = $"{CpuRendererLabel(child, draw)}: {LocalizationService.Shared.Get("SharedRibbon.Material")}" };
                }).ToArray();
            }
            if (IsCpuParticleAttributeStage && ports.Count > 0)
            {
                var namesMap = ReadCpuCustomPinNames();
                if (namesMap.Count > 0)
                {
                    return ports.Select(port => namesMap.TryGetValue(port.Id, out var custom) && !string.IsNullOrWhiteSpace(custom)
                        ? port with { Name = custom }
                        : port).ToArray();
                }
            }
            if (Definition.Kind.Value == "Transform")
            {
                return ports.Select(port => port.Id == "parent" ? port with
                {
                    Name = LocalizationService.Shared.Get("TransformOrder.Parent"),
                    ToolTip = LocalizationService.Shared.Get("TransformOrder.ParentHelp")
                } : port).ToArray();
            }
            if (IsPreviewDebugDraw) return ports.Select(port => port with { Name = LocalizationService.Shared.Get(
                port.Id == "matrix" ? "DebugDraw.Matrix" : "DebugDraw.Visible") }).ToArray();
            if (!ProceduralResourceSchema.IsMetadata(Definition.Kind)) return ports;
            var model = ProceduralResourceSchema.Name(Definition.Kind) == "ProceduralModel";
            var names = model ? ProceduralResourceSchema.ModifierNames : ProceduralResourceSchema.PixelNames;
            string? LocalizeHeader(string? header)
            {
                if (string.IsNullOrEmpty(header)) return header;
                var label = names.FirstOrDefault(name => header.EndsWith(". " + name, StringComparison.Ordinal));
                return label is null ? header : header[..^label.Length] +
                    LocalizationService.Shared.Get("Procedural." + (model ? "Modifier." : "Pixel.") + label);
            }
            return ports.Select(port =>
            {
                if (!ProceduralResourceSchema.TryParseScalarPort(port.Id, out _, out _)) return port;
                var localizedName = LocalizationService.Shared.GetOrDefault("Procedural.Parameter." + port.Name, port.Name);
                var localizedHeader = LocalizeHeader(port.GroupHeader);
                return port with { Name = localizedName, GroupHeader = localizedHeader };
            }).ToArray();
        }
    }
    public bool HasLegacyOutput => HasPorts && Definition.OutputPorts is null;
    public bool HasCustomOutputs => HasPorts && Definition.OutputPorts is not null && OutputPorts.Count > 0;
    public int OutputColumn => HasVisibleLegacyInput || VisibleInputPorts.Count > 0 ? 2 : 0;
    public int OutputColumnSpan => HasVisibleLegacyInput || VisibleInputPorts.Count > 0 ? 1 : 3;
    public IReadOnlyList<GraphOutputPortDefinition> OutputPorts
    {
        get
        {
            var ports = Definition.OutputPorts ?? [];
            if (CpuParticleSchema.IsContainer(BaseDefinition.Kind) && ChildGraph is { } child)
            {
                var draws = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
                return ports.Where(port =>
                    !port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal) ||
                    _workspace.Connections.Any(edge => edge.Source == this && edge.SourcePortId == port.Id))
                    .Select(port =>
                {
                    if (!port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal))
                        return port.DisplayNameKey is null ? port : port with
                            { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) };
                    var index = Array.FindIndex(draws, node => CpuParticleSchema.RendererPortId(node.Id) == port.Id);
                    if (index < 0) return port;
                    return port with { Name = CpuRendererLabel(child, draws[index]) };
                }).ToArray();
            }

            if (BaseDefinition.Kind.Value is "EffectAge" or "InstanceAge")
                return ports.Select(port => port with { Name = LocalizationService.Shared.Get(
                    port.Id == "real" ? "Editor.Time.Real" : "Editor.Time.Scaled") }).ToArray();
            if (IsCpuParticleAttributeStage && ports.Count > 0)
            {
                var namesMap = ReadCpuCustomPinNames();
                if (namesMap.Count > 0)
                {
                    return ports.Select(port => namesMap.TryGetValue(port.Id, out var custom) && !string.IsNullOrWhiteSpace(custom)
                        ? port with { Name = custom }
                        : port).ToArray();
                }
            }

            return ports.Any(port => port.DisplayNameKey is not null)
                ? ports.Select(port => port with
                    { Name = LocalizationService.Shared.GetNodeLabel(port.DisplayNameKey, port.Name) }).ToArray()
                : ports;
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
