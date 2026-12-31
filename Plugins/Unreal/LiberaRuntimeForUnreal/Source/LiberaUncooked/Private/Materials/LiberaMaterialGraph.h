#pragma once

#include "LiberaShippedMaterials.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionMin.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

// What the makers of the shipped materials share.
namespace LiberaShippedMaterials
{
inline const FString MaterialFolder = TEXT("/LiberaRuntimeForUnreal/Materials/");

// Shipped assets are generated only when missing. Plugin assets are committed as saved by the oldest supported Unreal (a newer
// engine reads older packages, not the reverse); Tools/Test-UnrealAssetVersions.py checks it.
bool Save(UPackage* package, UObject* asset, FString& error);

// The asset of the plugin's Content, made when it is missing.
template<class T> T* Asset(const FString& folder, const FString& name, FString& error)
{
    auto* asset = LoadObject<T>(nullptr, *(folder + name + TEXT(".") + name), nullptr, LOAD_NoWarn);
    return asset ? asset : Cast<T>(Make(folder + name, error));
}

// Builds expressions inside a material or a material function.
struct FGraph
{
    UObject* Outer = nullptr;
    UMaterial* Material = nullptr;
    UMaterialFunction* Function = nullptr;

    template<class T> T* Add()
    {
        auto* expression = NewObject<T>(Outer);
        if (Material)
        {
            expression->Material = Material;
            Material->GetExpressionCollection().AddExpression(expression);
        }
        else
        {
            expression->Function = Function;
            Function->GetExpressionCollection().AddExpression(expression);
        }
        return expression;
    }
    // One custom-data channel, read in the vertex shader (pixel shaders read instance data only with Nanite).
    UMaterialExpression* Channel(uint32 index, float fallback = 0)
    {
        auto* data = Add<UMaterialExpressionPerInstanceCustomData>();
        data->DataIndex = index;
        data->ConstDefaultValue = fallback;
        return data;
    }
    UMaterialExpression* Channels4(uint32 index, const FLinearColor& fallback)
    {
        auto* xyz = Add<UMaterialExpressionPerInstanceCustomData3Vector>();
        xyz->DataIndex = index;
        xyz->ConstDefaultValue = fallback;
        return Append(xyz, Channel(index + 3, fallback.A));
    }
    UMaterialExpression* Append(UMaterialExpression* a, UMaterialExpression* b)
    {
        auto* node = Add<UMaterialExpressionAppendVector>();
        node->A.Connect(0, a);
        node->B.Connect(0, b);
        return node;
    }
    UMaterialExpression* Interpolate(UMaterialExpression* value)
    {
        auto* node = Add<UMaterialExpressionVertexInterpolator>();
        node->Input.Connect(0, value);
        return node;
    }
    UMaterialExpression* Mask(UMaterialExpression* value, bool r, bool g, bool b, bool a)
    {
        auto* node = Add<UMaterialExpressionComponentMask>();
        node->Input.Connect(0, value);
        node->R = r; node->G = g; node->B = b; node->A = a;
        return node;
    }
    UMaterialExpression* Multiply(UMaterialExpression* a, UMaterialExpression* b)
    {
        auto* node = Add<UMaterialExpressionMultiply>();
        node->A.Connect(0, a);
        node->B.Connect(0, b);
        return node;
    }
    // #548: Unreal blends with an opacity of at most 1. What is above goes into the light, and the fades multiply what is left.
    UMaterialExpression* Light(UMaterialExpression* rgb, UMaterialExpression* alpha)
    {
        auto* over = Add<UMaterialExpressionMax>();
        over->A.Connect(0, alpha);
        over->ConstB = 1;
        return Multiply(rgb, over);
    }
    UMaterialExpression* AtMostOne(UMaterialExpression* alpha)
    {
        auto* rest = Add<UMaterialExpressionMin>();
        rest->A.Connect(0, alpha);
        rest->ConstB = 1;
        return rest;
    }
    UMaterialExpression* Scalar(const TCHAR* name, float value)
    {
        auto* node = Add<UMaterialExpressionScalarParameter>();
        node->ParameterName = FName(name);
        node->DefaultValue = value;
        return node;
    }
    // #219 soft particles and camera fade of the built-in sprite material (soft-particles.md): what its alpha is
    // multiplied by. Scalar parameters SoftDistance, CameraFadeStart and CameraFadeLength are metres (0 = that fade
    // off, the default); MetresPerUnit is 1 / the effect's units per metre (#162), as on the procedural masters.
    UMaterialExpression* SoftFade()
    {
        auto* fade = Add<UMaterialExpressionCustom>();
        fade->Inputs.Reset();
        fade->OutputType = CMOT_Float1;
        fade->Description = TEXT("LiberaSoftFade");
        const auto input = [&](const TCHAR* name, UMaterialExpression* value)
        {
            auto entry = FCustomInput{};
            entry.InputName = FName(name);
            entry.Input.Connect(0, value);
            fade->Inputs.Add(entry);
        };
        auto* distance = Add<UMaterialExpressionDistance>();
        distance->A.Connect(0, Add<UMaterialExpressionWorldPosition>());
        distance->B.Connect(0, Add<UMaterialExpressionCameraPositionWS>());
        input(TEXT("SceneDepth"), Add<UMaterialExpressionSceneDepth>());
        input(TEXT("PixelDepth"), Add<UMaterialExpressionPixelDepth>());
        input(TEXT("CameraDistance"), distance);
        input(TEXT("MetresPerUnit"), Scalar(TEXT("MetresPerUnit"), 0.01f));
        input(TEXT("SoftDistance"), Scalar(TEXT("SoftDistance"), 0));
        input(TEXT("CameraFadeStart"), Scalar(TEXT("CameraFadeStart"), 0));
        input(TEXT("CameraFadeLength"), Scalar(TEXT("CameraFadeLength"), 0));
        fade->Code = TEXT("float fade=1.0;"
            "if(SoftDistance>0.0)fade*=saturate(max(SceneDepth-PixelDepth,0.0)*MetresPerUnit/SoftDistance);"
            "if(CameraFadeLength>0.0)fade*=saturate((CameraDistance*MetresPerUnit-CameraFadeStart)/CameraFadeLength);"
            "return fade;");
        return fade;
    }
    void Output(const TCHAR* name, UMaterialExpression* value, int32 order)
    {
        auto* output = Add<UMaterialExpressionFunctionOutput>();
        output->OutputName = FName(name);
        output->SortPriority = order;
        output->A.Connect(0, value);
        // A saved function needs stable ids: an unset id is regenerated on every load, and a material's
        // call to the function then drops all its links (inputs and outputs are matched by id).
        output->ConditionallyGenerateId(true);
    }
};

UMaterialFunction* NewFunction(const FString& name, UPackage*& package, const TCHAR* description);
UMaterialFunction* Finish(UMaterialFunction* function, UPackage* package, FString& error);

// Adds what the water of a Fluid 3D in front of the pixel leaves of it (#470, LiberaWaterFade.ush) to a translucent master that is being
// made: one float. It reads RT_LiberaWaterExtent, which is made when it is missing. metresPerUnit: the master's parameter of that name.
UMaterialExpression* WaterFade(UMaterial* material, UMaterialExpression* metresPerUnit, FString& error);

// Each makes the asset of that name in its part of the Content, or gives null: it has none.
UObject* MakeSpriteAsset(const FString& name, FString& error);
UObject* MakeProceduralAsset(const FString& name, FString& error);
UObject* MakePostProcessAsset(const FString& name, FString& error);
}
