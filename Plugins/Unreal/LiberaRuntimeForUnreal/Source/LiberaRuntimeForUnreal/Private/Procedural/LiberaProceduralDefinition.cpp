// Procedural resources of a template (#139): Core reads and checks them with the render configuration
// (liberafx::draw::RenderDescription::procedural); this file keys them by the id text the engine draws use.
#include "LiberaProceduralScope.h"
#include "LiberaProceduralScopeInternal.h"
#include "LiberaSpawnableAsset.h"

namespace LiberaProcedural
{
static FString IdText(const liberafx::draw::Id& id)
{
    uint32 words[4]{};
    for (auto i = 0; i < 16; ++i)
    {
        words[i / 4] = words[i / 4] << 8 | id[i];
    }
    return FGuid(words[0], words[1], words[2], words[3]).ToString(EGuidFormats::DigitsWithHyphens).ToLower();
}
void Prepare(const liberafx::draw::RenderDescription& description, TSharedPtr<FLiberaProceduralDefinition>& output)
{
    auto definition = MakeShared<FLiberaProceduralDefinition>();
    for (const auto& resource : description.procedural)
    {
        auto item = FLiberaProceduralResourceDefinition{};
        item.Native = resource.definition;
        item.Identity = resource.identity;
        item.Bytes = liberafx::draw::countedBytes(resource);
        for (auto slot = 0; slot < 4; ++slot)
        {
            if (resource.textures[slot]) item.Textures[slot] = IdText(*resource.textures[slot]);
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
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition) { return definition ? definition->Bytes : 0; }
FSurface Surface(const TSharedPtr<FLiberaProceduralDefinition>& definition, const FString& materialId)
{
    if (!definition) return {};
    const auto found = definition->Resources.find(materialId);
    if (found == definition->Resources.end()) return {};
    return {found->second.Native.blend, found->second.Native.doubleSided};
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
