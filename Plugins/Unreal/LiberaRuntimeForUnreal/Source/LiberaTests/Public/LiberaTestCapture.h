#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// #279: saves an image an automation test read back as PNG, only in a full engine run. run-ue-tests.py sets
// LIBERAFX_TEST_CAPTURE_DIR (from Select-Tests.py --run --include-engines); unset, every call returns at once and the test
// runs exactly as before. Files go to <dir>/<test path>/<name>.png: the first image of a name, and <name>_last.png,
// overwritten by every later one (a polling loop keeps two images, the last being the one a failure saw). Benchmark
// tests never capture (their timings must not change). Float pixels are linear: they are written as sRGB. Alpha is
// written opaque so a scene capture with an empty alpha channel stays visible. A failed save is ignored: a capture
// never changes a test's result.
namespace LiberaTestCapture
{
    inline const FString& Folder()
    {
        static const FString folder = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERAFX_TEST_CAPTURE_DIR"));
        return folder;
    }

    // The current test's folder, or empty when captures are off or the test is a benchmark.
    inline FString TestFolder()
    {
        if (Folder().IsEmpty())
            return {};
        const auto* test = FAutomationTestFramework::Get().GetCurrentTest();
        auto name = test ? test->GetTestFullName() : FString(TEXT("_outside_a_test"));
        if (name.Contains(TEXT("Benchmark")))
            return {};
        for (auto& character : name)
            if (FCString::Strchr(TEXT("<>:\"/\\|?*"), character) || character < 32)
                character = TEXT('_');
        return FPaths::Combine(Folder(), name);
    }

    inline void Write(const FString& name, int32 width, TArray<FColor>&& pixels)
    {
        const auto folder = TestFolder();
        if (folder.IsEmpty() || width <= 0 || pixels.Num() < width || pixels.Num() % width != 0)
            return;
        for (auto& pixel : pixels)
            pixel.A = 255;
        auto png = TArray64<uint8>{};
        FImageUtils::PNGCompressImageArray(width, pixels.Num() / width, TArrayView64<const FColor>(pixels.GetData(), pixels.Num()), png);
        if (png.IsEmpty())
            return;
        IFileManager::Get().MakeDirectory(*folder, true);
        auto path = FPaths::Combine(folder, name + TEXT(".png"));
        if (IFileManager::Get().FileExists(*path))
            path = FPaths::Combine(folder, name + TEXT("_last.png"));
        FFileHelper::SaveArrayToFile(png, *path);
    }

    inline void Save(const FString& name, int32 width, const TArray<FColor>& pixels)
    {
        if (!Folder().IsEmpty())
            Write(name, width, TArray<FColor>(pixels));
    }

    template <typename TPixel>
    void Save(const FString& name, int32 width, const TArray<TPixel>& pixels)
    {
        if (Folder().IsEmpty())
            return;
        auto colors = TArray<FColor>{};
        colors.Reserve(pixels.Num());
        for (const auto& pixel : pixels)
            colors.Add(FLinearColor(pixel).ToFColor(true));
        Write(name, width, MoveTemp(colors));
    }

    // Unreal's colour grading makes bright, saturated colours deeper unless these two are off (docs/design/visual-checks.md), and a
    // project with local exposure (new projects have it) lifts what is dark and lowers what is bright by up to a fifth. A
    // Final Color capture whose colours are compared with Unity and Godot, or stand beside them in a film, calls this.
    inline void UngradedColours(USceneCaptureComponent2D& capture)
    {
        capture.PostProcessBlendWeight = 1;
        auto& post = capture.PostProcessSettings;
        post.bOverride_ExpandGamut = true;
        post.ExpandGamut = 0;
        post.bOverride_BlueCorrection = true;
        post.BlueCorrection = 0;
        capture.ShowFlags.SetLocalExposure(false);
    }

    // The pixels just read from this render target (ReadPixels / ReadFloat16Pixels / ReadLinearColorPixels).
    template <typename TPixel>
    void Save(const FString& name, const UTextureRenderTarget2D* target, const TArray<TPixel>& pixels)
    {
        if (!Folder().IsEmpty() && target)
            Save(name, static_cast<int32>(target->SizeX), pixels);
    }
}
#endif
