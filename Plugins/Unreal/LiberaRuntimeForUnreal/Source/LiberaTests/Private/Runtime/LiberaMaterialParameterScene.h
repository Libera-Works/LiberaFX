// The scene of the material parameter tests (LiberaMaterialParameterTests.cpp), for tests in files of their own.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "LiberaProjectShaders.h"
#include "Math/Float16Color.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"

class FAutomationTestBase;
class UMaterial;
class UMaterialInterface;
class UStaticMesh;
class UTexture2D;
class UWorld;

namespace LiberaMaterialParameterPixels
{
struct FShown
{
    TArray<FFloat16Color> Pixels;
    int32 CustomDataFloats = 0, Batches = 0, Members = 0, Materials = 0;
    uint64 ParameterDispatches = 0;
    int32 Textures = 0; // made by the effects for evaluated procedural textures (FLiberaProceduralGpu)
    FMatrix HostToEffect = FMatrix::Identity;
};

// The project's shader file for one test; what was there before comes back.
struct FProjectFile
{
    FString Path = FPaths::Combine(LiberaProjectShaderDirectory(), TEXT("studio.ush"));
    FString Text;
    TArray<uint8> Previous;
    bool bPrevious = false;
    explicit FProjectFile(const FString& fixtures)
    {
        bPrevious = IFileManager::Get().FileExists(*Path) && FFileHelper::LoadFileToArray(Previous, *Path);
        FFileHelper::LoadFileToString(Text, *FPaths::Combine(fixtures, TEXT("unreal"), TEXT("studio.ush")));
        Write(Text);
    }
    ~FProjectFile()
    {
        if (bPrevious) FFileHelper::SaveArrayToFile(Previous, *Path);
        else Delete();
    }
    void Write(const FString& text) const { FFileHelper::SaveStringToFile(text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM); }
    void Delete() const { IFileManager::Get().Delete(*Path, false, true, true); }
};

// How the effects stand, and what sees them (#375).
struct FPose
{
    FRotator Turn = FRotator::ZeroRotator;
    double Scale = 1;
    bool bMirrored = false; // the owner, from left to right (#511)
    bool bMarkerOnly = false; // the camera has the second effect's marker and none of the particles
    bool bPair = false; // the picture of all three engines: 8 m around (0, 3 m), the effects two metres apart
    UTexture2D* Texture = nullptr; // #380 the material's own texture; with it the effects of the picture stand upright
    bool bUpright = false; // #192 the same without a texture
    UStaticMesh* Model = nullptr; // #380 the Engine Model of the engine-* packages
    UStaticMesh* Cube = nullptr; // #351 in place of the engine's cube
};

// Four effects of one package at different places, from the front.
bool Show(FAutomationTestBase& test, const FString& path, UMaterialInterface* material, const TCHAR* name, FShown& shown,
    TFunction<void(UWorld*)> stage = {}, int32 frames = 165, bool ownOrigin = false, const FPose& pose = {});
// The fixtures' folder; false: the test is skipped.
bool Fixtures(FAutomationTestBase& test, FString& directory);
UMaterial* NewMaterial();
}
#endif
