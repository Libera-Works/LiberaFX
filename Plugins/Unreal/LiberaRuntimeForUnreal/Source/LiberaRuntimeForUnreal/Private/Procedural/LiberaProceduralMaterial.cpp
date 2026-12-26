#include "LiberaProceduralMaterial.h"
#include "LiberaSpriteMaterials.h"
#include "Render/LiberaMaterialLodFade.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Render/LiberaCompilingMaterials.h"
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
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionPreSkinnedNormal.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Engine/Texture2D.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#endif

namespace LiberaProceduralMaterial
{
FName TextureParameter(int32 slot)
{
    static const auto names = []
    {
        TStaticArray<FName, LIBERA_PIXEL_MAX_TEXTURES> made;
        for (auto index = 0; index < LIBERA_PIXEL_MAX_TEXTURES; ++index) made[index] = FName(*FString::Printf(TEXT("PixelTexture%d"), index));
        return made;
    }();
    return names[slot];
}
static UTexture2D* OnePixel(TStrongObjectPtr<UTexture2D>& kept, FColor color)
{
    if (!kept.IsValid())
    {
        auto* texture = UTexture2D::CreateTransient(1, 1, PF_B8G8R8A8);
        if (!texture)
        {
            return nullptr;
        }
        texture->SRGB = false;
        auto& mip = texture->GetPlatformData()->Mips[0];
        auto* pixel = static_cast<FColor*>(mip.BulkData.Lock(LOCK_READ_WRITE));
        *pixel = color;
        mip.BulkData.Unlock();
        texture->UpdateResource();
        kept.Reset(texture);
    }
    return kept.Get();
}
UTexture2D* WhiteTexture()
{
    static TStrongObjectPtr<UTexture2D> white;
    return OnePixel(white, FColor::White);
}
UTexture2D* ClearTexture()
{
    static TStrongObjectPtr<UTexture2D> clear;
    return OnePixel(clear, FColor(0, 0, 0, 0));
}
namespace
{
UMaterialInterface* Generate(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, bool ribbon, bool sprite, bool moving = false);
}

UMaterialInterface* Resolve(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, bool ribbon)
{
    return Generate(blend, doubleSided, error, ribbon, false);
}

UMaterialInterface* ResolveSprite(liberafx::procedural_adapter::Blend blend, FString& error, bool doubleSided, bool moving)
{
    return Generate(blend, doubleSided, error, false, true, moving);
}

namespace
{
UMaterialInterface* Generate(liberafx::procedural_adapter::Blend blend, bool doubleSided, FString& error, bool ribbon, bool sprite, bool moving)
{
    // #343 (opaque-masked.md): opaque and masked ones are drawn in the base pass and write depth.
    const auto solid = liberafx::procedural_adapter::writesDepth(blend);
    const auto masked = blend == liberafx::procedural_adapter::Blend::Masked;
    static const TCHAR* const blendNames[] = {TEXT("Alpha"), TEXT("Additive"), TEXT("Opaque"), TEXT("Masked")};
    static const EBlendMode blendModes[] = {BLEND_Translucent, BLEND_Additive, BLEND_Opaque, BLEND_Masked};
    static TStrongObjectPtr<UMaterialInterface> materials[32];
    const auto index = (moving ? 24 : sprite ? 16 : ribbon ? 8 : 0) + static_cast<int32>(blend) * 2 + (doubleSided ? 0 : 1);
    if (materials[index].IsValid())
    {
        return materials[index].Get();
    }
    // The masters ship with the plugin and match the runtime that generates them: no version in the name.
    // After changing this generator, delete Content/Materials/M_Procedural_* and let the editor regenerate them.
    const auto name = FString::Printf(TEXT("M_Procedural_%s_%s_%s"),
        moving ? TEXT("Moving") : sprite ? TEXT("Sprite") : ribbon ? TEXT("Ribbon") : TEXT("Mesh"),
        blendNames[static_cast<int32>(blend)], doubleSided ? TEXT("Double") : TEXT("Single"));
    const auto packageName = TEXT("/LiberaRuntimeForUnreal/Materials/") + name;
    auto* material = LoadObject<UMaterial>(nullptr, *(packageName + TEXT(".") + name), nullptr, LOAD_NoWarn);
#if WITH_EDITOR
    if (!material)
    {
        auto* package = CreatePackage(*packageName);
        material = NewObject<UMaterial>(package, *name, RF_Public | RF_Standalone);
        material->MaterialDomain = MD_Surface; material->BlendMode = blendModes[static_cast<int32>(blend)];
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
        evaluator->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaPixelMaterial.ush"));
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
        for (auto slot = 0; slot < LIBERA_PIXEL_MAX_TEXTURES; ++slot)
            textureInput(*FString::Printf(TEXT("Texture_%d"), slot), *TextureParameter(slot).ToString());
        textureInput(TEXT("ExtraValues"), TEXT("ParticleExtraValues"));
        UMaterialExpression* instanceColor = nullptr; // the colour of a sprite's instance or of a ribbon's strip
        // LiberaRibbonMaterial.ush: the shared program mixes the Custom values past 16 of a segment's two points. A sprite's reads
        // the attribute words of its instance (#340).
        const auto programDefine = [ribbon, sprite](UMaterialExpressionCustom* node)
        {
            if (!ribbon && !sprite) return;
            auto define = FCustomDefine{}; define.DefineName = ribbon ? TEXT("LIBERA_RIBBON_MATERIAL") : TEXT("LIBERA_INSTANCE_WORDS"); define.DefineValue = TEXT("1");
            node->AdditionalDefines.Add(define);
        };
        programDefine(evaluator);
        if (sprite)
        {
            // Instance custom data is readable in the vertex shader only (outside Nanite): interpolate it.
            const auto channel = [&](uint32 dataIndex, float fallback)
            {
                auto* data = NewObject<UMaterialExpressionPerInstanceCustomData>(material);
                data->DataIndex = dataIndex; data->ConstDefaultValue = fallback; expressions.AddExpression(data);
                return data;
            };
            const auto append = [&](UMaterialExpression* a, UMaterialExpression* b)
            {
                auto* node = NewObject<UMaterialExpressionAppendVector>(material);
                node->A.Connect(0, a); node->B.Connect(0, b); expressions.AddExpression(node);
                return node;
            };
            const auto interpolate = [&](UMaterialExpression* value)
            {
                auto* node = NewObject<UMaterialExpressionVertexInterpolator>(material);
                node->Input.Connect(0, value); expressions.AddExpression(node);
                return node;
            };
            auto* rgb = NewObject<UMaterialExpressionPerInstanceCustomData3Vector>(material);
            rgb->DataIndex = 0; rgb->ConstDefaultValue = FLinearColor::White; expressions.AddExpression(rgb);
            instanceColor = interpolate(append(rgb, channel(3, 1)));
            addInput(TEXT("InstanceColor"), instanceColor);
            // #351: a moving model has no word index in channel 20. Its normal takes that float: 24 are the most that fit, because the depth,
            // velocity and hit proxy passes of the engine have TEXCOORD6 for themselves.
            auto* age = append(channel(16, 0), channel(18, 0));
            addInput(TEXT("InstanceMisc"), interpolate(moving ? append(age, channel(19, 0)) : append(age, append(channel(19, 0), channel(20, 0)))));
            // Channels 4-15: the flipbook's current and next cell rects and (blend, frame position, frame count,
            // phase), read by the Sprite Flipbook / Flipbook UV / Sprite Time operations (sprite-materials.md).
            const auto channels4 = [&](uint32 first)
            {
                return interpolate(append(append(channel(first, 0), channel(first + 1, 0)), append(channel(first + 2, 0), channel(first + 3, 0))));
            };
            addInput(TEXT("SpriteCurrent"), channels4(4));
            addInput(TEXT("SpriteNext"), channels4(8));
            addInput(TEXT("SpriteTime"), channels4(12));
            if (moving)
            {
                // #351: how far the vertex is from its place at rest, in the instance's space, turned into the world; and its normal
                // in the world.
                const auto vertexNode = [&](const TCHAR* code)
                {
                    auto* node = NewObject<UMaterialExpressionCustom>(material);
                    node->Inputs.Reset();
                    node->OutputType = CMOT_Float3;
                    node->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaVertexAnimationMaterial.ush"));
                    node->Code = code;
                    expressions.AddExpression(node);
                    return node;
                };
                auto* moved = vertexNode(TEXT("return LiberaMovedPosition(Movement,Shape,BoxMin.xyz,BoxSize.xyz,Column,Place,Rest)-Rest;"));
                auto* normal = vertexNode(TEXT("return LiberaMovedNormal(Movement,Shape,BoxMin.xyz,BoxSize.xyz,Column,Place,Rest,Normal,DFToFloat3x3(GetInstanceToWorldDF(Parameters)));"));
                const TCHAR* normalInput = TEXT("Normal"); // of the second node only
                const auto input = [&](const TCHAR* inputName, UMaterialExpression* expression, int32 output = 0)
                {
                    auto item = FCustomInput{}; item.InputName = FName(inputName); item.Input.Connect(output, expression);
                    if (inputName != normalInput) moved->Inputs.Add(item);
                    normal->Inputs.Add(item);
                };
                auto* movement = NewObject<UMaterialExpressionTextureObjectParameter>(material);
                movement->ParameterName = TEXT("Movement");
                movement->Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
                movement->AutoSetSampleType(); expressions.AddExpression(movement); input(TEXT("Movement"), movement);
                for (const auto& [inputName, parameter] : {std::pair{TEXT("Shape"), TEXT("MovementShape")},
                    std::pair{TEXT("BoxMin"), TEXT("MovementBoxMin")}, std::pair{TEXT("BoxSize"), TEXT("MovementBoxSize")}})
                {
                    auto* value = NewObject<UMaterialExpressionVectorParameter>(material);
                    value->ParameterName = parameter; value->DefaultValue = FLinearColor(1, 1, 1, 1);
                    expressions.AddExpression(value);
                    input(inputName, value, 5); // RGBA
                }
                auto* column = NewObject<UMaterialExpressionTextureCoordinate>(material);
                column->CoordinateIndex = 1; expressions.AddExpression(column); input(TEXT("Column"), column);
                input(TEXT("Place"), channel(liberafx::draw::kLbVertexAnimationChannel + liberafx::draw::kLbVertexAnimationLane, 0));
                auto* rest = NewObject<UMaterialExpressionPreSkinnedPosition>(material); expressions.AddExpression(rest); input(TEXT("Rest"), rest);
                auto* restNormal = NewObject<UMaterialExpressionPreSkinnedNormal>(material); expressions.AddExpression(restNormal); input(normalInput, restNormal);
                addInput(TEXT("MovedNormal"), interpolate(normal));
                auto* world = NewObject<UMaterialExpressionTransform>(material);
                world->Input.Connect(0, moved); world->TransformSourceType = TRANSFORMSOURCE_Instance; world->TransformType = TRANSFORM_World;
                expressions.AddExpression(world);
                material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, world);
            }
            textureInput(TEXT("ParticleValues"), TEXT("ParticleValues"));
            auto* enabled = NewObject<UMaterialExpressionScalarParameter>(material);
            enabled->ParameterName = TEXT("ParticleValuesEnabled"); enabled->DefaultValue = 0;
            expressions.AddExpression(enabled); addInput(TEXT("ValuesEnabled"), enabled);
        }
        if (ribbon)
        {
            // #341: UV1 = (the value row the vertex's segment starts at, the place along it), UV2 and UV3 the strip's exact
            // colour (kLbRibbonColorUV).
            evaluator->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaRibbonMaterial.ush"));
            textureInput(TEXT("ParticleValues"), TEXT("ParticleValues"));
            const auto channel = [&](int32 index)
            {
                auto* node = NewObject<UMaterialExpressionTextureCoordinate>(material);
                node->CoordinateIndex = index; expressions.AddExpression(node);
                return node;
            };
            addInput(TEXT("Segment"), channel(1));
            auto* stripColor = NewObject<UMaterialExpressionAppendVector>(material);
            stripColor->A.Connect(0, channel(2)); stripColor->B.Connect(0, channel(3)); expressions.AddExpression(stripColor);
            instanceColor = stripColor;
            addInput(TEXT("StripColor"), stripColor);
            for (const auto* parameter : {TEXT("RibbonValueTexels"), TEXT("RibbonRepeat")})
            {
                auto* expression = NewObject<UMaterialExpressionScalarParameter>(material);
                expression->ParameterName = parameter; expressions.AddExpression(expression); addInput(parameter, expression);
            }
        }
        if (!sprite && !ribbon)
        {
            // #337: a surface without particles (metaballs) has one particle value, the colour the draw has after its Render
            // Graph, which its vertices carry. The vertex colour's output 4 is its alpha.
            auto* surfaceColor = NewObject<UMaterialExpressionAppendVector>(material);
            surfaceColor->A.Connect(0, color); surfaceColor->B.Connect(4, color); expressions.AddExpression(surfaceColor);
            addInput(TEXT("SurfaceColor"), surfaceColor);
        }
        auto scalarInput = [&](const TCHAR* inputName, const TCHAR* parameter)
        {
            auto* expression = NewObject<UMaterialExpressionScalarParameter>(material); expression->ParameterName = FName(parameter);
            expressions.AddExpression(expression); addInput(inputName, expression);
        };
        scalarInput(TEXT("Count"), TEXT("PixelCount")); scalarInput(TEXT("Output"), TEXT("PixelOutput")); scalarInput(TEXT("LocalTime"), TEXT("PixelTime"));
        scalarInput(TEXT("ExtraCount"), TEXT("ParticleExtraCount")); scalarInput(TEXT("ExtraWidth"), TEXT("ParticleExtraWidth"));
        auto* uv = NewObject<UMaterialExpressionTextureCoordinate>(material); expressions.AddExpression(uv); addInput(TEXT("UV"), uv);
        // Soft particles (soft-particles.md): the scene depth behind the pixel and the pixel's camera distance, both
        // in host units here; the evaluator gets metres. MetresPerUnit is 1 / the effect's units per metre (#162),
        // set by FLiberaProceduralScope::BindMaterial; its default fits the Unreal basis (100 units per metre).
        // Scene Depth is readable in the translucent masters only; with the opaque scene the pixel counts as far in front of it.
        if (!solid)
        {
            auto* sceneDepth = NewObject<UMaterialExpressionSceneDepth>(material); expressions.AddExpression(sceneDepth);
            auto* pixelDepth = NewObject<UMaterialExpressionPixelDepth>(material); expressions.AddExpression(pixelDepth);
            addInput(TEXT("SceneDepth"), sceneDepth); addInput(TEXT("PixelDepth"), pixelDepth);
        }
        auto* worldPosition = NewObject<UMaterialExpressionWorldPosition>(material); expressions.AddExpression(worldPosition);
        auto* cameraPosition = NewObject<UMaterialExpressionCameraPositionWS>(material); expressions.AddExpression(cameraPosition);
        auto* cameraDistance = NewObject<UMaterialExpressionDistance>(material);
        cameraDistance->A.Connect(0, worldPosition); cameraDistance->B.Connect(0, cameraPosition);
        expressions.AddExpression(cameraDistance);
        addInput(TEXT("CameraDistance"), cameraDistance);
        auto* metresPerUnit = NewObject<UMaterialExpressionScalarParameter>(material);
        metresPerUnit->ParameterName = TEXT("MetresPerUnit"); metresPerUnit->DefaultValue = 0.01f;
        expressions.AddExpression(metresPerUnit); addInput(TEXT("MetresPerUnit"), metresPerUnit);
        // #285: LOD Fade as stored (zero = fully shown), from the primitive's Custom Primitive Data.
        const TCHAR* fadeNames[] = {TEXT("LodFadeHidden"), TEXT("LodFadeRemaining"), TEXT("LodFadeDirection")};
        for (auto lane = 0; lane < LiberaMaterialLodFade::kLbLanes; ++lane)
        {
            auto* value = NewObject<UMaterialExpressionScalarParameter>(material);
            value->ParameterName = fadeNames[lane]; value->DefaultValue = 0;
            value->bUseCustomPrimitiveData = true; value->PrimitiveDataIndex = static_cast<uint8>(LiberaMaterialLodFade::kLbFirstLane + lane);
            expressions.AddExpression(value); addInput(fadeNames[lane], value);
        }
        evaluator->Code = TEXT("PixelProgramContext context;context.count=(uint)Count;context.result=(int)round(Output);context.time=LocalTime;context.extraCount=(uint)ExtraCount;context.extraWidth=(uint)ExtraWidth; ParticleMaterialValues particle;");
        evaluator->Code += sprite && !moving ? TEXT("particle.index=(uint)(InstanceMisc.w+0.5);") : TEXT("particle.index=0.0;");
        if (sprite)
        {
            evaluator->Code += TEXT("particle.color=InstanceColor;particle.standard=ParticleMaterialStandard(InstanceMisc.x,InstanceMisc.y,InstanceMisc.z);");
            evaluator->Code += TEXT("particle.wordOffset=0;particle.wordCount=0;\n#if VF_USE_PRIMITIVE_SCENE_DATA && USES_PER_INSTANCE_CUSTOM_DATA && !SHADER_USES_PRIMITIVE_UBO\n"
                "if(ValuesEnabled>3.5&&Parameters.CustomDataCount>(uint)ValuesEnabled){particle.wordOffset=Parameters.CustomDataOffset+(uint)ValuesEnabled/4u;particle.wordCount=Parameters.CustomDataCount-(uint)ValuesEnabled;}\n#endif\n");
            // #300: a negative PixelTime says that each particle carries its effect's local time (its values' unused colour).
            evaluator->Code += TEXT("if(LocalTime<0.0)context.time=ParticleValues.Load(int3((particle.index%256u)*6u+1u,particle.index/256u,0)).x;");
            // #337: a model has no sprite cell; with custom lanes (3) they are in the channels of the cells (ModelParticleValues.cs).
            for (const auto* field : {TEXT("Current"), TEXT("Next"), TEXT("Time")})
                evaluator->Code += FString::Printf(TEXT("particle.sprite%s=ValuesEnabled>1.5&&ValuesEnabled<3.5?float4(0,0,0,0):Sprite%s;"), field, field);
            for (auto block = 2; block < 6; ++block)
            {
                const TCHAR* fields[] = {TEXT(""), TEXT(""), TEXT("custom0"), TEXT("custom1"), TEXT("custom2"), TEXT("custom3")};
                const TCHAR* lanes[] = {TEXT(""), TEXT(""), TEXT("SpriteCurrent"), TEXT("SpriteNext"), TEXT("SpriteTime"), TEXT("float4(0,0,0,0)")};
                evaluator->Code += FString::Printf(TEXT("particle.%s=ValuesEnabled>3.5?float4(0,0,0,0):ValuesEnabled>2.5?%s:ValuesEnabled>1.5?float4(0,0,0,0):ValuesEnabled>0.5?ParticleValues.Load(int3((particle.index%%256u)*6u+%du,particle.index/256u,0)):float4(0,0,0,0);"), fields[block], lanes[block], block);
            }
        }
        for (auto block = 0; block < 6 && !sprite && !ribbon; ++block)
        {
            const TCHAR* fields[] = {TEXT("color"), TEXT("standard"), TEXT("custom0"), TEXT("custom1"), TEXT("custom2"), TEXT("custom3")};
            if (block == 0)
            {
                evaluator->Code += TEXT("particle.color=SurfaceColor;");
                continue;
            }
            evaluator->Code += FString::Printf(TEXT("particle.%s=float4("), fields[block]);
            for (auto lane = 0; lane < 4; ++lane)
            {
                evaluator->Code += TEXT("0.0");
                evaluator->Code += lane == 3 ? TEXT(");") : TEXT(",");
            }
        }
        // Only sprites carry flipbook values; elsewhere a sprite cell is the whole texture.
        if (!sprite && !ribbon) evaluator->Code += TEXT("particle.spriteCurrent=particle.spriteNext=particle.spriteTime=float4(0,0,0,0);");
        evaluator->Code += TEXT("particle.lodFade=float4(LodFadeHidden,LodFadeRemaining,LodFadeDirection,0);");
        // #410: the smooth normal of the mesh, moved with its vertices (#351); the engine's camera vector is the view axis of an orthographic view.
        evaluator->Code += moving ? TEXT("particle.normal=MovedNormal;") : TEXT("particle.normal=Parameters.TangentToWorld[2];");
        evaluator->Code += TEXT("particle.toward=Parameters.CameraVector;");
        // #490: LIBERA's X, Y, Z are Unreal's Y, Z, X; the axes of the view that is drawn; the plane of the triangle, where a stage has no derivatives the one seen straight on.
        evaluator->Code += TEXT("particle.axisX=float3(0,1,0);particle.axisY=float3(0,0,1);particle.axisZ=float3(1,0,0);"
            "particle.cameraX=ResolvedView.ViewRight;particle.cameraY=ResolvedView.ViewUp;particle.cameraZ=-ResolvedView.ViewForward;\n#if PIXELSHADER\n"
            "particle.acrossX=ddx(Parameters.WorldPosition_CamRelative);particle.acrossY=ddy(Parameters.WorldPosition_CamRelative);\n#else\nparticle.acrossX=particle.acrossY=float3(0,0,0);\n#endif\n");
        evaluator->Code += solid ? TEXT("particle.view=float4(65504.0,CameraDistance*MetresPerUnit,0,0);")
            : TEXT("particle.view=float4(max(SceneDepth-PixelDepth,0.0)*MetresPerUnit,CameraDistance*MetresPerUnit,0,0);");
        if (ribbon) evaluator->Code += TEXT("particle.color=StripColor;LiberaRibbonValues(particle,ParticleValues,(uint)(Segment.x+0.5),Segment.y,(uint)RibbonValueTexels);UV.x=LiberaRibbonRepeatU(UV.x,RibbonRepeat);");
        evaluator->Code += TEXT("return Count>0?EvaluatePixel(UV,particle,context,Program LIBERA_PIXEL_TEXTURES(Texture),ExtraValues,Texture_0Sampler):float4(1,1,1,1);");
        expressions.AddExpression(evaluator);
        const auto multiply = [&](UMaterialExpression* a, int32 aOutput, UMaterialExpression* b, int32 bOutput)
        {
            auto* node = NewObject<UMaterialExpressionMultiply>(material);
            node->A.Connect(aOutput, a); node->B.Connect(bOutput, b); expressions.AddExpression(node); return node;
        };
        UMaterialExpression* particleTint = instanceColor ? instanceColor : static_cast<UMaterialExpression*>(color);
        auto* rgbMask = NewObject<UMaterialExpressionComponentMask>(material); rgbMask->Input.Connect(0, evaluator);
        rgbMask->R = rgbMask->G = rgbMask->B = true; rgbMask->A = false; expressions.AddExpression(rgbMask);
        auto* alphaMask = NewObject<UMaterialExpressionComponentMask>(material); alphaMask->Input.Connect(0, evaluator);
        alphaMask->R = alphaMask->G = alphaMask->B = false; alphaMask->A = true; expressions.AddExpression(alphaMask);
        // A parameter's output 4 is its alpha; the sprite's interpolated instance colour and a ribbon's strip colour have one float4 output.
        auto* tintAlpha = NewObject<UMaterialExpressionComponentMask>(material); tintAlpha->Input.Connect(instanceColor ? 0 : 4, particleTint);
        tintAlpha->A = instanceColor != nullptr; tintAlpha->R = !instanceColor; tintAlpha->G = tintAlpha->B = false; expressions.AddExpression(tintAlpha);
        auto* tintRgb = NewObject<UMaterialExpressionComponentMask>(material); tintRgb->Input.Connect(0, particleTint);
        tintRgb->R = tintRgb->G = tintRgb->B = true; tintRgb->A = false; expressions.AddExpression(tintRgb);
        auto* rgb = multiply(multiply(multiply(rgbMask, 0, tintRgb, 0), 0, tint, 0), 0, emission, 0);
        auto* alpha = multiply(multiply(alphaMask, 0, tintAlpha, 0), 0, tint, 4);
        if (!solid)
        {
            auto* water = LiberaSpriteMaterials::WaterFade(material, metresPerUnit, error); // #470
            if (!water) return nullptr;
            alpha = multiply(alpha, 0, water, 0);
        }
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, rgb);
        if (masked)
        {
            // The material's clip value is fixed in the asset; the cutoff is a parameter, so the mask is 0 or 1.
            auto* cut = NewObject<UMaterialExpressionCustom>(material);
            cut->Inputs.Reset(); cut->OutputType = CMOT_Float1;
            programDefine(cut);
            cut->IncludeFilePaths.Add(TEXT("/LiberaGpu/Private/LiberaPixelMaterial.ush"));
            cut->Code = TEXT("return LiberaSurfaceCut(saturate(Opacity),Cutoff)?0.0:1.0;");
            auto* cutoff = NewObject<UMaterialExpressionScalarParameter>(material);
            cutoff->ParameterName = TEXT("Cutoff"); cutoff->DefaultValue = 0.5f; expressions.AddExpression(cutoff);
            auto input = FCustomInput{};
            input.InputName = TEXT("Opacity"); input.Input.Connect(0, alpha); cut->Inputs.Add(input);
            input = FCustomInput{}; input.InputName = TEXT("Cutoff"); input.Input.Connect(0, cutoff); cut->Inputs.Add(input);
            expressions.AddExpression(cut);
            material->GetEditorOnlyData()->OpacityMask.Connect(0, cut);
        }
        else if (!solid) material->GetEditorOnlyData()->Opacity.Connect(0, alpha);
        // #285: sprites and models draw only on instanced primitives (drawing.md), so every master LIBERA FX ships
        // carries the usage. These are our own assets; a user's material is never changed.
        material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        material->UpdateCachedExpressionData();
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
        // Generated only when missing; commit only a copy saved by the oldest supported Unreal (#248).
        UE_LOG(LogTemp, Display, TEXT("Generated the shipped asset %s with Unreal %s. Commit it only when saved by the oldest supported Unreal (#248)."), *filename, *FEngineVersion::Current().ToString());
    }
#endif
    if (!material)
    {
        error = TEXT("The shipped procedural material master was not cooked: ") + packageName;
        return nullptr;
    }
#if WITH_EDITOR
    // Initialize expression metadata and ask for the current platform's shaders once
    // per editor process. This reuses DDC; effects and frames reuse the master.
    material->UpdateCachedExpressionData();
    LiberaCompilingMaterials::PrepareMaster(*material);
#endif
    materials[index].Reset(material);
    return material;
}
}
}
