#include "LiberaProceduralScope.h"
#include "liberafx/host/LbProceduralCache.h"
#include "liberafx/LbCoordinateBasis.h"
#include "LiberaProceduralScopeInternal.h"
#include "LiberaProceduralGeometry.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralGpu.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaSpawnableComponent.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "liberafx/procedural/LbParticleMaterial.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"

struct FLiberaProceduralScope::FImpl
{
    struct FResource
    {
        TStrongObjectPtr<UTexture2D> Program;
        float LocalTime = 0;
        liberafx::procedural_adapter::Identity Key;
        std::shared_ptr<FResource> RetainedDependencies[4];
        TUniquePtr<liberafx::procedural_adapter::Resource> Native;
        TUniquePtr<FLiberaProceduralGpu> Gpu;
        TSharedPtr<FLiberaProceduralGeometry, ESPMode::ThreadSafe> Geometry;
        struct FUpload
        {
            TArray<FDynamicMeshVertex> Vertices;
            TArray<uint32> Indices;
            FRenderCommandFence Fence;
        };
        FUpload Uploads[3];
        uint32 NextUpload = 0;
        uint64 Revision = 0, VertexRevision = 0, IndexRevision = 0, Dependencies[4]{};
        // #181: the static mesh a GPU Model Renderer instances, and the revisions it was built from.
        TStrongObjectPtr<UStaticMesh> GpuMesh;
        uint64 GpuMeshVertexRevision = 0, GpuMeshIndexRevision = 0;
        FVector Pivot = FVector::ZeroVector;
        FBoxSphereBounds Bounds;
        // #162: the host basis the model's vertices were converted with (part of the cache key).
        liberafx::CoordinateBasis Basis{};
        ~FResource()
        {
            for (auto& upload : Uploads)
            {
                upload.Fence.Wait();
            }
        }
    };
    struct FDraw
    {
        TUniquePtr<FLiberaNativeRibbonPrimitive> Primitive;
        TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    };
    TSharedPtr<FLiberaProceduralDefinition> Definition;
    std::map<FString, std::shared_ptr<FResource>> Resources;
    // Model Renderer instances drawing a Procedural Model, by renderer node identity.
    struct FModelUse
    {
        TStrongObjectPtr<UMaterialInterface> Master;
        float Emission = 1;
        std::vector<FDraw> Instances;
    };
    std::map<FString, FModelUse> ModelUses;
    TWeakObjectPtr<ULiberaSpawnableComponent> Owner;
    // #162: effect space (metres, Y up) into the owner's host space with its real basis (axes and units per metre),
    // like every other conversion; the model transforms around these vertices come from the same basis.
    static FVector Convert(const liberafx::CoordinateBasis& basis, const float* value)
    {
        const double source[3] = {value[0], value[1], value[2]};
        double host[3] = {};
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Position, true, source, 3, host) !=
            liberafx::Result::Ok)
            return FVector::ZeroVector;
        return FVector(host[0], host[1], host[2]);
    }
    static FVector3f Direction(const liberafx::CoordinateBasis& basis, const float* value)
    {
        const double source[3] = {value[0], value[1], value[2]};
        double host[3] = {};
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Direction, true, source, 3, host) !=
            liberafx::Result::Ok)
            return FVector3f::ZeroVector;
        return FVector3f(host[0], host[1], host[2]);
    }
    // A mirroring basis (an odd number of swaps or negated axes) turns the triangles inside out: flip the winding.
    static bool Mirrors(const liberafx::CoordinateBasis& basis)
    {
        auto determinant = 1;
        for (auto i = 0; i < 3; ++i)
        {
            if (basis.axes[i] < 0) determinant = -determinant;
            for (auto j = i + 1; j < 3; ++j)
                if (FMath::Abs(basis.axes[i]) > FMath::Abs(basis.axes[j])) determinant = -determinant;
        }
        return determinant < 0;
    }
    static bool UploadProgram(FResource& resource)
    {
        const auto& operations = resource.Native->operations();
        const auto texels = liberafx::procedural::materialProgramTexels(operations.data(), operations.size());
        if (!resource.Program.IsValid())
        {
            auto* texture = UTexture2D::CreateTransient(4, 32, PF_A32B32G32R32F);
            if (!texture)
            {
                return false;
            }
            texture->SRGB = false; texture->Filter = TF_Nearest;
            texture->AddressX = texture->AddressY = TA_Clamp;
            auto& mip = texture->GetPlatformData()->Mips[0];
            auto* data = mip.BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memcpy(data, texels.data(), sizeof(texels)); mip.BulkData.Unlock();
            texture->UpdateResource(); resource.Program.Reset(texture);
        }
        else
        {
            auto* bytes = new uint8[sizeof(texels)];
            FMemory::Memcpy(bytes, texels.data(), sizeof(texels));
            auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, 4, 32);
            resource.Program->UpdateTextureRegions(0, 1, region, 64, 16, bytes,
                [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
        }
        return true;
    }
    bool Upload(FResource& resource)
    {
        auto view = LiberaProceduralModelView{};
        if (resource.Native->view(view) != LIBERA_OK)
        {
            return false;
        }
        const auto& basis = resource.Basis;
        resource.Pivot = Convert(basis, view.pivot);
        auto box = FBox(ForceInit);
        box += Convert(basis, view.boundsMin);
        box += Convert(basis, view.boundsMax);
        resource.Bounds = FBoxSphereBounds(box);
        if (view.vertexRevision == resource.VertexRevision && view.indexRevision == resource.IndexRevision)
        {
            return true;
        }
        auto& upload = resource.Uploads[resource.NextUpload];
        if (!upload.Fence.IsFenceComplete() || upload.Vertices.Num() != view.vertexCount || upload.Indices.Num() != view.indexCount)
        {
            return false;
        }
        const auto mirrors = Mirrors(basis);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            const auto& v = view.vertices[i]; auto& out = upload.Vertices[i];
            out.Position = FVector3f(Convert(basis, v.position));
            out.TextureCoordinate[0] = FVector2f(v.uv[0], v.uv[1]); out.TextureCoordinate[1] = FVector2f(v.uv2[0], v.uv2[1]);
            const auto normal = Direction(basis, v.normal), tangent = Direction(basis, v.tangent);
            out.SetTangents(tangent, FVector3f::CrossProduct(normal, tangent) * (mirrors ? -v.tangent[3] : v.tangent[3]),
                normal);
            out.Color = FLinearColor(v.color[0], v.color[1], v.color[2], v.color[3]).ToFColor(false);
        }
        for (auto i = 0u; i < view.indexCount; i += 3)
        {
            upload.Indices[i] = view.indices[i];
            upload.Indices[i + 1] = view.indices[mirrors ? i + 2 : i + 1];
            upload.Indices[i + 2] = view.indices[mirrors ? i + 1 : i + 2];
        }
        resource.Geometry->Submit(upload.Vertices, upload.Indices, resource.IndexRevision != view.indexRevision, upload.Fence);
        resource.VertexRevision = view.vertexRevision; resource.IndexRevision = view.indexRevision;
        resource.NextUpload = (resource.NextUpload + 1) % 3;
        return true;
    }
};
FLiberaProceduralScope::FLiberaProceduralScope() : Impl(MakeUnique<FImpl>()) {}
FLiberaProceduralScope::~FLiberaProceduralScope() = default;
bool FLiberaProceduralScope::Create(ULiberaSpawnableComponent& owner,
    const TSharedPtr<FLiberaProceduralDefinition>& definition, FString& error)
{
    Impl->Definition = definition;
    if (!definition || (definition->Resources.empty() && definition->ModelUses.empty()))
    {
        return true;
    }
    if (!owner.GetWorld())
    {
        error = TEXT("Procedural rendering requires a world owner.");
        return false;
    }
    for (auto phase = 0u; phase < 3; ++phase)
    {
        for (const auto& [id, data] : definition->Resources)
        {
            if (data.Native.kind != phase)
            {
                continue;
            }
            static auto cache = liberafx::procedural_adapter::StaticResourceCache<FImpl::FResource>{};
            // Core's identity (textures included) is per output; GPU outputs are also per feature level.
            auto key = data.Identity;
            if (!key.empty()) key.push_back(static_cast<uint8>(owner.GetWorld()->GetFeatureLevel()));
            // #162: a model's vertices are converted into the owner's host basis, so the basis is part of its key.
            const auto basis = owner.EffectCoordinateBasis();
            if (!key.empty() && phase == 0)
            {
                for (const auto axis : basis.axes) key.push_back(static_cast<uint8>(static_cast<int8>(axis)));
                const auto* units = reinterpret_cast<const uint8*>(&basis.unitsPerMetre);
                key.insert(key.end(), units, units + sizeof(basis.unitsPerMetre));
            }
            if (auto shared = cache.find(key))
            {
                Impl->Resources.emplace(id, std::move(shared));
                continue;
            }
            auto resource = std::make_shared<FImpl::FResource>();
            resource->Key = key;
            resource->Basis = basis;
            resource->Native = MakeUnique<liberafx::procedural_adapter::Resource>(data.Native);
            if (resource->Native->initialize() != LIBERA_OK)
            {
                error = TEXT("Cannot initialize procedural resource.");
                return false;
            }
            if (phase == 0)
            {
                auto view = LiberaProceduralModelView{};
                if (resource->Native->view(view) != LIBERA_OK)
                {
                    return false;
                }
                resource->Geometry = MakeShared<FLiberaProceduralGeometry, ESPMode::ThreadSafe>(owner.GetWorld()->GetFeatureLevel());
                for (auto& upload : resource->Uploads)
                {
                    upload.Vertices.SetNumUninitialized(view.vertexCount); upload.Indices.SetNumUninitialized(view.indexCount);
                }
                if (!Impl->Upload(*resource))
                {
                    error = TEXT("Cannot upload procedural model.");
                    return false;
                }
            }
            else
            {
                UTexture* textures[4]{};
                for (auto i = 0; i < 4; ++i)
                {
                    if (!data.Textures[i].IsEmpty())
                    {
                        resource->RetainedDependencies[i] = Impl->Resources.at(data.Textures[i]);
                        textures[i] = resource->RetainedDependencies[i]->Gpu->GetTexture();
                    }
                }
                resource->Gpu = MakeUnique<FLiberaProceduralGpu>();
                if (!resource->Gpu->Initialize(data.Native.resolution, data.Native.pixel.operationCount,
                    data.Native.pixel.outputRegister, MakeArrayView(textures), error))
                {
                    return false;
                }
                if (phase == 2 && !FImpl::UploadProgram(*resource))
                {
                    error = TEXT("Cannot allocate procedural material program.");
                    return false;
                }
            }
            cache.insert(key, resource);
            Impl->Resources.emplace(id, std::move(resource));
        }
    }
    Impl->Owner = &owner;
    for (const auto& [system, use] : definition->ModelUses)
    {
        const auto* material = use.Material.IsEmpty() ? nullptr : Impl->Resources.at(use.Material).get();
        const auto format = material ? material->Native->definition() : liberafx::procedural_adapter::Definition{};
        auto modelUse = FImpl::FModelUse{};
        modelUse.Master.Reset(LiberaProceduralMaterial::Resolve(format.blend == 1, format.doubleSided, error));
        if (!modelUse.Master.IsValid()) return false;
        modelUse.Emission = material ? format.emission : 1;
        Impl->ModelUses.emplace(system, MoveTemp(modelUse));
    }
    return true;
}
bool FLiberaProceduralScope::Update(const liberafx::procedural_adapter::Read& read, double time, FString& error)
{
    if (!Impl->Definition)
    {
        return true;
    }
    for (auto phase = 0u; phase < 3; ++phase)
    {
        for (auto& [id, resource] : Impl->Resources)
        {
            const auto& definition = Impl->Definition->Resources.at(id);
            if (definition.Native.kind != phase)
            {
                continue;
            }
            if (!resource->Key.empty() && resource->Revision != 0)
            {
                continue;
            }
            auto dirty = false;
            const auto result = resource->Native->update(read, time, dirty);
            resource->LocalTime = static_cast<float>(time);
            if (result != LIBERA_OK)
            {
                error = FString::Printf(TEXT("Procedural evaluation failed (%d)."), result);
                return false;
            }
            for (auto i = 0; i < 4; ++i)
            {
                if (!definition.Textures[i].IsEmpty())
                {
                    const auto revision = Impl->Resources.at(definition.Textures[i])->Revision;
                    dirty = dirty || resource->Dependencies[i] != revision; resource->Dependencies[i] = revision;
                }
            }
            if (dirty)
            {
                const auto& operations = resource->Native->operations();
                if (resource->Geometry ? !Impl->Upload(*resource) : !resource->Gpu->Update(operations.data(), operations.size(), time))
                {
                    error = TEXT("Procedural upload capacity is busy or unavailable.");
                    return false;
                }
                if (resource->Program.IsValid() && !FImpl::UploadProgram(*resource))
                {
                    return false;
                }
                ++resource->Revision;
            }
        }
    }
    return true;
}
bool FLiberaProceduralScope::PresentModel(const FString& system, TConstArrayView<FTransform> transforms,
    TConstArrayView<FLinearColor> colors, bool visible, FString& error, const FLiberaDrawPlacement* placement)
{
    const auto found = Impl->ModelUses.find(system);
    auto* owner = Impl->Owner.Get();
    if (found == Impl->ModelUses.end() || !owner || !Impl->Definition || transforms.Num() != colors.Num())
    {
        error = TEXT("A procedural model renderer lost its procedural scope.");
        return false;
    }
    const auto& definition = Impl->Definition->ModelUses.at(system);
    auto& use = found->second;
    const auto& model = *Impl->Resources.at(definition.Model);
    auto* texture = definition.Material.IsEmpty() ? LiberaProceduralMaterial::WhiteTexture()
        : Impl->Resources.at(definition.Material)->Gpu->GetTexture();
    while (use.Instances.size() < static_cast<std::size_t>(transforms.Num()))
    {
        auto draw = FImpl::FDraw{};
        draw.Material.Reset(UMaterialInstanceDynamic::Create(use.Master.Get(), owner));
        draw.Primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        if (placement) draw.Primitive->Placement = *placement;
        draw.Primitive->SetLocalBounds(model.Bounds);
        if (!draw.Material.IsValid() || !draw.Primitive->Create(*owner, draw.Material.Get(), FTransform::Identity, model.Geometry))
        {
            error = TEXT("Cannot create procedural model primitive.");
            return false;
        }
        use.Instances.push_back(MoveTemp(draw));
    }
    use.Instances.resize(transforms.Num());
    for (auto index = 0; index < transforms.Num(); ++index)
    {
        auto& draw = use.Instances[index];
        draw.Material->SetTextureParameterValue(TEXT("Texture"), texture);
        draw.Material->SetScalarParameterValue(TEXT("Emission"), use.Emission);
        draw.Material->SetVectorParameterValue(TEXT("Tint"), colors[index]);
        if (!definition.Material.IsEmpty()) BindMaterial(definition.Material, draw.Material.Get());
        // The model's pivot first, then the instance placement.
        draw.Primitive->SetLocalBounds(model.Bounds);
        draw.Primitive->SetTransform(FTransform(-model.Pivot) * transforms[index]);
        draw.Primitive->SetVisible(visible);
    }
    return true;
}
bool FLiberaProceduralScope::GetMaterialBinding(const FString& resourceId, FLiberaProceduralMaterialBinding& output) const
{
    const auto found = Impl->Resources.find(resourceId);
    if (found == Impl->Resources.end() || !found->second->Program.IsValid())
    {
        return false;
    }
    const auto& resource = *found->second;
    const auto& definition = resource.Native->definition();
    output.Program = resource.Program.Get(); output.Count = definition.pixel.operationCount;
    output.OutputRegister = definition.pixel.outputRegister; output.Time = resource.LocalTime; output.Emission = definition.emission;
    for (auto slot = 0; slot < 4; ++slot)
    {
        output.Textures[slot] = resource.RetainedDependencies[slot] ? resource.RetainedDependencies[slot]->Gpu->GetTexture() : LiberaProceduralMaterial::WhiteTexture();
    }
    return true;
}
bool FLiberaProceduralScope::BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material) const
{
    auto binding = FLiberaProceduralMaterialBinding{};
    if (!material || !GetMaterialBinding(resourceId, binding))
    {
        return false;
    }
    material->SetTextureParameterValue(TEXT("PixelProgram"), binding.Program);
    material->SetScalarParameterValue(TEXT("PixelCount"), binding.Count);
    material->SetScalarParameterValue(TEXT("PixelOutput"), binding.OutputRegister);
    material->SetScalarParameterValue(TEXT("PixelTime"), binding.Time);
    material->SetScalarParameterValue(TEXT("Emission"), binding.Emission);
    // #162: Depth / Camera Fade read host-unit depths; the master turns them into metres with the effect's basis.
    if (const auto* owner = Impl->Owner.Get())
    {
        const auto units = owner->EffectCoordinateBasis().unitsPerMetre;
        material->SetScalarParameterValue(TEXT("MetresPerUnit"), units > 0 ? static_cast<float>(1.0 / units) : 0.01f);
    }
    for (auto slot = 0; slot < 4; ++slot)
    {
        material->SetTextureParameterValue(FName(*FString::Printf(TEXT("PixelTexture%d"), slot)), binding.Textures[slot]);
    }
    return true;
}

UTexture* FLiberaProceduralScope::GetResourceTexture(const FString& resourceId) const
{
    if (!Impl || resourceId.IsEmpty())
    {
        return nullptr;
    }
    const auto found = Impl->Resources.find(resourceId);
    if (found == Impl->Resources.end() || !found->second || !found->second->Gpu)
    {
        return nullptr;
    }
    return found->second->Gpu->GetTexture();
}

UStaticMesh* FLiberaProceduralScope::GetModelMesh(const FString& resourceId, FString& error)
{
    const auto found = Impl ? Impl->Resources.find(resourceId) : decltype(Impl->Resources.end()){};
    if (!Impl || found == Impl->Resources.end() || !found->second || !found->second->Geometry)
    {
        error = TEXT("A GPU Model Renderer's Procedural Model is not a model of this scope.");
        return nullptr;
    }
    auto& resource = *found->second;
    auto view = LiberaProceduralModelView{};
    if (resource.Native->view(view) != LIBERA_OK || view.vertexCount == 0 || view.indexCount < 3)
    {
        error = TEXT("A GPU Model Renderer's Procedural Model has no triangles.");
        return nullptr;
    }
    if (resource.GpuMesh.IsValid() && resource.GpuMeshVertexRevision == view.vertexRevision &&
        resource.GpuMeshIndexRevision == view.indexRevision)
        return resource.GpuMesh.Get();
    // The same conversion as Upload (host basis, mirrored winding), with the pivot moved to the instance origin: a GPU
    // instance's transform places the model like a CPU model's FTransform(-Pivot) * particle.
    const auto& basis = resource.Basis;
    const auto pivot = FVector3f(FImpl::Convert(basis, view.pivot));
    const auto mirrors = FImpl::Mirrors(basis);
    auto description = FMeshDescription{};
    auto attributes = FStaticMeshAttributes(description);
    attributes.Register();
    attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const auto group = description.CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = TEXT("Procedural");
    auto instances = TArray<FVertexInstanceID>{};
    instances.Reserve(view.vertexCount);
    for (auto i = 0u; i < view.vertexCount; ++i)
    {
        const auto& v = view.vertices[i];
        const auto vertex = description.CreateVertex();
        attributes.GetVertexPositions()[vertex] = FVector3f(FImpl::Convert(basis, v.position)) - pivot;
        const auto instance = description.CreateVertexInstance(vertex);
        attributes.GetVertexInstanceUVs().Set(instance, 0, FVector2f(v.uv[0], v.uv[1]));
        attributes.GetVertexInstanceUVs().Set(instance, 1, FVector2f(v.uv2[0], v.uv2[1]));
        attributes.GetVertexInstanceNormals()[instance] = FImpl::Direction(basis, v.normal);
        attributes.GetVertexInstanceTangents()[instance] = FImpl::Direction(basis, v.tangent);
        attributes.GetVertexInstanceBinormalSigns()[instance] = mirrors ? -v.tangent[3] : v.tangent[3];
        attributes.GetVertexInstanceColors()[instance] = FVector4f(v.color[0], v.color[1], v.color[2], v.color[3]);
        instances.Add(instance);
    }
    for (auto i = 0u; i + 2 < view.indexCount; i += 3)
    {
        const auto a = view.indices[i], b = view.indices[mirrors ? i + 2 : i + 1], c = view.indices[mirrors ? i + 1 : i + 2];
        if (a >= view.vertexCount || b >= view.vertexCount || c >= view.vertexCount) continue;
        description.CreateTriangle(group, {instances[a], instances[b], instances[c]});
    }
    auto* mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Procedural")));
    auto parameters = UStaticMesh::FBuildMeshDescriptionsParams{};
    parameters.bBuildSimpleCollision = false;
    parameters.bFastBuild = true;
    parameters.bAllowCpuAccess = false;
    if (!mesh->BuildFromMeshDescriptions({&description}, parameters))
    {
        error = TEXT("Cannot build a GPU Model Renderer's Procedural Model mesh.");
        return nullptr;
    }
    resource.GpuMesh.Reset(mesh);
    resource.GpuMeshVertexRevision = view.vertexRevision;
    resource.GpuMeshIndexRevision = view.indexRevision;
    return mesh;
}
