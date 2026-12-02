#include "LibraCpuRibbonOwnerApproval.h"

#include "LibraEditorResourceIdentityAdapter.h"
#include "LibraRibbonMaterialAuthority.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "Editor.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Serialization/Archive.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include <array>
#include <vector>

#define LOCTEXT_NAMESPACE "LibraCpuRibbonOwnerApproval"

namespace
{
FGuid GuidFromBytes(const uint8* bytes)
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            words[index] = (words[index] << 8) | bytes[index * 4 + byte];
        }
    }
    return FGuid(words[0], words[1], words[2], words[3]);
}

bool SameArtifactApproval(const FLibraCpuRibbonArtifactApproval& left, const FLibraCpuRibbonArtifactApproval& right)
{
    return left.Source == right.Source && left.SystemId == right.SystemId &&
        left.RendererId == right.RendererId && left.MaterialResourceId == right.MaterialResourceId &&
        left.ApprovedSha256 == right.ApprovedSha256;
}

bool SameArtifactApprovals(const TArray<FLibraCpuRibbonArtifactApproval>& left,
    const TArray<FLibraCpuRibbonArtifactApproval>& right)
{
    if (left.Num() != right.Num())
    {
        return false;
    }
    for (auto index = 0; index < left.Num(); ++index)
    {
        if (!SameArtifactApproval(left[index], right[index]))
        {
            return false;
        }
    }
    return true;
}

struct FEffectApprovalSnapshot
{
    TArray<FLibraCpuRibbonEffectArtifactKey> Keys;
    TArray<ULibraRibbonMaterialAuthority*> Authorities;
    TArray<UMaterialInterface*> Materials;
};

// Reads every CPU entry of an LFRD 18/19 effect (GPU systems of 19 are
// approved through their own GPU sources, not here). Fails as a whole.
bool ReadEffectApprovalSnapshot(const ULibraSpawnableAsset& source, const FGuid& readyProject,
    FEffectApprovalSnapshot& snapshot, FString& error)
{
    auto package = liberafx::SpawnablePackage{};
    auto entries = std::vector<liberafx::topology::internal::CpuRibbonPackageDescriptor>{};
    auto materials = TArray<UMaterialInterface*>{};
    if (!source.LoadPrivateCpuRibbonEffect(package, entries, materials, error))
    {
        return false;
    }
    if (entries.empty() || entries.size() > 8 || materials.Num() != static_cast<int32>(entries.size()))
    {
        error = TEXT("The CPU Ribbon effect has no approvable entry list.");
        return false;
    }
    snapshot = FEffectApprovalSnapshot{};
    for (auto index = 0; index < static_cast<int32>(entries.size()); ++index)
    {
        const auto& descriptor = entries[index];
        auto key = FLibraCpuRibbonEffectArtifactKey{};
        key.SystemId = GuidFromBytes(descriptor.systemId.data());
        key.RendererId = GuidFromBytes(descriptor.rendererId.data());
        key.MaterialResourceId = GuidFromBytes(descriptor.materialResourceId.data());
        auto* authority = source.GetPrivateRibbonEffectAuthority(index);
        if (GuidFromBytes(descriptor.projectId.data()) != readyProject || !IsValid(authority) ||
            authority->MaterialResourceId != key.MaterialResourceId || !key.SystemId.IsValid() ||
            !key.RendererId.IsValid() || !key.MaterialResourceId.IsValid())
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d project, identity or material authority does not match this source."), index);
            return false;
        }
        for (const auto& previous : snapshot.Keys)
        {
            if (previous.SystemId == key.SystemId && previous.RendererId == key.RendererId &&
                previous.MaterialResourceId == key.MaterialResourceId)
            {
                error = TEXT("The CPU Ribbon effect lists the same entry twice.");
                return false;
            }
        }
        snapshot.Keys.Add(key);
        snapshot.Authorities.Add(authority);
        snapshot.Materials.Add(materials[index]);
    }
    return true;
}

bool SameEffectApprovalSnapshot(const FEffectApprovalSnapshot& left, const FEffectApprovalSnapshot& right)
{
    if (left.Keys.Num() != right.Keys.Num() || left.Authorities != right.Authorities || left.Materials != right.Materials)
    {
        return false;
    }
    for (auto index = 0; index < left.Keys.Num(); ++index)
    {
        if (left.Keys[index].SystemId != right.Keys[index].SystemId ||
            left.Keys[index].RendererId != right.Keys[index].RendererId ||
            left.Keys[index].MaterialResourceId != right.Keys[index].MaterialResourceId)
        {
            return false;
        }
    }
    return true;
}

// Replaces ALL approvals of this effect source with exactly one approval per
// CPU entry, atomically: every material authority and the whole prospective
// registry are validated on a transient copy first, then rechecked inside the
// transaction. Approvals of other sources keep their order and content.
bool RegisterEffect(ULibraSpawnableAsset& source, ULibraRibbonProjectAuthority& project,
    const FGuid& readyProject, const FString& digest, FString& error)
{
    auto snapshot = FEffectApprovalSnapshot{};
    if (!ReadEffectApprovalSnapshot(source, readyProject, snapshot, error))
    {
        return false;
    }
    if (digest != source.GetPrivateRibbonSha256())
    {
        error = TEXT("The independently verified lowercase SHA-256 does not match this exact effect source.");
        return false;
    }
    const auto previousMaterials = project.Materials;
    const auto previousArtifacts = project.CpuDirectArtifacts;
    auto* candidate = DuplicateObject<ULibraRibbonProjectAuthority>(&project, GetTransientPackage());
    for (auto index = 0; index < snapshot.Keys.Num(); ++index)
    {
        auto* authority = snapshot.Authorities[index];
        if (!candidate->Materials.Contains(authority))
        {
            candidate->Materials.Add(authority);
        }
        if (!candidate->AuthorizesCpuDirectMaterial(readyProject, snapshot.Keys[index].MaterialResourceId, authority, error))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d: %s"), index, *error);
            return false;
        }
    }
    // Existing approvals of this source: duplicates of one entry are a broken
    // registry the owner must resolve, exactly like the single-system path.
    auto replacement = TArray<FLibraCpuRibbonArtifactApproval>{};
    int32 insertAt = INDEX_NONE;
    for (auto index = 0; index < previousArtifacts.Num(); ++index)
    {
        const auto& approval = previousArtifacts[index];
        if (approval.Source != &source)
        {
            replacement.Add(approval);
            continue;
        }
        for (auto other = index + 1; other < previousArtifacts.Num(); ++other)
        {
            const auto& next = previousArtifacts[other];
            if (next.Source == &source && next.SystemId == approval.SystemId &&
                next.RendererId == approval.RendererId && next.MaterialResourceId == approval.MaterialResourceId)
            {
                error = TEXT("This project authority contains duplicate source approvals; resolve them before registering.");
                return false;
            }
        }
        if (insertAt == INDEX_NONE)
        {
            insertAt = replacement.Num();
        }
    }
    auto approvals = TArray<FLibraCpuRibbonArtifactApproval>{};
    for (const auto& key : snapshot.Keys)
    {
        auto& entry = approvals.AddDefaulted_GetRef();
        entry.Source = &source;
        entry.SystemId = key.SystemId;
        entry.RendererId = key.RendererId;
        entry.MaterialResourceId = key.MaterialResourceId;
        entry.ApprovedSha256 = digest;
    }
    replacement.Insert(approvals, insertAt == INDEX_NONE ? replacement.Num() : insertAt);
    candidate->CpuDirectArtifacts = replacement;
    // This temporary value tests the registry only; it is never copied back.
    candidate->bCpuDirectImmutableCookedHostApproved = true;
    auto approved = FString{};
    if (!candidate->AuthorizesCpuDirectEffectArtifact(readyProject, &source, snapshot.Keys, digest, approved, error))
    {
        return false;
    }
    auto transaction = FScopedTransaction(LOCTEXT("ApproveEffectTransaction", "Register independent CPU Ribbon effect owner approval"));
    project.PreEditChange(nullptr);
    auto latest = FEffectApprovalSnapshot{};
    const auto unchanged = project.ProjectId == readyProject && project.Materials == previousMaterials &&
        SameArtifactApprovals(project.CpuDirectArtifacts, previousArtifacts) &&
        source.GetPrivateRibbonSha256() == digest &&
        ReadEffectApprovalSnapshot(source, readyProject, latest, error) &&
        SameEffectApprovalSnapshot(snapshot, latest);
    if (!unchanged)
    {
        transaction.Cancel();
        error = TEXT("Source or project authority changed during approval; no registration was written.");
        return false;
    }
    project.SetFlags(RF_Transactional);
    project.Modify();
    for (auto* authority : snapshot.Authorities)
    {
        if (!project.Materials.Contains(authority))
        {
            project.Materials.Add(authority);
        }
    }
    project.CpuDirectArtifacts = MoveTemp(replacement);
    project.PostEditChange();
    project.MarkPackageDirty();
    return true;
}
}

bool LibraCpuRibbonOwnerApproval::RegisterTrustedFile(ULibraSpawnableAsset& source,
    ULibraRibbonProjectAuthority& project, const FString& trustedFile, FString& error)
{
    check(IsInGameThread());
    if (!IsValid(&source) || !source.AssetImportData || source.AssetImportData->GetFirstFilename().IsEmpty() ||
        trustedFile.IsEmpty() ||
        !FPaths::GetExtension(trustedFile).Equals(TEXT("lfxp"), ESearchCase::IgnoreCase) ||
        FPaths::IsSamePath(trustedFile, source.AssetImportData->GetFirstFilename()))
    {
        error = TEXT("Choose a separately trusted .lfxp file, not the current imported source path.");
        return false;
    }
    const auto sourceBytes = source.GetPackageBytes();
    auto file = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*trustedFile));
    if (!file || sourceBytes.IsEmpty() || file->TotalSize() != sourceBytes.Num() ||
        sourceBytes.Num() > ULibraSpawnableAsset::MaximumPackageBytes)
    {
        error = TEXT("The independently trusted file is missing or has a different size.");
        return false;
    }
    auto buffer = TArray<uint8>{};
    buffer.SetNumUninitialized(64 * 1024);
    auto offset = int64{};
    while (offset < sourceBytes.Num())
    {
        const auto count = FMath::Min<int64>(buffer.Num(), sourceBytes.Num() - offset);
        file->Serialize(buffer.GetData(), count);
        if (file->IsError() || FMemory::Memcmp(buffer.GetData(), sourceBytes.GetData() + offset, count) != 0)
        {
            error = TEXT("The independently trusted file does not match the imported source bytes.");
            return false;
        }
        offset += count;
    }
    if (file->TotalSize() != sourceBytes.Num())
    {
        error = TEXT("The trusted file changed while being checked.");
        return false;
    }
    auto verifiedDigest = FString{};
    if (!ULibraSpawnableAsset::TryComputePrivateRibbonSha256(sourceBytes, verifiedDigest))
    {
        error = TEXT("SHA-256 is unavailable for this CPU Ribbon approval.");
        return false;
    }
    return Register(source, project, verifiedDigest, error);
}

bool LibraCpuRibbonOwnerApproval::Register(ULibraSpawnableAsset& source,
    ULibraRibbonProjectAuthority& project, const FString& independentlyVerifiedSha256, FString& error)
{
    check(IsInGameThread());
    if (!IsValid(&source) || !IsValid(&project) || project.HasAnyFlags(RF_ClassDefaultObject) ||
        (GEditor && GEditor->PlayWorld) || source.IsPrivateRibbonColorPreviewOnly() ||
        source.GetPrivateRibbonContract() != ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        error = TEXT("Select a CPU direct material asset and a project authority outside PIE.");
        return false;
    }
    auto readyProject = FGuid{};
    if (!FLibraEditorResourceIdentityAdapter::GetReadyProjectIdentity(readyProject, error) ||
        project.ProjectId != readyProject)
    {
        if (error.IsEmpty())
        {
            error = TEXT("The selected authority does not match the ready Unreal project.");
        }
        return false;
    }
    if (source.IsPrivateCpuRibbonEffect())
    {
        // Experimental LFRD 18/19 effect: one approval per CPU entry, all or none.
        return RegisterEffect(source, project, readyProject, independentlyVerifiedSha256, error);
    }
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    if (!source.LoadPrivateCpuRibbon(package, descriptor, material, error))
    {
        return false;
    }
    const auto projectId = GuidFromBytes(descriptor.projectId.data());
    const auto systemId = GuidFromBytes(descriptor.systemId.data());
    const auto rendererId = GuidFromBytes(descriptor.rendererId.data());
    const auto resourceId = GuidFromBytes(descriptor.materialResourceId.data());
    auto* materialAuthority = source.GetPrivateRibbonAuthority();
    if (projectId != readyProject || !IsValid(materialAuthority) ||
        independentlyVerifiedSha256 != source.GetPrivateRibbonSha256())
    {
        error = TEXT("The project, independently verified lowercase SHA-256, or material authority does not match this exact source.");
        return false;
    }

    // Validate the entire prospective registry without mutating the real asset.
    const auto previousMaterials = project.Materials;
    const auto previousArtifacts = project.CpuDirectArtifacts;
    auto* candidate = DuplicateObject<ULibraRibbonProjectAuthority>(&project, GetTransientPackage());
    if (!candidate->Materials.Contains(materialAuthority))
    {
        candidate->Materials.Add(materialAuthority);
    }
    if (!candidate->AuthorizesCpuDirectMaterial(projectId, resourceId, materialAuthority, error))
    {
        return false;
    }
    int32 existing = INDEX_NONE;
    for (auto index = 0; index < candidate->CpuDirectArtifacts.Num(); ++index)
    {
        if (candidate->CpuDirectArtifacts[index].Source == &source)
        {
            if (existing != INDEX_NONE)
            {
                error = TEXT("This project authority contains duplicate source approvals; resolve them before registering.");
                return false;
            }
            existing = index;
        }
    }
    auto entry = FLibraCpuRibbonArtifactApproval{};
    entry.Source = &source;
    entry.SystemId = systemId;
    entry.RendererId = rendererId;
    entry.MaterialResourceId = resourceId;
    entry.ApprovedSha256 = independentlyVerifiedSha256;
    if (existing == INDEX_NONE)
    {
        candidate->CpuDirectArtifacts.Add(entry);
    }
    else
    {
        candidate->CpuDirectArtifacts[existing] = entry;
    }
    // This temporary value tests the registry only; it is never copied back.
    candidate->bCpuDirectImmutableCookedHostApproved = true;
    auto approved = FString{};
    if (!candidate->AuthorizesCpuDirectArtifact(projectId, systemId, rendererId, resourceId,
        &source, independentlyVerifiedSha256, approved, error))
    {
        return false;
    }
    auto transaction = FScopedTransaction(LOCTEXT("ApproveTransaction", "Register independent CPU Ribbon owner approval"));
    project.PreEditChange(nullptr);
    auto latestPackage = liberafx::SpawnablePackage{};
    auto latestDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* latestMaterial = static_cast<UMaterialInterface*>(nullptr);
    auto unchanged = project.ProjectId == projectId && project.Materials == previousMaterials &&
        project.CpuDirectArtifacts.Num() == previousArtifacts.Num() &&
        source.GetPrivateRibbonSha256() == independentlyVerifiedSha256 &&
        source.LoadPrivateCpuRibbon(latestPackage, latestDescriptor, latestMaterial, error) &&
        latestMaterial == material && source.GetPrivateRibbonAuthority() == materialAuthority &&
        GuidFromBytes(latestDescriptor.projectId.data()) == projectId &&
        GuidFromBytes(latestDescriptor.systemId.data()) == systemId &&
        GuidFromBytes(latestDescriptor.rendererId.data()) == rendererId &&
        GuidFromBytes(latestDescriptor.materialResourceId.data()) == resourceId;
    for (auto index = 0; unchanged && index < previousArtifacts.Num(); ++index)
    {
        const auto& before = previousArtifacts[index];
        const auto& after = project.CpuDirectArtifacts[index];
        unchanged = before.Source == after.Source && before.SystemId == after.SystemId &&
            before.RendererId == after.RendererId && before.MaterialResourceId == after.MaterialResourceId &&
            before.ApprovedSha256 == after.ApprovedSha256;
    }
    if (!unchanged)
    {
        transaction.Cancel();
        error = TEXT("Source or project authority changed during approval; no registration was written.");
        return false;
    }
    project.SetFlags(RF_Transactional);
    project.Modify();
    if (!project.Materials.Contains(materialAuthority))
    {
        project.Materials.Add(materialAuthority);
    }
    if (existing == INDEX_NONE)
    {
        project.CpuDirectArtifacts.Add(entry);
    }
    else
    {
        project.CpuDirectArtifacts[existing] = entry;
    }
    project.PostEditChange();
    project.MarkPackageDirty();
    return true;
}

#undef LOCTEXT_NAMESPACE
