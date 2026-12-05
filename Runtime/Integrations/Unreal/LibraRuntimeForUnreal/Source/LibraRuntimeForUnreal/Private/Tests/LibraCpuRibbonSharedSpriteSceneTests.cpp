#if WITH_DEV_AUTOMATION_TESTS

#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraNativeState.h"
#include "Misc/AutomationTest.h"

// LFRD 16 shared Sprite scene: the builtin CPU Sprite material, or exactly one
// slot-0 Unreal material object path. Textures, inputs and any other material
// shape stay refused; the LFSA16 white validator never admits a material.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonSharedSpriteSceneTest,
    "Libra.Runtime.Private.CpuRibbonSharedSpriteScene",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonSharedSpriteSceneTest::RunTest(const FString&)
{
    const auto system = FGuid(1, 2, 3, 4);
    const auto renderer = FGuid(5, 6, 7, 8);
    auto systemId = std::array<std::uint8_t, 16>{};
    auto rendererId = std::array<std::uint8_t, 16>{};
    LibraNodeIdBytes(system, systemId);
    LibraNodeIdBytes(renderer, rendererId);
    const auto id = [](const FGuid& value) {
        return value.ToString(EGuidFormats::DigitsWithHyphensLower);
    };
    const auto white = FString::Printf(
        TEXT("{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[],")
        TEXT("\"cpuParticleVersion\":7,\"cpuParticles\":[{\"nodeId\":\"%s\",\"rendererId\":\"%s\",")
        TEXT("\"assetPath\":\"builtin:white\",\"blendMode\":\"Alpha\",\"drawScale\":1,")
        TEXT("\"renderGraph\":\"TEZSRw==\",\"drawMatrixRowNodeIds\":null,\"spriteAnimation\":null}]}"),
        *id(system), *id(renderer));
    const auto withMaterials = [&](const TCHAR* materials) {
        return white.Replace(TEXT("\"spriteAnimation\":null}"),
            *FString::Printf(TEXT("\"spriteAnimation\":null,\"materials\":%s}"), materials));
    };
    const auto custom = withMaterials(TEXT("[{\"slot\":0,\"path\":\"/Game/Fx/M_Spark.M_Spark\"}]"));
    const auto toUtf8 = [](const FString& value) {
        auto utf8 = FTCHARToUTF8(*value, value.Len());
        return std::string(utf8.Get(), static_cast<std::size_t>(utf8.Length()));
    };
    const auto shared = [&](const FString& value, FString& materialPath) {
        auto error = FString{};
        return LibraValidateCpuRibbonSharedSpriteScene(toUtf8(value), systemId, rendererId, materialPath, error);
    };
    const auto accepts = [&](const FString& value) {
        auto materialPath = FString{};
        return shared(value, materialPath);
    };
    const auto lfsa16 = [&](const FString& value) {
        auto error = FString{};
        return LibraValidateCpuSpriteWhiteScene(toUtf8(value), systemId, rendererId, error);
    };

    auto materialPath = FString(TEXT("stale"));
    TestTrue(TEXT("Builtin-material shared Sprite is accepted"), shared(white, materialPath));
    TestTrue(TEXT("Builtin material reports no custom path"), materialPath.IsEmpty());
    TestTrue(TEXT("Slot-0 custom material is accepted"), shared(custom, materialPath));
    TestEqual(TEXT("Custom material path is returned unchanged"), materialPath, FString(TEXT("/Game/Fx/M_Spark.M_Spark")));
    TestTrue(TEXT("Engine materials are accepted"),
        accepts(custom.Replace(TEXT("/Game/Fx/M_Spark.M_Spark"), TEXT("/Engine/Fx/M_Spark.M_Spark"))));
    TestTrue(TEXT("Additive builtin remains accepted"),
        accepts(white.Replace(TEXT("\"Alpha\""), TEXT("\"Additive\""))));

    TestTrue(TEXT("LFSA16 white validator keeps accepting builtin"), lfsa16(white));
    TestFalse(TEXT("LFSA16 white validator never admits a material"), lfsa16(custom));

    TestFalse(TEXT("Empty material list is refused"), accepts(withMaterials(TEXT("[]"))));
    TestFalse(TEXT("Null materials are refused"), accepts(withMaterials(TEXT("null"))));
    TestFalse(TEXT("A second material is refused"), accepts(withMaterials(
        TEXT("[{\"slot\":0,\"path\":\"/Game/Fx/A.A\"},{\"slot\":1,\"path\":\"/Game/Fx/B.B\"}]"))));
    TestFalse(TEXT("Only slot zero is accepted"),
        accepts(custom.Replace(TEXT("\"slot\":0"), TEXT("\"slot\":1"))));
    TestFalse(TEXT("Extra material fields are refused"),
        accepts(custom.Replace(TEXT("\"slot\":0,"), TEXT("\"slot\":0,\"parameters\":[],"))));
    TestFalse(TEXT("Resource placeholders are refused"),
        accepts(custom.Replace(TEXT("/Game/Fx/M_Spark.M_Spark"), TEXT("libera:resource:x"))));
    TestFalse(TEXT("Package-only paths are refused"),
        accepts(custom.Replace(TEXT("/Game/Fx/M_Spark.M_Spark"), TEXT("/Game/Fx/M_Spark"))));
    TestFalse(TEXT("Other mount points are refused"),
        accepts(custom.Replace(TEXT("/Game/"), TEXT("/Plugin/"))));
    TestFalse(TEXT("Mount point is case sensitive"),
        accepts(custom.Replace(TEXT("/Game/"), TEXT("/game/"))));
    TestFalse(TEXT("Duplicate material keys are refused"),
        accepts(custom.Replace(TEXT("\"slot\":0,"), TEXT("\"slot\":0,\"slot\":0,"))));
    TestFalse(TEXT("Independent textures stay refused"), accepts(custom.Replace(TEXT(",\"materials\""),
        TEXT(",\"textures\":[{\"slot\":0,\"path\":\"/Game/Fx/T.T\"}],\"materials\""))));
    TestFalse(TEXT("Material inputs stay refused"), accepts(custom.Replace(TEXT(",\"materials\""),
        TEXT(",\"inputs\":[],\"materials\""))));
    TestFalse(TEXT("Sprite texture stays builtin:white"),
        accepts(custom.Replace(TEXT("builtin:white"), TEXT("/Game/Fx/T.T"))));
    TestFalse(TEXT("Renderer identity must match"),
        accepts(custom.Replace(*id(renderer), *id(FGuid(9, 9, 9, 9)))));
    return true;
}

#endif