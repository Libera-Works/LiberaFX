#pragma once

#include "CoreMinimal.h"
#include "LiberaClip.generated.h"

class UAnimMontage;
class UAnimSequenceBase;
class USkeletalMeshComponent;

/** #370: why an effect on a range of an animation got its end. The names are the same in every engine. */
UENUM(BlueprintType)
enum class ELiberaClipEndReason : uint8
{
    /** The engine does not say. Never a guess. */
    Unknown = 0,
    /** The animation played to the end of the range. */
    ReachedEnd = 1,
    /** The animation ended in its normal way and faded out before the end of the range. */
    BlendingOut = 2,
    /** Somebody stopped it: another montage took the group, or the game called stop. */
    Interrupted = 3,
    /** The animation goes on somewhere else: another section, a new position. */
    Jumped = 4,
    /** The mesh, its actor or its world is going away. */
    OwnerGone = 5
};

/** What an effect on a range of an animation starts with. */
USTRUCT(BlueprintType)
struct FLiberaClipBegin
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<USkeletalMeshComponent> Mesh;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<UAnimSequenceBase> Animation;

    /** The montage that plays, if any. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<UAnimMontage> Montage;

    /** The length of the range, in seconds of the animation. 0 for a notify without a range. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    float Duration = 0;

    /** How far inside the range the animation began, in seconds: more than 0 after a jump into the range. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    float Offset = 0;
};

/** How the range of an effect ended. */
USTRUCT(BlueprintType)
struct FLiberaClipEnd
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    ELiberaClipEndReason Reason = ELiberaClipEndReason::Unknown;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<UAnimSequenceBase> Animation;

    /** The montage that played, if any. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<UAnimMontage> Montage;

    /** From 0 to 1 in the range, at its last evaluation. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    float Progress = 0;

    /** Another montage of the same group plays now. */
    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    bool bReplaced = false;

    UPROPERTY(BlueprintReadOnly, Category = "Libera Runtime")
    TObjectPtr<UAnimMontage> ReplacedBy;
};

/** Where an animation plays an effect. */
USTRUCT(BlueprintType)
struct LIBERARUNTIMEFORUNREAL_API FLiberaClipPlace
{
    GENERATED_BODY()

    /** The bone or socket of the mesh. None: the mesh itself. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect", meta = (AnimNotifyBoneName = "true"))
    FName Socket;

    /** The effect follows the socket. Off: it stays where it began. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    bool bAttached = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    FRotator Rotation = FRotator::ZeroRotator;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Effect")
    FVector Scale = FVector::OneVector;
};
