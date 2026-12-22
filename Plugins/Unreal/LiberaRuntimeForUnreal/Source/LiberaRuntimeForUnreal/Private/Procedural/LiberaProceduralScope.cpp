#include "LiberaProceduralScope.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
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
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include <algorithm>

struct FLiberaProceduralScope::FImpl
{
    struct FResource
    {
        // A material's pixel program: shared by every effect of the template while its inputs are constant (#300), else
        // this resource's own, uploaded when a value changes.
        std::shared_ptr<TStrongObjectPtr<UTexture2D>> Program;
        bool bSharedProgram = false;
        double LocalTime = 0;
        bool bReadsLodFade = false; // #285: the pixel program has the LOD Fade operation
        liberafx::procedural_adapter::Identity Key;
        std::shared_ptr<FResource> RetainedDependencies[4];
        TUniquePtr<liberafx::procedural_adapter::Resource> Native;
        // The evaluated texture. A material's is made on the first request (GetResourceTexture, or a texture that reads
        // it): a draw that runs the program in its pixels never needs it (#300).
        TUniquePtr<FLiberaProceduralGpu> Gpu;
        TStrongObjectPtr<UTexture2D> File; // #357: the asset that shows the texture instead; then there is no Gpu
        UTexture* Texture() const { return File.IsValid() ? File.Get() : Gpu ? Gpu->GetTexture() : nullptr; }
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
        FVector3f GpuMeshPivot = FVector3f::ZeroVector; // the vertices are relative to it, and it can move alone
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
    TSharedPtr<FLiberaProceduralDefinition> Definition;
    std::map<FString, std::shared_ptr<FResource>> Resources;
    TWeakObjectPtr<ULiberaSpawnableComponent> Owner;
    float LocalTime = 0;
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
    // A basis with an odd number of swaps or negated axes. Core's faces point along (b - a) x (c - a); Unreal's, in a space of the
    // same hand, the other way. So the winding is turned unless the basis mirrors, which turns it already.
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
    // Makes resource's program: the shared one of its constant rows (#300), else its own.
    static bool MakeProgram(FResource& resource)
    {
        const auto constant = liberafx::procedural_adapter::constantProgram(resource.Native->definition());
        if (constant.empty()) return UploadProgram(resource, resource.Native->rows());
        static auto programs = liberafx::procedural_adapter::StaticResourceCache<TStrongObjectPtr<UTexture2D>>{};
        const auto* bytes = reinterpret_cast<const uint8*>(constant.data());
        const auto key = liberafx::procedural_adapter::Identity(bytes, bytes + constant.size() * sizeof(constant[0]));
        resource.Program = programs.find(key);
        if (!UploadProgram(resource, constant)) return false;
        resource.bSharedProgram = true;
        programs.insert(key, resource.Program);
        return true;
    }
    // Writes the rows into resource's own program texture (made when there is none). A shared one has them already.
    static bool UploadProgram(FResource& resource, const std::vector<float>& rows)
    {
        resource.bReadsLodFade = liberafx::procedural_adapter::readsLodFade(resource.Native->definition());
        constexpr auto width = static_cast<uint32>(liberafx::procedural::kLbProgramTextureWidth);
        const auto height = static_cast<uint32>(liberafx::procedural::programTextureHeight(rows.size() / 4));
        if (!resource.Program)
        {
            auto* texture = UTexture2D::CreateTransient(width, height, PF_A32B32G32R32F);
            if (!texture)
            {
                return false;
            }
            texture->SRGB = false; texture->Filter = TF_Nearest;
            texture->AddressX = texture->AddressY = TA_Clamp;
            auto& mip = texture->GetPlatformData()->Mips[0];
            auto* data = mip.BulkData.Lock(LOCK_READ_WRITE);
            liberafx::procedural::programTexels(rows.data(), rows.size(), static_cast<float*>(data)); mip.BulkData.Unlock();
            texture->UpdateResource(); resource.Program = std::make_shared<TStrongObjectPtr<UTexture2D>>(texture);
        }
        else if (resource.Revision != 0)
        {
            auto* bytes = new uint8[width * height * 16];
            liberafx::procedural::programTexels(rows.data(), rows.size(), reinterpret_cast<float*>(bytes));
            auto* region = new FUpdateTextureRegion2D(0, 0, 0, 0, width, height);
            (*resource.Program)->UpdateTextureRegions(0, 1, region, width * 16, 16, bytes,
                [](uint8* data, const FUpdateTextureRegion2D* regions) { delete[] data; delete regions; });
        }
        return true;
    }
    static TConstArrayView<float> Rows(const FResource& resource)
    {
        const auto& rows = resource.Native->rows();
        return TConstArrayView<float>(rows.data(), static_cast<int32>(rows.size()));
    }
    // The evaluated texture of resource, made now when nothing asked before.
    static bool EnsureTexture(FResource& resource, FString& error)
    {
        if (resource.Gpu || resource.File.IsValid()) return true;
        UTexture* textures[4]{};
        for (auto i = 0; i < 4; ++i)
        {
            auto* dependency = resource.RetainedDependencies[i].get();
            if (!dependency) continue;
            if (!EnsureTexture(*dependency, error)) return false;
            textures[i] = dependency->Texture();
        }
        const auto& definition = resource.Native->definition();
        auto gpu = MakeUnique<FLiberaProceduralGpu>();
        if (!gpu->Initialize(definition.pixel, Rows(resource), MakeArrayView(textures), error))
        {
            return false;
        }
        // Evaluated already this frame (or constant): the texture catches up; from here on Update keeps it.
        if (resource.Revision != 0 && !gpu->Update(Rows(resource), resource.LocalTime))
        {
            error = TEXT("Procedural upload capacity is busy or unavailable.");
            return false;
        }
        resource.Gpu = MoveTemp(gpu);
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
        if (view.vertexCount == 0) // no points yet (Point Sets): the first mesh sizes the geometry
        {
            return true;
        }
        auto& upload = resource.Uploads[resource.NextUpload];
        if (!upload.Fence.IsFenceComplete())
        {
            return false;
        }
        upload.Vertices.SetNumUninitialized(view.vertexCount);
        upload.Indices.SetNumUninitialized(view.indexCount);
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
            upload.Indices[i + 1] = view.indices[mirrors ? i + 1 : i + 2];
            upload.Indices[i + 2] = view.indices[mirrors ? i + 2 : i + 1];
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
    if (!definition || definition->Resources.empty())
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
            // #357: a texture that an asset shows, and a material that reads one, are shared only where the asset is the same.
            const auto addFile = [&key](uint8 slot, const TStrongObjectPtr<UTexture2D>& file)
            {
                if (key.empty() || !file.IsValid()) return;
                const auto unique = file->GetUniqueID();
                const auto* bytes = reinterpret_cast<const uint8*>(&unique);
                key.push_back(slot);
                key.insert(key.end(), bytes, bytes + sizeof(unique));
            };
            addFile(0xFF, data.File);
            for (auto slot = 0; slot < 4; ++slot)
                if (!data.Textures[slot].IsEmpty()) addFile(static_cast<uint8>(slot), definition->Resources.at(data.Textures[slot]).File);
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
            resource->File.Reset(data.File.Get());
            resource->Native = MakeUnique<liberafx::procedural_adapter::Resource>(data.Native);
            if (resource->Native->initialize() != LIBERA_OK)
            {
                error = TEXT("Cannot initialize procedural resource.");
                return false;
            }
            if (phase == 0)
            {
                resource->Geometry = MakeShared<FLiberaProceduralGeometry, ESPMode::ThreadSafe>(owner.GetWorld()->GetFeatureLevel());
                if (!Impl->Upload(*resource))
                {
                    error = TEXT("Cannot upload procedural model.");
                    return false;
                }
            }
            else
            {
                for (auto i = 0; i < 4; ++i)
                {
                    if (data.Textures[i].IsEmpty()) continue;
                    resource->RetainedDependencies[i] = Impl->Resources.at(data.Textures[i]);
                    if (!FImpl::EnsureTexture(*resource->RetainedDependencies[i], error)) return false;
                }
                if (phase == 1 && !FImpl::EnsureTexture(*resource, error)) return false;
                if (phase == 2 && !FImpl::MakeProgram(*resource))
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
    return true;
}
void FLiberaProceduralScope::Acquire(liberafx::procedural_adapter::RetainedBytes& retained) const
{
    for (const auto& [id, resource] : Impl->Resources) retained.acquire(resource.get(), Impl->Definition->Resources.at(id).Bytes);
}
void FLiberaProceduralScope::Release(liberafx::procedural_adapter::RetainedBytes& retained) const
{
    for (const auto& [id, resource] : Impl->Resources) retained.release(resource.get());
}
bool FLiberaProceduralScope::Update(const liberafx::procedural_adapter::Read& read,
    const liberafx::procedural_adapter::ReadPoints& points, double time, FString& error)
{
    if (!Impl->Definition)
    {
        return true;
    }
    Impl->LocalTime = static_cast<float>(time);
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
            const auto result = resource->Native->update(read, time, dirty, points);
            if (const auto message = resource->Native->takeMessage(); !message.empty())
            {
                UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), UTF8_TO_TCHAR(message.c_str()));
            }
            resource->LocalTime = time;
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
                if (resource->Geometry ? !Impl->Upload(*resource)
                    : resource->Gpu && !resource->Gpu->Update(FImpl::Rows(*resource), time))
                {
                    error = TEXT("Procedural upload capacity is busy or unavailable.");
                    return false;
                }
                ++resource->Revision;
                if (resource->Program && !resource->bSharedProgram && !FImpl::UploadProgram(*resource, resource->Native->rows()))
                {
                    return false;
                }
            }
        }
    }
    return true;
}
bool FLiberaProceduralScope::ReadsLodFade(const FString& resourceId) const
{
    const auto found = Impl->Resources.find(resourceId);
    return found != Impl->Resources.end() && found->second->bReadsLodFade;
}
bool FLiberaProceduralScope::IsEmptyModel(const FString& resourceId) const
{
    const auto found = Impl->Resources.find(resourceId);
    auto view = LiberaProceduralModelView{};
    return found != Impl->Resources.end() && found->second->Geometry && found->second->Native->view(view) == LIBERA_OK &&
        (view.vertexCount == 0 || view.indexCount < 3);
}
bool FLiberaProceduralScope::GetMaterialBinding(const FString& resourceId, FLiberaProceduralMaterialBinding& output) const
{
    const auto found = Impl->Resources.find(resourceId);
    if (found == Impl->Resources.end() || !found->second->Program)
    {
        return false;
    }
    const auto& resource = *found->second;
    const auto& definition = resource.Native->definition();
    output.Program = resource.Program->Get(); output.Count = liberafx::procedural::programCount(definition.pixel);
    output.Result = definition.pixel.output; output.Emission = definition.emission;
    output.Surface = liberafx::procedural_adapter::surfaceValue(definition);
    // Zero when the program does not read it, so the time keeps no two materials apart.
    output.Time = resource.Native->usesTime() ? static_cast<float>(resource.LocalTime) : 0;
    for (auto slot = 0; slot < 4; ++slot)
    {
        output.Textures[slot] = resource.RetainedDependencies[slot] ? resource.RetainedDependencies[slot]->Texture() : LiberaProceduralMaterial::WhiteTexture();
    }
    return true;
}
float FLiberaProceduralScope::LocalTime() const { return Impl->LocalTime; }
bool FLiberaProceduralScope::BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material, bool timePerParticle) const
{
    auto binding = FLiberaProceduralMaterialBinding{};
    if (!material || !GetMaterialBinding(resourceId, binding))
    {
        return false;
    }
    material->SetTextureParameterValue(TEXT("PixelProgram"), binding.Program);
    material->SetScalarParameterValue(TEXT("PixelCount"), binding.Count);
    material->SetScalarParameterValue(TEXT("PixelOutput"), binding.Result);
    material->SetScalarParameterValue(TEXT("PixelTime"),
        timePerParticle && Impl->Resources.find(resourceId)->second->Native->usesTime() ? -1.0f : binding.Time);
    material->SetScalarParameterValue(TEXT("Emission"), binding.Emission);
    if (binding.Surface >= 0) material->SetScalarParameterValue(TEXT("Cutoff"), binding.Surface); // #343: a masked material's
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
    if (found == Impl->Resources.end() || !found->second || found->second->Geometry)
    {
        return nullptr;
    }
    auto error = FString{};
    if (!FImpl::EnsureTexture(*found->second, error))
    {
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: a Procedural Material's texture: %s"), *error);
        return nullptr;
    }
    return found->second->Texture();
}

UStaticMesh* FLiberaProceduralScope::GetModelMesh(const FString& resourceId, FString& error)
{
    const auto found = Impl ? Impl->Resources.find(resourceId) : decltype(Impl->Resources.end()){};
    if (!Impl || found == Impl->Resources.end() || !found->second || !found->second->Geometry)
    {
        error = TEXT("A Model Renderer's Procedural Model is not a model of this scope.");
        return nullptr;
    }
    auto& resource = *found->second;
    auto view = LiberaProceduralModelView{};
    if (resource.Native->view(view) != LIBERA_OK || view.vertexCount == 0 || view.indexCount < 3)
    {
        error = TEXT("A Model Renderer's Procedural Model has no triangles.");
        return nullptr;
    }
    const auto& basis = resource.Basis;
    const auto pivot = FVector3f(FImpl::Convert(basis, view.pivot));
    if (resource.GpuMesh.IsValid() && resource.GpuMeshVertexRevision == view.vertexRevision &&
        resource.GpuMeshIndexRevision == view.indexRevision && resource.GpuMeshPivot == pivot)
        return resource.GpuMesh.Get();
    // The same conversion as Upload (host basis, winding), with the pivot moved to the instance origin: an
    // instance's transform then places the model by its pivot.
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
        const auto a = view.indices[i], b = view.indices[mirrors ? i + 1 : i + 2], c = view.indices[mirrors ? i + 2 : i + 1];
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
        error = TEXT("Cannot build a Model Renderer's Procedural Model mesh.");
        return nullptr;
    }
    resource.GpuMesh.Reset(mesh);
    resource.GpuMeshVertexRevision = view.vertexRevision;
    resource.GpuMeshIndexRevision = view.indexRevision;
    resource.GpuMeshPivot = pivot;
    return mesh;
}
