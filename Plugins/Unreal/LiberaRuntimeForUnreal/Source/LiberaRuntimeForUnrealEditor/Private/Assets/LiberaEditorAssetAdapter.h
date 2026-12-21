#pragma once

#include "CoreMinimal.h"

class FLiberaEditorAssetAdapter final
{
public:
    static FString ProcessRequest(const FString& request);
    static void Shutdown();
};
