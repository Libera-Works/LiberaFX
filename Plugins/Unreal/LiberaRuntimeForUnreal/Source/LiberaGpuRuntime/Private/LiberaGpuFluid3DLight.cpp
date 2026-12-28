// The light grid of a lit Fluid 3D (docs/design/fluid-3d-light.md, #349).
#include "LiberaGpuFluid3DLight.h"
#include "RHIStaticStates.h"
#include "SystemTextures.h"

IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLightEmbersCS, "/LiberaGpu/Private/LiberaFluid3DLight.usf", "Embers", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLightCS, "/LiberaGpu/Private/LiberaFluid3DLight.usf", "Light", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLitVS, "/LiberaGpu/Private/LiberaFluid3DVolumeLit.usf", "VolumeVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLitPS, "/LiberaGpu/Private/LiberaFluid3DVolumeLit.usf", "VolumePS", SF_Pixel);

bool FLiberaFluid3DLight::Update(FRDGBuilder& graph, const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
    FRDGTextureRef fields, FRDGTextureRef heat, FRDGTextureRef& lightGrid)
{
    using namespace liberafx::gpu;
    const auto box = FMatrix44d(domainToHost); // column vectors, as Core has them
    if (!updateFluid3DLight(settings, Scene, &box.M[0][0], Plan)) return false;
    const auto& plan = Plan;
    const auto size = FIntVector(int32(plan.cells[0]), int32(plan.cells[1]), int32(plan.cells[2]));
    const auto kept = Grid.IsValid() && Grid->GetDesc().GetSize() == size;
    if (kept && MadeFrom == plan.version)
    {
        lightGrid = graph.RegisterExternalTexture(Grid);
        return true;
    }
    const auto texture = [&](const FIntVector& cells, const TCHAR* name)
    {
        return graph.CreateTexture(FRDGTextureDesc::Create3D(cells, PF_FloatRGBA, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_UAV), name);
    };
    lightGrid = kept ? graph.RegisterExternalTexture(Grid) : texture(size, TEXT("LiberaFluid3D.LightGrid"));
    // Each kernel declares all textures of the module; what it does not use is one texel.
    const auto unread = GSystemTextures.GetVolumetricBlackDummy(graph);
    const auto embers = plan.embers ? texture(size, TEXT("LiberaFluid3D.Embers")) : unread;
    const auto unwritten = texture(FIntVector(1, 1, 1), TEXT("LiberaFluid3D.LightUnwritten"));
    const auto parameters = [&](FRDGTextureRef read, FRDGTextureRef embersOut, FRDGTextureRef gridOut)
    {
        auto* p = graph.AllocParameters<FLiberaFluid3DLightParameters>();
        p->LiberaFluid3DLightFields = fields;
        p->LiberaFluid3DLightHeat = heat;
        p->LiberaFluid3DLightEmbers = read;
        p->LiberaFluid3DLightLinear = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
        p->LiberaFluid3DLightEmbersOut = graph.CreateUAV(embersOut);
        p->LiberaFluid3DLightLightGrid = graph.CreateUAV(gridOut);
        const auto vector = [&](int32 index) { const auto& v = plan.grid[index]; return FVector4f(v[0], v[1], v[2], v[3]); };
        p->LiberaFluid3DLightGrid = vector(0);
        p->LiberaFluid3DLightDomain = vector(1);
        p->LiberaFluid3DLightLightCells = vector(2);
        p->LiberaFluid3DLightLightDirection = vector(3);
        p->LiberaFluid3DLightLook = vector(4);
        p->LiberaFluid3DLightFireColor = vector(5);
        p->LiberaFluid3DLightGlow = vector(6);
        return p;
    };
    const auto groups = FIntVector(FMath::DivideAndRoundUp(size.X, 4), FMath::DivideAndRoundUp(size.Y, 4), FMath::DivideAndRoundUp(size.Z, 4));
    auto* shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);
    if (plan.embers)
        FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaFluid3D.Embers"), TShaderMapRef<FLiberaFluid3DLightEmbersCS>(shaders),
            parameters(unread, embers, unwritten), groups);
    const auto unwrittenEmbers = texture(FIntVector(1, 1, 1), TEXT("LiberaFluid3D.EmbersUnwritten"));
    FComputeShaderUtils::AddPass(graph, RDG_EVENT_NAME("LiberaFluid3D.Light"), TShaderMapRef<FLiberaFluid3DLightCS>(shaders),
        parameters(embers, unwrittenEmbers, lightGrid), groups);
    if (!kept) Grid = graph.ConvertToExternalTexture(lightGrid);
    MadeFrom = plan.version;
    return true;
}
