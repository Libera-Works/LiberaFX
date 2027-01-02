#if WITH_DEV_AUTOMATION_TESTS

#include "Gpu/LiberaGpuEffect.h"
#include "Misc/AutomationTest.h"

// What the engine makes of a GPU program that Core has read: its steps. Core's own tests (GpuPayloadTests,
// PackageBlockTests) have the rules of the program.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuEffectTest,
    "Libera.GPU.Program.Steps",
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
        edit(*program);
        return program;
    };
    auto error = FString{};
    auto plain = FLiberaGpuEffect::Create(make([](auto&) {}), error);
    if (!TestTrue(TEXT("A program is taken"), plain.IsValid())) return false;
    TestEqual(TEXT("Its capacity"), plain->GetCapacity(), 4096);
    TestEqual(TEXT("Spawn, Update and one sprite"), plain->GetFlow().Num(), 3);
    TestEqual(TEXT("A sprite runs no kernel"), plain->GetFlow().Last().Index, int32(INDEX_NONE));
    TestEqual(TEXT("The sprite's Size Scale"), plain->GetFlow().Last().SizeScale, 100.f);

    const auto refused = [&](const std::shared_ptr<lbgpu::Program>& program, const TCHAR* reason)
    {
        error.Reset();
        TestFalse(FString::Printf(TEXT("Refused: %s"), reason), FLiberaGpuEffect::Create(program, error).IsValid());
        TestTrue(FString::Printf(TEXT("The message says it: '%s'"), *error), error.Contains(reason));
    };
    refused(make([](auto& program) { program.capacity = 0; }), TEXT("capacity"));
    refused(make([](auto& program) { program.capacity = 0x80000000u; }), TEXT("capacity"));
    refused(make([](auto& program) { program.renderers[0].kind = static_cast<lbgpu::RendererKind>(99); }), TEXT("renderer kind 99"));
    return true;
}

#endif
