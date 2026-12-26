#include "LiberaProceduralScope.h"
#include "Transport/LiberaHandoffTimings.h"
#include "liberafx/engine/Procedural/LbProceduralCache.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "LiberaProceduralScopeInternal.h"
#include "LiberaProceduralGeometry.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaProceduralMesh.h"
#include "LiberaVertexAnimationModel.h"
#include "LiberaProceduralGpu.h"
#include "LiberaGraphics.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaSpawnableComponent.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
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
        bool bReadsCustom = true;   // #394: it reads a Custom value of the particle
        liberafx::procedural_adapter::Identity Key;
        std::shared_ptr<FResource> RetainedDependencies[LIBERA_PIXEL_MAX_TEXTURES];
        TUniquePtr<liberafx::procedural_adapter::Resource> Native;
        // The evaluated texture. A material's is made on the first request (GetResourceTexture, or a texture that reads
        // it): a draw that runs the program in its pixels never needs it (#300).
        TUniquePtr<FLiberaProceduralGpu> Gpu;
        bool bRunsGpuPrograms = true; // #391: else only a file can show a texture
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
        uint64 Revision = 0, VertexRevision = 0, IndexRevision = 0, Dependencies[LIBERA_PIXEL_MAX_TEXTURES]{};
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
    FFluidPicture FluidPicture;
    std::map<FString, std::shared_ptr<FResource>> Resources;
    std::map<FString, std::shared_ptr<FLiberaVertexAnimationModel>> Animations; // #351
    TWeakObjectPtr<ULiberaSpawnableComponent> Owner;
    float LocalTime = 0;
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
        resource.bReadsCustom = liberafx::procedural_adapter::particleRows(resource.Native->definition()) >= 2;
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
        if (!resource.bRunsGpuPrograms)
        {
            error = TEXT("A Procedural Texture that no file shows needs Shader Model 5, and this game runs with the mobile renderer. ")
                TEXT("Use a texture without time and without connected inputs, and import the effect again.");
            return false;
        }
        UTexture* textures[LIBERA_PIXEL_MAX_TEXTURES]{};
        for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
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
            error = TEXT("A procedural texture or model could not be uploaded.");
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
        resource.Pivot = LiberaProceduralMesh::Position(basis, view.pivot);
        auto box = FBox(ForceInit);
        box += LiberaProceduralMesh::Position(basis, view.boundsMin);
        box += LiberaProceduralMesh::Position(basis, view.boundsMax);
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
        // Several steps in one frame can fill all three: wait, the effect must not end for it.
        if (!upload.Fence.IsFenceComplete())
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Libera_ProceduralModel_WaitUpload);
            upload.Fence.Wait();
        }
        upload.Vertices.SetNumUninitialized(view.vertexCount);
        upload.Indices.SetNumUninitialized(view.indexCount);
        const auto mirrors = LiberaProceduralMesh::Mirrors(basis);
        for (auto i = 0u; i < view.vertexCount; ++i)
        {
            const auto& v = view.vertices[i]; auto& out = upload.Vertices[i];
            out.Position = FVector3f(LiberaProceduralMesh::Position(basis, v.position));
            out.TextureCoordinate[0] = FVector2f(v.uv[0], v.uv[1]); out.TextureCoordinate[1] = FVector2f(v.uv2[0], v.uv2[1]);
            const auto normal = LiberaProceduralMesh::Direction(basis, v.normal), tangent = LiberaProceduralMesh::Direction(basis, v.tangent);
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
    if (!definition || (definition->Resources.empty() && definition->Animations.empty()))
    {
        return true;
    }
    if (!owner.GetWorld())
    {
        error = TEXT("Procedural rendering requires a world owner.");
        return false;
    }
    for (const auto& [id, animation] : definition->Animations)
    {
        auto model = FLiberaVertexAnimationModel::Find(animation, owner.EffectCoordinateBasis(), error);
        if (!model) return false;
        Impl->Animations.emplace(id, std::move(model));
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
            for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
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
            resource->bRunsGpuPrograms = LiberaRunsGpuPrograms(owner.GetWorld());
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
                for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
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
    for (const auto& [id, model] : Impl->Animations) retained.acquire(model.get(), model->Bytes);
}
void FLiberaProceduralScope::Release(liberafx::procedural_adapter::RetainedBytes& retained) const
{
    for (const auto& [id, resource] : Impl->Resources) retained.release(resource.get());
    for (const auto& [id, model] : Impl->Animations) retained.release(model.get());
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
            for (auto i = 0; i < LIBERA_PIXEL_MAX_TEXTURES; ++i)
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
                    error = TEXT("A procedural texture or model could not be uploaded.");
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
bool FLiberaProceduralScope::ReadsParticleValues(const FString& resourceId, bool timePerParticle) const
{
    const auto found = Impl->Resources.find(resourceId);
    return found == Impl->Resources.end() || found->second->bReadsCustom || (timePerParticle && found->second->Native->usesTime());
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
    for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
    {
        output.Textures[slot] = resource.RetainedDependencies[slot] ? resource.RetainedDependencies[slot]->Texture() : LiberaProceduralMaterial::WhiteTexture();
    }
    for (const auto& fluid : Impl->Definition->Resources.at(resourceId).Fluids)
    {
        auto* picture = Impl->FluidPicture ? Impl->FluidPicture(fluid.Producer, fluid.Output) : nullptr;
        output.Textures[fluid.Slot] = picture ? picture : LiberaProceduralMaterial::ClearTexture();
    }
    return true;
}
void FLiberaProceduralScope::SetFluidPictures(FFluidPicture pictures) { Impl->FluidPicture = MoveTemp(pictures); }
float FLiberaProceduralScope::LocalTime() const { return Impl->LocalTime; }
bool FLiberaProceduralScope::BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material, bool timePerParticle,
    TOptional<FLiberaProceduralMaterialBinding>* last) const
{
    auto binding = FLiberaProceduralMaterialBinding{};
    if (!material || !GetMaterialBinding(resourceId, binding))
    {
        return false;
    }
    if (timePerParticle && Impl->Resources.find(resourceId)->second->Native->usesTime()) binding.Time = -1;
    // #162: Depth / Camera Fade read host-unit depths; the master turns them into metres with the effect's basis.
    if (const auto* owner = Impl->Owner.Get())
    {
        const auto units = owner->EffectCoordinateBasis().unitsPerMetre;
        binding.MetresPerUnit = units > 0 ? static_cast<float>(1.0 / units) : 0.01f;
    }
    // The material keeps the textures it shows alive, so an equal address is the same texture.
    if (last && last->IsSet() && **last == binding) return true;
    if (last) *last = binding;
    LiberaHandoffTimings::GMaterialWrites.fetch_add(1, std::memory_order_relaxed);
    static const FName program(TEXT("PixelProgram")), count(TEXT("PixelCount")), result(TEXT("PixelOutput")), time(TEXT("PixelTime")),
        emission(TEXT("Emission")), cutoff(TEXT("Cutoff")), metres(TEXT("MetresPerUnit"));
    material->SetTextureParameterValue(program, binding.Program);
    material->SetScalarParameterValue(count, binding.Count);
    material->SetScalarParameterValue(result, binding.Result);
    material->SetScalarParameterValue(time, binding.Time);
    material->SetScalarParameterValue(emission, binding.Emission);
    if (binding.Surface >= 0) material->SetScalarParameterValue(cutoff, binding.Surface); // #343: a masked material's
    if (binding.MetresPerUnit > 0) material->SetScalarParameterValue(metres, binding.MetresPerUnit);
    for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
    {
        material->SetTextureParameterValue(LiberaProceduralMaterial::TextureParameter(slot), binding.Textures[slot]);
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
    if (Impl)
        if (const auto moving = Impl->Animations.find(resourceId); moving != Impl->Animations.end()) return moving->second->Mesh.Get();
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
    const auto pivot = FVector3f(LiberaProceduralMesh::Position(basis, view.pivot));
    if (resource.GpuMesh.IsValid() && resource.GpuMeshVertexRevision == view.vertexRevision &&
        resource.GpuMeshIndexRevision == view.indexRevision && resource.GpuMeshPivot == pivot)
        return resource.GpuMesh.Get();
    auto* mesh = LiberaProceduralMesh::Build(view, basis, pivot, error); // the same conversion as Upload
    if (!mesh) return nullptr;
    resource.GpuMesh.Reset(mesh);
    resource.GpuMeshVertexRevision = view.vertexRevision;
    resource.GpuMeshIndexRevision = view.indexRevision;
    resource.GpuMeshPivot = pivot;
    return mesh;
}

void FLiberaProceduralScope::BindMovement(const FString& resourceId, UMaterialInstanceDynamic& material) const
{
    if (const auto found = Impl->Animations.find(resourceId); found != Impl->Animations.end()) found->second->Bind(material);
}
