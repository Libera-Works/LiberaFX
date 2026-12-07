// Verification only (LIBERAFX_GODOT_TEST_HOOKS): the private spatial session's control state,
// shared by PackageGpuRenderer's destructor and LiberaFxGodotGpuSpatial.cpp.
#pragma once
#include "LiberaFxGodotGpuImpl.h"

#ifdef LIBERAFX_GODOT_TEST_HOOKS
namespace liberafx::godot_adapter {

// Included in godot_adapter namespace AFTER Impl. Controller-owned, not
// Impl-owned: generation deleters/resources retain Impl without a strong cycle.
struct PackageGpuRenderer::SpatialVerification final {
    Impl::SelectedFrame selected;
    Impl::SelectedLease held;
    Impl::SelectedFrame alias;
    gpu::VerificationEventCursor eventCursor{};
    bool hasEventCursor = false;

    void revoke() noexcept
    {
        for (const auto& frame : {selected, held.snapshot, alias})
        {
            if (!frame)
            {
                continue;
            }
            frame->admission->close();
            frame->host->cancelScope();
            frame->owner->scopeEpoch->close();
            frame->owner->epoch->close();
            if (frame->scenes)
            {
                frame->scenes->admission->close();
            }
        }
    }

    auto cancel() -> Result
    {
        revoke();
        auto result = Result::Ok;
        for (const auto& frame : {selected, held.snapshot, alias})
        {
            if (frame && Impl::closeSceneConsumers(frame->scenes) != Result::Ok)
            {
                result = Result::NotReady;
            }
        }
        selected.reset();
        return result; // Held lease still pins GPU/VM/mesh; no completion claim.
    }

    ~SpatialVerification()
    {
        try
        {
            cancel();
        }
        catch (...)
        {
            UtilityFunctions::push_error("Private spatial cancellation failed; resources remain pinned");
        }
        held = {}; // Final consumer performs ordered removal + actual GPU wait.
        alias.reset();
    }
};

struct PackageGpuRenderer::SpatialControl final {
    std::shared_ptr<Impl> context;
    std::unique_ptr<SpatialVerification> session;
    bool busy = false, cancelled = false; // Serialized owning main thread only.
};

struct SpatialCallGuard final {
    // Type-erased cleanup avoids exposing the private control type.
    std::function<void()> leave;
    ~SpatialCallGuard() { leave(); }
};

} // namespace liberafx::godot_adapter
#endif
