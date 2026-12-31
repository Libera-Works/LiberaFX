#pragma once

#include "CoreMinimal.h"

// Editor-side exact project identity and asset/material-parameter probe. The live
// preview request dispatcher must explicitly route resource_identity_* requests here.
class LIBERARUNTIMEFORUNREALEDITOR_API FLiberaEditorResourceIdentityAdapter final
{
public:
    static FString ProcessRequest(const FString& RequestText);
    // Read-only: never creates an identity or decides clone policy.
    static bool GetReadyProjectIdentity(FGuid& id, FString& error);
};
