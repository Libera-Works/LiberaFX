#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

// #574 (docs/design/shared-plugin-code.md §2.4): plays playback-table.txt, the table of calls and what an effect does then, which every
// engine plays (Unity LiberaPlaybackTableVerification, Godot playback_table_smoke). The grammar stands at the top of the table. A line
// that this player does not know is an error with its number. -LiberaFixedStepFixtures=<directory> (--fixed-step-fixtures).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlaybackTableTest, "Libera.Runtime.PlaybackTable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPlaybackTableTest
{
using namespace LiberaGameApiTest;

const TCHAR* const kLbTable = TEXT("playback-table.txt");
const TArray<FString> kLbFields{TEXT("state"), TEXT("time"), TEXT("cpu"), TEXT("call"), TEXT("events")};
const TArray<FString> kLbPackages{TEXT("loop"), TEXT("short"), TEXT("brief"), TEXT("pair"), TEXT("forced"), TEXT("none")};
const TArray<FString> kLbEngines{TEXT("core"), TEXT("unreal"), TEXT("unity"), TEXT("godot")};
const TArray<FString> kLbStates{TEXT("idle"), TEXT("loading"), TEXT("playing"), TEXT("ending"), TEXT("finished"), TEXT("failed"), TEXT("deleted")};
const TArray<FString> kLbCalls{TEXT("start"), TEXT("stop"), TEXT("finish"), TEXT("restart"), TEXT("pause"), TEXT("resume"), TEXT("signal"),
    TEXT("prewarm"), TEXT("break"), TEXT("delete")};

struct FStep
{
    int32 Line = 0;
    FString Call;
    TMap<FString, FString> Expected;
};

struct FCase
{
    FString Name, Package, HandlerEvent, HandlerCall;
    bool bAbsent = false;
    TArray<FStep> Steps;
};

static TArray<FString> Words(const FString& text)
{
    TArray<FString> words;
    text.ParseIntoArrayWS(words);
    return words;
}

static bool IsCall(const FString& text)
{
    if (text.StartsWith(TEXT("late:"))) return !text.Mid(5).Contains(TEXT("frame")) && !text.Mid(5).StartsWith(TEXT("late:")) && IsCall(text.Mid(5));
    TArray<FString> parts;
    (text.StartsWith(TEXT("b.")) ? text.Mid(2) : text).ParseIntoArray(parts, TEXT(":"), false);
    if (parts.Num() == 2)
        return parts[0] == TEXT("stop") || (parts[0] == TEXT("assign") && kLbPackages.Contains(parts[1])) ||
            (parts[0] == TEXT("frame") && FCString::Atoi(*parts[1]) > 0);
    return parts.Num() == 1 && kLbCalls.Contains(parts[0]);
}

static bool ReadLine(const FString& line, int32 number, TArray<FCase>& cases)
{
    const auto words = Words(line);
    if (words[0] == TEXT("case"))
    {
        if (words.Num() != 3 || !kLbPackages.Contains(words[2])) return false;
        auto& made = cases.AddDefaulted_GetRef();
        made.Name = words[1];
        made.Package = words[2];
        return true;
    }
    if (cases.IsEmpty()) return false;
    auto& item = cases.Last();
    if (words[0] == TEXT("on"))
    {
        if (words.Num() != 3 || !IsCall(words[2])) return false;
        const auto event = words[1].StartsWith(TEXT("b.")) ? words[1].Mid(2) : words[1];
        if (event != TEXT("finished") && event != TEXT("signal") && event != TEXT("error")) return false;
        item.HandlerEvent = words[1];
        item.HandlerCall = words[2];
        return true;
    }
    if (words[0] == TEXT("do"))
    {
        TArray<FString> columns;
        line.ParseIntoArray(columns, TEXT("|"), false);
        if (columns.Num() != 3 || Words(columns[0]).Num() != 2 || !IsCall(words[1])) return false;
        const auto state = Words(columns[1]);
        if (state.Num() < 3 || state.Num() > 4 || !kLbStates.Contains(state[0].Replace(TEXT("+paused"), TEXT(""))) || !state[1].StartsWith(TEXT("time=")) ||
            !state[2].StartsWith(TEXT("cpu=")) || (state.Num() == 4 && state[3] != TEXT("refused"))) return false;
        auto& step = item.Steps.AddDefaulted_GetRef();
        step.Line = number;
        step.Call = words[1];
        step.Expected = {{TEXT("state"), state[0]}, {TEXT("time"), state[1].Mid(5)}, {TEXT("cpu"), state[2].Mid(4)},
            {TEXT("call"), state.Num() == 4 ? TEXT("refused") : TEXT("ok")}, {TEXT("events"), FString::Join(Words(columns[2]), TEXT(" "))}};
        return true;
    }
    if (words[0] == TEXT("differs"))
    {
        const auto equals = line.Find(TEXT("="));
        const auto why = line.Find(TEXT(" : "));
        if (words.Num() < 4 || equals < 0 || why < equals || !kLbEngines.Contains(words[1])) return false;
        FString field, rest;
        const auto at = FCString::Atoi(*words[2]);
        if (!words[3].Split(TEXT("="), &field, &rest) || !kLbFields.Contains(field) || !item.Steps.IsValidIndex(at - 1)) return false;
        if (words[1] == TEXT("unreal")) item.Steps[at - 1].Expected[field] = line.Mid(equals + 1, why - equals - 1).TrimStartAndEnd();
        return true;
    }
    if (words[0] == TEXT("absent"))
    {
        if (words.Num() < 4 || !kLbEngines.Contains(words[1]) || words[2] != TEXT(":")) return false;
        item.bAbsent |= words[1] == TEXT("unreal");
        return true;
    }
    return false;
}

struct FPlayer
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    bool bTask = false; // the second pass: the frame advances on a task while the game goes on, as in a running game
    TMap<FString, TStrongObjectPtr<ULiberaSpawnableAsset>> Assets;
    TWeakObjectPtr<ULiberaEffectComponent> Both[2]; // the effect of the case and the one beside it
    TStrongObjectPtr<ULiberaFinishTestListener> Ears[2];
    struct FPlay
    {
        int32 Effect = 0, Number = 0;
    };
    TMap<int64, FPlay> Ids;
    int32 Plays[2] = {}, Closed[2] = {}; // Closed: plays that have told their end
    int32 Now = 0; // frames of the case
    TArray<FString> Heard;
    FString HandlerEvent, HandlerCall;

    void Remember()
    {
        for (auto index = 0; index < 2; ++index)
        {
            const auto id = Both[index].IsValid() ? Both[index]->GetEffectId() : 0;
            if (id != 0 && !Ids.Contains(id)) Ids.Add(id, {index, ++Plays[index]});
        }
    }

    FString State(int32 index) const
    {
        const auto* effect = Both[index].Get();
        return !IsValid(effect) ? FString(TEXT("deleted")) :
            StaticEnum<ELiberaEffectState>()->GetNameStringByValue(static_cast<int64>(effect->GetState())).ToLower() + (effect->IsPaused() ? TEXT("+paused") : TEXT(""));
    }

    void Hear(int32 index, const TCHAR* kind, const FString& text, int32 play)
    {
        const auto second = FString(index == 1 ? TEXT("b.") : TEXT(""));
        Heard.Add(FString::Printf(TEXT("%s%s#%d@%d(%s)"), *second, *text, play, Now, *State(index)));
        if (HandlerEvent.IsEmpty() || HandlerEvent != second + kind) return;
        HandlerEvent.Reset(); // once
        Heard.Add(Make(HandlerCall) ? TEXT("call:refused") : TEXT("call:ok"));
    }

    void Place(const FString& package, int32 index)
    {
        auto* actor = World->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package == TEXT("none") ? nullptr : Assets[package].Get();
        Both[index] = effect;
        Ears[index].Reset(NewObject<ULiberaFinishTestListener>());
        auto* ear = Ears[index].Get();
        ear->OnAnySignal = [this, index](const FLiberaGameIoEvent& event)
        {
            Remember();
            const auto* play = Ids.Find(event.EffectId);
            Hear(index, TEXT("signal"), TEXT("signal:") + event.Name, play ? play->Number : 0);
        };
        // Neither the error nor the end carries the ID of its play: they belong to the oldest play that has not told its end.
        ear->OnAnyError = [this, index]
        {
            if (Both[index].IsValid()) Both[index]->TimeScale = 1; // "break" is over
            Hear(index, TEXT("error"), TEXT("error"), Closed[index] + 1);
        };
        ear->OnAnyEnd = [this, index](ELiberaFinishReason reason)
        {
            Hear(index, TEXT("finished"), TEXT("finished:") + StaticEnum<ELiberaFinishReason>()->GetNameStringByValue(static_cast<int64>(reason)).ToLower(),
                ++Closed[index]);
        };
        effect->OnSignal.AddDynamic(ear, &ULiberaFinishTestListener::Hear);
        effect->OnError.AddDynamic(ear, &ULiberaFinishTestListener::HearError);
        effect->OnFinished.AddDynamic(ear, &ULiberaFinishTestListener::HearEnd);
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
    }

    // Returns whether the engine refused the call.
    bool Make(const FString& text)
    {
        const auto second = text.StartsWith(TEXT("b."));
        TArray<FString> parts;
        (second ? text.Mid(2) : text).ParseIntoArray(parts, TEXT(":"), false);
        auto* effect = Both[second ? 1 : 0].Get();
        if (!IsValid(effect)) return true;
        auto result = kLbOk;
        const auto& call = parts[0];
        if (call == TEXT("start")) result = effect->Play();
        else if (call == TEXT("stop")) result = effect->Stop(parts.Num() > 1 ? parts[1] : FString());
        else if (call == TEXT("finish")) result = effect->Finish();
        else if (call == TEXT("restart")) result = effect->Restart();
        else if (call == TEXT("pause")) result = effect->SetPaused(true);
        else if (call == TEXT("resume")) result = effect->SetPaused(false);
        else if (call == TEXT("signal")) result = effect->SendSignal(FString(TEXT("Go")));
        else if (call == TEXT("prewarm")) result = effect->Prewarm();
        else if (call == TEXT("break")) effect->TimeScale = -1; // the next frame cannot go on
        else if (call == TEXT("assign")) result = effect->SetPackage(Assets[parts[1]].Get());
        else if (call == TEXT("delete")) effect->GetOwner()->Destroy();
        Remember();
        return result != kLbOk;
    }

    // late: a call of the game after the effects have asked for the frame. Returns whether the engine refused it.
    bool Frame(const FString& late = FString())
    {
        for (const auto& effect : Both)
            if (effect.IsValid() && effect->IsRegistered() && effect->IsComponentTickEnabled())
                effect->TickComponent(static_cast<float>(kLbStep), LEVELTICK_All, &effect->PrimaryComponentTick);
        const auto refused = !late.IsEmpty() && Make(late);
        World->bInTick = bTask;
        FWorldDelegates::OnWorldPostActorTick.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
        World->bInTick = false;
        if (bTask) FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Broadcast(World);
        FWorldDelegates::OnWorldTickEnd.Broadcast(World, LEVELTICK_All, static_cast<float>(kLbStep));
        FlushRenderingCommands();
        Remember();
        return refused;
    }

    void Play(const FCase& item)
    {
        Heard.Reset();
        Ids.Reset();
        Now = Plays[0] = Plays[1] = Closed[0] = Closed[1] = 0;
        HandlerEvent = item.HandlerEvent;
        HandlerCall = item.HandlerCall;
        for (auto index = 0; index < 2; ++index) Place(item.Package, index);
        TArray<FString> report;
        auto wrong = false;
        for (const auto& step : item.Steps)
        {
            auto refused = false;
            if (step.Call.StartsWith(TEXT("frame:")))
                for (auto frame = FCString::Atoi(*step.Call.Mid(6)); frame > 0; --frame)
                {
                    ++Now;
                    Frame();
                }
            else if (step.Call.StartsWith(TEXT("late:")))
            {
                ++Now;
                refused = Frame(step.Call.Mid(5));
            }
            else
            {
                refused = Make(step.Call);
                if (!Heard.IsEmpty()) Heard.Add(TEXT("/"));
            }
            const auto* effect = Both[0].Get();
            const auto there = IsValid(effect);
            auto statistics = FLiberaEffectStatistics{};
            if (there) effect->GetStatistics(statistics);
            const auto found = TMap<FString, FString>{
                {TEXT("state"), State(0)},
                {TEXT("time"), FString::FromInt(there ? FMath::RoundToInt32(effect->GetEffectTime() * 60) : 0)},
                {TEXT("cpu"), FString::Printf(TEXT("%lld"), there ? statistics.CpuParticles : 0)},
                {TEXT("call"), refused ? TEXT("refused") : TEXT("ok")}, {TEXT("events"), FString::Join(Heard, TEXT(" "))}};
            Heard.Reset();
            for (const auto& field : kLbFields)
            {
                const auto& expected = step.Expected[field];
                if (expected != TEXT("-") && found[field] != expected)
                {
                    wrong = true;
                    report.Add(FString::Printf(TEXT("%s(%d) %s%s, %s: %s is '%s', not '%s'"), kLbTable, step.Line, *item.Name, bTask ? TEXT(" (on a task)") : TEXT(""),
                        *step.Call, *field, *found[field], *expected));
                }
            }
            report.Add(FString::Printf(TEXT("  found: do %s | %s time=%s cpu=%s%s | %s"), *step.Call, *found[TEXT("state")], *found[TEXT("time")], *found[TEXT("cpu")],
                refused ? TEXT(" refused") : TEXT(""), *found[TEXT("events")]));
        }
        if (wrong) Test.AddError(FString::Join(report, TEXT("\n")));
        for (const auto& effect : Both)
            if (effect.IsValid() && effect->GetOwner()) effect->GetOwner()->Destroy();
        for (auto frame = 0; frame < 2; ++frame) Frame();
    }
};
}

bool FLiberaPlaybackTableTest::RunTest(const FString&)
{
    using namespace LiberaPlaybackTableTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), directory)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFixedStepFixtures"));
    TArray<FString> lines;
    if (!TestTrue(TEXT("Read the table"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, kLbTable)))) return false;
    TArray<FCase> cases;
    for (auto index = 0; index < lines.Num(); ++index)
    {
        const auto line = lines[index].TrimStartAndEnd();
        if (line.IsEmpty() || line[0] == TEXT('#') || ReadLine(line, index + 1, cases)) continue;
        AddError(FString::Printf(TEXT("%s(%d): a line that this player does not know: %s"), kLbTable, index + 1, *line));
        return false;
    }
    if (!TestTrue(TEXT("The table has cases"), !cases.IsEmpty())) return false;

    AddExpectedError(TEXT("LIBERA FX|Libera Effect"), EAutomationExpectedErrorFlags::Contains, -1);
    auto* instance = NewObject<UGameInstance>(GEngine);
    instance->AddToRoot();
    instance->Init();
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto player = FPlayer{*this};
    player.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    player.World->SetGameInstance(instance);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(player.World);
        instance->Shutdown();
        instance->RemoveFromRoot();
    };
    auto files = FGameScene{*this};
    for (const auto* name : {TEXT("loop"), TEXT("short"), TEXT("brief"), TEXT("pair"), TEXT("forced")})
    {
        auto* asset = files.Read(FPaths::Combine(directory, FString::Printf(TEXT("playback-%s.lfxp"), name)));
        if (!asset) return false;
        player.Assets.Add(name, TStrongObjectPtr<ULiberaSpawnableAsset>(asset));
    }
    auto* globals = ULiberaGlobals::Get(player.World);
    if (!TestNotNull(TEXT("The globals of the game"), globals)) return false;
    const auto ear = TStrongObjectPtr<ULiberaFinishTestListener>(NewObject<ULiberaFinishTestListener>());
    ear->OnAnyState = [&player](int64 effect, int64 number, ELiberaStateSignalType type, ELiberaGoneReason reason)
    {
        static const TCHAR* const types[]{TEXT("gone"), TEXT("hidden"), TEXT("shown"), TEXT("paused"), TEXT("resumed")};
        static const TCHAR* const reasons[]{TEXT(""), TEXT(":ended"), TEXT(":stopped"), TEXT(":owner"), TEXT(":failed"), TEXT(":off")};
        player.Remember();
        if (const auto* play = player.Ids.Find(effect); play && number == 0)
            player.Hear(play->Effect, TEXT(""), FString(types[static_cast<int32>(type)]) + reasons[static_cast<int32>(reason)], play->Number);
    };
    globals->OnStateSignal.AddDynamic(ear.Get(), &ULiberaFinishTestListener::HearState);
    for (const auto task : {false, true})
    {
        player.bTask = task;
        for (const auto& item : cases)
            if (!item.bAbsent) player.Play(item);
    }
    globals->OnStateSignal.RemoveAll(ear.Get());
    return !HasAnyErrors();
}
#endif
