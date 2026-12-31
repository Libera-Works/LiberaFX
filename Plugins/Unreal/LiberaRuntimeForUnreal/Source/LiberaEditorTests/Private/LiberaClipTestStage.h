#pragma once
#include "Animation/AnimData/IAnimationDataController.h"
#include "LiberaTestWorld.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaClipTestNotify.h"
#include "LiberaEffectActor.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// What the clip tests share: a world, a mesh with an animation, and the ranges on it (LiberaClipTests.cpp, LiberaClipCaseTests.cpp).
namespace LiberaClipTest
{
constexpr auto kLbStep = 1.0f / 60;
constexpr auto kLbHalf = 0.5f; // where a row acts
using EReason = ELiberaClipEndReason;

struct FRange
{
    float From = 0.2f;
    float To = 0.6f;
    bool bBranchingPoint = false;
};

struct FStage
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    USkeletalMesh* Mesh = nullptr;
    ULiberaSpawnableAsset* Package = nullptr;
    UAnimSequence* Sequence = nullptr;
    TWeakObjectPtr<AActor> Actor; // the garbage may be collected between two steps
    USkeletalMeshComponent* Body = nullptr;
    ULevel* Level = nullptr; // where the actor is, when not in the world itself
    FString Row;
    TArray<TStrongObjectPtr<UObject>> Kept; // a tick of the world and a level that goes collect the garbage
    bool bCollected = false;

    static FLiberaClipTestLog& Log() { return FLiberaClipTestLog::Get(); }

    bool Check(bool condition, const FString& what) { return Test.TestTrue(*(Row + TEXT(": ") + what), condition); }

    // The package, the mesh, the sequence and, unless the caller has one, a world of its own.
    bool Open(UWorld* world = nullptr)
    {
        FString directory;
        FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), directory);
        TArray<uint8> bytes;
        if (!Test.TestTrue(TEXT("Read finish-cpu-rockets.lfxp"),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("finish-cpu-rockets.lfxp"))))) return false;
        Package = NewObject<ULiberaSpawnableAsset>();
        Kept.Emplace(Package);
        if (!Test.TestEqual(TEXT("Accept the package"), Package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
        if (!Test.TestNotNull(TEXT("SkeletalCube"), Mesh)) return false;
        Kept.Emplace(Mesh);
        World = world;
        if (!World)
        {
            auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
            World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
            if (!Test.TestNotNull(TEXT("Isolated game world"), World)) return false;
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->InitializeActorsForPlay(FURL());
            World->GetWorldSettings()->NotifyBeginPlay();
        }
        Mesh->GetSkeleton()->SetSlotGroupName(TEXT("OtherSlot"), TEXT("OtherGroup"));
        MakeSequence();
        return true;
    }

    void Close()
    {
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
    }

    void MakeSequence()
    {
        Sequence = NewObject<UAnimSequence>();
        Kept.Emplace(Sequence);
        Sequence->SetSkeleton(Mesh->GetSkeleton());
        auto& controller = Sequence->GetController();
        controller.InitializeModel();
        controller.SetFrameRate(FFrameRate(30, 1), false);
        controller.SetNumberOfFrames(60, false);
        controller.NotifyPopulated();
    }

    ULiberaClipTestNotifyState* AddRange(UAnimSequenceBase* animation, const FRange& range)
    {
        auto* state = NewObject<ULiberaClipTestNotifyState>(animation);
        if (animation->AnimNotifyTracks.IsEmpty()) animation->AnimNotifyTracks.Add(FAnimNotifyTrack(TEXT("1"), FLinearColor::White));
        state->Package = Package;
        auto& event = animation->Notifies.AddDefaulted_GetRef();
        event.NotifyName = TEXT("Clip");
        event.NotifyStateClass = state;
        event.Link(animation, range.From);
        event.SetDuration(range.To - range.From);
        event.EndLink.Link(animation, range.To);
        event.MontageTickType = range.bBranchingPoint ? EMontageNotifyTickType::BranchingPoint : EMontageNotifyTickType::Queued;
        animation->RefreshCacheData();
        return state;
    }

    UAnimMontage* MakeMontage(FName slot = TEXT("DefaultGroup.DefaultSlot"), float blendOut = 0.1f, float trigger = -1)
    {
        auto* montage = UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, slot, 0, blendOut, 1, 1, trigger);
        Kept.Emplace(montage);
        montage->CompositeSections.Reset();
        montage->AddAnimCompositeSection(TEXT("A"), 0);
        montage->AddAnimCompositeSection(TEXT("B"), 1);
        montage->CompositeSections[0].NextSectionName = TEXT("B");
        return montage;
    }

    UAnimInstance* Player() const { return Body->GetAnimInstance(); }

    void Place()
    {
        Log() = {};
        FActorSpawnParameters parameters;
        parameters.OverrideLevel = Level;
        Actor = World->SpawnActor<AActor>(parameters);
        auto* root = NewObject<USceneComponent>(Actor.Get());
        Actor->SetRootComponent(root);
        root->RegisterComponent();
        Body = NewObject<USkeletalMeshComponent>(Actor.Get());
        Body->SetSkeletalMesh(Mesh);
        Body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Body->SetupAttachment(root);
        Body->SetAnimInstanceClass(UAnimInstance::StaticClass());
        Body->RegisterComponent();
    }

    void Step(int32 count = 1, float seconds = kLbStep)
    {
        for (auto index = 0; index < count; ++index)
        {
            ++GFrameCounter; // a tick function runs once per engine frame
            World->Tick(LEVELTICK_All, seconds);
            World->SendAllEndOfFrameUpdates();
        }
    }

    bool StepUntil(TFunctionRef<bool()> done, int32 most)
    {
        for (auto index = 0; index < most && !done(); ++index) Step();
        return done();
    }

    int32 Effects() const
    {
        auto count = 0;
        for (TActorIterator<AActor> actor(World); actor; ++actor)
        {
            TArray<ULiberaEffectComponent*> effects;
            actor->GetComponents(effects);
            count += effects.Num();
        }
        return count;
    }

    FString Told() const
    {
        FString text = FString::Printf(TEXT("%d begins, ends"), Log().Begins);
        for (const auto& end : Log().Ends)
            text += FString::Printf(TEXT(" %s at %.2f%s"), *StaticEnum<EReason>()->GetNameStringByValue(static_cast<int64>(end.Reason)),
                end.Progress, end.bReplaced ? TEXT(" replaced") : TEXT(""));
        return text;
    }

    void Expect(EReason reason, float progress, bool replaced = false)
    {
        Test.AddInfo(Row + TEXT(": ") + Told());
        Check(Log().Begins == 1 && Log().Ends.Num() == 1, TEXT("one begin and one end, not ") + Told());
        if (Log().Ends.Num() == 0) return;
        const auto& end = Log().Ends[0];
        Check(end.Reason == reason, FString::Printf(TEXT("wanted reason %d, got %s"), static_cast<int32>(reason), *Told()));
        Check(FMath::Abs(end.Progress - progress) < 0.08f, FString::Printf(TEXT("wanted progress %.2f, got %s"), progress, *Told()));
        Check(end.bReplaced == replaced, TEXT("another montage of the group: ") + Told());
        Check(reason == EReason::OwnerGone || Log().StatesAtEnd[0] == ELiberaEffectState::Playing, TEXT("the effect plays until then"));
    }

    // The last particles end by themselves, and the effect is removed with them.
    void Clear()
    {
        Check(StepUntil([&] { return Effects() == 0; }, 400), FString::Printf(TEXT("%d effects are left"), Effects()));
        if (Actor.IsValid()) Actor->Destroy();
        Actor = nullptr;
        Body = nullptr;
        Step();
        if (bCollected) return;
        // The world collects the garbage about once a minute, in any row. Here it happens in each run.
        bCollected = true;
        const TWeakObjectPtr<UObject> used[]{Package, Mesh, Sequence};
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        for (const auto& object : used) Check(object.IsValid(), TEXT("what the next rows use is still there"));
    }
};
}
