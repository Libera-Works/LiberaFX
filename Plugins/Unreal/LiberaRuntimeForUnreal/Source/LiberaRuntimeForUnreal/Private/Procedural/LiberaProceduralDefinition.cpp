// Procedural resources of a template (#139): Core reads and checks them with the render configuration
// (liberafx::draw::RenderDescription::procedural); this file keys them by the id text the engine draws use.
#include "LiberaProceduralScope.h"
#include "LiberaProceduralScopeInternal.h"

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
        for (auto slot = 0; slot < 4; ++slot)
        {
            if (resource.textures[slot]) item.Textures[slot] = IdText(*resource.textures[slot]);
        }
        definition->Resources.emplace(IdText(resource.nodeId), std::move(item));
    }
    definition->Bytes = description.proceduralBytes;
    output = MoveTemp(definition);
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
    auto words = 0;
    for (const auto& operation : found->second.Native.operations)
    {
        // The operation as the pixel reads it (PixelInterpreter.lsl): values[2] components, values[3] 1 = linked, and each
        // one's channel from values[4] on, the attributes from 8 on.
        if (operation.kind != LIBERA_PIXEL_PARTICLE_PARAM || operation.values[3] != 1.0f) continue;
        for (auto lane = 0; lane < FMath::Clamp(int32(operation.values[2]), 1, 4); ++lane)
            words = FMath::Max(words, int32(operation.values[4 + lane]) - 7);
    }
    return words;
}
}
