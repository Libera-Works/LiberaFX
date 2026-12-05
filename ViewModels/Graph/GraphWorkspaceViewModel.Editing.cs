using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public void MoveNode(GraphNodeViewModel node, double x, double y)
    {
        if (!Nodes.Contains(node))
        {
            throw new InvalidOperationException("The node is not in this graph.");
        }
        if (!double.IsFinite(x) || !double.IsFinite(y))
        {
            throw new ArgumentException("A finite position is required.");
        }

        if (node.X == x && node.Y == y)
        {
            return;
        }

        if (node.IsComment)
        {
            var dx = x - node.X;
            var dy = y - node.Y;
            MoveNodes(GetMoveTargets([node]).Select(item => (item, item.X + dx, item.Y + dy)));
            return;
        }
        ExecuteEdit(new MoveGraphNodeCommand(node, node.X, node.Y, x, y));
    }

    public IReadOnlyList<GraphNodeViewModel> GetMoveTargets(IEnumerable<GraphNodeViewModel> selection)
    {
        var selected = selection.Where(Nodes.Contains).Distinct().ToArray();
        var result = selected.ToHashSet();
        foreach (var comment in selected.Where(node => node.IsComment))
        {
            var right = comment.X + comment.CommentWidth;
            var bottom = comment.Y + comment.CommentHeight;
            foreach (var node in Nodes)
            {
                if (ReferenceEquals(node, comment))
                {
                    continue;
                }

                var height = node.IsComment ? node.CommentHeight : node.RenderedHeight;
                if (node.X >= comment.X && node.Y >= comment.Y &&
                    node.X + node.RenderedWidth <= right && node.Y + height <= bottom)
                {
                    result.Add(node);
                }
            }
        }
        return Nodes.Where(result.Contains).ToArray();
    }

    public void MoveNodes(IEnumerable<(GraphNodeViewModel Node, double X, double Y)> positions)
    {
        var commands = positions
            .Where(item => Nodes.Contains(item.Node) &&
                           double.IsFinite(item.X) && double.IsFinite(item.Y) &&
                           (item.Node.X != item.X || item.Node.Y != item.Y))
            .Select(item => new MoveGraphNodeCommand(item.Node, item.Node.X, item.Node.Y, item.X, item.Y))
            .ToArray();
        if (commands.Length > 0)
        {
            ExecuteEdit(new CompositeUndoableCommand(LocalizationService.Shared.Get("Messages.History.MoveNodes"), commands));
        }
    }

    public void RenameNode(GraphNodeViewModel node, string name)
    {
        if (!Nodes.Contains(node))
        {
            throw new InvalidOperationException("The node is not in this graph.");
        }

        if (node.Name == name)
        {
            return;
        }

        ExecuteEdit(new RenameGraphNodeCommand(node, node.Name, name));
    }

    public void SetCurve(GraphNodeViewModel node, FCurveSnapshot curve, string description)
    {
        if (!Nodes.Contains(node) || node.Definition.Kind != GraphNodeKind.FloatFCurve || node.Curve is null)
        {
            throw new InvalidOperationException("Select an F-Curve node in this graph.");
        }

        FCurve.Validate(curve);
        if (node.Curve.Keys.SequenceEqual(curve.Keys))
        {
            return;
        }

        ExecuteEdit(new SetFCurveCommand(node, node.Curve, curve, description));
    }

    public void SetSignalKeys(GraphNodeViewModel node, IReadOnlyList<SignalTimelineKey> keys, string description)
    {
        if (!Nodes.Contains(node))
        {
            throw new InvalidOperationException("Select a Signal entry in this graph.");
        }

        SignalTimeline.Validate(node.BaseDefinition.Kind, keys);
        if (!SignalTimeline.Equal(node.SignalKeys, keys))
        {
            ExecuteEdit(new SetSignalKeysCommand(node, node.SignalKeys, keys.ToArray(), description));
        }
    }

    public void SetCpuSpriteTopology(GraphNodeViewModel node, CpuSpriteTopologySettings? settings)
    {
        if (!Nodes.Contains(node) || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            settings is not null && !IsRootGraph)
            throw new InvalidOperationException("Select a root CPU Particle container.");
        if (IsReadOnly || node.IsLocked || node.IsParameterLocked(CpuSpriteTopology.ParameterId))
            throw new InvalidOperationException("The particle container or its Sprite topology is locked.");
        SetParameter(node, CpuSpriteTopology.ParameterId, CpuSpriteTopology.Encode(settings));
    }

    public void SetParticleTopology(GraphNodeViewModel node, JsonElement value)
    {
        if (!Nodes.Contains(node) || !ParticleTopology.IsContainer(node.Definition.Kind))
            throw new InvalidOperationException("Select a CPU or GPU Particle container in this graph.");
        if (IsReadOnly || node.IsLocked || node.IsParameterLocked(ParticleTopology.ParameterId))
            throw new InvalidOperationException("The particle container or its topology is locked.");
        var parsed = ParticleTopology.Parse(value);
        if (parsed is { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } &&
            (!IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind)))
            throw new InvalidOperationException("The experimental CPU Ribbon source requires a root or Spawnable-only hierarchy CPU Particle.");
        SetParameter(node, ParticleTopology.ParameterId, ParticleTopology.Encode(parsed));
    }

    public void SetParticleTopologyGraph(GraphNodeViewModel node, ParticleTopologyGraph? graph)
    {
        if (!Nodes.Contains(node) || !ParticleTopology.IsContainer(node.Definition.Kind))
            throw new InvalidOperationException("Select a CPU or GPU Particle container in this graph.");
        if (IsReadOnly || node.IsLocked || node.IsParameterLocked(ParticleTopologyGraph.ParameterId))
            throw new InvalidOperationException("The particle container or its topology graph is locked.");
        if (graph is not null)
            ParticleTopologyGraph.Validate(graph);
        SetParameter(node, ParticleTopologyGraph.ParameterId, ParticleTopologyGraph.Encode(graph));
        if (graph is { Nodes.Count: > 0 } && CpuParticleSchema.IsContainer(node.Definition.Kind) &&
            IsRibbonAuthoringScope && !node.IsParameterLocked(ParticleTopology.ParameterId))
        {
            var primary = graph.Nodes.FirstOrDefault(n => ParticleTopologyGraph.ToLegacyMode(n.Kind) is not null) ?? graph.Nodes[0];
            SetParameter(node, ParticleTopology.ParameterId, ParticleTopology.Encode(ParticleTopologyGraph.ToAuthoredSettings(primary)));
        }
    }

    public ParticleTopologyGraphNode AddTopologyGraphNode(
        GraphNodeViewModel node,
        ParticleTopologyGraphNodeKind kind,
        string? name = null,
        IReadOnlyList<Guid>? parentTopologyIds = null)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters);
        var existing = current?.Nodes.ToList() ?? [];
        var parents = parentTopologyIds ?? Array.Empty<Guid>();
        var parentNodes = existing.Where(n => parents.Contains(n.TopologyId)).ToArray();
        var y = parentNodes.Length > 0 ? parentNodes.Max(n => n.Y) + 130 : 40;
        var sameRowCount = existing.Count(n => Math.Abs(n.Y - y) < 60);
        var x = parentNodes.Length > 0
            ? parentNodes.Average(n => n.X) + sameRowCount * 40
            : 40 + sameRowCount * 230;
        var created = new ParticleTopologyGraphNode(
            Guid.NewGuid(),
            kind,
            parents,
            x,
            y)
        {
            Name = string.IsNullOrWhiteSpace(name) ? kind.ToString() : name.Trim()
        };
        existing.Add(created);
        SetParticleTopologyGraph(node, new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion, existing));
        return created;
    }

    public void ConnectTopologyGraphNodes(GraphNodeViewModel node, Guid parentTopologyId, Guid childTopologyId)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        var parentNode = current.Nodes.FirstOrDefault(item => item.TopologyId == parentTopologyId);
        var updated = current.Nodes.Select(item =>
        {
            if (item.TopologyId != childTopologyId) return item;
            var parents = item.ParentTopologyIds.Contains(parentTopologyId)
                ? item.ParentTopologyIds
                : [.. item.ParentTopologyIds, parentTopologyId];
            var moveBelowParent = parentNode is not null && item.Y < parentNode.Y + 90;
            return item with
            {
                ParentTopologyIds = parents,
                X = moveBelowParent ? parentNode!.X + (parents.Count - 1) * 40 : item.X,
                Y = moveBelowParent ? parentNode!.Y + 126 : item.Y
            };
        }).ToArray();
        SetParticleTopologyGraph(node, current with { Nodes = updated });
    }

    public void DisconnectTopologyGraphNodes(GraphNodeViewModel node, Guid parentTopologyId, Guid childTopologyId)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        var updated = current.Nodes.Select(item => item.TopologyId == childTopologyId
            ? item with { ParentTopologyIds = item.ParentTopologyIds.Where(id => id != parentTopologyId).ToArray() }
            : item).ToArray();
        SetParticleTopologyGraph(node, current with { Nodes = updated });
    }

    public void RenameTopologyGraphNode(GraphNodeViewModel node, Guid topologyId, string? name)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        if (current.Nodes.All(item => item.TopologyId != topologyId))
            throw new InvalidOperationException($"Topology node '{topologyId:D}' was not found.");
        var trimmed = string.IsNullOrWhiteSpace(name) ? null : name.Trim();
        var updated = current.Nodes.Select(item => item.TopologyId == topologyId
            ? item with { Name = trimmed }
            : item).ToArray();
        SetParticleTopologyGraph(node, current with { Nodes = updated });
    }

    public void RemoveTopologyGraphNode(GraphNodeViewModel node, Guid topologyId)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        var remaining = current.Nodes
            .Where(item => item.TopologyId != topologyId)
            .Select(item => item with { ParentTopologyIds = item.ParentTopologyIds.Where(id => id != topologyId).ToArray() })
            .ToArray();
        SetParticleTopologyGraph(node, remaining.Length == 0
            ? null
            : current with { Nodes = remaining });
    }

    public void MoveTopologyGraphNode(GraphNodeViewModel node, Guid topologyId, double x, double y)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        var updated = current.Nodes.Select(item => item.TopologyId == topologyId
            ? item with { X = x, Y = y }
            : item).ToArray();
        SetParticleTopologyGraph(node, current with { Nodes = updated });
    }

    public void LayoutTopologyGraphNodes(GraphNodeViewModel node, IReadOnlyDictionary<Guid, (double X, double Y)> positions)
    {
        var current = ParticleTopologyGraph.ReadEffective(node.Parameters)
            ?? throw new InvalidOperationException("The selected system has no topology graph.");
        var updated = current.Nodes.Select(item => positions.TryGetValue(item.TopologyId, out var pos)
            ? item with { X = pos.X, Y = pos.Y }
            : item).ToArray();
        SetParticleTopologyGraph(node, current with { Nodes = updated });
    }

    public void SetRendererTopologyId(GraphNodeViewModel renderer, Guid? topologyId)
    {
        if (!Nodes.Contains(renderer) || !CpuParticleSchema.IsRenderer(renderer.Definition.Kind))
            throw new InvalidOperationException("Select a CPU Particle renderer in this graph.");
        if (IsReadOnly || renderer.IsLocked || renderer.IsParameterLocked(ParticleTopology.RendererTopologyParameterId))
            throw new InvalidOperationException("The renderer or its topology link is locked.");
        var value = topologyId is { } id && id != Guid.Empty
            ? JsonSerializer.SerializeToElement(id.ToString("D"))
            : default;
        SetParameter(renderer, ParticleTopology.RendererTopologyParameterId, value);
    }

    public void CreateParticleTopologyDraft(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !ParticleTopology.IsContainer(node.Definition.Kind) ||
            IsReadOnly || node.IsLocked || node.IsParameterLocked(ParticleTopology.ParameterId) ||
            ParticleTopology.Read(node.Parameters) is not null ||
            Services.Gpu.GpuParticleEditorService.IsGpu(node.Definition.Kind) &&
                Services.Gpu.GpuParticleEditorService.ReadState(node).Program.SharedTopology is not null)
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftCreateUnavailable"));
        var gpu = Services.Gpu.GpuParticleEditorService.IsGpu(node.Definition.Kind)
            ? Services.Gpu.GpuParticleEditorService.ReadState(node) : null;
        SetParticleTopology(node, ParticleTopology.Encode(new(ParticleTopology.CurrentVersion,
            gpu?.RibbonTrail is null ? ParticleTopologyMode.Chain : ParticleTopologyMode.Trail,
            gpu?.RibbonMode == "Cross" ? ParticleRibbonMode.Cross : ParticleRibbonMode.Single, 1)
            { TopologyId = Guid.NewGuid() }));
    }

    public void SetParticleTopologyDraftName(GraphNodeViewModel node, string? name)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.CurrentVersion } draft)
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftUnavailable"));
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
            throw new ArgumentException(LocalizationService.Shared.Get("SharedRibbon.InvalidTopologyName"));
        if (draft.TopologyName == name) return;
        SetParticleTopology(node, ParticleTopology.Encode(draft with
        {
            TopologyId = draft.TopologyId == Guid.Empty ? Guid.NewGuid() : draft.TopologyId,
            TopologyName = name
        }));
    }

    public void SetGpuStateAndTopology(GraphNodeViewModel node, JsonElement state, ParticleTopologySettings? topology)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope ||
            !Services.Gpu.GpuParticleEditorService.IsGpu(node.Definition.Kind) || IsReadOnly || node.IsLocked ||
            node.IsParameterLocked(ParticleTopology.ParameterId) ||
            node.IsParameterLocked(Services.Gpu.GpuParticleEditorService.ParameterId))
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftCreateUnavailable"));
        if (!Services.Gpu.GpuParticleEditorService.IsStateValue(state))
            throw new InvalidDataException(LocalizationService.Shared.Get("SharedRibbon.DraftUnavailable"));
        var values = node.Parameters?.Where(p => p.Id != ParticleTopology.ParameterId &&
            p.Id != Services.Gpu.GpuParticleEditorService.ParameterId).ToList() ?? [];
        values.Add(new(Services.Gpu.GpuParticleEditorService.ParameterId, "gpuState", state.Clone()));
        if (topology is not null)
            values.Add(new(ParticleTopology.ParameterId, ParticleTopology.ParameterType, ParticleTopology.Encode(topology)));
        if (TrySetGpuParametersWithRenderers(node, values.AsReadOnly())) return;
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, values.AsReadOnly(),
            LocalizationService.Shared.Get("Particle.TopologyTitle")));
    }

    public void SetCpuRibbonDiagnostic(GraphNodeViewModel node, bool enabled)
    {
        if (!Nodes.Contains(node) || !CpuParticleSchema.IsContainer(node.Definition.Kind) || enabled && !IsRibbonAuthoringScope)
            throw new InvalidOperationException("Select a CPU Particle in the root or a Spawnable-only hierarchy.");
        var current = ParticleTopology.Read(node.Parameters);
        if (current is not null && current.Version is not (ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion))
            throw new InvalidOperationException("Remove the existing Trail/Chain draft before changing the diagnostic.");
        if (enabled && current is not null) return;
        SetParticleTopology(node, ParticleTopology.Encode(enabled
            ? new(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 1)
            : null));
    }

    public void SetCpuRibbonMode(GraphNodeViewModel node, ParticleRibbonMode mode)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current)
            throw new InvalidOperationException("Enable the root CPU Ribbon source first.");
        if (mode is not (ParticleRibbonMode.Single or ParticleRibbonMode.Cross))
            throw new ArgumentException("Unsupported CPU Ribbon mode.");
        SetParticleTopology(node, ParticleTopology.Encode(current.Version is ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion
            ? current with { Ribbon = mode }
            : new(
            mode == ParticleRibbonMode.Single ? ParticleTopology.DiagnosticVersion : ParticleTopology.CrossDiagnosticVersion,
            ParticleTopologyMode.SequentialDiagnostic, mode, 1)
            {
                TopologyId = current.TopologyId,
                TopologyName = current.TopologyName,
                RibbonRendererId = current.RibbonRendererId,
                SpriteRendererId = current.SpriteRendererId,
                UvSettings = current.UvSettings,
                CurveSettings = current.CurveSettings
            }));
    }

    public void SetCpuRibbonUvSettings(GraphNodeViewModel node, ParticleRibbonUvSettings uv)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind))
            throw new InvalidOperationException("Select a CPU Particle container in this graph.");
        ParticleRibbonUvSettings.Validate(uv);
        var current = ParticleTopology.Read(node.Parameters) ?? new ParticleTopologySettings(
            ParticleTopology.CurrentVersion, ParticleTopologyMode.Chain, ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = Guid.NewGuid()
        };
        SetParticleTopology(node, ParticleTopology.Encode(current with { UvSettings = uv }));
    }

    public void SetCpuRibbonCurveSettings(GraphNodeViewModel node, ParticleRibbonCurveSettings curve)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind))
            throw new InvalidOperationException("Select a CPU Particle container in this graph.");
        ParticleRibbonCurveSettings.Validate(curve);
        var current = ParticleTopology.Read(node.Parameters) ?? new ParticleTopologySettings(
            ParticleTopology.CurrentVersion, ParticleTopologyMode.Chain, ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = Guid.NewGuid()
        };
        SetParticleTopology(node, ParticleTopology.Encode(current with { CurveSettings = curve }));
    }

    public void SetCpuRibbonTopologyName(GraphNodeViewModel node, string? name)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not
                { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
                    ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current)
            throw new InvalidOperationException("Enable the CPU Ribbon source first.");
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
            throw new ArgumentException("Topology name must contain 1..128 non-control characters.");
        if (current.TopologyName == name) return;
        var id = current.TopologyId == Guid.Empty ? Guid.NewGuid() : current.TopologyId;
        SetParticleTopology(node, ParticleTopology.Encode(current with { TopologyId = id, TopologyName = name }));
    }

    public void SetCpuRibbonWidthProfile(GraphNodeViewModel node, double widthScale, FCurveSnapshot? curve)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current)
            throw new InvalidOperationException("Enable the root CPU Ribbon source first.");
        var profile = curve is null ? CpuRibbonWidthProfile.Identity(widthScale) :
            CpuRibbonWidthProfile.Validate(new(widthScale, curve));
        if (current.Version == ParticleTopology.TrailVersion)
        {
            SetParticleTopology(node, ParticleTopology.Encode(current with { Width = profile.WidthScale, WidthCurve = profile.Curve }));
            return;
        }
        SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
            current.WidthWave is null ? ParticleTopology.WidthProfileVersion : ParticleTopology.WidthWaveVersion,
            ParticleTopologyMode.SequentialDiagnostic, current.Ribbon, profile.WidthScale)
            {
                TopologyId = current.TopologyId,
                TopologyName = current.TopologyName,
                WidthCurve = profile.Curve,
                WidthWave = current.WidthWave,
                RibbonRendererId = current.RibbonRendererId,
                SpriteRendererId = current.SpriteRendererId
            }));
    }

    public void SetCpuRibbonWidthWave(GraphNodeViewModel node, CpuRibbonWidthWave? wave)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current)
            throw new InvalidOperationException("Enable the root CPU Ribbon source first.");
        if (wave is not null) CpuRibbonWidthProfile.ValidateWave(wave);
        if (wave is null && current.WidthWave is null) return;
        var curve = current.WidthCurve ?? CpuRibbonWidthProfile.Identity(current.Width).Curve;
        if (current.Version == ParticleTopology.TrailVersion)
        {
            SetParticleTopology(node, ParticleTopology.Encode(current with { WidthCurve = curve, WidthWave = wave }));
            return;
        }
        SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
            wave is null ? ParticleTopology.WidthProfileVersion : ParticleTopology.WidthWaveVersion,
            ParticleTopologyMode.SequentialDiagnostic, current.Ribbon, current.Width)
            {
                TopologyId = current.TopologyId,
                TopologyName = current.TopologyName,
                WidthCurve = curve,
                WidthWave = wave,
                RibbonRendererId = current.RibbonRendererId,
                SpriteRendererId = current.SpriteRendererId
            }));
    }

    public void RemoveCpuRibbonWidthProfile(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current ||
            current.WidthCurve is null)
            throw new InvalidOperationException("Enable the root CPU Ribbon width profile first.");
        if (current.Version == ParticleTopology.TrailVersion)
        {
            SetParticleTopology(node, ParticleTopology.Encode(current with { Width = 1, WidthCurve = null, WidthWave = null }));
            return;
        }
        SetParticleTopology(node, ParticleTopology.Encode(new(
            current.Ribbon == ParticleRibbonMode.Single ? ParticleTopology.DiagnosticVersion : ParticleTopology.CrossDiagnosticVersion,
            ParticleTopologyMode.SequentialDiagnostic, current.Ribbon, 1)
            {
                TopologyId = current.TopologyId,
                TopologyName = current.TopologyName,
                RibbonRendererId = current.RibbonRendererId,
                SpriteRendererId = current.SpriteRendererId,
                UvSettings = current.UvSettings,
                CurveSettings = current.CurveSettings
            }));
    }

    public void SetCpuRibbonTrail(GraphNodeViewModel node, CpuRibbonTrailSettings? trail)
    {
        if (!Nodes.Contains(node) || !IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind) ||
            ParticleTopology.Read(node.Parameters) is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } current)
            throw new InvalidOperationException("Enable the root CPU Ribbon source first.");
        if (trail is not null)
        {
            CpuRibbonTrailSettings.Validate(trail);
            SetParticleTopology(node, ParticleTopology.Encode(current with
                { Version = ParticleTopology.TrailVersion, Topology = ParticleTopologyMode.Trail, TrailSettings = trail }));
        }
        else
        {
            if (current.Version != ParticleTopology.TrailVersion) return;
            if (current.WidthCurve is null && current.Width != 1)
                throw new InvalidOperationException("Set an explicit width profile before switching this Trail to sequential Chain.");
            var version = current.WidthWave is not null ? ParticleTopology.WidthWaveVersion :
                current.WidthCurve is not null ? ParticleTopology.WidthProfileVersion :
                current.Ribbon == ParticleRibbonMode.Single ? ParticleTopology.DiagnosticVersion : ParticleTopology.CrossDiagnosticVersion;
            SetParticleTopology(node, ParticleTopology.Encode(current with
                { Version = version, Topology = ParticleTopologyMode.SequentialDiagnostic, TrailSettings = null }));
        }
    }

    public void SetParameter(GraphNodeViewModel node, string id, JsonElement value)
    {
        if (!Nodes.Contains(node))
        {
            throw new InvalidOperationException("The node is not in this graph.");
        }
        if (id == CpuSpriteTopology.ParameterId &&
            (!CpuParticleSchema.IsContainer(node.Definition.Kind) || IsReadOnly || node.IsLocked || node.IsParameterLocked(id) ||
             CpuSpriteTopology.Parse(value) is not null && !IsRootGraph))
            throw new InvalidOperationException("CPU Sprite topology requires an unlocked root CPU Particle.");
        if (id == ParticleTopology.ParameterId && ParticleTopology.IsContainer(node.Definition.Kind) &&
            (IsReadOnly || node.IsLocked || node.IsParameterLocked(id)))
            throw new InvalidOperationException("The particle container or its topology is unavailable or locked.");
        if (id == ParticleTopology.ParameterId && ParticleTopology.Read(node.Parameters)?.SuspendedRibbon is { } saved)
        {
            var incoming = ParticleTopology.Parse(value);
            if (incoming is not null && (incoming.SuspendedRibbon is null ||
                !JsonElement.DeepEquals(ParticleTopology.Encode(saved), ParticleTopology.Encode(incoming.SuspendedRibbon))))
                throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.PreservedDraftLocked"));
        }
        if (id == ParticleTopology.ParameterId && CpuParticleSchema.IsContainer(node.Definition.Kind) &&
            ParticleTopology.Parse(value) is { Version: not ParticleTopology.CurrentVersion } topology)
        {
            var oldId = ParticleTopology.Read(node.Parameters)?.TopologyId ?? Guid.Empty;
            value = ParticleTopology.Encode(topology with { TopologyId = oldId == Guid.Empty ? Guid.NewGuid() : oldId });
        }
        if (id == ParticleTopology.ParameterId && CpuParticleSchema.IsContainer(node.Definition.Kind) &&
            CpuParticleSchema.TryResolveSharedRendererRoles(CreateCurrentSnapshot(), node.Id, out _, out _, out _) &&
            ParticleTopology.Parse(value) is not
                { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
                    ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion })
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.TopologyLocked"));
        if (id == ParticleTopology.ParameterId &&
            ParticleTopology.Parse(value) is { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion } &&
            (!IsRibbonAuthoringScope || !CpuParticleSchema.IsContainer(node.Definition.Kind)))
            throw new InvalidOperationException("The experimental CPU Ribbon source requires a root or Spawnable-only hierarchy CPU Particle.");

        if (RenderNodeSchema.IsRenderNode(node.Definition) && id == "materialSchema")
        {
            throw new InvalidOperationException("Assign an engine asset to update the material schema.");
        }
        if (ProceduralResourceSchema.IsMetadata(node.Definition.Kind) && id == "proceduralState")
        {
            var recipe = ProceduralResourceSchema.Read(node.BaseDefinition,
                [new NodeParameterSnapshot("proceduralState", "string", value)]);
            ApplyProceduralRecipe(node, recipe);
            return;
        }

        if (RenderNodeSchema.IsRenderNode(node.Definition) && RenderNodeSchema.TryGetMaterialSlot(id, out _))
        {
            throw new InvalidOperationException(LocalizationService.Shared.Get("Resources.MaterialBrowseRequired"));
        }

        var definition = node.Definition.Parameters.FirstOrDefault(parameter => parameter.Id == id)
            ?? throw new InvalidOperationException("The node parameter no longer exists.");
        if (!NodeParameter.IsValidValue(definition.Type, value))
        {
            throw new ArgumentException("The value is invalid for this parameter.", nameof(value));
        }

        if ((RenderNodeSchema.IsRenderNode(node.Definition) || RenderNodeSchema.IsTextureOnlyDraw(node.Definition)) &&
            id == "assetPath" &&
            value.ValueKind == JsonValueKind.String && value.GetString() is { Length: > 0 } assetPath &&
            !(node.Definition.TypeName == "CpuParticleSpriteDraw" && assetPath == "builtin:white") &&
            !RenderNodeSchema.IsSafeAssetPath(assetPath))
        {
            throw new ArgumentException("The engine asset path is invalid.", nameof(value));
        }

        if (RenderNodeSchema.IsRenderNode(node.Definition) &&
            RenderNodeSchema.Read(GraphNodeDefinition.All.Single(item => item.Kind == node.Definition.Kind), node.Parameters)
                .FirstOrDefault(parameter => parameter.Id == id && parameter.Kind == "texture") is not null &&
            value.ValueKind == JsonValueKind.String &&
            value.GetString() is { Length: > 0 } texturePath &&
            !RenderNodeSchema.IsSafeAssetPath(texturePath))
        {
            throw new ArgumentException("The texture parameter must use a safe engine asset path.", nameof(value));
        }

        if (NodeParameter.ValuesEqual(node.GetParameterValue(definition), value))
        {
            node.ClearAdvancedEditorErrors(id);
            return;
        }

        var parameters = node.Parameters?.ToList() ?? [];
        var index = parameters.FindIndex(parameter => parameter.Id == id);
        var updated = new NodeParameterSnapshot(id, definition.Type, value.Clone());
        if (index < 0)
        {
            parameters.Add(updated);
        }
        else
        {
            parameters[index] = updated;
        }

        if (id == Services.Gpu.GpuParticleEditorService.ParameterId && TrySetGpuParametersWithRenderers(node, parameters.AsReadOnly()))
        {
            return;
        }
        var commands = new List<IUndoableCommand>();
        if (node.IsSequence)
        {
            var count = SequenceSchema.OutputCount(parameters);
            var valid = Enumerable.Range(0, count).Select(SequenceSchema.OutputId).ToHashSet(StringComparer.Ordinal);
            commands.AddRange(Connections.Where(connection => connection.Source == node &&
                    !valid.Contains(connection.SourcePortId ?? string.Empty)).Select(connection =>
                (IUndoableCommand)new RemoveGraphConnectionCommand(this, connection)));
        }
        else if (node.BaseDefinition.DynamicPins is { Count: > 0 } dynamicPins &&
                 dynamicPins.Any(group => group.ParameterId == id))
        {
            var next = DynamicPinSchema.Effective(node.BaseDefinition, parameters);
            var validInputs = next.InputPorts?.Select(port => port.Id).ToHashSet(StringComparer.Ordinal) ?? [];
            var validOutputs = next.OutputPorts?.Select(port => port.Id).ToHashSet(StringComparer.Ordinal) ?? [];
            commands.AddRange(Connections.Where(connection =>
                    connection.Target == node && !validInputs.Contains(connection.TargetPortId ?? string.Empty) ||
                    connection.Source == node && !validOutputs.Contains(connection.SourcePortId ?? string.Empty))
                .Select(connection => (IUndoableCommand)new RemoveGraphConnectionCommand(this, connection)));
        }
        commands.Add(new SetNodeParametersCommand(node, node.Parameters, parameters.AsReadOnly(),
            id == ParticleTopology.ParameterId
                ? LocalizationService.Shared.Get("Particle.TopologyTitle") : definition.Name));
        ExecuteEdit(commands.Count == 1 ? commands[0] :
            new CompositeUndoableCommand(LocalizationService.Shared.Get("Editor.Sequence.EditOutputs"), commands));
    }

    public void SetNodeLocked(GraphNodeViewModel node, bool locked)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked == locked) return;
        UpdateBoolEditorFlag(node, GraphNodeViewModel.NodeLockedId, locked,
            LocalizationService.Shared.Get(locked ? "Panels.LockNodeParameters" : "Panels.UnlockNodeParameters"));
    }

    public void SetParameterLocked(GraphNodeViewModel node, string parameterId, bool locked)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked || node.IsParameterLocked(parameterId) == locked) return;
        UpdateBoolEditorFlag(node, GraphNodeViewModel.ParameterLockId(parameterId), locked,
            LocalizationService.Shared.Get(locked ? "Panels.LockParameter" : "Panels.UnlockParameter", parameterId));
    }

    private void UpdateBoolEditorFlag(GraphNodeViewModel node, string id, bool enabled, string description)
    {
        var values = node.Parameters?.Where(value => value.Id != id).ToList() ?? [];
        if (enabled)
            values.Add(new(id, "bool", JsonSerializer.SerializeToElement(true)));
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, values.AsReadOnly(), description));
    }

    public void AssignRenderAsset(GraphNodeViewModel node, EngineAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (Nodes.Contains(node) && RenderNodeSchema.IsTextureOnlyDraw(node.Definition))
        {
            RenderNodeAuthoring.ValidateAssetClass(asset, "texture");
            SetParameter(node, "assetPath", JsonSerializer.SerializeToElement(asset.Path));
            return;
        }
        if (Nodes.Contains(node) && node.Definition.TypeName == "GpuParticle")
        {
            GpuParticleEditorService.AssignBillboardTexture(this, node, asset);
            return;
        }
        if (!Nodes.Contains(node) || !RenderNodeSchema.IsRenderNode(node.Definition))
        {
            throw new InvalidOperationException("Select a model or sprite render node.");
        }

        RenderNodeAuthoring.ValidateAssetClass(asset, node.Definition.TypeName == "ModelDraw" ? "model" : "texture");
        var assetPath = RenderNodeSchema.IsSafeAssetPath(asset.Path)
            ? asset.Path
            : throw new ArgumentException("The engine asset path is invalid.", nameof(asset));
        ApplyRenderSchema(node, RenderNodeSchema.Encode(asset), assetPath, "Assign engine asset");
    }

    public void AssignRenderMaterial(GraphNodeViewModel node, EngineAsset asset, int slot)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (!Nodes.Contains(node) || !RenderNodeSchema.IsRenderNode(node.Definition))
        {
            throw new InvalidOperationException("Select a model or sprite render node.");
        }

        RenderNodeAuthoring.ValidateAssetClass(asset, "material");
        var existingMaterials = RenderNodeSchema.ReadMaterials(node.Definition, node.Parameters);
        var allowImplicitSlotZero = slot == 0 && existingMaterials.Count == 0 &&
            node.Definition.TypeName is "CpuParticleSpriteDraw" or "GpuParticle";
        if (!allowImplicitSlotZero && !existingMaterials.Any(material => material.Slot == slot))
        {
            throw new ArgumentException("The selected material slot no longer exists.", nameof(slot));
        }

        if (asset.Materials is not { Count: 1 } || asset.Materials[0].Path != asset.Path)
        {
            throw new InvalidDataException("Load the material's parameter metadata before assigning it.");
        }

        var oldIds = RenderNodeSchema.Read(node.Definition, node.Parameters)
            .Where(parameter => parameter.Slot == slot).Select(parameter => parameter.Id).ToHashSet(StringComparer.Ordinal);
        var identities = CreateSnapshot().ResourceIdentities;
        if (identities is not null &&
            (identities.Uses.Any(use => use.NodeId == node.Id &&
                (use.Location == $"material:{slot}" ||
                 use.Location.StartsWith("texture:", StringComparison.Ordinal) && oldIds.Contains(use.Location["texture:".Length..])) &&
                ResourceIdentityScope.Equal(use.InstancePath, _graphPath)) ||
             identities.ParameterUses.Any(use => use.NodeId == node.Id && oldIds.Contains(use.PinId) &&
                ResourceIdentityScope.Equal(use.InstancePath, _graphPath))))
        {
            throw new InvalidOperationException(LocalizationService.Shared.Get("Resources.MaterialIdentityManaged"));
        }

        var materials = RenderNodeSchema.ReadEngineMaterials(node.Definition, node.Parameters)
            .Where(material => material.Slot != slot).Append(
                new EngineMaterial(slot, asset.Path, asset.Name, asset.Materials[0].Parameters))
            .OrderBy(material => material.Slot).ToArray();
        ApplyRenderSchema(node, RenderNodeSchema.EncodeMaterials(materials), null,
            LocalizationService.Shared.Get("Resources.AssignMaterialHistory", asset.Name, slot));
    }

    private void ApplyRenderSchema(GraphNodeViewModel node, string schema, string? assetPath, string description)
    {
        var schemaDefinition = node.Definition.Parameters.FirstOrDefault(parameter => parameter.Id == "materialSchema")
            ?? throw new InvalidOperationException("The render node does not define a material schema.");

        var values = node.Parameters?.ToList() ?? [];
        var oldSchema = node.Parameters?.FirstOrDefault(parameter =>
            parameter.Id == schemaDefinition.Id && parameter.Type == schemaDefinition.Type)?.Value
            ?? schemaDefinition.DefaultValue;
        var oldIds = RenderNodeSchema.Describe(oldSchema.ValueKind == JsonValueKind.String
            ? oldSchema.GetString() : "[]").Select(parameter => parameter.Id).ToHashSet(StringComparer.Ordinal);
        var newIds = RenderNodeSchema.Describe(schema).Select(parameter => parameter.Id).ToHashSet(StringComparer.Ordinal);
        values.RemoveAll(parameter => RenderNodeSchema.TryGetMaterialSlot(parameter.Id, out _) ||
            oldIds.Contains(parameter.Id) && !newIds.Contains(parameter.Id));
        if (assetPath is not null)
        {
            SetValue(values, "assetPath", "string", JsonSerializer.SerializeToElement(assetPath));
        }

        SetValue(values, schemaDefinition.Id, schemaDefinition.Type, JsonSerializer.SerializeToElement(schema));

        var updated = values.AsReadOnly();
        var newDefinition = RenderNodeSchema.Effective(
            GraphNodeDefinition.All.Single(definition => definition.Kind == node.Definition.Kind), updated);
        var commands = new List<IUndoableCommand>();
        if (!ParameterSnapshotsEqual(node.Parameters, updated))
        {
            commands.Add(new SetNodeParametersCommand(node, node.Parameters, updated, "engine asset"));
        }

        foreach (var connection in Connections.Where(connection => connection.Target == node).ToArray())
        {
            var sourceCategory = connection.Source.Definition.GetOutputPortCategory(connection.SourcePortId);
            var targetCategory = newDefinition.GetInputPortCategory(connection.TargetPortId);
            var validPort = newDefinition.InputPorts?.Any(port => port.Id == connection.TargetPortId) == true;
            if (!validPort || sourceCategory != targetCategory)
            {
                commands.Add(new RemoveGraphConnectionCommand(this, connection));
            }
        }
        if (commands.Count != 0)
        {
            ExecuteEdit(new CompositeUndoableCommand(description, commands));
        }

        static void SetValue(List<NodeParameterSnapshot> parameters, string id, string type, JsonElement value)
        {
            var index = parameters.FindIndex(parameter => parameter.Id == id);
            var item = new NodeParameterSnapshot(id, type, value.Clone());
            if (index < 0)
            {
                parameters.Add(item);
            }
            else
            {
                parameters[index] = item;
            }
        }

        static bool ParameterSnapshotsEqual(
            IReadOnlyList<NodeParameterSnapshot>? left,
            IReadOnlyList<NodeParameterSnapshot> right) =>
            left is not null && left.Count == right.Count &&
            left.Zip(right).All(pair => pair.First.Id == pair.Second.Id && pair.First.Type == pair.Second.Type &&
                NodeParameter.ValuesEqual(pair.First.Value, pair.Second.Value)) ||
            left is null && right.Count == 0;
    }

    internal void SetCommentSize(GraphNodeViewModel node, double width, double height)
    {
        if (!Nodes.Contains(node) || !node.IsComment || !double.IsFinite(width) || !double.IsFinite(height))
        {
            throw new InvalidOperationException("The comment size is invalid.");
        }

        width = Math.Clamp(width, 180, GraphNodeViewModel.MaxCommentSize);
        height = Math.Clamp(height, 80, GraphNodeViewModel.MaxCommentSize);
        var values = node.Parameters?.ToList() ?? [];
        foreach (var (id, value) in new[] { ("width", width), ("height", height) })
        {
            var item = new NodeParameterSnapshot(id, "float", JsonSerializer.SerializeToElement(value));
            var index = values.FindIndex(existing => existing.Id == id);
            if (index < 0)
            {
                values.Add(item);
            }
            else
            {
                values[index] = item;
            }
        }
        var oldWidth = node.GetParameterValue(node.Definition.Parameters.Single(item => item.Id == "width")).GetDouble();
        var oldHeight = node.GetParameterValue(node.Definition.Parameters.Single(item => item.Id == "height")).GetDouble();
        if (oldWidth == width && oldHeight == height)
        {
            return;
        }

        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, values.AsReadOnly(), LocalizationService.Shared.Get("Messages.History.CommentSize")));
    }

    public GraphNodeViewModel CreateNode(GraphNodeKind kind, double? x = null, double? y = null, bool isPolymorphic = false)
        => CreateNodeCore(kind, x, y, isPolymorphic);

    public GraphNodeViewModel CreateCommentAroundSelection(double fallbackX, double fallbackY)
    {
        var selection = SelectedNodes.ToArray();
        if (selection.Length == 0)
        {
            return CreateNode(GraphNodeKind.Comment, fallbackX, fallbackY);
        }

        const double padding = 32;
        var left = selection.Min(node => node.X) - padding;
        var top = selection.Min(node => node.Y) - padding - 32;
        var right = selection.Max(node => node.X + node.RenderedWidth) + padding;
        var bottom = selection.Max(node => node.Y + (node.IsComment ? node.CommentHeight : node.RenderedHeight)) + padding;
        return CreateNodeCore(GraphNodeKind.Comment, left, top, false,
        [
            new("width", "float", JsonSerializer.SerializeToElement(Math.Clamp(right - left, 180, GraphNodeViewModel.MaxCommentSize))),
            new("height", "float", JsonSerializer.SerializeToElement(Math.Clamp(bottom - top, 100, GraphNodeViewModel.MaxCommentSize)))
        ]);
    }

    private GraphNodeViewModel CreateNodeCore(GraphNodeKind kind, double? x, double? y, bool isPolymorphic,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        if ((kind == GraphNodeKind.GraphGroup || kind == GraphNodeKind.SpawnableGroup ||
             CpuParticleSchema.HasChild(kind)) && _graphPath.Count >= MaxGraphDepth)
        {
            throw new InvalidOperationException("The graph hierarchy has reached its maximum depth.");
        }

        ValidateSpawnPlacement([kind]);
        var definition = AvailableNodeDefinitions.FirstOrDefault(item => item.Kind == kind)
            ?? throw new ArgumentException(LocalizationService.Shared.Get("Editor.NodeNotInProject"));
        var family = GraphPolymorphism.TryFamily(kind, out var selectedFamily) ? selectedFamily : null;
        if (isPolymorphic && family is null)
        {
            throw new ArgumentException("The node has no polymorphic family.", nameof(kind));
        }

        var index = _nextNodeIndex++;
        var nodeId = Guid.NewGuid();
        var defaultX = Nodes.Count == 0
            ? 80
            : Nodes.Select(existing => GraphFlowLayout.Bounds(existing).Right + 120).Max();
        var node = new GraphNodeViewModel(
            this,
            definition,
            isPolymorphic ? LocalizationService.Shared.GetEnglishOrDefault(family?.DisplayNameKey ?? definition.DisplayNameKey, definition.Name) : definition.Name,
            x ?? defaultX,
            y ?? 80,
            id: nodeId,
            parameters: GpuParticleEditorService.IsGpu(kind) ? GpuParticleEditorService.InitialParameters(nodeId, kind) : parameters,
            isPolymorphic: isPolymorphic);
        ExecuteEdit(new AddGraphNodeCommand(this, node, Nodes.Count));
        return node;
    }
}
