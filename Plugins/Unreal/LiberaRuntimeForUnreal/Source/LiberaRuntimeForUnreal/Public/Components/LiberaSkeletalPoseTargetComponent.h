#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LiberaSkeletalPoseTargetComponent.generated.h"

class USkeletalMeshComponent;
class USkeletalMesh;
class AActor;

struct LIBERARUNTIMEFORUNREAL_API FLiberaSkeletalPoseRegistration
{
    FString Key;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    TWeakObjectPtr<ULiberaSkeletalPoseTargetComponent> Provider;
    uint64 RegistryGeneration = 0;
    uint64 TargetGeneration = 0;
    TWeakObjectPtr<USkeletalMesh> MeshAsset;
    bool bHasProvider = false;
};

UCLASS(ClassGroup = (Libera), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Skeletal Pose Target"))
class LIBERARUNTIMEFORUNREAL_API ULiberaSkeletalPoseTargetComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    ULiberaSkeletalPoseTargetComponent();

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera FX|SOURCE")
    TObjectPtr<USkeletalMeshComponent> SkeletalMesh;

    // Empty disables registration. This is an explicit key, not an actor or bone name lookup.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Libera FX|SOURCE")
    FString RegistrationKey;

    virtual void OnRegister() override;
    virtual void OnUnregister() override;

    static bool RegisterTarget(const FString& key, USkeletalMeshComponent* mesh,
        FLiberaSkeletalPoseRegistration& outRegistration,
        ULiberaSkeletalPoseTargetComponent* provider = nullptr);
    static void UnregisterTarget(const FLiberaSkeletalPoseRegistration& registration);
    static bool ResolveOwnerTarget(AActor* owner, FLiberaSkeletalPoseRegistration& outRegistration);
    static bool ResolveKeyTarget(const FString& key, FLiberaSkeletalPoseRegistration& outRegistration);
    static bool IsCurrent(const FLiberaSkeletalPoseRegistration& registration);
    static uint64 TargetGeneration(USkeletalMeshComponent* mesh);
    static void InvalidateTarget(USkeletalMeshComponent* mesh);
    bool GetRegistration(FLiberaSkeletalPoseRegistration& outRegistration) const;

private:
    FLiberaSkeletalPoseRegistration Registration;
    bool bHasRegistration = false;
};
