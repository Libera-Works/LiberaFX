#pragma once
#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "liberafx/engine/Host/LbStage.h"

class ULiberaGlobals;
class ULiberaEffectComponent;
class ULiberaSpawnableComponent;

/** #574 (docs/design/playback-object.md): the playback of a running game. Core's Stage knows who plays and says what the game is told
    and in which order; this calls the handlers. One for each game (ULiberaGlobals::Stage); a world without a game has its own
    (LiberaSharedEffects::StageOf). Game thread. */
class FLiberaStage final : public TSharedFromThis<FLiberaStage>
{
public:
    static TSharedPtr<FLiberaStage> Create(ULiberaGlobals* game); // null: no memory
    // A player's user is its component: a weak pointer in 64 bits, so a component that is gone is not found any more.
    static uint64 User(const ULiberaEffectComponent& component);
    static ULiberaEffectComponent* Component(uint64 user);
    static ULiberaSpawnableComponent* Play(uint64 user); // what it plays

    const std::shared_ptr<liberafx::Stage>& Native() const { return Stage; }
    void Listen(); // before a frame and before a play begins or ends: does the game hear State Signals?
    void ApplyScopes(liberafx::Player* only = nullptr); // the instances that began or ended, to what draws them; only: Stage::scopes
    void Tell(); // after the drawing; a handler may do anything
    bool IsTelling() const { return bTelling; }
    // The component of this player goes, and its waiting Signals with it. In a handler the player itself stays until the frame is
    // told, as in the other engines, where the object does: its Gone comes with the next frame.
    void Leave(liberafx::Player* player);
    void FrameIsTold(); // after endFrame
    void End(); // the game is over: nobody is told anything any more

    // Of the event that is with its handlers; NotReady for any other.
    ELiberaRuntimeResult GetEventProperty(const FLiberaGameIoEvent& event, const FString& name, TArray<double>& values) const;
    ELiberaRuntimeResult GetEventPropertyInWorld(const FLiberaGameIoEvent& event, const FString& name, ELiberaSpatialValueKind kind,
        TArray<double>& world) const;

    TSet<TWeakObjectPtr<ULiberaEffectComponent>> Playing; // only walked while the game hears State Signals

private:
    std::shared_ptr<liberafx::Stage> Stage;
    std::shared_ptr<liberafx::StateSignals> States; // null without a game
    TWeakObjectPtr<ULiberaGlobals> Game;
    liberafx::CoordinateBasis Basis; // of the event's sender
    int64 LastDelivery = 0, CurrentDelivery = 0;
    TArray<TUniquePtr<liberafx::Player>> Leaving;
    TArray<liberafx::StageScopeChange> Changes; // the room of ApplyScopes
    bool bTelling = false, bEnded = false;
};
