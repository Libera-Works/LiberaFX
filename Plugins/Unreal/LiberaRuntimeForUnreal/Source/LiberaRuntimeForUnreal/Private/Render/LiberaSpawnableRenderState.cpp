#include "LiberaSpawnableRenderState.h"
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaCompilingMaterials.h"
#include "LiberaSceneLight.h"
#include "LiberaGraphics.h"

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

bool FLiberaSpawnableRenderState::FImpl::FailMemory(uint64 wanted)
{
    const auto* actor = Owner.GetOwner();
    const auto name = actor ? actor->GetActorNameOrLabel() : Owner.GetName();
    const auto message = FString(UTF8_TO_TCHAR(liberafx::effectMemoryRefusal(TCHAR_TO_UTF8(*name), RetainedBytes(), wanted).c_str()));
    UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s"), *message);
    return Fail(message);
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

bool FLiberaSpawnableRenderState::Prepare(const liberafx::host::EffectPlan& plan)
{
    const auto& package = plan.package();
    const auto draws = !LiberaWithoutGraphics(); // #390: else the scopes come and go with the events, each without a draw
    if (!FMath::IsFinite(Impl->Owner.GpuSpawnPerSecond) || Impl->Owner.GpuSpawnPerSecond < 0)
        return Impl->Fail(TEXT("GPU spawn rate must be finite and nonnegative."));
    auto identities = TSet<FString>{};
    for (const auto& binding : Impl->Owner.AssetBindings)
    {
        if (!draws) break; // a server build may have left the assets out
        if (binding.Identity.IsEmpty() || !binding.Asset || identities.Contains(binding.Identity))
            return Impl->Fail(TEXT("Invalid or duplicate engine asset binding."));
        identities.Add(binding.Identity);
    }
    if (draws) // #391
    {
        Impl->FeatureLevel = plan.featureLevel(LiberaRendererId(Impl->Owner.GetWorld()));
        Impl->Off = plan.systemsOff("gpu", Impl->FeatureLevel);
    }
    if (package.templates.size() > 128) return Impl->Fail(TEXT("The engine adapter supports at most 128 templates."));
    auto root = MakeUnique<FDefinition>();
    if ((draws && !Impl->ReadDraws(plan, 0, *root)) ||
        !Impl->ReadGpu(plan, 0, *root, FGuid{}))
        return false;
    if (root->bGpuParts && package.autoDestroyWhenIdle &&
        !package.dynamicEmissionKeepAlive && !package.rootGpuLifetimeKnown) // #290
        return Impl->Fail(TEXT("GPU particles or a fluid at the effect root have no known longest lifetime, so the effect cannot end automatically when idle. Give them one, or turn that setting off and call Finish or Stop."));
    Impl->Definitions.Add(FGuid{}, MoveTemp(root));
    for (auto scope = std::size_t{1}; scope < plan.scopes(); ++scope)
    {
        const auto& entry = package.templates[scope - 1];
        auto definition = MakeUnique<FDefinition>();
        if ((draws && !Impl->ReadDraws(plan, scope, *definition)) ||
            !Impl->ReadGpu(plan, scope, *definition, Guid(entry.containerId))) return false;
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
    LiberaWarnOfGpuPartsLeftOut(*Impl->Owner.Package, Impl->bGpuParticlesLeftOut, Impl->bFluidsLeftOut);
    return true;
}

bool FLiberaSpawnableRenderState::PrepareMixedGpu(const liberafx::host::EffectPlan& plan)
{
    const auto& package = plan.package();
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
    if (!Prepare(plan))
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
        if (!definition.CpuParticles.IsEmpty() ||
            !definition.Ribbons.IsEmpty() || !definition.DebugDraws.empty() ||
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

void FLiberaSpawnableRenderState::CollectPrepared(const liberafx::SpawnableHost& host, FLiberaPrepareDraws& draws)
{
    Impl->CollectCpuSprites(host, draws);
}

void FLiberaSpawnableRenderState::FinishPrepared(FLiberaPrepareDraws& draws)
{
    for (auto index = 0; index < draws.Draws.Num(); ++index)
    {
        auto& prepared = *static_cast<FPreparedCpuSprite*>(draws.Targets[index]);
        if (!prepared.Finish(draws.Draws[index])) prepared.Preparation = 0; // the game thread packs it, and says what is wrong
    }
}

void FLiberaSpawnableRenderState::DiscardPrepared() { ++Impl->Preparation; }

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
    const auto visible = !actor->IsHidden() && !Impl->BudgetHidden() && (!root || root->IsVisible());
    for (auto& instance : Impl->Instances)
    {
        if (!Impl->ValidateGpuScope(*instance))
        {
            return;
        }
        // #144 stage 5: ribbon geometry is relative to the instance origin O.
        const auto canonicalRoot = FTransform(Impl->Owner.EffectToWorldMatrix() * rootTransform.ToMatrixWithScale());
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
            const auto shown = visible && !Impl->Owner.IsGpuSystemStopped(instance->Container, instance->GpuRuntimeNodeIds[gpuIndex]);
            const auto updated = instance->GpuRuntimeIsFluid[gpuIndex]
                ? (instance->Gpu[gpuIndex]->IsFluid3D()
                    ? instance->Gpu[gpuIndex]->SetFluid3DPresentation(localToWorld, ownerMatrix, shown,
                        LiberaFluidSceneLight(Impl->Owner, *instance->Gpu[gpuIndex]).GetPtrOrNull())
                    : instance->Gpu[gpuIndex]->SetFluidPresentation(localToWorld, shown, &ownerMatrix))
                : instance->Gpu[gpuIndex]->SetDrawTransform(localToWorld, true);
            if (!updated)
            {
                Impl->Fail(instance->Gpu[gpuIndex]->LastError);
                return;
            }
        }
        if (transformChanged)
        {
            for (auto cpuIndex = 0; cpuIndex < instance->CpuDraws.Num(); ++cpuIndex)
            {
                auto& batch = instance->CpuDraws[cpuIndex];
                bool updated = true;
                const auto follows = instance->Definition->CpuParticles[cpuIndex].DrawRows.IsEmpty();
                const auto sprite = !instance->Definition->CpuParticles[cpuIndex].bModel;
                LiberaCpuParticleRendering::ForEachCopy(batch, [&](auto& set) {
                    LiberaCpuParticleRendering::ForEach(set, [&](auto& frameBatch) {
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
                            updated = frameBatch.Primitive->Update(frameBatch.Transforms, frameBatch.Colors, rootTransform, {},
                                frameBatch.SpriteChannels) && updated;
                        }
                        frameBatch.Primitive->SetVisible(visible);
                    });
                    // #151 fix 2b: the GPU-written sprite instances follow the owner at the next write.
                    if (set.GpuSpritePrimitive.IsValid()) set.GpuSpritePrimitive->SetVisible(visible);
                    // #265: a batched draw leaves (or rejoins) its batch.
                    if (set.BatchMember && set.BatchMember->bVisible != visible)
                    {
                        set.BatchMember->bVisible = visible;
                        LiberaCpuSpriteBatches::Touch(*set.BatchMember);
                    }
                    if (set.MetaballPrimitive.IsValid() && !visible) set.MetaballPrimitive->SetVisible(false);
                });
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
                LiberaCpuParticleRendering::ForEachCopy(batch, [&](auto& set) {
                    LiberaCpuParticleRendering::ForEach(set, [&](auto& frameBatch) {
                        if (frameBatch.Primitive.IsValid()) frameBatch.Primitive->SetVisible(visible);
                    });
                    if (set.GpuSpritePrimitive.IsValid()) set.GpuSpritePrimitive->SetVisible(visible);
                    // #265: a batched draw leaves (or rejoins) its batch.
                    if (set.BatchMember && set.BatchMember->bVisible != visible)
                    {
                        set.BatchMember->bVisible = visible;
                        LiberaCpuSpriteBatches::Touch(*set.BatchMember);
                    }
                    // A metaball surface hides with its owner; its next update shows it again only when visible.
                    if (set.MetaballPrimitive.IsValid() && !visible) set.MetaballPrimitive->SetVisible(false);
                });
            }
            for (auto& plane : instance->Ribbons)
            {
                plane->SetOwnerPresentation(canonicalRoot, visible);
            }
        }
    }
}

uint64 FLiberaSpawnableRenderState::RetainedBytes() const { return Impl->RetainedBytes(); }
int32 FLiberaSpawnableRenderState::DrawCount() const
{
    auto count = 0;
    for (const auto& instance : Impl->Instances)
    {
        count += instance->CpuDraws.Num() + instance->Ribbons.Num() +
            (instance->Debug ? instance->Debug->Count() : 0);
    }
    return count;
}

void FLiberaSpawnableRenderState::ClearPreviewDebugDraw()
{
    check(IsInGameThread());
    for (auto& instance : Impl->Instances) instance->Debug.Reset();
}

void FLiberaSpawnableRenderState::GetTopologyRibbons(TArray<float>& vertices, int64& computeUpdates, int64& cpuUpdates,
    int32& lastFallback) const
{
    vertices.Reset();
    computeUpdates = cpuUpdates = 0;
    lastFallback = 0;
    for (const auto& instance : Impl->Instances)
        for (const auto& plane : instance->Ribbons)
        {
            if (!plane->UsesParticles()) continue;
            const auto& status = plane->TopologyStatus();
            computeUpdates += int64(status.computeUpdates);
            cpuUpdates += int64(status.cpuUpdates);
            if (status.fallback) lastFallback = int32(status.fallback);
            const auto& geometry = plane->Geometry();
            const auto count = geometry.counts().vertices;
            const auto* floats = reinterpret_cast<const float*>(geometry.vertices().data());
            vertices.Append(floats, int32(count * (sizeof(LiberaSpriteVertex) / sizeof(float))));
        }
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
        logicalRenderObjects += instance->Definition->CpuParticles.Num() + instance->Definition->Ribbons.Num();
        for (const auto& batch : instance->CpuDraws)
        {
            LiberaCpuParticleRendering::ForEach(batch, [&](const auto& frameBatch) {
                // #265: a draw in a world batch has no primitive of its own; its particles still count.
                if (const auto& member = frameBatch.BatchMember; member && member->DrawnBy && member->Frame)
                    liveCpuParticles += member->Frame->Count;
                for (const auto* primitive : {frameBatch.Primitive.Get(), frameBatch.GpuSpritePrimitive.Get()})
                {
                    if (!primitive) continue;
                    ++cpuParticleBatches;
                    ++nativePrimitives;
                    liveCpuParticles += primitive->LiveInstanceCount;
                    allocatedInstanceCapacity += primitive->GetAllocatedInstanceCapacity();
                    submittedBytes += primitive->SubmittedBytes;
                }
                if (frameBatch.MetaballPrimitive)
                {
                    ++cpuParticleBatches;
                    ++nativePrimitives;
                    submittedBytes += frameBatch.MetaballPrimitive->SubmittedBytes;
                }
            });
        }
        nativePrimitives += instance->Ribbons.Num();
        for (const auto& plane : instance->Ribbons)
        {
            submittedBytes += plane->GetSubmittedBytes();
        }
    }
    // #265: the world batch primitives this component holds (each is counted by the one component that holds it; the
    // members' particles are counted above).
    auto batchPrimitives = 0;
    LiberaCpuSpriteBatches::AddOwnedStats(&Impl->Owner, batchPrimitives, allocatedInstanceCapacity, submittedBytes);
    nativePrimitives += batchPrimitives;
    cpuParticleBatches += batchPrimitives;
}

void FLiberaSpawnableRenderState::GetNativeDraws(TArray<FLiberaNativeDrawInfo>& draws) const
{
    check(IsInGameThread());
    draws.Reset();
    for (const auto& instance : Impl->Instances)
    {
        // CPU and Direct Model Renderers: one entry per drawn model instance.
        for (auto system = 0; system < instance->CpuDraws.Num() && system < instance->Definition->CpuParticles.Num(); ++system)
        {
            const auto& definition = instance->Definition->CpuParticles[system];
            const auto& batch = instance->CpuDraws[system];
            if (!definition.bModel) continue;
            // #285 stage 2: on the GPU chain the instances live on the GPU; inspection reads the last frame's back.
            auto gpuTransforms = TArray<FTransform>{};
            if (batch.ModelFrame && definition.GpuSprites)
            {
                auto rows = TArray<float>{};
                auto channels = TArray<float>{};
                auto slots = TArray<uint32>{};
                if (definition.GpuSprites->ReadInstances(*batch.ModelFrame, rows, channels, slots))
                {
                    for (auto index = 0; index + 16 <= rows.Num(); index += 16)
                    {
                        const auto* row = rows.GetData() + index;
                        if (row[0] == 0 && row[1] == 0 && row[2] == 0 && row[4] == 0 && row[5] == 0 && row[6] == 0 &&
                            row[8] == 0 && row[9] == 0 && row[10] == 0) continue; // a dead slot
                        auto matrix = FMatrix::Identity;
                        for (auto r = 0; r < 3; ++r)
                            for (auto c = 0; c < 4; ++c) matrix.M[c][r] = row[r * 4 + c];
                        matrix.SetOrigin(matrix.GetOrigin() + batch.ModelFrame->HostOrigin);
                        gpuTransforms.Add(FTransform(matrix));
                    }
                }
            }
            for (const auto& transform : batch.ModelFrame ? gpuTransforms : batch.Transforms)
            {
                auto& draw = draws.AddDefaulted_GetRef();
                draw.DrawId = definition.SystemId;
                draw.ContainerId = instance->Container;
                draw.InstanceId = instance->Id;
                draw.Mesh = batch.ModelMesh.Get();
                for (const auto& material : batch.ModelMaterials) draw.Materials.Add(material.Get());
                draw.WorldTransform = transform;
                draw.LocalTransform = transform.GetRelativeTransform(instance->PresentationRootTransform);
                draw.bBatched = true;
                draw.bHasSceneProxy = (batch.Primitive.IsValid() && batch.Primitive->HasSceneProxy()) ||
                    (batch.GpuSpritePrimitive.IsValid() && batch.GpuSpritePrimitive->HasSceneProxy()) ||
                    (batch.BatchMember && batch.BatchMember->DrawnBy && batch.BatchMember->DrawnBy->HasSceneProxy());
                draw.Route = batch.ModelRoute;
            }
        }
    }
}

void FLiberaSpawnableRenderState::GetCompilingMaterials(TArray<UMaterialInterface*>& materials) const
{
    materials.Reset();
    const auto add = [&](const TStrongObjectPtr<UMaterialInterface>& material)
    {
        if (LiberaCompilingMaterials::IsCompiling(material.Get())) materials.AddUnique(material.Get());
    };
    const auto addDraw = [&](const FCpuParticleDraw& draw)
    {
        add(draw.Material);
        for (const auto& material : draw.SpriteMaterial.Materials) add(material);
        for (const auto& material : draw.ModelDraw.Materials) add(material);
    };
    auto seen = TSet<const FDefinition*>{};
    for (const auto& instance : Impl->Instances)
    {
        auto known = false;
        seen.Add(instance->Definition, &known);
        if (known) continue;
        for (const auto& draw : instance->Definition->CpuParticles) addDraw(draw);
        for (const auto& ribbon : instance->Definition->Ribbons) add(ribbon.Material);
        for (const auto& model : instance->Definition->GpuModels)
        {
            addDraw(model.Sprite);
            for (const auto& material : model.Draw.Materials) add(material);
        }
    }
}

int32 FLiberaSpawnableRenderState::GpuCount() const
{
    auto count = 0;
    for (const auto& instance : Impl->Instances) count += instance->Gpu.Num();
    return count;
}
