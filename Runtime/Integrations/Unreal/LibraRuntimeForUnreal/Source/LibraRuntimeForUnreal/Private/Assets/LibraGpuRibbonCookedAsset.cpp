#include "Assets/LibraGpuRibbonCookedAsset.h"
#include "Assets/LibraGpuRibbonAuthority.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"

ULibraGpuRibbonCookedAsset::ULibraGpuRibbonCookedAsset()
{
    Limitations = NSLOCTEXT("LibraGpuRibbon", "CookedLimitations",
        "EXPERIMENTAL ACTUAL MATERIAL: immutable cooked UE5.8/DX12/single-GPU only; NEVER Editor/PIE. "
        "Use existing Libra Effect.GpuEffect, or the separately exported Spawnable package's exact prototype bindings. Finite actor translation is only an unconnected spawn Position default; explicit Position and existing World history are not transformed. Actor rotation/scale are not applied automatically; capacity 1..1000000 subject to GPU memory and vertex-count budgets, static authored rate. "
        "Particles/Trail/vertices remain absolute World float: distant particles or sub-ULP widths/motion can lose precision. Non-origin placement does not solve this; no LWC precision guarantee. Pre-view translation cannot recover lost values; World-origin shifts stop playback without rebasing. "
        "Set EffectAxes=(1,2,3), HostUnitsPerMetre=1; no AssetBindings/camera override. "
        "Single/Cross: restricted unlit translucent RGBA/UV0 material; no normal/cross-effect transparent sorting. "
        "Width profile/wave require explicit v13; old v9/v11 do not support them. Float GPU/CPU numerical equivalence unverified. "
        "Shared topology needs explicit LFGD2/source3/metadata7: one Ribbon and one camera-facing builtin-white Sprite, same generation and shared failure gate; Sprite has no texture/material/animation overrides. Local and actual-material PIE remain unsupported. "
        "Content digest is NOT a signature or compiler-provenance proof. No GPU/gameplay ACK. "
        "Native/resource lifetime extends past Stop through retirement; performance/pixels unverified.");
}

bool ULibraGpuRibbonCookedAsset::ValidateCookedSource(FString& error) const
{
    check(IsInGameThread());
    const auto descriptor = GetPrivateRibbonDelivery();
    if (!IsRibbonCookedPackage() || !descriptor || descriptor->bDiagnosticOnly)
    {
        error = TEXT("Expected cooked GPU Single v9/Cross v11/profile v13/private Trail v15; diagnostic v8/v10/v12/v14 and raw LFGD are not this asset.");
        return false;
    }
    const auto snapshot = CreatePrivateRibbonSnapshot(GetTransientPackage(),
        descriptor->ProjectId, descriptor->SystemId, error);
    if (!snapshot || !snapshot->ValidatePrivateRibbonManifest(error) ||
        snapshot->HasDynamicSpawnRate() || snapshot->GetAuthoredSpawnRate() < 0)
    {
        if (error.IsEmpty())
        {
            error = TEXT("Cooked GPU Ribbon requires a complete immutable v9/v11/v13/v15 pair and explicit static spawn rate.");
        }
        return false;
    }
    error.Reset();
    return true;
}

#if WITH_EDITOR
void ULibraGpuRibbonCookedAsset::WithdrawCookedAuthority()
{
    RevokePrivateRibbonApprovalsFor(this);
    Authority = nullptr;
    LastRegistrationError = TEXT("Cooked owner registration withdrawn; explicitly register the independently trusted pair/material again.");
}

bool ULibraGpuRibbonCookedAsset::SetCookedAuthority(ULibraGpuRibbonAuthority* authority, FString& error)
{
    check(IsInGameThread());
    RevokePrivateRibbonApprovalsFor(this);
    Authority = nullptr;
    if (!IsValid(authority) || !ValidateCookedSource(error) ||
        !authority->ValidateRegistration(this, error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Independent trusted v9/v11/v13/v15 source/material registration is required; diagnostic consent does not authorize cooked playback.");
        }
        LastRegistrationError = error;
        return false;
    }
    Authority = authority;
    LastRegistrationError.Reset();
    return true;
}
#endif
