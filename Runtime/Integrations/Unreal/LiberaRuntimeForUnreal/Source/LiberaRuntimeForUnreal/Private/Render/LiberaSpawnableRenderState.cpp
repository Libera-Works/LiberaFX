#include "LiberaSpawnableRenderState.h"
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::SharedSpriteHostAllowed(const UWorld* world) const
{
    if (!world)
    {
        return false;
    }
    if (PrivateSharedSpritePiePreview)
    {
        return GIsEditor && world->WorldType == EWorldType::PIE;
    }
    return FPlatformProperties::RequiresCookedData() && world->WorldType == EWorldType::Game;
}

bool FLiberaSpawnableRenderState::FImpl::Fail(const FString& message, ELiberaRuntimeResult result)
{
    Failure = result;
    Owner.LastError = message;
    // A failed mixed-system effect must not leave another system's view
    // publishing while the caller handles the one effect/Host error.
    bGpuAdmissionClosed = bGpuAdmissionClosed || bMixedGpuOnly || !GpuScopes.IsEmpty();
    bGpuFrameStaged = false;
    bGpuBoundaryOnlyStaged = false;
    PendingGpuDispatches.Reset();
    for (auto& instance : Instances)
    {
        for (auto index = 0; index < instance->Gpu.Num(); ++index)
        {
            auto& runtime = instance->Gpu[index];
            if (runtime.IsValid())
            {
                runtime->Stop();
            }
        }
    }
    return false;
}

bool FLiberaSpawnableRenderState::FImpl::ReadSharedSpriteCamera(UObject*& object, FQuat& view) const
{
    auto* world = Owner.GetWorld();
    auto* controller = world ? world->GetFirstPlayerController() : nullptr;
    auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr;
    auto* overrideCamera = Owner.EffectCameraOverride.Get();
    if (IsValid(overrideCamera))
    {
        object = overrideCamera;
        view = overrideCamera->GetComponentQuat();
        return true;
    }
    if (IsValid(camera))
    {
        object = camera;
        view = camera->GetCameraRotation().Quaternion();
        return true;
    }
    return false;
}

bool FLiberaSpawnableRenderState::FImpl::SharedSpriteCameraCurrent() const
{
    if (!PrivateSharedSpriteNeedsCamera)
    {
        return true;
    }
    auto* camera = static_cast<UObject*>(nullptr);
    auto view = FQuat::Identity;
    return ReadSharedSpriteCamera(camera, view) && camera == PrivateSharedSpriteCamera.Get() &&
        view.Equals(PrivateSharedSpriteView, 0);
}

FLiberaSpawnableRenderState::FLiberaSpawnableRenderState(ULiberaSpawnableComponent& owner) : Impl(MakeUnique<FImpl>(owner)) {}
FLiberaSpawnableRenderState::~FLiberaSpawnableRenderState() = default;

bool FLiberaSpawnableRenderState::Prepare(const liberafx::SpawnablePackage& package)
{
    if (!FMath::IsFinite(Impl->Owner.GpuSpawnPerSecond) || Impl->Owner.GpuSpawnPerSecond < 0)
        return Impl->Fail(TEXT("GPU spawn rate must be finite and nonnegative."));
    auto identities = TSet<FString>{};
    for (const auto& binding : Impl->Owner.AssetBindings)
    {
        if (binding.Identity.IsEmpty() || !binding.Asset || identities.Contains(binding.Identity))
            return Impl->Fail(TEXT("Invalid or duplicate engine asset binding."));
        identities.Add(binding.Identity);
    }
    if (package.templates.size() > 128) return Impl->Fail(TEXT("The engine adapter supports at most 128 templates."));
    auto root = MakeUnique<FDefinition>();
    if (!Impl->ReadDraws(package.rootRenderConfiguration, *root) ||
        !Impl->ReadGpu(package.rootGpuContainersJson, package.rootGpuProgramsJson, *root, FGuid{})) return false;
    if ((!root->Gpu.IsEmpty() || !root->FluidPrograms.IsEmpty() || !root->Fluid3DPrograms.IsEmpty()) && package.autoDestroyWhenIdle &&
        !package.dynamicEmissionKeepAlive)
        return Impl->Fail(TEXT("Root GPU auto-idle draining is unsupported. Disable AutoDestroyWhenIdle and use RequestNaturalEnd or Stop."));
    Impl->Definitions.Add(FGuid{}, MoveTemp(root));
    for (const auto& entry : package.templates)
    {
        auto definition = MakeUnique<FDefinition>();
        if (!Impl->ReadDraws(entry.renderConfiguration, *definition) ||
            !Impl->ReadGpu(entry.gpuContainersJson, entry.gpuProgramsJson, *definition, Guid(entry.containerId))) return false;
        auto id = Guid(entry.containerId);
        if (!id.IsValid() || Impl->Definitions.Contains(id)) return Impl->Fail(TEXT("Invalid rendering template identity."));
        if (entry.parentContainerId) definition->ParentContainer = Guid(*entry.parentContainerId);
        Impl->Definitions.Add(id, MoveTemp(definition));
    }
    // An ancestor producer must be a fluid of that kind in a scope above the reader.
    for (const auto& pair : Impl->Definitions)
    {
        for (const auto& ancestor : pair.Value->AncestorProducers)
        {
            auto valid = false;
            for (auto cursor = pair.Value->ParentContainer, guard = FGuid{}; ; )
            {
                const auto* scope = Impl->Definitions.Find(cursor);
                if (!scope) break;
                if (cursor == ancestor.Container)
                {
                    valid = ancestor.bVolume
                        ? (*scope)->Fluid3DPrograms.ContainsByPredicate([&](const auto& fluid) { return fluid.NodeId == ancestor.NodeId; })
                        : (*scope)->FluidPrograms.ContainsByPredicate([&](const auto& fluid) { return fluid.NodeId == ancestor.NodeId; });
                    break;
                }
                if (!cursor.IsValid()) break;
                cursor = (*scope)->ParentContainer;
            }
            if (!valid) return Impl->Fail(TEXT("Local Field producer is not a fluid of an ancestor scope."));
        }
    }
    return true;
}

bool FLiberaSpawnableRenderState::PrepareMixedGpu(const liberafx::SpawnablePackage& package)
{
    check(IsInGameThread());
    const auto world = Impl->Owner.GetWorld();
    if (GIsEditor || !FPlatformProperties::RequiresCookedData() ||
        !world || world->WorldType != EWorldType::Game || !IsValid(Impl->Owner.Package) ||
        !Impl->Owner.Package->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !Impl->Definitions.IsEmpty() || !Impl->Instances.IsEmpty())
    {
        return Impl->Fail(TEXT("Mixed CPU/GPU Ribbon requires a fresh render state and an immutable cooked Game package; PIE is unsupported."),
            ELiberaRuntimeResult::UnsupportedBinary);
    }
    const auto sceneValid = [this](const std::vector<std::uint8_t>& bytes)
    {
        auto scene = TSharedPtr<FJsonObject>{};
        auto reader = TJsonReaderFactory<>::Create(Text(bytes));
        auto error = FString{};
        if (!FJsonSerializer::Deserialize(reader, scene) || !LiberaMixedGpuScene::Validate(scene, error))
        {
            return Impl->Fail(error.IsEmpty() ? TEXT("Mixed GPU scene JSON is invalid.") : error,
                ELiberaRuntimeResult::UnsupportedBinary);
        }
        return true;
    };
    if (!sceneValid(package.rootRenderConfiguration))
    {
        return false;
    }
    for (const auto& entry : package.templates)
    {
        if (!sceneValid(entry.renderConfiguration))
        {
            return false;
        }
    }
    if (!Prepare(package))
    {
        return false;
    }
    auto systemCount = 0;
    for (const auto& entry : Impl->Definitions)
    {
        const auto& definition = *entry.Value;
        if (!definition.FluidPrograms.IsEmpty() || !definition.Fluid3DPrograms.IsEmpty())
        {
            return Impl->Fail(TEXT("Mixed CPU/GPU Ribbon does not support embedded GPU Fluid2D or Fluid3D systems."),
                ELiberaRuntimeResult::UnsupportedBinary);
        }
        if (!definition.CpuParticles.IsEmpty() || !definition.Draws.IsEmpty() ||
            !definition.Ribbons.IsEmpty() || definition.DebugCount != 0 ||
            LiberaProcedural::Bytes(definition.Procedural) != 0)
        {
            return Impl->Fail(TEXT("Mixed GPU render state must not create another CPU/generic draw or early procedural GPU producer."),
                ELiberaRuntimeResult::UnsupportedBinary);
        }
        systemCount += definition.Gpu.Num();
    }
    if (systemCount == 0)
    {
        return Impl->Fail(TEXT("Mixed CPU/GPU package contains no GPU system; never report an ignored GPU path as success."),
            ELiberaRuntimeResult::UnsupportedBinary);
    }
    Impl->bMixedGpuOnly = true;
    return true;
}

bool FLiberaSpawnableRenderState::StageGpuFrame(double effectTime, bool rootFinished, bool boundaryOnly)
{
    check(IsInGameThread());
    if (!Impl->bMixedGpuOnly)
    {
        return Impl->Fail(TEXT("Split GPU frame staging requires the validated mixed cooked path."));
    }
    if (rootFinished)
    {
        Stop(FGuid{}, 0);
    }
    return Impl->StageUpdate(effectTime, boundaryOnly);
}

bool FLiberaSpawnableRenderState::IssueGpuFrame()
{
    check(IsInGameThread());
    if (!Impl->bMixedGpuOnly)
    {
        return Impl->Fail(TEXT("Split GPU issue requires the validated mixed cooked path."));
    }
    return Impl->IssueGpuFrame();
}

bool FLiberaSpawnableRenderState::GpuAdmissionCurrent() const
{
    check(IsInGameThread());
    return !Impl->bGpuAdmissionClosed;
}

bool FLiberaSpawnableRenderState::ReconcileGpuScopes()
{
    return Impl->ReconcileGpuScopes();
}

bool FLiberaSpawnableRenderState::Spawn(FGuid container, int64 instance, double time, uint64 seed, int64 parentInstance)
{
    return Impl->Spawn(container, instance, time, seed, parentInstance);
}

void FLiberaSpawnableRenderState::Stop(FGuid container, int64 instance)
{
    if (Impl->bGpuFrameStaged)
    {
        Impl->Fail(TEXT("GPU scope stopped between frame staging and issue; all effect GPU admission was closed."));
    }
    Impl->PrivateSharedSpriteStaged = false;
    Impl->RetireScope(container, instance);
}

bool FLiberaSpawnableRenderState::Update(double time, bool rootFinished)
{
    if (Impl->bMixedGpuOnly)
    {
        return Impl->Fail(TEXT("Mixed GPU rendering must use the shared CPU frame stage/issue boundary, not standalone Update."));
    }
    if (rootFinished) Stop(FGuid{}, 0);
    return Impl->Update(time);
}

ELiberaRuntimeResult FLiberaSpawnableRenderState::FailureResult() const { return Impl->Failure; }

void FLiberaSpawnableRenderState::UpdateOwnerPresentation()
{
    check(IsInGameThread());
    if (Impl->bGpuFrameStaged)
    {
        Impl->Fail(TEXT("GPU presentation changed between frame staging and issue."));
        return;
    }
    if (Impl->bGpuAdmissionClosed)
    {
        return;
    }
    if (!Impl->ReconcileGpuScopes())
    {
        return;
    }
    auto* actor = Impl->Owner.GetOwner();
    if (!actor)
    {
        Impl->Fail(TEXT("GPU presentation lost its actor owner."));
        return;
    }
    auto* root = actor->GetRootComponent();
    // Presentation never follows the owner actor implicitly (unconnected Draw Matrix = identity): the
    // root is the host world origin, so only visibility is refreshed here once the scope exists.
    const auto rootTransform = FTransform::Identity;
    const auto visible = !actor->IsHidden() && (!root || root->IsVisible());
    for (auto& instance : Impl->Instances)
    {
        if (!Impl->ValidateGpuScope(*instance))
        {
            return;
        }
        const auto canonicalRoot = FTransform(Impl->Owner.EffectToHostMatrix() * rootTransform.ToMatrixWithScale());
        if (instance->Procedural) instance->Procedural->SetPresentation(canonicalRoot, visible);
        const auto transformChanged = !instance->bHasPresentationRootTransform ||
            !instance->PresentationRootTransform.Equals(rootTransform);
        const auto ownerMatrix = FMatrix44f((Impl->Owner.EffectToHostMatrix() * rootTransform.ToMatrixWithScale()).GetTransposed());
        if (instance->GpuRuntimeNodeIds.Num() != instance->Gpu.Num() ||
            instance->GpuRuntimeIsFluid.Num() != instance->Gpu.Num())
        {
            Impl->Fail(TEXT("GPU runtime identities do not match their prepared programs."));
            return;
        }
        for (auto gpuIndex = 0; gpuIndex < instance->Gpu.Num(); ++gpuIndex)
        {
            if (!instance->GpuRuntimeIsFluid.IsValidIndex(gpuIndex) || !instance->Gpu[gpuIndex].IsValid())
                continue;
            auto drawTransform = FMatrix44f::Identity;
            auto connected = false;
            if (!Impl->ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, drawTransform, connected))
                return;
            const auto localToWorld = connected ? drawTransform : ownerMatrix;
            const auto updated = instance->GpuRuntimeIsFluid[gpuIndex]
                ? (instance->Gpu[gpuIndex]->IsFluid3D()
                    ? instance->Gpu[gpuIndex]->SetFluid3DPresentation(localToWorld, ownerMatrix, visible)
                    : instance->Gpu[gpuIndex]->SetFluidPresentation(localToWorld, visible, &ownerMatrix))
                : instance->Gpu[gpuIndex]->SetDrawTransform(localToWorld, true);
            if (!updated)
            {
                Impl->Fail(instance->Gpu[gpuIndex]->LastError);
                return;
            }
        }
        for (auto drawIndex = 0; drawIndex < instance->Draws.Num(); ++drawIndex)
        {
            auto& primitive = instance->Draws[drawIndex];
            if (primitive)
            {
                if (transformChanged)
                {
                    primitive->SetTransform(instance->DrawLocalTransforms[drawIndex] * rootTransform);
                }
                primitive->SetVisible(visible);
            }
        }
        for (auto& batch : instance->DrawBatches)
        {
            if (!batch.Primitive.IsValid())
            {
                continue;
            }
            if (transformChanged)
            {
                batch.Transforms.Reset();
                batch.CustomData.Reset();
                batch.Transforms.Reserve(batch.DrawIndices.Num());
                batch.CustomData.Reserve(batch.DrawIndices.Num());
                for (const auto drawIndex : batch.DrawIndices)
                {
                    batch.Transforms.Add(instance->DrawLocalTransforms[drawIndex] * rootTransform);
                    batch.CustomData.Add(FLinearColor::Transparent);
                }
                if (!batch.Primitive->Update(batch.Transforms, batch.CustomData, rootTransform))
                {
                    Impl->Fail(TEXT("Could not update cached opaque batch after owner transform change."));
                    return;
                }
            }
            batch.Primitive->SetVisible(visible);
        }
        if (transformChanged)
        {
            for (auto cpuIndex = 0; cpuIndex < instance->CpuDraws.Num(); ++cpuIndex)
            {
                auto& batch = instance->CpuDraws[cpuIndex];
                bool updated = true;
                const auto follows = instance->Definition->CpuParticles[cpuIndex].DrawRows.IsEmpty();
                const auto sprite = !instance->Definition->CpuParticles[cpuIndex].bModel;
                LiberaCpuParticleRendering::ForEach(batch, [&](auto& frameBatch) {
                    if (!frameBatch.Primitive.IsValid()) return;
                    if (sprite)
                    {
                        // Quad instances: move the matrices with the owner, keep the system channels.
                        const auto moved = instance->PresentationRootTransform.ToMatrixWithScale().Inverse() * rootTransform.ToMatrixWithScale();
                        if (follows)
                            for (auto& matrix : frameBatch.Matrices) matrix = matrix * moved;
                        updated = frameBatch.Primitive->UpdateMatrices(frameBatch.Matrices, frameBatch.Colors, rootTransform, {},
                            frameBatch.SpriteChannels) && updated;
                    }
                    else
                    {
                        for (auto& transform : frameBatch.Transforms)
                            if (follows) transform = transform.GetRelativeTransform(instance->PresentationRootTransform) * rootTransform;
                        updated = frameBatch.Primitive->Update(frameBatch.Transforms, frameBatch.Colors, rootTransform) && updated;
                    }
                    frameBatch.Primitive->SetVisible(visible);
                });
                if (batch.MetaballPrimitive.IsValid() && !visible) batch.MetaballPrimitive->SetVisible(false);
                if (!updated) {
                    Impl->Fail(TEXT("Could not update cached CPU particle presentation after owner transform change."));
                    return;
                }
            }
            for (auto& plane : instance->Ribbons)
            {
                plane->SetOwnerPresentation(canonicalRoot, visible);
            }
            instance->PresentationRootTransform = rootTransform;
            instance->bHasPresentationRootTransform = true;
        }
        else
        {
            for (auto& batch : instance->CpuDraws)
            {
                LiberaCpuParticleRendering::ForEach(batch, [&](auto& frameBatch) {
                    if (frameBatch.Primitive.IsValid()) frameBatch.Primitive->SetVisible(visible);
                });
                // A metaball surface hides with its owner; its next update shows it again only when visible.
                if (batch.MetaballPrimitive.IsValid() && !visible) batch.MetaballPrimitive->SetVisible(false);
            }
            for (auto& plane : instance->Ribbons)
            {
                plane->SetOwnerPresentation(canonicalRoot, visible);
            }
        }
    }
}

int32 FLiberaSpawnableRenderState::DrawCount() const
{
    auto count = 0;
    for (const auto& instance : Impl->Instances)
    {
        count += (instance->Procedural ? instance->Procedural->DrawCount() : 0) + instance->Draws.Num() + instance->CpuDraws.Num() + instance->Ribbons.Num() +
            (instance->Debug ? instance->Debug->Count() : 0);
    }
    return count;
}

void FLiberaSpawnableRenderState::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    for (auto& instance : Impl->Instances) instance->Debug.Reset();
}

int32 FLiberaSpawnableRenderState::NativeDrawPrimitiveCount() const
{
    auto count = 0;
    for (const auto& instance : Impl->Instances)
    {
        count += instance->DrawBatches.Num();
        for (const auto& draw : instance->Draws)
        {
            count += draw.IsValid() ? 1 : 0;
        }
    }
    return count;
}

void FLiberaSpawnableRenderState::GetNativeRenderSubmissionStats(int32& logicalRenderObjects,
    int32& nativePrimitives, int32& opaqueBatches, int32& cpuParticleBatches,
    int32& liveCpuParticles, int32& allocatedInstanceCapacity, uint64& submittedBytes) const
{
    logicalRenderObjects = 0;
    nativePrimitives = 0;
    opaqueBatches = 0;
    cpuParticleBatches = 0;
    liveCpuParticles = 0;
    allocatedInstanceCapacity = 0;
    submittedBytes = 0;
    for (const auto& instance : Impl->Instances)
    {
        logicalRenderObjects += instance->Definition->Draws.Num() +
            instance->Definition->CpuParticles.Num() + instance->Definition->Ribbons.Num();
        const auto proceduralDraws = instance->Procedural ? instance->Procedural->DrawCount() : 0;
        logicalRenderObjects += proceduralDraws;
        nativePrimitives += proceduralDraws;
        opaqueBatches += instance->DrawBatches.Num();
        nativePrimitives += instance->DrawBatches.Num();
        for (const auto& draw : instance->Draws)
        {
            if (draw)
            {
                ++nativePrimitives;
                submittedBytes += draw->SubmittedBytes;
            }
        }
        for (const auto& batch : instance->DrawBatches)
        {
            if (batch.Primitive.IsValid())
            {
                allocatedInstanceCapacity += batch.Primitive->GetAllocatedInstanceCapacity();
                submittedBytes += batch.Primitive->SubmittedBytes;
            }
        }
        for (const auto& batch : instance->CpuDraws)
        {
            LiberaCpuParticleRendering::ForEach(batch, [&](const auto& frameBatch) {
                if (!frameBatch.Primitive.IsValid()) return;
                ++cpuParticleBatches;
                ++nativePrimitives;
                liveCpuParticles += frameBatch.Primitive->LiveInstanceCount;
                allocatedInstanceCapacity += frameBatch.Primitive->GetAllocatedInstanceCapacity();
                submittedBytes += frameBatch.Primitive->SubmittedBytes;
            });
        }
        nativePrimitives += instance->Ribbons.Num();
        for (const auto& plane : instance->Ribbons)
        {
            submittedBytes += plane->GetSubmittedBytes();
        }
    }
}

void FLiberaSpawnableRenderState::GetDrawSnapshots(TArray<FTransform>& transforms,
    TArray<FBoxSphereBounds>& bounds, TArray<FGuid>& drawIds, TArray<FGuid>& containerIds,
    TArray<int64>& instanceIds) const
{
    check(IsInGameThread());
    transforms.Reset();
    bounds.Reset();
    drawIds.Reset();
    containerIds.Reset();
    instanceIds.Reset();
    for (const auto& instance : Impl->Instances)
    {
        for (auto drawIndex = 0; drawIndex < instance->Definition->Draws.Num(); ++drawIndex)
        {
            const auto& draw = instance->Definition->Draws[drawIndex];
            const auto worldTransform = instance->DrawLocalTransforms[drawIndex] *
                instance->PresentationRootTransform;
            transforms.Add(worldTransform);
            bounds.Add(draw.Mesh->GetBounds().TransformBy(worldTransform));
            drawIds.Add(draw.Id);
            containerIds.Add(instance->Container);
            instanceIds.Add(instance->Id);
        }
    }
}

void FLiberaSpawnableRenderState::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    check(IsInGameThread());
    draws.Reset();
    for (const auto& instance : Impl->Instances)
    {
        for (auto drawIndex = 0; drawIndex < instance->Definition->Draws.Num(); ++drawIndex)
        {
            const auto& definition = instance->Definition->Draws[drawIndex];
            auto& draw = draws.AddDefaulted_GetRef();
            draw.DrawId = definition.Id;
            draw.ContainerId = instance->Container;
            draw.InstanceId = instance->Id;
            draw.Mesh = definition.Mesh.Get();
            for (const auto& material : instance->DrawMaterials[drawIndex])
            {
                draw.Materials.Add(material.Get());
            }
            draw.LocalTransform = instance->DrawLocalTransforms[drawIndex];
            draw.WorldTransform = draw.LocalTransform * instance->PresentationRootTransform;
            draw.TranslucentSortPriority = definition.SpriteAnimation.Version == 2
                ? definition.SpriteAnimation.Composition.Order : 0;
            if (const auto& primitive = instance->Draws[drawIndex])
            {
                draw.bHasSceneProxy = primitive->HasSceneProxy();
                continue;
            }
            for (const auto& batch : instance->DrawBatches)
            {
                if (batch.DrawIndices.Contains(drawIndex))
                {
                    draw.bBatched = true;
                    draw.bHasSceneProxy = batch.Primitive.IsValid() && batch.Primitive->HasSceneProxy();
                    break;
                }
            }
        }
        // CPU and Direct Model Renderers: one entry per drawn model instance.
        for (auto system = 0; system < instance->CpuDraws.Num() && system < instance->Definition->CpuParticles.Num(); ++system)
        {
            const auto& definition = instance->Definition->CpuParticles[system];
            const auto& batch = instance->CpuDraws[system];
            if (!definition.bModel) continue;
            for (const auto& transform : batch.Transforms)
            {
                auto& draw = draws.AddDefaulted_GetRef();
                draw.DrawId = definition.Id;
                draw.ContainerId = instance->Container;
                draw.InstanceId = instance->Id;
                draw.Mesh = definition.Mesh.Get();
                for (const auto& material : batch.ModelMaterials) draw.Materials.Add(material.Get());
                draw.WorldTransform = transform;
                draw.LocalTransform = transform.GetRelativeTransform(instance->PresentationRootTransform);
                draw.bBatched = true;
                draw.bHasSceneProxy = batch.Primitive.IsValid() && batch.Primitive->HasSceneProxy();
            }
        }
    }
}

int32 FLiberaSpawnableRenderState::GpuCount() const
{
    auto count = 0;
    for (const auto& instance : Impl->Instances) count += instance->Gpu.Num();
    return count;
}
