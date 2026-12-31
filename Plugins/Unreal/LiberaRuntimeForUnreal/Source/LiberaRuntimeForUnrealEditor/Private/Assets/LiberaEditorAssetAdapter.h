#pragma once

#include "CoreMinimal.h"

class LIBERARUNTIMEFORUNREALEDITOR_API FLiberaEditorAssetAdapter final
{
public:
    static FString ProcessRequest(const FString& request);
    static void Shutdown();
};
