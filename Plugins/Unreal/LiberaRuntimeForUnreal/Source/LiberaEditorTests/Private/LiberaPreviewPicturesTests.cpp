#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaPreviewPictures.h"
#include "Dom/JsonObject.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ShaderCompiler.h"

// #400 FLiberaPreviewPictures without the connection: three pictures of a smoke in linear light with their cover, all rows in order, white
// behind nothing is 1, the same request twice, a connection that is full, a cancel, and requests that are refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewPicturesTest, "Libera.Editor.Preview.PictureSequence",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPreviewPicturesTest
{
constexpr int32 kLbSize = 128;
const TCHAR* const kLbId = TEXT("3f2504e0-4f89-41d3-9a0c-0305e82c3301");

struct FReader
{
    TArray<TArray<uint8>> Pictures[2];
    TArray<uint8> Rows[2];
    FString Wrong, Error;
    int32 Done = -1;
    int32 Full = 0; // so many times there is no room

    bool Take(const FString& text)
    {
        if (Full-- > 0) return false;
        if (text.Len() >= 1024 * 1024) Wrong = TEXT("A message is larger than 1 MiB.");
        auto message = TSharedPtr<FJsonObject>{};
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), message) || !message)
        {
            Wrong = TEXT("A message is no JSON.");
            return true;
        }
        if (message->GetStringField(TEXT("type")) == TEXT("preview_pictures_result"))
        {
            Done = message->GetIntegerField(TEXT("pictures"));
            message->TryGetStringField(TEXT("error"), Error);
            return true;
        }
        if (message->GetIntegerField(TEXT("index")) != Pictures[0].Num() || message->GetIntegerField(TEXT("row")) * kLbSize * 6 != Rows[0].Num())
            Wrong = TEXT("A part is out of order.");
        const auto count = message->GetIntegerField(TEXT("rows")) * kLbSize * 6;
        for (auto shade = 0; shade < 2; ++shade)
        {
            auto packed = TArray<uint8>{};
            FBase64::Decode(message->GetStringField(shade ? TEXT("white") : TEXT("black")), packed);
            const auto at = Rows[shade].AddUninitialized(count);
            if (!FCompression::UncompressMemory(NAME_Zlib, Rows[shade].GetData() + at, count, packed.GetData(), packed.Num())) Wrong = TEXT("A part does not unpack.");
        }
        if (Rows[0].Num() == kLbSize * kLbSize * 6)
            for (auto shade = 0; shade < 2; ++shade) Pictures[shade].Add(MoveTemp(Rows[shade]));
        return true;
    }
    FVector3f Pixel(int32 shade, int32 picture, int32 index) const
    {
        const auto* lanes = reinterpret_cast<const FFloat16*>(Pictures[shade][picture].GetData()) + index * 3;
        return FVector3f(lanes[0].GetFloat(), lanes[1].GetFloat(), lanes[2].GetFloat());
    }
};

FString Question(const TArray<uint8>& package, double width)
{
    auto size = FCompression::CompressMemoryBound(NAME_Zlib, package.Num());
    auto packed = TArray<uint8>{};
    packed.SetNumUninitialized(size);
    FCompression::CompressMemory(NAME_Zlib, packed.GetData(), size, package.GetData(), package.Num());
    return FString::Printf(TEXT("{\"type\":\"preview_pictures\",\"requestId\":\"%s\",\"format\":\"rgb16f\",\"packageBytes\":%d,\"steps\":[10,30,60],")
        TEXT("\"width\":%d,\"height\":%d,\"seed\":7,\"view\":{\"center\":[0.5,0.5,0.5],\"forward\":[0,0,1],\"up\":[0,1,0],\"width\":%f,\"height\":%f,\"depth\":1},")
        TEXT("\"package\":\""), kLbId, package.Num(), kLbSize, kLbSize, width, width) + FBase64::Encode(packed.GetData(), size) + TEXT("\"}");
}

void Play(FLiberaPreviewPictures& pictures, TFunctionRef<bool()> goesOn)
{
    for (auto frame = 0; frame < 10000 && pictures.IsBusy() && goesOn(); ++frame)
    {
        pictures.Tick();
        LiberaTestFrame::EndAndWaitForGpu();
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
        {
            GShaderCompilingManager->FinishAllCompilation();
            GShaderCompilingManager->ProcessAsyncResults(false, true);
        }
    }
}
}

bool FLiberaPreviewPicturesTest::RunTest(const FString&)
{
    using namespace LiberaPreviewPicturesTest;
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The pictures need a GPU."));
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluid3DSamples="), folder) || folder.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluid3DSamples"));
    auto package = TArray<uint8>{};
    if (!TestTrue(TEXT("Read the smoke"), FFileHelper::LoadFileToArray(package, *FPaths::Combine(folder, TEXT("Fluid3DSmoke.lfxp"))))) return false;

    const auto ask = [&](const FString& question, int32 full)
    {
        auto reader = FReader{};
        reader.Full = full;
        auto pictures = FLiberaPreviewPictures([&reader](const FString& text) { return reader.Take(text); });
        TestTrue(TEXT("The request is taken"), pictures.Take(question));
        Play(pictures, [] { return true; });
        TestFalse(TEXT("The pictures end"), pictures.IsBusy());
        TestTrue(*(TEXT("The messages are right: ") + reader.Wrong), reader.Wrong.IsEmpty());
        return reader;
    };
    const auto seen = ask(Question(package, 1.5), 5);
    if (!TestTrue(*(TEXT("Three pictures: ") + seen.Error), seen.Error.IsEmpty() && seen.Done == 3 && seen.Pictures[0].Num() == 3)) return false;
    auto covered = 0;
    auto brightest = 0.0f;
    for (auto index = 0; index < kLbSize * kLbSize; ++index)
    {
        const auto light = seen.Pixel(0, 2, index), behind = seen.Pixel(1, 2, index);
        const auto cover = 1 - (behind.X - light.X + behind.Y - light.Y + behind.Z - light.Z) / 3;
        if (!(cover > -.02f && cover < 1.02f))
        {
            AddError(FString::Printf(TEXT("Cover %f at %d"), cover, index));
            return false;
        }
        covered += cover > .02f || light.X > .02f;
        brightest = FMath::Max(brightest, light.GetMax());
    }
    AddInfo(FString::Printf(TEXT("Smoke after 1 s: %d pixels covered, brightest light %.3f"), covered, brightest));
    TestTrue(TEXT("The smoke is in the picture and does not fill it"), covered > 200 && covered < kLbSize * kLbSize);
    TestTrue(TEXT("White behind nothing is 1"), seen.Pixel(1, 0, 0).Equals(FVector3f::OneVector, .005f));
    TestTrue(TEXT("Black behind nothing is 0"), seen.Pixel(0, 0, 0).Equals(FVector3f::ZeroVector, .001f));
    const auto again = ask(Question(package, 1.5), 0);
    auto most = 0.0f;
    if (again.Pictures[0].Num() == 3)
        for (auto index = 0; index < kLbSize * kLbSize; ++index) most = FMath::Max(most, (again.Pixel(0, 2, index) - seen.Pixel(0, 2, index)).GetAbsMax());
    TestTrue(*FString::Printf(TEXT("The same request gives the same picture (%.5f)"), most), again.Pictures[0].Num() == 3 && most < .002f);

    auto reader = FReader{};
    auto pictures = FLiberaPreviewPictures([&reader](const FString& text) { return reader.Take(text); });
    TestFalse(TEXT("Another request is not taken"), pictures.Take(TEXT("{\"type\":\"asset_catalog\"}")));
    TestTrue(TEXT("Taken"), pictures.Take(Question(package, 1.5)));
    TestTrue(TEXT("A second one is refused"), pictures.Take(Question(package, 1.5)) && reader.Error.Contains(TEXT("earlier request")));
    reader.Done = -1;
    Play(pictures, [&reader] { return reader.Pictures[0].IsEmpty(); });
    pictures.Take(FString::Printf(TEXT("{\"type\":\"preview_pictures_cancel\",\"requestId\":\"%s\"}"), kLbId));
    TestTrue(TEXT("A cancel ends without a result"), !pictures.IsBusy() && reader.Done == -1 && reader.Pictures[0].Num() == 1);
    TestTrue(TEXT("A box without a size is refused"), pictures.Take(Question(package, -1)) && !pictures.IsBusy() && reader.Error.Contains(TEXT("Invalid")));
    AddExpectedErrorPlain(TEXT("The package does not load"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("A package that is none gives an error"), ask(Question({1, 2, 3}, 1.5), 0).Error.IsEmpty());
    return !HasAnyErrors();
}
#endif
