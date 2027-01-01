#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Gpu/LiberaGpuEffect.h"
#include "Misc/AutomationTest.h"
#include "UObject/GarbageCollection.h"

// What the engine makes of a GPU program that Core has read: its steps and its textures. Core's own tests (GpuPayloadTests,
// PackageBlockTests) have the rules of the program.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuEffectTest,
    "Libera.GPU.Program.StepsAndTextures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuEffectTest::RunTest(const FString&)
{
    namespace lbgpu = liberafx::gpu_payload;
    const auto make = [](TFunctionRef<void(lbgpu::Program&)> edit)
    {
        auto program = std::make_shared<lbgpu::Program>();
        program->capacity = 4096;
        auto& sprite = program->renderers.emplace_back();
        sprite.flowId = "render";
        sprite.sizeScale = 100;
        auto& white = program->resources.emplace_back();
        white.path = "builtin:white";
        edit(*program);
        return program;
    };
    auto asked = TArray<FString>{};
    auto texture = TWeakObjectPtr<UTexture2D>(UTexture2D::CreateTransient(4, 4));
    const auto find = [&](const FString& identity) -> UTexture2D*
    {
        asked.Add(identity);
        return identity == TEXT("smoke") ? texture.Get() : nullptr;
    };
    auto error = FString{};
    auto plain = FLiberaGpuEffect::Create(make([](auto&) {}), find, error);
    if (!TestTrue(TEXT("A program with the built-in white is taken"), plain.IsValid())) return false;
    TestEqual(TEXT("Its capacity"), plain->GetCapacity(), 4096);
    TestEqual(TEXT("Spawn, Update and one sprite"), plain->GetFlow().Num(), 3);
    TestEqual(TEXT("A sprite runs no kernel"), plain->GetFlow().Last().Index, int32(INDEX_NONE));
    TestEqual(TEXT("The sprite's Size Scale"), plain->GetFlow().Last().SizeScale, 100.f);
    TestTrue(TEXT("The built-in white is no texture of the engine, and nobody asks for it"),
        plain->GetTextures().Num() == 1 && !plain->GetTextures()[0] && asked.IsEmpty());

    const auto refused = [&](const std::shared_ptr<lbgpu::Program>& program, const TCHAR* reason)
    {
        error.Reset();
        TestFalse(FString::Printf(TEXT("Refused: %s"), reason), FLiberaGpuEffect::Create(program, find, error).IsValid());
        TestTrue(FString::Printf(TEXT("The message says it: '%s'"), *error), error.Contains(reason));
    };
    refused(make([](auto& program) { program.capacity = 0; }), TEXT("capacity"));
    refused(make([](auto& program) { program.capacity = 0x80000000u; }), TEXT("capacity"));
    refused(make([](auto& program) { program.renderers[0].kind = static_cast<lbgpu::RendererKind>(99); }), TEXT("renderer kind 99"));
    refused(make([](auto& program) { program.resources[0].path = "missing"; }), TEXT("missing"));

    // The program keeps its texture alive, and lets go of it.
    auto textured = FLiberaGpuEffect::Create(make([](auto& program) { program.resources[0].path = "smoke"; }), find, error);
    if (!TestTrue(TEXT("A program with a texture is taken"), textured.IsValid())) return false;
    CollectGarbage(RF_NoFlags);
    TestTrue(TEXT("The texture lives as long as the program"), texture.IsValid() && textured->GetTextures()[0].Get() == texture.Get());
    textured.Reset();
    CollectGarbage(RF_NoFlags);
    TestFalse(TEXT("Nothing else kept the texture"), texture.IsValid());
    return true;
}

#endif
