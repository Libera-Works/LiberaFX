#pragma once

#include "LiberaRandom.h"
#include "LiberaSeedTestSource.generated.h"

/** #416: a generator of the game for Libera Random Set Source: counts, and can start an effect while it is asked. */
UCLASS(Hidden, Transient)
class ULiberaSeedTestSource final : public UObject
{
    GENERATED_BODY()

public:
    UFUNCTION()
    int64 Next()
    {
        ++Asked;
        if (Inside) Inside();
        return Given;
    }

    int64 Given = 1234;
    int32 Asked = 0;
    TFunction<void()> Inside;
};
