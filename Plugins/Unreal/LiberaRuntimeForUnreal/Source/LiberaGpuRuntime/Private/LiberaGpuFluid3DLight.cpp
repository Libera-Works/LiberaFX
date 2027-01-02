// The light grid of a lit Fluid 3D (docs/design/fluid-3d-light.md, #349).
#include "LiberaGpuFluid3DLight.h"
#include "LiberaGpuWork.h"
#include "SystemTextures.h"
#include "liberafx/engine/Gpu/LbGpuWorkFluids.h"

IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLitVS, "/LiberaGpu/Private/LiberaFluid3DVolumeLit.usf", "VolumeVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FLiberaFluid3DLitPS, "/LiberaGpu/Private/LiberaFluid3DVolumeLit.usf", "VolumePS", SF_Pixel);

bool FLiberaFluid3DLight::Update(FRDGBuilder& graph, const liberafx::gpu::Fluid3DSettings& settings, const FMatrix44f& domainToHost,
    FRDGTextureRef fields, FRDGTextureRef heat, FRDGTextureRef& lightGrid)
{
    using namespace liberafx::gpu;
    const auto box = FMatrix44d(domainToHost); // column vectors, as Core has them
    if (!updateFluid3DLight(settings, Scene, &box.M[0][0], Plan, &EffectLights)) return false;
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
    auto inputs = TArray<FLiberaGpuWorkInput, TInlineAllocator<5>>{};
    const auto read = [](FRDGTextureRef from) { return FLiberaGpuWorkInput{nullptr, nullptr, nullptr, nullptr, from}; };
    auto textures = liberafx::gpu_work::Fluid3DLightTextures{}; // unwritten: none, the executor leaves out what a kernel does not use
    textures.fields = uint32(inputs.Add(read(fields)));
    textures.heat = uint32(inputs.Add(read(heat)));
    textures.unread = uint32(inputs.Add(read(GSystemTextures.GetVolumetricBlackDummy(graph))));
    textures.grid = uint32(inputs.Add({nullptr, nullptr, nullptr, graph.CreateUAV(lightGrid)}));
    if (plan.embers)
    {
        const auto embers = texture(size, TEXT("LiberaFluid3D.Embers"));
        textures.embers = uint32(inputs.Add({nullptr, nullptr, nullptr, graph.CreateUAV(embers), embers}));
    }
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    builder.reset();
    addFluid3DLight(builder, plan, textures);
    AddLiberaGpuWork(graph, builder.view(), inputs, nullptr);
    if (!kept) Grid = graph.ConvertToExternalTexture(lightGrid);
    MadeFrom = plan.version;
    return true;
}
