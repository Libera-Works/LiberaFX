#include "LiberaVertexAnimationModel.h"
#include "LiberaProceduralMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TextureResource.h"
#include <map>
#include <tuple>

std::shared_ptr<FLiberaVertexAnimationModel> FLiberaVertexAnimationModel::Find(
    const std::shared_ptr<const liberafx::vertex_animation::Animation>& animation, const liberafx::CoordinateBasis& basis, FString& error)
{
    check(IsInGameThread());
    // Core shares the frames of a file between the packages that hold it, so the pointer names them while an entry lives.
    using FKey = std::tuple<const void*, int, int, int, double>;
    struct FEntry
    {
        std::weak_ptr<const liberafx::vertex_animation::Animation> Animation;
        std::weak_ptr<FLiberaVertexAnimationModel> Model;
    };
    static auto entries = std::map<FKey, FEntry>{};
    for (auto entry = entries.begin(); entry != entries.end();)
        entry = entry->second.Animation.expired() || entry->second.Model.expired() ? entries.erase(entry) : std::next(entry);
    const auto key = FKey{animation.get(), int(basis.axes[0]), int(basis.axes[1]), int(basis.axes[2]), basis.unitsPerMetre};
    if (const auto found = entries.find(key); found != entries.end())
        if (auto model = found->second.Model.lock()) return model;

    auto frames = liberafx::vertex_animation::Texture{};
    if (!animation || liberafx::vertex_animation::makeTexture(*animation, basis, frames) != liberafx::Result::Ok)
    {
        error = TEXT("A Vertex Animation has no frames for this engine's axes.");
        return nullptr;
    }
    auto model = std::make_shared<FLiberaVertexAnimationModel>();
    auto* texture = UTexture2D::CreateTransient(frames.width, frames.height, PF_R16G16B16A16_UNORM);
    if (!texture)
    {
        error = TEXT("Cannot create the texture of a Vertex Animation.");
        return nullptr;
    }
    texture->SRGB = false;
    texture->Filter = TF_Nearest;
    texture->AddressX = texture->AddressY = TA_Clamp;
    model->Bytes = frames.texels.size() * sizeof(frames.texels[0]);
    auto& mip = texture->GetPlatformData()->Mips[0];
    FMemory::Memcpy(mip.BulkData.Lock(LOCK_READ_WRITE), frames.texels.data(), model->Bytes);
    mip.BulkData.Unlock();
    texture->UpdateResource();
    model->Texture.Reset(texture);

    const auto vertices = liberafx::vertex_animation::restingMesh(*animation);
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.indices = animation->indices.data();
    view.vertexCount = static_cast<uint32>(vertices.size());
    view.indexCount = static_cast<uint32>(animation->indices.size());
    auto* mesh = LiberaProceduralMesh::Build(view, basis, FVector3f::ZeroVector, error);
    if (!mesh) return nullptr;
    const auto low = FVector(frames.boxMin[0], frames.boxMin[1], frames.boxMin[2]);
    const auto size = FVector(frames.boxSize[0], frames.boxSize[1], frames.boxSize[2]);
    mesh->SetExtendedBounds(FBoxSphereBounds(FBox(low, low + size))); // around every vertex in every frame
    model->Mesh.Reset(mesh);
    model->Shape = FLinearColor(static_cast<float>(animation->frames), static_cast<float>(frames.rowsPerFrame), animation->loop ? 1 : 0,
        animation->movement == liberafx::vertex_animation::Movement::Pieces ? 1 : 0);
    model->BoxMin = FLinearColor(frames.boxMin[0], frames.boxMin[1], frames.boxMin[2], 0);
    model->BoxSize = FLinearColor(frames.boxSize[0], frames.boxSize[1], frames.boxSize[2], 0);
    entries[key] = {animation, model};
    return model;
}

void FLiberaVertexAnimationModel::Bind(UMaterialInstanceDynamic& material) const
{
    material.SetTextureParameterValue(TEXT("Movement"), Texture.Get());
    material.SetVectorParameterValue(TEXT("MovementShape"), Shape);
    material.SetVectorParameterValue(TEXT("MovementBoxMin"), BoxMin);
    material.SetVectorParameterValue(TEXT("MovementBoxSize"), BoxSize);
}
