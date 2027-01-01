// Procedural resources of a template (#139): Core reads and checks them with the render configuration
// (liberafx::draw::RenderDescription::procedural); this file keys them by the id text the engine draws use.
#include "LiberaProceduralScope.h"
#include "LiberaProceduralScopeInternal.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>

namespace LiberaProcedural
{
static FGuid NodeGuid(const liberafx::draw::Id& id)
{
    uint32 words[4]{};
    for (auto i = 0; i < 16; ++i)
    {
        words[i / 4] = words[i / 4] << 8 | id[i];
    }
    return FGuid(words[0], words[1], words[2], words[3]);
}
static FString IdText(const liberafx::draw::Id& id) { return NodeGuid(id).ToString(EGuidFormats::DigitsWithHyphens).ToLower(); }
void Prepare(const liberafx::draw::RenderDescription& description, const liberafx::SpawnablePackage& package,
    TSharedPtr<FLiberaProceduralDefinition>& output, FString& error)
{
    auto definition = MakeShared<FLiberaProceduralDefinition>();
    for (const auto& resource : description.procedural)
    {
        if (resource.kind == liberafx::draw::ProceduralKind::VertexAnimation)
        {
            const auto entry = std::find_if(package.vertexAnimations.begin(), package.vertexAnimations.end(),
                [&](const auto& item) { return item.key == resource.animation; });
            if (entry == package.vertexAnimations.end())
            {
                error = FString::Printf(TEXT("The package lacks the frames of the Vertex Animation '%s'."),
                    UTF8_TO_TCHAR(resource.definition.name.c_str()));
                return;
            }
            definition->Animations.emplace(IdText(resource.nodeId), entry->animation);
            continue;
        }
        auto item = FLiberaProceduralResourceDefinition{};
        item.Path = UTF8_TO_TCHAR(resource.path.c_str());
        item.Native = resource.definition;
        item.Identity = resource.identity;
        item.Bytes = liberafx::draw::countedBytes(resource);
        for (auto slot = std::size_t{}; slot < resource.textures.size(); ++slot)
        {
            if (resource.textureOutputs[slot] != liberafx::draw::TextureOutput::ProceduralTexture)
                item.Fluids.Add({static_cast<int32>(slot), NodeGuid(resource.textures[slot]), resource.textureOutputs[slot]});
            else if (resource.textures[slot] != liberafx::draw::Id{}) item.Textures[slot] = IdText(resource.textures[slot]);
        }
        definition->Resources.emplace(IdText(resource.nodeId), std::move(item));
    }
    definition->Bytes = description.proceduralBytes;
    output = MoveTemp(definition);
}
void UseAssets(const TSharedPtr<FLiberaProceduralDefinition>& definition, const ULiberaSpawnableAsset& effect)
{
    if (!definition || effect.TextureAssets.IsEmpty()) return;
    for (auto& [id, resource] : definition->Resources)
        if (resource.Native.kind == LIBERA_PROCEDURAL_KIND_TEXTURE && !resource.Identity.empty())
            resource.File.Reset(effect.FindTextureAsset(id.Replace(TEXT("-"), TEXT("")),
                ULiberaSpawnableAsset::TextureContent(resource.Identity.data(), resource.Identity.size())));
}
bool UseProjectTextures(const TSharedPtr<FLiberaProceduralDefinition>& definition, TFunctionRef<UTexture*(const FString&)> find, FString& missing)
{
    if (!definition) return true;
    for (auto& [id, resource] : definition->Resources)
    {
        if (resource.Native.kind != LIBERA_PROCEDURAL_KIND_ENGINE_TEXTURE) continue;
        resource.File.Reset(find(resource.Path));
        if (resource.File.IsValid()) continue;
        missing = resource.Path;
        return false;
    }
    return true;
}
bool IsVertexAnimation(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& modelId)
{
    return definition && definition->Animations.count(modelId) != 0;
}
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition) { return definition ? definition->Bytes : 0; }
FSurface Surface(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& materialId)
{
    if (!definition) return {};
    const auto found = definition->Resources.find(materialId);
    if (found == definition->Resources.end()) return {};
    return {found->second.Native.blend, found->second.Native.doubleSided, found->second.Native.receivesFog};
}
int32 AttributeWords(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& materialId)
{
    if (!definition) return 0;
    const auto found = definition->Resources.find(materialId);
    if (found == definition->Resources.end()) return 0;
    // The channels from 8 on are the attributes.
    return FMath::Max(0, static_cast<int32>(liberafx::procedural_adapter::linkedChannels(found->second.Native)) - 8);
}
}
