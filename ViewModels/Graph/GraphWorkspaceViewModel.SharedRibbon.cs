using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public (Guid RibbonRendererId, Guid SpriteRendererId, Guid RolesNodeId) AddSharedCpuRibbon(Guid systemId)
    {
        if (!IsRibbonAuthoringScope || IsReadOnly)
            throw new InvalidOperationException("Shared CPU Ribbon and Sprite require an editable root or Spawnable-only graph.");
        var owner = Nodes.FirstOrDefault(node => node.Id == systemId);
        if (owner is null || !CpuParticleSchema.IsContainer(owner.Definition.Kind) || owner.IsLocked ||
            owner.IsParameterLocked(ParticleTopology.ParameterId))
            throw new InvalidOperationException("Select an unlocked CPU Particle in the current graph.");
        var before = CreateSnapshot();
        var scope = CreateCurrentSnapshot() with { AutoDestroyWhenIdle = GetCurrentGraph().AutoDestroyWhenIdle };
        var system = scope.Nodes.Single(node => node.Id == systemId);
        var existingTopology = ParticleTopology.Read(system.Parameters);
        if (system.ChildGraph is not { } child ||
            CpuParticleSchema.TryResolveSharedRendererRoles(scope, systemId, out _, out _, out _) ||
            existingTopology is not null && existingTopology.Version is not
                (ParticleTopology.CurrentVersion or ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
                 ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion) ||
            CpuSpriteTopology.Read(system.Parameters) is not null ||
            scope.Connections.Any(edge => edge.SourceNodeId == systemId &&
                edge.SourcePortId?.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal) == true))
            throw new InvalidOperationException("Remove existing topology or shared renderer roles before adding a shared Ribbon.");
        if (existingTopology is { Version: ParticleTopology.CurrentVersion, SuspendedRibbon: null } draft &&
            (draft.Topology is not (ParticleTopologyMode.Chain or ParticleTopologyMode.Trail) || draft.Width != 1))
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftChainRequired"));
        var draws = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).ToArray();
        var baseDraw = draws.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw")
            ?? throw new InvalidOperationException("Shared Ribbon requires at least one existing Sprite Draw.");
        var drawDefinition = AvailableNodeDefinitions.Single(definition => definition.TypeName == "CpuParticleSpriteDraw");
        var inputDefinition = AvailableNodeDefinitions.Single(definition => definition.TypeName == "CpuParticleInputMaterial");
        var existingRibbon = existingTopology is not null && existingTopology.Version != ParticleTopology.CurrentVersion;
        var added = new GraphNodeSnapshot(Guid.NewGuid(), drawDefinition.Kind,
            existingRibbon ? drawDefinition.Name :
                LocalizationService.Shared.GetEnglishOrDefault("SharedRibbon.DefaultName", drawDefinition.Name),
            baseDraw.X, baseDraw.Y + 180 * draws.Length, drawDefinition.PortType, drawDefinition.PortCategory,
            ChildGraph: RenderGraphSchema.CreateDefault(drawDefinition.Kind));
        var ribbon = existingRibbon ? baseDraw : added;
        var sprite = existingRibbon ? added : baseDraw;
        var input = new GraphNodeSnapshot(Guid.NewGuid(), inputDefinition.Kind, inputDefinition.Name,
            added.X - 240, added.Y, inputDefinition.PortType, inputDefinition.PortCategory);
        var ribbonMode = existingTopology?.Ribbon ?? ParticleRibbonMode.Single;
        var topologyId = existingTopology?.TopologyId is { } id && id != Guid.Empty ? id : Guid.NewGuid();
        var restored = existingTopology?.SuspendedRibbon is { } saved
            ? saved with
            {
                TopologyId = topologyId,
                TopologyName = existingTopology.TopologyName,
                RibbonRendererId = ribbon.Id,
                SpriteRendererId = sprite.Id
            }
            : existingTopology is { Version: ParticleTopology.CurrentVersion, Topology: ParticleTopologyMode.Trail }
                ? new ParticleTopologySettings(ParticleTopology.TrailVersion,
                    ParticleTopologyMode.Trail, ribbonMode, 1)
                    {
                        TopologyId = topologyId,
                        TopologyName = existingTopology.TopologyName,
                        RibbonRendererId = ribbon.Id,
                        SpriteRendererId = sprite.Id
                    }
                : new ParticleTopologySettings(ribbonMode == ParticleRibbonMode.Cross
                    ? ParticleTopology.CrossDiagnosticVersion : ParticleTopology.DiagnosticVersion,
                ParticleTopologyMode.SequentialDiagnostic, ribbonMode, 1)
                {
                    TopologyId = topologyId,
                    TopologyName = existingTopology?.TopologyName,
                    RibbonRendererId = ribbon.Id,
                    SpriteRendererId = sprite.Id
                };
        var topology = ParticleTopology.Encode(restored);
        var nextSystem = system with
        {
            Parameters = existingRibbon
                ? [.. (system.Parameters ?? []).Where(parameter => parameter.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                        ParticleTopology.Encode(existingTopology! with
                        {
                            TopologyId = topologyId,
                            RibbonRendererId = ribbon.Id,
                            SpriteRendererId = sprite.Id
                        }))]
                : [.. (system.Parameters ?? []).Where(parameter => parameter.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, ParticleTopology.ParameterType, topology)],
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes, added, input],
                Connections = [.. child.Connections, new(input.Id, added.Id, "material", "value")]
            }
        };
        var nextScope = scope with
        {
            Nodes = scope.Nodes.Select(node => node.Id == systemId ? nextSystem : node).ToArray()
        };
        var after = ReplaceGraph(before, _graphPath, 0, nextScope) with { ResourceIdentities = before.ResourceIdentities };
        GraphValidator.ValidateDocument(after);
        if (!CpuParticleSchema.TryResolveSharedRendererRoles(nextScope, systemId, out var savedRibbon, out var savedSprite, out _) ||
            savedRibbon != ribbon.Id || savedSprite != sprite.Id)
            throw new InvalidDataException("Unable to create the shared CPU renderer roles.");
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
            LocalizationService.Shared.Get("SharedRibbon.AddHistory")));
        return (ribbon.Id, sprite.Id, Guid.Empty);
    }

    public void RemoveSharedCpuRibbon(Guid systemId)
    {
        if (!IsRibbonAuthoringScope || IsReadOnly)
            throw new InvalidOperationException("Shared CPU Ribbon and Sprite require an editable root or Spawnable-only graph.");
        var owner = Nodes.FirstOrDefault(node => node.Id == systemId);
        if (owner is null || !CpuParticleSchema.IsContainer(owner.Definition.Kind) ||
            owner.IsLocked || owner.IsParameterLocked(ParticleTopology.ParameterId))
            throw new InvalidOperationException("Select an unlocked CPU Particle in the current graph.");
        var before = CreateSnapshot();
        var scope = CreateCurrentSnapshot() with { AutoDestroyWhenIdle = GetCurrentGraph().AutoDestroyWhenIdle };
        if (!CpuParticleSchema.TryResolveSharedRendererRoles(scope, systemId, out var ribbonId, out _, out _))
            throw new InvalidOperationException("The shared CPU renderer roles are incomplete.");
        var system = scope.Nodes.Single(node => node.Id == systemId);
        var child = system.ChildGraph!;
        var roles = scope.Nodes.SingleOrDefault(node => CpuParticleSchema.Name(node.Kind) == CpuParticleSchema.SharedRendererRolesKind &&
            scope.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.SourceNodeId == systemId));
        var workspace = OpenInlineGraph(owner);
        if (workspace.IsReadOnly || workspace.Nodes.FirstOrDefault(node => node.Id == ribbonId) is not { IsLocked: false } ||
            (roles is not null && Nodes.FirstOrDefault(node => node.Id == roles.Id) is not { IsLocked: false }))
            throw new InvalidOperationException("The Ribbon or renderer roles are locked.");
        var boundaryIds = child.Connections.Where(edge => edge.TargetNodeId == ribbonId)
            .Select(edge => edge.SourceNodeId).Distinct()
            .Where(id => child.Nodes.Any(node => node.Id == id && CpuParticleSchema.IsInput(node.Kind)) &&
                child.Connections.All(edge => edge.SourceNodeId != id || edge.TargetNodeId == ribbonId))
            .ToHashSet();
        if (workspace.Nodes.Any(node => boundaryIds.Contains(node.Id) && node.IsLocked))
            throw new InvalidOperationException("A Ribbon input is locked.");
        var removedIds = boundaryIds.Append(ribbonId).ToHashSet();
        var removedPorts = boundaryIds.Select(CpuParticleSchema.PortId).ToHashSet(StringComparer.Ordinal);
        var oldTopology = ParticleTopology.Read(system.Parameters)
            ?? throw new InvalidDataException(LocalizationService.Shared.Get("SharedRibbon.DraftUnavailable"));
        if (oldTopology.Version is not (ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
            ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion))
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftUnavailable"));
        var suspended = oldTopology.Version is ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion
            ? oldTopology with { TopologyId = Guid.Empty, TopologyName = null } : null;
        var remainingParameters = (system.Parameters ?? []).Where(parameter => parameter.Id != ParticleTopology.ParameterId &&
            !removedPorts.Contains(parameter.Id)).Append(new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                ParticleTopology.Encode(new(ParticleTopology.CurrentVersion,
                    oldTopology.Version == ParticleTopology.TrailVersion ? ParticleTopologyMode.Trail : ParticleTopologyMode.Chain,
                    oldTopology.Ribbon, oldTopology.Width)
                    { TopologyId = oldTopology.TopologyId == Guid.Empty ? Guid.NewGuid() : oldTopology.TopologyId,
                    TopologyName = oldTopology.TopologyName, SuspendedRibbon = suspended }))).ToArray();
        var nextSystem = system with
        {
            Parameters = remainingParameters is { Length: > 0 } ? remainingParameters : null,
            ChildGraph = child with
            {
                Nodes = child.Nodes.Where(node => !removedIds.Contains(node.Id)).ToArray(),
                Connections = child.Connections.Where(edge => !removedIds.Contains(edge.SourceNodeId) &&
                    !removedIds.Contains(edge.TargetNodeId)).ToArray()
            }
        };
        var identities = workspace.RemoveSelectedResourceUses(removedIds) ?? before.ResourceIdentities;
        var nextScope = scope with
        {
            Nodes = scope.Nodes.Where(node => roles is null || node.Id != roles.Id)
                .Select(node => node.Id == systemId ? nextSystem : node).ToArray(),
            Connections = scope.Connections.Where(edge => (roles is null || edge.SourceNodeId != roles.Id && edge.TargetNodeId != roles.Id) &&
                !(edge.TargetNodeId == systemId && edge.TargetPortId is { } port && removedPorts.Contains(port))).ToArray()
        };
        var after = ReplaceGraph(before, _graphPath, 0, nextScope) with { ResourceIdentities = identities };
        GraphValidator.ValidateDocument(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
            LocalizationService.Shared.Get("SharedRibbon.RemoveHistory")));
    }
}
