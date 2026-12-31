#include "LiberaMaterialGraph.h"
#include "Render/LiberaMaterialLodFade.h"
#include "Render/LiberaWaterExtent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionMin.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionWorldPosition.h"

// The material functions, and the materials of a sprite, a ribbon and a decal (docs/design/sprite-materials.md): Content/Materials.
namespace LiberaShippedMaterials
{
UMaterialExpression* WaterFade(UMaterial* material, UMaterialExpression* metresPerUnit, FString& error)
{
    auto* extent = LiberaWaterExtent::Texture();
    if (!extent)
    {
        // One texel without water; the runtime makes it larger while a water is drawn.
        const auto name = FString(TEXT("RT_LiberaWaterExtent"));
        auto* package = CreatePackage(*(MaterialFolder + name));
        extent = NewObject<UTextureRenderTarget2D>(package, *name, RF_Public | RF_Standalone);
        extent->RenderTargetFormat = RTF_RG32f;
        extent->ClearColor = FLinearColor(LiberaWaterExtent::kLbNoWater, LiberaWaterExtent::kLbNoWater, 0, 0);
        extent->Filter = TF_Nearest;
        extent->AddressX = extent->AddressY = TA_Clamp;
        extent->bAutoGenerateMips = false;
        extent->InitAutoFormat(1, 1);
        extent->UpdateResourceImmediate(true);
        if (!Save(package, extent, error)) return nullptr;
    }
    auto graph = FGraph{material, material, nullptr};
    auto* texture = graph.Add<UMaterialExpressionTextureObject>();
    texture->Texture = extent;
    texture->AutoSetSampleType();
    auto* fade = graph.Add<UMaterialExpressionCustom>();
    fade->Inputs.Reset();
    fade->OutputType = CMOT_Float1;
    fade->Description = TEXT("LiberaWaterFade");
    fade->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaWaterFade.ush"));
    for (const auto& [name, value] : {std::pair<const TCHAR*, UMaterialExpression*>{TEXT("Extent"), texture},
        {TEXT("PixelDepth"), graph.Add<UMaterialExpressionPixelDepth>()}, {TEXT("MetresPerUnit"), metresPerUnit}})
    {
        auto entry = FCustomInput{};
        entry.InputName = FName(name);
        entry.Input.Connect(0, value);
        fade->Inputs.Add(entry);
    }
    // The picture lies over the scene textures at half their scale, and is one texel while no effect has water: nothing is read then. An
    // orthographic view has parallel rays.
    fade->Code = TEXT("uint2 size;Extent.GetDimensions(size.x,size.y);"
        "BRANCH if(size.x<=1u)return 1.0;"
        "int2 at=int2(ScreenPositionToBufferUV(Parameters.ScreenPosition)*View.BufferSizeAndInvSize.xy*0.5);"
        "float slant=IsOrthoProjection()?1.0:length(GetTranslatedWorldPosition(Parameters)-ResolvedView.TranslatedWorldCameraOrigin)/max(PixelDepth,0.000001);"
        "return LiberaWaterFade(Extent.Load(int3(min(at,int2(size)-1),0)).xy,PixelDepth,slant,MetresPerUnit);");
    return fade;
}

static UMaterialFunction* makeColorFunction(const FString& name, FString& error)
{
    UPackage* package = nullptr;
    auto* function = NewFunction(name, package,
        TEXT("LIBERA FX particle colour (custom data 0-3) of a particle model or sprite instance."));
    auto graph = FGraph{function, nullptr, function};
    auto* color = graph.Interpolate(graph.Channels4(0, FLinearColor::White));
    graph.Output(TEXT("Color"), color, 0);
    graph.Output(TEXT("RGB"), graph.Mask(color, true, true, true, false), 1);
    graph.Output(TEXT("Alpha"), graph.Mask(color, false, false, false, true), 2);
    return Finish(function, package, error);
}

static UMaterialFunction* makeFlipbookFunction(const FString& name, FString& error)
{
    UPackage* package = nullptr;
    auto* function = NewFunction(name, package,
        TEXT("LIBERA FX sprite flipbook: samples Texture at the current and next cell (custom data 4-11) of a sprite ")
        TEXT("instance and mixes them by the blend (12). Also gives the time values for engine flipbooks and effects."));
    auto graph = FGraph{function, nullptr, function};
    auto* input = graph.Add<UMaterialExpressionFunctionInput>();
    input->InputName = TEXT("Texture");
    input->InputType = FunctionInput_Texture2D;
    input->SortPriority = 0;
    input->ConditionallyGenerateId(true);
    input->bUsePreviewValueAsDefault = true;
    auto* preview = graph.Add<UMaterialExpressionTextureObject>();
    preview->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    input->Preview.Connect(0, preview);
    // The cell UVs are linear in the quad UV: computed per vertex and interpolated exactly.
    auto* uv = graph.Add<UMaterialExpressionTextureCoordinate>();
    auto* cells = graph.Add<UMaterialExpressionCustom>();
    cells->Inputs.Reset();
    cells->OutputType = CMOT_Float4;
    cells->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaSpriteMaterial.ush"));
    const auto addInput = [&](const TCHAR* inputName, UMaterialExpression* expression)
    {
        auto custom = FCustomInput{};
        custom.InputName = FName(inputName);
        custom.Input.Connect(0, expression);
        cells->Inputs.Add(custom);
    };
    addInput(TEXT("QuadUV"), uv);
    addInput(TEXT("Current"), graph.Channels4(4, FLinearColor(0, 0, 0, 0)));
    addInput(TEXT("Next"), graph.Channels4(8, FLinearColor(0, 0, 0, 0)));
    cells->Code = TEXT("float2 a; float2 b; float blend; ")
        TEXT("LiberaFlipbookUV(QuadUV, LiberaFlipbookRect(Current), LiberaFlipbookRect(Next), 0.0, a, b, blend); ")
        TEXT("return float4(a, b);");
    cells->Description = TEXT("Libera flipbook cells");
    auto* interpolated = graph.Interpolate(cells);
    auto* uvA = graph.Mask(interpolated, true, true, false, false);
    auto* uvB = graph.Mask(interpolated, false, false, true, true);
    auto* blend = graph.Interpolate(graph.Channel(12));
    auto* sampleA = graph.Add<UMaterialExpressionTextureSample>();
    sampleA->TextureObject.Connect(0, input);
    sampleA->Coordinates.Connect(0, uvA);
    auto* sampleB = graph.Add<UMaterialExpressionTextureSample>();
    sampleB->TextureObject.Connect(0, input);
    sampleB->Coordinates.Connect(0, uvB);
    auto* mix = graph.Add<UMaterialExpressionLinearInterpolate>();
    // Output 5 is RGBA; output 0 is RGB only (float3), which cannot multiply the float4 tint.
    mix->A.Connect(5, sampleA);
    mix->B.Connect(5, sampleB);
    mix->Alpha.Connect(0, blend);
    graph.Output(TEXT("Color"), mix, 0);
    graph.Output(TEXT("UV A"), uvA, 1);
    graph.Output(TEXT("UV B"), uvB, 2);
    graph.Output(TEXT("Blend"), blend, 3);
    graph.Output(TEXT("Phase"), graph.Interpolate(graph.Channel(15)), 4);
    graph.Output(TEXT("Frame Position"), graph.Interpolate(graph.Channel(13)), 5);
    graph.Output(TEXT("Frame Count"), graph.Interpolate(graph.Channel(14, 1)), 6);
    graph.Output(TEXT("Age"), graph.Interpolate(graph.Channel(16)), 7);
    graph.Output(TEXT("Normalized Age"), graph.Interpolate(graph.Channel(17)), 8);
    return Finish(function, package, error);
}

static UMaterialFunction* makeLodFadeFunction(const FString& name, FString& error)
{
    UPackage* package = nullptr;
    auto* function = NewFunction(name, package,
        TEXT("LIBERA FX LOD Fade of this draw in the view it is drawn in: Fade (1 = fully shown), Progress (0 to 1 through ")
        TEXT("the transition) and Direction (+1 coming in, -1 going out, 0 not switching)."));
    auto graph = FGraph{function, nullptr, function};
    const TCHAR* names[] = {TEXT("LiberaLodFadeHidden"), TEXT("LiberaLodFadeRemaining"), TEXT("LiberaLodFadeDirection")};
    const TCHAR* outputs[] = {TEXT("Fade"), TEXT("Progress"), TEXT("Direction")};
    for (auto lane = 0; lane < LiberaMaterialLodFade::kLbLanes; ++lane)
    {
        auto* stored = graph.Add<UMaterialExpressionScalarParameter>();
        stored->ParameterName = names[lane];
        stored->Group = TEXT("LIBERA FX");
        stored->DefaultValue = 0;
        stored->bUseCustomPrimitiveData = true;
        stored->PrimitiveDataIndex = static_cast<uint8>(LiberaMaterialLodFade::kLbFirstLane + lane);
        UMaterialExpression* value = stored;
        if (lane < 2)
        {
            auto* shown = graph.Add<UMaterialExpressionOneMinus>(); // stored as 1 - x, so an unset primitive is fully shown
            shown->Input.Connect(0, stored);
            value = shown;
        }
        graph.Output(outputs[lane], value, lane);
    }
    return Finish(function, package, error);
}

static UMaterialFunction* makeExposureFunction(const FString& name, FString& error)
{
    UPackage* package = nullptr;
    auto* function = NewFunction(name, package,
        TEXT("LIBERA FX exposure compensation, for Emissive Color: Light with the view's exposure taken out. Compensation 0: it ")
        TEXT("follows the exposure, 1: it looks the same at every exposure."));
    auto graph = FGraph{function, nullptr, function};
    auto* custom = graph.Add<UMaterialExpressionCustom>();
    custom->Inputs.Reset();
    custom->OutputType = CMOT_Float3;
    custom->Description = TEXT("LiberaExposure");
    custom->IncludeFilePaths.Add(TEXT("/LiberaGpu/Public/LiberaParams/Exposure.ush"));
    custom->Code = TEXT("return LiberaExposure(Light, Compensation);");
    const auto input = [&](const TCHAR* inputName, EFunctionInputType type, const FVector4f& preview, int32 order)
    {
        auto* value = graph.Add<UMaterialExpressionFunctionInput>();
        value->InputName = inputName;
        value->InputType = type;
        value->PreviewValue = preview;
        value->bUsePreviewValueAsDefault = true;
        value->SortPriority = order;
        value->ConditionallyGenerateId(true);
        auto entry = FCustomInput{};
        entry.InputName = FName(inputName);
        entry.Input.Connect(0, value);
        custom->Inputs.Add(entry);
    };
    input(TEXT("Light"), FunctionInput_Vector3, FVector4f(1, 1, 1, 1), 0);
    input(TEXT("Compensation"), FunctionInput_Scalar, FVector4f(1, 1, 1, 1), 1);
    graph.Output(TEXT("Light"), custom, 0);
    return Finish(function, package, error);
}

static UMaterial* makeSprite(const FString& name, bool additive, FString& error)
{
    auto* flipbook = Asset<UMaterialFunction>(MaterialFolder, TEXT("MF_LiberaFlipbook"), error);
    auto* colorFunction = Asset<UMaterialFunction>(MaterialFolder, TEXT("MF_LiberaColor"), error);
    if (!flipbook || !colorFunction) return nullptr;
    auto* package = CreatePackage(*(MaterialFolder + name));
    auto* material = NewObject<UMaterial>(package, *name, RF_Public | RF_Standalone);
    material->MaterialDomain = MD_Surface;
    material->BlendMode = additive ? BLEND_Additive : BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    material->TranslucencyPass = MTP_BeforeDOF;
    auto graph = FGraph{material, material, nullptr};
    auto* texture = graph.Add<UMaterialExpressionTextureObjectParameter>();
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    texture->AutoSetSampleType();
    auto* play = graph.Add<UMaterialExpressionMaterialFunctionCall>();
    play->SetMaterialFunction(flipbook);
    play->FunctionInputs[0].Input.Connect(0, texture);
    auto* tint = graph.Add<UMaterialExpressionMaterialFunctionCall>();
    tint->SetMaterialFunction(colorFunction);
    auto* texel = graph.Add<UMaterialExpressionMultiply>();
    texel->A.Connect(0, play);
    texel->B.Connect(0, tint);
    auto* rgb = graph.Mask(texel, true, true, true, false);
    auto* water = WaterFade(material, graph.Scalar(TEXT("MetresPerUnit"), 0.01f), error); // #470
    if (!water) return nullptr;
    auto* alpha = graph.Mask(texel, false, false, false, true);
    // Both blends multiply the light by the opacity themselves.
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, graph.Light(rgb, alpha));
    material->GetEditorOnlyData()->Opacity.Connect(0, graph.Multiply(graph.AtMostOne(alpha), graph.Multiply(graph.SoftFade(), water)));
    material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    material->UpdateCachedExpressionData();
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    return Save(package, material, error) ? material : nullptr;
}

static UMaterial* makeRibbon(const FString& name, FString& error)
{
    auto* package = CreatePackage(*(MaterialFolder + name));
    auto* material = NewObject<UMaterial>(package, *name, RF_Public | RF_Standalone);
    material->MaterialDomain = MD_Surface;
    material->BlendMode = BLEND_Translucent;
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    material->TranslucencyPass = MTP_BeforeDOF;
    auto graph = FGraph{material, material, nullptr};
    // The global Texture parameter the ribbon renderer sets (white, or a Fluid 2D output), times the ribbon colour.
    auto* texture = graph.Add<UMaterialExpressionTextureSampleParameter2D>();
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    texture->AutoSetSampleType();
    // #223 the exact (HDR) colour: UV2 = (r, g), UV3 = (b, a) (the 8-bit vertex colour is clamped to white).
    auto* rg = graph.Add<UMaterialExpressionTextureCoordinate>();
    rg->CoordinateIndex = 2;
    auto* ba = graph.Add<UMaterialExpressionTextureCoordinate>();
    ba->CoordinateIndex = 3;
    auto* blue = graph.Add<UMaterialExpressionComponentMask>();
    blue->R = true; blue->G = blue->B = blue->A = false;
    blue->Input.Connect(0, ba);
    auto* rgb = graph.Add<UMaterialExpressionAppendVector>();
    rgb->A.Connect(0, rg);
    rgb->B.Connect(0, blue);
    auto* opacity = graph.Add<UMaterialExpressionComponentMask>();
    opacity->G = true; opacity->R = opacity->B = opacity->A = false;
    opacity->Input.Connect(0, ba);
    // The texture sample's output 0 is RGB and output 4 is A.
    auto* colour = graph.Add<UMaterialExpressionMultiply>();
    colour->A.Connect(0, texture);
    colour->B.Connect(0, rgb);
    auto* alpha = graph.Add<UMaterialExpressionMultiply>();
    alpha->A.Connect(4, texture);
    alpha->B.Connect(0, opacity);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, graph.Light(colour, alpha));
    material->GetEditorOnlyData()->Opacity.Connect(0, graph.AtMostOne(alpha));
    material->UpdateCachedExpressionData();
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    return Save(package, material, error) ? material : nullptr;
}

static UMaterial* makeDecal(const FString& name, FString& error)
{
    auto* package = CreatePackage(*(MaterialFolder + name));
    auto* material = NewObject<UMaterial>(package, *name, RF_Public | RF_Standalone);
    material->MaterialDomain = MD_DeferredDecal;
    material->BlendMode = BLEND_Translucent;
    auto graph = FGraph{material, material, nullptr};
    auto* texture = graph.Add<UMaterialExpressionTextureSampleParameter2D>();
    texture->ParameterName = TEXT("Texture");
    texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    texture->AutoSetSampleType();
    // Decal Color: output 0 is RGB, output 4 is A. The texture sample's output 0 is RGB and output 4 is A. The
    // engine does not export its class, so it is made by name.
    auto* decalColor = FindObject<UClass>(nullptr, TEXT("/Script/Engine.MaterialExpressionDecalColor"));
    if (!decalColor)
    {
        error = TEXT("This Unreal has no Decal Color material expression.");
        return nullptr;
    }
    auto* tint = NewObject<UMaterialExpression>(material, decalColor);
    tint->Material = material;
    material->GetExpressionCollection().AddExpression(tint);
    auto* colour = graph.Add<UMaterialExpressionMultiply>();
    colour->A.Connect(0, texture);
    colour->B.Connect(0, tint);
    auto* alpha = graph.Add<UMaterialExpressionMultiply>();
    alpha->A.Connect(4, texture);
    alpha->B.Connect(4, tint);
    material->GetEditorOnlyData()->BaseColor.Connect(0, colour);
    material->GetEditorOnlyData()->Opacity.Connect(0, alpha);
    material->UpdateCachedExpressionData();
    material->PostEditChange();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
    return Save(package, material, error) ? material : nullptr;
}

UObject* MakeSpriteAsset(const FString& name, FString& error)
{
    if (name == TEXT("MF_LiberaColor")) return makeColorFunction(name, error);
    if (name == TEXT("MF_LiberaFlipbook")) return makeFlipbookFunction(name, error);
    if (name == TEXT("MF_LiberaLodFade")) return makeLodFadeFunction(name, error);
    if (name == TEXT("MF_LiberaExposure")) return makeExposureFunction(name, error);
    if (name == TEXT("M_LiberaSprite_Alpha")) return makeSprite(name, false, error);
    if (name == TEXT("M_LiberaSprite_Additive")) return makeSprite(name, true, error);
    if (name == TEXT("M_LiberaRibbon")) return makeRibbon(name, error);
    if (name == TEXT("M_LiberaDecal")) return makeDecal(name, error);
    return nullptr;
}
}
