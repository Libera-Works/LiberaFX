#pragma once

#include "CoreMinimal.h"

struct FLiberaPreviewConnectionInvitation
{
    FString host;
    int32 port = 0;
    FString accessToken;
    FString certificateFingerprint;
};

bool ParseLiberaPreviewConnectionInvitation(const FString& text, FLiberaPreviewConnectionInvitation& result, FString& error);
