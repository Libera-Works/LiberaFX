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
    // A CPU or Direct Draw Model Renderer drawing a Procedural Model (Core checked the references).
    for (const auto& draw : description.draws)
    {
        if (!draw.proceduralModel) continue;
        auto use = FLiberaProceduralModelUseDefinition{};
        use.Model = IdText(*draw.proceduralModel);
        if (draw.proceduralMaterial) use.Material = IdText(*draw.proceduralMaterial);
        definition->ModelUses.emplace(IdText(draw.nodeId), std::move(use));
    }
    definition->Bytes = description.proceduralBytes;
    output = MoveTemp(definition);
}
uint64 Bytes(const TSharedPtr<FLiberaProceduralDefinition>& definition) { return definition ? definition->Bytes : 0; }
}
