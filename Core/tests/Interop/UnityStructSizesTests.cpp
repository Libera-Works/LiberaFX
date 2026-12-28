// Unity's C# structs are copies of C structs, and the plugin compares the size of each copy with a number written by hand
// (NativeDescriptions.ValidateLayout and others). When a C struct grows and the number stays, no effect starts in Unity.
// This test reads those numbers from the C# files and compares them with sizeof, without Unity.
// A size check that is new in C#: name its C struct in kStructs below.
#include <liberafx/LiberaFX.h>
#include <liberafx/LivePreview.h>

#include "../TestCheck.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <vector>

namespace unity_struct_sizes_tests_detail
{
struct Struct final
{
    const char* managed; // its name in C#
    std::size_t size;    // of the C struct
};

#define SAME_NAME(name) {"Native" #name, sizeof(Libera##name)}
const Struct kStructs[] = {
    SAME_NAME(Value), SAME_NAME(LifetimeSample), SAME_NAME(CpuParticleSnapshot), SAME_NAME(CpuParticleMaterialValues),
    SAME_NAME(SpawnableHostEvent), SAME_NAME(GameIoEvent), SAME_NAME(GlobalSignal),
    SAME_NAME(GpuPayloadInfo), SAME_NAME(GpuProgramInfo), SAME_NAME(GpuConstraints), SAME_NAME(GpuKernelInfo),
    SAME_NAME(GpuResourceInfo), SAME_NAME(GpuRendererInfo), SAME_NAME(GpuTopologyInfo), SAME_NAME(GpuParticleField),
    SAME_NAME(GpuPointSetPublish), SAME_NAME(GpuFluid2DSettings), SAME_NAME(GpuFluid3DSettings), SAME_NAME(GpuFluidInfo),
    SAME_NAME(GpuWorkResource), SAME_NAME(GpuWorkDispatch), SAME_NAME(GpuWorkList), SAME_NAME(GpuWorkSort), SAME_NAME(GpuWorkInputs),
    SAME_NAME(GpuWorkBlend), SAME_NAME(GpuWorkMetaballs), SAME_NAME(GpuWorkBox), SAME_NAME(GpuWorkReach),
    SAME_NAME(GpuWorkPointSet), SAME_NAME(GpuWorkInstall), SAME_NAME(GpuWorkLinks), SAME_NAME(GpuWorkConstraint), SAME_NAME(GpuWorkFieldReduce),
    SAME_NAME(GpuWorkFieldGather), SAME_NAME(GpuWorkTopology), SAME_NAME(GpuWorkTopologySizes), SAME_NAME(GpuWorkTopologyRender),
    SAME_NAME(GpuWorkTopologySurface), SAME_NAME(GpuWorkEventsClear), SAME_NAME(GpuWorkStepBuffers), SAME_NAME(GpuWorkStepValues),
    SAME_NAME(GpuWorkStep), SAME_NAME(GpuWorkStepMember), SAME_NAME(GpuWorkStepBatch), SAME_NAME(GpuWorkFluid3D), SAME_NAME(GpuWorkFluid3DState), SAME_NAME(GpuWorkFluid3DSpray),
    SAME_NAME(GpuWorkFluid2D), SAME_NAME(GpuWorkFluid2DState), SAME_NAME(GpuWorkLightCard), SAME_NAME(GpuWorkLights),
    SAME_NAME(GpuWorkGraph), SAME_NAME(GpuWorkInstances), SAME_NAME(GpuWorkParameters), SAME_NAME(GpuWorkRepeat), SAME_NAME(GpuWorkReadback),
    SAME_NAME(GpuPoolPacket), SAME_NAME(GpuPoolProgram), SAME_NAME(GpuPoolSlot), SAME_NAME(GpuPoolTotals), SAME_NAME(GpuStepEntry), SAME_NAME(GpuStepRun),
    SAME_NAME(GpuSpawnClock), SAME_NAME(GpuSpawnStep),
    SAME_NAME(GpuGeneratedDrawBinding), SAME_NAME(GpuAncestorProducer),
    SAME_NAME(RenderDescriptionInfo), SAME_NAME(DrawInfo), SAME_NAME(DrawInput), SAME_NAME(DrawResource), SAME_NAME(RenderTargetSlot), SAME_NAME(DrawRibbon),
    SAME_NAME(DrawCpuSpriteGpu), SAME_NAME(CpuSpriteGpuInput), SAME_NAME(CpuSpriteGpuBox), SAME_NAME(MaterialParameterBlock),
    SAME_NAME(MaterialParameterPass),
    SAME_NAME(Fluid2DSettings), SAME_NAME(Fluid3DSettings), SAME_NAME(Fluid3DNodes), SAME_NAME(FluidGridKey),
    SAME_NAME(Fluid3DLight), SAME_NAME(Fluid3DSceneLight), SAME_NAME(Fluid3DLightPlan),
    SAME_NAME(Fluid3DDrawView), SAME_NAME(Fluid3DDraw), SAME_NAME(FluidGridPoolStatistics),
    SAME_NAME(PreviewClock), SAME_NAME(PreviewStep),
    SAME_NAME(ProceduralResource), SAME_NAME(AdapterScope), SAME_NAME(RibbonCamera),
    SAME_NAME(ProceduralModelWritten), SAME_NAME(ProceduralModelTarget), SAME_NAME(RibbonHostCamera), SAME_NAME(RibbonStripInfo), SAME_NAME(RibbonStripTarget),
    SAME_NAME(TopologyComputeFrame), SAME_NAME(TopologyComputeReadback), SAME_NAME(TopologyComputeExecutor),
    SAME_NAME(InstanceOptions), SAME_NAME(PreparedCacheStats), SAME_NAME(ParticleSpriteAnimationInfo),
    SAME_NAME(DecalRows), SAME_NAME(DecalBox),
    SAME_NAME(VertexAnimationInfo), SAME_NAME(VertexAnimationTexture), SAME_NAME(Light), SAME_NAME(RendererView),
    SAME_NAME(PlayerState), SAME_NAME(StageOptions), SAME_NAME(StageAdd), SAME_NAME(StageItem), SAME_NAME(StageScope), SAME_NAME(PlayerEvent),
    SAME_NAME(LightRows), SAME_NAME(LightCardInput), SAME_NAME(LightCardOutput), SAME_NAME(FakeLightView),
    SAME_NAME(DrawBatchMember), SAME_NAME(DrawBatchInput), SAME_NAME(DrawBatch), SAME_NAME(DrawBatchOutput),
    {"AtlasFrame", sizeof(LiberaAtlasFrame)},
    {"SpriteVertex", sizeof(LiberaSpriteVertex)},
    {"SpawnableHostOptions", sizeof(LiberaSpawnableHostOptions)},
    {"NativeHostPoolOptions", sizeof(LiberaSpawnableHostPoolOptions)},
    {"SharedEffectFrame", sizeof(LiberaEffectFrame)},
    {"LiberaPixelProgram", sizeof(LiberaProceduralPixelProgram)},
    {"LiberaProceduralVertex", sizeof(LiberaProceduralModelVertex)},
    {"LiberaFxTopologyStatus", sizeof(LiberaTopologyStatus)},
    {"MathDeterminismReport", sizeof(LiberaMathDeterminismReport)},
    // LiberaFxLivePreviewNative.cs, the library of the editor
    {"Settings", sizeof(LiberaLivePreviewSettings)},
    {"Counter", sizeof(LiberaLivePreviewCounter)},
    {"Group", sizeof(LiberaLivePreviewGroup)},
    {"Box", sizeof(LiberaLivePreviewBox)},
    {"Statistics", sizeof(LiberaLivePreviewStatistics)},
    {"Status", sizeof(LiberaLivePreviewStatus)},
    {"Candidate", sizeof(LiberaLivePreviewCandidate)},
    {"Engine", sizeof(LiberaLivePreviewEngine)},
};
#undef SAME_NAME

// What is wrong with the sizes in one C# text; the structs it names go into `seen`.
auto problems(const std::string& text, std::set<std::string>& seen) -> std::vector<std::string>
{
    static const auto kSize = std::regex(
        R"((?:Check<(\w+)>\(|SizeOf<(\w+)>\(\)\s*[!=]=\s*|sizeof\((\w+)\)\s*[!=]=\s*|new (\w+)\s*\{\s*structSize = )(\d+))");
    auto result = std::vector<std::string>{};
    for (auto match = std::sregex_iterator(text.begin(), text.end(), kSize); match != std::sregex_iterator{}; ++match)
    {
        const auto name = (*match)[1].str() + (*match)[2].str() + (*match)[3].str() + (*match)[4].str(); // one of them matched
        const auto written = std::stoull((*match)[5].str());
        const auto found = std::find_if(std::begin(kStructs), std::end(kStructs), [&](const auto& item) { return name == item.managed; });
        if (found == std::end(kStructs))
        {
            result.push_back(name + ": its C struct is not named in this test (kStructs)");
            continue;
        }
        seen.insert(name);
        if (written != found->size)
            result.push_back(name + ": C# says " + std::to_string(written) + " bytes, the C struct has " + std::to_string(found->size));
    }
    return result;
}

// The reader itself: a right number, a wrong one in each of the four forms, and a struct it does not know.
void reader()
{
    const auto count = [](const std::string& text) {
        auto seen = std::set<std::string>{};
        return problems(text, seen).size();
    };
    const auto right = std::to_string(sizeof(LiberaDrawInfo)), wrong = std::to_string(sizeof(LiberaDrawInfo) - 8);
    LIBERAFX_CHECK(count("Check<NativeDrawInfo>(" + right + ");") == 0);
    LIBERAFX_CHECK(count("Check<NativeDrawInfo>(" + wrong + ");") == 1);
    LIBERAFX_CHECK(count("if (Marshal.SizeOf<NativeDrawInfo>() != " + wrong + " ||") == 1);
    LIBERAFX_CHECK(count("Assert(Marshal.SizeOf<NativeDrawInfo>() == " + wrong + " &&") == 1);
    LIBERAFX_CHECK(count("if (sizeof(NativeDrawInfo) != " + wrong + ")") == 1);
    LIBERAFX_CHECK(count("new NativeDrawInfo { structSize = " + wrong + " };") == 1);
    LIBERAFX_CHECK(count("Check<NativeNobodyKnows>(8);") == 1);
}

auto files(const std::filesystem::path& unity) -> int
{
    auto seen = std::set<std::string>{};
    auto wrong = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(unity))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".cs") continue;
        auto stream = std::ifstream(entry.path(), std::ios::binary);
        const auto text = std::string(std::istreambuf_iterator<char>(stream), {});
        LIBERAFX_CHECK(!stream.bad() && !text.empty());
        if (text.find("Check<") == text.npos && text.find("SizeOf<") == text.npos && text.find("sizeof(") == text.npos &&
            text.find("structSize") == text.npos) continue; // most files
        for (const auto& problem : problems(text, seen))
        {
            std::fprintf(stderr, "%s: %s\n", entry.path().filename().string().c_str(), problem.c_str());
            ++wrong;
        }
    }
    // A name nobody checks any more, or a check in a form that this test does not read.
    for (const auto& item : kStructs)
        if (seen.count(item.managed) == 0)
        {
            std::fprintf(stderr, "%s: no C# file has a size check for it\n", item.managed);
            ++wrong;
        }
    if (wrong == 0) std::printf("Unity struct sizes: %zu structs agree with C\n", seen.size());
    return wrong;
}
} // namespace unity_struct_sizes_tests_detail

int main()
{
    unity_struct_sizes_tests_detail::reader();
    return unity_struct_sizes_tests_detail::files(LIBERAFX_UNITY_PLUGIN) == 0 ? 0 : 1;
}
