#include "Components/LiberaSpawnableComponent.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "GameFramework/Actor.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

// #165 bones and sockets as points of this effect (docs/design/bones.md). Core has the rules of the list; this file finds
// the mesh, hands over the names of its bones and sockets, and gives the transforms of the chosen ones in the owner's
// space before every step. The effect ticks after those meshes, so it sees the pose of the same frame.
namespace
{
// A name or mesh that is missing may come later (a weapon in the hand): it is looked for again after so many steps.
constexpr int32 BoneSlotLookAgain = 30;

FTransform BoneSlotOwner(const ULiberaSpawnableComponent& component)
{
    const auto* owner = component.GetOwner();
    const auto* placement = component.OwnerPlacement();
    return placement ? placement->GetComponentTransform() : owner ? owner->GetActorTransform() : FTransform::Identity;
}

// #443: the tick that writes the bones which physics moves (a ragdoll), after the mesh's own tick. The engine registers it only
// while physics moves the mesh, so waiting for it costs other effects nothing. It is protected, and this is its only way out.
struct FPhysicsPoseTick : USkeletalMeshComponent
{
    using USkeletalMeshComponent::EndPhysicsTickFunction;
    static FTickFunction* Of(UActorComponent* component)
    {
        auto* mesh = Cast<USkeletalMeshComponent>(component);
        return mesh ? &(mesh->*(&FPhysicsPoseTick::EndPhysicsTickFunction)) : nullptr;
    }
};

// The mesh of a slot that names none. Null with `why` when there is none, or no way to tell which one.
USkinnedMeshComponent* FindBoneSlotMesh(const ULiberaSpawnableComponent& component, FString& why)
{
    for (const auto* at = component.OwnerPlacement(); at; at = at->GetAttachParent())
        if (const auto* mesh = Cast<USkinnedMeshComponent>(at)) return const_cast<USkinnedMeshComponent*>(mesh);
    auto meshes = TArray<USkinnedMeshComponent*>{};
    if (const auto* owner = component.GetOwner()) owner->GetComponents<USkinnedMeshComponent>(meshes);
    if (meshes.Num() == 1) return meshes[0];
    if (meshes.IsEmpty())
    {
        why = TEXT("no skeleton was found. Attach the effect to a skeletal mesh, or set Skeleton.");
        return nullptr;
    }
    why = TEXT("the owner has more than one skeletal mesh. Attach the effect to one of them, or set Skeleton. It has: ");
    for (auto index = 0; index < meshes.Num(); ++index) why += (index ? TEXT(", ") : TEXT("")) + meshes[index]->GetName();
    return nullptr;
}

// Bones in the order of the skeleton, then sockets. A socket with the name of a bone is one name: Unreal gives the socket.
TArray<FName> BoneSlotNames(const USkinnedMeshComponent& mesh)
{
    auto names = TArray<FName>{};
    auto known = TSet<FName>{};
    const auto add = [&](FName name)
    {
        auto twice = false;
        known.Add(name, &twice);
        if (!twice && !name.IsNone()) names.Add(name);
    };
    for (auto bone = 0; bone < mesh.GetNumBones(); ++bone) add(mesh.GetBoneName(bone));
    for (const auto& name : mesh.GetAllSocketNames()) add(name);
    return names;
}

// The bone that a point hangs on (for a bone itself), and where the reference pose has it, in the space of the mesh.
int32 BoneSlotRest(const USkinnedMeshComponent& mesh, FName point, FTransform& rest)
{
    rest = FTransform::Identity;
    const auto* asset = mesh.GetSkinnedAsset();
    if (!asset || point.IsNone()) return INDEX_NONE;
    const auto& skeleton = asset->GetRefSkeleton();
    const auto bone = skeleton.FindBoneIndex(mesh.GetSocketBoneName(point));
    for (auto at = bone; at != INDEX_NONE; at = skeleton.GetParentIndex(at)) rest = rest * skeleton.GetRefBonePose()[at];
    return bone;
}

// A row-vector UE matrix as a row-major column-vector 3x4.
void PutBoneSlotMatrix(const FMatrix& matrix, float* out)
{
    for (auto row = 0; row < 3; ++row)
        for (auto column = 0; column < 4; ++column) out[row * 4 + column] = static_cast<float>(matrix.M[column][row]);
}
}

void ULiberaSpawnableComponent::SetBoneSlot(const FString& Slot, const FString& Bones, USkinnedMeshComponent* Skeleton)
{
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    auto* entry = BoneSlots.FindByPredicate([&](const FLiberaBoneSlot& item) { return item.Slot == Slot; });
    if (!entry) entry = &BoneSlots.AddDefaulted_GetRef();
    entry->Slot = Slot;
    entry->Bones = Bones;
    entry->Skeleton = Skeleton;
}

void ULiberaSpawnableComponent::FollowBonePose(USkinnedMeshComponent& mesh) const
{
    // A placed Libera Effect ticks its playback, whose own tick is off: that component has to wait.
    auto* ticking = BoneTickOwner.Get();
    if (!ticking)
    {
        ticking = const_cast<USceneComponent*>(PlacementSource.Get());
        if (!ticking) ticking = const_cast<ULiberaSpawnableComponent*>(this);
        BoneTickOwner = ticking;
    }
    for (auto* pose : {&mesh, mesh.LeaderPoseComponent.Get()})
    {
        if (!pose || pose->GetWorld() != GetWorld() || BonePrerequisites.Contains(pose)) continue;
        ticking->AddTickPrerequisiteComponent(pose);
        if (auto* physics = FPhysicsPoseTick::Of(pose)) ticking->PrimaryComponentTick.AddPrerequisite(pose, *physics);
        BonePrerequisites.Add(pose);
    }
}

void ULiberaSpawnableComponent::ReleaseBoneSlots() const
{
    if (auto* ticking = BoneTickOwner.Get())
        for (const auto& pose : BonePrerequisites)
            if (auto* component = pose.Get())
            {
                ticking->RemoveTickPrerequisiteComponent(component);
                if (auto* physics = FPhysicsPoseTick::Of(component)) ticking->PrimaryComponentTick.RemovePrerequisite(component, *physics);
            }
    BonePrerequisites.Reset();
    BoneTickOwner.Reset();
    BoneSlotStates.Reset();
    PackageBoneSlots.Reset();
    bPackageBoneSlotsRead = false;
}

liberafx::Result ULiberaSpawnableComponent::PublishBoneSlots(liberafx::SpawnableHost& host) const
{
    if (!bPackageBoneSlotsRead)
    {
        for (const auto& [slot, bones] : host.pointSetBoneLists())
        {
            auto& entry = PackageBoneSlots.AddDefaulted_GetRef();
            entry.Slot = UTF8_TO_TCHAR(slot.c_str());
            entry.Bones = UTF8_TO_TCHAR(bones.c_str());
        }
        bPackageBoneSlotsRead = true;
    }
    if (BoneSlots.IsEmpty() && BoneSlotStates.IsEmpty() && PackageBoneSlots.IsEmpty()) return liberafx::Result::Ok;
    LiberaSharedEffects::JoinAdvance(GetWorld()); // #256: the advance in flight is done
    // The slots of this component, then those of the effect that it says nothing about. Core's list counts for an empty one.
    struct FEntry
    {
        const FString& Slot;
        const FString& Bones;
        USkinnedMeshComponent* Skeleton;
    };
    auto entries = TArray<FEntry, TInlineAllocator<8>>{};
    const auto named = [](const TArray<FLiberaBoneSlot>& list, const FString& slot)
    {
        return list.FindByPredicate([&](const FLiberaBoneSlot& item) { return item.Slot == slot; });
    };
    for (const auto& item : BoneSlots)
    {
        if (item.Slot.IsEmpty()) continue;
        const auto* package = item.Bones.IsEmpty() ? named(PackageBoneSlots, item.Slot) : nullptr;
        entries.Add({item.Slot, package ? package->Bones : item.Bones, item.Skeleton.Get()});
    }
    for (const auto& item : PackageBoneSlots)
        if (!item.Bones.IsEmpty() && !named(BoneSlots, item.Slot)) entries.Add({item.Slot, item.Bones, nullptr});
    // A slot that left the component is empty from now on.
    for (auto index = BoneSlotStates.Num() - 1; index >= 0; --index)
    {
        const auto& state = BoneSlotStates[index];
        if (entries.ContainsByPredicate([&](const FEntry& item) { return item.Slot == state.Slot; })) continue;
        auto none = std::vector<std::uint32_t>{};
        auto message = std::string{};
        const auto result = host.setPointSetBones(TCHAR_TO_UTF8(*state.Slot), "", nullptr, 0, none, message);
        if (result != liberafx::Result::Ok) return result;
        BoneSlotStates.RemoveAt(index);
    }
    const auto owner = BoneSlotOwner(*this);
    const auto* placement = OwnerPlacement();
    const auto* attached = placement ? placement->GetAttachParent() : nullptr;
    auto matrices = TArray<float>{}, bonesNow = TArray<float>{}, bonesAtRest = TArray<float>{};
    for (const auto& entry : entries)
    {
        auto* state = BoneSlotStates.FindByPredicate([&](const FLiberaBoneSlotState& item) { return item.Slot == entry.Slot; });
        if (!state)
        {
            state = &BoneSlotStates.AddDefaulted_GetRef();
            state->Slot = entry.Slot;
            state->CoreSlot = liberafx::sharedName(TCHAR_TO_UTF8(*entry.Slot));
        }
        const auto slot = state->CoreSlot;
        const auto* known = state->Mesh.Get();
        const auto current = state->bFound && state->Bones == entry.Bones && state->Named.Get() == entry.Skeleton &&
            state->Attached.Get() == attached && (state->LookAgain == 0 || --state->LookAgain > 0) &&
            (!known || state->MeshAsset.Get() == known->GetSkinnedAsset()) && (known || state->Points.IsEmpty());
        if (!current)
        {
            auto why = FString{};
            auto* mesh = entry.Skeleton ? entry.Skeleton : FindBoneSlotMesh(*this, why);
            if (mesh && !mesh->GetSkinnedAsset())
            {
                why = FString::Printf(TEXT("%s has no mesh asset."), *mesh->GetName());
                mesh = nullptr;
            }
            const auto names = mesh ? BoneSlotNames(*mesh) : TArray<FName>{};
            auto text = std::string{};
            for (const auto& name : names)
            {
                text += TCHAR_TO_UTF8(*name.ToString());
                text += '\0';
            }
            auto bones = std::vector<std::uint32_t>{};
            auto message = std::string{};
            // Without a mesh the slot is empty: its names are not missing, nobody looked for them.
            const auto result = host.setPointSetBones(TCHAR_TO_UTF8(*state->Slot), mesh ? TCHAR_TO_UTF8(*entry.Bones) : "",
                text.empty() ? nullptr : text.data(), static_cast<uint32>(text.size()), bones, message);
            if (result != liberafx::Result::Ok) return result;
            state->Bones = entry.Bones;
            state->Named = entry.Skeleton;
            state->Mesh = mesh;
            state->MeshAsset = mesh ? mesh->GetSkinnedAsset() : nullptr;
            state->Attached = attached;
            state->bFound = true;
            state->Points.Reset();
            for (const auto bone : bones) state->Points.Add(bone == liberafx::bone_points::kLbMissingBone ? FName() : names[bone]);
            state->RestBones.Reset();
            state->Rest.Reset();
            if (mesh && host.pointSetBoneTurns(slot))
                for (const auto& point : state->Points) state->RestBones.Add(BoneSlotRest(*mesh, point, state->Rest.AddDefaulted_GetRef()));
            state->LookAgain = mesh && !state->Points.Contains(FName()) ? 0 : BoneSlotLookAgain;
            if (mesh) FollowBonePose(*mesh);
            if (!message.empty())
                UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: bone slot '%s'%s: %s"), *GetPathName(), *entry.Slot,
                    mesh ? *(TEXT(" on ") + mesh->GetPathName()) : TEXT(""), UTF8_TO_TCHAR(message.c_str()));
            if (!why.IsEmpty() && why != state->SaidNoSkeleton)
                UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s: bone slot '%s' has no points: %s"), *GetPathName(), *entry.Slot, *why);
            state->SaidNoSkeleton = why;
        }
        const auto* mesh = state->Mesh.Get();
        if (!mesh || state->Points.IsEmpty()) continue;
        matrices.SetNumZeroed(state->Points.Num() * 12);
        const auto toOwner = owner.ToInverseMatrixWithScale();
        const auto turns = state->Rest.Num() == state->Points.Num();
        if (turns)
        {
            bonesNow.SetNumZeroed(matrices.Num());
            bonesAtRest.SetNumZeroed(matrices.Num());
        }
        for (auto point = 0; point < state->Points.Num(); ++point)
        {
            if (state->Points[point].IsNone()) continue;
            PutBoneSlotMatrix(mesh->GetSocketTransform(state->Points[point], RTS_World).ToMatrixWithScale() * toOwner, &matrices[point * 12]);
            if (!turns || state->RestBones[point] == INDEX_NONE) continue;
            PutBoneSlotMatrix(mesh->GetBoneTransform(state->RestBones[point]).ToMatrixWithScale() * toOwner, &bonesNow[point * 12]);
            PutBoneSlotMatrix((state->Rest[point] * mesh->GetComponentTransform()).ToMatrixWithScale() * toOwner, &bonesAtRest[point * 12]);
        }
        if (const auto result = host.setPointSetBonePose(slot, matrices.GetData(), static_cast<uint32>(state->Points.Num()),
                turns ? bonesNow.GetData() : nullptr, turns ? bonesAtRest.GetData() : nullptr);
            result != liberafx::Result::Ok)
            return result;
    }
    return liberafx::Result::Ok;
}
