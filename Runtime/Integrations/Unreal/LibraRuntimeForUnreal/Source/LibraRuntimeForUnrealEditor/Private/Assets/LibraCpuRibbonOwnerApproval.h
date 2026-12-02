#pragma once

#include "CoreMinimal.h"

class ULibraRibbonProjectAuthority;
class ULibraSpawnableAsset;

namespace LibraCpuRibbonOwnerApproval
{
    // The digest must come from an independent owner-controlled verification
    // of the exact LFXP bytes, not from its companion. Host approval is untouched.
    // For an experimental LFRD 18/19 effect source, every CPU entry is approved
    // at once (same digest, all material authorities) and replaces exactly the
    // approvals of that source; GPU systems of LFRD 19 are not covered here.
    bool Register(ULibraSpawnableAsset& source, ULibraRibbonProjectAuthority& project,
        const FString& independentlyVerifiedSha256, FString& error);
    // Explicit owner selection and attestation of a separately trusted file.
    // Byte equality is checked; this cannot establish that file's provenance.
    bool RegisterTrustedFile(ULibraSpawnableAsset& source, ULibraRibbonProjectAuthority& project,
        const FString& trustedFile, FString& error);
}
