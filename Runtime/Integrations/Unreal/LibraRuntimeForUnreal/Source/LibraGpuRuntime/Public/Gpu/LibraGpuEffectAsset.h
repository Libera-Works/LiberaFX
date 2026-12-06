#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "LibraGpuRibbonDelivery.h"
#include "LibraGpuEffectAsset.generated.h"

class UAssetImportData;
class UTexture2D;

UENUM(BlueprintType)
enum class ELibraGpuExecutionMode : uint8
{
    GpuRegisterInterpreter
};

UENUM(BlueprintType)
enum class ELibraGpuBillboardBlend : uint8
{
    Alpha,
    Additive
};

USTRUCT()
struct FLibraGpuKernelPacket
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    bool bUpdate = false;

    UPROPERTY()
    TArray<uint8> Bytes;
};

USTRUCT()
struct FLibraGpuTextureBinding
{
    GENERATED_BODY()

    UPROPERTY()
    FString Id;

    UPROPERTY()
    TObjectPtr<UTexture2D> Texture;

    UPROPERTY()
    bool bBuiltinWhite = false;

    UPROPERTY()
    bool bFlowMap = false;
    UPROPERTY()
    uint32 FlowEncoding = 0;
    UPROPERTY()
    bool bGeneratedPlaneCoordinates = false;

    // Field2D slot (#82): samples its provider's FieldOutput on the producer plane.
    UPROPERTY()
    bool bField = false;
    // Channel | outOfBounds << 4 | nearest << 8, identical to the packet's Integer0.
    UPROPERTY()
    uint32 FieldEncoding = 0;
    // Components of the sampled value (1 scalar, 2 in-plane vector, 3 vector on the plane).
    UPROPERTY()
    uint32 FieldComponents = 0;

    UPROPERTY()
    FString GeneratedProducerNodeId;

    UPROPERTY()
    FString GeneratedOutputId;

    bool IsGenerated() const { return !GeneratedProducerNodeId.IsEmpty(); }
};

USTRUCT()
struct FLibraGpuFlowStep
{
    GENERATED_BODY()
    UPROPERTY()
    bool bSpriteAnimation = false;
    UPROPERTY()
    int32 SpritePartCount = 0;
    UPROPERTY()
    TArray<float> SpriteValues;

    UPROPERTY()
    FString Kind;

    UPROPERTY()
    FGuid RendererId;

    UPROPERTY()
    int32 Index = INDEX_NONE;

    UPROPERTY()
    FString Id;

    UPROPERTY()
    ELibraGpuBillboardBlend BillboardBlend = ELibraGpuBillboardBlend::Alpha;

    UPROPERTY()
    float SizeScale = 1;

    // Compiled Render Graph of a RenderSprite step: Render-stage register packet and the
    // float offsets of its Sprite contract outputs in the per-particle output row.
    UPROPERTY()
    TArray<uint8> RenderPacket;

    UPROPERTY()
    int32 RenderStride = 0;

    UPROPERTY()
    int32 RenderPositionSlot = 0;

    UPROPERTY()
    int32 RenderRightSlot = 0;

    UPROPERTY()
    int32 RenderUpSlot = 0;

    UPROPERTY()
    int32 RenderSizeSlot = 0;

    UPROPERTY()
    int32 RenderColorSlot = 0;
};

// W6-3: this program's particles are a World Field source with these tags. While a Collect Libra
// Particles Field takes them, the runtime reduces the particles on the GPU to Slots coarse cells
// of size Cell (LibraGpuFieldReduce.usf) and reads the table back asynchronously.
USTRUCT()
struct FLibraGpuFieldSource
{
    GENERATED_BODY()
    UPROPERTY() TArray<FString> Tags;
    UPROPERTY() float Cell = 0.5f;
    UPROPERTY() int32 Slots = 0; // 0: not a source
    bool IsSource() const { return Slots > 0 && !Tags.IsEmpty(); }
};

// W6-2: a Ribbon Draw of this program's particles. The runtime builds the Trail / Chain / Radial
// strips from the particle buffer on the GPU (LibraGpuTopologyBuild.usf) and draws them with one
// indirect draw (LibraGpuTopologyDraw.usf). Rule: 0 chain, 1 trail, 2 radial (LIBRA_RIBBON_TOPOLOGY_*).
USTRUCT()
struct FLibraGpuTopologyDraw
{
    GENERATED_BODY()
    UPROPERTY() FGuid NodeId;
    UPROPERTY() uint32 Rule = 0;
    UPROPERTY() uint32 TrailPoints = 0;
    UPROPERTY() float MaxAge = 0;
    UPROPERTY() float MaxSegment = 0;
    UPROPERTY() float TailWidth = 1;
    UPROPERTY() float TailAlpha = 1;
    UPROPERTY() float MinDistance = 0;
    UPROPERTY() uint32 Subdivisions = 1;
    UPROPERTY() FVector3f Center = FVector3f::ZeroVector;
    UPROPERTY() float Width = 1;
    UPROPERTY() FLinearColor Tint = FLinearColor::White;
    UPROPERTY() bool bCameraFacing = true;
    UPROPERTY() bool bCrossRibbon = false;
    UPROPERTY() FVector3f Up = FVector3f(0, 1, 0);
    UPROPERTY() bool bRepeat = false;
    UPROPERTY() float RepeatLength = 1;
    UPROPERTY() bool bAdditive = false;
    UPROPERTY() float SizeScale = 1;
    // Null draws with the built-in white texture.
    UPROPERTY() TObjectPtr<UTexture2D> Texture;
    uint32 Planes() const { return bCrossRibbon ? 2u : 1u; }
    // Worst-case built points: a trail's history plus its head, two per radial line, one per chain point.
    uint32 PointCapacity(int32 capacity) const
    {
        return uint32(capacity) * (Rule == 1 ? TrailPoints + 1 : Rule == 2 ? 2u : 1u);
    }
};

UCLASS(BlueprintType)
class LIBRAGPURUNTIME_API ULibraGpuEffectAsset : public UDataAsset
{
    GENERATED_BODY()

public:
    float GetAuthoredSpawnRate() const { return AuthoredSpawnRate; }
    bool HasDynamicSpawnRate() const { return bDynamicSpawnRate; }
    static constexpr int32 MaximumBundleBytes = 16 * 1024 * 1024;
    static constexpr int32 MaximumRegisters = 256;
    static constexpr uint64 MaximumGpuBytes = 256ull * 1024 * 1024;

    // Import is transactional: no field changes unless the whole bundle validates.
    bool ImportBundle(const FString& json, FString& error);
    // Private decoder only. Caller-supplied expected IDs must come from the
    // owning package/project, NOT from the descriptor being decoded.
    // This does not resolve/approve materials or enable playback.
    bool ImportPrivateRibbonDelivery(const FString& json, const FGuid& expectedProject,
        const FGuid& expectedSystem, FString& error);
    bool ImportPrivateRibbonPair(const FString& json, const FString& manifest,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error);
    // Diagnostic-only LFXP v8. No authored material/binding is present or loaded.
    bool ImportRibbonDiagnosticPackage(const TArray<uint8>& bytes, const FString& manifest,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error);
    bool IsRibbonDiagnostic() const { return bPrivateRibbonDelivery && PrivateRibbonDelivery.bDiagnosticOnly; }
    bool ImportRibbonCookedPackage(const TArray<uint8>& bytes, const FString& manifest,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error);
    bool IsRibbonCookedPackage() const { return bPrivateRibbonDelivery && PrivateRibbonDelivery.bCookedCarrier; }
    bool CopyPrivateRibbonPairFrom(const ULibraGpuEffectAsset& source,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error);
    UPROPERTY(VisibleAnywhere, Category = "Private GPU Ribbon | Import evidence (NOT approval)")
    FString ImportedRibbonIdentities;
    UPROPERTY(VisibleAnywhere, Category = "Private GPU Ribbon | Import evidence (NOT approval)")
    FString ImportedRibbonDeliverySha256;
    UPROPERTY(VisibleAnywhere, Category = "Private GPU Ribbon | Import evidence (NOT approval)")
    FString ImportedRibbonCompanionSha256;
    bool ValidatePrivateRibbonManifest(FString& error) const;
    FString GetPrivateRibbonManifestSha256() const;
    // Caller outer is validated, but scratch snapshots live in TransientPackage:
    // their destruction must not pre-revoke the caller/world's live scopes.
    ULibraGpuEffectAsset* CreatePrivateRibbonSnapshot(UObject* outer, const FGuid& expectedProject,
        const FGuid& expectedSystem, FString& error) const;
    FString GetPrivateRibbonDeliverySha256() const;
#if WITH_EDITOR
    void PreEditChange(FProperty* propertyAboutToChange) override;
    void PreEditUndo() override;
#endif
    void BeginDestroy() override;
    const FLibraGpuRibbonDelivery* GetPrivateRibbonDelivery() const
    {
        return bPrivateRibbonDelivery ? &PrivateRibbonDelivery : nullptr;
    }
    bool ValidateProgram(FString& error) const;
    static ULibraGpuEffectAsset* CreateInMemory(UObject* outer, const FString& bundleJson, FString& error);
#if WITH_EDITOR
    virtual EDataValidationResult IsDataValid(FDataValidationContext& context) const override;
#endif

    UFUNCTION(BlueprintPure, Category = "Libra GPU")
    int32 GetCapacity() const { return Capacity; }
    uint32 GetCustomFloatStride() const;

    UFUNCTION(BlueprintPure, Category = "Libra GPU")
    ELibraGpuExecutionMode GetExecutionMode() const { return ELibraGpuExecutionMode::GpuRegisterInterpreter; }

    const TArray<FLibraGpuKernelPacket>& GetKernels() const { return Kernels; }
    const TArray<FLibraGpuFlowStep>& GetFlow() const { return Flow; }
    const TArray<FLibraGpuTextureBinding>& GetTextures() const { return Textures; }
    const TArray<FLibraGpuTopologyDraw>& GetTopologyDraws() const { return TopologyDraws; }
    const FLibraGpuFieldSource& GetFieldSource() const { return FieldSource; }
    const FString& GetContentHash() const { return ContentHash; }
    const FString& GetSourceHash() const { return SourceHash; }

#if WITH_EDITORONLY_DATA
    UPROPERTY(VisibleAnywhere, Instanced, Category = "Import Settings")
    TObjectPtr<UAssetImportData> AssetImportData;
#endif

private:
    bool ImportPrivateRibbonInternal(const FString& json, const FString* manifest,
        const FGuid& expectedProject, const FGuid& expectedSystem, FString& error,
        const TArray<uint8>* diagnosticPackage = nullptr, const TArray<uint8>* cookedPackage = nullptr,
        uint32 planes = 1, bool widthProfile = false, bool trail = false);
    bool ImportBundleInternal(const FString& json, const FLibraGpuRibbonDelivery* ribbon, FString& error);

    UPROPERTY()
    bool bPrivateRibbonDelivery = false;
    UPROPERTY()
    FLibraGpuRibbonDelivery PrivateRibbonDelivery;
    UPROPERTY()
    FString PrivateRibbonJson;
    UPROPERTY()
    FString PrivateRibbonManifest;
    UPROPERTY()
    TArray<uint8> RibbonDiagnosticPackage;
    UPROPERTY()
    TArray<uint8> RibbonCookedPackage;

    UPROPERTY()
    int32 Capacity = 0;
    UPROPERTY()
    float AuthoredSpawnRate = -1;
    UPROPERTY()
    bool bDynamicSpawnRate = false;

    UPROPERTY()
    FString CanonicalJson;

    UPROPERTY()
    FString OptimizedSourceExport;

    UPROPERTY()
    FString ContentHash;

    UPROPERTY()
    FString SourceHash;

    UPROPERTY()
    TArray<FLibraGpuKernelPacket> Kernels;

    UPROPERTY()
    TArray<FLibraGpuFlowStep> Flow;

    UPROPERTY()
    TArray<FLibraGpuTextureBinding> Textures;

    UPROPERTY()
    TArray<FLibraGpuTopologyDraw> TopologyDraws;

    UPROPERTY()
    FLibraGpuFieldSource FieldSource;
};
