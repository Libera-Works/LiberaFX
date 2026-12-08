// Per-frame update of every instance (StageUpdate).
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::StageUpdate(double time, bool boundaryOnly)
{
    check(IsInGameThread());
    if (bGpuFrameStaged)
    {
        return Fail(TEXT("A GPU frame is already staged; never retry the Host advance or stage."));
    }
    if (bGpuAdmissionClosed)
    {
        return false;
    }
    if (!ReconcileGpuScopes())
    {
        return false;
    }
    PendingGpuDispatches.Reset();
    auto gpuCount = 0;
    for (const auto& instance : Instances)
    {
        if (!ValidateGpuScope(*instance))
        {
            return false;
        }
        gpuCount += instance->Gpu.Num();
        if (!instance->Gpu.IsEmpty() &&
            !LiberaGpuFrameBoundary::CanStage(time, instance->Previous, boundaryOnly))
        {
            return Fail(TEXT("GPU scope frame time is invalid or a nonadvancing boundary would advance it; no system advanced."));
        }
    }
    if (gpuCount != GpuScopes.Num())
    {
        return Fail(TEXT("The effect GPU registry contains an orphaned scope."));
    }
    // Same rule in every engine adapter: births are limited to the part of
    // [previous, current] before the host emission end; a step that starts at
    // or after it neither samples emission inputs nor emits. Released child
    // scopes whose Stop is still queued are treated as already ended.
    for (auto& instance : Instances)
    {
        if (instance->Gpu.Num() == 0) continue;
        auto endTime = 0.0;
        const auto endResult = Owner.ReadScopeEmissionEnd(instance->Container, instance->Id, endTime);
        if (endResult != ELiberaRuntimeResult::Ok || FMath::IsNaN(endTime))
            return Fail(TEXT("GPU scope emission end could not be read."),
                endResult == ELiberaRuntimeResult::Ok ? ELiberaRuntimeResult::InvalidArgument : endResult);
        const auto previous = FMath::Max(instance->Previous, instance->Started);
        instance->bGpuEmissionOpen = previous < endTime;
        instance->GpuEmissionSeconds = instance->bGpuEmissionOpen
            ? FMath::Max(0.0, FMath::Min(time, endTime) - previous) : 0.0;
    }
    // Validate every dynamic rate before publishing or advancing any instance.
    for (auto& instance : Instances)
    {
        if (instance->GpuRuntimeNodeIds.Num() != instance->Gpu.Num())
            return Fail(TEXT("GPU runtime identities do not match their prepared programs."));
        for (auto gpuIndex = 0; gpuIndex < instance->Gpu.Num(); ++gpuIndex)
        {
            auto& gpu = instance->Gpu[gpuIndex];
            if (!gpu.IsValid()) return Fail(TEXT("An owned GPU runtime was destroyed externally."));
            if (!instance->bGpuEmissionOpen) continue;
            if (const auto* rate = instance->Definition->GpuSpawnRates.Find(instance->GpuRuntimeNodeIds[gpuIndex]))
            {
                auto value = FVector4{};
                auto width = int32{};
                const auto result = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, rate->Key, value, width)
                    : Owner.ReadRootValue(rate->Key, value, width);
                if (result != ELiberaRuntimeResult::Ok || width < 1 || width > 4 || rate->Value >= width)
                    return Fail(TEXT("GPU spawn rate source is invalid or could not be read."));
                const auto sampledRate = value[rate->Value];
                if (!FMath::IsFinite(sampledRate))
                    return Fail(TEXT("GPU spawn rate is not finite."), ELiberaRuntimeResult::NonFinite);
                if (sampledRate < 0 || sampledRate > 1000000)
                    return Fail(TEXT("GPU spawn rate is outside 0..1000000."), ELiberaRuntimeResult::InvalidArgument);
                if (!gpu->SetDynamicSpawnRate(sampledRate))
                    return Fail(gpu->LastError, ELiberaRuntimeResult::InvalidArgument);
            }
        }
    }
    for (auto& instance : Instances)
    {
        if (instance->Procedural)
        {
            auto* actor = Owner.GetOwner();
            auto* root = actor ? actor->GetRootComponent() : nullptr;
            const auto transform = FTransform(Owner.EffectToHostMatrix() *
                (root ? root->GetComponentTransform().ToMatrixWithScale() : FMatrix::Identity));
            auto error = FString{};
            if (!instance->Procedural->Update([this, &instance](const liberafx::ribbon_adapter::Id& id,
                double* output, uint8& width) -> LiberaResult
                {
                    auto value = FVector4{}; auto count = int32{};
                    const auto result = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, Guid(id), value, count)
                        : Owner.ReadRootValue(Guid(id), value, count);
                    if (result != ELiberaRuntimeResult::Ok || count < 1 || count > 4 || !Finite(value))
                    {
                        return result == ELiberaRuntimeResult::Ok ? LIBERA_INVALID_VALUE_TYPE : static_cast<LiberaResult>(result);
                    }
                    width = static_cast<uint8>(count);
                    for (auto i = 0; i < count; ++i)
                    {
                        output[i] = value[i];
                    }
                    return LIBERA_OK;
                }, time - instance->Started, transform, actor && !actor->IsHidden() && (!root || root->IsVisible()), error))
            {
                return Fail(error);
            }
        }
        instance->RibbonHistory.beginUpdate();
        for (auto planeIndex = 0; planeIndex < instance->Ribbons.Num(); ++planeIndex)
        {
            auto& plane = instance->Ribbons[planeIndex];
            auto cameraPosition = FVector::ZeroVector;
            auto* actor = Owner.GetOwner();
            auto* root = actor ? actor->GetRootComponent() : nullptr;
            if (!root)
            {
                return Fail(TEXT("Ribbon actor root was destroyed externally."));
            }
            const auto transform = FTransform(Owner.EffectToHostMatrix() * root->GetComponentTransform().ToMatrixWithScale());
            auto* overrideCamera = Owner.EffectCameraOverride.Get();
            auto* world = Owner.GetWorld();
            auto* controller = world ? world->GetFirstPlayerController() : nullptr;
            auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr;
            if (IsValid(overrideCamera))
            {
                cameraPosition = overrideCamera->GetComponentLocation();
            }
            else if (IsValid(camera))
            {
                cameraPosition = camera->GetCameraLocation();
            }
#if WITH_EDITOR
            else if (GCurrentLevelEditingViewportClient &&
                (!world || world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview))
            {
                cameraPosition = GCurrentLevelEditingViewportClient->GetViewLocation();
            }
#endif
            else if (instance->Definition->Ribbons[planeIndex].Definition.native.options.facing == 1)
            {
                return Fail(TEXT("Ribbon rendering requires a current effect or player camera."));
            }
            auto error = FString{};
            const auto& planeDef = instance->Definition->Ribbons[planeIndex].Definition;
            if (instance->Procedural &&
                (!planeDef.proceduralMaterial.IsEmpty() || !planeDef.proceduralTexture.IsEmpty()))
            {
                const auto& procId = !planeDef.proceduralMaterial.IsEmpty()
                    ? planeDef.proceduralMaterial
                    : planeDef.proceduralTexture;
                if (auto* procTexture = instance->Procedural->GetResourceTexture(procId))
                {
                    plane->SetTexture(procTexture, FName(TEXT("Texture")));
                }
            }
            if (!plane->Update(time - instance->Started, transform, cameraPosition,
                [this, &instance](const uint8* source, double* output, uint8& width) -> LiberaResult
                {
                    auto id = std::array<uint8, 16>{};
                    std::copy_n(source, id.size(), id.begin());
                    auto value = FVector4{};
                    auto count = int32{};
                    const auto result = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, Guid(id), value, count)
                        : Owner.ReadRootValue(Guid(id), value, count);
                    if (result != ELiberaRuntimeResult::Ok)
                    {
                        return static_cast<LiberaResult>(result);
                    }
                    if (count < 1 || count > 4 || !Finite(value))
                    {
                        return LIBERA_INVALID_VALUE_TYPE;
                    }
                    width = static_cast<uint8>(count);
                    for (auto lane = 0; lane < count; ++lane)
                    {
                        output[lane] = value[lane];
                    }
                    return LIBERA_OK;
                }, instance->RibbonHistory, error,
                [this, &instance, &plane](uint32 first, LiberaCpuParticleSnapshot* output, uint32 capacity, uint32& written) -> LiberaResult
                {
                    // W3-2: the live particles of the draw's CPU particle system, in the draw's scope.
                    static_assert(sizeof(LiberaCpuParticleSnapshot) == sizeof(liberafx::CpuParticleSnapshot));
                    auto count = SIZE_T{};
                    const auto scopeId = instance->Container.IsValid() ? instance->Id : 0;
                    auto* snapshots = reinterpret_cast<liberafx::CpuParticleSnapshot*>(output);
                    // W4: a Field topology reads what the Field captured instead of a system.
                    const auto result = plane->Field() >= 0
                        ? Owner.ReadCpuFieldBatch(instance->Container, scopeId, plane->Field(), first, snapshots, capacity, count)
                        : Owner.ReadCpuParticleBatch(instance->Container, scopeId, plane->ParticleSystem(), first, snapshots, nullptr, capacity, count);
                    written = static_cast<uint32>(count);
                    return static_cast<LiberaResult>(result);
                }))
            {
                return Fail(error);
            }
        }
        if (instance->Debug)
        {
            auto error = FString{};
            if (!instance->Debug->Update(1, error)) return Fail(error);
        }
        for (auto index = 0; index < instance->Draws.Num(); ++index)
        {
            auto& draw = instance->Definition->Draws[index];
            auto* primitive = instance->Draws[index].Get();
            if ((primitive && !primitive->HasSceneProxy()) ||
                (!primitive && !draw.bOpaqueBatchCandidate))
                return Fail(TEXT("An owned native scene primitive was removed externally."));
            auto& materials = instance->DrawMaterials[index];
            auto& values = draw.Values;
            for (const auto& input : draw.Inputs)
            {
                auto value = input.Defaults;
                if (input.Source.IsValid())
                {
                    auto source = FVector4{};
                    auto width = int32{};
                    auto result = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, input.Source, source, width)
                        : Owner.ReadRootValue(input.Source, source, width);
                    if (result != ELiberaRuntimeResult::Ok || input.Component + input.Width > width)
                        return Fail(TEXT("Renderer cannot read its own instance's source value."));
                    for (auto lane = 0; lane < input.Width; ++lane) value[lane] = source[input.Component + lane];
                }
                if (!Finite(value)) return Fail(TEXT("Renderer received a non-finite value."));
                values.FindChecked(input.Id) = value;
                if (input.bMaterial)
                {
                    auto* material = materials[input.Slot].Get();
                    if (input.Kind == TEXT("scalar")) material->SetScalarParameterValueByInfo(input.Parameter, value.X);
                    else material->SetVectorParameterValueByInfo(input.Parameter, FLinearColor(value.X, value.Y, value.Z, value.W));
                }
            }
            static const auto positionId = FString(TEXT("position")), rotationId = FString(TEXT("rotation")),
                scaleId = FString(TEXT("scale")), frameId = FString(TEXT("frame")), playingId = FString(TEXT("playing")),
                fpsId = FString(TEXT("fps")), columnsId = FString(TEXT("columns")), rowsId = FString(TEXT("rows")),
                tintId = FString(TEXT("tint"));
            auto position = values.FindRef(positionId);
            auto rotation = values.FindRef(rotationId);
            auto scale = values.Contains(scaleId) ? values[scaleId] : FVector4(1, 1, 1, 0);
            auto pose = FTransform(FRotator(rotation.Y, rotation.Z, rotation.X),
                FVector(position.X, position.Y, position.Z), FVector(scale.X, scale.Y, scale.Z));
            if (draw.bSprite)
            {
                pose.SetScale3D(pose.GetScale3D() / 100);
                if (draw.bBillboard)
                    if (auto player = Owner.GetWorld()->GetFirstPlayerController(); player && player->PlayerCameraManager)
                    {
                        auto direction = player->PlayerCameraManager->GetCameraLocation() -
                            (Owner.GetOwner()->GetActorTransform().TransformPosition(pose.GetLocation()));
                        if (!direction.IsNearlyZero())
                            pose.SetRotation(Owner.GetOwner()->GetActorQuat().Inverse() *
                                FQuat::FindBetweenNormals(FVector::UpVector, direction.GetSafeNormal()));
                    }
                auto frame = values.FindRef(frameId).X;
                auto frameConnected = draw.Inputs.ContainsByPredicate(
                    [](const auto& input) { return input.Id == TEXT("frame") && input.Source.IsValid(); });
                auto atlas = liberafx::AtlasFrame{};
                if (draw.SpriteAnimation.bPresent)
                {
                    if (frameConnected && frame < 0)
                        return Fail(TEXT("Connected Sprite Frame input must be a non-negative sequence index."));
                    auto sequenceFrame = uint32{};
                    auto elapsed = time - instance->Started;
                    auto keyedPose = liberafx::SpritePose{};
                    const auto sampled = draw.SpriteAnimation.Version == 2
                        ? draw.SpriteAnimation.Composition.Sample(elapsed, draw.SpriteAnimation.Fps,
                            draw.SpriteAnimation.bLoop, draw.SpriteAnimation.Durations, sequenceFrame, keyedPose)
                        : liberafx::sampleSpriteSequence(frame, elapsed, draw.SpriteAnimation.Fps,
                        draw.SpriteAnimation.Durations.GetData(),
                        static_cast<uint32>(draw.SpriteAnimation.Durations.Num()),
                        static_cast<uint32>(draw.SpriteAnimation.StartFrame),
                        static_cast<uint32>(draw.SpriteAnimation.EndFrame),
                        draw.SpriteAnimation.bLoop, values.FindRef(playingId).X >= 0.5,
                        sequenceFrame);
                    if (!sampled || !draw.SpriteAnimation.Frames.IsValidIndex(sequenceFrame))
                        return Fail(TEXT("Invalid sprite animation sequence or playback time."));
                    const auto& cell = draw.SpriteAnimation.Cells[
                        draw.SpriteAnimation.Frames[sequenceFrame].CellIndex];
                    if (draw.SpriteAnimation.Version == 2)
                        pose = FLiberaSpriteCompositionRender::Transform(keyedPose, cell.PixelWidth, cell.PixelHeight);
                    if (!liberafx::sampleSpriteRect(sequenceFrame, cell.U, cell.V,
                            cell.Width, cell.Height, atlas))
                        return Fail(TEXT("Invalid arbitrary sprite UV rectangle."));
                }
                else
                {
                    if (frame < 0 && !frameConnected && values.FindRef(playingId).X >= 0.5)
                        frame = (time - instance->Started) * values.FindRef(fpsId).X;
                    auto columns = values.FindRef(columnsId).X, rows = values.FindRef(rowsId).X;
                    if (columns < 1 || columns > MAX_uint32 || rows < 1 || rows > MAX_uint32 ||
                        FMath::FloorToDouble(columns) != columns || FMath::FloorToDouble(rows) != rows ||
                        !liberafx::sampleSpriteAtlas(frame, uint32(columns), uint32(rows), atlas))
                        return Fail(TEXT("Invalid legacy sprite atlas settings."));
                }
                materials[0].Get()->SetVectorParameterValue(
                    TEXT("AtlasRect"), FLinearColor(atlas.uvRect[0], atlas.uvRect[1], atlas.uvRect[2], atlas.uvRect[3]));
            }
            if (auto tint = values.Find(tintId))
                for (const auto& target : draw.TintTargets)
                {
                    auto* material = materials[target.Key].Get();
                    material->SetVectorParameterValue(target.Value, FLinearColor(tint->X, tint->Y, tint->Z, tint->W));
                }
            auto* actor = Owner.GetOwner();
            auto* root = actor ? actor->GetRootComponent() : nullptr;
            if (!actor)
            {
                return Fail(TEXT("Native mesh rendering lost its actor owner."));
            }
            const auto rootTransform = root ? root->GetComponentTransform() : actor->GetActorTransform();
            const auto coordinates = Owner.EffectToHostMatrix();
            if (draw.bSprite && draw.bBillboard)
            {
                pose.SetTranslation(coordinates.TransformPosition(pose.GetTranslation()));
                pose.SetScale3D(pose.GetScale3D() * coordinates.GetScaledAxis(EAxis::X).Size());
            }
            else
                pose = FTransform((draw.bSprite ? FMatrix::Identity : coordinates.Inverse()) *
                    pose.ToMatrixWithScale() * coordinates);
            instance->DrawLocalTransforms[index] = pose;
            if (primitive)
            {
                primitive->SetTransform(pose * rootTransform);
            }
        }
        if (!UpdateOpaqueDrawBatches(instance.Get()))
        {
            return false;
        }
        if (instance->CpuDraws.Num() != instance->Definition->CpuParticles.Num())
        {
            return Fail(TEXT("CPU particle batches do not match their definitions."));
        }
        for (auto systemIndex = 0; systemIndex < instance->Definition->CpuParticles.Num(); ++systemIndex)
        {
            const auto& system = instance->Definition->CpuParticles[systemIndex];
            auto particleCount = uint32{};
            auto result = ELiberaRuntimeResult::Ok;
            result = Owner.ReadCpuParticleCount(instance->Container, instance->Id,
                system.Id, particleCount);
            if (result != ELiberaRuntimeResult::Ok)
            {
                return Fail(TEXT("CPU particle count read failed with runtime result ") +
                    FString::FromInt(static_cast<int32>(result)) + TEXT("."));
            }
            if (particleCount > 1000000)
            {
                return Fail(TEXT("CPU particle count exceeds the native system capacity limit."));
            }
            auto& batch = instance->CpuDraws[systemIndex];
            if (system.bModel)
            {
                if (!UpdateCpuModel(*instance, system, batch, static_cast<int32>(particleCount))) return false;
                continue;
            }
            auto* actor = Owner.GetOwner();
            auto* root = actor ? actor->GetRootComponent() : nullptr;
            if (!batch.Material.IsValid() || !root)
            {
                return Fail(TEXT("An owned CPU particle primitive or its actor root was destroyed externally."));
            }
            if (instance->Procedural && !system.bCustomMaterial &&
                (!system.ProceduralMaterial.IsEmpty() || !system.ProceduralTexture.IsEmpty()))
            {
                const auto& procId = !system.ProceduralMaterial.IsEmpty()
                    ? system.ProceduralMaterial : system.ProceduralTexture;
                if (auto* procTexture = instance->Procedural->GetResourceTexture(procId))
                {
                    batch.Material->SetTextureParameterValue(TEXT("Texture"), procTexture);
                }
                if (!system.ProceduralMaterial.IsEmpty() && !instance->Procedural->BindMaterial(system.ProceduralMaterial, batch.Material.Get()))
                {
                    return Fail(TEXT("Cannot bind CPU particle procedural material."));
                }
            }
            auto* world = Owner.GetWorld();
            auto* controller = world ? world->GetFirstPlayerController() : nullptr;
            auto* camera = controller ? controller->PlayerCameraManager.Get() : nullptr;
            auto* overrideCamera = Owner.EffectCameraOverride.Get();
            auto hasEditorViewport = false;
            auto editorViewQuat = FQuat::Identity;
#if WITH_EDITOR
            if (!IsValid(overrideCamera) && !IsValid(camera) && GCurrentLevelEditingViewportClient &&
                (!world || world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview))
            {
                hasEditorViewport = true;
                editorViewQuat = GCurrentLevelEditingViewportClient->GetViewRotation().Quaternion();
            }
#endif
            // Orientation is no longer baked here: the Render Graph is evaluated per view
            // by the scene proxy, so every camera (and non-camera targets) is correct.
            static_cast<void>(editorViewQuat);
            const auto ownerTransform = root->GetComponentTransform();
            auto drawWorld = Owner.EffectToHostMatrix() * ownerTransform.ToMatrixWithScale();
            if (!system.DrawRows.IsEmpty())
            {
                for (auto row = 0; row < 4; ++row)
                {
                    FVector4 value;
                    auto width = int32{};
                    const auto read = instance->Container.IsValid()
                        ? Owner.ReadChildValue(instance->Container, instance->Id, system.DrawRows[row], value, width)
                        : Owner.ReadRootValue(system.DrawRows[row], value, width);
                    if (read != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value))
                        return Fail(TEXT("Could not read CPU Draw Matrix."));
                    for (auto column = 0; column < 4; ++column) drawWorld.M[column][row] = value[column];
                }
                drawWorld = drawWorld * Owner.EffectToHostMatrix();
            }
            const auto ownerScale = FVector(drawWorld.GetScaledAxis(EAxis::X).Size(),
                drawWorld.GetScaledAxis(EAxis::Y).Size(), drawWorld.GetScaledAxis(EAxis::Z).Size());
            const auto count = static_cast<int32>(particleCount);
            if (!system.RenderGraph)
            {
                return Fail(TEXT("CPU renderer has no compiled Render Graph."));
            }
            const auto& program = *system.RenderGraph;
            const auto basis = Owner.EffectCoordinateBasis();
            const auto procedural = !system.ProceduralMaterial.IsEmpty();
            const auto customStride = static_cast<int32>(program.customSlotCount());
            const auto extraCount = system.MaterialCustomSlots.Num() > 16 ? system.MaterialCustomSlots.Num() - 16 : 0;
            auto particles = TArray<liberafx::RenderParticle>{};
            auto custom = TArray<double>{};
            auto materials = TArray<LiberaParticleMaterialValues>{};
            auto extras = TArray<float>{};
            particles.SetNumUninitialized(count);
            custom.SetNumZeroed(count * customStride);
            if (procedural)
            {
                materials.SetNumUninitialized(count);
                extras.SetNumZeroed(count * extraCount);
            }
            for (auto offset = 0; offset < count; offset += 256)
            {
                const auto chunk = FMath::Min(256, count - offset);
                SIZE_T written = 0;
                result = Owner.ReadCpuParticleRender(instance->Container, instance->Id, system.Id, offset,
                    particles.GetData() + offset, chunk, written,
                    customStride ? custom.GetData() + offset * customStride : nullptr, customStride);
                if (result != ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
                {
                    return Fail(TEXT("CPU particle Render Graph input read failed."));
                }
                if (procedural)
                {
                    result = Owner.ReadCpuParticleMaterialBatch(instance->Container, instance->Id, system.Id,
                        offset, materials.GetData() + offset, chunk, written, system.MaterialCustomSlots.GetData());
                    if (result != ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
                    {
                        return Fail(TEXT("CPU particle material attribute read failed."));
                    }
                    if (extraCount)
                    {
                        result = Owner.ReadCpuParticleMaterialCustom(instance->Container, instance->Id, system.Id,
                            offset, system.MaterialCustomSlots.GetData() + 16, extraCount,
                            extras.GetData() + offset * extraCount, chunk, written);
                        if (result != ELiberaRuntimeResult::Ok || written != static_cast<SIZE_T>(chunk))
                            return Fail(TEXT("CPU particle custom data read failed."));
                    }
                }
            }
            const auto parts = system.HasSpriteAnimation ? static_cast<int32>(system.SpriteAnimation.partCount()) : 1;
            auto frame = FLiberaRenderGraphSpriteFrame{};
            frame.CustomStride = customStride;
            frame.Particles.Reserve(count * parts);
            frame.Custom.Reserve(count * parts * customStride);
            if (system.HasSpriteAnimation) frame.Cells.Reserve(count * parts);
            batch.ParticleValues.Reset();
            batch.ExtraValues.Reset();
            batch.ExtraCount = extraCount;
            auto bounds = FBox(ForceInit);
            const auto hostScale = static_cast<double>(system.DrawScale) * ownerScale.GetMax();
            for (auto part = 0; part < parts; ++part)
            {
                for (auto index = 0; index < count; ++index)
                {
                    const auto& particle = particles[index];
                    if (particle.id == 0)
                    {
                        return Fail(TEXT("CPU particle snapshot read failed."));
                    }
                    auto cell = FLiberaRenderGraphSpriteCell{};
                    if (system.HasSpriteAnimation)
                    {
                        auto sprite = liberafx::ParticleSpriteSample{};
                        if (system.SpriteAnimation.sample(static_cast<std::size_t>(part), particle.age, sprite) != liberafx::Result::Ok)
                        {
                            return Fail(TEXT("Invalid CPU sprite animation time."));
                        }
                        cell = FLiberaRenderGraphSpriteCell{static_cast<float>(sprite.x), static_cast<float>(sprite.y),
                            static_cast<float>(sprite.scaleX), static_cast<float>(sprite.scaleY), static_cast<float>(sprite.rotation),
                            static_cast<float>(sprite.uv[0]), static_cast<float>(sprite.uv[1]),
                            static_cast<float>(sprite.uv[0] + sprite.uv[2]), static_cast<float>(sprite.uv[1] + sprite.uv[3])};
                        frame.Cells.Add(cell);
                    }
                    frame.Particles.Add(particle);
                    if (customStride) frame.Custom.Append(custom.GetData() + index * customStride, customStride);
                    if (procedural)
                    {
                        auto values = materials[index];
                        // The Render Graph colour is authoritative (vertex colour).
                        values.color[0] = values.color[1] = values.color[2] = values.color[3] = 1;
                        batch.ParticleValues.Add(values);
                        if (extraCount) batch.ExtraValues.Append(extras.GetData() + index * extraCount, extraCount);
                    }
                    // Conservative bounds: authored graphs may move a sprite away from its particle.
                    const auto center = drawWorld.TransformPosition(FVector(particle.position[0], particle.position[1],
                        particle.position[2]) * system.DrawScale);
                    const auto extent = FMath::Max(particle.size[0], particle.size[1]) * hostScale *
                        FMath::Max(1.0, FMath::Max(FMath::Abs(cell.ScaleX), FMath::Abs(cell.ScaleY)) +
                            FMath::Abs(cell.OffsetX) + FMath::Abs(cell.OffsetY)) * 2;
                    if (!FMath::IsFinite(center.X) || !FMath::IsFinite(center.Y) || !FMath::IsFinite(center.Z) ||
                        !FMath::IsFinite(extent))
                    {
                        return Fail(TEXT("CPU particle snapshot exceeds Unreal's finite float range."));
                    }
                    bounds += FBox::BuildAABB(center, FVector(extent));
                }
            }
            // Simulation space -> effect world: draw scale, host draw transform, back to effect basis.
            const auto effectDraw = FScaleMatrix(FVector(system.DrawScale)) * drawWorld * Owner.EffectToHostMatrix().Inverse();
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    frame.Draw[row * 4 + column] = effectDraw.M[column][row];
            frame.DrawScale = static_cast<double>(system.DrawScale) * ownerScale.X / basis.unitsPerMetre;
            if (procedural && !batch.ParticleValues.IsEmpty() && !LiberaCpuParticleRendering::UploadMaterialValues(batch))
            {
                return Fail(TEXT("Could not upload CPU particle material values."));
            }
            if (!batch.GraphPrimitive.IsValid())
            {
                if (system.HasSpriteAnimation)
                {
                    // Atlas UVs are emitted per vertex; the material's AtlasRect is identity.
                    batch.Material->SetVectorParameterValue(TEXT("AtlasRect"), FLinearColor(0, 0, 1, 1));
                }
                auto created = MakeUnique<FLiberaRenderGraphSpritePrimitive>();
                auto error = FString{};
                if (!created->Create(Owner, batch.Material.Get(), system.RenderGraph, basis, error))
                {
                    return Fail(error);
                }
                batch.GraphPrimitive = MoveTemp(created);
            }
            batch.GraphPrimitive->SetVisible(root->IsVisible() && (!actor || !actor->IsHidden()));
            batch.GraphPrimitive->Submit(MoveTemp(frame), bounds);
        }
        auto delta = time - instance->Previous;
        if (!FMath::IsFinite(delta) || delta < 0 || delta > MAX_flt) return Fail(TEXT("Invalid GPU local time."));
        auto* ownerActor = Owner.GetOwner();
        auto* ownerRoot = ownerActor ? ownerActor->GetRootComponent() : nullptr;
        if (!ownerActor) return Fail(TEXT("GPU presentation lost its actor owner."));
        const auto ownerTransform = ownerRoot ? ownerRoot->GetComponentTransform() : ownerActor->GetActorTransform();
        const auto ownerMatrix = FMatrix44f((Owner.EffectToHostMatrix() * ownerTransform.ToMatrixWithScale()).GetTransposed());
        const auto visible = !ownerActor->IsHidden() && (!ownerRoot || ownerRoot->IsVisible());
        if (instance->GpuRuntimeNodeIds.Num() != instance->Gpu.Num() ||
            instance->GpuRuntimeIsFluid.Num() != instance->Gpu.Num())
            return Fail(TEXT("GPU runtime identities do not match their prepared programs."));
        for (auto gpuIndex = 0; gpuIndex < instance->Gpu.Num(); ++gpuIndex)
        {
            auto& gpu = instance->Gpu[gpuIndex];
            if (!gpu.IsValid())
            {
                return Fail(TEXT("An owned GPU runtime was destroyed externally."));
            }
            if (const auto* materials = instance->Definition->GpuProceduralMaterials.Find(instance->GpuRuntimeNodeIds[gpuIndex]))
            {
                for (const auto& material : *materials)
                {
                    auto binding = FLiberaProceduralMaterialBinding{};
                    if (!instance->Procedural || !instance->Procedural->GetMaterialBinding(material.Value, binding) || !gpu->SetProceduralMaterial(binding, material.Key))
                    {
                        return Fail(TEXT("Cannot bind GPU particle procedural material."));
                    }
                }
            }
            auto drawTransform = FMatrix44f::Identity;
            auto connected = false;
            auto emitterMatrix = FMatrix44f::Identity;
            auto emitterConnected = false;
            if (!ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, emitterMatrix, emitterConnected, true) ||
                !gpu->SetEmitterTransform(emitterMatrix))
                return Fail(TEXT("Emitter Matrix binding is invalid."));
            {
                // W6-1: World Fields the GPU particles read, as of this frame's native advance.
                const uint32* words = nullptr;
                auto wordCount = int32{};
                if (Owner.ReadWorldFieldGpuData(instance->Container, instance->Container.IsValid() ? instance->Id : 0,
                        words, wordCount) != ELiberaRuntimeResult::Ok)
                    return Fail(TEXT("Cannot read the World Fields of GPU particles."));
                gpu->SetWorldFieldData(words, wordCount);
            }
            if (const auto* fieldSource = gpu->GetFieldSource())
            {
                // W6-3: register the system (no points yet) so the next advance can tell whether a
                // Field collects its tags; reduce and read back only while one does.
                const auto& nodeId = instance->GpuRuntimeNodeIds[gpuIndex];
                uint32 key[6] = {instance->Container.A, instance->Container.B, instance->Container.C ^ uint32(instance->Id),
                    instance->Container.D ^ uint32(uint64(instance->Id) >> 32), nodeId.A ^ nodeId.C, nodeId.B ^ nodeId.D};
                const auto source = FCrc::MemCrc32(key, sizeof(key));
                GpuFieldSourcesSeen.Add(source);
                TArray<double> points;
                TArray<uint64> ids;
                auto latency = int32{};
                const auto registered = GpuFieldSources.Contains(source);
                const auto collected = registered && Owner.IsGpuFieldSourceCollected(source);
                gpu->SetFieldReduceEnabled(collected);
                const auto fresh = gpu->ConsumeFieldPoints(points, ids, latency);
                // Points arrive a few frames late; nobody collecting clears them.
                const auto publish = !registered || (fresh && collected) ||
                    (!collected && GpuFieldSourcesWithPoints.Contains(source));
                if (publish)
                {
                    if (!collected) { points.Reset(); ids.Reset(); }
                    if (Owner.SetGpuFieldSource(source, fieldSource->Tags, points, ids) != ELiberaRuntimeResult::Ok)
                        return Fail(TEXT("Cannot hand GPU particles to the World Field."));
                    GpuFieldSources.Add(source);
                    if (ids.IsEmpty()) GpuFieldSourcesWithPoints.Remove(source);
                    else GpuFieldSourcesWithPoints.Add(source);
                }
            }
            if (!ReadGpuDrawTransform(*instance->Definition, instance->GpuRuntimeNodeIds[gpuIndex],
                    instance->Container, instance->Id, drawTransform, connected))
                return Fail(TEXT("GPU draw Matrix binding is invalid."));
            if (instance->GpuRuntimeIsFluid[gpuIndex] && gpu->IsFluid3D())
            {
                if (!gpu->SetFluid3DPresentation(connected ? drawTransform : ownerMatrix, ownerMatrix, visible))
                    return Fail(gpu->LastError.IsEmpty()
                        ? TEXT("GPU Fluid 3D presentation transform is invalid.") : gpu->LastError);
            }
            else if (instance->GpuRuntimeIsFluid[gpuIndex])
            {
                const auto localToWorld = connected ? drawTransform : ownerMatrix;
                if (!gpu->SetFluidPresentation(localToWorld, visible, &ownerMatrix))
                    return Fail(gpu->LastError.IsEmpty()
                        ? TEXT("GPU fluid presentation transform is invalid.") : gpu->LastError);
            }
            else if (!gpu->SetRenderBasis(Owner.EffectCoordinateBasis()) ||
                !gpu->SetDrawTransform(connected ? drawTransform : ownerMatrix, true))
            {
                return Fail(gpu->LastError.IsEmpty()
                    ? TEXT("GPU draw Matrix binding is invalid.") : gpu->LastError);
            }
            auto triggeredBurst = uint32{0};
            const auto* burstPair = instance->bGpuEmissionOpen
                ? instance->Definition->GpuBurstTriggers.Find(instance->GpuRuntimeNodeIds[gpuIndex]) : nullptr;
            if (burstPair)
            {
                auto countVec = FVector4{}, valVec = FVector4{};
                auto countWidth = int32{}, valWidth = int32{};
                const auto r1 = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, burstPair->Key, countVec, countWidth)
                    : Owner.ReadRootValue(burstPair->Key, countVec, countWidth);
                const auto r2 = instance->Container.IsValid()
                    ? Owner.ReadChildValue(instance->Container, instance->Id, burstPair->Value, valVec, valWidth)
                    : Owner.ReadRootValue(burstPair->Value, valVec, valWidth);
                if (r1 != ELiberaRuntimeResult::Ok || r2 != ELiberaRuntimeResult::Ok ||
                    countWidth < 1 || countWidth > 4 || valWidth < 1 || valWidth > 4 ||
                    !FMath::IsFinite(countVec.X) || !FMath::IsFinite(valVec.X))
                {
                    return Fail(TEXT("GPU burst source is unreadable or non-finite in its own system scope."));
                }
                // A scoped Force copies the current frame without a Host
                // advance. An unseen/changed counter must neither spawn at
                // delta zero nor be consumed before the next normal frame.
                auto burstPlan = LiberaGpuFrameBoundary::FBurstPlan{};
                if (!LiberaGpuFrameBoundary::BuildBurst(countVec.X, valVec.X,
                    instance->GpuBurstCounters.FindRef(instance->GpuRuntimeNodeIds[gpuIndex]),
                    boundaryOnly, burstPlan))
                {
                    return Fail(TEXT("GPU burst source exceeds finite scheduling range."));
                }
                if (burstPlan.bConsumeCounter)
                {
                    instance->GpuBurstCounters.Add(instance->GpuRuntimeNodeIds[gpuIndex], burstPlan.Counter);
                }
                triggeredBurst = burstPlan.Burst;
            }
            PendingGpuDispatches.Add(FLiberaScopedGpuDispatch{
                {instance->Container, instance->Id, instance->GpuRuntimeNodeIds[gpuIndex]},
                static_cast<float>(delta), static_cast<float>(FMath::Min(delta, instance->GpuEmissionSeconds)),
                triggeredBurst, !boundaryOnly && !instance->bGpuEmissionOpen});
        }
        instance->PresentationRootTransform = ownerTransform;
        instance->bHasPresentationRootTransform = true;
        instance->Previous = time;
    }
    // All root/template instances and all system inputs/material/presentation
    // bindings have been resolved before the first simulation submission.
    // Renderer count never enters this scheduling table.
    for (const auto source : GpuFieldSources)
        if (!GpuFieldSourcesSeen.Contains(source))
            Owner.SetGpuFieldSource(source, {}, {}, {}); // the system's instance is gone
    GpuFieldSources = GpuFieldSources.Intersect(GpuFieldSourcesSeen);
    GpuFieldSourcesWithPoints = GpuFieldSourcesWithPoints.Intersect(GpuFieldSourcesSeen);
    GpuFieldSourcesSeen.Reset();
    bGpuBoundaryOnlyStaged = boundaryOnly;
    if (!ValidatePendingGpuDispatches())
    {
        return false;
    }
    bGpuFrameStaged = true;
    return true;
}
