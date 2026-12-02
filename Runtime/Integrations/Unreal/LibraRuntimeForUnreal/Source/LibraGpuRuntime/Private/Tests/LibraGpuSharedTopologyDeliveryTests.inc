// Structural source fixtures only. These do not establish C# roundtrip,
// shader compilation, cooked runtime correctness or any observed pixels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuSharedTopologyDeliveryTest,
    "Libra.GPU.Ribbon.SharedTopologyClosedDelivery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuSharedTopologyDeliveryTest::RunTest(const FString&)
{
    using namespace LibraGpuPrivate;
    auto text = FString{}, error = FString{};
    const auto path = FPaths::Combine(FPaths::GetPath(UTF8_TO_TCHAR(__FILE__)),
        TEXT("Fixtures/white-emitter.lfxgpu"));
    if (!FFileHelper::LoadFileToString(text, *path))
    {
        AddError(TEXT("Missing structural decoder fixture."));
        return false;
    }
    const auto project = FGuid(1,2,3,4), system = FGuid(5,6,7,8),
        renderer = FGuid(9,10,11,12), material = FGuid(13,14,15,16),
        topology = FGuid(17,18,19,20), sprite = FGuid(21,22,23,24);
    const auto uuid = [](const FGuid& id) { return id.ToString(EGuidFormats::DigitsWithHyphensLower); };
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    for (const auto trail : {false, true})
    {
        auto fixture = TSharedPtr<FJsonObject>{};
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), fixture) || !fixture)
        {
            return false;
        }
        const auto envelope = ribbonTestEnvelope(fixture, project, system, renderer, material);
        const auto data = envelope->GetObjectField(TEXT("descriptor"));
        const auto program = envelope->GetObjectField(TEXT("program"));
        const auto metadata = program->GetObjectField(TEXT("metadata"));
        auto canonical = TSharedPtr<FJsonObject>{};
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(program->GetStringField(TEXT("canonicalJson"))), canonical);
        const auto shared = MakeShared<FJsonObject>();
        shared->SetStringField(TEXT("topologyId"), uuid(topology));
        shared->SetStringField(TEXT("spriteRendererId"), uuid(sprite));
        shared->SetStringField(TEXT("spriteFlowId"), TEXT("spriteStep"));
        data->SetObjectField(TEXT("sharedTopology"), shared);
        envelope->SetNumberField(TEXT("version"), 2);
        canonical->SetNumberField(TEXT("version"), 3);
        const auto topologyObject = MakeShared<FJsonObject>();
        topologyObject->SetStringField(TEXT("id"), uuid(topology));
        topologyObject->SetStringField(TEXT("name"), TEXT("Shared emission topology"));
        canonical->SetObjectField(TEXT("sharedTopology"), topologyObject);
        metadata->SetNumberField(TEXT("version"), 7);
        metadata->SetBoolField(TEXT("hasSpawnRate"), true);
        metadata->SetNumberField(TEXT("spawnRate"), 25);
        auto sourceFlow = canonical->GetArrayField(TEXT("flow"));
        auto compiledFlow = metadata->GetArrayField(TEXT("flow"));
        auto bindings = program->GetArrayField(TEXT("rendererBindings"));
        for (const auto& ribbon : {sourceFlow[2]->AsObject(), compiledFlow[2]->AsObject(), bindings[0]->AsObject()})
        {
            ribbon->SetStringField(TEXT("topologyId"), uuid(topology));
        }
        const auto authored = MakeShared<FJsonObject>(), compiled = MakeShared<FJsonObject>();
        for (const auto& flow : {authored, compiled})
        {
            flow->SetStringField(TEXT("id"), TEXT("spriteStep"));
            flow->SetStringField(TEXT("kind"), TEXT("RenderBillboard"));
            flow->SetStringField(TEXT("rendererId"), uuid(sprite));
            flow->SetStringField(TEXT("topologyId"), uuid(topology));
        }
        authored->SetField(TEXT("kernel"), MakeShared<FJsonValueNull>());
        authored->SetField(TEXT("resource"), MakeShared<FJsonValueNull>());
        compiled->SetField(TEXT("kernelId"), MakeShared<FJsonValueNull>());
        compiled->SetField(TEXT("resourceId"), MakeShared<FJsonValueNull>());
        sourceFlow.Add(MakeShared<FJsonValueObject>(authored));
        compiledFlow.Add(MakeShared<FJsonValueObject>(compiled));
        canonical->SetArrayField(TEXT("flow"), sourceFlow);
        metadata->SetArrayField(TEXT("flow"), compiledFlow);
        const auto binding = MakeShared<FJsonObject>();
        binding->SetStringField(TEXT("flowId"), TEXT("spriteStep"));
        binding->SetStringField(TEXT("rendererId"), uuid(sprite));
        binding->SetStringField(TEXT("topologyId"), uuid(topology));
        binding->SetStringField(TEXT("renderer"), TEXT("private:shared-sprite"));
        binding->SetStringField(TEXT("material"), TEXT("builtin:white"));
        bindings.Add(MakeShared<FJsonValueObject>(binding));
        program->SetArrayField(TEXT("rendererBindings"), bindings);
        if (trail)
        {
            data->SetStringField(TEXT("policy"), TEXT("gpu-particle-trail-root-spawn-update-v1"));
            data->SetField(TEXT("widthProfile"), MakeShared<FJsonValueNull>());
            data->SetField(TEXT("widthWave"), MakeShared<FJsonValueNull>());
            const auto settings = MakeShared<FJsonObject>();
            settings->SetNumberField(TEXT("maxParticles"), 64);
            settings->SetNumberField(TEXT("maxPoints"), 8);
            settings->SetNumberField(TEXT("minDistance"), .01);
            data->SetObjectField(TEXT("trail"), settings);
        }
        const auto refresh = [](const TSharedPtr<FJsonObject>& candidate,
            const TSharedPtr<FJsonObject>& source)
        {
            const auto payload = candidate->GetObjectField(TEXT("program"));
            const auto sourceJson = ribbonTestJson(source);
            const auto hash = ribbonTestHash(sourceJson);
            payload->SetStringField(TEXT("canonicalJson"), sourceJson);
            payload->GetObjectField(TEXT("metadata"))->SetStringField(TEXT("contentHash"), hash);
            candidate->GetObjectField(TEXT("descriptor"))->SetStringField(TEXT("contentHash"), hash);
        };
        refresh(envelope, canonical);
        const auto import = [&](const TSharedPtr<FJsonObject>& candidate)
        {
            const auto bytes = ribbonDiagnosticTestPackage(candidate, trail ? 15 : 9);
            const auto manifest = ribbonTestManifest(candidate, ribbonTestJson(candidate));
            manifest->SetStringField(TEXT("packageSha256"), hashRibbonBytes(bytes));
            return asset->ImportRibbonCookedPackage(bytes, ribbonTestJson(manifest), project, system, error);
        };
        if (!TestTrue(TEXT("Shared source3/metadata7 without top-level metadata object decodes"), import(envelope)))
        {
            AddError(error);
            return false;
        }
        const auto digest = asset->GetPrivateRibbonDeliverySha256();
        const auto decoded = asset->GetPrivateRibbonDelivery();
        TestTrue(TEXT("Both consumer identities survive closed decoding"), decoded &&
            decoded->TopologyId == topology && decoded->SpriteRendererId == sprite &&
            decoded->SpriteFlowId == TEXT("spriteStep") && decoded->TrailPoints == (trail ? 8u : 0u));
        const auto snapshot = asset->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
        TestTrue(TEXT("Snapshot re-decodes complete shared carrier and companion"),
            snapshot && snapshot->GetPrivateRibbonDelivery() &&
            snapshot->GetPrivateRibbonDelivery()->TopologyId == topology &&
            snapshot->GetPrivateRibbonDeliverySha256() == digest);
        TestFalse(TEXT("Shared consumer cannot enter legacy billboard playback"), asset->ValidateProgram(error));
        TestFalse(TEXT("Raw shared delivery cannot bypass cooked-only boundary"),
            asset->ImportPrivateRibbonDelivery(ribbonTestJson(envelope), project, system, error));
        const auto good = ribbonTestJson(envelope);
        for (auto mutation = 0; mutation < 29; ++mutation)
        {
            auto candidate = TSharedPtr<FJsonObject>{}, source = TSharedPtr<FJsonObject>{};
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(good), candidate);
            const auto payload = candidate->GetObjectField(TEXT("program"));
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(payload->GetStringField(TEXT("canonicalJson"))), source);
            const auto descriptor = candidate->GetObjectField(TEXT("descriptor"));
            const auto settings = descriptor->GetObjectField(TEXT("sharedTopology"));
            const auto meta = payload->GetObjectField(TEXT("metadata"));
            const auto ribbonFlow = source->GetArrayField(TEXT("flow"))[2]->AsObject();
            const auto spriteFlow = meta->GetArrayField(TEXT("flow"))[3]->AsObject();
            const auto spriteBinding = payload->GetArrayField(TEXT("rendererBindings"))[1]->AsObject();
            switch (mutation)
            {
            case 0: candidate->SetNumberField(TEXT("version"), 1); break;
            case 1: source->SetNumberField(TEXT("version"), 2); break;
            case 2: meta->SetNumberField(TEXT("version"), 6); break;
            case 3: descriptor->RemoveField(TEXT("sharedTopology")); break;
            case 4: source->RemoveField(TEXT("sharedTopology")); break;
            case 5: settings->SetStringField(TEXT("topologyId"), uuid(system)); break;
            case 6: settings->SetStringField(TEXT("spriteRendererId"), uuid(renderer)); break;
            case 7: settings->SetStringField(TEXT("topologyId"), uuid(sprite)); break;
            case 8: settings->SetStringField(TEXT("spriteFlowId"), TEXT("spawnStep")); break;
            case 9: settings->SetNumberField(TEXT("ignored"), 1); break;
            case 10: ribbonFlow->RemoveField(TEXT("topologyId")); break;
            case 11: spriteFlow->SetStringField(TEXT("topologyId"), uuid(system)); break;
            case 12: spriteBinding->RemoveField(TEXT("topologyId")); break;
            case 13: spriteBinding->SetStringField(TEXT("material"), TEXT("builtin:unlit-alpha")); break;
            case 14: spriteBinding->SetNumberField(TEXT("sizeScale"), 1); break;
            case 15: spriteBinding->SetObjectField(TEXT("spriteAnimation"), MakeShared<FJsonObject>()); break;
            case 16: meta->SetObjectField(TEXT("sharedTopology"), MakeShared<FJsonObject>()); break;
            case 17: source->GetObjectField(TEXT("sharedTopology"))->SetStringField(TEXT("name"), FString::ChrN(129, 'x')); break;
            case 18: source->GetObjectField(TEXT("sharedTopology"))->SetStringField(TEXT("id"), uuid(renderer)); break;
            case 19: source->GetArrayField(TEXT("flow"))[3]->AsObject()->SetStringField(TEXT("id"), TEXT("updateStep")); break;
            case 20: payload->GetArrayField(TEXT("rendererBindings"))[0]->AsObject()->RemoveField(TEXT("topologyId")); break;
            case 21: spriteFlow->SetStringField(TEXT("rendererId"), uuid(renderer)); break;
            case 22: descriptor->SetStringField(TEXT("space"), TEXT("EffectLocal")); break;
            case 23: spriteBinding->SetStringField(TEXT("renderer"), TEXT("builtin:billboard")); break;
            case 24: meta->GetArrayField(TEXT("flow"))[0]->AsObject()->SetStringField(TEXT("topologyId"), uuid(topology)); break;
            case 25: settings->SetStringField(TEXT("topologyId"), uuid(FGuid{})); break;
            case 26: settings->SetStringField(TEXT("spriteRendererId"), uuid(FGuid{})); break;
            case 27:
                descriptor->SetStringField(TEXT("rendererId"), uuid(system));
                ribbonFlow->SetStringField(TEXT("rendererId"), uuid(system));
                meta->GetArrayField(TEXT("flow"))[2]->AsObject()->SetStringField(TEXT("rendererId"), uuid(system));
                payload->GetArrayField(TEXT("rendererBindings"))[0]->AsObject()->SetStringField(TEXT("rendererId"), uuid(system));
                break;
            case 28: candidate->SetStringField(TEXT("format"), TEXT("LFGD-PIE")); break;
            }
            refresh(candidate, source); // Fail on the contract, not stale source hashes.
            TestFalse(FString::Printf(TEXT("Shared mutation %d rejected (Trail=%d)"), mutation, trail), import(candidate));
            TestFalse(TEXT("Rejection has a diagnostic"), error.IsEmpty());
            TestEqual(TEXT("Rejected shared replacement preserves prior bytes"),
                asset->GetPrivateRibbonDeliverySha256(), digest);
        }
    }
    return !HasAnyErrors();
}
