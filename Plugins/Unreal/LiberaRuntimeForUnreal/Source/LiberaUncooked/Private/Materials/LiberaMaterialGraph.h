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
    UMaterialExpression* Scalar(const TCHAR* name, float value)
    {
        auto* node = Add<UMaterialExpressionScalarParameter>();
        node->ParameterName = FName(name);
        node->DefaultValue = value;
        return node;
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
