#if WITH_DEV_AUTOMATION_TESTS

#include "LibraCpuRibbonImport.h"
#include "LibraRibbonProjectAuthority.h"
#include "LibraSpawnableAsset.h"
#include "LibraSpawnableFactory.h"
#include "LibraCpuRibbonPreviewFactory.h"
#include "LibraCpuRibbonComponentDetails.h"
#include "LibraCpuRibbonMaterialDetails.h"
#include "LibraCpuRibbonOwnerApproval.h"
#include "LibraCpuRibbonProjectDetails.h"
#include "LibraEffectComponent.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"

namespace
{
auto CpuRibbonSectionOffset(const TArray<uint8>& bytes) -> int64
{
    if (bytes.Num() < 32)
    {
        return -1;
    }
    const auto baseSize = static_cast<uint32>(bytes[24]) |
        (static_cast<uint32>(bytes[25]) << 8) | (static_cast<uint32>(bytes[26]) << 16) |
        (static_cast<uint32>(bytes[27]) << 24);
    const auto offset = static_cast<int64>(32) + baseSize;
    return offset + 16 <= bytes.Num() && FMemory::Memcmp(bytes.GetData() + offset, "LFRD", 4) == 0
        ? offset : -1;
}

void PutCpuRibbonLe(TArray<uint8>& bytes, int64 offset, uint64 value, int32 size)
{
    for (auto index = 0; index < size; ++index)
    {
        bytes[offset + index] = static_cast<uint8>(value >> (index * 8));
    }
}

auto MakeCpuRibbonProfileFixture(const TArray<uint8>& original, bool preview) -> TArray<uint8>
{
    auto bytes = original;
    const auto offset = CpuRibbonSectionOffset(bytes);
    if (offset < 0 || bytes.Num() < offset + 92)
    {
        return {};
    }
    bytes[offset + 4] = preview ? 7 : 6;
    auto width = 2.0;
    auto widthBits = uint64{};
    FMemory::Memcpy(&widthBits, &width, sizeof(width));
    PutCpuRibbonLe(bytes, offset + 84, widthBits, 8);
    const auto appendU32 = [&](uint32 value) {
        for (auto index = 0; index < 4; ++index)
        {
            bytes.Add(static_cast<uint8>(value >> (8 * index)));
        }
    };
    const auto appendDouble = [&](double value) {
        auto bits = uint64{};
        FMemory::Memcpy(&bits, &value, sizeof(value));
        for (auto index = 0; index < 8; ++index)
        {
            bytes.Add(static_cast<uint8>(bits >> (8 * index)));
        }
    };
    appendU32(2);
    for (auto index = 0; index < 2; ++index)
    {
        appendDouble(static_cast<double>(index));
        appendDouble(index == 0 ? 2.0 : 1.0);
        appendDouble(0);
        appendDouble(0);
        appendDouble(1.0 / 3.0);
        appendDouble(1.0 / 3.0);
        appendU32(1);
    }
    PutCpuRibbonLe(bytes, offset - 4, static_cast<uint64>(bytes.Num() - offset), 4);
    PutCpuRibbonLe(bytes, 8, bytes.Num(), 8);
    return bytes;
}

auto MakeCpuRibbonWaveFixture(const TArray<uint8>& profileBytes, bool preview) -> TArray<uint8>
{
    auto bytes = profileBytes;
    const auto offset = CpuRibbonSectionOffset(bytes);
    if (offset < 0)
    {
        return {};
    }
    bytes[offset + 4] = preview ? 9 : 8;
    for (auto value : {0.5, 1.0, -2.0, 0.25})
    {
        auto bits = uint64{};
        FMemory::Memcpy(&bits, &value, sizeof(value));
        for (auto index = 0; index < 8; ++index)
        {
            bytes.Add(static_cast<uint8>(bits >> (index * 8)));
        }
    }
    PutCpuRibbonLe(bytes, offset - 4, static_cast<uint64>(bytes.Num() - offset), 4);
    PutCpuRibbonLe(bytes, 8, bytes.Num(), 8);
    return bytes;
}

auto MakeCpuTrailFixture(const TArray<uint8>& original, bool preview, uint32 flags) -> TArray<uint8>
{
    auto bytes = original;
    const auto offset = CpuRibbonSectionOffset(bytes);
    if (offset < 0)
    {
        return {};
    }
    PutCpuRibbonLe(bytes, offset + 4, preview ? 11 : 10, 2);
    PutCpuRibbonLe(bytes, offset + 8, 2, 4);
    PutCpuRibbonLe(bytes, offset + 12, flags, 4);
    for (auto value : {uint32{4}, uint32{8}})
    {
        for (auto index = 0; index < 4; ++index)
        {
            bytes.Add(static_cast<uint8>(value >> (index * 8)));
        }
    }
    auto distance = 0.1;
    auto bits = uint64{};
    FMemory::Memcpy(&bits, &distance, sizeof(distance));
    for (auto index = 0; index < 8; ++index)
    {
        bytes.Add(static_cast<uint8>(bits >> (index * 8)));
    }
    PutCpuRibbonLe(bytes, offset - 4, static_cast<uint64>(bytes.Num() - offset), 4);
    PutCpuRibbonLe(bytes, 8, bytes.Num(), 8);
    return bytes;
}

// Reuses only the validated synthetic package and IDs; this fixture does not
// resolve an engine material or authorize either adapter.
auto MakeCpuEngineFixture(const TArray<uint8>& original, bool unity, bool trail, uint32 flags,
    const char* contractOverride = nullptr, const char* bindingOverride = nullptr) -> TArray<uint8>
{
    auto bytes = original;
    const auto offset = CpuRibbonSectionOffset(bytes);
    if (offset < 0 || bytes.Num() < offset + 92)
    {
        return {};
    }
    bytes.SetNum(static_cast<int32>(offset + 92));
    PutCpuRibbonLe(bytes, offset + 4, trail ? 13 : 12, 2);
    PutCpuRibbonLe(bytes, offset + 8, trail ? 2 : 1, 4);
    PutCpuRibbonLe(bytes, offset + 12, flags, 4);
    PutCpuRibbonLe(bytes, offset + 80, 1, 4);
    const auto appendU32 = [&](uint32 value) {
        for (auto index = 0; index < 4; ++index)
        {
            bytes.Add(static_cast<uint8>(value >> (index * 8)));
        }
    };
    const auto appendDouble = [&](double value) {
        auto bits = uint64{};
        FMemory::Memcpy(&bits, &value, sizeof(value));
        for (auto index = 0; index < 8; ++index)
        {
            bytes.Add(static_cast<uint8>(bits >> (index * 8)));
        }
    };
    const auto appendString = [&](const char* value) {
        const auto length = static_cast<uint32>(FCStringAnsi::Strlen(value));
        appendU32(length);
        bytes.Append(reinterpret_cast<const uint8*>(value), static_cast<int32>(length));
    };
    appendString(unity ? "Unity" : "Godot");
    appendString(bindingOverride ? bindingOverride :
        unity ? "unity.asset-guid-local-id.v1" : "godot.res-path.v1");
    appendString(unity ? "00000000-0000-0000-0000-000000000001:1" : "res://fixture.tres");
    appendString(contractOverride ? contractOverride :
        unity ? "unity.cpu-unlit-translucent-rgba-uv0-v1" : "godot.cpu-unlit-translucent-rgba-uv0-v1");
    if (flags & 2)
    {
        appendU32(1);
        for (auto value : {0.0, 1.0, 0.0, 0.0, 1.0 / 3.0, 1.0 / 3.0})
        {
            appendDouble(value);
        }
        appendU32(1);
    }
    if (flags & 4)
    {
        for (auto value : {0.5, 1.0, -2.0, 0.25})
        {
            appendDouble(value);
        }
    }
    if (trail)
    {
        appendU32(4);
        appendU32(8);
        appendDouble(0.1);
    }
    PutCpuRibbonLe(bytes, offset - 4, static_cast<uint64>(bytes.Num() - offset), 4);
    PutCpuRibbonLe(bytes, 8, bytes.Num(), 8);
    return bytes;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonComponentGuidanceTest,
    "Libra.Editor.Private.CpuRibbonComponentGuidance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonComponentGuidanceTest::RunTest(const FString&)
{
    TestFalse(TEXT("Material guidance is hidden without a component"),
        LibraCpuRibbonComponentUI::HasAuthoredMaterial(nullptr));
    auto* component = NewObject<ULibraEffectComponent>(GetTransientPackage());
    TestFalse(TEXT("Material guidance is hidden without a package"),
        LibraCpuRibbonComponentUI::HasAuthoredMaterial(component));
    component->Package = NewObject<ULibraSpawnableAsset>(GetTransientPackage());
    TestFalse(TEXT("An ordinary package does not show Ribbon material guidance"),
        LibraCpuRibbonComponentUI::HasAuthoredMaterial(component));
    auto* found = static_cast<ULibraRibbonProjectAuthority*>(nullptr);
    auto error = FString{};
    TestFalse(TEXT("An ordinary package cannot select a Ribbon authority"),
        LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*component->Package.Get(), FGuid::NewGuid(), {}, found, error));
    TestNull(TEXT("Rejected selection does not assign an authority"), found);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonPrivateImportTest,
    "Libra.Editor.Private.CpuRibbonImportFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonPrivateImportTest::RunTest(const FString&)
{
    auto file = FString{};
    auto authorityPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonFixtureFile="), file) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonProjectAuthority="), authorityPath))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated private package pair and project authority."));
        return true;
    }
    auto bytes = TArray<uint8>{};
    auto* project = LoadObject<ULibraRibbonProjectAuthority>(nullptr, *authorityPath);
    if (!TestNotNull(TEXT("Independent project authority"), project) ||
        !TestTrue(TEXT("Private writer output is readable"), FFileHelper::LoadFileToArray(bytes, *file)) ||
        bytes.Num() < 24)
    {
        return false;
    }
    auto delivery = FLibraCpuRibbonImport{};
    auto error = FString{};
    if (!TestTrue(TEXT("Companion and independent material approval validate"),
        FLibraCpuRibbonImport::Inspect(file, bytes, delivery, error)))
    {
        AddError(error);
        return false;
    }
    auto altered = bytes;
    altered.Last() ^= 1;
    auto rejected = FLibraCpuRibbonImport{};
    TestFalse(TEXT("Companion rejects a modified package"),
        FLibraCpuRibbonImport::Inspect(file, altered, rejected, error));
    TestFalse(TEXT("Diagnostic importer rejects the ordinary private package"),
        FLibraCpuRibbonImport::InspectColorPreview(file, bytes, rejected, error));
    uint8 projectBytes[16]{};
    const uint32 projectWords[] = {delivery.ProjectId.A, delivery.ProjectId.B, delivery.ProjectId.C, delivery.ProjectId.D};
    for (auto index = 0; index < 4; ++index)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            projectBytes[index * 4 + byte] = static_cast<uint8>(projectWords[index] >> (24 - byte * 8));
        }
    }
    for (auto unity : {false, true})
    {
        const auto engine = unity ? "Unity" : "Godot";
        const auto binding = unity ? "unity.asset-guid-local-id.v1" : "godot.res-path.v1";
        const auto otherEngine = unity ? "Godot" : "Unity";
        const auto otherBinding = unity ? "godot.res-path.v1" : "unity.asset-guid-local-id.v1";
        for (auto trail : {false, true})
        {
            for (auto flags : {uint32{0}, uint32{1}, uint32{2}, uint32{3}, uint32{6}, uint32{7}})
            {
                auto fixture = MakeCpuEngineFixture(bytes, unity, trail, flags);
                auto package = liberafx::SpawnablePackage{};
                auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
                const auto load = [&](const char* selectedEngine, const char* selectedBinding) {
                    return liberafx::topology::internal::loadCpuRibbonEngineMaterialPackage(
                        fixture.GetData(), fixture.Num(), selectedEngine, selectedBinding,
                        projectBytes, package, descriptor);
                };
                TestTrue(TEXT("Private engine descriptor accepted"),
                    load(engine, binding) == liberafx::Result::Ok);
                TestTrue(TEXT("Policy, mode, profile and wave retained"),
                    descriptor.trailEnabled == trail &&
                    (descriptor.mode == liberafx::topology::RibbonMode::Cross) == ((flags & 1) != 0) &&
                    descriptor.profileKeys.empty() == ((flags & 2) == 0) &&
                    descriptor.waveEnabled == ((flags & 4) != 0));
                TestTrue(TEXT("Other engine cannot consume descriptor"),
                    load(otherEngine, otherBinding) != liberafx::Result::Ok);
                TestTrue(TEXT("Unreal reader cannot consume engine descriptor"),
                    liberafx::topology::internal::loadCpuRibbonPrivatePackage(fixture.GetData(),
                        fixture.Num(), engine, binding, projectBytes, package, descriptor) != liberafx::Result::Ok);
                TestTrue(TEXT("Normal package reader cannot consume engine descriptor"),
                    liberafx::loadSpawnablePackage(fixture.GetData(), fixture.Num(), package) != liberafx::Result::Ok);
                auto badProject = std::array<uint8, 16>{};
                FMemory::Memcpy(badProject.data(), projectBytes, 16);
                badProject[0] ^= 1;
                TestTrue(TEXT("Wrong project rejected"),
                    liberafx::topology::internal::loadCpuRibbonEngineMaterialPackage(
                        fixture.GetData(), fixture.Num(), engine, binding, badProject.data(),
                        package, descriptor) != liberafx::Result::Ok);
                PutCpuRibbonLe(fixture, CpuRibbonSectionOffset(fixture) + 12, flags | 8, 4);
                TestTrue(TEXT("Unknown flags rejected"), load(engine, binding) != liberafx::Result::Ok);
                fixture = MakeCpuEngineFixture(bytes, unity, trail, 4);
                TestTrue(TEXT("Wave without profile rejected"), load(engine, binding) != liberafx::Result::Ok);
            }
            auto fixture = MakeCpuEngineFixture(bytes, unity, trail, 0,
                unity ? "godot.cpu-unlit-translucent-rgba-uv0-v1" :
                    "unity.cpu-unlit-translucent-rgba-uv0-v1");
            auto package = liberafx::SpawnablePackage{};
            auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
            const auto isRejected = [&]() {
                return liberafx::topology::internal::loadCpuRibbonEngineMaterialPackage(
                    fixture.GetData(), fixture.Num(), engine, binding, projectBytes, package, descriptor)
                    != liberafx::Result::Ok;
            };
            TestTrue(TEXT("Wrong engine material contract rejected"), isRejected());
            fixture = MakeCpuEngineFixture(bytes, unity, trail, 0, nullptr, otherBinding);
            TestTrue(TEXT("Wrong engine binding format rejected"), isRejected());
            fixture = MakeCpuEngineFixture(bytes, unity, trail, 0);
            PutCpuRibbonLe(fixture, CpuRibbonSectionOffset(fixture) + 8, trail ? 1 : 2, 4);
            TestTrue(TEXT("Wrong policy rejected"), isRejected());
            fixture = MakeCpuEngineFixture(bytes, unity, trail, 0);
            PutCpuRibbonLe(fixture, CpuRibbonSectionOffset(fixture) + 80, 2, 4);
            TestTrue(TEXT("Non-one relation rejected"), isRejected());
            fixture = MakeCpuEngineFixture(bytes, unity, trail, 0);
            fixture.Add(0);
            PutCpuRibbonLe(fixture, CpuRibbonSectionOffset(fixture) - 4,
                fixture.Num() - CpuRibbonSectionOffset(fixture), 4);
            PutCpuRibbonLe(fixture, 8, fixture.Num(), 8);
            TestTrue(TEXT("Trailing data rejected"), isRejected());
            if (trail)
            {
                fixture = MakeCpuEngineFixture(bytes, unity, true, 0);
                PutCpuRibbonLe(fixture, fixture.Num() - 12, 1, 4);
                TestTrue(TEXT("Trail point capacity rejected"), isRejected());
            }
        }
    }
    auto previewPackage = liberafx::SpawnablePackage{};
    auto previewDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    TestTrue(TEXT("Diagnostic native reader rejects ordinary private schema"),
        liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, previewPackage, previewDescriptor) != liberafx::Result::Ok);
    auto* factory = NewObject<ULibraSpawnableFactory>();
    TestTrue(TEXT("Actual factory accepts the verified pair"), factory->FactoryCanImport(file));
    auto cancelled = false;
    auto* object = factory->FactoryCreateFile(ULibraSpawnableAsset::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), ULibraSpawnableAsset::StaticClass()), RF_Transient,
        file, nullptr, nullptr, cancelled);
    auto* asset = Cast<ULibraSpawnableAsset>(object);
    if (!TestNotNull(TEXT("Factory creates an imported transient package"), asset))
    {
        return false;
    }
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    TestTrue(TEXT("Imported snapshot reloads"), asset->LoadPrivateCpuRibbon(package, descriptor, material, error));
    TestTrue(TEXT("Separately supplied project authority accepts snapshot"),
        asset->IsPrivateRibbonAuthorizedBy(project, error));
    auto* materialComponent = NewObject<ULibraEffectComponent>(GetTransientPackage());
    materialComponent->Package = asset;
    TestEqual(TEXT("Material guidance matches the imported direct contract"),
        LibraCpuRibbonComponentUI::HasAuthoredMaterial(materialComponent),
        delivery.Contract == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1);
    if (delivery.Contract == ELibraRibbonMaterialContract::CpuDirectUnlitTranslucentVertexRgbaUv0V1)
    {
        // Build transient owner records only; never edit the supplied project.
        auto* matchingProject = NewObject<ULibraRibbonProjectAuthority>(GetTransientPackage());
        matchingProject->ProjectId = delivery.ProjectId;
        matchingProject->Materials.Add(delivery.Authority);
        auto approval = FLibraCpuRibbonArtifactApproval{};
        approval.Source = asset;
        approval.SystemId = delivery.SystemId;
        approval.RendererId = delivery.RendererId;
        approval.MaterialResourceId = delivery.ResourceId;
        approval.ApprovedSha256 = asset->GetPrivateRibbonSha256();
        matchingProject->CpuDirectArtifacts.Add(approval);
        matchingProject->bCpuDirectImmutableCookedHostApproved = true;
        auto projects = TArray<ULibraRibbonProjectAuthority*>{matchingProject};
        auto* found = static_cast<ULibraRibbonProjectAuthority*>(nullptr);
        TestTrue(TEXT("Unique existing material, artifact and host approval can be selected"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        TestTrue(TEXT("Selection returns the existing authority"), found == matchingProject);
        TestEqual(TEXT("Selection does not add approvals"), matchingProject->CpuDirectArtifacts.Num(), 1);
        matchingProject->Materials.Reset();
        TestFalse(TEXT("Missing material approval is not selected"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        matchingProject->Materials.Add(delivery.Authority);
        matchingProject->bCpuDirectImmutableCookedHostApproved = false;
        TestFalse(TEXT("Selection never approves the cooked host"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        TestNull(TEXT("Missing host approval yields no project"), found);
        matchingProject->bCpuDirectImmutableCookedHostApproved = true;
        matchingProject->CpuDirectArtifacts[0].ApprovedSha256 = FString::ChrN(64, TEXT('0'));
        TestFalse(TEXT("Changed artifact is not selected"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        matchingProject->CpuDirectArtifacts[0] = approval;
        matchingProject->CpuDirectArtifacts[0].RendererId = FGuid::NewGuid();
        TestFalse(TEXT("Changed renderer identity is not selected"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        matchingProject->CpuDirectArtifacts[0] = approval;
        TestFalse(TEXT("A different ready project is not selected"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, FGuid::NewGuid(), projects, found, error));
        auto* duplicate = DuplicateObject<ULibraRibbonProjectAuthority>(matchingProject, GetTransientPackage());
        projects.Add(duplicate);
        TestFalse(TEXT("Ambiguous existing approvals require manual selection"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        TestNull(TEXT("Ambiguous selection yields no project"), found);
        projects[1] = nullptr;
        TestFalse(TEXT("An unloadable authority prevents a uniqueness claim"),
            LibraCpuRibbonComponentUI::FindUniqueApprovedProject(*asset, delivery.ProjectId, projects, found, error));
        if (descriptor.schemaVersion == 2 && !descriptor.sharedSprite)
        {
            // GetPackageResourceKeys for LFRD 16: an approved shared asset lists
            // only its white Sprite's material identity; Ribbon-only and rejected
            // assets never gain Sprite keys. Transient assets only.
            const auto isSpriteKey = [](const FLibraPackageResourceOverride& key) {
                return key.Identity.StartsWith(TEXT("builtin:cpu-particle-"), ESearchCase::CaseSensitive);
            };
            auto ribbonKeys = TArray<FLibraPackageResourceOverride>{};
            auto ribbonError = FString{};
            const auto ribbonRead = asset->GetPackageResourceKeys(ribbonKeys, ribbonError);
            TestFalse(TEXT("Ribbon-only asset exposes no shared Sprite material key"),
                ribbonRead && ribbonKeys.ContainsByPredicate(isSpriteKey));
            const auto sectionOffset = CpuRibbonSectionOffset(bytes);
            const auto spriteId = FGuid::NewGuid();
            const auto guidBytes = [](const FGuid& id, uint8* output) {
                const uint32 words[] = {id.A, id.B, id.C, id.D};
                for (auto index = 0; index < 4; ++index)
                {
                    for (auto byte = 0; byte < 4; ++byte)
                    {
                        output[index * 4 + byte] = static_cast<uint8>(words[index] >> (24 - byte * 8));
                    }
                }
            };
            const auto makeScene = [&](const FGuid& rendererId, const TCHAR* texture, const TCHAR* blend) {
                return FString::Printf(TEXT("{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[],")
                    TEXT("\"cpuParticleVersion\":7,\"cpuParticles\":[{\"nodeId\":\"%s\",\"rendererId\":\"%s\",")
                    TEXT("\"assetPath\":\"%s\",\"blendMode\":\"%s\",\"drawScale\":1,\"billboard\":true,")
                    TEXT("\"drawMatrixRowNodeIds\":null,\"spriteAnimation\":null}]}"),
                    *delivery.SystemId.ToString(EGuidFormats::DigitsWithHyphens),
                    *rendererId.ToString(EGuidFormats::DigitsWithHyphens), texture, blend);
            };
            const auto makeShared = [&](const FGuid& rendererId, const FString& scene) {
                auto shared = bytes;
                PutCpuRibbonLe(shared, sectionOffset + 4, 16, 2);
                PutCpuRibbonLe(shared, sectionOffset + 12, 0, 4);
                uint8 sprite[16]{};
                guidBytes(rendererId, sprite);
                shared.Append(sprite, 16);
                const auto utf8 = FTCHARToUTF8(*scene, scene.Len());
                const auto length = static_cast<uint32>(utf8.Length());
                for (auto index = 0; index < 4; ++index)
                {
                    shared.Add(static_cast<uint8>(length >> (index * 8)));
                }
                shared.Append(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length());
                PutCpuRibbonLe(shared, sectionOffset - 4, static_cast<uint64>(shared.Num() - sectionOffset), 4);
                PutCpuRibbonLe(shared, 8, shared.Num(), 8);
                return shared;
            };
            const auto importShared = [&](const TArray<uint8>& shared, ULibraSpawnableAsset*& target) {
                auto digest = FString{};
                target = NewObject<ULibraSpawnableAsset>(GetTransientPackage());
                return ULibraSpawnableAsset::TryComputePrivateRibbonSha256(shared, digest) &&
                    target->SetPrivateCpuRibbon(shared, delivery.ProjectId, digest, delivery.Contract,
                        *delivery.Authority, error);
            };
            auto digestProbe = FString{};
            if (sectionOffset < 0 || !ULibraSpawnableAsset::TryComputePrivateRibbonSha256(bytes, digestProbe))
            {
                AddWarning(TEXT("SKIPPED shared Sprite resource keys: no LFRD section or digest provider."));
            }
            else
            {
                for (const auto additive : {false, true})
                {
                    auto* shared = static_cast<ULibraSpawnableAsset*>(nullptr);
                    if (!TestTrue(TEXT("Approved LFRD 16 shared asset imports"),
                        importShared(makeShared(spriteId, makeScene(spriteId, TEXT("builtin:white"),
                            additive ? TEXT("Additive") : TEXT("Alpha"))), shared)))
                    {
                        AddError(error);
                        continue;
                    }
                    const auto expected = FString(additive
                        ? TEXT("builtin:cpu-particle-additive") : TEXT("builtin:cpu-particle-alpha"));
                    auto keys = TArray<FLibraPackageResourceOverride>{};
                    auto keyError = FString{};
                    TestTrue(TEXT("Shared asset resource keys are readable"), shared->GetPackageResourceKeys(keys, keyError));
                    TestTrue(TEXT("Shared asset lists exactly its Sprite material key"),
                        keys.Num() == 1 && keys[0].Kind == ELibraPackageResourceKind::Material &&
                        keys[0].Identity.Equals(expected, ESearchCase::CaseSensitive));
                    TestFalse(TEXT("The approved Ribbon material is not an overridable key"),
                        keys.ContainsByPredicate([&](const FLibraPackageResourceOverride& key) {
                            return key.Identity == delivery.Binding;
                        }));
                    auto* overrideMaterial = static_cast<UMaterialInterface*>(delivery.Authority->Material);
                    if (overrideMaterial && overrideMaterial->IsAsset())
                    {
                        TestTrue(TEXT("Listed Sprite material accepts an override"),
                            shared->SetResourceOverride(expected, ELibraPackageResourceKind::Material,
                                overrideMaterial, keyError));
                        TestTrue(TEXT("Repeated override replaces rather than duplicates"),
                            shared->SetResourceOverride(expected, ELibraPackageResourceKind::Material,
                                overrideMaterial, keyError) && shared->GetResourceOverrides().Num() == 1 &&
                            shared->HasUniqueResourceOverride(expected, ELibraPackageResourceKind::Material));
                        TestFalse(TEXT("Unlisted Sprite identity is rejected"),
                            shared->SetResourceOverride(additive ? TEXT("builtin:cpu-particle-alpha")
                                : TEXT("builtin:cpu-particle-additive"), ELibraPackageResourceKind::Material,
                                overrideMaterial, keyError));
                        TestTrue(TEXT("Clearing the override succeeds"),
                            shared->SetResourceOverride(expected, ELibraPackageResourceKind::Material,
                                nullptr, keyError) && shared->GetResourceOverrides().IsEmpty());
                    }
                    else
                    {
                        AddWarning(TEXT("SKIPPED Sprite override assignment: approved material is not a persistent asset."));
                    }
                }
                const auto expectRejected = [&](const TCHAR* label, const TArray<uint8>& shared) {
                    auto* rejectedAsset = static_cast<ULibraSpawnableAsset*>(nullptr);
                    TestFalse(label, importShared(shared, rejectedAsset));
                    auto keys = TArray<FLibraPackageResourceOverride>{};
                    auto keyError = FString{};
                    TestFalse(TEXT("Rejected shared asset exposes no Sprite material key"),
                        rejectedAsset->GetPackageResourceKeys(keys, keyError) && keys.ContainsByPredicate(isSpriteKey));
                };
                expectRejected(TEXT("Scene for another renderer is rejected"),
                    makeShared(spriteId, makeScene(FGuid::NewGuid(), TEXT("builtin:white"), TEXT("Alpha"))));
                expectRejected(TEXT("Non-white Sprite scene is rejected"),
                    makeShared(spriteId, makeScene(spriteId, TEXT("builtin:radial-glow"), TEXT("Alpha"))));
                expectRejected(TEXT("Sprite renderer equal to the Ribbon renderer is rejected"),
                    makeShared(delivery.RendererId, makeScene(delivery.RendererId, TEXT("builtin:white"), TEXT("Alpha"))));
                auto* stale = static_cast<ULibraSpawnableAsset*>(nullptr);
                if (TestTrue(TEXT("Shared asset imports before tampering"),
                    importShared(makeShared(spriteId, makeScene(spriteId, TEXT("builtin:white"), TEXT("Alpha"))), stale)))
                {
                    auto tampered = makeShared(spriteId, makeScene(spriteId, TEXT("builtin:white"), TEXT("Additive")));
                    auto digest = FString{};
                    TestFalse(TEXT("A digest from other bytes cannot replace the approved package"),
                        ULibraSpawnableAsset::TryComputePrivateRibbonSha256(bytes, digest) &&
                        stale->SetPrivateCpuRibbon(tampered, delivery.ProjectId, digest, delivery.Contract,
                            *delivery.Authority, error));
                    auto keys = TArray<FLibraPackageResourceOverride>{};
                    auto keyError = FString{};
                    TestTrue(TEXT("Failed replacement leaves no shared Sprite key exposed"),
                        !stale->GetPackageResourceKeys(keys, keyError) || !keys.ContainsByPredicate(isSpriteKey) ||
                        (keys.Num() == 1 && keys[0].Identity == TEXT("builtin:cpu-particle-alpha")));
                }
            }
        }
        TestTrue(TEXT("Direct material schema and mode agree"),
            (descriptor.schemaVersion == 2 && descriptor.mode == liberafx::topology::RibbonMode::Single) ||
            (descriptor.schemaVersion == 4 && descriptor.mode == liberafx::topology::RibbonMode::Cross) ||
            (descriptor.schemaVersion == 10 && descriptor.trailEnabled) ||
            ((descriptor.schemaVersion == 6 || descriptor.schemaVersion == 8) && !descriptor.profileKeys.empty()));
        if (descriptor.schemaVersion != 6 && descriptor.schemaVersion != 8 && descriptor.schemaVersion != 10)
        {
        const auto sectionOffset = CpuRibbonSectionOffset(bytes);
        if (TestTrue(TEXT("Material descriptor section is present"), sectionOffset >= 0))
        {
            auto candidateBytes = bytes;
            auto candidatePackage = liberafx::SpawnablePackage{};
            auto candidateDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
            for (auto cross : {false, true})
            {
                candidateBytes[sectionOffset + 4] = cross ? 4 : 2;
                candidateBytes[sectionOffset + 12] = cross ? 1 : 0;
                TestTrue(TEXT("Native material reader accepts exact mode schema"),
                    liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidateBytes.GetData(),
                        candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                        candidatePackage, candidateDescriptor) == liberafx::Result::Ok &&
                    candidateDescriptor.mode == (cross ? liberafx::topology::RibbonMode::Cross :
                        liberafx::topology::RibbonMode::Single));
                TestTrue(TEXT("Material schema is never a preview"),
                    liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(candidateBytes.GetData(),
                        candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                        previewPackage, previewDescriptor) != liberafx::Result::Ok);
                candidateBytes[sectionOffset + 12] = cross ? 0 : 1;
                TestTrue(TEXT("Mismatched mode flags rejected"),
                    liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidateBytes.GetData(),
                        candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                        candidatePackage, candidateDescriptor) != liberafx::Result::Ok);
                candidateBytes[sectionOffset + 12] = 2;
                TestTrue(TEXT("Unknown flag bits rejected"),
                    liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidateBytes.GetData(),
                        candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                        candidatePackage, candidateDescriptor) != liberafx::Result::Ok);
            }
        }
        auto trailBytes = MakeCpuTrailFixture(bytes, false, 1);
        auto trailPackage = liberafx::SpawnablePackage{};
        auto trailDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
        TestTrue(TEXT("Material Trail preserves explicit Cross and no profile"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(trailBytes.GetData(), trailBytes.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) == liberafx::Result::Ok &&
            trailDescriptor.trailEnabled && trailDescriptor.schemaVersion == 10 &&
            trailDescriptor.mode == liberafx::topology::RibbonMode::Cross &&
            trailDescriptor.profileKeys.empty() && !trailDescriptor.waveEnabled &&
            trailDescriptor.trailMaxParticles == 4 && trailDescriptor.trailMaxPoints == 8);
        TestTrue(TEXT("Material Trail is not a diagnostic"),
            liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(trailBytes.GetData(), trailBytes.Num(),
                "Unreal", "unreal.object-path", projectBytes, previewPackage, previewDescriptor) != liberafx::Result::Ok);
        auto badTrail = trailBytes;
        const auto trailOffset = CpuRibbonSectionOffset(badTrail);
        PutCpuRibbonLe(badTrail, trailOffset + 12, 4, 4);
        TestTrue(TEXT("Trail wave without profile is rejected"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        badTrail = trailBytes;
        PutCpuRibbonLe(badTrail, trailOffset + 8, 1, 4);
        TestTrue(TEXT("Trail never accepts Chain policy"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        badTrail = trailBytes;
        PutCpuRibbonLe(badTrail, badTrail.Num() - 16, 65, 4);
        TestTrue(TEXT("Trail particle capacity is bounded"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        badTrail = trailBytes;
        PutCpuRibbonLe(badTrail, badTrail.Num() - 8, 0x7ff8000000000000ull, 8);
        TestTrue(TEXT("Trail distance must be finite"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        badTrail = trailBytes;
        PutCpuRibbonLe(badTrail, trailOffset + 12, 8, 4);
        TestTrue(TEXT("Unknown Trail flags are rejected"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        badTrail = trailBytes;
        badTrail.Add(0);
        PutCpuRibbonLe(badTrail, trailOffset - 4, static_cast<uint64>(badTrail.Num() - trailOffset), 4);
        PutCpuRibbonLe(badTrail, 8, badTrail.Num(), 8);
        TestTrue(TEXT("Trail rejects trailing bytes"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(badTrail.GetData(), badTrail.Num(),
                "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) != liberafx::Result::Ok);
        auto profiledBytes = MakeCpuRibbonProfileFixture(bytes, false);
        auto profiledPackage = liberafx::SpawnablePackage{};
        auto profiledDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
        if (TestFalse(TEXT("Material profile fixture was constructed"), profiledBytes.IsEmpty()))
        {
            TestTrue(TEXT("Material reader carries profile and width"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(profiledBytes.GetData(),
                    profiledBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
                profiledDescriptor.schemaVersion == 6 && profiledDescriptor.widthScale == 2 &&
                profiledDescriptor.profileKeys.size() == 2 &&
                profiledDescriptor.profileKeys[0].value == 2 &&
                profiledDescriptor.profileKeys[1].distance == 1);
            for (auto cross : {false, true})
            {
                auto variant = profiledBytes;
                PutCpuRibbonLe(variant, CpuRibbonSectionOffset(variant) + 12, cross ? 1 : 0, 4);
                TestTrue(TEXT("Profile material preserves explicit Single/Cross mode"),
                    liberafx::topology::internal::loadCpuRibbonPrivatePackage(variant.GetData(), variant.Num(),
                        "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
                    profiledDescriptor.mode == (cross ? liberafx::topology::RibbonMode::Cross :
                        liberafx::topology::RibbonMode::Single));
            }
            TestTrue(TEXT("Profile material cannot enter diagnostic reader"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(profiledBytes.GetData(),
                    profiledBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    previewPackage, previewDescriptor) != liberafx::Result::Ok);
            const auto keyStart = profiledBytes.Num() - 108;
            auto invalid = profiledBytes;
            PutCpuRibbonLe(invalid, keyStart, 0, 4);
            TestTrue(TEXT("Empty profile is rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            PutCpuRibbonLe(invalid, keyStart, 33, 4);
            TestTrue(TEXT("Profile key limit is enforced before allocation"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, keyStart + 4 + 8, 0x7ff8000000000000ull, 8);
            TestTrue(TEXT("Non-finite profile key is rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, keyStart + 4 + 48, 3, 4);
            TestTrue(TEXT("Unknown interpolation is rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, keyStart + 4 + 52, 0, 8);
            TestTrue(TEXT("Duplicate distances are rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, CpuRibbonSectionOffset(invalid) + 84, 0x7ff8000000000000ull, 8);
            TestTrue(TEXT("Non-finite particle width multiplier is rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, CpuRibbonSectionOffset(invalid) + 12, 2, 4);
            TestTrue(TEXT("Unknown profile flags are rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            invalid = profiledBytes;
            PutCpuRibbonLe(invalid, CpuRibbonSectionOffset(invalid) + 4, 2, 2);
            PutCpuRibbonLe(invalid, CpuRibbonSectionOffset(invalid) + 12, 0, 4);
            TestTrue(TEXT("Legacy schema rejects trailing profile data"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(invalid.GetData(), invalid.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            auto waveBytes = MakeCpuRibbonWaveFixture(profiledBytes, false);
            auto trailWave = MakeCpuTrailFixture(waveBytes, false, 7);
            TestTrue(TEXT("Trail wave and profile are explicit"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(trailWave.GetData(), trailWave.Num(),
                    "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) == liberafx::Result::Ok &&
                trailDescriptor.trailEnabled && trailDescriptor.waveEnabled &&
                trailDescriptor.profileKeys.size() == 2);
            TestTrue(TEXT("Material wave is explicitly admitted with its parameters"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(waveBytes.GetData(), waveBytes.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
                profiledDescriptor.schemaVersion == 8 && profiledDescriptor.waveEnabled &&
                profiledDescriptor.wave.amplitude == .5 && profiledDescriptor.wave.distanceCycles == 1 &&
                profiledDescriptor.wave.cyclesPerSecond == -2 && profiledDescriptor.wave.phaseCycles == .25);
            TestTrue(TEXT("Wave material is never a diagnostic"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(waveBytes.GetData(), waveBytes.Num(),
                    "Unreal", "unreal.object-path", projectBytes, previewPackage, previewDescriptor) != liberafx::Result::Ok);
            auto badWave = waveBytes;
            PutCpuRibbonLe(badWave, badWave.Num() - 32, 0x7ff8000000000000ull, 8);
            TestTrue(TEXT("Non-finite wave amplitude is rejected"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(badWave.GetData(), badWave.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
            badWave = waveBytes;
            PutCpuRibbonLe(badWave, CpuRibbonSectionOffset(badWave) + 4, 6, 2);
            TestTrue(TEXT("Static profile schema cannot hide trailing wave fields"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(badWave.GetData(), badWave.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) != liberafx::Result::Ok);
        }
        }
        TestFalse(TEXT("Material delivery is not a PIE diagnostic"), asset->IsPrivateRibbonColorPreviewOnly());
        auto candidate = FLibraCpuRibbonImport{};
        TestTrue(TEXT("Direct candidate can be inspected without granting authority"),
            FLibraCpuRibbonImport::InspectDirectMaterialCandidate(file, bytes, candidate, error));
        TestNull(TEXT("Candidate inspection does not grant material authority"), candidate.Authority);
        auto* effectMapping = NewObject<ULibraRibbonMaterialAuthority>(GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
        auto fakeEntry = FLibraCpuRibbonImportEntry{};
        fakeEntry.SystemId = candidate.SystemId;
        fakeEntry.RendererId = candidate.RendererId;
        fakeEntry.ResourceId = candidate.ResourceId;
        fakeEntry.Binding = candidate.Binding;
        TestFalse(TEXT("Single delivery cannot be treated as an effect material entry"),
            LibraCpuRibbonMaterialSetup::PrepareEffectMapping(*effectMapping, file,
                candidate.ProjectId, candidate.Sha256, fakeEntry, error));
        TestTrue(TEXT("A rejected effect mapping leaves the empty authority unchanged"),
            !effectMapping->ProjectId.IsValid() && !effectMapping->MaterialResourceId.IsValid() &&
            !effectMapping->Material && effectMapping->Contract == ELibraRibbonMaterialContract::None);
        auto* mapping = NewObject<ULibraRibbonMaterialAuthority>(GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
        if (TestTrue(TEXT("Empty independent mapping can be prepared from the pair"),
            LibraCpuRibbonMaterialSetup::PrepareMapping(*mapping, file, error)))
        {
            TestEqual(TEXT("Prepared mapping does not approve any material contract"),
                mapping->Contract, ELibraRibbonMaterialContract::None);
            TestTrue(TEXT("Prepared mapping retains exact source material"), mapping->Material == material);
            TestFalse(TEXT("Existing mapping is not overwritten"),
                LibraCpuRibbonMaterialSetup::PrepareMapping(*mapping, file, error));
        }
        auto* ownerProject = NewObject<ULibraRibbonProjectAuthority>(GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
        TestTrue(TEXT("Empty authority can use the registered project identity"),
            LibraCpuRibbonOwnerApproval::InitializeEmptyProject(*ownerProject, error));
        TestEqual(TEXT("Initialized project matches the pair"), ownerProject->ProjectId, delivery.ProjectId);
        TestFalse(TEXT("Project initialization does not approve cooked host"),
            ownerProject->bCpuDirectImmutableCookedHostApproved);
        TestFalse(TEXT("Initialized authority cannot be overwritten"),
            LibraCpuRibbonOwnerApproval::InitializeEmptyProject(*ownerProject, error));
        TestFalse(TEXT("An incorrect independent digest cannot approve the artifact"),
            LibraCpuRibbonOwnerApproval::Register(*asset, *ownerProject, TEXT("not-a-verified-digest"), error));
        TestTrue(TEXT("Failed approval leaves materials unchanged"), ownerProject->Materials.IsEmpty());
        TestTrue(TEXT("Failed approval leaves artifact registry unchanged"), ownerProject->CpuDirectArtifacts.IsEmpty());
        ownerProject->Materials.Add(nullptr);
        TestFalse(TEXT("An invalid existing project registry is not silently repaired"),
            LibraCpuRibbonOwnerApproval::Register(*asset, *ownerProject, delivery.Sha256, error));
        TestEqual(TEXT("Rejected registry remains unchanged"), ownerProject->Materials.Num(), 1);
        ownerProject->Materials.Reset();
        // Fixture test only: the controlled fixture digest represents an already
        // independently verified external value, not approval from its manifest.
        if (TestTrue(TEXT("Explicit owner verification can register the exact source"),
            LibraCpuRibbonOwnerApproval::Register(*asset, *ownerProject, delivery.Sha256, error)))
        {
            TestEqual(TEXT("Existing material authority is registered once"), ownerProject->Materials.Num(), 1);
            TestEqual(TEXT("One source artifact is registered"), ownerProject->CpuDirectArtifacts.Num(), 1);
            TestFalse(TEXT("Registering the artifact never approves the cooked host"),
                ownerProject->bCpuDirectImmutableCookedHostApproved);
            TestTrue(TEXT("Repeated explicit registration updates instead of duplicating"),
                LibraCpuRibbonOwnerApproval::Register(*asset, *ownerProject, delivery.Sha256, error));
            TestEqual(TEXT("Repeated approval keeps one source"), ownerProject->CpuDirectArtifacts.Num(), 1);
        }
        auto* unrelatedProject = NewObject<ULibraRibbonProjectAuthority>();
        TestFalse(TEXT("Unrelated project authority cannot admit the material package"),
            asset->IsPrivateRibbonAuthorizedBy(unrelatedProject, error));
        const auto oldBytes = TArray<uint8>(asset->GetPackageBytes());
        const auto oldFilename = asset->AssetImportData->GetFirstFilename();
        const auto missing = FPaths::Combine(FPaths::ProjectSavedDir(),
            FString::Printf(TEXT("libra-missing-%s.lfxp"), *FGuid::NewGuid().ToString()));
        AddExpectedError(TEXT("Cannot reimport LIBERA FX package"), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("Missing selected CPU direct package fails managed reimport"),
            FReimportManager::Instance()->Reimport(asset, false, false, missing, factory));
        TestEqual(TEXT("Failed CPU direct reimport restores source path"),
            asset->AssetImportData->GetFirstFilename(), oldFilename);
        TestTrue(TEXT("Failed CPU direct reimport retains the original package bytes"),
            TArray<uint8>(asset->GetPackageBytes()) == oldBytes);
        const auto tempDir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("LibraCpuRibbonTests"),
            FGuid::NewGuid().ToString(EGuidFormats::Digits));
        if (!TestTrue(TEXT("Create isolated reimport directory"),
            IFileManager::Get().MakeDirectory(*tempDir, true)))
        {
            return false;
        }
        ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*tempDir, false, true); };
        auto* fileProject = NewObject<ULibraRibbonProjectAuthority>(GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
        fileProject->ProjectId = delivery.ProjectId;
        TestFalse(TEXT("The current imported path is not a separate trusted selection"),
            LibraCpuRibbonOwnerApproval::RegisterTrustedFile(*asset, *fileProject, file, error));
        const auto trustedPath = FPaths::Combine(tempDir, TEXT("trusted-copy.lfxp"));
        if (TestTrue(TEXT("Write a separately selected controlled fixture copy"),
            FFileHelper::SaveArrayToFile(bytes, *trustedPath)))
        {
            if (TestTrue(TEXT("Explicit owner-trusted matching bytes can register without UUID or SHA entry"),
                LibraCpuRibbonOwnerApproval::RegisterTrustedFile(*asset, *fileProject, trustedPath, error)))
            {
                TestFalse(TEXT("Trusted file registration does not approve the cooked host"),
                    fileProject->bCpuDirectImmutableCookedHostApproved);
                if (!TestEqual(TEXT("Trusted file creates one artifact record"), fileProject->CpuDirectArtifacts.Num(), 1))
                {
                    return false;
                }
                auto different = bytes;
                different.Last() ^= 1;
                if (TestTrue(TEXT("Write different controlled trusted candidate"),
                    FFileHelper::SaveArrayToFile(different, *trustedPath)))
                {
                    const auto beforeSha = fileProject->CpuDirectArtifacts[0].ApprovedSha256;
                    TestFalse(TEXT("Different trusted bytes are rejected"),
                        LibraCpuRibbonOwnerApproval::RegisterTrustedFile(*asset, *fileProject, trustedPath, error));
                    TestEqual(TEXT("Rejected trusted candidate retains prior owner approval"),
                        fileProject->CpuDirectArtifacts[0].ApprovedSha256, beforeSha);
                }
            }
        }
        const auto baseSize = static_cast<uint32>(bytes[24]) |
            (static_cast<uint32>(bytes[25]) << 8) | (static_cast<uint32>(bytes[26]) << 16) |
            (static_cast<uint32>(bytes[27]) << 24);
        if (!TestTrue(TEXT("Validated container includes its base package"),
            baseSize > 0 && static_cast<uint64>(baseSize) + 28 <= static_cast<uint64>(bytes.Num())))
        {
            return false;
        }
        auto base = TArray<uint8>{};
        base.Append(bytes.GetData() + 28, static_cast<int32>(baseSize));
        const auto basePath = FPaths::Combine(tempDir, TEXT("ordinary.lfxp"));
        if (TestTrue(TEXT("Write isolated ordinary base package"), FFileHelper::SaveArrayToFile(base, *basePath)))
        {
            AddExpectedError(TEXT("Cannot replace a CPU direct material asset"), EAutomationExpectedErrorFlags::Contains, 1);
            TestFalse(TEXT("CPU direct material asset cannot silently become an ordinary package"),
                FReimportManager::Instance()->Reimport(asset, false, false, basePath, factory));
            TestEqual(TEXT("Contract rejection restores the original path"),
                asset->AssetImportData->GetFirstFilename(), oldFilename);
            TestTrue(TEXT("Contract rejection preserves direct material bytes"),
                TArray<uint8>(asset->GetPackageBytes()) == oldBytes);
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonPreviewImportTest,
    "Libra.Editor.Private.CpuRibbonColorPreviewImportFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonPreviewImportTest::RunTest(const FString&)
{
    auto file = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuRibbonPreviewFixtureFile="), file))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated schema-3 diagnostic .lfxp pair for the ready Unreal project."));
        return true;
    }
    auto bytes = TArray<uint8>{};
    auto delivery = FLibraCpuRibbonImport{};
    auto error = FString{};
    if (!TestTrue(TEXT("Preview bytes readable"), FFileHelper::LoadFileToArray(bytes, *file)) ||
        !TestTrue(TEXT("Project and companion validate without material authority"),
            FLibraCpuRibbonImport::InspectColorPreview(file, bytes, delivery, error)))
    {
        AddError(error);
        return false;
    }
    auto altered = bytes;
    altered.Last() ^= 1;
    auto rejected = FLibraCpuRibbonImport{};
    TestFalse(TEXT("Changed bytes fail the companion digest"),
        FLibraCpuRibbonImport::InspectColorPreview(file, altered, rejected, error));
    auto* factory = NewObject<ULibraCpuRibbonPreviewFactory>();
    auto* normalFactory = NewObject<ULibraSpawnableFactory>();
    TestFalse(TEXT("Diagnostic factory cannot be auto-selected by ordinary import"), factory->FactoryCanImport(file));
    AddExpectedError(TEXT("CPU Ribbon color-only diagnostic"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("Ordinary factory rejects the diagnostic schema"), normalFactory->FactoryCanImport(file));
    TestFalse(TEXT("Ordinary import inspector rejects diagnostic manifest"),
        FLibraCpuRibbonImport::Inspect(file, bytes, rejected, error));
    TestFalse(TEXT("Unapproved material mapping helper rejects diagnostic schema"),
        FLibraCpuRibbonImport::InspectDirectMaterialCandidate(file, bytes, rejected, error));
    auto cancelled = false;
    auto* asset = Cast<ULibraSpawnableAsset>(factory->FactoryCreateFile(
        ULibraSpawnableAsset::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), ULibraSpawnableAsset::StaticClass()), RF_Transient,
        file, nullptr, nullptr, cancelled));
    if (!TestNotNull(TEXT("Preview factory creates asset"), asset))
    {
        return false;
    }
    TestFalse(TEXT("Controls reject a missing component"),
        LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(nullptr, error));
    auto* templateComponent = NewObject<ULibraEffectComponent>(GetTransientPackage());
    templateComponent->Package = asset;
    TestFalse(TEXT("Color-only diagnostic never shows authored-material guidance"),
        LibraCpuRibbonComponentUI::HasAuthoredMaterial(templateComponent));
    TestFalse(TEXT("Controls reject an unregistered component template"),
        LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(templateComponent, error));
    if (GEngine)
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr,
            true, ERHIFeatureLevel::Num, &init);
        if (TestNotNull(TEXT("Isolated PIE-type world"), world))
        {
            GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(world);
            ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
            auto* actor = world->SpawnActor<AActor>();
            if (TestNotNull(TEXT("Isolated actor"), actor))
            {
                auto* component = NewObject<ULibraEffectComponent>(actor);
                component->bAutoPlay = false;
                component->Package = asset;
                component->bExperimentalCpuRibbonColorPreview = true;
                auto* project = NewObject<ULibraRibbonProjectAuthority>(component);
                project->ProjectId = delivery.ProjectId;
                component->PrivateRibbonProjectAuthority = project;
                actor->AddInstanceComponent(component);
                component->RegisterComponent();
                TestTrue(TEXT("Registered diagnostic PIE component is an explicit control target"),
                    LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error));
                TestEqual(TEXT("Play without a real viewport fails closed"), component->Play(), ELibraRuntimeResult::NotReady);
                TestFalse(TEXT("Failed start is not playing"), component->bIsPlaying);
                TestEqual(TEXT("Failed start leaves no render scope"), component->GetRenderObjectCount(), 0);
                component->Stop();
                TestFalse(TEXT("Stop after failure remains stopped"), component->bIsPlaying);
                TestEqual(TEXT("Stop after failure records an OK result"), component->LastResult, ELibraRuntimeResult::Ok);
                component->Package = NewObject<ULibraSpawnableAsset>(GetTransientPackage());
                TestFalse(TEXT("Controls reject an ordinary asset"),
                    LibraCpuRibbonDiagnosticUI::CheckSelectedComponent(component, error));
            }
        }
    }
    TestTrue(TEXT("Preview-only marker persists on a duplicated asset"),
        DuplicateObject<ULibraSpawnableAsset>(asset, GetTransientPackage())->IsPrivateRibbonColorPreviewOnly());
    TestTrue(TEXT("Preview-only asset is editor-only"), asset->IsEditorOnly());
    TestTrue(TEXT("Normal validation cannot authorize preview asset"),
        asset->ValidatePackage() != ELibraRuntimeResult::Ok);
    auto package = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    TestFalse(TEXT("Preview asset cannot enter material playback"),
        asset->LoadPrivateCpuRibbon(package, descriptor, material, error));
    TestTrue(TEXT("Project-scoped color-only descriptor reloads"),
        asset->LoadPrivateCpuRibbonColorPreview(delivery.ProjectId, package, descriptor, error));
    uint8 projectBytes[16]{};
    const uint32 words[] = {delivery.ProjectId.A, delivery.ProjectId.B, delivery.ProjectId.C, delivery.ProjectId.D};
    for (auto index = 0; index < 4; ++index)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            projectBytes[index * 4 + byte] = static_cast<uint8>(words[index] >> (24 - byte * 8));
        }
    }
    auto ordinaryPackage = liberafx::SpawnablePackage{};
    auto ordinaryDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    TestTrue(TEXT("Normal native reader rejects genuine diagnostic schema"),
        liberafx::topology::internal::loadCpuRibbonPrivatePackage(bytes.GetData(), bytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, ordinaryPackage, ordinaryDescriptor) != liberafx::Result::Ok);
    if (descriptor.schemaVersion != 7 && descriptor.schemaVersion != 9 && descriptor.schemaVersion != 11)
    {
    const auto sectionOffset = CpuRibbonSectionOffset(bytes);
    if (TestTrue(TEXT("Diagnostic descriptor section is present"), sectionOffset >= 0))
    {
        auto candidateBytes = bytes;
        auto candidatePackage = liberafx::SpawnablePackage{};
        auto candidateDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
        for (auto cross : {false, true})
        {
            candidateBytes[sectionOffset + 4] = cross ? 5 : 3;
            candidateBytes[sectionOffset + 12] = cross ? 1 : 0;
            TestTrue(TEXT("Native preview reader accepts exact mode schema"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(candidateBytes.GetData(),
                    candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    candidatePackage, candidateDescriptor) == liberafx::Result::Ok &&
                candidateDescriptor.mode == (cross ? liberafx::topology::RibbonMode::Cross :
                    liberafx::topology::RibbonMode::Single));
            TestTrue(TEXT("Diagnostic schema never enters material reader"),
                liberafx::topology::internal::loadCpuRibbonPrivatePackage(candidateBytes.GetData(),
                    candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    ordinaryPackage, ordinaryDescriptor) != liberafx::Result::Ok);
            candidateBytes[sectionOffset + 12] = cross ? 0 : 1;
            TestTrue(TEXT("Preview rejects mismatched mode flags"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(candidateBytes.GetData(),
                    candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    candidatePackage, candidateDescriptor) != liberafx::Result::Ok);
            candidateBytes[sectionOffset + 12] = 2;
            TestTrue(TEXT("Preview rejects unknown flag bits"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(candidateBytes.GetData(),
                    candidateBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                    candidatePackage, candidateDescriptor) != liberafx::Result::Ok);
        }
    }
    auto trailBytes = MakeCpuTrailFixture(bytes, true, 0);
    auto trailPackage = liberafx::SpawnablePackage{};
    auto trailDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    TestTrue(TEXT("Diagnostic Trail preserves Single without profile"),
        liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(trailBytes.GetData(), trailBytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, trailPackage, trailDescriptor) == liberafx::Result::Ok &&
        trailDescriptor.trailEnabled && trailDescriptor.schemaVersion == 11 &&
        trailDescriptor.mode == liberafx::topology::RibbonMode::Single && trailDescriptor.profileKeys.empty());
    TestTrue(TEXT("Diagnostic Trail is not a material"),
        liberafx::topology::internal::loadCpuRibbonPrivatePackage(trailBytes.GetData(), trailBytes.Num(),
            "Unreal", "unreal.object-path", projectBytes, ordinaryPackage, ordinaryDescriptor) != liberafx::Result::Ok);
    auto profiledBytes = MakeCpuRibbonProfileFixture(bytes, true);
    auto profiledPackage = liberafx::SpawnablePackage{};
    auto profiledDescriptor = liberafx::topology::internal::CpuRibbonPackageDescriptor{};
    if (TestFalse(TEXT("Preview profile fixture was constructed"), profiledBytes.IsEmpty()))
    {
        TestTrue(TEXT("Diagnostic reader carries the profile and particle width multiplier"),
            liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(profiledBytes.GetData(),
                profiledBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
            profiledDescriptor.schemaVersion == 7 && profiledDescriptor.widthScale == 2 &&
            profiledDescriptor.profileKeys.size() == 2);
        for (auto cross : {false, true})
        {
            auto variant = profiledBytes;
            PutCpuRibbonLe(variant, CpuRibbonSectionOffset(variant) + 12, cross ? 1 : 0, 4);
            TestTrue(TEXT("Profile diagnostic preserves explicit Single/Cross mode"),
                liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(variant.GetData(), variant.Num(),
                    "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
                profiledDescriptor.mode == (cross ? liberafx::topology::RibbonMode::Cross :
                    liberafx::topology::RibbonMode::Single));
        }
        TestTrue(TEXT("Profile diagnostic cannot enter material reader"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(profiledBytes.GetData(),
                profiledBytes.Num(), "Unreal", "unreal.object-path", projectBytes,
                ordinaryPackage, ordinaryDescriptor) != liberafx::Result::Ok);
        auto waveBytes = MakeCpuRibbonWaveFixture(profiledBytes, true);
        TestTrue(TEXT("Diagnostic wave is explicitly admitted"),
            liberafx::topology::internal::loadCpuRibbonColorPreviewPackage(waveBytes.GetData(), waveBytes.Num(),
                "Unreal", "unreal.object-path", projectBytes, profiledPackage, profiledDescriptor) == liberafx::Result::Ok &&
            profiledDescriptor.schemaVersion == 9 && profiledDescriptor.waveEnabled);
        TestTrue(TEXT("Diagnostic wave cannot enter material playback"),
            liberafx::topology::internal::loadCpuRibbonPrivatePackage(waveBytes.GetData(), waveBytes.Num(),
                "Unreal", "unreal.object-path", projectBytes, ordinaryPackage, ordinaryDescriptor) != liberafx::Result::Ok);
    }
    }
    TestFalse(TEXT("A different project cannot load the preview"),
        asset->LoadPrivateCpuRibbonColorPreview(FGuid::NewGuid(), package, descriptor, error));
    auto paths = TArray<FString>{};
    TestTrue(TEXT("Preview reimport handler owns preview asset"), factory->CanReimport(asset, paths));
    paths.Reset();
    TestFalse(TEXT("Normal reimport handler rejects preview asset"), normalFactory->CanReimport(asset, paths));
    TestEqual(TEXT("Preview reimport preserves its mode"), factory->Reimport(asset), EReimportResult::Succeeded);
    TestTrue(TEXT("Reimport remains preview-only"), asset->IsPrivateRibbonColorPreviewOnly());
    TestTrue(TEXT("Ordinary bytes cannot replace preview asset"),
        asset->SetPackageBytes(bytes) != ELibraRuntimeResult::Ok);

    // Rewrite only a fresh isolated fixture directory, never the supplied pair.
    const auto tempDir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("LibraCpuRibbonTests"),
        FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!IFileManager::Get().MakeDirectory(*tempDir, true))
    {
        AddError(TEXT("Cannot create isolated diagnostic fixture directory."));
        return false;
    }
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*tempDir, false, true); };
    const auto copyPath = FPaths::Combine(tempDir, TEXT("fixture.lfxp"));
    const auto manifestPath = FPaths::ChangeExtension(copyPath, TEXT("lfxribbon.json"));
    auto manifest = FString{};
    if (!TestTrue(TEXT("Fixture companion readable"),
        FFileHelper::LoadFileToString(manifest, *FPaths::ChangeExtension(file, TEXT("lfxribbon.json")))))
    {
        return false;
    }
    const auto oldFilename = asset->AssetImportData->GetFirstFilename();
    const auto oldBytes = TArray<uint8>(asset->GetPackageBytes());
    AddExpectedError(TEXT("Cannot reimport color-only preview"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("Missing selected pair fails managed reimport"),
        FReimportManager::Instance()->Reimport(asset, false, false, copyPath, factory));
    TestEqual(TEXT("Failed update preserves the old source path"), asset->AssetImportData->GetFirstFilename(), oldFilename);
    TestTrue(TEXT("Failed update preserves the old package bytes"), TArray<uint8>(asset->GetPackageBytes()) == oldBytes);
    TestEqual(TEXT("A subsequent reimport uses the original source"), factory->Reimport(asset), EReimportResult::Succeeded);
    const auto wrongManifest = manifest.Replace(TEXT("unreal.cpu-pie-vertex-color-diagnostic-v1"),
        TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1"));
    if (TestTrue(TEXT("Modified companion written"), FFileHelper::SaveStringToFile(wrongManifest, *manifestPath,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
    {
        TestFalse(TEXT("Diagnostic payload cannot be paired with an ordinary material contract"),
            FLibraCpuRibbonImport::InspectColorPreview(copyPath, bytes, rejected, error));
    }
    if (TestTrue(TEXT("Isolated replacement package written"), FFileHelper::SaveArrayToFile(bytes, *copyPath)) &&
        TestTrue(TEXT("Isolated replacement manifest written"), FFileHelper::SaveStringToFile(manifest, *manifestPath,
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
    {
        TestTrue(TEXT("Valid selected pair reimports"),
            FReimportManager::Instance()->Reimport(asset, false, false, copyPath, factory));
        TestTrue(TEXT("Successful update records the new source path"),
            FPaths::IsSamePath(asset->AssetImportData->GetFirstFilename(), copyPath));
        TestTrue(TEXT("Successful update keeps preview-only marker"), asset->IsPrivateRibbonColorPreviewOnly());
        factory->SetReimportPaths(asset, {oldFilename});
        TestTrue(TEXT("Standalone path update takes effect"),
            FPaths::IsSamePath(asset->AssetImportData->GetFirstFilename(), oldFilename));
        AddExpectedError(TEXT("Cannot reimport color-only preview"), EAutomationExpectedErrorFlags::Contains, 1);
        const auto missingPath = FPaths::Combine(tempDir, TEXT("missing.lfxp"));
        TestFalse(TEXT("Later missing pair fails managed reimport"),
            FReimportManager::Instance()->Reimport(asset, false, false, missingPath, factory));
        TestTrue(TEXT("Failure restores the latest standalone path, not stale history"),
            FPaths::IsSamePath(asset->AssetImportData->GetFirstFilename(), oldFilename));
    }
    auto checkChanged = [&](const TArray<uint8>& changed, const TCHAR* label)
    {
        auto digest = FString{};
        if (!ULibraSpawnableAsset::TryComputePrivateRibbonSha256(changed, digest) ||
            !FFileHelper::SaveArrayToFile(changed, *copyPath) ||
            !FFileHelper::SaveStringToFile(manifest.Replace(*delivery.Sha256, *digest), *manifestPath,
                FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            AddError(TEXT("Could not write isolated modified diagnostic fixture."));
            return;
        }
        auto changedDelivery = FLibraCpuRibbonImport{};
        TestFalse(label, FLibraCpuRibbonImport::InspectColorPreview(copyPath, changed, changedDelivery, error));
    };
    const auto baseSize = static_cast<uint32>(bytes[24]) |
        (static_cast<uint32>(bytes[25]) << 8) | (static_cast<uint32>(bytes[26]) << 16) |
        (static_cast<uint32>(bytes[27]) << 24);
    const auto descriptorOffset = static_cast<int64>(32) + baseSize;
    if (!TestTrue(TEXT("Descriptor position is bounded"), descriptorOffset + 6 <= bytes.Num()))
    {
        return false;
    }
    auto wrongSchema = bytes;
    wrongSchema[descriptorOffset + 4] = 2;
    checkChanged(wrongSchema, TEXT("Schema 2 spoof rejected even with recomputed companion SHA"));
    auto wrongContract = bytes;
    const auto* contract = "unreal.cpu-pie-vertex-color-diagnostic-v1";
    const auto contractLength = FCStringAnsi::Strlen(contract);
    auto found = false;
    for (auto index = descriptorOffset; index + contractLength <= wrongContract.Num(); ++index)
    {
        if (FMemory::Memcmp(wrongContract.GetData() + index, contract, contractLength) == 0)
        {
            wrongContract[index + contractLength - 1] ^= 1;
            found = true;
            break;
        }
    }
    if (TestTrue(TEXT("Diagnostic contract found"), found))
    {
        checkChanged(wrongContract, TEXT("Contract tampering rejected even with recomputed companion SHA"));
    }
    return !HasAnyErrors();
}

#endif
