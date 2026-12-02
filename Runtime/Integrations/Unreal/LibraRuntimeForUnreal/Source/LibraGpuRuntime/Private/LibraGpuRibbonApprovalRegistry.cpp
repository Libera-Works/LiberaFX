#include "LibraGpuRibbonApprovalRegistry.h"
#include "LibraGpuDeferredRetirement.h"
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#if WITH_EDITOR
#include "Materials/Material.h"
#include "UObject/UObjectGlobals.h"
#endif
#include <array>

namespace LibraGpuPrivate
{
    static auto acceptingApprovals = false;
    struct FApprovalRegistration final
    {
        std::weak_ptr<void> lifetime;
        std::weak_ptr<FLibraGpuRibbonApprovalEpoch> epoch;
        std::weak_ptr<liberafx::gpu::GenerationEpoch> scope;
        std::weak_ptr<liberafx::gpu::GenerationEpoch> admission;
        // GT equality/Outer keys only. Material lane pins objects separately;
        // preview lifetime pins ONLY native/RHI state, never these UObjects.
        TArray<const UObject*> objects;
    };

    static auto approvalRegistrations()
        -> std::array<FApprovalRegistration, retirementCapacity>&
    {
        static auto* registrations = new std::array<FApprovalRegistration, retirementCapacity>{};
        return *registrations;
    }

    bool registerRibbonPreviewApproval(const std::shared_ptr<void>& lifetime,
        const std::shared_ptr<FLibraGpuRibbonApprovalEpoch>& epoch, uint64 revision,
        const TArray<const UObject*>& keys,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& scope,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& admission)
    {
        check(IsInGameThread());
        if (!acceptingApprovals || !lifetime || !epoch || !revision ||
            epoch->GetRevision() != revision || keys.IsEmpty() || keys.Num() > 5 ||
            !scope || !admission || !liberafx::gpu::captureGeneration(scope).isCurrent() ||
            !liberafx::gpu::captureGeneration(admission).isCurrent())
        {
            return false;
        }
        for (const auto key : keys)
        {
            if (!IsValid(key))
            {
                return false;
            }
        }
        for (auto& registration : approvalRegistrations())
        {
            if (registration.lifetime.expired())
            {
                registration = {};
                registration.lifetime = lifetime;
                registration.epoch = epoch;
                registration.scope = scope;
                registration.admission = admission;
                registration.objects = keys; // Weak equality/Outer keys, never RT dereferenced.
                return true;
            }
        }
        return false;
    }

    bool registerRibbonApproval(const std::shared_ptr<void>& lifetime,
        const FLibraGpuRibbonMaterialApproval& approval, const UObject* effect,
        const TArray<const UObject*>& dependencies,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& scope,
        const std::shared_ptr<liberafx::gpu::GenerationEpoch>& admission)
    {
        check(IsInGameThread());
        if (!lifetime || !scope || !admission ||
            !liberafx::gpu::captureGeneration(scope).isCurrent() ||
            !liberafx::gpu::captureGeneration(admission).isCurrent() ||
            !approval.Epoch || approval.Revision == 0 ||
            approval.Epoch->GetRevision() != approval.Revision ||
            !effect || !approval.ProjectAuthority || !approval.ContentAuthority || !approval.Authority ||
            !approval.Material || dependencies.Num() > ribbonMaterialDependencyLimit)
        {
            return false;
        }
        for (auto& registration : approvalRegistrations())
        {
            if (registration.lifetime.expired())
            {
                registration = {};
                registration.lifetime = lifetime;
                registration.epoch = approval.Epoch;
                registration.scope = scope;
                registration.admission = admission;
                registration.objects.Add(effect);
                registration.objects.Add(approval.ProjectAuthority);
                registration.objects.Add(approval.ContentAuthority);
                registration.objects.Add(approval.Authority);
                registration.objects.Add(approval.Material);
                for (const auto dependency : dependencies)
                {
                    if (dependency)
                    {
                        registration.objects.AddUnique(dependency);
                    }
                }
                return true;
            }
        }
        return false; // Same whole-physical-owner bound; never grow unbounded.
    }
}

std::shared_ptr<FLibraGpuRibbonApprovalEpoch> CreatePrivateRibbonApprovalEpoch(uint64 revision)
{
    check(IsInGameThread());
    if (!revision || !LibraGpuPrivate::acceptingApprovals)
    {
        return {};
    }
    try
    {
        return std::shared_ptr<FLibraGpuRibbonApprovalEpoch>(new FLibraGpuRibbonApprovalEpoch(revision));
    }
    catch (...)
    {
        return {};
    }
}

void RevokePrivateRibbonApprovalEpoch(const std::shared_ptr<FLibraGpuRibbonApprovalEpoch>& epoch)
{
    check(IsInGameThread());
    if (!epoch)
    {
        return;
    }
    epoch->value.store(0, std::memory_order_release);
    for (auto& registration : LibraGpuPrivate::approvalRegistrations())
    {
        if (!registration.lifetime.expired() && registration.epoch.lock() == epoch)
        {
            if (const auto admission = registration.admission.lock())
            {
                admission->close();
            }
            if (const auto scope = registration.scope.lock())
            {
                scope->close();
            }
        }
    }
}

void RevokePrivateRibbonApprovalsFor(const UObject* object)
{
    check(IsInGameThread());
    if (!object)
    {
        return;
    }
    for (auto& registration : LibraGpuPrivate::approvalRegistrations())
    {
        if (registration.lifetime.expired())
        {
            registration = {};
        }
        else
        {
            auto matches = false;
            // Material expressions/editor-only subobjects are keyed through
            // their owning asset. GT only: never chase UObjects on RT.
            for (auto owner = object; owner && !matches; owner = owner->GetOuter())
            {
                // World is a cleanup equality key, not an authority for every
                // scratch UObject/component beneath it. Unrelated child GC
                // must not revoke all effects in that scene.
                matches = (owner == object || !owner->IsA<UWorld>()) &&
                    registration.objects.Contains(owner);
            }
            if (matches)
            {
                RevokePrivateRibbonApprovalEpoch(registration.epoch.lock());
            }
        }
    }
}

namespace LibraGpuPrivate
{
    static FDelegateHandle worldCleanupHook;
#if WITH_EDITOR
    static FDelegateHandle objectModifiedHook;
    static FDelegateHandle materialCompiledHook;

    static void revokeModifiedObject(UObject* object)
    {
        if (IsInGameThread())
        {
            RevokePrivateRibbonApprovalsFor(object);
        }
    }

    static void revokeCompiledMaterial(UMaterialInterface* material)
    {
        if (IsInGameThread())
        {
            RevokePrivateRibbonApprovalsFor(material);
        }
    }
#endif

    static void revokeWorld(UWorld* world, bool, bool)
    {
        RevokePrivateRibbonApprovalsFor(world);
    }

    void startupRibbonApprovals()
    {
        check(IsInGameThread());
        acceptingApprovals = true;
        worldCleanupHook = FWorldDelegates::OnWorldCleanup.AddStatic(&revokeWorld);
#if WITH_EDITOR
        objectModifiedHook = FCoreUObjectDelegates::OnObjectModified.AddStatic(&revokeModifiedObject);
        materialCompiledHook = UMaterial::OnMaterialCompilationFinished().AddStatic(&revokeCompiledMaterial);
#endif
    }

    void shutdownRibbonApprovals()
    {
        check(IsInGameThread());
        acceptingApprovals = false;
        FWorldDelegates::OnWorldCleanup.Remove(worldCleanupHook);
        worldCleanupHook.Reset();
#if WITH_EDITOR
        FCoreUObjectDelegates::OnObjectModified.Remove(objectModifiedHook);
        objectModifiedHook.Reset();
        UMaterial::OnMaterialCompilationFinished().Remove(materialCompiledHook);
        materialCompiledHook.Reset();
#endif
        for (auto& registration : approvalRegistrations())
        {
            RevokePrivateRibbonApprovalEpoch(registration.epoch.lock());
        }
    }
}
