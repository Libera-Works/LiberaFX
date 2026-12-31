#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "LiberaMadeTexture.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableFactory.h"
#include "LiberaTestSkip.h"
#include "LiberaTextureAssets.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "RHI.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

// #357 (docs/design/material-export.md, section 9): the textures of an imported effect as assets beside it, the same cases as in Unity
// and Godot: first import; reimport unchanged; the asset moved and renamed; the effect changed; the asset edited; the asset
// deleted, Make Again and Forget; the node renamed; two nodes with one name; an import run twice without its table; two effects with the same picture; the same effect twice; the settings; a replacement. No case
// makes a second asset or writes over an edited one. The picture in the asset is the one that Core computes.
// Fixtures: `CommentImageSmokeTests --procedural-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaTextureAssetTest, "Libera.Editor.Spawnable.TextureAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaTextureAssetTests
{
struct FCase
{
    FAutomationTestBase& Test;
    FString Root, Folder;
    ULiberaSpawnableFactory* Factory = nullptr;

    FCase(FAutomationTestBase& test, ULiberaSpawnableFactory* factory) : Test(test), Factory(factory)
    {
        const auto id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
        Root = TEXT("/Temp/LiberaTextureAssets") + id;
        Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / (TEXT("LiberaTextureAssets") + id));
        IFileManager::Get().MakeDirectory(*Folder, true);
    }
    // The next case imports the same effect into another folder, and would link what this one leaves in the project (9.5 of the design).
    ~FCase()
    {
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
        auto assets = TArray<UObject*>{};
        for (auto it = TObjectIterator<UObject>{}; it; ++it)
            if (IsValid(*it) && it->IsAsset() && it->GetOutermost()->GetName().StartsWith(Root)) assets.Add(*it);
        ObjectTools::ForceDeleteObjects(assets, false);
    }

    ULiberaSpawnableAsset* Import(const TCHAR* name, const TArray<uint8>& bytes, const TCHAR* folder = TEXT(""))
    {
        const auto file = Folder / folder / (FString(name) + TEXT(".lfxp"));
        FFileHelper::SaveArrayToFile(bytes, *file);
        auto canceled = false;
        auto* package = CreatePackage(*(Root / folder / name));
        auto* asset = Cast<ULiberaSpawnableAsset>(Factory->FactoryCreateFile(ULiberaSpawnableAsset::StaticClass(), package, name,
            RF_Public | RF_Standalone | RF_Transactional, file, nullptr, GWarn, canceled));
        Test.TestNotNull(name, asset);
        return asset;
    }
    void Reimport(ULiberaSpawnableAsset& asset, const TArray<uint8>* bytes = nullptr)
    {
        auto files = TArray<FString>{};
        Factory->CanReimport(&asset, files);
        if (bytes) FFileHelper::SaveArrayToFile(*bytes, *files[0]);
        Test.TestTrue(TEXT("The reimport succeeds"), Factory->Reimport(&asset) == EReimportResult::Succeeded);
    }
    int32 Count() const
    {
        auto count = 0;
        for (auto it = TObjectIterator<UTexture2D>{}; it; ++it)
            if (IsValid(*it) && it->GetOutermost()->GetName().StartsWith(Root)) ++count;
        return count;
    }
};

static FString Path(const UTexture2D* texture) { return texture ? texture->GetOutermost()->GetName() : FString(); }

// The one texture of the fixture's effect, and what it draws with.
static const liberafx::draw::ProceduralResource* Texture(const ULiberaSpawnableAsset& asset, liberafx::draw::RenderDescription& description)
{
    auto package = liberafx::SpawnablePackage{};
    const auto bytes = asset.GetPackageBytes();
    if (liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) != liberafx::Result::Ok ||
        liberafx::draw::describeRender(package.rootRenderConfiguration.data(), package.rootRenderConfiguration.size(), description, true) != liberafx::Result::Ok)
        return nullptr;
    for (const auto& resource : description.procedural)
        if (resource.kind == liberafx::draw::ProceduralKind::Texture) return &resource;
    return nullptr;
}

static UTexture2D* Used(const ULiberaSpawnableAsset& asset)
{
    auto description = liberafx::draw::RenderDescription{};
    const auto* resource = Texture(asset, description);
    return resource ? asset.FindTextureAsset(BytesToHexLower(resource->nodeId.data(), 16),
        ULiberaSpawnableAsset::TextureContent(resource->identity.data(), resource->identity.size())) : nullptr;
}

static TArray64<uint8> Pixels(UTexture2D& texture)
{
    auto data = TArray64<uint8>{};
    texture.Source.GetMipData(data, 0);
    return data;
}

// The asset against Core's own evaluation of the program, at the middle of the pixels.
static bool ShowsPictureOf(const ULiberaSpawnableAsset& asset, UTexture2D* texture)
{
    auto description = liberafx::draw::RenderDescription{};
    const auto* resource = Texture(asset, description);
    if (!resource || !texture || texture->Source.GetFormat() != TSF_RGBA16F) return false;
    const auto& definition = resource->definition;
    const auto size = static_cast<int32>(definition.pixel.resolution);
    const auto data = Pixels(*texture);
    if (texture->Source.GetSizeX() != size || texture->Source.GetSizeY() != size || data.Num() != static_cast<int64>(size) * size * 8) return false;
    const auto* pixels = reinterpret_cast<const FFloat16Color*>(data.GetData());
    auto low = MAX_flt, high = -MAX_flt;
    for (auto y = 3; y < size; y += size / 16)
        for (auto x = 5; x < size; x += size / 16)
        {
            float expected[4]{};
            if (libera_procedural_pixel_sample(&definition.pixel, definition.rows.data(), static_cast<uint32>(definition.rows.size() / 4),
                    (x + .5f) / size, (y + .5f) / size, 0, nullptr, nullptr, expected) != LIBERA_OK) return false;
            const auto& pixel = pixels[y * size + x];
            const float actual[4] = {pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat(), pixel.A.GetFloat()};
            for (auto channel = 0; channel < 4; ++channel)
                if (!FMath::IsNearlyEqual(actual[channel], expected[channel], 0.01f)) return false;
            low = FMath::Min(low, actual[0] + actual[1] + actual[2] + actual[3]);
            high = FMath::Max(high, actual[0] + actual[1] + actual[2] + actual[3]);
        }
    return high - low > 0.01f; // a picture, not one colour
}

static void Paint(UTexture2D& texture)
{
    auto pixels = TArray<FFloat16Color>{};
    pixels.Init(FFloat16Color(FLinearColor(.25f, .5f, 2, 1)), 64);
    texture.PreEditChange(nullptr);
    texture.Source.Init(8, 8, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(pixels.GetData()));
    texture.PostEditChange();
}

static TArray<uint8> WithId(const TArray<uint8>& package, const FGuid& id)
{
    auto identity = liberafx::host::AssetId{};
    for (auto i = 0; i < 16; ++i) identity[i] = static_cast<uint8>(id[i / 4] >> (24 - 8 * (i % 4)));
    auto stamped = std::vector<std::uint8_t>{};
    (void)liberafx::host::withAssetId(package.GetData(), package.Num(), identity, stamped);
    auto out = TArray<uint8>(stamped.data(), static_cast<int32>(stamped.size()));
    return out;
}
}

bool FLiberaTextureAssetTest::RunTest(const FString&)
{
    using namespace LiberaTextureAssetTests;
    auto fixtures = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaProceduralFixtures="), fixtures))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaProceduralFixtures"));
    if (!TestTrue(TEXT("There is a graphics device"), GDynamicRHI && !FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))) return false;
    auto original = TArray<uint8>{}, changed = TArray<uint8>{}, renamed = TArray<uint8>{}, two = TArray<uint8>{};
    if (!TestTrue(TEXT("Fixtures"), FFileHelper::LoadFileToArray(original, *FPaths::Combine(fixtures, TEXT("TextureImport.lfxp"))) &&
            FFileHelper::LoadFileToArray(changed, *FPaths::Combine(fixtures, TEXT("TextureImportChanged.lfxp"))) &&
            FFileHelper::LoadFileToArray(renamed, *FPaths::Combine(fixtures, TEXT("TextureImportRenamed.lfxp"))) &&
            FFileHelper::LoadFileToArray(two, *FPaths::Combine(fixtures, TEXT("TextureImportTwo.lfxp"))))) return false;
    auto* settings = GetMutableDefault<ULiberaImportSettings>();
    const auto savedInside = settings->bKeepInside;
    settings->bKeepInside = false;
    auto factory = TStrongObjectPtr<ULiberaSpawnableFactory>(NewObject<ULiberaSpawnableFactory>());
    ON_SCOPE_EXIT { settings->bKeepInside = savedInside; };
    AddExpectedError(TEXT("is gone. The effect plays with the picture inside it"), EAutomationExpectedErrorFlags::Contains, 0);

    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), original);
        if (!effect) return false;
        auto* texture = Used(*effect);
        if (!TestNotNull(TEXT("The first import makes the texture and links it"), texture)) return false;
        TestTrue(TEXT("It is beside the effect and named after the node"), test.Count() == 1 && Path(texture) == test.Root / TEXT("Fire_Slash_Procedural_Texture"));
        TestTrue(TEXT("Linear half floats without mip levels, repeated"), !texture->SRGB && texture->CompressionSettings == TC_HDR &&
            texture->MipGenSettings == TMGS_NoMipmaps && texture->AddressX == TA_Wrap && texture->AddressY == TA_Wrap);
        TestTrue(TEXT("The asset shows the effect's picture"), ShowsPictureOf(*effect, texture));
        const auto id = texture->Source.GetId();
        test.Reimport(*effect);
        TestTrue(TEXT("A reimport of the same effect writes nothing"), test.Count() == 1 && Used(*effect) == texture && texture->Source.GetId() == id);

        // The user files it away under another name, and chooses other settings.
        texture->Rename(TEXT("MyFlame"), CreatePackage(*(test.Root / TEXT("Textures/MyFlame"))), REN_DontCreateRedirectors);
        texture->MipGenSettings = TMGS_SimpleAverage;
        test.Reimport(*effect);
        TestTrue(TEXT("A moved texture stays linked, and no second one is made"), test.Count() == 1 && Used(*effect) == texture);
        test.Reimport(*effect, &changed);
        TestTrue(TEXT("A changed effect writes its picture into the same asset"), test.Count() == 1 && Used(*effect) == texture &&
            ShowsPictureOf(*effect, texture) && Path(texture) == test.Root / TEXT("Textures/MyFlame"));
        TestTrue(TEXT("The user's settings stay"), texture->MipGenSettings == TMGS_SimpleAverage);

        // The user paints over it.
        Paint(*texture);
        const auto painted = Pixels(*texture);
        test.Reimport(*effect);
        TestTrue(TEXT("An edited picture is used"), Used(*effect) == texture && Pixels(*texture) == painted);
        test.Reimport(*effect, &original);
        TestTrue(TEXT("A changed effect does not write over it, and it plays"), test.Count() == 1 && Used(*effect) == texture && Pixels(*texture) == painted);

        ObjectTools::ForceDeleteObjects({texture}, false);
        test.Reimport(*effect);
        TestTrue(TEXT("A deleted texture is not made again; the effect plays from inside"), test.Count() == 0 && !Used(*effect) &&
            effect->TextureAssets.Num() == 1 && LiberaTextureAssets::CountGone(*effect) == 1);
        LiberaTextureAssets::Forget(*effect);
        test.Reimport(*effect);
        TestTrue(TEXT("A forgotten texture stays deleted"), test.Count() == 0 && LiberaTextureAssets::CountGone(*effect) == 0);
        LiberaTextureAssets::MakeAgain(*effect);
        TestTrue(TEXT("Make Again makes it"), test.Count() == 1 && ShowsPictureOf(*effect, Used(*effect)));
    }
    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), original);
        if (!effect) return false;
        auto* texture = Used(*effect);
        test.Reimport(*effect, &renamed);
        TestTrue(TEXT("An asset keeps its name when the node is renamed, and stays linked"), test.Count() == 1 && texture && Used(*effect) == texture &&
            Path(texture) == test.Root / TEXT("Fire_Slash_Procedural_Texture"));
        // The table did not get saved: the next import finds what the one before made, also when it was edited since.
        effect->TextureAssets.Reset();
        test.Reimport(*effect);
        TestTrue(TEXT("A second run makes no second asset"), test.Count() == 1 && Used(*effect) == texture);
        Paint(*texture);
        const auto painted = Pixels(*texture);
        effect->TextureAssets.Reset();
        test.Reimport(*effect);
        TestTrue(TEXT("A second run does not touch an edited asset"), test.Count() == 1 && Used(*effect) == texture && Pixels(*texture) == painted);
    }
    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), renamed);
        TestTrue(TEXT("A character that a file system refuses becomes _"), effect && Path(Used(*effect)) == test.Root / TEXT("Fire_Flame__A_B_"));
    }
    {
        // The second one in the order of the package gets a 2, and both keep their assets.
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), two);
        if (!effect || !TestEqual(TEXT("Two nodes with one name have two rows"), effect->TextureAssets.Num(), 2)) return false;
        UTexture2D* const first = effect->TextureAssets[0].Asset;
        UTexture2D* const second = effect->TextureAssets[1].Asset;
        const auto name = test.Root / TEXT("Fire_Slash_Procedural_Texture");
        TestTrue(TEXT("Two nodes with one name have two assets"), test.Count() == 2 && Path(first) == name && Path(second) == name + TEXT("2"));
        if (!first || !second) return false;
        TestTrue(TEXT("Each has its own picture"), Pixels(*first) != Pixels(*second));
        const auto firstId = first->Source.GetId(), secondId = second->Source.GetId();
        test.Reimport(*effect);
        TestTrue(TEXT("A second import keeps both and writes neither"), test.Count() == 2 && effect->TextureAssets.Num() == 2 &&
            effect->TextureAssets[0].Asset == first && effect->TextureAssets[1].Asset == second && first->Source.GetId() == firstId && second->Source.GetId() == secondId);
    }
    {
        // The name belongs to an asset of the user.
        auto test = FCase(*this, factory.Get());
        const auto name = test.Root / TEXT("Fire_Slash_Procedural_Texture");
        auto* mine = NewObject<UTexture2D>(CreatePackage(*name), TEXT("Fire_Slash_Procedural_Texture"), RF_Public | RF_Standalone);
        Paint(*mine);
        const auto painted = Pixels(*mine);
        auto* effect = test.Import(TEXT("Fire"), original);
        TestTrue(TEXT("An asset of the user is never written"), effect && Path(Used(*effect)) == name + TEXT("2") && Pixels(*mine) == painted);
    }
    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), original);
        auto* other = test.Import(TEXT("Smoke"), WithId(original, FGuid::NewGuid()));
        TestTrue(TEXT("Two effects with the same picture have two assets"), effect && other && test.Count() == 2 && Used(*effect) != Used(*other) &&
            Path(Used(*other)) == test.Root / TEXT("Smoke_Slash_Procedural_Texture"));
    }
    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), original);
        auto* copy = test.Import(TEXT("Fire"), original, TEXT("Copy"));
        if (!effect || !copy) return false;
        auto* texture = Used(*effect);
        TestTrue(TEXT("The same effect twice shares the asset"), test.Count() == 1 && texture && Used(*copy) == texture);
        // One changes. The asset belongs to the first; the copy, which still has the old picture, plays its own and then gets one.
        test.Reimport(*effect, &changed);
        TestTrue(TEXT("The copy does not show the other picture"), Used(*effect) == texture && !Used(*copy));
        test.Reimport(*copy);
        TestTrue(TEXT("Each has its own picture"), test.Count() == 2 && Used(*effect) == texture && Used(*copy) != texture &&
            ShowsPictureOf(*effect, texture) && ShowsPictureOf(*copy, Used(*copy)));
    }
    {
        // Deleted, and imported again in another folder in the same session: nothing links what was deleted.
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), original);
        if (!effect || !TestNotNull(TEXT("The first import makes a texture"), Used(*effect))) return false;
        ObjectTools::ForceDeleteObjects({effect, Used(*effect)}, false);
        auto* again = test.Import(TEXT("Fire"), original, TEXT("Again"));
        if (!again) return false;
        auto* texture = Used(*again);
        TestTrue(TEXT("Both deleted: the import elsewhere makes its own texture"), test.Count() == 1 && ShowsPictureOf(*again, texture) &&
            Path(texture) == test.Root / TEXT("Again/Fire_Slash_Procedural_Texture"));

        // Only the effect is deleted. Its texture is still in the project: the next import links it, and is its maker now.
        ObjectTools::ForceDeleteObjects({again}, false);
        auto* third = test.Import(TEXT("Fire"), original, TEXT("Third"));
        if (!third) return false;
        TestTrue(TEXT("Only the effect deleted: its texture is linked"), test.Count() == 1 && texture && Used(*third) == texture);
        test.Reimport(*third, &changed);
        TestTrue(TEXT("Its maker is gone, so the effect that links it writes it"), test.Count() == 1 && Used(*third) == texture && ShowsPictureOf(*third, texture));
    }
    {
        auto test = FCase(*this, factory.Get());
        settings->bKeepInside = true;
        auto* effect = test.Import(TEXT("Fire"), original);
        if (!effect) return false;
        TestTrue(TEXT("The project's setting keeps new textures inside"), test.Count() == 0 && !Used(*effect));
        const auto choose = [&](ELiberaAssetPlace place)
        {
            effect->TexturesAndMaterials = place;
            auto* property = ULiberaSpawnableAsset::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ULiberaSpawnableAsset, TexturesAndMaterials));
            auto event = FPropertyChangedEvent(property);
            effect->PostEditChangeProperty(event);
        };
        choose(ELiberaAssetPlace::BesideEffect);
        auto* texture = Used(*effect);
        TestTrue(TEXT("The effect's own choice wins"), test.Count() == 1 && texture);
        choose(ELiberaAssetPlace::AsProject);
        TestTrue(TEXT("The project's setting does not unlink what was made"), test.Count() == 1 && Used(*effect) == texture);
        settings->bKeepInside = false;
        choose(ELiberaAssetPlace::InsideEffect);
        TestTrue(TEXT("Inside: the asset stays in the project and is not used"), test.Count() == 1 && !Used(*effect) && effect->TextureAssets.Num() == 1);
        choose(ELiberaAssetPlace::AsProject);
        TestTrue(TEXT("Back again: the same asset, no second one"), test.Count() == 1 && Used(*effect) == texture);
        auto* mine = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
        effect->TextureAssets[0].Replacement = mine;
        test.Reimport(*effect, &changed);
        TestTrue(TEXT("The user's own texture wins, and no import touches it"), mine && Used(*effect) == mine && test.Count() == 1);
    }
    {
        auto test = FCase(*this, factory.Get());
        auto* effect = test.Import(TEXT("Fire"), WithId(original, FGuid()));
        TestTrue(TEXT("An effect without an id keeps its textures inside"), effect && test.Count() == 0 && !Used(*effect));
    }
    return !HasAnyErrors();
}
#endif
