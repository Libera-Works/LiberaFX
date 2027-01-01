#include "LiberaShippedMasterList.h"
#include "Materials/MaterialInterface.h"

ULiberaShippedMasterList::ULiberaShippedMasterList()
{
    for (const auto* domain : {TEXT("Mesh"), TEXT("Ribbon")})
    {
        for (const auto* blend : {TEXT("Alpha"), TEXT("Additive"), TEXT("Opaque"), TEXT("Masked")})
        {
            for (const auto* side : {TEXT("Double"), TEXT("Single")})
            {
                for (const auto* fog : {TEXT(""), TEXT("_NoFog")}) // opaque and masked ones have no second
                {
                    const auto name = FString::Printf(TEXT("M_Procedural_%s_%s_%s%s"), domain, blend, side, fog);
                    const auto path = FString::Printf(TEXT("/LiberaRuntimeForUnreal/Materials/%s.%s"), *name, *name);
                    if (auto* material = LoadObject<UMaterialInterface>(nullptr, *path, nullptr, LOAD_NoWarn)) Masters.Add(material);
                }
            }
        }
    }
}
