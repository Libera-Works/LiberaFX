using LiberaFx.Models.Resources;
using LiberaFx.Services.Compilation;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Assets;

public enum ResourceTargetKind { RenderAsset, MaterialTexture, GpuTexture, RenderMaterial, PointSetMesh, EngineTexture, PointTexture }
public sealed record ResourceAssignmentTarget(Guid NodeId, ResourceTargetKind Kind, string Id, string Label)
{
    public override string ToString() => Label;
}

public static class ResourceAssignment
{
    public static ResourceAssignmentTarget? TargetForParameter(GraphNodeViewModel node, string parameterId)
    {
        ArgumentNullException.ThrowIfNull(node);
        ArgumentException.ThrowIfNullOrWhiteSpace(parameterId);
        if (PointSetMeshResolution.IsMeshNode(node.Definition.Kind))
            return parameterId == PointSetMeshResolution.Location ? new(node.Id, ResourceTargetKind.PointSetMesh, parameterId,
                LocalizationService.Shared.Get("Resources.PointSetMeshTarget", node.Name)) : null;
        if (EngineTextureWiring.IsEngineTexture(node.Definition.Kind))
            return parameterId == "assetPath" ? new(node.Id, ResourceTargetKind.EngineTexture, parameterId,
                LocalizationService.Shared.Get("Resources.EngineTextureTarget", node.Name)) : null;
        if (PointAttributeCompilation.IsTextureNode(node.Definition.Kind))
            return parameterId == PointAttributeCompilation.TextureLocation ? new(node.Id, ResourceTargetKind.PointTexture, parameterId,
                LocalizationService.Shared.Get("Resources.PointTextureTarget", node.Name)) : null;
        if (!RenderNodeSchema.IsRenderNode(node.Definition))
        {
            return null;
        }
        if (parameterId == "assetPath" && node.Definition.TypeName != "GpuParticle")
            return new(node.Id, ResourceTargetKind.RenderAsset, parameterId,
                LocalizationService.Shared.Get("Resources.RenderTarget", node.Name));
        if (RenderNodeSchema.TryGetMaterialSlot(parameterId, out var slot) &&
            RenderNodeSchema.ReadMaterials(node.Definition, node.Parameters).Any(material => material.Slot == slot))
            return new(node.Id, ResourceTargetKind.RenderMaterial, parameterId,
                LocalizationService.Shared.Get("Resources.MaterialSlot", slot));
        var parameter = RenderNodeSchema.Read(node.Definition, node.Parameters)
            .FirstOrDefault(candidate => candidate.Id == parameterId && candidate.Kind == "texture");
        return parameter is null ? null : new(node.Id, ResourceTargetKind.MaterialTexture, parameter.Id,
            LocalizationService.Shared.Get("Resources.MaterialTarget",
                parameter.Slot, parameter.Name, parameter.Association, parameter.Index));
    }

    public static string? AssetClassForParameter(GraphNodeViewModel node, string parameterId)
    {
        if (TargetForParameter(node, parameterId) is not { } target) return null;
        return target.Kind switch
        {
            ResourceTargetKind.RenderAsset => RenderNodeSchema.IsModelDraw(node.Definition) ? "model" : "texture",
            ResourceTargetKind.RenderMaterial => "material",
            ResourceTargetKind.PointSetMesh => "model",
            _ => "texture"
        };
    }

    // #97: the Resource Identity location of a slot (null: not recorded per engine).
    public static string? Location(ResourceAssignmentTarget target) => target.Kind switch
    {
        ResourceTargetKind.RenderAsset or ResourceTargetKind.EngineTexture => "assetPath",
        ResourceTargetKind.RenderMaterial when RenderNodeSchema.TryGetMaterialSlot(target.Id, out var slot) => $"material:{slot}",
        ResourceTargetKind.MaterialTexture => "texture:" + target.Id,
        ResourceTargetKind.PointSetMesh => PointSetMeshResolution.Location,
        ResourceTargetKind.PointTexture => PointAttributeCompilation.TextureLocation,
        _ => null
    };

    public static IReadOnlyList<ResourceAssignmentTarget> Targets(GraphNodeViewModel node, EngineAsset asset)
    {
        var targets = new List<ResourceAssignmentTarget>();
        if (PointSetMeshResolution.IsResourceNode(node.Definition.Kind) || EngineTextureWiring.IsEngineTexture(node.Definition.Kind))
        {
            var only = TargetForParameter(node, PointSetMeshResolution.IsMeshNode(node.Definition.Kind) ? PointSetMeshResolution.Location
                : PointAttributeCompilation.IsTextureNode(node.Definition.Kind) ? PointAttributeCompilation.TextureLocation : "assetPath");
            if (only is not null && asset.AssetClass == AssetClassForParameter(node, only.Id)) targets.Add(only);
            return targets;
        }
        if (node.IsGpuParticle && asset.AssetClass == "texture")
            targets.AddRange(GpuParticleEditorService.TextureResources(GpuParticleEditorService.ReadState(node))
                .Select(resource => new ResourceAssignmentTarget(node.Id, ResourceTargetKind.GpuTexture,
                    resource.Id, LocalizationService.Shared.Get("Resources.GpuTarget", resource.Id))));
        if (!RenderNodeSchema.IsRenderNode(node.Definition))
        {
            return targets;
        }
        var expected = RenderNodeSchema.IsModelDraw(node.Definition) ? "model" : "texture";
        if (asset.AssetClass == expected && node.Definition.TypeName is not ("GpuParticle" or "EngineMaterial"))
            targets.Add(new(node.Id, ResourceTargetKind.RenderAsset, "assetPath",
                LocalizationService.Shared.Get("Resources.RenderTarget", node.Name)));
        if (asset.AssetClass == "material")
        {
            var materials = RenderNodeSchema.ReadMaterials(node.Definition, node.Parameters);
            if (materials.Count == 0 && node.Definition.TypeName is "CpuParticleSpriteDraw" or "GpuParticle" or "EngineMaterial")
            {
                targets.Add(new(node.Id, ResourceTargetKind.RenderMaterial,
                    RenderNodeSchema.MaterialSlotId(0),
                    LocalizationService.Shared.Get("Resources.MaterialSlot", 0)));
            }
            else
            {
                targets.AddRange(materials.Select(material =>
                    new ResourceAssignmentTarget(node.Id, ResourceTargetKind.RenderMaterial,
                        RenderNodeSchema.MaterialSlotId(material.Slot),
                        LocalizationService.Shared.Get("Resources.MaterialSlot", material.Slot))));
            }
        }
        if (asset.AssetClass == "texture")
            targets.AddRange(RenderNodeSchema.Read(node.Definition, node.Parameters)
                .Where(parameter => parameter.Kind == "texture")
                .Select(parameter => new ResourceAssignmentTarget(node.Id, ResourceTargetKind.MaterialTexture,
                    parameter.Id, LocalizationService.Shared.Get("Resources.MaterialTarget",
                        parameter.Slot, parameter.Name, parameter.Association, parameter.Index))));
        return targets;
    }

    // #97: with the engine's project, the pick is also recorded as that project's asset for the slot (one undo step).
    public static void Assign(GraphWorkspaceViewModel graph, GraphNodeViewModel node, EngineAsset asset,
        ResourceAssignmentTarget target, EngineProjectIdentity? project)
    {
        if (project is null || Location(target) is not { } location || project.Engine != asset.Engine)
        {
            Assign(graph, node, asset, target);
            return;
        }
        graph.EditWithResourceIdentities(RecordEdit(graph, node, asset, target, project, location),
            () => Assign(graph, node, asset, target),
            LocalizationService.Shared.Get("Resources.EngineAssetRecorded", asset.Engine));
    }

    // Records an already assigned pick for the engine's project only (the project became ready after the pick).
    public static void Record(GraphWorkspaceViewModel graph, GraphNodeViewModel node, EngineAsset asset,
        ResourceAssignmentTarget target, EngineProjectIdentity project)
    {
        if (Location(target) is not { } location || project.Engine != asset.Engine || !graph.Nodes.Contains(node)) return;
        graph.EditResourceIdentityDocument(RecordEdit(graph, node, asset, target, project, location),
            LocalizationService.Shared.Get("Resources.EngineAssetRecorded", asset.Engine));
    }

    private static Func<ResourceIdentityDocument?, ResourceIdentityDocument> RecordEdit(GraphWorkspaceViewModel graph,
        GraphNodeViewModel node, EngineAsset asset, ResourceAssignmentTarget target, EngineProjectIdentity project, string location)
    {
        var binding = EngineResourceBindings.BindingFor(asset);
        var kind = target.Kind switch
        {
            ResourceTargetKind.RenderMaterial => "material",
            ResourceTargetKind.MaterialTexture or ResourceTargetKind.EngineTexture => "texture",
            _ => AssetClassForParameter(node, target.Id) ?? asset.AssetClass
        };
        var scope = graph.CurrentGraphPath;
        return document => EngineResourceBindings.Record(document, node.Id, scope, location, kind, asset.Name, project, binding);
    }

    public static void Assign(GraphWorkspaceViewModel graph, GraphNodeViewModel node, EngineAsset asset,
        ResourceAssignmentTarget target)
    {
        if (!graph.Nodes.Contains(node) || !Targets(node, asset).Any(current =>
            current.NodeId == target.NodeId && current.Kind == target.Kind && current.Id == target.Id))
            throw new ArgumentException("The selected resource target is no longer available.");
        PreviewAssetStore.ValidateAssetPath(asset.Path);
        switch (target.Kind)
        {
            case ResourceTargetKind.RenderAsset:
                RenderNodeAuthoring.AssignAsset(graph, node, asset);
                break;
            case ResourceTargetKind.MaterialTexture:
                graph.SetParameter(node, target.Id, System.Text.Json.JsonSerializer.SerializeToElement(asset.Path));
                break;
            case ResourceTargetKind.RenderMaterial:
                if (!RenderNodeSchema.TryGetMaterialSlot(target.Id, out var slot))
                    throw new ArgumentException("The selected material slot is invalid.");
                graph.AssignRenderMaterial(node, asset, slot);
                break;
            case ResourceTargetKind.GpuTexture:
                GpuParticleEditorService.AssignTextureResource(graph, node, asset, target.Id);
                break;
            case ResourceTargetKind.PointSetMesh:
            case ResourceTargetKind.EngineTexture:
            case ResourceTargetKind.PointTexture:
                graph.SetParameter(node, target.Id, System.Text.Json.JsonSerializer.SerializeToElement(asset.Path));
                break;
        }
    }
}
