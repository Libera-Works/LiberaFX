#include "LiberaQualityLibrary.h"
#include "Transport/LiberaQualityContext.h"

void ULiberaQualityLibrary::SetLiberaQualityTier(int32 Tier)
{
    ::SetLiberaQualityTier(Tier);
}

int32 ULiberaQualityLibrary::GetLiberaQualityTier()
{
    return ::GetLiberaQualityTier();
}
