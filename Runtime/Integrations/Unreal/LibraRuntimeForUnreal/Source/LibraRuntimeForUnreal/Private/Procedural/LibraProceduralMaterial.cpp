#include "LibraProceduralMaterial.h"
#include "Materials/Material.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Texture2D.h"
#if WITH_EDITOR
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Engine/Texture2D.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#endif

namespace LibraProceduralMaterial
{
UTexture2D* WhiteTexture()
{
    static TStrongObjectPtr<UTexture2D> white;
    if (!white.IsValid())
    {
        auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
        if (!texture)
        {
            return nullptr;
        }
        texture->SRGB = false;
        auto& mip = texture->GetPlatformData()->Mips[0];
        auto* pixel = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
        *pixel = FColor::White;
        mip.BulkData.Unlock();
        texture->UpdateResource();
        white.Reset(texture);
    }
    return white.Get();
}
UMaterialInterface* Resolve(bool additive, bool doubleSided, FString& error, bool particle, bool ribbon)
{
    static TStrongObjectPtr<UMaterialInterface> materials[12];
    const auto mode = ribbon ? 2 : (particle ? 1 : 0);
    const auto index = mode * 4 + (additive ? 2 : 0) + (doubleSided ? 0 : 1);
    if (materials[index].IsValid())
    {
        return materials[index].Get();
    }
    const TCHAR* modeName = ribbon ? TEXT("Ribbon") : (particle ? TEXT("Particle") : TEXT("Mesh"));
    const auto name = FString::Printf(TEXT("M_Procedural_v4_%s_%s_%s"), modeName,
        additive ? TEXT("Additive") : TEXT("Alpha"), doubleSided ? TEXT("Double") : TEXT("Single"));
    const auto packageName = TEXT("/LibraRuntimeForUnreal/Materials/") + name;
    auto* material = LoadObject<UMaterial>(nullptr, *(packageName + TEXT(".") + name), nullptr, LOAD_NoWarn);
#if WITH_EDITOR
    if (!material)
    {
        auto* package = CreatePackage(*packageName);
        material = NewObject<UMaterial>(package, *name, RF_Public | RF_Standalone);
        material->MaterialDomain = MD_Surface; material->BlendMode = additive ? BLEND_Additive : BLEND_Translucent;
        material->SetShadingModel(MSM_Unlit); material->TwoSided = doubleSided;
        // Portable effect output must also render in previews with post processing disabled.
        material->TranslucencyPass = MTP_BeforeDOF;
        auto& expressions = material->GetExpressionCollection();
        auto* texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
        texture->ParameterName = TEXT("Texture");
        texture->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
        texture->AutoSetSampleType(); expressions.AddExpression(texture);
        auto* tint = NewObject<UMaterialExpressionVectorParameter>(material); tint->ParameterName = TEXT("Tint");
        tint->DefaultValue = FLinearColor::White; expressions.AddExpression(tint);
        auto* emission = NewObject<UMaterialExpressionScalarParameter>(material); emission->ParameterName = TEXT("Emission");
        emission->DefaultValue = 1; expressions.AddExpression(emission);
        auto* color = NewObject<UMaterialExpressionVertexColor>(material); expressions.AddExpression(color);
        auto* evaluator = NewObject<UMaterialExpressionCustom>(material);
        evaluator->Inputs.Reset();
        evaluator->OutputType = CMOT_Float4;
        evaluator->IncludeFilePaths.Add(TEXT("/LibraGpu/Private/LibraPixelMaterial.ush"));
        auto addInput = [&](const TCHAR* inputName, UMaterialExpression* expression, int32 output = 0)
        {
            auto input = FCustomInput{}; input.InputName = FName(inputName); input.Input.Connect(output, expression);
            evaluator->Inputs.Add(input);
        };
        auto textureInput = [&](const TCHAR* inputName, const TCHAR* parameter)
        {
            auto* expression = NewObject<UMaterialExpressionTextureObjectParameter>(material);
            expression->ParameterName = FName(parameter);
            expression->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
            expression->AutoSetSampleType();
            expressions.AddExpression(expression); addInput(inputName, expression);
        };
        textureInput(TEXT("Program"), TEXT("PixelProgram"));
        textureInput(TEXT("Texture0"), TEXT("PixelTexture0")); textureInput(TEXT("Texture1"), TEXT("PixelTexture1"));
        textureInput(TEXT("Texture2"), TEXT("PixelTexture2")); textureInput(TEXT("Texture3"), TEXT("PixelTexture3"));
        textureInput(TEXT("ExtraValues"), TEXT("ParticleExtraValues"));
        const bool hasParticleValues = particle || ribbon;
        if (hasParticleValues)
        {
            textureInput(TEXT("ParticleValues"), TEXT("ParticleValues"));
            if (ribbon)
            {
                auto* uv1 = NewObject<UMaterialExpressionTextureCoordinate>(material);
                uv1->CoordinateIndex = 1; expressions.AddExpression(uv1);
                auto* mask = NewObject<UMaterialExpressionComponentMask>(material);
                mask->R = 1; mask->G = 0; mask->B = 0; mask->A = 0;
                mask->Input.Connect(0, uv1); expressions.AddExpression(mask);
                addInput(TEXT("ParticleIndex"), mask);
            }
            else
            {
                auto* attribute = NewObject<UMaterialExpressionPerInstanceCustomData>(material);
                attribute->DataIndex = 4; expressions.AddExpression(attribute);
                auto* varying = NewObject<UMaterialExpressionVertexInterpolator>(material);
                varying->Input.Connect(0, attribute); expressions.AddExpression(varying); addInput(TEXT("ParticleIndex"), varying);
            }
        }
        auto scalarInput = [&](const TCHAR* inputName, const TCHAR* parameter)
        {
            auto* expression = NewObject<UMaterialExpressionScalarParameter>(material); expression->ParameterName = FName(parameter);
            expressions.AddExpression(expression); addInput(inputName, expression);
        };
        scalarInput(TEXT("Count"), TEXT("PixelCount")); scalarInput(TEXT("Output"), TEXT("PixelOutput")); scalarInput(TEXT("LocalTime"), TEXT("PixelTime"));
        scalarInput(TEXT("ExtraCount"), TEXT("ParticleExtraCount")); scalarInput(TEXT("ExtraWidth"), TEXT("ParticleExtraWidth"));
        auto* uv = NewObject<UMaterialExpressionTextureCoordinate>(material); expressions.AddExpression(uv); addInput(TEXT("UV"), uv);
        evaluator->Code = TEXT("PixelProgramContext context;context.count=(uint)Count;context.outputRegister=(uint)Output;context.time=LocalTime;context.extraCount=(uint)ExtraCount;context.extraWidth=(uint)ExtraWidth; ParticleMaterialValues particle;");
        evaluator->Code += hasParticleValues ? TEXT("particle.index=(uint)(ParticleIndex+0.5);") : TEXT("particle.index=0.0;");
        for (auto block = 0; block < 6; ++block)
        {
            const TCHAR* fields[] = {TEXT("color"), TEXT("standard"), TEXT("custom0"), TEXT("custom1"), TEXT("custom2"), TEXT("custom3")};
            if (hasParticleValues)
            {
                // One interpolated instance index avoids reserving six TEXCOORD
                // registers (including registers used by UE's hit-proxy pass).
                const auto texel = block == 0 ? 1 : block == 1 ? 0 : block;
                evaluator->Code += FString::Printf(TEXT("particle.%s=ParticleValues.Load(int3((((uint)(ParticleIndex+0.5))%%256u)*6u+%du,((uint)(ParticleIndex+0.5))/256u,0));"), fields[block], texel);
                continue;
            }
            evaluator->Code += FString::Printf(TEXT("particle.%s=float4("), fields[block]);
            for (auto lane = 0; lane < 4; ++lane)
            {
                evaluator->Code += TEXT("0.0");
                evaluator->Code += lane == 3 ? TEXT(");") : TEXT(",");
            }
        }
        evaluator->Code += hasParticleValues
            ? TEXT("return Count>0?EvaluatePixel(UV,particle,context,Program,Texture0,Texture1,Texture2,Texture3,ExtraValues,Texture0Sampler)*particle.color:float4(1,1,1,1);")
            : TEXT("return Count>0?EvaluatePixel(UV,particle,context,Program,Texture0,Texture1,Texture2,Texture3,ExtraValues,Texture0Sampler):float4(1,1,1,1);");
        expressions.AddExpression(evaluator);
        const auto multiply = [&](UMaterialExpression* a, int32 aOutput, UMaterialExpression* b, int32 bOutput)
        {
            auto* node = NewObject<UMaterialExpressionMultiply>(material);
            node->A.Connect(aOutput, a); node->B.Connect(bOutput, b); expressions.AddExpression(node); return node;
        };
        UMaterialExpression* particleTint = color;
        auto* rgbMask = NewObject<UMaterialExpressionComponentMask>(material); rgbMask->Input.Connect(0, evaluator);
        rgbMask->R = rgbMask->G = rgbMask->B = true; rgbMask->A = false; expressions.AddExpression(rgbMask);
        auto* alphaMask = NewObject<UMaterialExpressionComponentMask>(material); alphaMask->Input.Connect(0, evaluator);
        alphaMask->R = alphaMask->G = alphaMask->B = false; alphaMask->A = true; expressions.AddExpression(alphaMask);
        auto* tintAlpha = NewObject<UMaterialExpressionComponentMask>(material); tintAlpha->Input.Connect(4, particleTint);
        tintAlpha->A = false; tintAlpha->R = true; tintAlpha->G = tintAlpha->B = false; expressions.AddExpression(tintAlpha);
        auto* tintRgb = NewObject<UMaterialExpressionComponentMask>(material); tintRgb->Input.Connect(0, particleTint);
        tintRgb->R = tintRgb->G = tintRgb->B = true; tintRgb->A = false; expressions.AddExpression(tintRgb);
        auto* rgb = multiply(multiply(multiply(rgbMask, 0, tintRgb, 0), 0, tint, 0), 0, emission, 0);
        auto* alpha = multiply(multiply(alphaMask, 0, tintAlpha, 0), 0, tint, 4);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, rgb);
        material->GetEditorOnlyData()->Opacity.Connect(0, alpha);
        material->UpdateCachedExpressionData();
        if (particle)
        {
            auto needsRecompile = false;
            material->SetMaterialUsage(needsRecompile, MATUSAGE_InstancedStaticMeshes);
        }
        material->PostEditChange();
        // Populate the expression metadata and matching shader map before saving
        // a newly authored master. Loaded/cooked masters reuse that cached data.
        material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
        package->MarkPackageDirty();
        auto arguments = FSavePackageArgs{}; arguments.TopLevelFlags = RF_Public | RF_Standalone;
        arguments.SaveFlags = SAVE_NoError;
        const auto filename = FPackageName::LongPackageNameToFilename(packageName, FPackageName::GetAssetPackageExtension());
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(filename), true);
        if (!UPackage::SavePackage(package, material, *filename, arguments))
        {
            error = TEXT("Cannot save shipped procedural material master: ") + filename;
            return nullptr;
        }
    }
#endif
    if (!material)
    {
        error = TEXT("The shipped procedural material master was not cooked: ") + packageName;
        return nullptr;
    }
#if WITH_EDITOR
    // Initialize expression metadata and the current platform shader map once
    // per editor process. This reuses DDC; effects and frames reuse the master.
    material->UpdateCachedExpressionData();
    material->ForceRecompileForRendering(EMaterialShaderPrecompileMode::Synchronous);
#endif
    materials[index].Reset(material);
    return material;
}
}
