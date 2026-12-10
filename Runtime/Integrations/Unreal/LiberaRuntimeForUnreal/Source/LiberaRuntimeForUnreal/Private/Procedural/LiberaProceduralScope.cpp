#include "LiberaProceduralScope.h"
#include "liberafx/host/LbProceduralCache.h"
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
        FVector Pivot = FVector::ZeroVector;
        FBoxSphereBounds Bounds;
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
        FTransform Local = FTransform::Identity;
    };
    TSharedPtr<FLiberaProceduralDefinition> Definition;
    std::map<FString, std::shared_ptr<FResource>> Resources;
    std::vector<FDraw> Draws;
    // Model Renderer instances drawing a Procedural Model, by renderer node identity.
    struct FModelUse
    {
        TStrongObjectPtr<UMaterialInterface> Master;
        float Emission = 1;
        std::vector<FDraw> Instances;
    };
    std::map<FString, FModelUse> ModelUses;
    TWeakObjectPtr<ULiberaSpawnableComponent> Owner;
    static FVector Convert(const float* value) { return FVector(value[0], value[2], value[1]) * 100; }
    static FVector3f Direction(const float* value) { return FVector3f(value[0], value[2], value[1]); }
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
        resource.Pivot = Convert(view.pivot);
        resource.Bounds = FBoxSphereBounds(FBox(Convert(view.boundsMin), Convert(view.boundsMax)));
        if (view.vertexRevision == resource.VertexRevision && view.indexRevision == resource.IndexRevision)
        {
            return true;
        }
        auto& upload = resource.Uploads[resource.NextUpload];
        if (!upload.Fence.IsFenceComplete() || upload.Vertices.Num() != view.vertexCount || upload.Indices.Num() != view.indexCount)
        {
            return false;
        }
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            const auto& v = view.vertices[i]; auto& out = upload.Vertices[i];
            out.Position = FVector3f(Convert(v.position));
            out.TextureCoordinate[0] = FVector2f(v.uv[0], v.uv[1]); out.TextureCoordinate[1] = FVector2f(v.uv2[0], v.uv2[1]);
            const auto normal = Direction(v.normal), tangent = Direction(v.tangent);
            out.SetTangents(tangent, FVector3f::CrossProduct(normal, tangent) * -v.tangent[3], normal);
            out.Color = FLinearColor(v.color[0], v.color[1], v.color[2], v.color[3]).ToFColor(false);
        }
        for (auto i = 0u; i < view.indexCount; i += 3)
        {
            upload.Indices[i] = view.indices[i]; upload.Indices[i + 1] = view.indices[i + 2]; upload.Indices[i + 2] = view.indices[i + 1];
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
    if (!definition || (definition->Draws.empty() && definition->Resources.empty() && definition->ModelUses.empty()))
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
            auto key = liberafx::procedural_adapter::staticIdentity(data.Native);
            if (!key.empty()) key.push_back(static_cast<uint8>(owner.GetWorld()->GetFeatureLevel()));
            for (auto slot = 0; slot < 4 && !key.empty(); ++slot)
            {
                if (!data.Textures[slot].IsEmpty())
                    liberafx::procedural_adapter::appendDependency(key, Impl->Resources.at(data.Textures[slot])->Key);
            }
            if (auto shared = cache.find(key))
            {
                Impl->Resources.emplace(id, std::move(shared));
                continue;
            }
            auto resource = std::make_shared<FImpl::FResource>();
            resource->Key = key;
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
    for (const auto& data : definition->Draws)
    {
        const auto* material = data.Material.IsEmpty() ? nullptr : Impl->Resources.at(data.Material).get();
        const auto format = material ? material->Native->definition() : liberafx::procedural_adapter::Definition{};
        auto* master = LiberaProceduralMaterial::Resolve(format.blend == 1, format.doubleSided, error);
        if (!master)
        {
            return false;
        }
        auto draw = FImpl::FDraw{};
        draw.Material.Reset(UMaterialInstanceDynamic::Create(master, &owner));
        auto* texture = material ? material->Gpu->GetTexture() : LiberaProceduralMaterial::WhiteTexture();
        draw.Material->SetTextureParameterValue(TEXT("Texture"), texture);
        draw.Material->SetScalarParameterValue(TEXT("Emission"), material ? format.emission : 1);
        draw.Primitive = MakeUnique<FLiberaNativeRibbonPrimitive>();
        auto& model = *Impl->Resources.at(data.Model);
        draw.Primitive->SetLocalBounds(model.Bounds);
        if (!draw.Primitive->Create(owner, draw.Material.Get(), FTransform::Identity, model.Geometry))
        {
            error = TEXT("Cannot create procedural native draw primitive.");
            return false;
        }
        draw.Primitive->SetVisible(false);
        Impl->Draws.push_back(MoveTemp(draw));
    }
    return true;
}
bool FLiberaProceduralScope::Update(const liberafx::procedural_adapter::Read& read, double time,
    const FTransform& ownerTransform, bool visible, FString& error)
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
    for (auto i = std::size_t{}; i < Impl->Draws.size(); ++i)
    {
        const auto& data = Impl->Definition->Draws[i]; auto& draw = Impl->Draws[i];
        float values[4][4]{};
        for (auto c = 0u; c < 4; ++c)
        {
            if (liberafx::procedural_adapter::read(data.Inputs[c], read, values[c]) != LIBERA_OK)
            {
                error = TEXT("Cannot read procedural draw input.");
                return false;
            }
        }
        draw.Local = FTransform(FRotator(values[1][1], values[1][2], values[1][0]),
            FVector(values[0][0], values[0][1], values[0][2]), FVector(values[2][0], values[2][1], values[2][2]));
        const auto& model = *Impl->Resources.at(data.Model);
        draw.Local.SetTranslation(draw.Local.GetTranslation() - draw.Local.TransformVector(model.Pivot));
        draw.Primitive->SetLocalBounds(model.Bounds);
        draw.Material->SetVectorParameterValue(TEXT("Tint"), FLinearColor(values[3][0], values[3][1], values[3][2], values[3][3]));
        if (!data.Material.IsEmpty())
        {
            BindMaterial(data.Material, draw.Material.Get());
        }
    }
    SetPresentation(ownerTransform, visible);
    return true;
}
void FLiberaProceduralScope::SetPresentation(const FTransform& transform, bool visible)
{
    for (auto& draw : Impl->Draws)
    {
        draw.Primitive->SetTransform(draw.Local * transform); draw.Primitive->SetVisible(visible);
    }
}
int32 FLiberaProceduralScope::DrawCount() const { return Impl->Draws.size(); }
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
