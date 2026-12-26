// Preview tab helpers shared by LiberaEditorPreviewSession.cpp and its automation tests.
#pragma once
#include "LiberaEditorPreviewSession.h"
#include "Misc/App.h"

#include "AdvancedPreviewScene.h"
#include "AdvancedPreviewSceneModule.h"
#include "AssetViewerSettings.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/Actor.h"
#include "InputKeyEventArgs.h"
#include "LiberaEditorAssetAdapter.h"
#include "LiberaPreviewConnectionInvitation.h"
#include "LiberaEffectComponent.h"
#include "LiberaEditorConnectionComponent.h"
#include "Render/LiberaPostProcessController.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "EditorViewportClient.h"
#include "SEditorViewport.h"
#include "SCommonEditorViewportToolbarBase.h"
#include "Editor/EditorPerProjectUserSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SSpinBox.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Layout/Children.h"
#include "ToolMenus.h"
#include "Widgets/SWindow.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformProcess.h"
#include "ShaderCompiler.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/EngineVersionComparison.h"
#include "Modules/ModuleManager.h"
#include "PreviewScene.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace LiberaCompilingMaterials { LIBERARUNTIMEFORUNREAL_API void PrepareMaster(UMaterial& material); } // private in the runtime module

namespace LiberaEditorPreviewDetail
{
    const FName kLbPreviewTabId(TEXT("LiberaFxPreview"));
    inline const TCHAR* kLbPreviewSettingsSection = TEXT("LiberaFxPreview");

    inline auto& PostEngineInitDelegate()
    {
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        return FCoreDelegates::OnPostEngineInit;
#else
        return FCoreDelegates::GetOnPostEngineInit();
#endif
    }

    inline bool IsPreviewGridEnabled(const FAdvancedPreviewScene& scene, const FEditorViewportClient& viewport)
    {
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        return scene.IsGridEnabled();
#else
        return viewport.IsSetShowGridChecked();
#endif
    }

    inline void TogglePreviewGrid(FAdvancedPreviewScene& scene, FEditorViewportClient& viewport)
    {
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        scene.HandleToggleGrid();
        viewport.EngineShowFlags.SetGrid(scene.IsGridEnabled());
#else
        viewport.SetShowGrid();
#endif
    }

    inline int32 CountDockTabs(const TSharedRef<SWidget>& widget)
    {
        auto count = widget->GetType() == FName(TEXT("SDockTab")) ? 1 : 0;
        auto children = widget->GetChildren();
        if (!children) return count;
        for (auto index = 0; index < children->Num(); ++index)
            count += CountDockTabs(children->GetChildAt(index));
        return count;
    }

    inline bool FindVisibleWindowPosition(const FVector2f& position, const FVector2f& size,
        const FDisplayMetrics& displays, FVector2f& recovered)
    {
        auto intersects = [&](const FPlatformRect& work)
        {
            return position.X < work.Right && position.X + size.X > work.Left &&
                position.Y < work.Bottom && position.Y + size.Y > work.Top;
        };
        if (displays.MonitorInfo.Num() > 0)
        {
            for (const auto& monitor : displays.MonitorInfo)
                if (intersects(monitor.WorkArea)) return false;
        }
        else if (intersects(displays.PrimaryDisplayWorkAreaRect)) return false;
        const auto& primary = displays.PrimaryDisplayWorkAreaRect;
        if (primary.Right <= primary.Left || primary.Bottom <= primary.Top) return false;
        recovered = FVector2f(static_cast<float>(primary.Left + 32), static_cast<float>(primary.Top + 32));
        return true;
    }

    class FLiberaPreviewViewportClient final : public FEditorViewportClient
    {
    public:
        FLiberaPreviewViewportClient(FAdvancedPreviewScene* scene, const TSharedRef<SEditorViewport>& widget)
            : FEditorViewportClient(nullptr, scene, widget), advancedScene(scene)
        {
        }

        bool InputKey(const FInputKeyEventArgs& args) override
        {
            return advancedScene->HandleInputKey(args) || FEditorViewportClient::InputKey(args);
        }

        bool InputAxis(const FInputKeyEventArgs& args) override
        {
            return advancedScene->HandleViewportInput(args.Viewport, args.InputDevice, args.Key,
                args.AmountDepressed, args.DeltaTime, args.NumSamples, args.IsGamepad()) ||
                FEditorViewportClient::InputAxis(args);
        }

        FLinearColor GetBackgroundColor() const override
        {
            return advancedScene->GetBackgroundColor();
        }

    private:
        FAdvancedPreviewScene* advancedScene;
    };

    class SLiberaPreviewViewport final : public SEditorViewport, public ICommonEditorViewportToolbarInfoProvider
    {
    public:
        SLATE_BEGIN_ARGS(SLiberaPreviewViewport) {}
        SLATE_END_ARGS()

        ~SLiberaPreviewViewport() override
        {
            // Release the raw-scene client before the derived widget's scene ownership.
            if (Client.IsValid()) Client->Viewport = nullptr;
            Client.Reset();
        }

        void Construct(const FArguments&, const TSharedRef<FAdvancedPreviewScene>& scene, AActor* actor)
        {
            previewScene = scene;
            previewActor = actor;
            SEditorViewport::Construct(SEditorViewport::FArguments{});
        }

        TSharedRef<SEditorViewport> GetViewportWidget() override
        {
            return SharedThis(this);
        }

        TSharedPtr<FExtender> GetExtenders() const override
        {
            return MakeShared<FExtender>();
        }

        void OnFloatingButtonClicked() override
        {
            FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::SetDirectly);
        }

    protected:
        TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
        {
            auto client = MakeShared<FLiberaPreviewViewportClient>(previewScene.Get(), SharedThis(this));
            auto cameraPosition = FVector(350, -450, 320);
            client->SetViewLocation(cameraPosition);
            client->SetViewRotation((FVector(0, 0, 50) - cameraPosition).Rotation());
            client->SetLookAtLocation(FVector(0, 0, 50));
            client->SetViewMode(VMI_Lit);
            client->SetRealtime(true);
            return client;
        }

        TSharedPtr<SWidget> BuildViewportToolbar() override
        {
            return SNew(SCommonEditorViewportToolbarBase, SharedThis(this)).AddRealtimeButton(true);
        }

        void OnFocusViewportToSelection() override
        {
            auto bounds = FBox(ForceInit);
            if (auto actor = previewActor.Get())
            {
                auto components = TArray<UStaticMeshComponent*>{};
                actor->GetComponents(components);
                for (auto component : components)
                    if (component->IsRegistered() && component->IsVisible())
                        bounds += component->Bounds.GetBox();
            }
            if (bounds.IsValid) GetViewportClient()->FocusViewportOnBox(bounds);
        }

    private:
        TSharedPtr<FAdvancedPreviewScene> previewScene;
        TWeakObjectPtr<AActor> previewActor;
    };

    inline UMaterial* CreatePreviewColorMaterial()
    {
        auto material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
        material->SetShadingModel(MSM_Unlit);
        auto color = NewObject<UMaterialExpressionVectorParameter>(material);
        color->ParameterName = TEXT("Color");
        color->DefaultValue = FLinearColor::White;
        material->GetExpressionCollection().AddExpression(color);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
        material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true); // models draw as instances; set later, it would compile again
        material->PostEditChange();
        LiberaCompilingMaterials::PrepareMaster(*material); // #518: nothing is drawn with it before its shaders are there
        return material;
    }

}
using namespace LiberaEditorPreviewDetail;
