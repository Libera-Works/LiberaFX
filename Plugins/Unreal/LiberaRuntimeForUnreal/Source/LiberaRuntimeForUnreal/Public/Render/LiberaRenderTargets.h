#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/StrongObjectPtr.h"

#include "LiberaRenderTargets.generated.h"

class FLiberaRenderTargetRegistry;
class UTextureRenderTarget2D;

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
    settings hold, shipped with the plugin as Resources/RenderTargets.json (the default list) or set per project. */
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
        draws into the slot; when none does, it is cleared once and the consumer stops). */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FString ClearMode = TEXT("EveryFrame");

    /** Fragments behind the scene depth are discarded. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    bool bDepthTest = true;

    /** The post-process material that reads the slot (builtin:distortion-composite), or empty. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    FString Consumer;

    /** Channels a material author fills (labels of R, G, B, A are not empty), for the auto-created format. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime|Render Targets")
    int32 UsedChannels = 4;
};

/** Project Settings > Plugins > Libera Render Targets. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Libera Render Targets"))
class LIBERARUNTIMEFORUNREAL_API ULiberaRenderTargetSettings final : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** The project's slot list when it differs from the plugin's defaults: the editor's project.lfxsettings (its
        "renderTargetSlots"), a RenderTargets.json (an object with "defaultSlots", as the plugin's
        Resources/RenderTargets.json) or a slot array. Relative paths are relative to the project directory. Empty = the plugin's default list. */
    UPROPERTY(Config, EditAnywhere, Category = "Render Targets")
    FFilePath SlotDefinitions;

    /** Convenience for samples and prototypes: each world registers every slot at start, as a per-view texture of
        the view's size (RG16F when the slot uses only R and G, else RGBA16F). Turn it off to register slots
        yourself (ULiberaRenderTargetSubsystem); an unbound slot skips its renderers and its consumer. */
    UPROPERTY(Config, EditAnywhere, Category = "Render Targets")
    bool bAutoCreateDefaultSlots = true;
};

/** The project's slot definitions (the settings' file, else the plugin's Resources/RenderTargets.json). Loaded once
    per process; an unreadable or invalid file leaves the list empty and logs an error. */
LIBERARUNTIMEFORUNREAL_API const TArray<FLiberaRenderTargetSlotDefinition>& GetLiberaRenderTargetSlots();

/** Game thread: replaces the process's slot list (tools and tests; parse it with ParseLiberaRenderTargetSlots). Worlds
    created afterwards bind and draw the new list; packages are checked against it when they load. */
LIBERARUNTIMEFORUNREAL_API void SetLiberaRenderTargetSlots(TArray<FLiberaRenderTargetSlotDefinition> Slots);

/** Parses a slot list (project.lfxsettings "renderTargetSlots", RenderTargets.json "defaultSlots", or a slot array). False with Error on invalid
    data (the editor's rules: at most 8 slots, unique names, Add / Max / Alpha / Multiply, EveryFrame / InUse, four
    channels, finite clear). */
LIBERARUNTIMEFORUNREAL_API bool ParseLiberaRenderTargetSlots(const FString& Json, TArray<FLiberaRenderTargetSlotDefinition>& OutSlots,
    FString& OutError);

/** A blend name ("Add", "Max", "Alpha", "Multiply") as the render-thread blend index, or -1 when unknown. */
LIBERARUNTIMEFORUNREAL_API int8 LiberaRenderTargetBlendIndex(const FString& Blend);

/**
 * Render targets at runtime (docs/design/post-process.md §1.3, §2.1): the runtime, not an effect, owns the textures.
 * Register a texture per slot name; renderers under a Render Texture target draw into it with the slot's blend and
 * depth test after translucency, cleared each view (In Use slots: kept while drawn into), then the slot's consumer runs (Distortion: the composite
 * resamples the scene colour). An unbound slot skips its renderers and its consumer (not an error).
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
        one. The slot's consumer still runs per view. False for an unknown slot or no texture. */
    UFUNCTION(BlueprintCallable, Category = "Libera Runtime|Render Targets")
    bool RegisterRenderTarget(FName Slot, UTextureRenderTarget2D* Texture);

    /** Unbinds a slot (also one the auto-created defaults bound): its renderers and consumer are skipped. */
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

    /** The world's draw registry (render-thread half); null before Initialize. */
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> GetRegistry() const { return Registry; }

    static ULiberaRenderTargetSubsystem* Find(const UWorld* World);

private:
    struct FBinding
    {
        ELiberaRenderTargetFormat Format = ELiberaRenderTargetFormat::RGBA16F;
        float Scale = 1.0f;
        // Kept alive while bound: the render thread copies into its resource.
        TStrongObjectPtr<UTextureRenderTarget2D> Texture;
    };
    void PublishBindings();

    TMap<FName, FBinding> Bindings;
    TSharedPtr<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe> Registry;
};
