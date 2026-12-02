#if WITH_DEV_AUTOMATION_TESTS
#include "Gpu/LibraGpuRibbonMaterialSource.h"
#include "LibraGpuRibbonApprovalRegistry.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/TextureCube.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialSourceTest,
    "Libra.GPU.Ribbon.ConstantMaterialSource",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialSourceTest::RunTest(const FString&)
{
    const auto base = NewObject<UMaterial>();
    const auto parent = NewObject<UMaterialInstanceConstant>();
    const auto leaf = NewObject<UMaterialInstanceConstant>();
    parent->Parent = base;
    leaf->Parent = parent;
    auto chain = TArray<UMaterialInterface*>{};
    TestTrue(TEXT("Existing base resolves without an instance"), LibraGpuPrivate::resolveRibbonMaterialSource(base, chain) == base);
    TestTrue(TEXT("Existing base record requires no uniform revision"), LibraGpuPrivate::ribbonMaterialUniformRevision(chain).IsEmpty());
    const auto baseStateId = base->StateId;
    base->StateId = FGuid::NewGuid();
    TestTrue(TEXT("Base-only fingerprint stays empty: StateId remains a separate approval condition"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain).IsEmpty());
    base->StateId = baseStateId;
    TestTrue(TEXT("Nested uniform-only instances inherit the real base"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain) == base);
    TestTrue(TEXT("Complete leaf-to-base chain, not just leaf UObject"),
        chain.Num() == 3 && chain[0] == leaf && chain[1] == parent && chain[2] == base);
    auto& opacity = leaf->ScalarParameterValues.AddDefaulted_GetRef();
    opacity.ParameterInfo.Name = TEXT("Opacity");
    opacity.ParameterValue = 0.25f;
    auto& tint = parent->VectorParameterValues.AddDefaulted_GetRef();
    tint.ParameterInfo.Name = TEXT("Tint");
    tint.ParameterValue = FLinearColor(1, 0.5f, 0.25f, 1);
    auto& image = leaf->TextureParameterValues.AddDefaulted_GetRef();
    image.ParameterInfo.Name = TEXT("Image");
    image.ParameterValue = NewObject<UTexture2D>();
    TestTrue(TEXT("Scalar, inherited tint and Texture2D overrides resolve"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain) == base);
    const auto revision = LibraGpuPrivate::ribbonMaterialUniformRevision(chain);
    TestEqual(TEXT("Native uniform consistency fingerprint is 256 bits"), revision.Len(), 64);
    opacity.ParameterInfo.Index = 3;
    TestTrue(TEXT("Parameter identity is part of the revision"), LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    opacity.ParameterInfo.Index = INDEX_NONE;
    opacity.ParameterValue = 0.5f;
    TestTrue(TEXT("Leaf uniform changes cannot reuse existing owner revision"), LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    opacity.ParameterValue = 0.25f;
    tint.ParameterValue.G = 0.75f;
    TestTrue(TEXT("Inherited uniform changes cannot reuse existing owner revision"), LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    tint.ParameterValue.G = 0.5f;
    const auto originalImage = image.ParameterValue;
    image.ParameterValue = NewObject<UTexture2D>();
    TestTrue(TEXT("Texture asset replacement changes revision without pinning a physical RHI texture"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    image.ParameterValue = originalImage;
    TestEqual(TEXT("Unchanged values reproduce the revision"), LibraGpuPrivate::ribbonMaterialUniformRevision(chain), revision);
    opacity.ExpressionGUID = FGuid::NewGuid();
    TestEqual(TEXT("Expression GUID metadata is not the runtime parameter identity"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain), revision);
#if WITH_EDITORONLY_DATA
    leaf->ParameterStateId = FGuid::NewGuid();
    TestEqual(TEXT("Fingerprint does not depend on editor-only IDs stripped by cook"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain), revision);
#endif
    image.ParameterValue = nullptr;
    TestNull(TEXT("Null texture override cannot silently become an engine default"),
        LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    TestTrue(TEXT("Failure returns no publishable partial chain"), chain.IsEmpty());
    image.ParameterValue = NewObject<UTextureCube>();
    TestNull(TEXT("Non-Texture2D override is not accepted"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    image.ParameterValue = originalImage;
    parent->bHasStaticPermutationResource = true;
    TestNull(TEXT("An inherited static permutation is outside the subset"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    parent->bHasStaticPermutationResource = false;
    leaf->FontParameterValues.AddDefaulted();
    TestNull(TEXT("Other parameter kinds are not silently accepted"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    leaf->FontParameterValues.Reset();
    parent->Parent = nullptr;
    TestNull(TEXT("Missing parent is not an engine default"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    parent->Parent = leaf;
    TestNull(TEXT("Cyclic parent is bounded"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    TestTrue(TEXT("Cyclic resolution clears its partial chain"), chain.IsEmpty());
    parent->Parent = base;
    leaf->Parent = base;
    TestTrue(TEXT("Direct parent change still resolves a valid source"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain) == base);
    TestTrue(TEXT("Same leaf/base shader with a different parent chain changes revision"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    const auto dynamic = NewObject<UMaterialInstanceDynamic>();
    dynamic->Parent = base;
    leaf->Parent = dynamic;
    TestNull(TEXT("Dynamic instance anywhere in ancestry is unsupported"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    auto deepest = static_cast<UMaterialInterface*>(base);
    for (auto index = 1; index < LibraGpuPrivate::ribbonMaterialChainLimit; ++index)
    {
        const auto instance = NewObject<UMaterialInstanceConstant>();
        instance->Parent = deepest;
        deepest = instance;
    }
    TestTrue(TEXT("Sixteen entries including the base are allowed"), LibraGpuPrivate::resolveRibbonMaterialSource(deepest, chain) == base);
    leaf->Parent = deepest;
    TestNull(TEXT("Seventeenth entry rejects, rather than truncating ancestry"), LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain));
    TestNull(TEXT("Null source rejects"), LibraGpuPrivate::resolveRibbonMaterialSource(nullptr, chain));
    return !HasAnyErrors(); // Metadata only; no shader, pixel, streaming or fence evidence.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialPathCaseTest,
    "Libra.GPU.Ribbon.ConstantMaterialPathCase",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialPathCaseTest::RunTest(const FString&)
{
    const auto materialPath = FString(TEXT("/Game/FX/Materials/MI_Ribbon.MI_Ribbon"));
    const auto texturePath = FString(TEXT("/Game/FX/Textures/T_Ribbon.T_Ribbon"));
    for (const auto& path : {materialPath, texturePath})
    {
        const auto cookedSpelling = path.ToUpper();
        TestTrue(TEXT("Case variants have the same UE comparison identity"), FName(*path) == FName(*cookedSpelling));
        TestTrue(TEXT("Case variants normalize to identical bytes, not just FString ignore-case equality"),
            LibraGpuPrivate::ribbonMaterialObjectPathIdentity(path).Equals(
                LibraGpuPrivate::ribbonMaterialObjectPathIdentity(cookedSpelling), ESearchCase::CaseSensitive));
    }
    for (const auto different : {
        TEXT("/Other/FX/Materials/MI_Ribbon.MI_Ribbon"),
        TEXT("/Game/Other/Materials/MI_Ribbon.MI_Ribbon"),
        TEXT("/Game/FX/Materials/MI_Ribbon.OtherObject"),
        TEXT("/Game/FX/Materials/MI_Ribbon.MI_Ribbon_1"),
        TEXT("/Game/FX/Materials/MI_Ribbon.MI_Ribbon:Child")})
    {
        TestFalse(TEXT("Different full object paths remain different UE identities"), FName(*materialPath) == FName(different));
        TestFalse(TEXT("Canonicalization does not erase package, outer, object or suffix differences"),
            LibraGpuPrivate::ribbonMaterialObjectPathIdentity(materialPath).Equals(
                LibraGpuPrivate::ribbonMaterialObjectPathIdentity(different), ESearchCase::CaseSensitive));
    }
    const auto wideUpper = FString(TEXT("/Game/FX/\u00C5.\u00C5"));
    const auto wideLower = FString(TEXT("/Game/FX/\u00E5.\u00E5"));
    TestFalse(TEXT("UE FName comparison does not Unicode-case-fold these distinct names"), FName(*wideUpper) == FName(*wideLower));
    TestFalse(TEXT("Identity encoding uses UE ASCII fold, not Unicode or filesystem normalization"),
        LibraGpuPrivate::ribbonMaterialObjectPathIdentity(wideUpper).Equals(
            LibraGpuPrivate::ribbonMaterialObjectPathIdentity(wideLower), ESearchCase::CaseSensitive));

    // Transient-only metadata: exercise BOTH actual fingerprint call sites.
    // No persistent package, asset registry, global FName spelling replacement
    // or user material/texture is changed.
    const auto outer = NewObject<UObject>();
    const auto otherOuter = NewObject<UObject>();
    const auto base = NewObject<UMaterial>(outer);
    const auto leaf = NewObject<UMaterialInstanceConstant>(outer, TEXT("RibbonCase_Leaf"));
    leaf->Parent = base;
    const auto texture = NewObject<UTexture2D>(outer, TEXT("RibbonCase_Image"));
    auto& image = leaf->TextureParameterValues.AddDefaulted_GetRef();
    image.ParameterInfo.Name = TEXT("Image");
    image.ParameterValue = texture;
    auto chain = TArray<UMaterialInterface*>{};
    TestTrue(TEXT("Case fixture resolves a real complete source chain"),
        LibraGpuPrivate::resolveRibbonMaterialSource(leaf, chain) == base);
    const auto revision = LibraGpuPrivate::ribbonMaterialUniformRevision(chain);
    const auto stateId = base->StateId;
#if WITH_CASE_PRESERVING_NAME
    constexpr auto renameFlags = REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional;
    const auto originalMaterialPath = leaf->GetPathName();
    TestTrue(TEXT("Transient material display spelling can change case"),
        leaf->Rename(*leaf->GetName().ToUpper(), nullptr, renameFlags));
    TestFalse(TEXT("Material test really changes GetPathName display bytes"),
        originalMaterialPath.Equals(leaf->GetPathName(), ESearchCase::CaseSensitive));
    TestEqual(TEXT("Actual material path spelling does not change fingerprint"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain), revision);
    const auto originalTexturePath = texture->GetPathName();
    TestTrue(TEXT("Transient texture display spelling can change case"),
        texture->Rename(*texture->GetName().ToUpper(), nullptr, renameFlags));
    TestFalse(TEXT("Texture test really changes GetPathName display bytes"),
        originalTexturePath.Equals(texture->GetPathName(), ESearchCase::CaseSensitive));
    TestEqual(TEXT("Actual texture path spelling does not change fingerprint"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain), revision);
#endif
    TestTrue(TEXT("Display spelling changes do not replace the independently checked base StateId"), base->StateId == stateId);
    const auto otherTexture = NewObject<UTexture2D>(otherOuter, texture->GetFName());
    image.ParameterValue = otherTexture;
    TestTrue(TEXT("Same texture leaf name in a DIFFERENT outer is not the same object"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    image.ParameterValue = texture;
    const auto otherLeaf = NewObject<UMaterialInstanceConstant>(otherOuter, leaf->GetFName());
    otherLeaf->Parent = base;
    otherLeaf->TextureParameterValues = leaf->TextureParameterValues;
    TestTrue(TEXT("Other leaf has an otherwise equivalent valid chain"),
        LibraGpuPrivate::resolveRibbonMaterialSource(otherLeaf, chain) == base);
    TestTrue(TEXT("Same material leaf name/overrides in a DIFFERENT outer is not the same object"),
        LibraGpuPrivate::ribbonMaterialUniformRevision(chain) != revision);
    return !HasAnyErrors(); // Metadata only; not a cook, shader, draw or GPU-fence test.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialParentRevokeTest,
    "Libra.GPU.Ribbon.ConstantMaterialParentRevocation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialParentRevokeTest::RunTest(const FString&)
{
    const auto base = NewObject<UMaterial>();
    const auto parent = NewObject<UMaterialInstanceConstant>();
    const auto leaf = NewObject<UMaterialInstanceConstant>();
    parent->Parent = base;
    leaf->Parent = parent;
    for (const auto key : {static_cast<const UObject*>(base), static_cast<const UObject*>(parent)})
    {
        auto approval = FLibraGpuRibbonMaterialApproval{};
        approval.ProjectAuthority = NewObject<UObject>();
        approval.ContentAuthority = NewObject<UObject>();
        approval.Authority = NewObject<UObject>();
        approval.Material = leaf;
        approval.Epoch = CreatePrivateRibbonApprovalEpoch(1);
        approval.Revision = 1;
        if (!TestTrue(TEXT("Existing GPU epoch factory is available"), bool(approval.Epoch)))
        {
            return false;
        }
        const auto lifetime = std::make_shared<uint32>(42);
        const auto scope = std::make_shared<liberafx::gpu::GenerationEpoch>();
        const auto admission = std::make_shared<liberafx::gpu::GenerationEpoch>();
        const auto sourceTicket = liberafx::gpu::captureGeneration(scope);
        const auto drawTicket = liberafx::gpu::captureGeneration(admission);
        TestTrue(TEXT("Existing registry accepts explicit parent/base keys"),
            LibraGpuPrivate::registerRibbonApproval(lifetime, approval, leaf, {parent, base}, scope, admission));
        RevokePrivateRibbonApprovalsFor(key);
        TestEqual(TEXT("Ancestor revoke closes approval"), approval.Epoch->GetRevision(), uint64(0));
        TestFalse(TEXT("Ancestor revoke closes producers"), sourceTicket.isCurrent());
        TestFalse(TEXT("Ancestor revoke closes actual draw admission"), drawTicket.isCurrent());
        TestEqual(TEXT("Revocation does not release an outstanding owner"), *lifetime, uint32(42));
    }
    return !HasAnyErrors(); // Synthetic registry mechanics, not real GPU retirement.
}
#endif
