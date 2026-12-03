#if WITH_DEV_AUTOMATION_TESTS
#include "Gpu/LibraGpuEffectAsset.h"
#include "Gpu/LibraGpuEffectRuntime.h"
#include "Gpu/LibraGpuRibbonPlacement.h"
#include "Gpu/LibraGpuRibbonPreviewApproval.h"
#include "LibraGpuRibbonApprovalRegistry.h"
#include "LibraGpuRibbonDeliveryReader.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "Materials/Material.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <cmath>
#include <limits>
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonWorldEmitterPlacementTest,
    "Libra.GPU.Ribbon.WorldEmitterPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonWorldEmitterPlacementTest::RunTest(const FString&)
{
    auto position = FVector3f(7, 8, 9);
    TestTrue(TEXT("Identity remains supported"),
        LibraGpuPrivate::captureWorldRibbonEmitterPosition(FTransform::Identity, position));
    TestTrue(TEXT("Identity captures world origin"), position.Equals(FVector3f::ZeroVector, 0));
    auto previewPosition = FVector3f(7, 8, 9);
    TestFalse(TEXT("Existing PIE preview policy does not inherit cooked placement permissions"),
        LibraGpuPrivate::captureWorldRibbonEmitterPosition(
            FTransform(FQuat::Identity, FVector(128, 0, 0)), previewPosition, true));
    TestTrue(TEXT("Rejected preview pose does not substitute an input"),
        previewPosition.Equals(FVector3f(7, 8, 9), 0));
    const auto rejected = [this](const TCHAR* label, const FTransform& invalid)
    {
        const auto sentinel = FVector3f(7, 8, 9);
        auto output = sentinel;
        TestFalse(label, LibraGpuPrivate::captureWorldRibbonEmitterPosition(invalid, output));
        TestTrue(TEXT("Rejected placement never substitutes a position"), output.Equals(sentinel, 0));
    };
    const auto location = FVector(128, -64, 32);
    for (const auto& transform : {
        FTransform(FRotator(0, 10, 0), location),
        FTransform(FQuat::Identity, location, FVector(2)),
        FTransform(FQuat::Identity, location, FVector(1, 2, 1)),
        FTransform(FQuat::Identity, location, FVector(-1, 1, 1)),
        FTransform(FQuat::Identity, location, FVector(1, 0, 1))})
    {
        TestTrue(TEXT("Finite actor pose supplies only its World translation default"),
            LibraGpuPrivate::captureWorldRibbonEmitterPosition(transform, position));
        TestTrue(TEXT("Default is not rotated/scaled or converted to Local"),
            position.Equals(FVector3f(128, -64, 32), 0));
    }
    const auto offsets = {128.0, -64.0, 2097152.0, -2097152.0, 1.0 / 60.0,
        1e-100, -1e-100};
    for (auto axis = 0; axis < 3; ++axis)
    {
        for (const auto offset : offsets)
        {
            auto translation = FVector::ZeroVector;
            translation[axis] = offset;
            const auto transform = FTransform(FQuat::Identity, translation, FVector::OneVector);
            TestTrue(TEXT("Finite in-range translation becomes an absolute World float default"),
                LibraGpuPrivate::captureWorldRibbonEmitterPosition(transform, position));
            TestEqual(TEXT("World default uses the same explicit float narrowing"), position[axis], float(offset));
            TestTrue(TEXT("Sampling does not normalize or relocate the input actor"),
                transform.GetTranslation().Equals(translation, 0));
        }
        auto overflow = FVector::ZeroVector;
        overflow[axis] = double(MAX_flt) * 2;
        rejected(TEXT("Translation overflow is rejected before narrowing"),
            FTransform(FQuat::Identity, overflow));
    }
    // Regression evidence for why finite float range was not sufficient.
    // Volatile stores force each demonstrated result to binary32 before use.
    const auto far = 2097152.f;
    TestEqual(TEXT("Binary32 spacing above X=2097152 is 0.25"),
        std::nextafter(far, std::numeric_limits<float>::infinity()) - far, .25f);
    volatile auto moved = far + 1.f / 60.f;
    volatile auto left = far - .1f * .5f;
    volatile auto right = far + .1f * .5f;
    TestEqual(TEXT("A 1/60 step can be rounded away"), float(moved), far);
    TestEqual(TEXT("Positive width 0.1 can collapse when added to a large center"), float(left), float(right));
    TestTrue(TEXT("Visible error explains World/default-only semantics and unresolved float precision"),
        FString(LibraGpuPrivate::worldRibbonPlacementError()).Contains(TEXT("spawn Position default")) &&
        FString(LibraGpuPrivate::worldRibbonPlacementError()).Contains(TEXT("float precision")) &&
        FString(LibraGpuPrivate::worldRibbonPlacementError()).Contains(TEXT("no rebase")));
    return !HasAnyErrors(); // Pure host-value checks, no world, GPU or file access.
}

namespace LibraGpuPrivate
{
    static FString ribbonTestJson(const TSharedPtr<FJsonObject>& object)
    {
        auto text = FString{};
        const auto writer = TJsonWriterFactory<>::Create(&text);
        FJsonSerializer::Serialize(object.ToSharedRef(), writer);
        return text;
    }

    static FString ribbonTestHash(const FString& text)
    {
        const auto utf8 = FTCHARToUTF8(*text, text.Len());
        uint8 digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length(), digest);
        return BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower();
    }

    // Matches the writer's companion shape, but remains synthetic consistency
    // evidence only. nodeId is the EngineMaterial SOURCE, not the GPU system.
    static TSharedPtr<FJsonObject> ribbonTestManifest(const TSharedPtr<FJsonObject>& envelope,
        const FString& delivery)
    {
        const auto descriptor = envelope->GetObjectField(TEXT("descriptor"));
        const auto project = MakeShared<FJsonObject>();
        project->SetStringField(TEXT("engine"), TEXT("Unreal"));
        project->SetStringField(TEXT("projectId"), descriptor->GetStringField(TEXT("projectId")));
        const auto resource = MakeShared<FJsonObject>();
        resource->SetStringField(TEXT("id"), descriptor->GetStringField(TEXT("materialResourceId")));
        resource->SetStringField(TEXT("kind"), TEXT("material"));
        const auto binding = MakeShared<FJsonObject>();
        binding->SetStringField(TEXT("format"), TEXT("unreal.object-path"));
        binding->SetStringField(TEXT("value"), descriptor->GetStringField(TEXT("bindingValue")));
        const auto use = MakeShared<FJsonObject>();
        use->SetStringField(TEXT("nodeId"), TEXT("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
        use->SetStringField(TEXT("location"), TEXT("material:0"));
        use->SetStringField(TEXT("resourceId"), descriptor->GetStringField(TEXT("materialResourceId")));
        use->SetStringField(TEXT("kind"), TEXT("material"));
        use->SetObjectField(TEXT("binding"), binding);
        use->SetArrayField(TEXT("instancePath"), {});
        const auto manifest = MakeShared<FJsonObject>();
        manifest->SetNumberField(TEXT("version"), 1);
        manifest->SetObjectField(TEXT("project"), project);
        manifest->SetStringField(TEXT("evidence"), TEXT("caller-supplied-snapshot-not-live"));
        manifest->SetStringField(TEXT("packageSha256"), ribbonTestHash(delivery));
        manifest->SetStringField(TEXT("materialContract"), descriptor->GetStringField(TEXT("materialContract")));
        manifest->SetStringField(TEXT("systemId"), descriptor->GetStringField(TEXT("systemId")));
        manifest->SetStringField(TEXT("rendererId"), descriptor->GetStringField(TEXT("rendererId")));
        manifest->SetArrayField(TEXT("resources"), {MakeShared<FJsonValueObject>(resource)});
        manifest->SetArrayField(TEXT("uses"), {MakeShared<FJsonValueObject>(use)});
        return manifest;
    }

    // STRUCTURAL DECODER fixture, not a C# v2 compiler or shader/pixel oracle.
    // Retains existing valid packet bytes, rewrites source/metadata references.
    static auto ribbonTestEnvelope(const TSharedPtr<FJsonObject>& fixture,
        const FGuid& project, const FGuid& system, const FGuid& renderer, const FGuid& material)
        -> TSharedPtr<FJsonObject>
    {
        const auto uuid = [](const FGuid& id) { return id.ToString(EGuidFormats::DigitsWithHyphensLower); };
        TSharedPtr<FJsonObject> source;
        const auto reader = TJsonReaderFactory<>::Create(fixture->GetStringField(TEXT("canonicalJson")));
        if (!FJsonSerializer::Deserialize(reader, source) || !source)
        {
            return {};
        }
        source->SetNumberField(TEXT("version"), 2);
        source->SetNumberField(TEXT("capacity"), 64);
        source->SetArrayField(TEXT("resources"), {});
        const auto metadata = fixture->GetObjectField(TEXT("metadata"));
        auto sourceFlow = TArray<TSharedPtr<FJsonValue>>{};
        auto compiledFlow = TArray<TSharedPtr<FJsonValue>>{};
        const auto& kernels = fixture->GetArrayField(TEXT("kernels"));
        for (auto index = 0; index < 3; ++index)
        {
            const auto authored = MakeShared<FJsonObject>();
            const auto compiled = MakeShared<FJsonObject>();
            const auto id = index == 0 ? TEXT("spawnStep") : index == 1 ? TEXT("updateStep") : TEXT("renderStep");
            const auto kind = index == 0 ? TEXT("Spawn") : index == 1 ? TEXT("Update") : TEXT("RenderRibbon");
            for (const auto& step : {authored, compiled})
            {
                step->SetStringField(TEXT("id"), id);
                step->SetStringField(TEXT("kind"), kind);
            }
            authored->SetField(TEXT("resource"), MakeShared<FJsonValueNull>());
            compiled->SetField(TEXT("resourceId"), MakeShared<FJsonValueNull>());
            if (index < 2)
            {
                const auto kernelId = kernels[index]->AsObject()->GetStringField(TEXT("id"));
                authored->SetStringField(TEXT("kernel"), kernelId);
                compiled->SetStringField(TEXT("kernelId"), kernelId);
            }
            else
            {
                authored->SetField(TEXT("kernel"), MakeShared<FJsonValueNull>());
                compiled->SetField(TEXT("kernelId"), MakeShared<FJsonValueNull>());
                authored->SetStringField(TEXT("rendererId"), uuid(renderer));
                compiled->SetStringField(TEXT("rendererId"), uuid(renderer));
            }
            sourceFlow.Add(MakeShared<FJsonValueObject>(authored));
            compiledFlow.Add(MakeShared<FJsonValueObject>(compiled));
        }
        source->SetArrayField(TEXT("flow"), sourceFlow);
        const auto canonical = ribbonTestJson(source);
        const auto shader = fixture->GetStringField(TEXT("usf"));
        const auto hash = ribbonTestHash(canonical);
        const auto sourceHash = ribbonTestHash(shader);
        metadata->SetNumberField(TEXT("version"), 6);
        metadata->SetNumberField(TEXT("capacity"), 64);
        metadata->SetNumberField(TEXT("customFloatStride"), 0);
        metadata->SetBoolField(TEXT("hasSpawnRate"), false);
        metadata->SetBoolField(TEXT("dynamicSpawnRate"), false);
        metadata->SetStringField(TEXT("contentHash"), hash);
        metadata->SetStringField(TEXT("sourceHash"), sourceHash);
        metadata->SetArrayField(TEXT("flow"), compiledFlow);
        metadata->SetArrayField(TEXT("resources"), {});
        for (const auto& value : metadata->GetArrayField(TEXT("kernels")))
        {
            value->AsObject()->SetNumberField(TEXT("dispatchGroupsX"), 1);
        }
        auto packets = TArray<TSharedPtr<FJsonValue>>{};
        for (const auto& value : kernels)
        {
            const auto old = value->AsObject();
            const auto packet = MakeShared<FJsonObject>();
            packet->SetStringField(TEXT("id"), old->GetStringField(TEXT("id")));
            packet->SetStringField(TEXT("stage"), old->GetStringField(TEXT("stage")));
            packet->SetStringField(TEXT("base64"), old->GetStringField(TEXT("packet")));
            packets.Add(MakeShared<FJsonValueObject>(packet));
        }
        const auto descriptor = MakeShared<FJsonObject>();
        descriptor->SetStringField(TEXT("projectId"), uuid(project));
        descriptor->SetStringField(TEXT("systemId"), uuid(system));
        descriptor->SetStringField(TEXT("rendererId"), uuid(renderer));
        descriptor->SetStringField(TEXT("materialResourceId"), uuid(material));
        descriptor->SetStringField(TEXT("rendererFlowId"), TEXT("renderStep"));
        descriptor->SetStringField(TEXT("programId"), source->GetStringField(TEXT("id")));
        descriptor->SetStringField(TEXT("contentHash"), hash);
        descriptor->SetStringField(TEXT("sourceHash"), sourceHash);
        descriptor->SetNumberField(TEXT("capacity"), 64);
        descriptor->SetStringField(TEXT("scope"), TEXT("Root"));
        descriptor->SetStringField(TEXT("space"), TEXT("World"));
        descriptor->SetStringField(TEXT("policy"), TEXT("gpu-sequential-root-spawn-update-v1"));
        descriptor->SetStringField(TEXT("mode"), TEXT("Single"));
        descriptor->SetStringField(TEXT("up"), TEXT("Y"));
        descriptor->SetStringField(TEXT("uv"), TEXT("Stretch"));
        descriptor->SetStringField(TEXT("width"), TEXT("ParticleSizeX"));
        descriptor->SetStringField(TEXT("color"), TEXT("ParticleRgba"));
        descriptor->SetStringField(TEXT("engine"), TEXT("Unreal"));
        descriptor->SetStringField(TEXT("bindingFormat"), TEXT("unreal.object-path"));
        // Never loaded by this test/decoder. Not evidence of an actual asset.
        descriptor->SetStringField(TEXT("bindingValue"), TEXT("/Game/DecoderOnly/M_Ribbon.M_Ribbon"));
        descriptor->SetStringField(TEXT("materialContract"), TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1"));
        const auto binding = MakeShared<FJsonObject>();
        for (const auto field : {TEXT("rendererId"), TEXT("projectId"), TEXT("materialResourceId"), TEXT("materialContract")})
        {
            binding->SetStringField(field, descriptor->GetStringField(field));
        }
        binding->SetStringField(TEXT("flowId"), TEXT("renderStep"));
        binding->SetStringField(TEXT("renderer"), TEXT("private:ordered-ribbon"));
        binding->SetStringField(TEXT("material"), descriptor->GetStringField(TEXT("bindingValue")));
        const auto program = MakeShared<FJsonObject>();
        program->SetNumberField(TEXT("programSequence"), 1);
        program->SetStringField(TEXT("nodeId"), uuid(system));
        program->SetStringField(TEXT("canonicalJson"), canonical);
        program->SetStringField(TEXT("shaderSource"), shader);
        program->SetObjectField(TEXT("metadata"), metadata);
        program->SetArrayField(TEXT("registerKernels"), packets);
        program->SetObjectField(TEXT("resourceAssetPaths"), MakeShared<FJsonObject>());
        program->SetNumberField(TEXT("rendererBindingsVersion"), 4);
        program->SetArrayField(TEXT("rendererBindings"), {MakeShared<FJsonValueObject>(binding)});
        const auto envelope = MakeShared<FJsonObject>();
        envelope->SetStringField(TEXT("format"), TEXT("LFGD"));
        envelope->SetNumberField(TEXT("version"), 1);
        envelope->SetObjectField(TEXT("descriptor"), descriptor);
        envelope->SetObjectField(TEXT("program"), program);
        return envelope;
    }

    static TArray<uint8> ribbonDiagnosticTestPackage(const TSharedPtr<FJsonObject>& envelope, uint32 version = 8)
    {
        const auto text = ribbonTestJson(envelope);
        const auto utf8 = FTCHARToUTF8(*text, text.Len());
        auto bytes = TArray<uint8>{};
        bytes.SetNumZeroed(28 + utf8.Length());
        bytes[0] = 'L'; bytes[1] = 'F'; bytes[2] = 'X'; bytes[3] = 'P';
        const auto word = [&bytes](int32 offset, uint32 value)
        {
            for (auto index = 0; index < 4; ++index)
            {
                bytes[offset + index] = uint8(value >> (8 * index));
            }
        };
        word(4, 24u << 16 | version);
        word(8, uint32(bytes.Num()));
        word(16, 1);
        word(24, uint32(utf8.Length()));
        FMemory::Memcpy(bytes.GetData() + 28, utf8.Get(), utf8.Length());
        return bytes;
    }

    static TSharedPtr<FJsonObject> ribbonDiagnosticTestManifest(
        const TSharedPtr<FJsonObject>& envelope, const TArray<uint8>& bytes)
    {
        const auto descriptor = envelope->GetObjectField(TEXT("descriptor"));
        const auto project = MakeShared<FJsonObject>();
        project->SetStringField(TEXT("engine"), TEXT("Unreal"));
        project->SetStringField(TEXT("projectId"), descriptor->GetStringField(TEXT("projectId")));
        const auto manifest = MakeShared<FJsonObject>();
        manifest->SetNumberField(TEXT("version"), 1);
        manifest->SetObjectField(TEXT("project"), project);
        manifest->SetStringField(TEXT("evidence"), TEXT("caller-supplied-snapshot-not-live"));
        manifest->SetStringField(TEXT("packageSha256"), hashRibbonBytes(bytes));
        manifest->SetStringField(TEXT("diagnosticContract"), TEXT("unreal.gpu-pie-vertex-rgba-preview-v1"));
        manifest->SetStringField(TEXT("systemId"), descriptor->GetStringField(TEXT("systemId")));
        manifest->SetStringField(TEXT("rendererId"), descriptor->GetStringField(TEXT("rendererId")));
        return manifest;
    }
}

#include "LibraGpuSharedTopologyDeliveryTests.inc"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonDeliveryReaderTest,
    "Libra.GPU.Ribbon.PrivateLfgdStructuralDecoder",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonDeliveryReaderTest::RunTest(const FString&)
{
    using namespace LibraGpuPrivate;
    auto text = FString{};
    const auto path = FPaths::Combine(FPaths::GetPath(UTF8_TO_TCHAR(__FILE__)),
        TEXT("Fixtures/white-emitter.lfxgpu"));
    TSharedPtr<FJsonObject> fixture;
    if (!FFileHelper::LoadFileToString(text, *path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), fixture) || !fixture)
    {
        AddError(TEXT("Missing structural decoder baseline fixture."));
        return false;
    }
    const auto project = FGuid(1, 2, 3, 4), system = FGuid(5, 6, 7, 8),
        renderer = FGuid(9, 10, 11, 12), material = FGuid(13, 14, 15, 16);
    const auto envelope = ribbonTestEnvelope(fixture, project, system, renderer, material);
    if (!envelope)
    {
        return false;
    }
    const auto good = ribbonTestJson(envelope);
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    auto error = FString{};
    if (!TestTrue(TEXT("Private decoder accepts its closed structural shape"),
        asset->ImportPrivateRibbonDelivery(good, project, system, error)))
    {
        AddError(error);
        return false;
    }
    TestFalse(TEXT("Decoded source cannot enter legacy playback"), asset->ValidateProgram(error));
    TestFalse(TEXT("Ordinary reader cannot accept private program"),
        asset->ImportBundle(ribbonTestJson(envelope->GetObjectField(TEXT("program"))), error));
    TestTrue(TEXT("Failed ordinary import retains private identity"), asset->GetPrivateRibbonDelivery() != nullptr);
    for (auto index = 0; index < 20; ++index)
    {
        TSharedPtr<FJsonObject> candidate;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(good), candidate);
        const auto data = candidate->GetObjectField(TEXT("descriptor"));
        const auto program = candidate->GetObjectField(TEXT("program"));
        const auto metadata = program->GetObjectField(TEXT("metadata"));
        const auto binding = program->GetArrayField(TEXT("rendererBindings"))[0]->AsObject();
        switch (index)
        {
        case 0: candidate->SetStringField(TEXT("format"), TEXT("LFRD")); break;
        case 1: candidate->SetNumberField(TEXT("version"), 2); break;
        case 2: data->SetStringField(TEXT("projectId"), system.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 3: data->SetStringField(TEXT("systemId"), project.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 4: data->SetStringField(TEXT("rendererId"), TEXT("00000000-0000-0000-0000-000000000000")); break;
        case 5: data->SetStringField(TEXT("policy"), TEXT("cpu-journal-v1")); break;
        case 6: data->SetStringField(TEXT("space"), TEXT("EffectLocal")); break;
        case 7: data->SetNumberField(TEXT("capacity"), 1000001); break;
        case 8: data->SetStringField(TEXT("rootScopeId"), TEXT("invented")); break;
        case 9: metadata->SetNumberField(TEXT("version"), 5); break;
        case 10: metadata->GetArrayField(TEXT("flow"))[2]->AsObject()->SetStringField(TEXT("rendererId"),
            material.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 11: binding->SetStringField(TEXT("flowId"), TEXT("renamed")); break;
        case 12: binding->SetStringField(TEXT("material"), TEXT("builtin:white")); break;
        case 13: binding->SetStringField(TEXT("materialResourceId"), renderer.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 14: binding->SetObjectField(TEXT("spriteAnimation"), MakeShared<FJsonObject>()); break;
        case 15: program->SetObjectField(TEXT("generatedResources"), MakeShared<FJsonObject>()); break;
        case 16: metadata->SetObjectField(TEXT("topology"), MakeShared<FJsonObject>()); break;
        case 17: program->SetStringField(TEXT("nodeId"), project.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 18: data->SetStringField(TEXT("sourceHash"), FString::ChrN(64, '0')); break;
        case 19: program->GetArrayField(TEXT("registerKernels"))[0]->AsObject()->SetStringField(TEXT("base64"), TEXT("?")); break;
        }
        TestFalse(FString::Printf(TEXT("Private decoder rejects mutation %d"), index),
            asset->ImportPrivateRibbonDelivery(ribbonTestJson(candidate), project, system, error));
        TestFalse(TEXT("Rejection is diagnosed"), error.IsEmpty());
        const auto retained = asset->GetPrivateRibbonDelivery();
        TestTrue(TEXT("Failed import is transactional"), retained && retained->RendererId == renderer &&
            retained->MaterialResourceId == material && asset->GetCapacity() == 64);
    }
    TestFalse(TEXT("Decoder-only import has no approved companion"),
        asset->ValidatePrivateRibbonManifest(error));
    const auto manifestText = ribbonTestJson(ribbonTestManifest(envelope, good));
    if (!TestTrue(TEXT("Matching root material-source companion decodes transactionally"),
        asset->ImportPrivateRibbonPair(good, manifestText, project, system, error)))
    {
        AddError(error);
        return false;
    }
    const auto manifestSha = asset->GetPrivateRibbonManifestSha256();
    TestEqual(TEXT("Exact companion bytes have a separate digest"), manifestSha, ribbonTestHash(manifestText));
    auto nulDelivery = good;
    nulDelivery.AppendChar(TCHAR(0));
    nulDelivery += TEXT("unhashed-suffix");
    auto nulCompanion = manifestText;
    nulCompanion.AppendChar(TCHAR(0));
    nulCompanion += TEXT("unhashed-suffix");
    TestFalse(TEXT("Embedded NUL cannot truncate whole delivery validation"),
        asset->ImportPrivateRibbonPair(nulDelivery, manifestText, project, system, error));
    TestFalse(TEXT("Embedded NUL cannot truncate whole companion validation"),
        asset->ImportPrivateRibbonPair(good, nulCompanion, project, system, error));
    TestEqual(TEXT("Rejected NUL suffix retains prior saved pair"), asset->GetPrivateRibbonManifestSha256(), manifestSha);
    const auto snapshot = asset->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
    TestTrue(TEXT("Saved raw pair re-decodes, not merely cached descriptor"),
        snapshot && snapshot->ValidatePrivateRibbonManifest(error) &&
        snapshot->GetPrivateRibbonManifestSha256() == manifestSha);
    const auto copied = NewObject<ULibraGpuEffectAsset>();
    TestTrue(TEXT("Importer can revalidate a staged raw pair without re-reading files"),
        copied->CopyPrivateRibbonPairFrom(*asset, project, system, error));
    TestTrue(TEXT("Staged copy preserves raw companion, not approval"),
        copied->ValidatePrivateRibbonManifest(error) && copied->GetPrivateRibbonManifestSha256() == manifestSha);
    TestEqual(TEXT("Displayed import digest is only evidence and matches bytes"),
        copied->ImportedRibbonDeliverySha256, ribbonTestHash(good));
    auto importApproval = FLibraGpuRibbonMaterialApproval{};
    importApproval.ProjectAuthority = NewObject<UObject>();
    importApproval.ContentAuthority = NewObject<UObject>();
    importApproval.Authority = NewObject<UObject>();
    importApproval.Material = NewObject<UMaterial>();
    importApproval.Revision = 1;
    importApproval.Epoch = CreatePrivateRibbonApprovalEpoch(1);
    const auto importLifetime = std::make_shared<uint32>(123);
    const auto importScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto importAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto importTicket = liberafx::gpu::captureGeneration(importScope);
    const auto snapshotCaller = NewObject<UObject>(); // Simulates a world cleanup key.
    if (!TestTrue(TEXT("Synthetic source registration only, not a material approval"),
        LibraGpuPrivate::registerRibbonApproval(importLifetime, importApproval, asset, {snapshotCaller},
            importScope, importAdmission)))
    {
        return false;
    }
    const auto scratch = asset->CreatePrivateRibbonSnapshot(snapshotCaller, project, system, error);
    if (!TestTrue(TEXT("Decoded scratch snapshot must not inherit registered caller/world ownership"),
        scratch && scratch->GetOuter() == GetTransientPackage()))
    {
        return false;
    }
    RevokePrivateRibbonApprovalsFor(scratch); // Same key lookup as scratch BeginDestroy.
    TestTrue(TEXT("Scratch cleanup does not revoke a live caller/source ticket"), importTicket.isCurrent());
    for (auto index = 0; index < 27; ++index)
    {
        TSharedPtr<FJsonObject> candidate;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifestText), candidate);
        const auto use = candidate->GetArrayField(TEXT("uses"))[0]->AsObject();
        const auto resource = candidate->GetArrayField(TEXT("resources"))[0]->AsObject();
        const auto binding = use->GetObjectField(TEXT("binding"));
        switch (index)
        {
        case 0: candidate->SetNumberField(TEXT("version"), 2); break;
        case 1: candidate->SetStringField(TEXT("packageSha256"), FString::ChrN(64, '0')); break;
        case 2: candidate->SetStringField(TEXT("evidence"), TEXT("live")); break;
        case 3: candidate->SetStringField(TEXT("materialContract"), TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1")); break;
        case 4: candidate->GetObjectField(TEXT("project"))->SetStringField(TEXT("engine"), TEXT("Unity")); break;
        case 5: candidate->GetObjectField(TEXT("project"))->SetStringField(TEXT("projectId"), system.ToString()); break;
        case 6: candidate->SetStringField(TEXT("systemId"), project.ToString()); break;
        case 7: candidate->SetStringField(TEXT("rendererId"), material.ToString()); break;
        case 8: resource->SetStringField(TEXT("kind"), TEXT("texture")); break;
        case 9: resource->SetStringField(TEXT("id"), system.ToString()); break;
        case 10: use->SetStringField(TEXT("nodeId"), system.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 11: use->SetStringField(TEXT("nodeId"), TEXT("not-a-guid")); break;
        case 12: use->SetArrayField(TEXT("instancePath"), {MakeShared<FJsonValueString>(TEXT("nested"))}); break;
        case 13: binding->SetStringField(TEXT("format"), TEXT("asset-id")); break;
        case 14: binding->SetStringField(TEXT("value"), TEXT("/Game/Other/Material.Material")); break;
        case 15: use->SetStringField(TEXT("location"), TEXT("material:1")); break;
        case 16: candidate->SetBoolField(TEXT("approved"), true); break;
        case 17: candidate->SetArrayField(TEXT("uses"), {}); break;
        case 18: candidate->SetArrayField(TEXT("resources"),
            {MakeShared<FJsonValueObject>(resource), MakeShared<FJsonValueObject>(resource)}); break;
        case 19: use->SetStringField(TEXT("resourceId"), renderer.ToString()); break;
        case 20: use->SetStringField(TEXT("kind"), TEXT("texture")); break;
        case 21: candidate->RemoveField(TEXT("evidence")); break;
        case 22: binding->SetBoolField(TEXT("fallback"), true); break;
        case 23: use->SetStringField(TEXT("nodeId"), TEXT("AAAAAAAA-AAAA-4AAA-8AAA-AAAAAAAAAAAA")); break;
        case 24: use->SetStringField(TEXT("nodeId"), TEXT("00000000-0000-0000-0000-000000000000")); break;
        }
        const auto mutated = index == 25 ? FString::ChrN(65537, ' ') :
            index == 26 ? FString::ChrN(33, '[') + FString::ChrN(33, ']') : ribbonTestJson(candidate);
        TestFalse(FString::Printf(TEXT("Companion mismatch %d fails closed"), index),
            asset->ImportPrivateRibbonPair(good, mutated, project, system, error));
        TestFalse(TEXT("Companion rejection is visible"), error.IsEmpty());
        TestEqual(TEXT("Failed pair import retains old exact companion"), asset->GetPrivateRibbonManifestSha256(), manifestSha);
        TestEqual(TEXT("Failed pair import retains old delivery"), asset->GetPrivateRibbonDeliverySha256(), ribbonTestHash(good));
    }
    TestEqual(TEXT("Even failed pair replacement pre-revokes old approval"),
        importApproval.Epoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Failed pair replacement closes old producer admission"), importTicket.isCurrent());
    TestEqual(TEXT("Pair rejection does not prematurely release old physical owners"), *importLifetime, uint32(123));
    TestTrue(TEXT("Successful decoder-only replacement remains possible for inspection"),
        asset->ImportPrivateRibbonDelivery(good, project, system, error));
    TestTrue(TEXT("Decoder-only replacement never inherits a prior companion"),
        asset->GetPrivateRibbonManifestSha256().IsEmpty());
    if (GIsEditor)
    {
        const auto runtime = NewObject<ULibraGpuEffectRuntime>();
        auto approval = FLibraGpuRibbonMaterialApproval{};
        approval.HostAdmission = ELibraGpuRibbonHostAdmission::ImmutableCookedV1;
        TestFalse(TEXT("Cooked assertion cannot bypass GPU Editor/PIE admission"),
            runtime->BeginPrivateRibbon(asset, approval));
        TestTrue(TEXT("Editor rejection explains the mutation boundary"),
            runtime->LastError.Contains(TEXT("Editor/PIE")));
        TestFalse(TEXT("Denied start is not initialized"), runtime->IsPrivateRibbonMaterialReady());
        TestFalse(TEXT("Preview never inherits actual material admission"),
            runtime->BeginPrivateRibbonPreview(asset, FLibraGpuRibbonPreviewApproval{}));
        TestFalse(TEXT("Unapproved/unowned preview is not initialized"), runtime->IsPrivateRibbonPreviewReady());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonCookedCarrierTest,
    "Libra.GPU.Ribbon.CookedCarrierV9PurposeAndDigest",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonCookedCarrierTest::RunTest(const FString&)
{
    using namespace LibraGpuPrivate;
    auto text = FString{}, error = FString{};
    const auto path = FPaths::Combine(FPaths::GetPath(UTF8_TO_TCHAR(__FILE__)), TEXT("Fixtures/white-emitter.lfxgpu"));
    auto fixture = TSharedPtr<FJsonObject>{};
    if (!FFileHelper::LoadFileToString(text, *path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), fixture) || !fixture)
    {
        AddError(TEXT("Missing structural decoder fixture."));
        return false;
    }
    const auto project = FGuid(1, 2, 3, 4), system = FGuid(5, 6, 7, 8), renderer = FGuid(9, 10, 11, 12);
    const auto envelope = ribbonTestEnvelope(fixture, project, system, renderer, FGuid(13, 14, 15, 16));
    if (!envelope)
    {
        return false;
    }
    const auto metadata = envelope->GetObjectField(TEXT("program"))->GetObjectField(TEXT("metadata"));
    metadata->SetBoolField(TEXT("hasSpawnRate"), true);
    metadata->SetNumberField(TEXT("spawnRate"), 25);
    const auto raw = ribbonTestJson(envelope);
    const auto bytes = ribbonDiagnosticTestPackage(envelope, 9);
    const auto companion = ribbonTestManifest(envelope, raw);
    companion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(bytes));
    const auto manifest = ribbonTestJson(companion);
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    if (!TestTrue(TEXT("Strict v9 preserves the old LFGD payload but hashes all container bytes"),
        asset->ImportRibbonCookedPackage(bytes, manifest, project, system, error)))
    {
        AddError(error);
        return false;
    }
    const auto digest = asset->GetPrivateRibbonDeliverySha256();
    TestTrue(TEXT("Purpose marker is cooked, never diagnostic"), asset->IsRibbonCookedPackage() && !asset->IsRibbonDiagnostic());
    TestFalse(TEXT("Legacy billboard admission remains closed"), asset->ValidateProgram(error));
    TestEqual(TEXT("Full container digest is retained"), digest, hashRibbonBytes(bytes));
    TestFalse(TEXT("Raw reader cannot reuse container-hash approval"),
        asset->ImportPrivateRibbonPair(raw, manifest, project, system, error));
    const auto rawManifest = ribbonTestJson(ribbonTestManifest(envelope, raw));
    TestFalse(TEXT("v9 reader cannot reuse raw-LFGD-hash approval"),
        asset->ImportRibbonCookedPackage(bytes, rawManifest, project, system, error));
    TestFalse(TEXT("v8 diagnostic reader rejects v9"), asset->ImportRibbonDiagnosticPackage(bytes, manifest, project, system, error));
    TestFalse(TEXT("Expected project is independent"), asset->ImportRibbonCookedPackage(bytes, manifest, system, system, error));
    TestFalse(TEXT("Expected system is independent"), asset->ImportRibbonCookedPackage(bytes, manifest, project, project, error));
    for (auto index = 0; index < 17; ++index)
    {
        auto candidate = bytes;
        switch (index)
        {
        case 0: candidate[4] = 5; break;
        case 1: candidate[4] = 6; break;
        case 2: candidate[4] = 7; break;
        case 3: candidate[4] = 8; break;
        case 4: candidate[4] = 10; break;
        case 5: candidate[6] = 28; break;
        case 6: candidate[8] ^= 1; break;
        case 7: candidate[12] = 1; break;
        case 8: candidate[16] = 2; break;
        case 9: candidate[20] = 1; break;
        case 10: candidate[24] ^= 1; break;
        case 11: candidate.Add(0); break;
        case 12: candidate.Pop(); break;
        case 13: candidate[28] = 0xff; break;
        case 14: candidate[28] = 0; break;
        case 15: candidate[0] = 'X'; break;
        case 16: candidate.SetNum(27); break;
        }
        companion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(candidate));
        TestFalse(FString::Printf(TEXT("Header/purpose/UTF8 mutation %d rejected even after rehash"), index),
            asset->ImportRibbonCookedPackage(candidate, ribbonTestJson(companion), project, system, error));
        TestFalse(TEXT("Failed replacement has an explanation"), error.IsEmpty());
        TestTrue(TEXT("Failed replacement retains complete old pair and purpose"),
            asset->IsRibbonCookedPackage() && asset->GetPrivateRibbonDeliverySha256() == digest &&
            asset->GetPrivateRibbonManifestSha256() == ribbonTestHash(manifest));
    }
    for (auto index = 0; index < 4; ++index)
    {
        metadata->SetBoolField(TEXT("hasSpawnRate"), index != 0);
        metadata->SetBoolField(TEXT("dynamicSpawnRate"), index == 1);
        metadata->SetNumberField(TEXT("spawnRate"), index == 2 ? -1 : index == 3 ? 1000001 : 25);
        const auto candidate = ribbonDiagnosticTestPackage(envelope, 9);
        const auto changed = ribbonTestManifest(envelope, ribbonTestJson(envelope));
        changed->SetStringField(TEXT("packageSha256"), hashRibbonBytes(candidate));
        TestFalse(TEXT("Missing/dynamic/out-of-range rate cannot partially commit v9"),
            asset->ImportRibbonCookedPackage(candidate, ribbonTestJson(changed), project, system, error));
        TestEqual(TEXT("Rejected rate retains old exact digest"), asset->GetPrivateRibbonDeliverySha256(), digest);
    }
    const auto snapshot = asset->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
    const auto copy = NewObject<ULibraGpuEffectAsset>();
    TestTrue(TEXT("Snapshot/copy re-decode original binary and original companion, preserving mode"),
        snapshot && snapshot->IsRibbonCookedPackage() &&
        snapshot->GetPrivateRibbonDeliverySha256() == digest &&
        copy->CopyPrivateRibbonPairFrom(*asset, project, system, error) && copy->IsRibbonCookedPackage() &&
        copy->GetPrivateRibbonManifestSha256() == ribbonTestHash(manifest));
    auto crossEnvelope = TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(raw), crossEnvelope) || !crossEnvelope)
    {
        AddError(TEXT("Could not reconstruct the valid independent Cross fixture."));
        return false;
    }
    crossEnvelope->GetObjectField(TEXT("descriptor"))->SetStringField(TEXT("mode"), TEXT("Cross"));
    const auto crossBytes = ribbonDiagnosticTestPackage(crossEnvelope, 11);
    const auto crossCompanion = ribbonTestManifest(crossEnvelope, ribbonTestJson(crossEnvelope));
    crossCompanion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(crossBytes));
    const auto crossManifest = ribbonTestJson(crossCompanion);
    TestTrue(TEXT("v11 carries Cross through saved descriptor, not canonical/metadata mutation"),
        copy->ImportRibbonCookedPackage(crossBytes, crossManifest, project, system, error) &&
        copy->GetPrivateRibbonDelivery()->Planes == 2);
    const auto crossCopy = copy->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
    TestTrue(TEXT("Cross binary/source survives fresh snapshot decode"),
        crossCopy && crossCopy->GetPrivateRibbonDelivery()->Planes == 2 &&
        crossCopy->GetPrivateRibbonDeliverySha256() == hashRibbonBytes(crossBytes));
    TestFalse(TEXT("Raw LFGD cannot silently accept Cross"),
        copy->ImportPrivateRibbonDelivery(ribbonTestJson(crossEnvelope), project, system, error));
    crossEnvelope->GetObjectField(TEXT("descriptor"))->SetNumberField(TEXT("widthScale"), 1);
    const auto unsupportedProfile = ribbonDiagnosticTestPackage(crossEnvelope, 11);
    crossCompanion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(unsupportedProfile));
    TestFalse(TEXT("CPU width/profile extensions are not silently accepted as GPU Cross"),
        copy->ImportRibbonCookedPackage(unsupportedProfile, ribbonTestJson(crossCompanion), project, system, error));
    crossEnvelope->GetObjectField(TEXT("descriptor"))->RemoveField(TEXT("widthScale"));
    const auto mismatched = ribbonDiagnosticTestPackage(crossEnvelope, 9);
    crossCompanion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(mismatched));
    TestFalse(TEXT("Old v9 must stay Single even with a matching whole-container SHA"),
        copy->ImportRibbonCookedPackage(mismatched, ribbonTestJson(crossCompanion), project, system, error));
    crossEnvelope->GetObjectField(TEXT("descriptor"))->SetStringField(TEXT("mode"), TEXT("Single"));
    const auto mislabeled = ribbonDiagnosticTestPackage(crossEnvelope, 11);
    crossEnvelope->GetObjectField(TEXT("descriptor"))->SetStringField(TEXT("mode"), TEXT("Cross"));
    crossCompanion->SetStringField(TEXT("packageSha256"), hashRibbonBytes(mislabeled));
    TestFalse(TEXT("Cross v11 cannot be a silent Single downgrade"),
        copy->ImportRibbonCookedPackage(mislabeled, ribbonTestJson(crossCompanion), project, system, error));
    crossEnvelope->SetStringField(TEXT("format"), TEXT("LFGD-PIE"));
    const auto crossData = crossEnvelope->GetObjectField(TEXT("descriptor"));
    for (const auto key : {TEXT("materialResourceId"), TEXT("bindingFormat"), TEXT("bindingValue"), TEXT("materialContract")})
    {
        crossData->RemoveField(key);
    }
    crossData->SetStringField(TEXT("diagnosticContract"), TEXT("unreal.gpu-pie-vertex-rgba-preview-v1"));
    const auto crossProgram = crossEnvelope->GetObjectField(TEXT("program"));
    crossProgram->RemoveField(TEXT("rendererBindingsVersion"));
    crossProgram->RemoveField(TEXT("rendererBindings"));
    const auto crossDiagnostic = ribbonDiagnosticTestPackage(crossEnvelope, 10);
    const auto crossDiagnosticManifest = ribbonTestJson(ribbonDiagnosticTestManifest(crossEnvelope, crossDiagnostic));
    TestTrue(TEXT("v10 is Cross color-only diagnostic, not material admission"),
        copy->ImportRibbonDiagnosticPackage(crossDiagnostic, crossDiagnosticManifest, project, system, error) &&
        copy->IsRibbonDiagnostic() && copy->GetPrivateRibbonDelivery()->Planes == 2);
    TestFalse(TEXT("Cooked reader cannot accept Cross diagnostic"),
        copy->ImportRibbonCookedPackage(crossDiagnostic, crossDiagnosticManifest, project, system, error));
    const auto wrongDiagnostic = ribbonDiagnosticTestPackage(crossEnvelope, 8);
    TestFalse(TEXT("Old v8 cannot accept Cross even after updating its diagnostic digest"),
        copy->ImportRibbonDiagnosticPackage(wrongDiagnostic,
            ribbonTestJson(ribbonDiagnosticTestManifest(crossEnvelope, wrongDiagnostic)), project, system, error));
    auto ordinary = liberafx::SpawnablePackage{};
    auto cpuDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto expectedCpuProject = std::array<std::uint8_t, 16>{0x11};
    for (const auto* crossPurpose : {&crossBytes, &crossDiagnostic})
    {
        TestTrue(TEXT("General LFXP cannot route either GPU Cross purpose"),
            liberafx::loadSpawnablePackage(crossPurpose->GetData(), crossPurpose->Num(), ordinary) == liberafx::Result::UnsupportedBinary);
        TestTrue(TEXT("CPU actual-material loader cannot consume a GPU Cross carrier"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(crossPurpose->GetData(), crossPurpose->Num(),
                "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) == liberafx::Result::UnsupportedBinary);
        TestTrue(TEXT("CPU diagnostic loader cannot consume a GPU Cross carrier"),
            liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(crossPurpose->GetData(), crossPurpose->Num(),
                "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) == liberafx::Result::UnsupportedBinary);
    }
    TestTrue(TEXT("General package rejects v9"), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), ordinary) == liberafx::Result::UnsupportedBinary);
    TestTrue(TEXT("CPU private reader rejects v9"),
        liberafx::topology::internal::loadCpuRibbonPrivatePackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) == liberafx::Result::UnsupportedBinary);
    TestTrue(TEXT("CPU color preview reader rejects v9"),
        liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) == liberafx::Result::UnsupportedBinary);
    auto profileEnvelope = TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(raw), profileEnvelope) || !profileEnvelope)
    {
        return false;
    }
    const auto profileData = profileEnvelope->GetObjectField(TEXT("descriptor"));
    const auto profile = MakeShared<FJsonObject>();
    profile->SetNumberField(TEXT("widthScale"), 2);
    auto keys = TArray<TSharedPtr<FJsonValue>>{};
    for (auto index=0;index<2;++index)
    {
        const auto key = MakeShared<FJsonObject>();
        key->SetNumberField(TEXT("distance"), index);
        key->SetNumberField(TEXT("value"), 1-index);
        key->SetNumberField(TEXT("inSlope"), 0);
        key->SetNumberField(TEXT("outSlope"), 0);
        key->SetNumberField(TEXT("inWeight"), 1.0/3.0);
        key->SetNumberField(TEXT("outWeight"), 1.0/3.0);
        key->SetNumberField(TEXT("interpolation"), 2);
        keys.Add(MakeShared<FJsonValueObject>(key));
    }
    profile->SetArrayField(TEXT("keys"), keys);
    profileData->SetObjectField(TEXT("widthProfile"), profile);
    profileData->SetField(TEXT("widthWave"), MakeShared<FJsonValueNull>());
    auto importProfile = [&]()
    {
        const auto candidate = ribbonDiagnosticTestPackage(profileEnvelope, 13);
        const auto candidateManifest = ribbonTestManifest(profileEnvelope, ribbonTestJson(profileEnvelope));
        candidateManifest->SetStringField(TEXT("packageSha256"), hashRibbonBytes(candidate));
        return copy->ImportRibbonCookedPackage(candidate, ribbonTestJson(candidateManifest), project, system, error);
    };
    for (const auto* mode : {TEXT("Single"),TEXT("Cross")})
    {
        profileData->SetStringField(TEXT("mode"), mode);
        TestTrue(TEXT("v13 supports explicit mode and static weighted profile"), importProfile());
        const auto typed = copy->GetPrivateRibbonDelivery();
        TestTrue(TEXT("Native freezes packed width keys, scale and disabled wave"),
            typed && typed->bWidthProfile && typed->WidthScale==2 &&
            typed->WidthKeys.Num()==16 && typed->WidthKeys[7]==3 && !typed->bWidthWave);
        const auto saved = copy->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
        TestTrue(TEXT("Profile survives fresh binary snapshot decode"),
            saved && saved->GetPrivateRibbonDelivery()->bWidthProfile &&
            saved->GetPrivateRibbonDelivery()->WidthKeys.Num()==16);
    }
    profile->SetNumberField(TEXT("widthScale"), 0);
    TestTrue(TEXT("Zero authored width scale is valid"), importProfile());
    profile->SetNumberField(TEXT("widthScale"), 10001);
    TestFalse(TEXT("Width scale above CPU contract rejected"), importProfile());
    profile->SetNumberField(TEXT("widthScale"), 2);
    const auto key = keys[1]->AsObject();
    key->SetNumberField(TEXT("distance"), 0);
    TestFalse(TEXT("Duplicate normalized key distance rejected"), importProfile());
    key->SetNumberField(TEXT("distance"), 1);
    key->SetNumberField(TEXT("interpolation"), 1.000000001);
    TestFalse(TEXT("Float rounding must not legalize fractional interpolation"), importProfile());
    key->SetNumberField(TEXT("interpolation"), 3);
    TestFalse(TEXT("Unknown interpolation rejected"), importProfile());
    key->SetNumberField(TEXT("interpolation"), 2);
    key->SetNumberField(TEXT("value"), 1e-300);
    TestFalse(TEXT("Nonzero to float zero underflow rejected"), importProfile());
    key->SetNumberField(TEXT("value"), 1e-40);
    TestFalse(TEXT("Subnormal floats cannot silently become DX12 flush-to-zero"), importProfile());
    key->SetNumberField(TEXT("value"), 0);
    key->SetNumberField(TEXT("inWeight"), 1);
    TestFalse(TEXT("Invalid cubic weight rejected"), importProfile());
    key->SetNumberField(TEXT("inWeight"), 1.0/3.0);
    const auto wave = MakeShared<FJsonObject>();
    wave->SetNumberField(TEXT("amplitude"), 1);
    wave->SetNumberField(TEXT("distanceCycles"), 2);
    wave->SetNumberField(TEXT("cyclesPerSecond"), -10);
    wave->SetNumberField(TEXT("phaseCycles"), 1);
    profileData->SetObjectField(TEXT("widthWave"), wave);
    TestTrue(TEXT("Explicit root-clock width wave carries signed rate"), importProfile());
    wave->SetNumberField(TEXT("amplitude"), 1.01);
    TestFalse(TEXT("Wave amplitude above CPU bound rejected"), importProfile());
    wave->SetNumberField(TEXT("amplitude"), 0);
    TestTrue(TEXT("Explicit zero amplitude is valid, distinct from absent feature"), importProfile());
    wave->SetNumberField(TEXT("cyclesPerSecond"), 11);
    TestFalse(TEXT("Wave rate above CPU bound rejected"), importProfile());
    wave->SetNumberField(TEXT("cyclesPerSecond"), 0);
    wave->SetNumberField(TEXT("seed"), 1);
    TestFalse(TEXT("Unknown wave input is not silently ignored"), importProfile());
    wave->RemoveField(TEXT("seed"));
    const auto profileBytes = ribbonDiagnosticTestPackage(profileEnvelope, 13);
    const auto profileManifest = ribbonTestManifest(profileEnvelope, ribbonTestJson(profileEnvelope));
    profileManifest->SetStringField(TEXT("packageSha256"), hashRibbonBytes(profileBytes));
    TestFalse(TEXT("Profile cooked cannot route to diagnostic reader"),
        copy->ImportRibbonDiagnosticPackage(profileBytes, ribbonTestJson(profileManifest), project, system, error));
    const auto oldProfileBytes = ribbonDiagnosticTestPackage(profileEnvelope, 11);
    profileManifest->SetStringField(TEXT("packageSha256"), hashRibbonBytes(oldProfileBytes));
    TestFalse(TEXT("Old Cross carrier refuses even flat explicit width extensions"),
        copy->ImportRibbonCookedPackage(oldProfileBytes, ribbonTestJson(profileManifest), project, system, error));
    profileEnvelope->SetStringField(TEXT("format"),TEXT("LFGD-PIE"));
    for (const auto* name : {TEXT("materialResourceId"),TEXT("bindingFormat"),TEXT("bindingValue"),TEXT("materialContract")})
    {
        profileData->RemoveField(name);
    }
    profileData->SetStringField(TEXT("diagnosticContract"),TEXT("unreal.gpu-pie-vertex-rgba-preview-v1"));
    profileEnvelope->GetObjectField(TEXT("program"))->RemoveField(TEXT("rendererBindingsVersion"));
    profileEnvelope->GetObjectField(TEXT("program"))->RemoveField(TEXT("rendererBindings"));
    const auto profileDiagnostic = ribbonDiagnosticTestPackage(profileEnvelope,12);
    TestTrue(TEXT("v12 profile/wave is diagnostic only"),
        copy->ImportRibbonDiagnosticPackage(profileDiagnostic,
            ribbonTestJson(ribbonDiagnosticTestManifest(profileEnvelope,profileDiagnostic)),project,system,error));
    for (const auto* candidate : {&profileBytes,&profileDiagnostic})
    {
        TestTrue(TEXT("General LFXP refuses width-profile GPU purposes"),
            liberafx::loadSpawnablePackage(candidate->GetData(),candidate->Num(),ordinary)==liberafx::Result::UnsupportedBinary);
        TestTrue(TEXT("CPU reader refuses GPU profile/wave purposes"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidate->GetData(),candidate->Num(),
                "Unreal","unreal.object-path",expectedCpuProject.data(),ordinary,cpuDescriptor)==liberafx::Result::UnsupportedBinary);
    }
    auto trailEnvelope=TSharedPtr<FJsonObject>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(raw),trailEnvelope) || !trailEnvelope)
    {
        return false;
    }
    const auto trailData=trailEnvelope->GetObjectField(TEXT("descriptor"));
    trailData->SetStringField(TEXT("policy"),TEXT("gpu-particle-trail-root-spawn-update-v1"));
    trailData->SetField(TEXT("widthProfile"),MakeShared<FJsonValueNull>());
    trailData->SetField(TEXT("widthWave"),MakeShared<FJsonValueNull>());
    const auto settings=MakeShared<FJsonObject>();
    settings->SetNumberField(TEXT("maxParticles"),64);
    settings->SetNumberField(TEXT("maxPoints"),8);
    settings->SetNumberField(TEXT("minDistance"),.0001);
    trailData->SetObjectField(TEXT("trail"),settings);
    auto importTrail=[&](uint16 version=15)
    {
        const auto candidate=ribbonDiagnosticTestPackage(trailEnvelope,version);
        const auto companion=ribbonTestManifest(trailEnvelope,ribbonTestJson(trailEnvelope));
        companion->SetStringField(TEXT("packageSha256"),hashRibbonBytes(candidate));
        return copy->ImportRibbonCookedPackage(candidate,ribbonTestJson(companion),project,system,error);
    };
    for (const auto* mode : {TEXT("Single"),TEXT("Cross")})
    {
        trailData->SetStringField(TEXT("mode"),mode);
        TestTrue(TEXT("Trail purpose accepts mode with explicitly disabled width features"),importTrail());
        const auto decoded=copy->GetPrivateRibbonDelivery();
        TestTrue(TEXT("Trail cached discriminator is not Chain"),decoded && decoded->TrailPoints==8 && !decoded->bWidthProfile);
        const auto saved=copy->CreatePrivateRibbonSnapshot(GetTransientPackage(),project,system,error);
        TestTrue(TEXT("Trail snapshot re-decodes complete original binary"),
            saved && saved->GetPrivateRibbonDelivery() && saved->GetPrivateRibbonDelivery()->TrailPoints==8);
    }
    TestFalse(TEXT("Profile Chain carrier never silently accepts Trail"),importTrail(13));
    settings->SetNumberField(TEXT("maxParticles"),63);
    TestFalse(TEXT("GPU Trail explicitly requires capacity==maxParticles, not CPU live-count bound"),importTrail());
    settings->SetNumberField(TEXT("maxParticles"),64);
    settings->SetNumberField(TEXT("unused"),1);
    TestFalse(TEXT("Unknown Trail setting cannot become an ignored author choice"),importTrail());
    settings->RemoveField(TEXT("unused"));
    trailData->SetStringField(TEXT("scope"),TEXT("Child"));
    TestFalse(TEXT("Trail cannot substitute root time for unsupported child-local scope"),importTrail());
    trailData->SetStringField(TEXT("scope"),TEXT("Root"));
    for (auto points : {1.,9.,2.5})
    {
        settings->SetNumberField(TEXT("maxPoints"),points);
        TestFalse(TEXT("Trail point storage bound is strict"),importTrail());
    }
    settings->SetNumberField(TEXT("maxPoints"),2);
    settings->SetNumberField(TEXT("minDistance"),0);
    TestFalse(TEXT("Trail cannot capture with unsupported zero threshold"),importTrail());
    settings->SetNumberField(TEXT("minDistance"),1);
    wave->SetNumberField(TEXT("amplitude"),.5);
    wave->SetNumberField(TEXT("cyclesPerSecond"),1);
    trailData->SetObjectField(TEXT("widthWave"),wave);
    TestFalse(TEXT("Trail wave still requires explicit static profile"),importTrail());
    trailData->SetObjectField(TEXT("widthProfile"),profile);
    TestTrue(TEXT("Trail mode combines bounded history, static width profile and wave"),importTrail());
    trailData->SetStringField(TEXT("policy"),TEXT("gpu-sequential-root-spawn-update-v1"));
    TestFalse(TEXT("Chain policy is not an alias for particle history"),importTrail());
    trailData->SetStringField(TEXT("policy"),TEXT("gpu-particle-trail-root-spawn-update-v1"));
    const auto trailCooked=ribbonDiagnosticTestPackage(trailEnvelope,15);
    trailEnvelope->SetStringField(TEXT("format"),TEXT("LFGD-PIE"));
    for (const auto* name : {TEXT("materialResourceId"),TEXT("bindingFormat"),TEXT("bindingValue"),TEXT("materialContract")})
    {
        trailData->RemoveField(name);
    }
    trailData->SetStringField(TEXT("diagnosticContract"),TEXT("unreal.gpu-pie-vertex-rgba-preview-v1"));
    trailEnvelope->GetObjectField(TEXT("program"))->RemoveField(TEXT("rendererBindingsVersion"));
    trailEnvelope->GetObjectField(TEXT("program"))->RemoveField(TEXT("rendererBindings"));
    const auto trailDiagnostic=ribbonDiagnosticTestPackage(trailEnvelope,14);
    TestTrue(TEXT("Trail v14 is explicitly color-only diagnostic"),
        copy->ImportRibbonDiagnosticPackage(trailDiagnostic,
            ribbonTestJson(ribbonDiagnosticTestManifest(trailEnvelope,trailDiagnostic)),project,system,error));
    TestFalse(TEXT("Trail diagnostic never becomes a cooked material carrier"),
        copy->ImportRibbonCookedPackage(trailDiagnostic,
            ribbonTestJson(ribbonDiagnosticTestManifest(trailEnvelope,trailDiagnostic)),project,system,error));
    TestFalse(TEXT("Trail cooked never becomes a material-free diagnostic"),
        copy->ImportRibbonDiagnosticPackage(trailCooked,TEXT("{}"),project,system,error));
    for (const auto* candidate : {&trailCooked,&trailDiagnostic})
    {
        TestTrue(TEXT("General LFXP refuses both GPU Trail purposes"),
            liberafx::loadSpawnablePackage(candidate->GetData(),candidate->Num(),ordinary)==liberafx::Result::UnsupportedBinary);
        TestTrue(TEXT("CPU material reader never interprets GPU Trail history"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidate->GetData(),candidate->Num(),
                "Unreal","unreal.object-path",expectedCpuProject.data(),ordinary,cpuDescriptor)==liberafx::Result::UnsupportedBinary);
    }
    return true; // Synthetic wire validation only; NOT compiler/material/render evidence.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonEpochRevokeTest,
    "Libra.GPU.Ribbon.PrivateApprovalRevocationPins",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonEpochRevokeTest::RunTest(const FString&)
{
    // Registry mechanics ONLY. These synthetic objects are NOT material
    // authorization and are never passed to BeginPrivateRibbon.
    const auto project = NewObject<UObject>();
    const auto content = NewObject<UObject>();
    const auto authority = NewObject<UObject>();
    const auto material = NewObject<UMaterial>();
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    auto approval = FLibraGpuRibbonMaterialApproval{};
    TestTrue(TEXT("Native approval defaults to no host admission"),
        approval.HostAdmission == ELibraGpuRibbonHostAdmission::Unsupported);
    approval.ProjectAuthority = project;
    approval.ContentAuthority = content;
    approval.Authority = authority;
    approval.Material = material;
    approval.Epoch = CreatePrivateRibbonApprovalEpoch(1);
    approval.Revision = 1;
    const auto lifetime = std::make_shared<uint32>(42);
    const auto scope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto admission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto scopeTicket = liberafx::gpu::captureGeneration(scope);
    const auto admissionTicket = liberafx::gpu::captureGeneration(admission);
    TestFalse(TEXT("Zero revision cannot mint a GPU token"), bool(CreatePrivateRibbonApprovalEpoch(0)));
    if (!TestTrue(TEXT("GPU module factory supplies the epoch"), bool(approval.Epoch)))
    {
        return false;
    }
    TestTrue(TEXT("Registry accepts a live scope pin"), LibraGpuPrivate::registerRibbonApproval(
        lifetime, approval, asset, {}, scope, admission));
    const auto subobject = NewObject<UObject>(project);
    RevokePrivateRibbonApprovalsFor(subobject);
    TestEqual(TEXT("Project mutation closes approval before further draws"), approval.Epoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Pre-mutation revokes queued producer scope tickets"), scopeTicket.isCurrent());
    TestFalse(TEXT("Pre-mutation revokes queued draw admission tickets"), admissionTicket.isCurrent());
    TestEqual(TEXT("Revocation does not destroy submitted resource lifetime"), *lifetime, uint32(42));
    TestFalse(TEXT("Closed epoch cannot register a new scope"), LibraGpuPrivate::registerRibbonApproval(
        lifetime, approval, asset, {}, std::make_shared<liberafx::gpu::GenerationEpoch>(),
        std::make_shared<liberafx::gpu::GenerationEpoch>()));

    approval.Epoch = CreatePrivateRibbonApprovalEpoch(2);
    approval.Revision = 2;
    const auto directScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto directAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto directScopeTicket = liberafx::gpu::captureGeneration(directScope);
    const auto directAdmissionTicket = liberafx::gpu::captureGeneration(directAdmission);
    TestTrue(TEXT("Independent live epoch registers"), LibraGpuPrivate::registerRibbonApproval(
        lifetime, approval, asset, {}, directScope, directAdmission));
    auto otherApproval = approval;
    otherApproval.Epoch = CreatePrivateRibbonApprovalEpoch(3);
    otherApproval.Revision = 3;
    const auto otherScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto otherAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto otherScopeTicket = liberafx::gpu::captureGeneration(otherScope);
    const auto otherAdmissionTicket = liberafx::gpu::captureGeneration(otherAdmission);
    TestTrue(TEXT("Another epoch sharing object keys registers"), LibraGpuPrivate::registerRibbonApproval(
        lifetime, otherApproval, asset, {}, otherScope, otherAdmission));
    RevokePrivateRibbonApprovalEpoch(approval.Epoch);
    RevokePrivateRibbonApprovalEpoch(approval.Epoch); // Idempotent.
    TestEqual(TEXT("Direct epoch revoke clears approval"), approval.Epoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Direct epoch revoke closes producer scope"), directScopeTicket.isCurrent());
    TestFalse(TEXT("Direct epoch revoke closes draw admission"), directAdmissionTicket.isCurrent());
    TestEqual(TEXT("Direct revoke does not clear unrelated epoch"), otherApproval.Epoch->GetRevision(), uint64(3));
    TestTrue(TEXT("Unrelated scope remains live"), otherScopeTicket.isCurrent());
    TestTrue(TEXT("Unrelated admission remains live"), otherAdmissionTicket.isCurrent());
    TestEqual(TEXT("Direct revoke preserves synthetic lifetime marker"), *lifetime, uint32(42));
    RevokePrivateRibbonApprovalsFor(otherApproval.ContentAuthority);
    TestEqual(TEXT("Independent content authority revokes its remaining GPU play"), otherApproval.Epoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Content revoke closes scope"), otherScopeTicket.isCurrent());
    TestEqual(TEXT("Revocation still preserves physical lifetime marker"), *lifetime, uint32(42));
    const auto cleanupKey = NewObject<UObject>(); // Dependency mechanics, not real world cleanup.
    auto cleanupApproval = approval;
    cleanupApproval.Epoch = CreatePrivateRibbonApprovalEpoch(4);
    cleanupApproval.Revision = 4;
    const auto cleanupScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto cleanupAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto cleanupTicket = liberafx::gpu::captureGeneration(cleanupScope);
    TestTrue(TEXT("World-cleanup equality key can be registered as a dependency"),
        LibraGpuPrivate::registerRibbonApproval(lifetime, cleanupApproval, asset, {cleanupKey},
            cleanupScope, cleanupAdmission));
    RevokePrivateRibbonApprovalsFor(cleanupKey);
    TestEqual(TEXT("Cleanup key closes its independent per-play token"), cleanupApproval.Epoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Cleanup key closes producer tickets"), cleanupTicket.isCurrent());
    const auto previewLifetime = std::make_shared<uint32>(456); // No UObject pin.
    const auto previewEpoch = CreatePrivateRibbonApprovalEpoch(1);
    const auto previewScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto previewAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto previewTicket = liberafx::gpu::captureGeneration(previewScope);
    TestTrue(TEXT("Native preview scope uses only GT source/project/content/cleanup keys"),
        LibraGpuPrivate::registerRibbonPreviewApproval(previewLifetime, previewEpoch, 1,
            {asset, project, content, cleanupKey}, previewScope, previewAdmission));
    RevokePrivateRibbonApprovalsFor(asset);
    TestEqual(TEXT("Source import/edit revokes preview epoch"), previewEpoch->GetRevision(), uint64(0));
    TestFalse(TEXT("Source edit closes queued preview tickets"), previewTicket.isCurrent());
    TestEqual(TEXT("Native retirement lifetime is not destroyed by revoke"), *previewLifetime, uint32(456));
    const auto worldKey = NewObject<UWorld>(); // Uninitialized equality key only, no scene/RHI.
    const auto worldChild = NewObject<UObject>(worldKey);
    const auto worldEpoch = CreatePrivateRibbonApprovalEpoch(1);
    const auto worldScope = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto worldAdmission = std::make_shared<liberafx::gpu::GenerationEpoch>();
    const auto worldTicket = liberafx::gpu::captureGeneration(worldScope);
    TestTrue(TEXT("World cleanup key registration is explicit"),
        LibraGpuPrivate::registerRibbonPreviewApproval(previewLifetime, worldEpoch, 1,
            {asset, project, content, worldKey}, worldScope, worldAdmission));
    RevokePrivateRibbonApprovalsFor(worldChild);
    TestTrue(TEXT("Unrelated world descendant cleanup does not revoke the scene"), worldTicket.isCurrent());
    RevokePrivateRibbonApprovalsFor(worldKey);
    TestFalse(TEXT("Actual world cleanup still revokes its scope"), worldTicket.isCurrent());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonCompilerFixtureTest,
    "Libra.GPU.Ribbon.ExplicitCompilerWriterFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonCompilerFixtureTest::RunTest(const FString&)
{
    auto path = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraRibbonCompilerFixture="), path))
    {
        AddInfo(TEXT("SKIPPED: no explicit -LibraRibbonCompilerFixture=<path>; synthetic packets are not compiler/writer evidence."));
        return true;
    }
    auto bytes = TArray<uint8>{};
    auto manifestBytes = TArray<uint8>{};
    auto json = FString{};
    auto manifest = FString{};
    const auto manifestPath = FPaths::ChangeExtension(path, TEXT("lfxribbon.json"));
    if (path.IsEmpty() || !FFileHelper::LoadFileToArray(bytes, *path) ||
        !FFileHelper::LoadFileToString(json, *path) ||
        !FFileHelper::LoadFileToArray(manifestBytes, *manifestPath) ||
        !FFileHelper::LoadFileToString(manifest, *manifestPath))
    {
        AddError(TEXT("Explicit compiler/writer LFGD or same-base companion is missing/unreadable; no synthetic fallback."));
        return false;
    }
    auto project = FGuid{}, system = FGuid{}, renderer = FGuid{}, resource = FGuid{};
    FGuid::Parse(TEXT("11111111-1111-4111-8111-111111111111"), project);
    FGuid::Parse(TEXT("22222222-2222-4222-8222-222222222222"), system);
    FGuid::Parse(TEXT("33333333-3333-4333-8333-333333333333"), renderer);
    FGuid::Parse(TEXT("44444444-4444-4444-8444-444444444444"), resource);
    auto error = FString{};
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    if (!TestTrue(TEXT("Actual supplied C# compiler/writer bytes decode with fixed expected identities"),
        asset->ImportPrivateRibbonPair(json, manifest, project, system, error)))
    {
        AddError(error);
        return false;
    }
    const auto descriptor = asset->GetPrivateRibbonDelivery();
    TestTrue(TEXT("Saved renderer and portable material UUIDs reach native descriptor"),
        descriptor && descriptor->RendererId == renderer && descriptor->MaterialResourceId == resource);
    TestTrue(TEXT("Actual writer fixture preserves explicit fixed spawn rate"),
        asset->GetAuthoredSpawnRate() == 10.0f);
    uint8 digest[SHA256_DIGEST_LENGTH];
    SHA256(bytes.GetData(), bytes.Num(), digest);
    TestEqual(TEXT("Native exact delivery digest equals actual UTF-8 file bytes"),
        asset->GetPrivateRibbonDeliverySha256(), BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower());
    SHA256(manifestBytes.GetData(), manifestBytes.Num(), digest);
    TestEqual(TEXT("Native exact companion digest equals actual UTF-8 file bytes"),
        asset->GetPrivateRibbonManifestSha256(), BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower());
    TestTrue(TEXT("Actual writer companion matches the decoded delivery"),
        asset->ValidatePrivateRibbonManifest(error));
    TestFalse(TEXT("Decoder success is not legacy/material-authorized playback"),
        asset->ValidateProgram(error));
    AddInfo(TEXT("Decoder-only compiler/writer fixture; no authority, GPU execution, shader/pixel or source/packet semantic equivalence proof."));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonDiagnosticPackageTest,
    "Libra.GPU.Ribbon.PieDiagnosticV8StructuralDecoder",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLibraGpuRibbonDiagnosticPackageTest::RunTest(const FString&)
{
    using namespace LibraGpuPrivate;
    auto text = FString{}, error = FString{};
    auto fixture = TSharedPtr<FJsonObject>{};
    const auto path = FPaths::Combine(FPaths::GetPath(UTF8_TO_TCHAR(__FILE__)), TEXT("Fixtures/white-emitter.lfxgpu"));
    if (!FFileHelper::LoadFileToString(text, *path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), fixture) || !fixture)
    {
        AddError(TEXT("Missing structural decoder fixture."));
        return false;
    }
    const auto project = FGuid(1, 2, 3, 4), system = FGuid(5, 6, 7, 8), renderer = FGuid(9, 10, 11, 12);
    const auto envelope = ribbonTestEnvelope(fixture, project, system, renderer, FGuid(13, 14, 15, 16));
    if (!envelope)
    {
        return false;
    }
    const auto legacyText = ribbonTestJson(envelope);
    envelope->SetStringField(TEXT("format"), TEXT("LFGD-PIE"));
    const auto descriptor = envelope->GetObjectField(TEXT("descriptor"));
    for (const auto key : {TEXT("materialResourceId"), TEXT("bindingFormat"), TEXT("bindingValue"), TEXT("materialContract")})
    {
        descriptor->RemoveField(key);
    }
    descriptor->SetStringField(TEXT("diagnosticContract"), TEXT("unreal.gpu-pie-vertex-rgba-preview-v1"));
    const auto program = envelope->GetObjectField(TEXT("program"));
    program->RemoveField(TEXT("rendererBindingsVersion"));
    program->RemoveField(TEXT("rendererBindings"));
    program->GetObjectField(TEXT("metadata"))->SetBoolField(TEXT("hasSpawnRate"), true);
    program->GetObjectField(TEXT("metadata"))->SetNumberField(TEXT("spawnRate"), 10);
    const auto goodJson = ribbonTestJson(envelope);
    const auto bytes = ribbonDiagnosticTestPackage(envelope);
    const auto manifest = ribbonTestJson(ribbonDiagnosticTestManifest(envelope, bytes));
    const auto asset = NewObject<ULibraGpuEffectAsset>();
    if (!TestTrue(TEXT("Material-free diagnostic has its own v8 reader"),
        asset->ImportRibbonDiagnosticPackage(bytes, manifest, project, system, error)))
    {
        AddError(error);
        return false;
    }
    const auto digest = asset->GetPrivateRibbonDeliverySha256();
    TestEqual(TEXT("SHA covers the WHOLE binary container"), digest, hashRibbonBytes(bytes));
    TestTrue(TEXT("Diagnostic marker is preserved"), asset->IsRibbonDiagnostic());
    TestFalse(TEXT("Diagnostic has no invented material identity"), asset->GetPrivateRibbonDelivery()->MaterialResourceId.IsValid());
    TestFalse(TEXT("Diagnostic does not enter ordinary GPU playback"), asset->ValidateProgram(error));
    TestFalse(TEXT("Legacy LFGD reader rejects LFGD-PIE JSON"),
        asset->ImportPrivateRibbonDelivery(goodJson, project, system, error));
    auto ordinary = liberafx::SpawnablePackage{};
    TestTrue(TEXT("Ordinary/CPU spawnable package reader rejects GPU diagnostic v8"),
        liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), ordinary) != liberafx::Result::Ok);
    auto cpuDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    const auto expectedCpuProject = std::array<std::uint8_t, 16>{0x11};
    TestTrue(TEXT("Dedicated CPU diagnostic reader rejects v8 at its version boundary"),
        liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) ==
            liberafx::Result::UnsupportedBinary);
    TestTrue(TEXT("CPU material reader also rejects v8 at its version boundary"),
        liberafx::topology::internal::loadCpuRibbonPrivatePackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", expectedCpuProject.data(), ordinary, cpuDescriptor) ==
            liberafx::Result::UnsupportedBinary);
    auto renamedLegacy = TArray<uint8>{};
    const auto legacyUtf8 = FTCHARToUTF8(*legacyText, legacyText.Len());
    renamedLegacy.Append(reinterpret_cast<const uint8*>(legacyUtf8.Get()), legacyUtf8.Length());
    TestFalse(TEXT("Renamed LFGD is not a GPU diagnostic .lfxp"),
        asset->ImportRibbonDiagnosticPackage(renamedLegacy, manifest, project, system, error));
    const auto snapshot = asset->CreatePrivateRibbonSnapshot(GetTransientPackage(), project, system, error);
    TestTrue(TEXT("Snapshot re-decodes complete diagnostic bytes and companion"),
        snapshot && snapshot->IsRibbonDiagnostic() && snapshot->GetPrivateRibbonDeliverySha256() == digest);
    for (auto index = 0; index < 24; ++index)
    {
        auto candidate = TSharedPtr<FJsonObject>{};
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(goodJson), candidate);
        const auto data = candidate->GetObjectField(TEXT("descriptor"));
        const auto payload = candidate->GetObjectField(TEXT("program"));
        switch (index)
        {
        case 8: candidate->SetStringField(TEXT("format"), TEXT("LFGD")); break;
        case 9: data->SetStringField(TEXT("materialResourceId"), renderer.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 10: payload->SetNumberField(TEXT("rendererBindingsVersion"), 4); break;
        case 11: payload->GetObjectField(TEXT("metadata"))->SetBoolField(TEXT("hasSpawnRate"), false); break;
        case 12: payload->GetObjectField(TEXT("metadata"))->SetBoolField(TEXT("dynamicSpawnRate"), true); break;
        case 13: candidate->SetBoolField(TEXT("approved"), true); break;
        case 14: data->SetNumberField(TEXT("capacity"), 1000001); break;
        case 15: data->SetStringField(TEXT("rendererId"), project.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        case 16: payload->GetObjectField(TEXT("resourceAssetPaths"))->SetStringField(TEXT("unexpected"), TEXT("/Game/Bad.Bad")); break;
        case 22: payload->GetObjectField(TEXT("metadata"))->SetNumberField(TEXT("capacity"), 65); break;
        }
        auto mutated = ribbonDiagnosticTestPackage(candidate);
        switch (index)
        {
        case 0: mutated[4] = 7; break;
        case 1: mutated[6] = 20; break;
        case 2: mutated[16] = 2; break;
        case 3: mutated[20] = 1; break;
        case 4: mutated[8] ^= 1; break;
        case 5: mutated[24] ^= 1; break;
        case 6: mutated.Add(0); break;
        case 7: mutated.RemoveAt(mutated.Num() - 1); break;
        case 17: mutated[28] = 0; break;
        case 23: mutated.SetNumZeroed(ULibraGpuEffectAsset::MaximumBundleBytes + 1); break;
        }
        const auto sidecar = ribbonDiagnosticTestManifest(candidate, mutated);
        switch (index)
        {
        case 18: sidecar->SetArrayField(TEXT("resources"), {}); break;
        case 19: sidecar->SetStringField(TEXT("packageSha256"), FString::ChrN(64, '0')); break;
        case 20: sidecar->SetStringField(TEXT("diagnosticContract"), TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1")); break;
        case 21: sidecar->GetObjectField(TEXT("project"))->SetStringField(TEXT("projectId"), system.ToString(EGuidFormats::DigitsWithHyphensLower)); break;
        }
        TestFalse(FString::Printf(TEXT("Diagnostic mutation %d rejects without fallback"), index),
            asset->ImportRibbonDiagnosticPackage(mutated, ribbonTestJson(sidecar), project, system, error));
        TestFalse(TEXT("Diagnostic rejection explains failure"), error.IsEmpty());
        TestEqual(TEXT("Rejected diagnostic preserves old accepted bytes"), asset->GetPrivateRibbonDeliverySha256(), digest);
    }
    return true; // Synthetic structure only: no shader, GPU, PIE or real-writer proof.
}
#endif
