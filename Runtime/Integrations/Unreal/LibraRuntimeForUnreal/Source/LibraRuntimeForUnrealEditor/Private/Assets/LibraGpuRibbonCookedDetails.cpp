#include "LibraGpuRibbonCookedDetails.h"
#include "LibraGpuRibbonCookedFactory.h"
#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Components/LibraEffectComponent.h"
#include "Gpu/LibraGpuRibbonPlacement.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Input/SButton.h"
#include "Misc/MessageDialog.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "GameFramework/Actor.h"

TSharedRef<IDetailCustomization> FLibraGpuRibbonCookedDetails::MakeInstance()
{
    return MakeShared<FLibraGpuRibbonCookedDetails>();
}

void FLibraGpuRibbonCookedDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    if (objects.Num() != 1)
    {
        return;
    }
    const auto source = TWeakObjectPtr<ULibraGpuRibbonCookedAsset>(Cast<ULibraGpuRibbonCookedAsset>(objects[0].Get()));
    if (!source.IsValid())
    {
        return;
    }
    auto& category = builder.EditCategory(TEXT("Experimental cooked GPU Ribbon"));
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "CookedRegisterSearch", "Register trusted cooked GPU material"))
        .WholeRowContent()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "CookedRegister", "Register independently trusted cooked pair + material..."))
            .ToolTipText(NSLOCTEXT("LibraGpuRibbon", "CookedRegisterTip", "Project owner action. Choose a separately trusted exact v9/v11/v13/v15 pair and exact restricted base UMaterial or constant instance (scalar/vector/Texture2D overrides, no static permutations). Explicitly approve immutable cooked parameters/parents/code lifetime. Private Trail v15 is source-only and unverified. No UUID/SHA transcription or automatic provenance claim."))
            .OnClicked_Lambda([source]()
            {
                if (!source.IsValid() || !GEditor || GEditor->PlayWorld)
                {
                    return FReply::Handled();
                }
                const auto options = TStrongObjectPtr<ULibraGpuRibbonCookedFactory>(NewObject<ULibraGpuRibbonCookedFactory>());
                if (options->ConfigureProperties() && source.IsValid())
                {
                    const auto transaction = FScopedTransaction(NSLOCTEXT("LibraGpuRibbon", "CookedRegisterUndo", "Register trusted cooked GPU Ribbon owner"));
                    auto error = FString{};
                    if (!options->RegisterTrustedArtifact(*source.Get(), error))
                    {
                        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(error));
                    }
                }
                return FReply::Handled();
            })
        ];
    category.AddCustomRow(NSLOCTEXT("LibraGpuRibbon", "CookedPlaceSearch", "Configure existing Libra Effect"))
        .WholeRowContent()
        [
            SNew(SButton).Text(NSLOCTEXT("LibraGpuRibbon", "CookedPlace", "Assign to selected actor's existing Libra Effect..."))
            .ToolTipText(NSLOCTEXT("LibraGpuRibbon", "CookedPlaceTip", "Requires a finite actor transform and float-range translation. Translation supplies only an unconnected spawn Position default: explicit World Position writes and existing particles/Trail do not move with the actor; rotation/scale are not applied. World float precision remains limited. Replaces Package/GpuEffect and sets native coordinates (1,2,3)/1; never relocates actors or allows PIE material playback."))
            .OnClicked_Lambda([source]()
            {
                auto actor = GEditor && !GEditor->PlayWorld ? GEditor->GetSelectedActors()->GetTop<AActor>() : nullptr;
                const auto component = actor ? actor->FindComponentByClass<ULibraEffectComponent>() : nullptr;
                auto emitterPosition = FVector3f::ZeroVector;
                if (!source.IsValid() || !component ||
                    !LibraGpuPrivate::captureWorldRibbonEmitterPosition(actor->GetActorTransform(), emitterPosition) ||
                    !component->AssetBindings.IsEmpty() || component->EffectCameraOverride)
                {
                    FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("LibraGpuRibbon", "CookedPlaceRejected",
                        "Select an actor with a finite transform, float-range translation and an existing Libra Effect, with no AssetBindings or camera override. Translation is only a spawn default, not a World-particle transform or a precision guarantee. Nothing was added, moved or cleared."));
                    return FReply::Handled();
                }
                if (FMessageDialog::Open(EAppMsgType::YesNo, NSLOCTEXT("LibraGpuRibbon", "CookedPlaceConfirm",
                    "Replace this Libra Effect's Package/GpuEffect and set native-world axes (1,2,3), units=1? Actor translation supplies only an unconnected spawn Position default. Authored absolute Position and existing World particles/Trail are not relocated, and rotation/scale are not applied. World float precision remains limited. Actual material play remains cooked-only; Editor/PIE will reject.")) != EAppReturnType::Yes)
                {
                    return FReply::Handled();
                }
                const auto transaction = FScopedTransaction(NSLOCTEXT("LibraGpuRibbon", "CookedPlaceUndo", "Assign cooked GPU Ribbon to Libra Effect"));
                component->Modify();
                if (component->SetGpuEffect(source.Get()) == ELibraRuntimeResult::Ok)
                {
                    component->EffectAxes = FIntVector(1, 2, 3);
                    component->HostUnitsPerMetre = 1;
                    component->PostEditChange();
                    component->MarkPackageDirty();
                }
                else
                {
                    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(component->LastError));
                }
                return FReply::Handled();
            })
        ];
}
