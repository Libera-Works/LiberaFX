#pragma once

#include "CoreMinimal.h"

/** What happens in the movements of the samples' figure at which moment, and the scene that every engine plays: the extras of
    Humanoid.glb (Tools/HumanoidModel/events.py). Places are Unreal's here: centimetres, the figure looks along +Y. */
struct LIBERARUNTIMEFORUNREALEDITOR_API FLiberaHumanoidTable
{
    struct FLanding
    {
        double Time = 0;
        bool bLeft = false;
        FVector Place = FVector::ZeroVector;
        double Size = 1;
    };
    struct FEvents
    {
        TArray<TPair<double, double>> Trail; // the ranges in which the blade cuts
        TArray<FLanding> Landings;
    };
    struct FShown
    {
        FString Clip;
        double From = 0;
        double To = 0;
    };

    TMap<FString, FEvents> Clips;
    TArray<FShown> Shown;
    TArray<TPair<double, double>> Way; // seconds, and how far along +Y
    double Length = 0;
    FName Hand;
    FName Tip;
    FVector Eye = FVector::ZeroVector; // the camera
    FVector At = FVector::ZeroVector;
    double Fov = 0; // from top to bottom, in degrees

    bool Read(const FString& File);
};
