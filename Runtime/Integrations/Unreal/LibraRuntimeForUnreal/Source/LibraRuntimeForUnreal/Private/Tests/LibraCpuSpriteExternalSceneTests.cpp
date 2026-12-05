#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraNativeState.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuSpriteExternalSceneTest,
    "Libra.Runtime.Private.CpuSpriteExternalSceneInspection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuSpriteExternalSceneTest::RunTest(const FString&)
{
    const auto system = FGuid(1, 2, 3, 4);
    const auto renderer = FGuid(5, 6, 7, 8);
    const auto texture = FGuid(9, 10, 11, 12);
    const auto material = FGuid(13, 14, 15, 16);
    auto descriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    descriptor.schemaVersion = 2;
    LibraNodeIdBytes(FGuid(17, 18, 19, 20), descriptor.projectId);
    LibraNodeIdBytes(system, descriptor.systemId);
    LibraNodeIdBytes(renderer, descriptor.rendererId);
    LibraNodeIdBytes(texture, descriptor.textureResourceId);
    LibraNodeIdBytes(material, descriptor.materialResourceId);
    const auto id = [](const FGuid& value) {
        return value.ToString(EGuidFormats::DigitsWithHyphensLower);
    };
    const auto scene = FString::Printf(
        TEXT("{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[],")
        TEXT("\"cpuParticleVersion\":8,\"cpuParticles\":[{\"nodeId\":\"%s\",\"rendererId\":\"%s\",")
        TEXT("\"assetPath\":\"libera:resource:%s\",\"blendMode\":\"Alpha\",\"drawScale\":1,")
        TEXT("\"renderGraph\":\"TEZSRw==\",\"drawMatrixRowNodeIds\":null,\"spriteAnimation\":null,")
        TEXT("\"materials\":[{\"slot\":0,\"path\":\"libera:resource:%s\"}]}]}"),
        *id(system), *id(renderer), *id(texture), *id(material));
    const auto inspect = [&](const FString& value) {
        auto utf8 = FTCHARToUTF8(*value, value.Len());
        auto error = FString{};
        return LibraInspectCpuSpriteExternalScene(
            MakeArrayView(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length()), descriptor, error);
    };
    TestTrue(TEXT("Strict external scene is a structural candidate"), inspect(scene));
    TestFalse(TEXT("Additive is not accepted"), inspect(scene.Replace(TEXT("\"Alpha\""), TEXT("\"Additive\""))));
    TestFalse(TEXT("Blend spelling is case sensitive"), inspect(scene.Replace(TEXT("\"Alpha\""), TEXT("\"alpha\""))));
    TestFalse(TEXT("Scene type is case sensitive"),
        inspect(scene.Replace(TEXT("\"render_config\""), TEXT("\"RENDER_CONFIG\""))));
    TestFalse(TEXT("Duplicate fields are rejected"),
        inspect(scene.Replace(TEXT("\"renderGraph\":\"TEZSRw==\""), TEXT("\"renderGraph\":\"TEZSRw==\",\"renderGraph\":\"TEZSRw==\""))));
    TestFalse(TEXT("Slot zero is mandatory"), inspect(scene.Replace(TEXT("\"slot\":0"), TEXT("\"slot\":1"))));
    TestFalse(TEXT("Material identity must match descriptor"),
        inspect(scene.Replace(*id(material), *id(texture))));
    TestFalse(TEXT("Resource UUID uses canonical lowercase"),
        inspect(scene.Replace(*id(texture), *id(texture).ToUpper())));
    TestFalse(TEXT("Legacy white is not an external identity"),
        inspect(scene.Replace(*(FString(TEXT("libera:resource:")) + id(texture)), TEXT("builtin:white"))));
    TestFalse(TEXT("Scene version 7 cannot select external authority"),
        inspect(scene.Replace(TEXT("\"cpuParticleVersion\":8"), TEXT("\"cpuParticleVersion\":7"))));
    return true;
}

#endif
