// Included in the existing DEV test section; separate from the preceding
// cache-revision checkpoint under independent review. Not a public test mode.
// Binding snapshots are an UNCONNECTED prototype, not the cooked draw path.
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RHITextureReference.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialBindingDataTest,
    "Libra.GPU.Ribbon.MaterialBindingData",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialBindingDataTest::RunTest(const FString&)
{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
    auto source = TArray<uint8>{0, 1, 2, 3, 4, 5, 6, 7};
    auto destination = TArray<uint8>{99, 99, 99, 99, 99, 99, 99, 99};
    auto compact = FCompactUniformExpressionSet{};
    auto segment = FCompactionMetaDataSegment{};
    segment.SrcOffset = 4;
    segment.DestOffset = 0;
    segment.SizeToCopy = 4;
    compact.CompactionSegments.Add(segment);
    segment.SrcOffset = 0;
    segment.DestOffset = 6;
    segment.SizeToCopy = 2;
    compact.CompactionSegments.Add(segment);
    TestTrue(TEXT("Public UE compaction metadata copies the selected ranges"),
        LibraGpuPrivate::compactRibbonUniformBytes(destination, source, compact));
    TestTrue(TEXT("Ranges preserve order and leave unselected bytes alone"),
        destination == TArray<uint8>({4, 5, 6, 7, 99, 99, 0, 1}));
    compact.CompactionSegments.Empty();
    segment.SrcOffset = 65535;
    segment.DestOffset = 0;
    segment.SizeToCopy = 1;
    compact.CompactionSegments.Add(segment);
    TestFalse(TEXT("Source overflow is rejected"),
        LibraGpuPrivate::compactRibbonUniformBytes(destination, source, compact));
    compact.CompactionSegments.Empty();
    segment.SrcOffset = 0;
    segment.DestOffset = 7;
    segment.SizeToCopy = 2;
    compact.CompactionSegments.Add(segment);
    TestFalse(TEXT("Destination overflow is rejected"),
        LibraGpuPrivate::compactRibbonUniformBytes(destination, source, compact));
#endif

    auto bytes = TArray<uint8>{};
    bytes.SetNumZeroed(sizeof(void*));
    auto resources = TArray<FRHIUniformBufferResource>{{0, UBMT_TEXTURE}};
    auto pins = TArray<TRefCountPtr<FRHIResource>>{};
    auto textures = TArray<LibraGpuPrivate::FCapturedRibbonTexture>{};
    TestFalse(TEXT("Null/default texture is not substituted"),
        LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, textures, pins));
    resources[0].MemberType = UBMT_SAMPLER;
    TestFalse(TEXT("Missing sampler is rejected"),
        LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, textures, pins));
    resources[0].MemberType = UBMT_SRV;
    TestFalse(TEXT("Unsupported SRV form is rejected before RHI creation"),
        LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, textures, pins));
    resources[0].MemberOffset = 65535;
    TestFalse(TEXT("Resource member bounds are checked"),
        LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, textures, pins));
    TestTrue(TEXT("Rejected empty input never acquires fake RHI ownership"), pins.IsEmpty());
    return !HasAnyErrors(); // CPU metadata only, not actual shader/material execution.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialBindingOwnersTest,
    "Libra.GPU.Ribbon.MaterialBindingOwners",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialBindingOwnersTest::RunTest(const FString&)
{
    auto material = std::make_shared<FLibraGpuRibbonMaterialScope>();
    auto bindings = std::make_shared<FLibraGpuRibbonMaterialBindings>(material);
    const auto weakMaterial = std::weak_ptr<FLibraGpuRibbonMaterialScope>(material);
    const auto weakBindings = std::weak_ptr<FLibraGpuRibbonMaterialBindings>(bindings);
    auto lifetime = std::shared_ptr<void>(bindings, material.get());
    TestTrue(TEXT("Aliasing retains the existing material equality key"), lifetime.get() == material.get());
    TestTrue(TEXT("Aliasing owns the bindings control block, not just its scope"),
        !lifetime.owner_before(bindings) && !bindings.owner_before(lifetime));
    TestTrue(TEXT("Prototype alias ownership differs from the active cooked scope ownership"),
        material.owner_before(bindings) || bindings.owner_before(material));
    auto descendant = lifetime; // Same copy used by the physical-generation continuation.
    material.reset();
    bindings.reset();
    lifetime.reset();
    TestFalse(TEXT("Retained descendant still owns bindings"), weakBindings.expired());
    TestFalse(TEXT("Bindings still own the scope object, not native FMaterialResource lifetime"), weakMaterial.expired());
    descendant.reset();
    TestTrue(TEXT("Final native owner releases bindings"), weakBindings.expired());
    TestTrue(TEXT("Final binding release also releases the scope"), weakMaterial.expired());
    return !HasAnyErrors(); // Shared ownership only; NOT a GPU fence/retirement test.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialBindingResourcesTest,
    "Libra.GPU.Ribbon.MaterialBindingResources",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialBindingResourcesTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("LibraGpuRibbonMaterialBindingsRHI")))
    {
        AddInfo(TEXT("Opt-in RHI ownership fixture skipped; no shader, draw or lifetime acceptance established."));
        return true;
    }
    if (!GDynamicRHI || GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        AddError(TEXT("Material binding ownership fixture requires initialized DX12 RHI."));
        return false;
    }
    auto checks = std::array<bool, 6>{};
    ENQUEUE_RENDER_COMMAND(LibraGpuRibbonMaterialBindingResources)(
        [&checks](FRHICommandListImmediate& commands)
        {
            auto texture = commands.CreateTexture(FRHITextureCreateDesc::Create2D(
                TEXT("LibraGpu.BindingOwnerA"), FIntPoint(4, 4), PF_R8G8B8A8).SetFlags(TexCreate_ShaderResource));
            const auto replacement = commands.CreateTexture(FRHITextureCreateDesc::Create2D(
                TEXT("LibraGpu.BindingOwnerB"), FIntPoint(4, 4), PF_R8G8B8A8).SetFlags(TexCreate_ShaderResource));
            auto reference = commands.CreateTextureReference(texture);
            auto sampler = FSamplerStateRHIRef(TStaticSamplerState<SF_Point>::GetRHI());
            if (!texture || !replacement || !reference || !sampler)
            {
                return;
            }
            auto mapping = TArray<LibraGpuPrivate::FCapturedRibbonTexture>{{reference.GetReference(), texture}};
            auto resources = TArray<FRHIUniformBufferResource>{
                {0, UBMT_TEXTURE}, {uint16(sizeof(void*)), UBMT_SAMPLER}};
            auto bytes = TArray<uint8>{};
            bytes.SetNumZeroed(2 * sizeof(void*));
            auto pointer = static_cast<FRHITexture*>(reference.GetReference());
            FMemory::Memcpy(bytes.GetData(), &pointer, sizeof(pointer));
            auto samplerPointer = sampler.GetReference();
            FMemory::Memcpy(bytes.GetData() + sizeof(void*), &samplerPointer, sizeof(samplerPointer));
            auto pins = TArray<TRefCountPtr<FRHIResource>>{};
            checks[0] = LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, mapping, pins);
            FMemory::Memcpy(&pointer, bytes.GetData(), sizeof(pointer));
            checks[1] = pointer == texture.GetReference() && pointer != reference.GetReference();
            checks[2] = pins.Num() == 2 && pins[0].GetReference() == texture.GetReference() &&
                pins[1].GetReference() == sampler.GetReference();
            const auto captured = pointer;
            commands.UpdateTextureReference(reference, replacement);
            mapping.Empty();
            texture.SafeRelease();
            reference.SafeRelease();
            sampler.SafeRelease();
            FMemory::Memcpy(&pointer, bytes.GetData(), sizeof(pointer));
            checks[3] = pointer == captured && pins[0].GetReference() == captured;
            checks[4] = pins[1].GetReference() == samplerPointer;
            auto rejectedPins = TArray<TRefCountPtr<FRHIResource>>{};
            checks[5] = !LibraGpuPrivate::freezeRibbonUniformResources(bytes, resources, mapping, rejectedPins);
        });
    FlushRenderingCommands(); // Test-only RT recording completion, never a GPU-completion assertion.
    TestTrue(TEXT("Texture/sampler CPU uniform entries are captured"), checks[0]);
    TestTrue(TEXT("Prototype physically freezes the texture; this is NOT streaming support"), checks[1]);
    TestTrue(TEXT("Actual texture and sampler gain independent native RHI owners"), checks[2]);
    TestTrue(TEXT("Prototype retains old entries across replacement; do not install it in playback"), checks[3]);
    TestTrue(TEXT("Sampler release does not remove its captured owner"), checks[4]);
    TestTrue(TEXT("Unregistered texture cannot silently become a new capture"), checks[5]);
    return !HasAnyErrors(); // No material PS binding, GPU draw, pixels or streaming/recompile stress.
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonMaterialStreamingReferenceTest,
    "Libra.GPU.Ribbon.MaterialStreamingReferenceReplacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonMaterialStreamingReferenceTest::RunTest(const FString&)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("LibraGpuRibbonMaterialBindingsRHI")))
    {
        AddInfo(TEXT("Opt-in texture-reference fixture skipped; no streaming/draw acceptance established."));
        return true;
    }
    if (!GDynamicRHI || GDynamicRHI->GetInterfaceType() != ERHIInterfaceType::D3D12)
    {
        AddError(TEXT("Texture-reference fixture requires initialized DX12 RHI."));
        return false;
    }
    auto checks = std::array<bool, 6>{};
    ENQUEUE_RENDER_COMMAND(LibraGpuRibbonMaterialStreamingReference)(
        [&checks](FRHICommandListImmediate& commands)
        {
            if (!commands.GetGPUMask().HasSingleIndex())
            {
                return; // Fixture targets the supported single-GPU source contract.
            }
            const auto low = commands.CreateTexture(FRHITextureCreateDesc::Create2D(
                TEXT("LibraGpu.StreamingReferenceLow"), FIntPoint(4, 4), PF_R8G8B8A8)
                .SetNumMips(1).SetFlags(TexCreate_ShaderResource));
            const auto high = commands.CreateTexture(FRHITextureCreateDesc::Create2D(
                TEXT("LibraGpu.StreamingReferenceHigh"), FIntPoint(8, 8), PF_R8G8B8A8)
                .SetNumMips(2).SetFlags(TexCreate_ShaderResource));
            if (!low || !high)
            {
                return;
            }
            const auto reference = commands.CreateTextureReference(low);
            if (!reference)
            {
                return;
            }
            const auto frozen = low; // What the removed Begin snapshot would keep.
            commands.EnqueueLambda(
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
                FRHICommandListBase::EThreadFence::Enabled,
#endif
                TEXT("LibraGpu.CheckStreamingReferenceInitial"),
                [reference, low, &checks](FRHICommandListBase&)
                {
                    // Serialized RHI execution only, NEVER a concurrent RT read.
                    const auto current = reference->GetReferencedTexture();
                    checks[0] = current == low.GetReference();
                    checks[1] = current && current->GetNumMips() == 1;
                });
            // Same reference-update operation used by FinalizeStreaming.
            commands.UpdateTextureReference(reference, high);
            commands.EnqueueLambda(
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
                FRHICommandListBase::EThreadFence::Enabled,
#endif
                TEXT("LibraGpu.CheckStreamingReferenceHigh"),
                [reference, high, frozen, &checks](FRHICommandListBase&)
                {
                    const auto current = reference->GetReferencedTexture();
                    checks[2] = current == high.GetReference() && current->GetNumMips() == 2;
                    checks[3] = current != frozen.GetReference() && frozen->GetNumMips() == 1;
                });
            commands.UpdateTextureReference(reference, low);
            commands.EnqueueLambda(
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
                FRHICommandListBase::EThreadFence::Enabled,
#endif
                TEXT("LibraGpu.CheckStreamingReferenceLow"),
                [reference, low, frozen, &checks](FRHICommandListBase&)
                {
                    const auto current = reference->GetReferencedTexture();
                    checks[4] = current == low.GetReference() && current->GetNumMips() == 1;
                    checks[5] = frozen == low; // A physical pin never followed either update.
                });
            // Test-only CPU RHI command completion before reading stack results.
            // No GPU drain, rendered pixels or GPU-completion assertion.
            commands.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        });
    FlushRenderingCommands(); // Test-only CPU RT completion.
    TestTrue(TEXT("Live reference initially targets the low-mip resource"), checks[0]);
    TestTrue(TEXT("Initial target exposes its single mip"), checks[1]);
    TestTrue(TEXT("Live reference follows replacement with a higher-mip resource"), checks[2]);
    TestTrue(TEXT("Frozen physical pin demonstrably misses that replacement"), checks[3]);
    TestTrue(TEXT("The same live reference also follows the lower-mip replacement"), checks[4]);
    TestTrue(TEXT("Keeping a physical resource alive is not streaming correctness"), checks[5]);
    return !HasAnyErrors(); // Not an asset streamer, UB binding, shader/draw or fence-retirement test.
}
