#pragma once

#include "LiberaNativeState.h"
#include "LiberaRuntimeTypes.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

/// Core's bytes of a node's id, for one call.
struct FLiberaNodeBytes
{
    uint8 Bytes[16];
    explicit FLiberaNodeBytes(const FGuid& id) { LiberaNodeIdBytes(id, Bytes); }
    operator const uint8*() const { return Bytes; }
};

/// What ULiberaSpawnableComponent::AccessHost gives: the effect's host with the scope of the effect or of one of its instances, or why
/// nobody may touch the host now. Keep it for no longer than the calls at hand: whatever ends the effect ends the host.
struct FLiberaHostAccess
{
    liberafx::SpawnableHost* Host = nullptr;
    liberafx::SpawnableScope Scope;
    ELiberaRuntimeResult Result = ELiberaRuntimeResult::NotReady; // why Host is null

    explicit operator bool() const { return Host != nullptr; }
    liberafx::SpawnableHost* operator->() const { return Host; }
    /// The group of the instance; null for the effect itself.
    const uint8* Container() const { return Scope.kind == liberafx::SpawnableScopeKind::Instance ? Scope.containerId : nullptr; }
    /// A node's value in the scope, now or as step `step` of the last advance left it (#147).
    ELiberaRuntimeResult ReadValue(const FGuid& node, FVector4& value, int32& width, int32 step = -1) const;
};
