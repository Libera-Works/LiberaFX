// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU sprite drawn through the GPU sprite chain gives the
// CPU path's instances within float tolerance. The fountain's live CPU particles (Core host, 90 frames) go through the
// CPU path (RenderGraphEvaluator in double, the draw order, host conversion, LiberaCpuSpriteInstances::Build) and
// through FLiberaGpuCpuSprites (packed particles, the lowered Render Graph, GPU sort, sprite instances with the CPU
// flag), read back; again with the procedural material random (channel 19) and particle index (channel 20). A last
// case makes every sprite non-square and adds a two-part composition whose parts move,
// scale and turn: a turned part stays a rigid rectangle on both paths, part-major in the same order.
// Pass -LiberaCpuSpriteParityPackage=<absolute engine-fountain-sim-1k.lfxp> (CommentImageSmokeTests
// --engine-comparison-fixtures).
#include "Render/LiberaCpuSpriteInstances.h"
#include "Render/LiberaSpawnableRenderStateImpl.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

namespace LiberaCpuSpriteGpuParity
{
// Two composition parts (liberafx/engine/Renderer/LbParticleSprite.h records): one frame each, two keys that offset, scale and turn
// the part over the 1 s loop.
std::vector<double> Composition()
{
    auto values = std::vector<double>{};
    const auto header = [&](double frames, double keys)
    {
        const double record[12]{10, 10, frames, 1, keys, 2, 64, 64, 1, 1, 0, 0};
        values.insert(values.end(), record, record + 12);
    };
    header(6, 8);
    header(12, 14);
    const auto part = [&](double width, double turn)
    {
        const double frame[8]{10, 0, 0, width, 1, 32, 64, 0};
        const double first[8]{0, 0.1, -0.2, turn, 1, 1, 0, 0};
        const double last[8]{10, -0.15, 0.25, turn + 0.9, 1.5, 0.7, 0, 0};
        values.insert(values.end(), frame, frame + 8);
        values.insert(values.end(), first, first + 8);
        values.insert(values.end(), last, last + 8);
    };
    part(0.5, 0.3);
    part(1.0, -0.6);
    return values;
}

bool Near(double value, double expected, double scale)
{
    return FMath::Abs(value - expected) <= 2e-4 * FMath::Max(1.0, scale);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSpriteGpuParityTest, "Libera.GPU.CpuSprites.Parity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSpriteGpuParityTest::RunTest(const FString&)
{
    using namespace LiberaCpuSpriteGpuParity;
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    auto path = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuSpriteParityPackage="), path) || FPaths::IsRelative(path))
    {
        AddError(TEXT("Supply -LiberaCpuSpriteParityPackage=<absolute engine-fountain-sim-1k.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    auto package = liberafx::SpawnablePackage{};
    if (!TestTrue(TEXT("Package loads"), FFileHelper::LoadFileToArray(bytes, *path) &&
            liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) == liberafx::Result::Ok))
        return false;
    auto description = liberafx::draw::RenderDescription{};
    if (!TestTrue(TEXT("Render configuration"), liberafx::draw::describeRender(package.rootRenderConfiguration.data(),
            package.rootRenderConfiguration.size(), description) == liberafx::Result::Ok))
        return false;
    const auto* found = static_cast<const liberafx::draw::Draw*>(nullptr);
    for (const auto& item : description.draws)
        if (item.kind == liberafx::draw::Kind::Sprite && item.gpuRenderGraph) found = &item;
    if (!TestNotNull(TEXT("A CPU sprite with a GPU Render Graph"), found)) return false;
    const auto& draw = *found;
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    if (!TestTrue(TEXT("Host"), liberafx::SpawnableHost::create(package, liberafx::SpawnableHostOptions{}, host) == liberafx::Result::Ok)) return false;
    auto time = 0.0;
    host->advance(0, 0);
    for (auto frame = 0; frame < 90; ++frame) host->advance(time += 1.0 / 60.0, 1.0 / 60.0);
    const auto& program = *draw.renderGraph;
    const auto customSlots = static_cast<int32>(program.customSlotCount());
    auto count = std::size_t{};
    host->cpuParticleCount(liberafx::SpawnableScope{}, draw.systemNodeId.data(), count);
    if (!TestTrue(TEXT("The fountain has particles"), count > 16)) return false;
    auto particles = TArray<liberafx::RenderParticle>{};
    auto custom = TArray<double>{};
    particles.SetNum(int32(count));
    custom.SetNumZeroed(int32(count) * customSlots);
    auto written = std::size_t{};
    if (!TestTrue(TEXT("Particles read"), host->cpuParticleReadRender(liberafx::SpawnableScope{}, draw.systemNodeId.data(), 0,
            particles.GetData(), count, written, customSlots ? custom.GetData() : nullptr, std::size_t(customSlots)) ==
            liberafx::Result::Ok && written == count))
        return false;
    const auto basis = liberafx::CoordinateBasis::unreal();
    // An effect-space camera: right x, up z, forward y, at (0.3, -6, 1.2).
    const double view[16]{1, 0, 0, 0.3, 0, 0, 1, -6, 0, 1, 0, 1.2, 0, 0, 0, 1};
    const double context[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto* projection = liberafx::kLbDefaultRenderProjection;
    const auto composition = Composition();
    // A procedural sprite's channel 19 is the material value standard[3] (and channel 20 indexes its values texture).
    auto materials = TArray<LiberaParticleMaterialValues>{};
    auto randoms = TArray<float>{};
    materials.SetNum(int32(count));
    if (!TestTrue(TEXT("Material values read"), host->cpuParticleReadMaterial(liberafx::SpawnableScope{}, draw.systemNodeId.data(), 0,
            materials.GetData(), count, written) == liberafx::Result::Ok && written == count))
        return false;
    for (const auto& values : materials) randoms.Add(values.standard[3]);
    for (const auto testCase : {0, 1, 2})
    {
        const auto rotated = testCase == 2, procedural = testCase == 1;
        const auto name = rotated ? TEXT("non-square composition") : procedural ? TEXT("procedural fountain") : TEXT("fountain");
        auto caseDraw = draw;
        auto animation = liberafx::ParticleSpriteAnimation{};
        if (rotated)
        {
            for (auto& particle : particles) particle.size[1] = particle.size[0] * 0.45 + 0.01;
            caseDraw.spriteAnimation = liberafx::draw::SpriteAnimation{};
            caseDraw.spriteAnimation->partCount = 2;
            caseDraw.spriteAnimation->values = composition;
            if (!TestTrue(TEXT("Composition timeline"), animation.configure(composition.data(), composition.size(), 2) ==
                    liberafx::Result::Ok))
                return false;
            caseDraw.sortMode = liberafx::ParticleSortMode::ViewDepth;
        }
        // #300: two material parameters, one read from the output row (the particle's effect position and the float after
        // it: no two particles have the same) and a constant.
        caseDraw.materialParameters.firstChannel = 32;
        caseDraw.materialParameters.blocks = {{int32_t(program.output(std::size_t(program.find("position")))->offset), {}},
            {-1, {0.25f, 0.5f, 0.75f, 1}}};
        caseDraw.materialParameters.names = {"", ""};
        // The CPU path.
        auto evaluator = std::unique_ptr<liberafx::RenderGraphEvaluator>{};
        if (!TestTrue(TEXT("Evaluator"), liberafx::RenderGraphEvaluator::create(draw.renderGraph, evaluator) == liberafx::Result::Ok &&
                evaluator->setContext(context, draw.drawScale) == liberafx::Result::Ok &&
                evaluator->setView(view, projection) == liberafx::Result::Ok))
            return false;
        const auto stride = int32(program.stride());
        auto outputs = TArray<double>{};
        outputs.SetNumUninitialized(int32(count) * stride);
        auto keys = TArray<float>{};
        auto order = TArray<uint32>{};
        const auto slot = [&](const char* id) { const auto index = program.find(id); return index >= 0 ? int32(program.output(std::size_t(index))->offset) : -1; };
        auto slots = LiberaCpuSpriteInstances::FSlots{stride, slot("position"), slot("right"), slot("up"), slot("size"), slot("color")};
        auto raw = TArray<double>{}; // effect space, as the GPU program's outputs
        auto matrices = TArray<FMatrix>{};
        auto colors = TArray<FLinearColor>{};
        auto channels = TArray<float>{};
        if (!TestTrue(TEXT("CPU path"), evaluator->evaluate(particles.GetData(), count, customSlots ? custom.GetData() : nullptr,
                std::size_t(customSlots), outputs.GetData()) == liberafx::Result::Ok &&
                LiberaParticleDrawOrder({caseDraw.sortMode, draw.sortMethod, draw.sortResolution}, view, outputs, stride, slots.Position,
                    particles, int32(count), keys, order) && (raw = outputs).Num() == outputs.Num() &&
                liberafx::convertRenderOutputsToHost(program, basis, outputs.GetData(), count, nullptr) == liberafx::Result::Ok &&
                LiberaCpuSpriteInstances::Build(outputs.GetData(), slots, particles.GetData(), int32(count), order.GetData(),
                    rotated ? &animation : nullptr, draw.frameBlend, procedural ? materials.GetData() : nullptr, matrices, colors,
                    channels)))
            return false;
        const auto wide = LiberaInstanceParameters::Append(caseDraw.materialParameters, raw, stride, order, int32(count),
            matrices.Num(), LiberaCpuSpriteInstances::kLbExtraStride, basis, channels);
        TestEqual(TEXT("Custom data floats after the colour"), wide, 36);
        // The GPU path.
        auto sprites = FLiberaGpuCpuSprites{};
        if (!TestTrue(TEXT("GPU writer"), sprites.Configure(caseDraw))) return false;
        auto frame = FLiberaGpuCpuSpriteFrame{};
        frame.Count = int32(count);
        frame.ParticleLayout = caseDraw.gpuRenderGraph->particleLayout;
        frame.Particles.SetNumUninitialized(int32(count * liberafx::gpu::gpuParticleWords(frame.ParticleLayout)));
        frame.Custom.SetNumUninitialized(int32(count * caseDraw.gpuRenderGraph->customStride));
        double lanes[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (!TestTrue(TEXT("Pack"), liberafx::packCpuSpriteGpuParticles(*caseDraw.gpuRenderGraph, particles.GetData(), count,
                customSlots ? custom.GetData() : nullptr, std::size_t(customSlots), frame.Particles.GetData(),
                frame.Custom.IsEmpty() ? nullptr : frame.Custom.GetData(), procedural ? randoms.GetData() : nullptr) ==
                liberafx::Result::Ok &&
                liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::CanonicalDrawTransform, true, lanes, 16, lanes) ==
                liberafx::Result::Ok))
            return false;
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column)
            {
                frame.View.M[row][column] = float(view[row * 4 + column]);
                frame.Draw.M[row][column] = float(context[row * 4 + column]);
                frame.EffectToHost.M[row][column] = float(lanes[row * 4 + column]);
            }
        frame.Projection = FVector4f(float(projection[0]), float(projection[1]), float(projection[2]), float(projection[3]));
        frame.SizeScale = float(draw.drawScale);
        frame.bParticleIndex = procedural;
        auto instances = TArray<float>{};
        auto gpuChannels = TArray<float>{};
        auto drawnSlots = TArray<uint32>{};
        auto parameters = TArray<float>{};
        if (!TestTrue(TEXT("GPU chain read back"), sprites.ReadInstances(frame, instances, gpuChannels, drawnSlots, &parameters) &&
                instances.Num() == matrices.Num() * 16 && parameters.Num() == matrices.Num() * 8))
            return false;
        // GPU rows are column-vector affine rows (relative to the origin, here zero); Unreal's FMatrix rows are the axes.
        auto worst = 0.0;
        auto mismatches = 0;
        for (auto index = 0; index < matrices.Num(); ++index)
        {
            const auto& matrix = matrices[index];
            const auto* gpu = instances.GetData() + index * 16;
            const auto scale = matrix.GetOrigin().GetAbsMax() + matrix.GetScaleVector().GetAbsMax();
            auto field = FString{};
            const auto compare = [&](const TCHAR* what, int32 lane, double value, double expected, double size)
            {
                if (field.IsEmpty() && !Near(value, expected, size))
                    field = FString::Printf(TEXT("%s %d: GPU %f, CPU %f"), what, lane, value, expected);
            };
            // The quad is flat (z = 0): its normal column only gives a direction. The GPU turns the effect-space unit
            // normal by the basis (length unitsPerMetre), the CPU writes a unit host normal; compare directions.
            const auto gpuNormal = FVector(gpu[2], gpu[6], gpu[10]).GetSafeNormal();
            const auto cpuNormal = FVector(matrix.M[2][0], matrix.M[2][1], matrix.M[2][2]).GetSafeNormal();
            for (auto row = 0; row < 3; ++row)
                for (auto column = 0; column < 4; ++column)
                {
                    if (column == 2)
                    {
                        compare(TEXT("normal"), row, gpuNormal[row], cpuNormal[row], 1);
                        continue;
                    }
                    const auto expected = matrix.M[column][row];
                    worst = FMath::Max(worst, FMath::Abs(gpu[row * 4 + column] - expected) / FMath::Max(1.0, scale));
                    compare(TEXT("row element"), row * 4 + column, gpu[row * 4 + column], expected, scale);
                }
            const auto& color = colors[index];
            const double rgba[4]{color.R, color.G, color.B, color.A};
            for (auto lane = 0; lane < 4; ++lane) compare(TEXT("colour"), lane, gpu[12 + lane], rgba[lane], 1);
            for (auto channel = 0; channel < 16; ++channel)
            {
                const auto expected = channels[index * wide + channel];
                compare(TEXT("channel"), 4 + channel, gpuChannels[index * 16 + channel], expected, FMath::Abs(expected));
            }
            compare(TEXT("particle index (channel)"), 20, double(drawnSlots[index]),
                channels[index * wide + 16], 1);
            for (auto channel = 21; channel < 32; ++channel)
                compare(TEXT("unused channel"), channel, channels[index * wide + channel - 4], 0, 1);
            for (auto lane = 0; lane < 8; ++lane)
                compare(TEXT("material parameter lane"), lane, parameters[index * 8 + lane], channels[index * wide + 28 + lane], 1);
            if (!field.IsEmpty() && mismatches++ < 6)
                AddError(FString::Printf(TEXT("%s instance %d differs at %s"), name, index, *field));
        }
        AddInfo(FString::Printf(TEXT("%s: %d instances, worst relative difference %.3g"), name, matrices.Num(), worst));
        TestEqual(*FString::Printf(TEXT("%s: GPU instances match the CPU path"), name), mismatches, 0);
    }
    return true;
}
#endif
