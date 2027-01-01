#pragma once
#include "CoreMinimal.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include <string>

namespace liberafx::procedural_adapter { enum class Blend : std::uint32_t; }
class UTexture;
class ULiberaSpawnableAsset;
namespace liberafx { class SpawnableHost; }
namespace liberafx { struct SpawnablePackage; }
class UStaticMesh;
class FLiberaEffectPlay;
struct FLiberaProceduralDefinition;
struct FLiberaProceduralMaterialBinding;
class UMaterialInstanceDynamic;
namespace LiberaProcedural
{
// The procedural resources of a described render configuration.
// error is empty unless the package lacks the frames of a Vertex Animation (#351).
void Prepare(const liberafx::draw::RenderDescription& description, const liberafx::SpawnablePackage& package,
    TSharedPtr<FLiberaProceduralDefinition>& output, FString& error);
bool IsVertexAnimation(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& modelId);
// #357: the textures that an asset of the effect shows are not baked.
void UseAssets(const TSharedPtr<FLiberaProceduralDefinition>& definition, const ULiberaSpawnableAsset& effect);
// #647: gives each Engine Texture the texture that find has for its path. False with the path that find does not know.
bool UseProjectTextures(const TSharedPtr<FLiberaProceduralDefinition>& definition, TFunctionRef<UTexture*(const FString&)> find, FString& missing);
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition);
// #342: how a Procedural Material says it is drawn; what draws with it takes blend and sides from here
// (docs/design/sprite-materials.md).
struct FSurface
{
    liberafx::procedural_adapter::Blend Blend{}; // Alpha
    bool bDoubleSided = true;
    bool bFog = true;
};
FSurface Surface(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& materialId);
// #340: how many attribute words of its GPU particle a Procedural Material reads, up to the last one: the
// words of the named attributes (its links name them, ParticleMaterialBindings.cs).
int32 AttributeWords(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& materialId);
}
class FLiberaProceduralScope final
{
public:
    FLiberaProceduralScope();
    ~FLiberaProceduralScope();
    // #488: the live picture of a fluid of this scope, as an Engine Material gets it, for the materials that show one. Null where the
    // fluid has none or is off: then they read black, which is no flow and no colour.
    using FFluidPicture = TFunction<UTexture*(const FGuid& producer, liberafx::draw::TextureOutput output)>;
    void SetFluidPictures(FFluidPicture pictures);
    bool Create(FLiberaEffectPlay& owner, const TSharedPtr<FLiberaProceduralDefinition>& definition, FString& error);
    // #394: counts the resources of the scope in the memory of its effect, until the scope goes; one that another scope holds too counts once.
    // False: there is no room, and why says so, with the effect's name.
    bool TakeMemory(liberafx::SpawnableHost& host, const std::string& effect, std::string& why);
    // points: the Point Sets of the scope, for the models that copy to them; such a model is empty until they have points.
    bool Update(const liberafx::procedural_adapter::Read& read, const liberafx::procedural_adapter::ReadPoints& points,
        double time, FString& error);
    UTexture* GetResourceTexture(const FString& resourceId) const;
    // #181: a Model Renderer's Procedural Model (CPU and GPU) as a static mesh in host units with its pivot at the origin, rebuilt
    // when the model's vertices or triangles change (compare the pointer). Null when it is not a model of this scope.
    UStaticMesh* GetModelMesh(const FString& resourceId, FString& error);
    // Tells a master (LiberaProceduralMaterial::ResolveSprite) that it draws this model of the scope, which has colours at its vertices, and gives
    // a "Moving" one the frames of a Vertex Animation (#351).
    void BindModel(const FString& resourceId, UMaterialInstanceDynamic& material) const;
    bool IsEmptyModel(const FString& resourceId) const; // a model of this scope without triangles now: nothing to draw
    bool ReadsLodFade(const FString& resourceId) const; // #285: a Procedural Material with the LOD Fade operation
    // #394: whether a CPU sprite's Procedural Material reads the particle values texture: a Custom value, or the local time
    // where each particle carries its own. Colour, age, lifetime and Random come with the instance.
    bool ReadsParticleValues(const FString& resourceId, bool timePerParticle) const;
    bool GetMaterialBinding(const FString& resourceId, FLiberaProceduralMaterialBinding& output) const;
    // timePerParticle: the draw carries the local time in its particle values (LiberaSpriteMaterials::SetLocalTime), not in
    // the material, so effects of any age draw with equal materials (#300).
    // last: what the caller's material got from its last call; an equal binding then writes nothing (#394: a material that
    // does not change cost each draw about twenty parameter writes a frame). Reset it with the material.
    bool BindMaterial(const FString& resourceId, UMaterialInstanceDynamic* material, bool timePerParticle = false,
        TOptional<FLiberaProceduralMaterialBinding>* last = nullptr) const;
    float LocalTime() const; // of the last Update: the scope's age in effect time
private:
    struct FImpl;
    TUniquePtr<FImpl> Impl;
};
