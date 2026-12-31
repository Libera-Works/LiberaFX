#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaRendererCheck.h"
#include "LiberaTestSkip.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialFunction.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #391 (docs/design/target-renderers.md §6 and §14): the warnings of an import about the project's renderers. No picture: which Scene
// Textures count is Unreal's own list, and the settings are given.
// - A material that reads World Normal, itself or in a function: named for Forward and for Mobile, only when the project or the
//   effect's checked renderers have them. Scene Depth is no problem.
// - Decals with Forward Shading: only without DBuffer Decals.
// Fixtures: -LiberaDrawOrderFixtures=<dir> (`CommentImageSmokeTests --draw-order-fixtures <dir>`): renderer-check-*.lfxp.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRendererCheckTest, "Libera.Editor.Spawnable.RendererCheck",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaRendererCheckTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    auto checked = TArray<uint8>{}, unchecked = TArray<uint8>{}, decal = TArray<uint8>{};
    if (!TestTrue(TEXT("The fixtures are there"), FFileHelper::LoadFileToArray(checked, *(directory / TEXT("renderer-check-material.lfxp"))) &&
        FFileHelper::LoadFileToArray(unchecked, *(directory / TEXT("renderer-check-material-deferred.lfxp"))) &&
        FFileHelper::LoadFileToArray(decal, *(directory / TEXT("renderer-check-decal.lfxp"))))) return false;

    // The material that the fixtures name, only in memory.
    auto* package = CreatePackage(TEXT("/Game/LiberaRendererCheck/M_Shield"));
    auto* material = NewObject<UMaterial>(package, TEXT("M_Shield"), RF_Public | RF_Standalone);
    ON_SCOPE_EXIT { material->ClearFlags(RF_Public | RF_Standalone); material->MarkAsGarbage(); package->MarkAsGarbage(); };
    auto* node = NewObject<UMaterialExpressionSceneTexture>(material);
    material->GetExpressionCollection().AddExpression(node);
    node->SceneTextureId = PPI_SceneDepth;
    TestEqual(TEXT("Scene Depth is not in the GBuffer"), LiberaRendererCheck::GBufferTextures(*material).Num(), 0);

    auto project = LiberaRendererCheck::FSettings{};
    TestEqual(TEXT("Nothing to say about Scene Depth"), LiberaRendererCheck::Problems(checked, project).Num(), 0);
    auto* function = NewObject<UMaterialFunction>(material);
    auto* inside = NewObject<UMaterialExpressionSceneTexture>(function);
    inside->SceneTextureId = PPI_WorldNormal;
    function->GetExpressionCollection().AddExpression(inside);
    auto* call = NewObject<UMaterialExpressionMaterialFunctionCall>(material);
    call->MaterialFunction = function;
    material->GetExpressionCollection().AddExpression(call);
    const auto one = [this](const TCHAR* what, const TArray<FString>& found, const TCHAR* wanted)
    {
        TestEqual(what, FString::Join(found, TEXT(" | ")), FString(wanted));
    };
    one(TEXT("Forward and Mobile are checked"), LiberaRendererCheck::Problems(checked, project),
        TEXT("the material M_Shield reads the scene's WorldNormal (Scene Texture). Unreal Forward and Unreal Mobile have none; Unreal draws its default material there."));
    project.MobileDeferred = true;
    one(TEXT("Mobile with a GBuffer"), LiberaRendererCheck::Problems(checked, project),
        TEXT("the material M_Shield reads the scene's WorldNormal (Scene Texture). Unreal Forward has none; Unreal draws its default material there."));
    one(TEXT("Only Deferred is used"), LiberaRendererCheck::Problems(unchecked, project), TEXT(""));
    project.Forward = true;
    one(TEXT("The project draws with Forward Shading"), LiberaRendererCheck::Problems(unchecked, project),
        TEXT("the material M_Shield reads the scene's WorldNormal (Scene Texture). Unreal Forward has none; Unreal draws its default material there."));

    one(TEXT("Decals with DBuffer"), LiberaRendererCheck::Problems(decal, project), TEXT(""));
    project.DBuffer = false;
    TestTrue(TEXT("Decals without DBuffer"), FString::Join(LiberaRendererCheck::Problems(decal, project), TEXT(" ")).StartsWith(TEXT("Decals: with Forward Shading")));
    project.Forward = false;
    one(TEXT("Deferred draws every decal"), LiberaRendererCheck::Problems(decal, project), TEXT(""));
    return true;
}
#endif
