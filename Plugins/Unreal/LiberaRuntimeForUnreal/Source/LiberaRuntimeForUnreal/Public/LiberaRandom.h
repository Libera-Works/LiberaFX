#pragma once

#include "CoreMinimal.h"
#include "LiberaRuntimeTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "LiberaRandom.generated.h"

/** Where the random numbers of the game's effects are now. Put it into a save game or a replay and set it again: from there on
    the effects look the same. */
USTRUCT(BlueprintType)
struct FLiberaRandomState
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "Libera Runtime|Random")
    int64 GameSeed = 0;
    /** How many seeds the shared source has given since the game seed was set. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "Libera Runtime|Random")
    int64 Counter = 0;
    /** The same for Truly Random plays while Repeat Everything is on. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "Libera Runtime|Random")
    int64 RepeatedCounter = 0;
};

/** #416 (docs/design/game-seed.md §4): the shared source of random numbers, one for each running game. An effect whose Use Seed is
    off and whose Random from is Shared takes the next seed at the Play call that starts it. No other effect takes one, and neither
    does a placed effect with Override Seed. So the same game seed and the same plays in the same order give the same looks. A
    game that sets no seed always starts from the same one. Game thread. */
UCLASS(meta = (DisplayName = "Libera Random"))
class LIBERARUNTIMEFORUNREAL_API ULiberaRandom final : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    ULiberaRandom();

    /** The one of the game that this object is in; null in the editor and in its previews. */
    static ULiberaRandom* Get(const UObject* WorldContext);

    /** Starts from this seed (0 to 4294967295): at the start of a match, a level or a replay, before the first effect plays. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Random")
    ELiberaRuntimeResult SetGameSeed(int64 Seed);

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Random")
    FLiberaRandomState GetState() const;
    /** Goes on from a state of before. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Random")
    ELiberaRuntimeResult SetState(FLiberaRandomState State);

    /** On: Truly Random plays come from the game seed too, so that a recording or a bug repeats completely. They still do not
        move the shared source. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Random")
    void SetRepeatEverything(bool bRepeat);
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Random")
    bool IsRepeatingEverything() const { return bRepeatEverything; }

    /** For the plugin: the seed of a play that starts now. World without a running game: 0 for Shared. */
    static uint32 NextShared(const UObject* WorldContext);
    static uint32 NextTrulyRandom(const UObject* WorldContext);

private:
    uint32 GameSeed;
    uint32 Counter = 0;
    uint32 RepeatedCounter = 0;
    bool bRepeatEverything = false;
};
