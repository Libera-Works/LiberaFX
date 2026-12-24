// #181, #341: a GPU Ribbon Renderer's Material pin. With a material the built strips draw as a surface with it: per frame,
// in one render command after the simulation, the ribbon's Render Graph runs for the render camera
// (AddLiberaGpuTopologyRenderPasses), the Shader SDK kernel LiberaGpuTopologySurface.usf (Expand) turns the strips into
// triangles facing that camera, and AddLiberaGpuSurfaceWritePasses copies them into the surface's vertex factory buffers;
// the spawnable component's primitive draws them with the material (FLiberaGpuMetaballSurface::Draw). The particle values a
// Procedural Material reads are copied into a texture for it (GetTopologyValues, LiberaGpuRibbonValues.usf).
#include "LiberaGpuState.h"
#include "LiberaGpuDrawBoxPass.h"
#include "LiberaGpuSurfaceState.h"
#include "LiberaGpuTopology.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"

namespace
{
class FLiberaGpuTopologySurfaceExpandCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaGpuTopologySurfaceExpandCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuTopologySurfaceExpandCS, FGlobalShader);
    // Generated from Core/Shared/Shaders/GpuTopologySurface (gpu-topology-surface).
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaGpuTopologySurfacePoints)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuTopologySurfaceSegments)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiberaGpuTopologySurfaceCounters)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, LiberaGpuTopologySurfaceDrawArgs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<LiberaTopologySurfaceVertex>, LiberaGpuTopologySurfaceVertices)
        SHADER_PARAMETER(FMatrix44f, LiberaGpuTopologySurfaceSimToHost)
        SHADER_PARAMETER(FVector4f, LiberaGpuTopologySurfaceCamera)
        SHADER_PARAMETER(FVector4f, LiberaGpuTopologySurfaceUp)
        SHADER_PARAMETER(uint32, LiberaGpuTopologySurfaceFacing)
        SHADER_PARAMETER(uint32, LiberaGpuTopologySurfacePlanes)
        SHADER_PARAMETER(uint32, LiberaGpuTopologySurfaceCurvePieces)
        SHADER_PARAMETER(uint32, LiberaGpuTopologySurfaceSegmentCapacity)
        SHADER_PARAMETER(float, LiberaGpuTopologySurfaceWidthToHost)
        SHADER_PARAMETER(uint32, LiberaGpuTopologySurfaceMaxVertices)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuTopologySurfaceExpandCS, "/LiberaGpu/Private/LiberaGpuTopologySurface.usf", "Expand", SF_Compute);

class FLiberaGpuRibbonValuesCS final : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FLiberaGpuRibbonValuesCS);
    SHADER_USE_PARAMETER_STRUCT(FLiberaGpuRibbonValuesCS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, LiberaRibbonValuePoints)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, LiberaRibbonValueRows)
        SHADER_PARAMETER(uint32, LiberaRibbonValuePointCapacity)
        SHADER_PARAMETER(uint32, LiberaRibbonValueRowsPerPoint)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& parameters)
    {
        return IsFeatureLevelSupported(parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FLiberaGpuRibbonValuesCS, "/LiberaGpu/Private/LiberaGpuRibbonValues.usf", "CopyRows", SF_Compute);

// The rows behind the points into the material's texture, once a step.
void AddValueRowsPass(FRDGBuilder& graph, FLiberaGpuTopology& topology, FGlobalShaderMap* shaderMap)
{
    if (!topology.bValuesStale || !topology.Values) return;
    topology.bValuesStale = false;
    const auto size = topology.Values->GetDesc().Extent;
    auto* parameters = graph.AllocParameters<FLiberaGpuRibbonValuesCS::FParameters>();
    parameters->LiberaRibbonValuePoints = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Points));
    parameters->LiberaRibbonValueRows = graph.CreateUAV(
        graph.RegisterExternalTexture(CreateRenderTarget(topology.Values, TEXT("LiberaGpu.RibbonValues"))));
    parameters->LiberaRibbonValuePointCapacity = topology.PointCapacity();
    parameters->LiberaRibbonValueRowsPerPoint = topology.Draw.ValueRows;
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.RibbonSurface.Values"),
        TShaderMapRef<FLiberaGpuRibbonValuesCS>(shaderMap), parameters, FIntVector((size.X + 7) / 8, (size.Y + 7) / 8, 1));
}
}

int32 ULiberaGpuEffectRuntime::GetTopologyValueRows(int32 topology) const
{
    return State && State->Topologies.IsValidIndex(topology) ? int32(State->Topologies[topology].Draw.ValueRows) : 0;
}

UTexture* ULiberaGpuEffectRuntime::GetTopologyValues(int32 topology)
{
    check(IsInGameThread());
    const auto rows = GetTopologyValueRows(topology);
    if (rows == 0) return nullptr;
    if (TopologyValues.Num() <= topology) TopologyValues.SetNum(topology + 1);
    auto& texture = TopologyValues[topology];
    const auto points = State->Topologies[topology].Draw.PointCapacity(State->Capacity);
    const auto width = 256 * rows, height = int32(FMath::DivideAndRoundUp(points, 256u));
    if (texture && texture->SizeX == width && texture->SizeY == height) return texture;
    if (height > int32(GetMax2DTextureDimension())) return nullptr;
    texture = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
    texture->bCanCreateUAV = true;
    texture->bAutoGenerateMips = false;
    texture->Filter = TF_Nearest;
    texture->ClearColor = FLinearColor::Transparent;
    texture->InitCustomFormat(width, height, PF_A32B32G32R32F, true);
    texture->UpdateResourceImmediate(true);
    auto* resource = texture->GameThread_GetRenderTargetResource();
    if (!resource) return nullptr;
    auto state = State.ToSharedRef();
    ENQUEUE_RENDER_COMMAND(LiberaGpuTopologyValues)([state, topology, resource](FRHICommandListImmediate&)
    {
        if (!state->Topologies.IsValidIndex(topology)) return;
        state->Topologies[topology].Values = resource->GetRenderTargetTexture();
        state->Topologies[topology].bValuesStale = true;
    });
    return texture;
}

int32 ULiberaGpuEffectRuntime::GetTopologySurfaceMaxVertices(int32 topology) const
{
    return State && State->Topologies.IsValidIndex(topology) && State->Topologies[topology].Draw.bSurface
        ? int32(State->Topologies[topology].Draw.SurfaceVertices) : 0;
}

bool ULiberaGpuEffectRuntime::WriteTopologySurface(const TSharedPtr<FLiberaGpuMetaballSurface, ESPMode::ThreadSafe>& surface,
    int32 topologyIndex, const FMatrix& cameraInverseView, const FVector& cameraOrigin, const FVector4d& cameraProjection, float time)
{
    check(IsInGameThread());
    if (!State || !surface || !bIsPlaying || !State->Topologies.IsValidIndex(topologyIndex) ||
        !State->Topologies[topologyIndex].Draw.bSurface)
        return false;
    auto state = State.ToSharedRef();
    auto target = surface->State;
    ENQUEUE_RENDER_COMMAND(LiberaGpuTopologySurface)([state, target, topologyIndex, cameraInverseView, cameraOrigin,
        cameraProjection, time](FRHICommandListImmediate& commandList)
    {
        if (!state->Topologies.IsValidIndex(topologyIndex)) return;
        auto& topology = state->Topologies[topologyIndex];
        const auto& draw = topology.Draw;
        const auto featureLevel = GMaxRHIFeatureLevel;
        auto* shaderMap = GetGlobalShaderMap(featureLevel);
        const auto maxVertices = target->MaxVertices - target->MaxVertices % 6u;
        FRDGBuilder graph(commandList);
        {
            RDG_EVENT_SCOPE(graph, "LiberaGpu.RibbonSurface");
            FRDGBufferRef vertices = nullptr, drawArgs = nullptr;
            // Until a step built the strips the surface keeps drawing nothing (or last frame's triangles).
            if (topology.bBuilt && topology.Points && topology.Segments && topology.Counters && maxVertices >= 6u)
            {
                static const FLiberaGpuFlowStep topologyStep{};
                const auto render = state->RenderView(cameraInverseView, cameraOrigin, time, topologyStep, cameraProjection);
                // #128: a Ribbon renderer with a Render Graph expands this camera's evaluated copy of the points.
                const auto rendered = AddLiberaGpuTopologyRenderPasses(graph, topology, render, *state->ProfileName);
                const auto points = rendered ? rendered : graph.RegisterExternalBuffer(topology.Points);
                AddLiberaGpuStripBoxPass(graph, topology, points, render); // #413
                AddValueRowsPass(graph, topology, shaderMap);
                drawArgs = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 4), TEXT("LiberaGpu.RibbonSurfaceDrawArgs"));
                vertices = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(64, maxVertices), TEXT("LiberaGpu.RibbonSurfaceVertices"));
                auto* parameters = graph.AllocParameters<FLiberaGpuTopologySurfaceExpandCS::FParameters>();
                parameters->LiberaGpuTopologySurfacePoints = graph.CreateSRV(points);
                parameters->LiberaGpuTopologySurfaceSegments = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Segments));
                parameters->LiberaGpuTopologySurfaceCounters = graph.CreateSRV(graph.RegisterExternalBuffer(topology.Counters));
                parameters->LiberaGpuTopologySurfaceDrawArgs = graph.CreateUAV(drawArgs);
                parameters->LiberaGpuTopologySurfaceVertices = graph.CreateUAV(vertices);
                // As the strip pass: the generated shader applies matrices to row vectors. Host positions are relative to
                // the instance origin O, which is the surface primitive's transform.
                parameters->LiberaGpuTopologySurfaceSimToHost = LiberaGpuTopologySimToHost(render).GetTransposed();
                // Perspective: the camera relative to O (w 1). Orthographic (#124): the direction toward the viewer (w 0);
                // the inverse view's rows are Right, Up, Forward, Position.
                const auto orthographic = cameraProjection.X > 0.5;
                const auto forward = FVector(cameraInverseView.M[2][0], cameraInverseView.M[2][1], cameraInverseView.M[2][2]).GetSafeNormal();
                const auto camera = FVector3f(orthographic ? -forward : cameraOrigin - render.HostOrigin);
                parameters->LiberaGpuTopologySurfaceCamera = FVector4f(camera.X, camera.Y, camera.Z, orthographic ? 0.0f : 1.0f);
                parameters->LiberaGpuTopologySurfaceUp = FVector4f(draw.Up.X, draw.Up.Y, draw.Up.Z, 0);
                parameters->LiberaGpuTopologySurfaceFacing = draw.bCameraFacing && !draw.bCrossRibbon ? 1u : 0u;
                parameters->LiberaGpuTopologySurfacePlanes = draw.Planes();
                parameters->LiberaGpuTopologySurfaceCurvePieces = draw.CurvePieces();
                parameters->LiberaGpuTopologySurfaceSegmentCapacity = topology.Segments->Desc.NumElements;
                // As the strip pass: Size.x × Width is as wide as a sprite of the same particle.
                parameters->LiberaGpuTopologySurfaceWidthToHost = draw.SizeScale * render.UnitsPerMetre;
                parameters->LiberaGpuTopologySurfaceMaxVertices = maxVertices;
                FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaGpu.RibbonSurface.Expand"),
                    TShaderMapRef<FLiberaGpuTopologySurfaceExpandCS>(shaderMap), parameters,
                    FIntVector(int32(FMath::DivideAndRoundUp(maxVertices / 6u, 64u)), 1, 1));
            }
            AddLiberaGpuSurfaceWritePasses(graph, *target, vertices, drawArgs, shaderMap, TEXT("RibbonSurface"));
        }
        graph.Execute();
        if (!target->bReady) target->InitFactory(commandList);
    });
    return true;
}
