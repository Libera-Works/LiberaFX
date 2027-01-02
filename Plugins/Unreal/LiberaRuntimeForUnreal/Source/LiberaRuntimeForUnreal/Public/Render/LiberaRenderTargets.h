#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"

#include "LiberaRenderTargets.generated.h"

class FLiberaRenderTargetRegistry;
class ULiberaProjectAsset;

/** Pixel format of a render target slot's per-view texture (the game's choice; a material's RGBA is narrowed by it). */
UENUM(BlueprintType)
enum class ELiberaRenderTargetFormat : uint8
{
    /** Two 16-bit float channels (R, G): enough for signed UV offsets (Distortion). */
    RG16F,
    /** Four 16-bit float channels. */
    RGBA16F,
    /** Four 8-bit unsigned normalized channels (0..1 only). */
    RGBA8
};

/** One render target slot of the project (docs/design/post-process.md §1.3): the definitions the editor's project
    settings hold, or the default one, Distortion. */
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaRenderTargetSlotDefinition
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FName Name;

    /** "Add", "Max", "Alpha" or "Multiply" (a renderer may override it per draw). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FString Blend;

    /** The value at the start of each view (RGBA). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FLinearColor Clear = FLinearColor::Transparent;

    /** "EveryFrame" (cleared at the start of every view) or "InUse" (each view keeps its texture while any renderer
        draws into the slot; when none does, it is cleared once). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FString ClearMode = TEXT("EveryFrame");

    /** Fragments behind the scene depth are discarded. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    bool bDepthTest = true;

    /** Channels a material author fills (labels of R, G, B, A are not empty). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    int32 UsedChannels = 4;

    /** The format of the auto-created texture: enough for the used channels. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    ELiberaRenderTargetFormat Format = ELiberaRenderTargetFormat::RGBA16F;
};

/** Project Settings > Plugins > Libera Render Targets. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Libera Render Targets"))
class LIBERARUNTIMEFORUNREAL_API ULiberaRenderTargetSettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** What the project's games need of its settings: the render target slots when they differ from the default ones, and the globals (Global
        Game I/O). Import the LIBERA editor's project.lfxsettings into the Content
        Browser and choose the asset here. Reimport it after a change. The plugin cooks it and loads it when the game starts. None, or a
        project file without a slot list: the default slots (Distortion). */
    UPROPERTY(Config, EditAnywhere, Category = "Render Targets")
    TSoftObjectPtr<ULiberaProjectAsset> ProjectAsset;

    /** Convenience for samples and prototypes: each world registers every slot at start, as a per-view texture of
        the view's size (RG16F when the slot uses only R and G, else RGBA16F). Turn it off to register slots
        yourself (ULiberaRenderTargetSubsystem); an unbound slot skips its renderers. */
    UPROPERTY(Config, EditAnywhere, Category = "Render Targets")
    bool bAutoCreateDefaultSlots = true;

#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
};

/** The project's slot definitions (the settings' Project Asset, else the default slots of Core). A game loads them when it starts;
    an asset that is missing or cannot be used gives the default slots and logs an error. */
LIBERARUNTIMEFORUNREAL_API const TArray<FLiberaRenderTargetSlotDefinition>& GetLiberaRenderTargetSlots();

/** Game thread: replaces the process's slot list (a list that comes another way, and tests; ReadLiberaRenderTargetSlots makes it). Every
    world has the new list at once: what the game bound to a slot that is still there stays. Packages are checked against it when they load. */
LIBERARUNTIMEFORUNREAL_API void SetLiberaRenderTargetSlots(TArray<FLiberaRenderTargetSlotDefinition> Slots);

/** The slots of a block that ULiberaProjectAsset holds or `LiberaFxConverter slots` writes, for this version of LIBERA FX. No bytes at all
    give the default slots. False with OutError on anything else, such as JSON or a block of another version. */
LIBERARUNTIMEFORUNREAL_API bool ReadLiberaRenderTargetSlots(TConstArrayView<uint8> Block, TArray<FLiberaRenderTargetSlotDefinition>& OutSlots,
    FString& OutError);

#if WITH_EDITOR
/** Game thread: takes the slots of the settings' Project Asset again, after an import or a change of the settings. */
LIBERARUNTIMEFORUNREAL_API void ReloadLiberaRenderTargetSlots();
#endif

/** A blend name ("Add", "Max", "Alpha", "Multiply") as the render-thread blend index, or -1 when unknown. */
LIBERARUNTIMEFORUNREAL_API int8 LiberaRenderTargetBlendIndex(const FString& Blend);

/**
 * Render targets at runtime (docs/design/post-process.md §1.3, §2.1): the runtime, not an effect, owns the textures.
 * Register a texture per slot name; renderers under a Render Texture target draw into it with the slot's blend and
 * depth test after translucency, cleared each view (In Use slots: kept while drawn into), then the materials of the post process can read it (Distortion:
 * the module of that name). An unbound slot skips its renderers (not an error).
 */
UCLASS()
class LIBERARUNTIMEFORUNREAL_API ULiberaRenderTargetSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    /** Binds a slot to a per-view texture the runtime allocates from the render target pool for every view:
        Format, and ResolutionScale (0.0625..1) of the view's size. False for an unknown slot. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Render Targets")
    bool RegisterRenderTargetFormat(FName Slot, ELiberaRenderTargetFormat Format = ELiberaRenderTargetFormat::RGBA16F,
        float ResolutionScale = 1.0f);

    /** Binds a slot to a game texture: every view draws the slot at the view's size in Texture's format and copies
        (resamples) it into Texture afterwards, so game materials can read it. With several views Texture holds the last
        one. False for an unknown slot or no texture. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Render Targets")
    bool RegisterRenderTarget(FName Slot, UTextureRenderTarget2D* Texture);

    /** Unbinds a slot (also one the auto-created defaults bound): its renderers are skipped. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Render Targets")
    void UnregisterRenderTarget(FName Slot);

    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Render Targets")
    bool IsRenderTargetBound(FName Slot) const;

    /** The project's slot names, in definition order. */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Render Targets")
    TArray<FName> GetSlotNames() const;

    /** Slots that playing effects draw into but nothing is bound to (debugging: their renderers are skipped). */
    UFUNCTION(BlueprintPure, Category = "Libera Runtime|Render Targets")
    TArray<FName> GetUnboundSlotsInUse() const;

    /** #526: something draws into a bound slot that the module Distortion reads. */
    bool DrawsDistortion() const;

    /** #525: the texture of that slot keeps B, what stands in front of the distortion. */
    bool KeepsFront() const;

    /** The world's draw registry (render-thread half); null before Initialize. */
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> GetRegistry() const { return Registry; }

    static ULiberaRenderTargetSubsystem* Find(const UWorld* World);

    /** The list of slots is another one: bindings of slots that are gone end, and new slots get their own. */
    void UseSlots();

private:
    struct FBinding
    {
        ELiberaRenderTargetFormat Format = ELiberaRenderTargetFormat::RGBA16F;
        float Scale = 1.0f;
        // Kept alive while bound: the render thread copies into its resource.
        TStrongObjectPtr<UTextureRenderTarget2D> Texture;
        bool bAutomatic = false; // made for the slot, not by the game
    };
    void PublishBindings();

    TMap<FName, FBinding> Bindings;
    TSet<FName> Known; // the slots of the list in use: one that the game has unbound stays so
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> Registry;
};
