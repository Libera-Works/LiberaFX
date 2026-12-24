#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEditorAssetAdapter.h"

#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace LiberaPictureImportTests_detail
{
bool Write(const FString& file, int32 size)
{
    auto pixels = TArray<FColor>{};
    pixels.Init(FColor(200, 100, 50, 128), size * size);
    auto png = TArray64<uint8>{};
    FImageUtils::PNGCompressImageArray(size, size, TArrayView64<const FColor>(pixels.GetData(), pixels.Num()), png);
    return FFileHelper::SaveArrayToFile(png, *file);
}

TSharedPtr<FJsonObject> Ask(const FString& file)
{
    const auto text = FLiberaEditorAssetAdapter::ProcessRequest(FString::Printf(
        TEXT("{\"type\":\"asset_import\",\"requestId\":\"7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182\",\"file\":\"%s\"}"), *file));
    auto reply = TSharedPtr<FJsonObject>{};
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), reply);
    return reply;
}

FString ReplyError(const TSharedPtr<FJsonObject>& reply)
{
    auto error = FString{};
    if (reply) reply->TryGetStringField(TEXT("error"), error);
    return error;
}
}

// #450: a picture that LIBERA FX has written into this project becomes a texture on request. The same as Godot's
// written_picture_smoke.gd and Unity's LiberaWrittenPictureVerification, which also play it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPictureImportTest, "Libera.Editor.PictureImport", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPictureImportTest::RunTest(const FString&)
{
    using namespace LiberaPictureImportTests_detail;
    const auto folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("LiberaPictures"));
    const auto file = folder / TEXT("LiberaImportTest_2x2.png"), other = folder / TEXT("Other") / TEXT("LiberaImportTest_2x2.png");
    const auto path = FString(TEXT("/Game/LiberaPictures/LiberaImportTest_2x2.LiberaImportTest_2x2"));
    ON_SCOPE_EXIT
    {
        if (auto* made = FindObject<UTexture2D>(nullptr, *path)) ObjectTools::ForceDeleteObjects({made}, false);
        IFileManager::Get().Delete(*file);
        IFileManager::Get().DeleteDirectory(*(folder / TEXT("Other")), false, true);
    };
    if (!TestTrue(TEXT("The sheet is written"), Write(file, 128) && Write(other, 32))) return false;
    auto reply = Ask(file);
    if (!TestEqual(TEXT("The import has no error"), ReplyError(reply), FString{}) || !TestEqual(TEXT("The asset"), reply->GetStringField(TEXT("path")), path)) return false;
    auto* texture = FindObject<UTexture2D>(nullptr, *path);
    if (!TestNotNull(TEXT("The texture"), texture)) return false;
    TestTrue(TEXT("Its settings"), texture->SRGB && texture->AddressX == TA_Clamp && texture->AddressY == TA_Clamp);
    TestEqual(TEXT("Its size"), static_cast<int32>(texture->Source.GetSizeX()), 128);
    // Written again: the same asset with the new picture. What the user changed stays.
    texture->LODGroup = TEXTUREGROUP_UI;
    TestTrue(TEXT("The sheet is written again"), Write(file, 64));
    TestEqual(TEXT("The second import has no error"), ReplyError(Ask(file)), FString{});
    texture = FindObject<UTexture2D>(nullptr, *path);
    if (!TestNotNull(TEXT("The same asset"), texture)) return false;
    TestEqual(TEXT("The new size"), static_cast<int32>(texture->Source.GetSizeX()), 64);
    TestTrue(TEXT("The user's setting stays"), texture->LODGroup == TEXTUREGROUP_UI);
    TestTrue(TEXT("Another file does not replace it"), ReplyError(Ask(other)).Contains(TEXT("exists already")));
    TestEqual(TEXT("It is as it was"), static_cast<int32>(texture->Source.GetSizeX()), 64);
    TestTrue(TEXT("A file that is not there"), ReplyError(Ask(folder / TEXT("None.png"))).Contains(TEXT("does not exist")));
    TestTrue(TEXT("A file of another place"), !ReplyError(Ask(FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Content/None.png")))).IsEmpty());
    return !HasAnyErrors();
}
#endif
