#pragma once

#include "CoreMinimal.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Engine/Texture2D.h"
#include "Hash/Blake3.h"

namespace LibraGpuPrivate
{
    inline constexpr auto ribbonMaterialChainLimit = 16;
    inline constexpr auto ribbonMaterialTextureLimit = 64;
    // At most 15 strict parents, 64 textures and one world-cleanup key.
    inline constexpr auto ribbonMaterialDependencyLimit =
        ribbonMaterialChainLimit + ribbonMaterialTextureLimit;

    // GT structural resolution only, NOT authorization or a render-resource
    // pin. Never use GetMaterial(): an invalid instance parent may resolve to
    // an engine default material. Validate the entire bounded chain first.
    // This subset inherits the base shader; instances override uniform scalar,
    // vector and texture parameters, not static permutations/material layers.
    inline auto resolveRibbonMaterialSource(UMaterialInterface* material,
        TArray<UMaterialInterface*>& chain) -> UMaterial*
    {
        check(IsInGameThread());
        chain.Reset();
        auto current = material;
        while (IsValid(current))
        {
            if (chain.Num() == ribbonMaterialChainLimit || chain.Contains(current))
            {
                break;
            }
            chain.Add(current);
            if (const auto base = Cast<UMaterial>(current))
            {
                return base;
            }
            const auto instance = Cast<UMaterialInstanceConstant>(current);
            if (!instance || instance->bHasStaticPermutationResource || instance->HasStaticParameters() ||
                !instance->DoubleVectorParameterValues.IsEmpty() ||
                !instance->TextureCollectionParameterValues.IsEmpty() ||
                !instance->ParameterCollectionParameterValues.IsEmpty() ||
                !instance->RuntimeVirtualTextureParameterValues.IsEmpty() ||
                !instance->SparseVolumeTextureParameterValues.IsEmpty() ||
                !instance->FontParameterValues.IsEmpty())
            {
                break;
            }
            for (const auto& texture : instance->TextureParameterValues)
            {
                if (!IsValid(texture.ParameterValue.Get()) || !texture.ParameterValue->IsA<UTexture2D>())
                {
                    chain.Reset();
                    return nullptr;
                }
            }
            current = instance->Parent.Get();
        }
        chain.Reset(); // A partial chain must never be treated as a valid source.
        return nullptr;
    }

    // FName's comparison hash and FString::ToLower use TChar::ToLower (ASCII
    // case fold). Preserve the FULL object/outer path, separators, numeric
    // suffixes and non-ASCII characters. No filesystem/redirector resolution
    // or process-local comparison/display FName IDs enter the fingerprint.
    inline auto ribbonMaterialObjectPathIdentity(const FString& path) -> FString
    {
        return path.ToLower();
    }

    // Called only for a successfully resolved chain, at existing owner
    // registration/revalidation/admission. No per-frame hashing. Base-only
    // records retain their existing StateId matching and need no new field.
    // This is a consistency fingerprint, NOT provenance or another authority.
    inline auto ribbonMaterialUniformRevision(const TArray<UMaterialInterface*>& chain) -> FString
    {
        check(IsInGameThread());
        if (chain.Num() < 2)
        {
            return {};
        }
        auto hash = FBlake3{};
        const auto word = [&hash](uint32 value)
        {
            const uint8 bytes[]{uint8(value), uint8(value >> 8), uint8(value >> 16), uint8(value >> 24)};
            hash.Update(bytes, sizeof(bytes));
        };
        const auto text = [&hash, &word](const FString& value)
        {
            const auto utf8 = FTCHARToUTF8(*value);
            word(uint32(utf8.Length()));
            hash.Update(utf8.Get(), uint64(utf8.Length()));
        };
        const auto scalar = [&word](float value)
        {
            auto bits = uint32{};
            static_assert(sizeof(value) == sizeof(bits));
            FMemory::Memcpy(&bits, &value, sizeof(bits));
            word(bits);
        };
        const auto parameter = [&text, &word](const FMaterialParameterInfo& info)
        {
            text(info.Name.ToString().ToLower()); // FName comparison is case-insensitive.
            word(uint32(info.Association));
            word(uint32(info.Index));
        };
        text(TEXT("LibraGpu.RibbonUniformRevision.2"));
        word(uint32(chain.Num()));
        for (const auto material : chain)
        {
            text(ribbonMaterialObjectPathIdentity(material->GetPathName()));
            const auto instance = Cast<UMaterialInstanceConstant>(material);
            if (!instance)
            {
                continue;
            }
            // Explicit field encoding: no padding, pointers or FName-pool IDs.
            // Exclude editor-only ParameterStateId and authoring ExpressionGUID;
            // neither is the runtime parameter name/association/index.
            word(uint32(instance->ScalarParameterValues.Num()));
            for (const auto& value : instance->ScalarParameterValues)
            {
                parameter(value.ParameterInfo);
                scalar(value.ParameterValue);
            }
            word(uint32(instance->VectorParameterValues.Num()));
            for (const auto& value : instance->VectorParameterValues)
            {
                parameter(value.ParameterInfo);
                scalar(value.ParameterValue.R);
                scalar(value.ParameterValue.G);
                scalar(value.ParameterValue.B);
                scalar(value.ParameterValue.A);
            }
            word(uint32(instance->TextureParameterValues.Num()));
            for (const auto& value : instance->TextureParameterValues)
            {
                parameter(value.ParameterInfo);
                text(ribbonMaterialObjectPathIdentity(value.ParameterValue->GetPathName()));
            }
        }
        return LexToString(hash.Finalize());
    }
}
