#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"

namespace LiberaSourceProject
{
    LIBERARUNTIMEFORUNREALEDITOR_API bool ValidatePath(const FString& input, FString& fullPath, FText& error);
    void AddDetails(IDetailLayoutBuilder& builder, TWeakObjectPtr<UObject> object);
}
