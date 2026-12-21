#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "LiberaRenderViewsComponent.generated.h"

class FSceneView;
class UCameraComponent;
class USceneComponent;

/**
 * #128 per-view drawing (docs/design/camera-views.md "Drawing per view"): the Render Views a camera draws. Add it to
 * the actor a view looks through: the player's view target (a Camera Actor or the pawn that holds the camera), or a
 * Scene Capture actor (minimap, mirror). An actor without it draws only Game. An actor with it draws exactly the
 * listed views ("Game" may be one of them). A camera that an effect maps to a view with SetCameraView or MenuCamera
 * also draws that view.
 */
UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Render Views"))
class LIBERARUNTIMEFORUNREAL_API ULiberaRenderViewsComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    /** The Render View names this actor's views draw (letters, digits or '_', up to 32). Empty = Game. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Runtime|Render Views")
    TArray<FName> Views;

protected:
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
};

namespace LiberaRenderViewSetup
{
/** Game thread, before a view renders (the Libera view extension's SetupView): hides from View every Libera scope
    whose Render View the view's camera does not draw (LiberaRenderViewTokens.h), and logs once a Render View that no
    view of World drew for several seconds. */
LIBERARUNTIMEFORUNREAL_API void Apply(const UWorld* World, FSceneView& View);
/** The view names the view's camera draws, comma separated (empty = Game only). */
LIBERARUNTIMEFORUNREAL_API FString NamesOf(const UWorld* World, const FSceneView& View);
/** A component that looks through View for scopes that draw View (not Game): a camera or scene capture of an actor
    tagged with it, else null. Used as the evaluation camera of such scopes. */
LIBERARUNTIMEFORUNREAL_API USceneComponent* TaggedCamera(const UWorld* World, FName View);
}
