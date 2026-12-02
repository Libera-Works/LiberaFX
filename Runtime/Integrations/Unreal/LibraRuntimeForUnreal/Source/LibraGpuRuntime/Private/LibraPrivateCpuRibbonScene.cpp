#include "Render/LibraPrivateCpuRibbonScene.h"
#include "LibraPrivateCpuRibbonSceneInternal.h"
#include "CommonRenderResources.h"
#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "HAL/PlatformProperties.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/CoreDelegates.h"
#include "MultiGPU.h"
#include "PipelineStateCache.h"
#include "PostProcess/PostProcessInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphEvent.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIStaticStates.h"
#include "SceneTexturesConfig.h"
#include "SceneViewExtension.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "LibraRibbonDirectMaterialShader.h"
#include <array>
#include <mutex>
#include <optional>

namespace LibraCpuDirect
{
    using FFailure = ELibraPrivateCpuRibbonSceneFailure;
    using FPhase = ELibraPrivateCpuRibbonScenePhase;
    static const TCHAR* failureText(FFailure failure)
    {
        switch (failure)
        {
        case FFailure::UnsupportedHost: return TEXT("Trusted immutable cooked host required; Editor/PIE/multi-GPU unsupported.");
        case FFailure::InvalidApproval: return TEXT("Independent CPU artifact/material approval is invalid.");
        case FFailure::InvalidScene: return TEXT("Explicit target world/scene was destroyed or changed.");
        case FFailure::InvalidGeometry: return TEXT("Invalid/non-finite CPU triangle data or geometry limit exceeded.");
        case FFailure::MissingGeometry: return TEXT("Presentation update requires an earlier immutable CPU geometry frame.");
        case FFailure::InvalidTransform: return TEXT("Explicit affine/view-relative transform is invalid or exceeds supported finite range.");
        case FFailure::NonMonotonicFrame: return TEXT("Presentation serial must be nonzero and strictly increasing.");
        case FFailure::BudgetExceeded: return TEXT("CPU scene budget exhausted; terminal failure, not retryable.");
        case FFailure::Revoked: return TEXT("CPU per-play approval was stopped, revoked or no longer matches.");
        case FFailure::UnsupportedMaterial: return TEXT("Unsupported material inputs, MPC/VT or material uniform cache.");
        case FFailure::MissingShader: return TEXT("Required actual material/global shader missing or incomplete; no fallback.");
        case FFailure::MaterialChanged: return TEXT("Captured material/shader-map/uniform-buffer identity changed.");
        case FFailure::UnsupportedView: return TEXT("Unsupported view, stereo, MSAA, SceneColor or scene depth target.");
        case FFailure::ResourceFailure: return TEXT("CPU scene buffer/fence allocation or recording failed.");
        case FFailure::ShuttingDown: return TEXT("CPU scene consumer is shutting down.");
        default: return TEXT("");
        }
    }

    struct FBudget final
    {
        std::atomic<uint32>* count;
        explicit FBudget(std::atomic<uint32>& value) : count(&value) {}
        ~FBudget() { count->fetch_sub(1); }
    };

    struct FMaterialLease final
    {
        std::shared_ptr<FBudget> scopeBudget; // Destroyed last.
        FLibraPrivateCpuRibbonMaterialApproval approval;
#if WITH_EDITOR
        bool colorPreview = false;
        TWeakObjectPtr<UObject> previewSource;
        TWeakObjectPtr<UObject> previewProject;
#endif
        TStrongObjectPtr<UObject> source;
        TStrongObjectPtr<UObject> project;
        TStrongObjectPtr<UObject> authority;
        TStrongObjectPtr<UMaterial> material;
        TArray<TStrongObjectPtr<UTexture2D>> textures;
        FMaterialRenderProxy* proxy = nullptr;
        bool twoSided = false;
        TRefCountPtr<FMaterial> resource;
        TRefCountPtr<FMaterialShaderMap> shaderMap;
        FUniformBufferRHIRef uniformBuffer;
        FUniformBufferRHIRef uniformBufferVS;

        bool isColorPreview() const
        {
#if WITH_EDITOR
            return colorPreview;
#else
            return false;
#endif
        }
        bool current() const
        {
            return approval.Epoch && approval.Revision != 0 &&
                approval.Epoch->GetRevision() == approval.Revision;
        }
        bool matchesGT() const
        {
            check(IsInGameThread());
#if WITH_EDITOR
            if (colorPreview)
            {
                return current() && previewSource.IsValid() && previewProject.IsValid();
            }
#endif
            return current() && IsValid(source.Get()) && IsValid(project.Get()) &&
                IsValid(authority.Get()) && IsValid(material.Get()) &&
                material->StateId == approval.MaterialStateId &&
                material->GetPathName() == approval.BindingValue;
        }
        FFailure capture(FRHICommandListImmediate& commands, ERHIFeatureLevel::Type level)
        {
            check(IsInRenderingThread());
            if (!current() || !proxy)
            {
                return FFailure::Revoked;
            }
            const auto actual = proxy->GetMaterialNoFallback(level);
            const auto map = actual ? actual->GetRenderingThreadShaderMap() : nullptr;
            if (!actual || !map || !actual->IsRenderingThreadShaderMapComplete() ||
                !map->GetShader<FLibraGpuRibbonMaterialPS>().IsValid())
            {
                return FFailure::MissingShader;
            }
            if (actual->GetFeatureLevel() != level || map->UsesWorldPositionOffset() ||
                map->UsesPixelDepthOffset() || map->NeedsSceneTextures() || map->NeedsGBuffer() ||
                map->UsesGlobalDistanceField() || map->UsesVertexInterpolator() ||
                map->UsesDisplacement() || !map->GetUniformExpressionSet().GetVTStacks().IsEmpty())
            {
                return FFailure::UnsupportedMaterial;
            }
#if WITH_EDITOR
            if (map->GetNumUsedUVScalars() > 2 || map->GetNumUsedCustomInterpolatorScalars() != 0)
            {
                return FFailure::UnsupportedMaterial;
            }
#endif
            // Once at initialization, OUTSIDE RDG. This no-fallback helper can
            // wait for CPU RDG tasks; no GPU completion wait/flush/readback.
            if (proxy->UpdateUniformExpressionCacheIfNeeded(commands, level) != actual)
            {
                return FFailure::MaterialChanged;
            }
            const auto& cache = proxy->UniformExpressionCache[level];
            if (cache.CachedUniformExpressionShaderMap != map || !cache.UniformBuffer ||
                !cache.ParameterCollections.IsEmpty() || !cache.AllocatedVTs.IsEmpty())
            {
                return FFailure::UnsupportedMaterial;
            }
            resource = const_cast<FMaterial*>(actual);
            shaderMap = const_cast<FMaterialShaderMap*>(map);
            uniformBuffer = cache.UniformBuffer;
            uniformBufferVS = cache.UniformBufferVS;
            return current() ? FFailure::None : FFailure::Revoked;
        }
        bool canDraw(ERHIFeatureLevel::Type level) const
        {
#if WITH_EDITOR
            if (colorPreview)
            {
                return current();
            }
#endif
            if (!current() || !proxy || !resource || !shaderMap ||
                proxy->GetMaterialNoFallback(level) != resource.GetReference() ||
                resource->GetRenderingThreadShaderMap() != shaderMap.GetReference() ||
                !resource->IsRenderingThreadShaderMapComplete())
            {
                return false;
            }
            const auto& cache = proxy->UniformExpressionCache[level];
            return cache.CachedUniformExpressionShaderMap == shaderMap.GetReference() &&
                cache.UniformBuffer == uniformBuffer && cache.UniformBufferVS == uniformBufferVS &&
                cache.ParameterCollections.IsEmpty() && cache.AllocatedVTs.IsEmpty() && current();
        }
    };

    struct FGeometry final
    {
        // Expanded triangle list: three float4s per indexed input vertex.
        // CPU values immutable after GT construction; buffer is RT-only.
        TArray<FVector4f> packed;
        FVector3d maxAbsPosition = FVector3d::ZeroVector;
        TRefCountPtr<FRDGPooledBuffer> buffer;
    };
    struct FRetired final
    {
        std::shared_ptr<FBudget> budget; // Last to release.
        std::shared_ptr<FMaterialLease> material;
        std::shared_ptr<FGeometry> geometry;
        FGPUFenceRHIRef fence;
    };
    struct FFrame final
    {
        std::shared_ptr<FBudget> budget;
        std::shared_ptr<FMaterialLease> material;
        std::shared_ptr<FGeometry> geometry;
        FMatrix localToWorld = FMatrix::Identity;
        bool visible = false;
        uint64 serial = 0;
        // RT only. Single GPU/graphics queue + NeverParallel raster ordering:
        // the latest fence dominates this frame's earlier upload/draw fences.
        FGPUFenceRHIRef latestFence;
        ~FFrame();
    };
}

class FLibraPrivateCpuRibbonScene final
{
public:
    TWeakObjectPtr<UWorld> world; // Never pin/dereference a dead scene on RT.
    const UWorld* worldKey = nullptr; // GT cleanup equality even during GC.
    FSceneInterface* targetScene = nullptr; // Equality key only on RT.
    std::shared_ptr<LibraCpuDirect::FMaterialLease> material;
    std::atomic<bool> live{true};
    std::atomic<LibraCpuDirect::FPhase> phase{LibraCpuDirect::FPhase::Initializing};
    std::atomic<LibraCpuDirect::FFailure> failure{LibraCpuDirect::FFailure::None};
    std::atomic<uint64> admitted{0};
    std::atomic<uint64> publishedRT{0};
    std::atomic<uint64> recorded{0};
    std::atomic<uint32> pending{0};
    std::shared_ptr<LibraCpuDirect::FFrame> latestGT;
    std::shared_ptr<LibraCpuDirect::FFrame> currentRT;
};

namespace LibraCpuDirect
{
    struct FStorage final
    {
        std::atomic<uint32> scopeCount{0};
        std::atomic<uint32> frameCount{0};
        std::array<TWeakPtr<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>,
            LibraPrivateCpuRibbonSceneLimits::MaximumScopes> gtScopes;
        std::array<TWeakPtr<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>,
            LibraPrivateCpuRibbonSceneLimits::MaximumScopes> rtScopes;
        std::mutex mutex;
        std::array<std::optional<FRetired>, LibraPrivateCpuRibbonSceneLimits::MaximumPhysicalFrames> retired;
        std::array<std::optional<FRetired>, LibraPrivateCpuRibbonSceneLimits::MaximumPhysicalFrames> quarantine;
        bool closingRT = false;
        bool startedGT = false;
        FDelegateHandle cleanup;
        FDelegateHandle endFrame;
        TSharedPtr<FSceneViewExtensionBase, ESPMode::ThreadSafe> extension;
    };
    static FStorage& storage()
    {
        // Unknown-completion owners survive shutdown; never release their
        // buffers/pins or return their capacity on an unproven fence.
        static auto* value = new FStorage();
        return *value;
    }
    static std::shared_ptr<FBudget> reserve(std::atomic<uint32>& count, uint32 maximum)
    {
        auto value = count.load();
        while (value < maximum)
        {
            if (count.compare_exchange_weak(value, value + 1))
            {
                try
                {
                    return std::make_shared<FBudget>(count);
                }
                catch (...)
                {
                    count.fetch_sub(1);
                    return {};
                }
            }
        }
        return {};
    }
    static void quarantine(FRetired&& record)
    {
        for (auto& slot : storage().quarantine)
        {
            if (!slot)
            {
                slot.emplace(std::move(record));
                return;
            }
        }
        // Impossible without violating the SAME eight whole-frame tickets.
        // Retain rather than free submitted work if that invariant is broken.
        (void)new FRetired(std::move(record));
        UE_LOG(LogTemp, Error, TEXT("CPU Ribbon retirement invariant broken; owner leaked, never falsely retired."));
    }
    FFrame::~FFrame()
    {
        if (!budget)
        {
            check(!latestFence); // Unrecorded construction/test-only snapshot.
            return;
        }
        auto record = FRetired{std::move(budget), std::move(material),
            std::move(geometry), MoveTemp(latestFence)};
        const auto lock = std::lock_guard<std::mutex>(storage().mutex);
        if (!storage().closingRT)
        {
            for (auto& slot : storage().retired)
            {
                if (!slot)
                {
                    slot.emplace(std::move(record));
                    return;
                }
            }
        }
        quarantine(std::move(record));
    }
    static void poll()
    {
        check(IsInRenderingThread());
        auto complete = std::array<std::optional<FRetired>, LibraPrivateCpuRibbonSceneLimits::MaximumPhysicalFrames>{};
        {
            const auto lock = std::lock_guard<std::mutex>(storage().mutex);
            for (auto index = SIZE_T{}; index < complete.size(); ++index)
            {
                auto& slot = storage().retired[index];
                if (slot && (!slot->fence || slot->fence->Poll()))
                {
                    complete[index].emplace(std::move(*slot));
                    slot.reset();
                }
            }
        } // All resource/pin destruction outside mutex, on RT, after Poll.
    }
    static void fail(const FLibraPrivateCpuRibbonSceneHandle& scene, FFailure error)
    {
        if (!scene)
        {
            return;
        }
        auto expected = FFailure::None;
        scene->failure.compare_exchange_strong(expected, error);
        scene->live.store(false);
        auto phase = scene->phase.load();
        while (phase != FPhase::Stopped && !scene->phase.compare_exchange_weak(phase, FPhase::Failed))
        {
        }
    }
    static void clearRT(const FLibraPrivateCpuRibbonSceneHandle& scene)
    {
        ENQUEUE_RENDER_COMMAND(LibraCpuRibbonClear)(
            [scene](FRHICommandListImmediate&) { scene->currentRT.reset(); });
    }
    static bool reject(const FLibraPrivateCpuRibbonSceneHandle& scene, FFailure failure, FString& error)
    {
        fail(scene, failure);
        if (scene)
        {
            scene->latestGT.reset();
            clearRT(scene);
        }
        error = failureText(failure);
        return false;
    }
    bool validTransform(const FMatrix& matrix)
    {
        for (auto row = 0; row < 4; ++row)
        {
            for (auto column = 0; column < 4; ++column)
            {
                if (!FMath::IsFinite(matrix.M[row][column]))
                {
                    return false;
                }
            }
        }
        return matrix.M[0][3] == 0 && matrix.M[1][3] == 0 && matrix.M[2][3] == 0 &&
            matrix.M[3][3] == 1 && FMath::IsFinite(matrix.Determinant());
    }
    bool validGeometry(TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices,
        TConstArrayView<uint32> indices)
    {
        using namespace LibraPrivateCpuRibbonSceneLimits;
        if (vertices.Num() < 0 || indices.Num() < 0 ||
            vertices.Num() > MaximumVerticesPerFrame || indices.Num() > MaximumIndicesPerFrame ||
            (vertices.Num() > 0 && !vertices.GetData()) || (indices.Num() > 0 && !indices.GetData()) ||
            vertices.IsEmpty() != indices.IsEmpty() || indices.Num() % 3 != 0)
        {
            return false;
        }
        for (const auto& vertex : vertices)
        {
            if (!FMath::IsFinite(vertex.Position.X) || !FMath::IsFinite(vertex.Position.Y) ||
                !FMath::IsFinite(vertex.Position.Z) || !FMath::IsFinite(vertex.Color.X) ||
                !FMath::IsFinite(vertex.Color.Y) || !FMath::IsFinite(vertex.Color.Z) ||
                !FMath::IsFinite(vertex.Color.W) || !FMath::IsFinite(vertex.UV0.X) ||
                !FMath::IsFinite(vertex.UV0.Y))
            {
                return false;
            }
        }
        for (const auto index : indices)
        {
            if (index >= uint32(vertices.Num()))
            {
                return false;
            }
        }
        return true;
    }
    static bool supportedContract(const FString& contract)
    {
        return contract == TEXT("unreal.cpu-unlit-translucent-rgba-uv0-v1");
    }
    static bool validDigest(const FString& digest)
    {
        if (digest.Len() != 64)
        {
            return false;
        }
        for (const auto c : digest)
        {
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            {
                return false;
            }
        }
        return true;
    }

    class FLibraCpuRibbonSceneVS final : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FLibraCpuRibbonSceneVS);
        SHADER_USE_PARAMETER_STRUCT(FLibraCpuRibbonSceneVS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Geometry)
            SHADER_PARAMETER(FMatrix44f, TranslatedLocalToWorld)
            SHADER_PARAMETER(FMatrix44f, ViewProjection)
        END_SHADER_PARAMETER_STRUCT()
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
        {
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
        }
    };
    IMPLEMENT_GLOBAL_SHADER(FLibraCpuRibbonSceneVS, "/LibraGpu/Private/LibraCpuRibbonScene.usf", "MainVS", SF_Vertex);
#if WITH_EDITOR
    class FLibraCpuRibbonPreviewPS final : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FLibraCpuRibbonPreviewPS);
        SHADER_USE_PARAMETER_STRUCT(FLibraCpuRibbonPreviewPS, FGlobalShader);
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        END_SHADER_PARAMETER_STRUCT()
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
        {
            return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
        }
    };
    IMPLEMENT_GLOBAL_SHADER(FLibraCpuRibbonPreviewPS, "/LibraGpu/Private/LibraCpuRibbonScene.usf", "MainPreviewPS", SF_Pixel);
#endif
    BEGIN_SHADER_PARAMETER_STRUCT(FRasterParameters,)
        SHADER_PARAMETER_STRUCT_INCLUDE(FLibraCpuRibbonSceneVS::FParameters, VS)
        SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonMaterialPS::FParameters, PS)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()

    static bool drawable(const FLibraPrivateCpuRibbonSceneHandle& scope,
        const std::shared_ptr<FFrame>& frame)
    {
        return scope->live.load() && scope->phase.load() == FPhase::Ready &&
            scope->material->current() && frame->serial == scope->publishedRT.load();
    }
    static bool targetsScene(const FSceneInterface* expected, const FSceneInterface* actual)
    {
        return expected && expected == actual;
    }
    static void completeInitialization(const FLibraPrivateCpuRibbonSceneHandle& scope, FFailure result)
    {
        if (result != FFailure::None)
        {
            fail(scope, result);
        }
        else if (scope->live.load() && scope->material->current())
        {
            auto expected = FPhase::Initializing;
            scope->phase.compare_exchange_strong(expected, FPhase::Ready);
        }
        else
        {
            fail(scope, FFailure::Revoked);
        }
    }
    static void addPass(FRDGBuilder& graph, const FSceneView& view,
        const FPostProcessingInputs& inputs, const FLibraPrivateCpuRibbonSceneHandle& scope)
    {
        const auto frame = scope->currentRT;
        if (!frame || !drawable(scope, frame))
        {
            return;
        }
        if (!scope->material->canDraw(view.GetFeatureLevel()))
        {
            fail(scope, FFailure::MaterialChanged);
            scope->currentRT.reset();
            return;
        }
        if (!view.bIsViewInfo || view.bIsSceneCapture || view.bIsReflectionCapture ||
            view.StereoPass != EStereoscopicPass::eSSP_FULL || !inputs.SceneTextures)
        {
            fail(scope, FFailure::UnsupportedView);
            scope->currentRT.reset();
            return;
        }
        const auto target = (*inputs.SceneTextures)->SceneColorTexture;
        const auto depth = (*inputs.SceneTextures)->SceneDepthTexture;
        const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(view);
        if (!target || !depth || target->Desc.NumSamples != 1 || depth->Desc.NumSamples != 1 ||
            !EnumHasAnyFlags(target->Desc.Flags, TexCreate_RenderTargetable) ||
            !EnumHasAnyFlags(depth->Desc.Flags, TexCreate_DepthStencilTargetable) ||
            target->Desc.Extent != depth->Desc.Extent ||
            rect.Min.X < 0 || rect.Min.Y < 0 || rect.Width() <= 0 || rect.Height() <= 0 ||
            rect.Max.X > target->Desc.Extent.X || rect.Max.Y > target->Desc.Extent.Y)
        {
            fail(scope, FFailure::UnsupportedView);
            scope->currentRT.reset();
            return;
        }
        if (!frame->visible || frame->geometry->packed.IsEmpty())
        {
            return; // Hidden/explicit empty never reuse previous geometry.
        }
        if (!frame->geometry->buffer)
        {
            fail(scope, FFailure::ResourceFailure);
            scope->currentRT.reset();
            return;
        }
        // Compose in double before narrowing, preserving full affine basis/
        // units/shear and large-world camera-relative translation.
        auto translated = frame->localToWorld;
        const auto preView = view.ViewMatrices.GetPreViewTranslation();
        for (auto axis = 0; axis < 3; ++axis)
        {
            translated.M[3][axis] += preView[axis];
        }
        auto matrix = FMatrix44f(translated);
        for (auto row = 0; row < 4; ++row)
        {
            for (auto column = 0; column < 4; ++column)
            {
                if (!FMath::IsFinite(matrix.M[row][column]))
                {
                    fail(scope, FFailure::InvalidTransform);
                    scope->currentRT.reset();
                    return;
                }
            }
        }
        auto shader = TShaderRef<FLibraGpuRibbonMaterialPS>{};
        if (!scope->material->isColorPreview())
        {
            shader = scope->material->shaderMap->GetShader<FLibraGpuRibbonMaterialPS>();
            if (!shader.IsValid())
            {
                fail(scope, FFailure::MissingShader);
                scope->currentRT.reset();
                return;
            }
        }
        const auto shaderMap = GetGlobalShaderMap(view.GetFeatureLevel());
        if (!shaderMap || !shaderMap->HasShader(&FLibraCpuRibbonSceneVS::StaticType, 0))
        {
            fail(scope, FFailure::MissingShader);
            scope->currentRT.reset();
            return;
        }
        const auto vertexShader = TShaderMapRef<FLibraCpuRibbonSceneVS>(shaderMap);
#if WITH_EDITOR
        auto previewShader = TShaderRef<FLibraCpuRibbonPreviewPS>{};
        if (scope->material->isColorPreview())
        {
            if (!shaderMap->HasShader(&FLibraCpuRibbonPreviewPS::StaticType, 0))
            {
                fail(scope, FFailure::MissingShader);
                scope->currentRT.reset();
                return;
            }
            previewShader = shaderMap->GetShader<FLibraCpuRibbonPreviewPS>();
        }
#endif
        auto pixelReady = false;
#if WITH_EDITOR
        if (scope->material->isColorPreview())
        {
            pixelReady = previewShader.IsValid() && previewShader.GetPixelShader(false);
        }
        else
#endif
        {
            pixelReady = shader.IsValid() && shader.GetPixelShader(false);
        }
        if (!vertexShader.GetVertexShader(false) || !pixelReady)
        {
            fail(scope, FFailure::MissingShader);
            scope->currentRT.reset();
            return;
        }
        const auto projection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
        // Conservative bounds avoid silently clipping float-overflow positions.
        // Use the full affine matrix, not TRS decomposition or implicit basis.
        auto bound = FVector3d::ZeroVector;
        for (auto axis = 0; axis < 3; ++axis)
        {
            bound[axis] = FMath::Abs(double(matrix.M[3][axis]));
            for (auto component = 0; component < 3; ++component)
            {
                bound[axis] += FMath::Abs(double(matrix.M[component][axis])) *
                    frame->geometry->maxAbsPosition[component];
            }
        }
        for (auto column = 0; column < 4; ++column)
        {
            auto limit = FMath::Abs(double(projection.M[3][column]));
            for (auto row = 0; row < 3; ++row)
            {
                limit += FMath::Abs(double(projection.M[row][column])) * bound[row];
            }
            if (!FMath::IsFinite(limit) || limit > double(MAX_flt) / 4 ||
                bound.GetMax() > double(MAX_flt) / 4)
            {
                fail(scope, FFailure::InvalidTransform);
                scope->currentRT.reset();
                return;
            }
        }
        auto parameters = graph.AllocParameters<FRasterParameters>();
        parameters->VS.Geometry = graph.CreateSRV(graph.RegisterExternalBuffer(frame->geometry->buffer));
        parameters->VS.TranslatedLocalToWorld = matrix;
        parameters->VS.ViewProjection = projection;
        parameters->PS.View = view.ViewUniformBuffer;
        parameters->RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
        parameters->RenderTargets.DepthStencil = FDepthStencilBinding(depth,
            ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction,
            FExclusiveDepthStencil::DepthRead_StencilNop);
        graph.AddPass(RDG_EVENT_NAME("LibraCpu.PrivateDirectRibbon"), parameters,
            ERDGPassFlags::Raster | ERDGPassFlags::NeverParallel,
            [scope, frame, parameters, vertexShader, shader, rect, &view
#if WITH_EDITOR
                , previewShader
#endif
            ](FRHICommandList& commands)
            {
                if (!drawable(scope, frame))
                {
                    return;
                }
                if (!commands.GetGPUMask().HasSingleIndex() ||
                    !scope->material->canDraw(view.GetFeatureLevel()))
                {
                    fail(scope, FFailure::MaterialChanged);
                    return;
                }
                const auto fence = RHICreateGPUFence(TEXT("LibraCpu.DirectRibbonDraw"));
                if (!fence)
                {
                    fail(scope, FFailure::ResourceFailure);
                    return;
                }
                FGraphicsPipelineStateInitializer pipeline;
                commands.ApplyCachedRenderTargets(pipeline);
                pipeline.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
                const auto mirrored = frame->localToWorld.Determinant() < 0;
                pipeline.RasterizerState = scope->material->twoSided ?
                    TStaticRasterizerState<FM_Solid, CM_None>::GetRHI() : mirrored ?
                    TStaticRasterizerState<FM_Solid, CM_CCW>::GetRHI() :
                    TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI();
                pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
#if WITH_EDITOR
                pipeline.BoundShaderState.PixelShaderRHI = scope->material->isColorPreview() ?
                    previewShader.GetPixelShader() : shader.GetPixelShader();
#else
                pipeline.BoundShaderState.PixelShaderRHI = shader.GetPixelShader();
#endif
                pipeline.PrimitiveType = PT_TriangleList;
                SetGraphicsPipelineState(commands, pipeline, 0);
                commands.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
                SetShaderParameters(commands, vertexShader, vertexShader.GetVertexShader(), parameters->VS);
#if WITH_EDITOR
                if (scope->material->isColorPreview())
                {
                    auto previewParameters = FLibraCpuRibbonPreviewPS::FParameters{};
                    previewParameters.View = parameters->PS.View;
                    SetShaderParameters(commands, previewShader, previewShader.GetPixelShader(), previewParameters);
                }
                else
#endif
                {
                    SetShaderParametersMixedPS(commands, shader, parameters->PS, view,
                        scope->material->proxy, *scope->material->resource);
                }
                if (drawable(scope, frame))
                {
                    commands.SetStreamSource(0, nullptr, 0);
                    commands.DrawPrimitive(0, frame->geometry->packed.Num() / 9, 1);
                    scope->recorded.store(frame->serial);
                }
                frame->latestFence = fence;
                commands.WriteGPUFence(fence);
            });
    }

    class FExtension final : public FSceneViewExtensionBase
    {
    public:
        explicit FExtension(const FAutoRegister& registration) : FSceneViewExtensionBase(registration) {}
        void SetupViewFamily(FSceneViewFamily& family) override
        {
            check(IsInGameThread());
            if (!family.EngineShowFlags.PostProcessing || family.EngineShowFlags.PathTracing)
            {
                for (const auto& weak : storage().gtScopes)
                {
                    const auto scope = weak.Pin();
                    if (scope && scope->live.load() && targetsScene(scope->targetScene, family.Scene))
                    {
                        auto ignored = FString{};
                        reject(scope, FFailure::UnsupportedView, ignored);
                    }
                }
            }
        }
        void SetupView(FSceneViewFamily&, FSceneView&) override {}
        void BeginRenderViewFamily(FSceneViewFamily&) override {}
        void PrePostProcessPass_RenderThread(FRDGBuilder& graph, const FSceneView& view,
            const FPostProcessingInputs& inputs) override
        {
            check(IsInRenderingThread());
            for (const auto& weak : storage().rtScopes)
            {
                const auto scope = weak.Pin();
                // Unrelated scenes pass through without allocating/copying/
                // replacing SceneColor, and without failing the target scope.
                if (scope && scope->live.load() && view.Family &&
                    targetsScene(scope->targetScene, view.Family->Scene))
                {
                    addPass(graph, view, inputs, scope);
                }
            }
        }
    };

    static FFailure checkAdmission(FPhase phase, bool live, bool epochCurrent,
        uint64 serial, uint64 admitted, uint32 pending)
    {
        if (!live || !epochCurrent || phase == FPhase::Failed || phase == FPhase::Stopped)
        {
            return FFailure::Revoked;
        }
        if (serial == 0 || serial <= admitted)
        {
            return FFailure::NonMonotonicFrame;
        }
        if (pending >= LibraPrivateCpuRibbonSceneLimits::MaximumPendingFramesPerScope)
        {
            return FFailure::BudgetExceeded;
        }
        return FFailure::None; // Includes Initializing, without shader-success claim.
    }
    static std::shared_ptr<FFrame> makeFrame(const std::shared_ptr<FGeometry>& geometry,
        const std::shared_ptr<FMaterialLease>& material, const std::shared_ptr<FBudget>& budget,
        const FMatrix& transform, bool visible, uint64 serial)
    {
        const auto frame = std::make_shared<FFrame>();
        frame->budget = budget;
        frame->material = material;
        frame->geometry = geometry;
        frame->localToWorld = transform;
        frame->visible = visible;
        frame->serial = serial;
        return frame;
    }
    static std::shared_ptr<FGeometry> copyGeometry(TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices,
        TConstArrayView<uint32> indices)
    {
        const auto geometry = std::make_shared<FGeometry>();
        geometry->packed.Reserve(indices.Num() * 3);
        for (const auto index : indices)
        {
            const auto& vertex = vertices[index];
            for (auto axis = 0; axis < 3; ++axis)
            {
                geometry->maxAbsPosition[axis] = FMath::Max(geometry->maxAbsPosition[axis],
                    FMath::Abs(double(vertex.Position[axis])));
            }
            geometry->packed.Emplace(vertex.Position.X, vertex.Position.Y, vertex.Position.Z, vertex.UV0.X);
            geometry->packed.Add(vertex.Color);
            geometry->packed.Emplace(vertex.UV0.Y, 0, 0, 0);
        }
        return geometry;
    }
    static bool admit(const FLibraPrivateCpuRibbonSceneHandle& scope,
        const std::shared_ptr<FGeometry>& geometry, const FMatrix& transform,
        bool visible, uint64 serial, FString& error)
    {
        const auto world = scope ? scope->world.Get() : nullptr;
        if (!IsValid(world) || !targetsScene(scope->targetScene, world->Scene))
        {
            return reject(scope, FFailure::InvalidScene, error);
        }
        if (!scope || !scope->live.load() || !scope->material->matchesGT())
        {
            return reject(scope, FFailure::Revoked, error);
        }
        if (!validTransform(transform))
        {
            return reject(scope, FFailure::InvalidTransform, error);
        }
        const auto admission = checkAdmission(scope->phase.load(), scope->live.load(),
            scope->material->current(), serial, scope->admitted.load(), scope->pending.load());
        if (admission != FFailure::None)
        {
            return reject(scope, admission, error);
        }
        const auto ticket = reserve(storage().frameCount, LibraPrivateCpuRibbonSceneLimits::MaximumPhysicalFrames);
        if (!ticket)
        {
            return reject(scope, FFailure::BudgetExceeded, error);
        }
        auto frame = std::shared_ptr<FFrame>{};
        try
        {
            frame = makeFrame(geometry, scope->material, ticket, transform, visible, serial);
        }
        catch (...)
        {
            return reject(scope, FFailure::ResourceFailure, error);
        }
        scope->pending.fetch_add(1);
        // GT may run a frame ahead of RT. Do not invalidate the current RT
        // frontier just because a later valid update was queued on GT.
        // Failure/revoke closes live immediately; publication advances on RT.
        scope->admitted.store(serial);
        scope->latestGT = frame;
        ENQUEUE_RENDER_COMMAND(LibraCpuRibbonFrame)(
            [scope, frame](FRHICommandListImmediate& commands)
            {
                scope->pending.fetch_sub(1);
                if (!scope->live.load() || !scope->material->current())
                {
                    scope->currentRT.reset();
                    return;
                }
                if (!frame->geometry->packed.IsEmpty() && !frame->geometry->buffer)
                {
                    const auto fence = RHICreateGPUFence(TEXT("LibraCpu.DirectRibbonUpload"));
                    if (!fence || !commands.GetGPUMask().HasSingleIndex())
                    {
                        fail(scope, FFailure::ResourceFailure);
                        scope->currentRT.reset();
                        return;
                    }
                    // Set before recording, so an incomplete recording cannot
                    // release a cohort as if no GPU work had been submitted.
                    frame->latestFence = fence;
                    FRDGBuilder graph(commands);
                    const auto& packed = frame->geometry->packed;
                    const auto buffer = CreateStructuredBuffer(graph, TEXT("LibraCpu.DirectRibbonVertices"),
                        sizeof(FVector4f), packed.Num(), packed.GetData(),
                        packed.Num() * sizeof(FVector4f), ERDGInitialDataFlags::None);
                    graph.QueueBufferExtraction(buffer, &frame->geometry->buffer);
                    graph.Execute();
                    commands.WriteGPUFence(fence);
                }
                if (scope->live.load() && frame->serial > scope->publishedRT.load() &&
                    scope->material->current())
                {
                    scope->publishedRT.store(frame->serial);
                    scope->currentRT = frame;
                }
            });
        error.Reset();
        return true;
    }
    static void worldCleanup(UWorld* world, bool, bool)
    {
        check(IsInGameThread());
        for (const auto& weak : storage().gtScopes)
        {
            const auto scope = weak.Pin();
            if (scope && scope->worldKey == world)
            {
                RevokePrivateCpuRibbonApprovalEpoch(scope->material->approval.Epoch);
            }
        }
    }
    void startup()
    {
        check(IsInGameThread());
        storage().startedGT = true;
        storage().cleanup = FWorldDelegates::OnWorldCleanup.AddStatic(&worldCleanup);
        storage().endFrame = FCoreDelegates::OnEndFrameRT.AddStatic(&poll);
    }
    void shutdown()
    {
        check(IsInGameThread());
        storage().startedGT = false;
        FWorldDelegates::OnWorldCleanup.Remove(storage().cleanup);
        for (const auto& weak : storage().gtScopes)
        {
            StopPrivateCpuRibbonScene(weak.Pin());
        }
        storage().extension.Reset();
        ENQUEUE_RENDER_COMMAND(LibraCpuRibbonShutdown)(
            [](FRHICommandListImmediate&)
            {
                FCoreDelegates::OnEndFrameRT.Remove(storage().endFrame);
                for (auto& weak : storage().rtScopes)
                {
                    weak.Reset();
                }
                poll();
                const auto lock = std::lock_guard<std::mutex>(storage().mutex);
                storage().closingRT = true;
                for (auto& slot : storage().retired)
                {
                    if (slot)
                    {
                        quarantine(std::move(*slot));
                        slot.reset();
                    }
                }
            });
    }
}

std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch> CreatePrivateCpuRibbonApprovalEpoch(uint64 revision)
{
    check(IsInGameThread());
    if (revision == 0 || !LibraCpuDirect::storage().startedGT)
    {
        return {};
    }
    try
    {
        // Keep the shared control block/deleter in this module.
        return std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>(
            new FLibraPrivateCpuRibbonApprovalEpoch(revision));
    }
    catch (...)
    {
        return {};
    }
}

void RevokePrivateCpuRibbonApprovalEpoch(const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch)
{
    check(IsInGameThread());
    if (!epoch)
    {
        return;
    }
    epoch->revisionValue.store(0, std::memory_order_release);
    for (const auto& weak : LibraCpuDirect::storage().gtScopes)
    {
        const auto scope = weak.Pin();
        if (scope && scope->material->approval.Epoch == epoch)
        {
            LibraCpuDirect::fail(scope, ELibraPrivateCpuRibbonSceneFailure::Revoked);
            scope->latestGT.reset();
            LibraCpuDirect::clearRT(scope);
        }
    }
}

void RevokePrivateCpuRibbonApprovalsFor(const UObject* object)
{
    check(IsInGameThread());
    for (const auto& weak : LibraCpuDirect::storage().gtScopes)
    {
        const auto scope = weak.Pin();
        if (!scope)
        {
            continue;
        }
        const auto& lease = *scope->material;
        auto matches = false;
        for (auto owner = object; owner && !matches; owner = owner->GetOuter())
        {
            matches = owner == lease.source.Get() || owner == lease.project.Get() ||
                owner == lease.authority.Get() || owner == lease.material.Get();
#if WITH_EDITOR
            matches = matches || owner == lease.previewSource.Get() || owner == lease.previewProject.Get();
#endif
            for (const auto& texture : lease.textures)
            {
                matches = matches || owner == texture.Get();
            }
        }
        if (matches)
        {
            RevokePrivateCpuRibbonApprovalEpoch(lease.approval.Epoch);
        }
    }
}

#if WITH_EDITOR
void RevokeAllPrivateCpuRibbonColorPreviews()
{
    check(IsInGameThread());
    for (const auto& weak : LibraCpuDirect::storage().gtScopes)
    {
        const auto scope = weak.Pin();
        if (scope && scope->material && scope->material->isColorPreview())
        {
            RevokePrivateCpuRibbonApprovalEpoch(scope->material->approval.Epoch);
        }
    }
}

FLibraPrivateCpuRibbonSceneHandle BeginPrivateCpuRibbonColorPreview(UWorld* world,
    UObject* source, UObject* project, const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch,
    uint64 revision, FString& error)
{
    check(IsInGameThread());
    using namespace LibraCpuDirect;
    if (!storage().startedGT || !GIsEditor || !GEngine || !GEngine->ViewExtensions.IsValid() ||
        !IsValid(world) || world->WorldType != EWorldType::PIE || !world->Scene ||
        world->GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
        GNumExplicitGPUsForRendering != 1 || !IsValid(source) || !IsValid(project) ||
        !epoch || revision == 0 || epoch->GetRevision() != revision)
    {
        error = TEXT("CPU Ribbon color-only preview requires an explicit PIE scene, live source/project and CPU epoch.");
        return {};
    }
    auto& slots = storage().gtScopes;
    auto slot = SIZE_T{};
    while (slot < slots.size() && slots[slot].IsValid())
    {
        ++slot;
    }
    const auto ticket = reserve(storage().scopeCount, LibraPrivateCpuRibbonSceneLimits::MaximumScopes);
    if (slot == slots.size() || !ticket)
    {
        error = TEXT("Private CPU Ribbon scope budget exhausted.");
        return {};
    }
    const auto lease = std::make_shared<FMaterialLease>();
    lease->scopeBudget = ticket;
    lease->colorPreview = true;
    lease->previewSource = source;
    lease->previewProject = project;
    lease->approval.Epoch = epoch;
    lease->approval.Revision = revision;
    lease->twoSided = true;
    if (!storage().extension)
    {
        storage().extension = FSceneViewExtensions::NewExtension<FExtension>();
    }
    const auto scope = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
    scope->world = world;
    scope->worldKey = world;
    scope->targetScene = world->Scene;
    scope->material = lease;
    slots[slot] = scope;
    const auto level = world->GetFeatureLevel();
    ENQUEUE_RENDER_COMMAND(LibraCpuRibbonPreviewBegin)(
        [scope, slot, level](FRHICommandListImmediate&)
        {
            storage().rtScopes[slot] = scope;
            const auto shaderMap = GetGlobalShaderMap(level);
            auto ready = shaderMap &&
                shaderMap->HasShader(&FLibraCpuRibbonSceneVS::StaticType, 0) &&
                shaderMap->HasShader(&FLibraCpuRibbonPreviewPS::StaticType, 0);
            if (ready)
            {
                const auto vertexShader = TShaderMapRef<FLibraCpuRibbonSceneVS>(shaderMap);
                const auto pixelShader = TShaderMapRef<FLibraCpuRibbonPreviewPS>(shaderMap);
                ready = vertexShader.GetVertexShader(false) && pixelShader.GetPixelShader(false);
            }
            completeInitialization(scope, ready ? FFailure::None : FFailure::MissingShader);
        });
    error.Reset();
    return scope;
}
#endif

FLibraPrivateCpuRibbonSceneHandle BeginPrivateCpuRibbonScene(UWorld* world,
    const FLibraPrivateCpuRibbonMaterialApproval& approval, FString& error)
{
    check(IsInGameThread());
    using namespace LibraCpuDirect;
    if (!storage().startedGT || !GEngine || !GEngine->ViewExtensions.IsValid() ||
        GIsEditor || !FPlatformProperties::RequiresCookedData() ||
        GNumExplicitGPUsForRendering != 1 || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 ||
        approval.HostAdmission != ELibraPrivateCpuRibbonHostAdmission::TrustedImmutableCookedV1)
    {
        error = TEXT("Private CPU Ribbon needs explicit trusted immutable cooked host admission; Editor/PIE/multi-GPU are unsupported.");
        return {};
    }
    const auto material = Cast<UMaterial>(approval.Material);
    if (!IsValid(world) || !world->Scene || world->GetFeatureLevel() < ERHIFeatureLevel::SM5 ||
        !IsValid(approval.SourceOwner) ||
        !IsValid(approval.ProjectAuthority) || !IsValid(approval.Authority) || !IsValid(material) ||
        !approval.ProjectId.IsValid() || !approval.MaterialResourceId.IsValid() ||
        !approval.MaterialStateId.IsValid() || material->StateId != approval.MaterialStateId ||
        material->GetPathName() != approval.BindingValue ||
        !supportedContract(approval.Contract) ||
        !validDigest(approval.ApprovedArtifactSha256) ||
        !approval.Epoch || approval.Revision == 0 || approval.Epoch->GetRevision() != approval.Revision ||
        material->MaterialDomain != MD_Surface || material->GetBlendMode() != BLEND_Translucent ||
        !material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) ||
        !approval.SourceOwner->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !approval.ProjectAuthority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !approval.Authority->GetOutermost()->HasAnyPackageFlags(PKG_Cooked) ||
        !material->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))
    {
        error = TEXT("Invalid independent CPU artifact/material/host approval or explicit target scene.");
        return {};
    }
    auto& slots = storage().gtScopes;
    auto slot = SIZE_T{};
    while (slot < slots.size() && slots[slot].IsValid())
    {
        ++slot;
    }
    const auto ticket = reserve(storage().scopeCount, LibraPrivateCpuRibbonSceneLimits::MaximumScopes);
    if (slot == slots.size() || !ticket)
    {
        error = TEXT("Private CPU Ribbon scope budget exhausted.");
        return {};
    }
    // Always release the native material resource/shader-map pin on RT.
    const auto lease = std::shared_ptr<FMaterialLease>(new FMaterialLease(), [](FMaterialLease* value)
    {
        if (IsInRenderingThread())
        {
            delete value;
        }
        else
        {
            ENQUEUE_RENDER_COMMAND(LibraCpuRibbonMaterialRelease)(
                [value](FRHICommandListImmediate&) { delete value; });
        }
    });
    lease->scopeBudget = ticket;
    lease->approval = approval;
    lease->source.Reset(approval.SourceOwner);
    lease->project.Reset(approval.ProjectAuthority);
    lease->authority.Reset(approval.Authority);
    lease->material.Reset(material);
    lease->proxy = material->GetRenderProxy();
    lease->twoSided = material->IsTwoSided();
    auto textures = TArray<UTexture*>{};
    material->GetUsedTextures(textures);
    if (!lease->proxy || textures.Num() > 64)
    {
        error = TEXT("Unsupported CPU material proxy/dependency count.");
        return {};
    }
    for (const auto texture : textures)
    {
        const auto image = Cast<UTexture2D>(texture);
        if (!IsValid(image) || image->VirtualTextureStreaming || !image->GetResource() ||
            !image->GetOutermost()->HasAnyPackageFlags(PKG_Cooked))
        {
            error = TEXT("CPU material needs initialized cooked Texture2D dependencies; no substitutes.");
            return {};
        }
        lease->textures.Emplace(image);
    }
    if (!storage().extension)
    {
        // Plugin startup may precede GEngine. UE's registration requires a
        // live engine/ViewExtensions; register lazily after explicit admission.
        storage().extension = FSceneViewExtensions::NewExtension<FExtension>();
    }
    const auto scope = MakeShared<FLibraPrivateCpuRibbonScene, ESPMode::ThreadSafe>();
    scope->world = world;
    scope->worldKey = world;
    scope->targetScene = world->Scene;
    scope->material = lease;
    slots[slot] = scope;
    const auto level = world->GetFeatureLevel();
    ENQUEUE_RENDER_COMMAND(LibraCpuRibbonBegin)(
        [scope, slot, level](FRHICommandListImmediate& commands)
        {
            storage().rtScopes[slot] = scope;
            if (!scope->live.load() || !scope->material->current())
            {
                fail(scope, FFailure::Revoked);
                return;
            }
            completeInitialization(scope, scope->material->capture(commands, level));
        });
    error.Reset();
    return scope;
}

bool SubmitPrivateCpuRibbonScene(const FLibraPrivateCpuRibbonSceneHandle& scope,
    TConstArrayView<FLibraPrivateCpuRibbonSceneVertex> vertices, TConstArrayView<uint32> indices,
    const FMatrix& matrix, bool visible, uint64 serial, FString& error)
{
    check(IsInGameThread());
    using namespace LibraCpuDirect;
    if (!validGeometry(vertices, indices))
    {
        return reject(scope, FFailure::InvalidGeometry, error);
    }
    auto geometry = std::shared_ptr<FGeometry>{};
    try
    {
        geometry = copyGeometry(vertices, indices);
    }
    catch (...)
    {
        return reject(scope, FFailure::ResourceFailure, error);
    }
    return admit(scope, geometry, matrix, visible, serial, error);
}

bool SetPrivateCpuRibbonScenePresentation(const FLibraPrivateCpuRibbonSceneHandle& scope,
    const FMatrix& matrix, bool visible, uint64 serial, FString& error)
{
    check(IsInGameThread());
    using namespace LibraCpuDirect;
    if (!scope || !scope->latestGT)
    {
        return reject(scope, FFailure::MissingGeometry, error);
    }
    const auto geometry = scope->latestGT->geometry;
    return admit(scope, geometry, matrix, visible, serial, error);
}

void StopPrivateCpuRibbonScene(const FLibraPrivateCpuRibbonSceneHandle& scope)
{
    check(IsInGameThread());
    if (!scope)
    {
        return;
    }
    RevokePrivateCpuRibbonApprovalEpoch(scope->material->approval.Epoch);
    for (const auto& weak : LibraCpuDirect::storage().gtScopes)
    {
        const auto related = weak.Pin();
        if (related && related->material->approval.Epoch == scope->material->approval.Epoch &&
            related->failure.load() == ELibraPrivateCpuRibbonSceneFailure::Revoked)
        {
            related->phase.store(ELibraPrivateCpuRibbonScenePhase::Stopped);
        }
    }
}

FLibraPrivateCpuRibbonSceneStatus GetPrivateCpuRibbonSceneStatus(
    const FLibraPrivateCpuRibbonSceneHandle& scope)
{
    check(IsInGameThread());
    auto result = FLibraPrivateCpuRibbonSceneStatus{};
    if (scope)
    {
        const auto world = scope->world.Get();
        if (scope->live.load() && (!IsValid(world) ||
            !LibraCpuDirect::targetsScene(scope->targetScene, world->Scene)))
        {
            auto ignored = FString{};
            LibraCpuDirect::reject(scope, ELibraPrivateCpuRibbonSceneFailure::InvalidScene, ignored);
        }
        else if (scope->live.load() && !scope->material->matchesGT())
        {
            auto ignored = FString{};
            LibraCpuDirect::reject(scope, ELibraPrivateCpuRibbonSceneFailure::Revoked, ignored);
        }
        result.Phase = scope->phase.load();
        result.Failure = scope->failure.load();
        result.LastAdmittedFrameSerial = scope->admitted.load();
        result.LastRecordedDrawFrameSerial = scope->recorded.load();
        if (result.Phase == ELibraPrivateCpuRibbonScenePhase::Failed)
        {
            result.Error = LibraCpuDirect::failureText(result.Failure);
        }
    }
    return result;
}

#if WITH_DEV_AUTOMATION_TESTS
#include "LibraPrivateCpuRibbonSceneTests.inc"
#endif
