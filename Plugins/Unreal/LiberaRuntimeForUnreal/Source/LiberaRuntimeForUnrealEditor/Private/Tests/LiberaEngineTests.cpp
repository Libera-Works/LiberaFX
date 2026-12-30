#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaFinishTestListener.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectHash.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

// #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what it
// read. It judges nothing: Tools/Engine-Tests.py does. -LiberaEngineTestsOutput= has scenes.json from the runner and gets
// unreal.<renderer>/<scene>.json; the effects are below -LiberaEngineTestsFixtures=.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineTests, "Libera.EngineTests",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaEngineTests
{
constexpr auto kLbStep = 1.0f / 60;

FVector Vector(const FJsonObject &from, const TCHAR *name)
{
    const auto &numbers = from.GetArrayField(name);
    return FVector(numbers[0]->AsNumber(), numbers[1]->AsNumber(), numbers[2]->AsNumber());
}

TSharedPtr<FJsonValue> Row(std::initializer_list<double> values, bool onlyIds)
{
    TArray<TSharedPtr<FJsonValue>> row;
    for (const auto value : values)
    {
        row.Add(MakeShared<FJsonValueNumber>(value));
        if (onlyIds) break;
    }
    return MakeShared<FJsonValueArray>(row);
}

// One scene in a world of its own.
struct FPlayer
{
    const FString &fixtures;
    const FJsonObject &scene;
    FJsonObject &record;
    TMap<FString, FGuid> ids;
    AActor *actor = nullptr;
    ULiberaSpawnableComponent *effect = nullptr;
    ULiberaFinishTestListener *listener = nullptr;
    TSharedRef<FJsonObject> reads = MakeShared<FJsonObject>(), frames = MakeShared<FJsonObject>();

    // What went wrong, or nothing.
    FString Play()
    {
        record.SetObjectField(TEXT("reads"), reads);
        record.SetObjectField(TEXT("frames"), frames);
        TArray<FString> lines;
        TArray<uint8> bytes;
        const auto names = FPaths::Combine(fixtures, scene.GetStringField(TEXT("names")));
        if ((FPaths::FileExists(names) || !scene.GetArrayField(TEXT("cpu")).IsEmpty()) && !FFileHelper::LoadFileToStringArray(lines, *names))
            return TEXT("no names ") + names;
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, scene.GetStringField(TEXT("effect")))))
            return TEXT("no effect ") + scene.GetStringField(TEXT("effect"));
        for (const auto &line : lines)
        {
            FString role, text;
            FGuid id;
            if (!line.TrimStartAndEnd().Split(TEXT(" "), &role, &text)) role = TEXT("node"), text = line.TrimStartAndEnd();
            if (FGuid::Parse(text, id)) ids.Add(role, id);
        }
        if (scene.GetBoolField(TEXT("manualRoot"))) bytes[28] = 0;
        auto *package = NewObject<ULiberaSpawnableAsset>();
        if (package->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok) return TEXT("the package is not accepted");
        auto init = UWorld::InitializationValues()
                        .AllowAudioPlayback(false)
                        .CreatePhysicsScene(false)
                        .RequiresHitProxies(false)
                        .CreateNavigation(false)
                        .CreateAISystem(false)
                        .ShouldSimulatePhysics(false);
        auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!world) return TEXT("no world");
        ON_SCOPE_EXIT
        {
            LiberaTestWorld::Destroy(world);
        };
        actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto transform = FTransform(FRotator::ZeroRotator, Vector(scene, TEXT("position")));
        actor->SetActorTransform(transform);
        effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        // The axes and the unit of the effect, so the numbers of a test need no conversion.
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        effect->EffectCameraOverride = camera;
        listener = NewObject<ULiberaFinishTestListener>(actor);
        effect->OnSignal.AddDynamic(listener, &ULiberaFinishTestListener::Hear);
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (effect->Prewarm() != ELiberaRuntimeResult::Ok || effect->Play() != ELiberaRuntimeResult::Ok) return TEXT("Play: ") + effect->LastError;
        const auto advance = [&] {
            effect->TickComponent(kLbStep, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, kLbStep);
            return effect->LastResult == ELiberaRuntimeResult::Ok || !Playing();
        };
        for (const auto &value : scene.GetArrayField(TEXT("steps")))
        {
            const auto &step = *value->AsObject();
            const auto what = step.GetStringField(TEXT("what"));
            if (what == TEXT("step"))
            {
                const auto moves = step.HasField(TEXT("move"));
                for (auto frame = step.GetIntegerField(TEXT("frames")); frame > 0; --frame)
                {
                    if (moves)
                    {
                        const auto turn = FQuat(Vector(step, TEXT("about")).GetSafeNormal(), FMath::DegreesToRadians(step.GetNumberField(TEXT("turn"))));
                        transform = FTransform(turn, Vector(step, TEXT("move"))) * transform;
                        actor->SetActorTransform(transform);
                    }
                    if (!advance()) return TEXT("Advance: ") + effect->LastError;
                }
            }
            else if (what == TEXT("finish"))
            {
                if (effect->Finish(step.GetNumberField(TEXT("seconds"))) != ELiberaRuntimeResult::Ok) return TEXT("Finish: ") + effect->LastError;
            }
            else if (what == TEXT("stop")) effect->Stop();
            else if (what == TEXT("signal"))
            {
                if (effect->SendSignal(step.GetStringField(TEXT("name"))) != ELiberaRuntimeResult::Ok) return TEXT("Signal: ") + effect->LastError;
            }
            else if (what == TEXT("untilFinished"))
            {
                auto count = 0;
                for (const auto most = step.GetIntegerField(TEXT("frames")); effect->GetState() != ELiberaEffectState::Finished && count < most; ++count) advance();
                frames->SetNumberField(step.GetStringField(TEXT("name")), count);
            }
            else if (what == TEXT("read"))
            {
                if (const auto wrong = Read(step.GetStringField(TEXT("name")), step.GetBoolField(TEXT("onlyIds"))); !wrong.IsEmpty()) return wrong;
            }
            else return TEXT("This player does not know the step ") + what;
        }
        return {};
    }

    bool Playing() const { return effect->GetState() == ELiberaEffectState::Playing || effect->GetState() == ELiberaEffectState::Ending; }

    FString Read(const FString &name, bool onlyIds)
    {
        const auto playing = Playing();
        TArray<TSharedPtr<FJsonValue>> heard;
        for (const auto &signal : listener->Heard) heard.Add(MakeShared<FJsonValueString>(signal));
        auto found = MakeShared<FJsonObject>(), cpu = MakeShared<FJsonObject>(), gpu = MakeShared<FJsonObject>(), births = MakeShared<FJsonObject>();
        found->SetBoolField(TEXT("playing"), playing);
        found->SetArrayField(TEXT("heard"), heard);
        found->SetObjectField(TEXT("births"), births);
        found->SetObjectField(TEXT("cpu"), cpu);
        found->SetObjectField(TEXT("gpu"), gpu);
        reads->SetObjectField(name, found);
        for (const auto &role : scene.GetArrayField(TEXT("cpu")))
        {
            uint32 count = 0;
            if (!playing)
            {
                cpu->SetArrayField(role->AsString(), {});
                continue;
            }
            const auto system = ids.FindRef(role->AsString());
            if (effect->ReadCpuParticleCount(system, count) != ELiberaRuntimeResult::Ok) return TEXT("Count the CPU particles of ") + role->AsString();
            TArray<TSharedPtr<FJsonValue>> rows;
            for (uint32 index = 0; index < count; ++index)
            {
                uint64 id = 0;
                double x, y, z, r, g, b, a, sx, sy;
                if (effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return TEXT("Read a CPU particle");
                rows.Add(Row({static_cast<double>(id), x, y, z, r, g, b, a, sx, sy}, onlyIds));
            }
            cpu->SetArrayField(role->AsString(), rows);
        }
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        TSet<UObject *> taken;
        for (const auto &value : scene.GetArrayField(TEXT("gpu")))
        {
            const auto &wanted = *value->AsObject();
            const auto capacity = wanted.GetIntegerField(TEXT("capacity"));
            const auto role = wanted.GetStringField(TEXT("role"));
            if (!playing)
            {
                gpu->SetArrayField(role, {});
                continue;
            }
            for (auto *object : objects)
            {
                auto *runtime = Cast<ULiberaGpuEffectRuntime>(object);
                if (!runtime || !runtime->HasRuntimeState() || taken.Contains(object)) continue;
                TArray<uint8> state;
                FString report;
                if (!runtime->ReadParticlesForTest(1024, state, report)) return TEXT("GPU readback: ") + report;
                const auto size = state.Num() / static_cast<int32>(liberafx::gpu::kLbGpuFullParticleBytes);
                if (capacity != 0 && capacity != size) continue;
                taken.Add(object);
                if (TArray<uint32> words; runtime->ReadSpawnStateForTest(words, report))
                    births->SetArrayField(role, {MakeShared<FJsonValueNumber>(words[3]), MakeShared<FJsonValueNumber>(words[8]), MakeShared<FJsonValueNumber>(words[5])});
                TArray<TSharedPtr<FJsonValue>> rows;
                for (auto slot = 0; slot < size; ++slot)
                    if (const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), slot); particle.alive)
                        rows.Add(Row({slot + 1.0, particle.position[0], particle.position[1], particle.position[2], particle.color[0], particle.color[1],
                                      particle.color[2], particle.color[3], particle.size[0], particle.size[1], particle.velocity[0],
                                      particle.velocity[1], particle.velocity[2]}, onlyIds));
                gpu->SetArrayField(role, rows);
                break;
            }
            if (!gpu->HasField(role)) return FString::Printf(TEXT("no GPU system of %d particles"), capacity);
        }
        return {};
    }
};
} // namespace LiberaEngineTests

bool FLiberaEngineTests::RunTest(const FString &)
{
    FString fixtures, output, text, renderer = TEXT("deferred");
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsOutput="), output))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineTestsFixtures"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderer="), renderer);
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required."));
        return false;
    }
    TSharedPtr<FJsonObject> list;
    if (!TestTrue(TEXT("Read the scenes"), FFileHelper::LoadFileToString(text, *FPaths::Combine(output, TEXT("scenes.json"))) &&
                  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), list)))
        return false;
    for (const auto &value : list->GetArrayField(TEXT("scenes")))
    {
        const auto &scene = *value->AsObject();
        auto record = MakeShared<FJsonObject>();
        LiberaEngineTests::FPlayer player{fixtures, scene, *record};
        record->SetStringField(TEXT("error"), player.Play());
        FString written;
        FJsonSerializer::Serialize(record, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&written));
        const auto file = FPaths::Combine(output, TEXT("unreal.") + renderer, scene.GetStringField(TEXT("name")) + TEXT(".json"));
        TestTrue(TEXT("Write ") + file, FFileHelper::SaveStringToFile(written, *file, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
    }
    return true;
}
#endif
