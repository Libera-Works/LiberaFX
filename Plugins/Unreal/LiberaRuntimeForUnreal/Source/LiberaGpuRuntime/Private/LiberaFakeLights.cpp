// The fake lights of all effects, drawn for each view after its opaque things (LiberaFakeLights.h). The hook is the renderer's own
// PostOpaque one: before translucent things in the deferred and the forward renderer and in the mobile deferred one of several passes.
#include "Render/LiberaFakeLights.h"
#include "Render/LiberaRenderViewTokens.h"
#include "LiberaGpuSceneColour.h"

#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "EngineModule.h"
#include "GlobalShader.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "SceneRenderTargetParameters.h"
#include "SceneUtils.h"
#include "SceneView.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "liberafx/engine/Renderer/LbFakeLight.h"

#include <atomic>

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaFakeLightParameters, )
    // Generated from Core/Shared/Shaders/FakeLight (fake-light).
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaFakeLightLights)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaFakeLightSceneDepth)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaFakeLightSceneNormal)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaFakeLightPicture)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaFakeLightSmallNormal)
    SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, LiberaFakeLightSum)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightScreen)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightSmall)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightUnproject)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightDepthRead)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightOptions)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLiberaFakeLightRowsParameters, )
    // Generated from Core/Shared/Shaders/FakeLightRows (fake-light-rows).
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, LiberaFakeLightRowsOutputs)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, LiberaFakeLightRowsLights)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaFakeLightRowsCounts)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightRowsToCamera0)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightRowsToCamera1)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightRowsToCamera2)
    SHADER_PARAMETER(FUintVector4, LiberaFakeLightRowsSlots)
    SHADER_PARAMETER(FUintVector4, LiberaFakeLightRowsRows)
    SHADER_PARAMETER(FVector4f, LiberaFakeLightRowsScale)
END_SHADER_PARAMETER_STRUCT()

namespace LiberaFakeLights
{
bool Supported(EShaderPlatform platform) { return !IsOpenGLPlatform(platform); }

const char* Unsupported(EShaderPlatform platform, ERHIFeatureLevel::Type level)
{
    if (!Supported(platform)) return "this graphics interface cannot draw them.";
    const auto forward = level == ERHIFeatureLevel::ES3_1 ? !IsMobileDeferredShadingEnabled(platform) : IsForwardShadingEnabled(platform);
    // Measured in 5.9: the depth of the scene, and each sample of it, reads 0 at the renderer's hook.
    if (forward && GetDefaultAntiAliasingMethod(level) == AAM_MSAA && GetDefaultMSAACount(level) > 1) return "the renderer cannot draw them while MSAA is on.";
    return nullptr;
}
}

#define LIBERA_FAKE_LIGHT_SHADER(ClassName, Entry, Stage) \
class ClassName final : public FGlobalShader \
{ \
public: \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    using FParameters = FLiberaFakeLightParameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { \
        return LiberaFakeLights::Supported(parameters.Platform); \
    } \
}; \
IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaFakeLight.usf", Entry, Stage);
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightNormalsVS, "NormalsVS", SF_Vertex)
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightNormalsPS, "NormalsPS", SF_Pixel)
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightLightVS, "LightVS", SF_Vertex)
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightLightPS, "LightPS", SF_Pixel)
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightResolveVS, "ResolveVS", SF_Vertex)
LIBERA_FAKE_LIGHT_SHADER(FLiberaFakeLightResolvePS, "ResolvePS", SF_Pixel)
#undef LIBERA_FAKE_LIGHT_SHADER

#define LIBERA_FAKE_LIGHT_ROWS_SHADER(ClassName, Entry) \
class ClassName final : public FGlobalShader \
{ \
public: \
    DECLARE_GLOBAL_SHADER(ClassName); \
    SHADER_USE_PARAMETER_STRUCT(ClassName, FGlobalShader); \
    using FParameters = FLiberaFakeLightRowsParameters; \
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters) \
    { \
        return LiberaFakeLights::Supported(parameters.Platform); \
    } \
}; \
IMPLEMENT_GLOBAL_SHADER(ClassName, "/LiberaGpu/Private/LiberaFakeLightRows.usf", Entry, SF_Compute);
LIBERA_FAKE_LIGHT_ROWS_SHADER(FLiberaFakeLightCollectCS, "Collect")
LIBERA_FAKE_LIGHT_ROWS_SHADER(FLiberaFakeLightFinishCS, "Finish")
#undef LIBERA_FAKE_LIGHT_ROWS_SHADER

// With lights of GPU particles the passes draw as many vertices as the compute passes counted.
BEGIN_SHADER_PARAMETER_STRUCT(FLiberaFakeLightDrawParameters, )
    SHADER_PARAMETER_STRUCT_INCLUDE(FLiberaFakeLightParameters, Pass)
    RDG_BUFFER_ACCESS(Arguments, ERHIAccess::IndirectArgs)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

namespace LiberaFakeLights
{
namespace
{
constexpr uint32 kLbFakeLightForgetFrames = 120; // a view that was not drawn for so long

struct FShown
{
    FSceneInterface* Scene = nullptr;
    double UnitsPerMetre = 100;
    std::vector<liberafx::draw::Light> Lights;
    FRowSourceRef Rows; // of GPU particles, instead of Lights
    FRowView RowView;
    TRefCountPtr<FRDGPooledBuffer> KeptRows;
    FBox Box = FBox(ForceInit);
    FPrimitiveComponentId View, Lod;
};

// The rows of GPU particles that a view sees, and the arguments of its draws.
struct FSeenRows
{
    FRows Rows;
    double Units = 100;
};

struct FSeenView
{
    uint32 Step = 0; // n of its last picture, 0: it sees no light
    uint32 Frame = 0;
    const FSceneInterface* Scene = nullptr; // compared, never read
    int32 Player = INDEX_NONE;              // the controller id of a local player
};

// Render thread.
TMap<uint64, FShown> GLiberaFakeLightSets;
FDelegateHandle GLiberaFakeLightCallback;
// Written by the render thread, read by the game thread too.
FCriticalSection GLiberaFakeLightLock;
TMap<uint32, FSeenView> GLiberaFakeLightViews;
std::atomic<int64> GLiberaFakeLightPasses{0};
std::atomic<double> GLiberaFakeLightResolution{0};
uint64 GLiberaFakeLightNext = 0; // game thread
// Render thread: of the view that is drawn, kept for the next.
std::vector<float> GLiberaFakeLightRows;
TArray<FSeenRows> GLiberaFakeLightSeenRows;

template <typename VertexShader, typename PixelShader>
void AddFakeLightPass(FRDGBuilder& graph, const TCHAR* name, const FGlobalShaderMap* shaders, FLiberaFakeLightDrawParameters* parameters,
    const FIntRect& rect, uint32 vertices, FRHIBlendState* blend, FRHIRasterizerState* sides)
{
    const TShaderMapRef<VertexShader> vertexShader(shaders);
    const TShaderMapRef<PixelShader> pixelShader(shaders);
    const auto arguments = vertices == 3 ? 32u : 16u; // FakeLightRows.shader.json, Counts
    graph.AddPass(RDG_EVENT_NAME("Libera.FakeLight.%s", name), parameters, ERDGPassFlags::Raster,
        [parameters, vertexShader, pixelShader, rect, vertices, arguments, blend, sides](FRHICommandList& commands)
        {
            FGraphicsPipelineStateInitializer pipeline;
            commands.ApplyCachedRenderTargets(pipeline);
            pipeline.BlendState = blend;
            pipeline.RasterizerState = sides;
            pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
            pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
            pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
            pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
            pipeline.PrimitiveType = PT_TriangleList;
            SetGraphicsPipelineState(commands, pipeline, 0);
            commands.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
            SetShaderParameters(commands, vertexShader, vertexShader.GetVertexShader(), parameters->Pass);
            SetShaderParameters(commands, pixelShader, pixelShader.GetPixelShader(), parameters->Pass);
            commands.SetStreamSource(0, nullptr, 0);
            if (parameters->Arguments) commands.DrawPrimitiveIndirect(parameters->Arguments->GetIndirectRHICallBuffer(), arguments);
            else commands.DrawPrimitive(0, vertices / 3, 1);
        });
    GLiberaFakeLightPasses.fetch_add(1, std::memory_order_relaxed);
}

// The lights that the view sees, 2 float4 each (FakeLight.shader.json), in its own space: x right, y up, z forward.
void CollectFakeLights(const FSceneView& view, const FMatrix& toView, std::vector<float>& rows, bool& limit, double& units,
    FRDGBuilder& graph, TArray<FSeenRows>& seen)
{
    auto lanes = std::array<double, 12>{};
    for (auto lane = 0; lane < 12; ++lane) lanes[lane] = toView.M[lane % 4][lane / 4];
    for (auto& item : GLiberaFakeLightSets)
    {
        auto& set = item.Value;
        if ((set.Lights.empty() && !set.Rows.IsValid()) || set.Scene != view.Family->Scene || !LiberaRenderViews::Draws(view, set.View) ||
            !LiberaRenderViews::Draws(view, set.Lod)) continue;
        if (set.Rows.IsValid())
        {
            if (set.Box.IsValid && !view.ViewFrustum.IntersectBox(set.Box.GetCenter(), set.Box.GetExtent())) continue;
            auto source = FSeenRows{};
            if (!set.Rows->Rows(graph, set.RowView, set.KeptRows, source.Rows) || !source.Rows.Outputs) continue;
            source.Units = units = set.UnitsPerMetre;
            seen.Add(source);
            continue;
        }
        units = set.UnitsPerMetre;
        liberafx::draw::addFakeLights(set.Lights.data(), set.Lights.size(), lanes, set.UnitsPerMetre, rows, limit);
    }
}

// The living lights of GPU particles behind the count lights that the CPU wrote, and the arguments of every draw.
FRDGBufferRef AddRowPasses(FRDGBuilder& graph, const FGlobalShaderMap* shaders, const FMatrix& toView, const TArray<FSeenRows>& seen,
    FRDGBufferRef lights, uint32 count, uint32 capacity)
{
    auto start = TStaticArray<uint32, 12>(InPlace, 0u);
    start[0] = count;
    auto* counts = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 12), TEXT("Libera.FakeLight.Counts"));
    graph.QueueBufferUpload(counts, start.GetData(), 12 * sizeof(uint32));
    const auto run = [&](const auto& shader, const TCHAR* name, const FSeenRows& source, uint32 groups)
    {
        const auto m = source.Rows.ToWorld * toView;
        const auto row = [&m](int32 axis) { return FVector4f(FVector4(m.M[0][axis], m.M[1][axis], m.M[2][axis], m.M[3][axis])); };
        auto* parameters = graph.AllocParameters<FLiberaFakeLightRowsParameters>();
        parameters->LiberaFakeLightRowsOutputs = graph.CreateSRV(source.Rows.Outputs);
        parameters->LiberaFakeLightRowsLights = graph.CreateUAV(lights);
        parameters->LiberaFakeLightRowsCounts = graph.CreateUAV(counts);
        parameters->LiberaFakeLightRowsToCamera0 = row(0);
        parameters->LiberaFakeLightRowsToCamera1 = row(1);
        parameters->LiberaFakeLightRowsToCamera2 = row(2);
        parameters->LiberaFakeLightRowsSlots = source.Rows.Slots;
        parameters->LiberaFakeLightRowsRows = FUintVector4(source.Rows.Count, source.Rows.Stride, capacity, 0);
        parameters->LiberaFakeLightRowsScale = FVector4f(source.Units, source.Units * source.Units, 0, 0); // the light at one Unreal unit
        ClearUnusedGraphResources(shader, parameters);
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("Libera.FakeLight.%s", name), shader, parameters, FIntVector(groups, 1, 1));
        GLiberaFakeLightPasses.fetch_add(1, std::memory_order_relaxed);
    };
    const TShaderMapRef<FLiberaFakeLightCollectCS> collect(shaders);
    const TShaderMapRef<FLiberaFakeLightFinishCS> finish(shaders);
    for (const auto& source : seen) run(collect, TEXT("Collect"), source, FMath::DivideAndRoundUp(source.Rows.Count, 64u));
    run(finish, TEXT("Finish"), seen[0], 1);
    // The shader writes a structured buffer; the draws take a buffer of arguments.
    auto* arguments = graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc(12), TEXT("Libera.FakeLight.Arguments"));
    AddCopyBufferPass(graph, arguments, counts);
    return arguments;
}

uint32 NextStep(const FSceneView& view, const FIntPoint& size, bool seen)
{
    const auto frame = view.Family->FrameNumber;
    const FScopeLock lock(&GLiberaFakeLightLock);
    for (auto item = GLiberaFakeLightViews.CreateIterator(); item; ++item)
        if (frame - item->Value.Frame > kLbFakeLightForgetFrames) item.RemoveCurrent();
    const auto key = view.GetViewKey();
    if (!seen)
    {
        GLiberaFakeLightViews.Remove(key);
        return 0;
    }
    auto& known = GLiberaFakeLightViews.FindOrAdd(key);
    known.Frame = frame;
    known.Scene = view.Family->Scene;
    known.Player = view.PlayerIndex;
    known.Step = FMath::Max(liberafx::draw::fakeLightStep(GLiberaFakeLightResolution.load(std::memory_order_relaxed),
        static_cast<uint32>(size.X), static_cast<uint32>(size.Y), known.Step), 1u);
    return known.Step;
}

void DrawFakeLights(FPostOpaqueRenderParameters& scene)
{
    // FViewInfo is the renderer's own class; FSceneView is its first base.
    const auto& view = *reinterpret_cast<const FSceneView*>(scene.View);
    if (!scene.View || !scene.GraphBuilder || !scene.ColorTexture || !view.Family || view.bIsReflectionCapture ||
        !Supported(view.GetShaderPlatform()) || scene.ColorTexture->Desc.NumSamples > 1) return; // MSAA: Unsupported
    auto& graph = *scene.GraphBuilder;
    auto* sceneDepth = scene.SceneTexturesUniformParams ? scene.SceneTexturesUniformParams->GetParameters()->SceneDepthTexture
        : scene.MobileSceneTexturesUniformParams ? scene.MobileSceneTexturesUniformParams->GetParameters()->SceneDepthTexture : nullptr;
    const auto& rect = scene.ViewportRect;
    const auto size = rect.Size();
    if (!sceneDepth || size.X <= 0 || size.Y <= 0) return;
    auto& rows = GLiberaFakeLightRows;
    rows.clear();
    auto limit = false;
    auto units = 100.0;
    auto& gpu = GLiberaFakeLightSeenRows;
    gpu.Reset();
    CollectFakeLights(view, scene.ViewMatrix, rows, limit, units, graph, gpu);
    const auto n = static_cast<int32>(NextStep(view, size, !rows.empty() || !gpu.IsEmpty()));
    if (n == 0) return;

    const auto sumSize = FIntPoint(FMath::DivideAndRoundUp(size.X, n), FMath::DivideAndRoundUp(size.Y, n));
    // The picture cannot be read while it is drawn on.
    auto* picture = graph.CreateTexture(FRDGTextureDesc::Create2D(size, scene.ColorTexture->Desc.Format, FClearValueBinding::None,
        TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("Libera.FakeLight.Picture"));
    FRHICopyTextureInfo region;
    region.SourcePosition = FIntVector(rect.Min.X, rect.Min.Y, 0);
    region.Size = FIntVector(size.X, size.Y, 1);
    AddCopyTexturePass(graph, scene.ColorTexture, picture, region);
    GLiberaFakeLightPasses.fetch_add(1, std::memory_order_relaxed);

    auto* normals = graph.CreateTexture(FRDGTextureDesc::Create2D(sumSize, PF_A2B10G10R10, FClearValueBinding::None,
        TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("Libera.FakeLight.Normals"));
    auto* sum = graph.CreateTexture(FRDGTextureDesc::Create2D(sumSize, PF_FloatRGBA, FClearValueBinding::Black,
        TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("Libera.FakeLight.Sum"));
    const auto* shaders = GetGlobalShaderMap(view.GetFeatureLevel());
    const auto fromCpu = static_cast<uint32>(rows.size() / liberafx::draw::kLbFakeLightRowFloats);
    auto particles = uint64{};
    for (const auto& item : gpu) particles += item.Rows.Count;
    const auto capacity = liberafx::draw::fakeLightRoom(fromCpu, particles, limit);
    if (const auto* notice = liberafx::draw::fakeLightNotice(limit)) UE_LOG(LogTemp, Warning, TEXT("%s"), UTF8_TO_TCHAR(notice));
    auto* lights = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), capacity * 2), TEXT("Libera.FakeLight.Lights"));
    if (fromCpu > 0) graph.QueueBufferUpload(lights, rows.data(), rows.size() * sizeof(float));
    auto* arguments = gpu.IsEmpty() ? nullptr : AddRowPasses(graph, shaders, scene.ViewMatrix, gpu, lights, fromCpu, capacity);

    // Clip = (x, y, z, 1) * projection with y up; the rows of the picture count downwards.
    const auto& p = scene.ProjMatrix;
    const auto flat = !view.IsPerspectiveProjection();
    auto seen = liberafx::draw::FakeLightView{};
    seen.width = static_cast<uint32>(size.X);
    seen.height = static_cast<uint32>(size.Y);
    seen.step = static_cast<uint32>(n);
    seen.orthographic = flat;
    seen.scale = {p.M[0][0], p.M[1][1]};
    seen.shift = {p.M[flat ? 3 : 2][0], p.M[flat ? 3 : 2][1]};
    seen.flipped = true;
    seen.depth = {p.M[flat ? 3 : 2][2], p.M[flat ? 2 : 3][2]};
    seen.first = {static_cast<uint32>(rect.Min.X), static_cast<uint32>(rect.Min.Y)};
    seen.pictureLight = LiberaSceneColourLight(view);
    seen.clipUp = -1;
    seen.unitsPerMetre = units;
    const auto constants = liberafx::draw::fakeLightConstants(seen);
    const auto lane = [](const std::array<float, 4>& value) { return FVector4f(value[0], value[1], value[2], value[3]); };
    auto common = FLiberaFakeLightParameters{};
    common.LiberaFakeLightLights = graph.CreateSRV(lights);
    common.LiberaFakeLightSceneDepth = sceneDepth;
    common.LiberaFakeLightSceneNormal = GSystemTextures.GetBlackDummy(graph); // not read: the normals come from the depth
    common.LiberaFakeLightScreen = lane(constants.screen);
    common.LiberaFakeLightSmall = lane(constants.sum);
    common.LiberaFakeLightUnproject = lane(constants.unproject);
    common.LiberaFakeLightDepthRead = lane(constants.depthRead);
    common.LiberaFakeLightOptions = lane(constants.options);
    const auto parameters = [&](FRDGTextureRef target, ERenderTargetLoadAction load)
    {
        auto* made = graph.AllocParameters<FLiberaFakeLightDrawParameters>();
        made->Pass = common;
        made->Arguments = arguments;
        made->RenderTargets[0] = FRenderTargetBinding(target, load);
        return made;
    };
    auto* noCull = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
    auto* add = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_Zero, BF_One>::GetRHI(); // the picture keeps its alpha
    const auto whole = FIntRect(FIntPoint::ZeroValue, sumSize);

    AddFakeLightPass<FLiberaFakeLightNormalsVS, FLiberaFakeLightNormalsPS>(graph, TEXT("Normals"), shaders,
        parameters(normals, ERenderTargetLoadAction::ENoAction), whole, 3, TStaticBlendState<>::GetRHI(), noCull);
    common.LiberaFakeLightSmallNormal = normals;
    // The faces that look away from the camera: it may stand inside a light.
    AddFakeLightPass<FLiberaFakeLightLightVS, FLiberaFakeLightLightPS>(graph, TEXT("Light"), shaders,
        parameters(sum, ERenderTargetLoadAction::EClear), whole, fromCpu * liberafx::draw::kLbFakeLightVertices, add,
        TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI());
    common.LiberaFakeLightSum = sum;
    common.LiberaFakeLightPicture = picture;
    AddFakeLightPass<FLiberaFakeLightResolveVS, FLiberaFakeLightResolvePS>(graph, TEXT("Resolve"), shaders,
        parameters(scene.ColorTexture, ERenderTargetLoadAction::ELoad), rect, 3, add, noCull);
}
}

FSet::FSet(FSceneInterface* scene, double unitsPerMetre) : Key(++GLiberaFakeLightNext)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(LiberaFakeLightAdd)([key = Key, scene, unitsPerMetre](FRHICommandListImmediate&)
    {
        auto& set = GLiberaFakeLightSets.Add(key);
        set.Scene = scene;
        set.UnitsPerMetre = unitsPerMetre;
        if (!GLiberaFakeLightCallback.IsValid())
            GLiberaFakeLightCallback = GetRendererModule().RegisterPostOpaqueRenderDelegate(FPostOpaqueRenderDelegate::CreateStatic(&DrawFakeLights));
    });
}

FSet::~FSet()
{
    ENQUEUE_RENDER_COMMAND(LiberaFakeLightRemove)([key = Key](FRHICommandListImmediate&)
    {
        GLiberaFakeLightSets.Remove(key);
        if (!GLiberaFakeLightSets.IsEmpty()) return;
        GetRendererModule().RemovePostOpaqueRenderDelegate(GLiberaFakeLightCallback);
        GLiberaFakeLightCallback.Reset();
        const FScopeLock lock(&GLiberaFakeLightLock);
        GLiberaFakeLightViews.Reset();
    });
}

void FSet::Show(const std::vector<liberafx::draw::Light>& lights, FPrimitiveComponentId view, FPrimitiveComponentId lod)
{
    if (lights.empty() && Count == 0) return;
    Count = static_cast<int32>(lights.size());
    auto copy = Lists->Take();
    copy = lights;
    ENQUEUE_RENDER_COMMAND(LiberaFakeLightShow)([key = Key, shown = MoveTemp(copy), lists = Lists, view, lod](FRHICommandListImmediate&) mutable
    {
        auto* set = GLiberaFakeLightSets.Find(key);
        if (!set) return;
        set->Lights.swap(shown);
        lists->Return(MoveTemp(shown));
        set->View = view;
        set->Lod = lod;
    });
}

void FSet::ShowRows(const FRowSourceRef& source, const FRowView& camera, const FBox& box, FPrimitiveComponentId view, FPrimitiveComponentId lod)
{
    if (!source.IsValid() && Count == 0) return;
    Count = source.IsValid() ? 1 : 0;
    ENQUEUE_RENDER_COMMAND(LiberaFakeLightShowRows)([key = Key, source, camera, box, view, lod](FRHICommandListImmediate&)
    {
        auto* set = GLiberaFakeLightSets.Find(key);
        if (!set) return;
        set->Rows = source;
        set->RowView = camera;
        set->KeptRows.SafeRelease();
        set->Box = box;
        set->View = view;
        set->Lod = lod;
    });
}

void FSet::Hide()
{
    if (Count == 0) return;
    Count = 0;
    ENQUEUE_RENDER_COMMAND(LiberaFakeLightHide)([key = Key](FRHICommandListImmediate&)
    {
        auto* set = GLiberaFakeLightSets.Find(key);
        if (!set) return;
        set->Lights.clear();
        set->Rows.Reset();
        set->KeptRows.SafeRelease();
    });
}

void SetResolution(double value)
{
    if (value >= 0 && FMath::IsFinite(value)) GLiberaFakeLightResolution.store(value, std::memory_order_relaxed); // not NaN either
}

double Resolution() { return GLiberaFakeLightResolution.load(std::memory_order_relaxed); }

double UsedResolution(uint32 viewKey)
{
    const FScopeLock lock(&GLiberaFakeLightLock);
    const auto* known = GLiberaFakeLightViews.Find(viewKey);
    return known && known->Step ? 1.0 / known->Step : 0.0;
}

double UsedResolution(const FSceneInterface* scene, int32 player)
{
    const FScopeLock lock(&GLiberaFakeLightLock);
    for (const auto& [key, known] : GLiberaFakeLightViews)
        if (known.Scene == scene && known.Player == player && known.Step) return 1.0 / known.Step;
    return 0.0;
}

int64 DrawnPasses() { return GLiberaFakeLightPasses.load(std::memory_order_relaxed); }
}
