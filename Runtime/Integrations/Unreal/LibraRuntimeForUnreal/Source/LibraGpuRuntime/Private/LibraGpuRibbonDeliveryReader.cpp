#include "LibraGpuRibbonDeliveryReader.h"
#include "UObject/SoftObjectPath.h"
#include <cfloat>

namespace LibraGpuPrivate
{
    template <SIZE_T count>
    static bool ribbonDescriptorFields(const TSharedPtr<FJsonObject>& object,
        const TCHAR* const (&fields)[count], bool profile, bool trail)
    {
        if (!object || object->Values.Num() != count + (profile ? 2 : 0) + (trail ? 1 : 0) +
            (object->HasField(TEXT("sharedTopology")) ? 1 : 0) +
            (object->HasField(TEXT("topologyGraphPlan")) ? 1 : 0))
        {
            return false;
        }
        for (const auto field : fields)
        {
            if (!object->HasField(field))
            {
                return false;
            }
        }
        return (!profile || (object->HasField(TEXT("widthProfile")) && object->HasField(TEXT("widthWave")))) &&
            (!trail || object->HasField(TEXT("trail")));
    }

    template <SIZE_T count>
    static bool exactFields(const TSharedPtr<FJsonObject>& object,
        const TCHAR* const (&fields)[count])
    {
        if (!object || object->Values.Num() != count)
        {
            return false;
        }
        for (const auto field : fields)
        {
            if (!object->HasField(field))
            {
                return false;
            }
        }
        return true;
    }

    static bool stringIs(const TSharedPtr<FJsonObject>& object, const TCHAR* field,
        const FString& expected)
    {
        auto value = FString{};
        return object->TryGetStringField(field, value) && value == expected;
    }

    static bool numberIs(const TSharedPtr<FJsonObject>& object, const TCHAR* field, double expected)
    {
        auto value = double{};
        return object->TryGetNumberField(field, value) && value == expected;
    }

    static bool nullField(const TSharedPtr<FJsonObject>& object, const TCHAR* field)
    {
        const auto value = object->Values.Find(field);
        return value && value->IsValid() && (*value)->Type == EJson::Null;
    }

    static bool guidField(const TSharedPtr<FJsonObject>& object, const TCHAR* field, FGuid& value)
    {
        auto text = FString{};
        return object->TryGetStringField(field, text) &&
            FGuid::ParseExact(text, EGuidFormats::DigitsWithHyphensLower, value) &&
            value.IsValid() && text == value.ToString(EGuidFormats::DigitsWithHyphensLower);
    }

    static bool guidIs(const TSharedPtr<FJsonObject>& object, const TCHAR* field, const FGuid& expected)
    {
        auto value = FGuid{};
        return guidField(object, field, value) && value == expected;
    }

    static bool hashField(const TSharedPtr<FJsonObject>& object, const TCHAR* field, FString& value)
    {
        if (!object->TryGetStringField(field, value) || value.Len() != 64)
        {
            return false;
        }
        for (const auto ch : value)
        {
            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            {
                return false;
            }
        }
        return true;
    }

    static bool nameField(const TSharedPtr<FJsonObject>& object, const TCHAR* field, FString& value)
    {
        if (!object->TryGetStringField(field, value) || value.IsEmpty() || value.Len() > 128)
        {
            return false;
        }
        for (auto index = 0; index < value.Len(); ++index)
        {
            if (value[index] == TCHAR(0))
            {
                return false;
            }
        }
        return true;
    }

    static bool ribbonFloat(const TSharedPtr<FJsonObject>& object, const TCHAR* field,
        double low, double high, float& value, double* original = nullptr)
    {
        auto number = double{};
        if (!object->TryGetNumberField(field, number) || !FMath::IsFinite(number) ||
            number < low || number > high)
        {
            return false;
        }
        value = float(number);
        if (!FMath::IsFinite(value) || (number != 0 && value == 0) ||
            (value != 0 && FMath::Abs(value) < FLT_MIN))
        {
            return false;
        }
        if (original)
        {
            *original = number;
        }
        return true;
    }

    static bool readRibbonWidth(const TSharedPtr<FJsonObject>& data, FLibraGpuRibbonDelivery& candidate)
    {
        static const TCHAR* const profileFields[] = {TEXT("widthScale"), TEXT("keys")};
        static const TCHAR* const keyFields[] = {TEXT("distance"), TEXT("value"), TEXT("inSlope"),
            TEXT("outSlope"), TEXT("inWeight"), TEXT("outWeight"), TEXT("interpolation")};
        static const TCHAR* const waveFields[] = {TEXT("amplitude"), TEXT("distanceCycles"),
            TEXT("cyclesPerSecond"), TEXT("phaseCycles")};
        const TSharedPtr<FJsonObject>* profile = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* keys = nullptr;
        if (!data->TryGetObjectField(TEXT("widthProfile"), profile) || !exactFields(*profile, profileFields) ||
            !ribbonFloat(*profile, TEXT("widthScale"), 0, 10000, candidate.WidthScale) ||
            !(*profile)->TryGetArrayField(TEXT("keys"), keys) || keys->Num() < 1 || keys->Num() > 32)
        {
            return false;
        }
        auto previous = -1.f;
        for (const auto& entry : *keys)
        {
            const TSharedPtr<FJsonObject>* key = nullptr;
            float packed[8]{};
            auto inWeight = double{}, outWeight = double{}, interpolation = double{};
            if (!entry || !entry->TryGetObject(key) || !exactFields(*key, keyFields) ||
                !ribbonFloat(*key, TEXT("distance"), 0, 1, packed[0]) || packed[0] <= previous ||
                !ribbonFloat(*key, TEXT("value"), 0, 1e6, packed[1]) ||
                !ribbonFloat(*key, TEXT("inSlope"), -1e6, 1e6, packed[2]) ||
                !ribbonFloat(*key, TEXT("outSlope"), -1e6, 1e6, packed[3]) ||
                !ribbonFloat(*key, TEXT("inWeight"), .01, .99, packed[4], &inWeight) ||
                !ribbonFloat(*key, TEXT("outWeight"), .01, .99, packed[5], &outWeight) ||
                !ribbonFloat(*key, TEXT("interpolation"), 0, 2, packed[6], &interpolation) ||
                interpolation != FMath::FloorToDouble(interpolation))
            {
                return false;
            }
            // Preserve Core's double default-weight decision before converting
            // to float. Do not select weighted Bezier merely due to 1/3 rounding.
            packed[7] = FMath::Abs(inWeight - 1.0/3.0) < 1e-9 ? 1.f : 0.f;
            // Separate in/out bits; a segment uses a.out and b.in.
            packed[7] += FMath::Abs(outWeight - 1.0/3.0) < 1e-9 ? 2.f : 0.f;
            candidate.WidthKeys.Append(packed, 8);
            previous = packed[0];
        }
        const auto waveValue = data->Values.Find(TEXT("widthWave"));
        if (!waveValue || !waveValue->IsValid())
        {
            return false;
        }
        if ((*waveValue)->Type != EJson::Null)
        {
            const TSharedPtr<FJsonObject>* wave = nullptr;
            float a{}, f{}, r{}, p{};
            if (!(*waveValue)->TryGetObject(wave) || !exactFields(*wave, waveFields) ||
                !ribbonFloat(*wave, TEXT("amplitude"), 0, 1, a) ||
                !ribbonFloat(*wave, TEXT("distanceCycles"), 0, 2, f) ||
                !ribbonFloat(*wave, TEXT("cyclesPerSecond"), -10, 10, r) ||
                !ribbonFloat(*wave, TEXT("phaseCycles"), 0, 1, p))
            {
                return false;
            }
            candidate.bWidthWave = true;
            candidate.WidthWave = FVector4(a,f,r,p);
        }
        candidate.bWidthProfile = true;
        return true;
    }

    bool readRibbonEnvelope(const TSharedPtr<FJsonObject>& root, const FGuid& expectedProject,
        const FGuid& expectedSystem, FLibraGpuRibbonDelivery& descriptor,
        TSharedPtr<FJsonObject>& program, FString& error, bool diagnostic, uint32 planes, bool widthProfile, bool trail)
    {
        static const TCHAR* const envelopeFields[] = {
            TEXT("format"), TEXT("version"), TEXT("descriptor"), TEXT("program")};
        static const TCHAR* const descriptorFields[] = {
            TEXT("projectId"), TEXT("systemId"), TEXT("rendererId"), TEXT("materialResourceId"),
            TEXT("rendererFlowId"), TEXT("programId"), TEXT("contentHash"), TEXT("sourceHash"),
            TEXT("capacity"), TEXT("scope"), TEXT("space"), TEXT("policy"), TEXT("mode"),
            TEXT("up"), TEXT("uv"), TEXT("width"), TEXT("color"), TEXT("engine"),
            TEXT("bindingFormat"), TEXT("bindingValue"), TEXT("materialContract")};
        static const TCHAR* const diagnosticFields[] = {
            TEXT("projectId"), TEXT("systemId"), TEXT("rendererId"), TEXT("rendererFlowId"),
            TEXT("programId"), TEXT("contentHash"), TEXT("sourceHash"), TEXT("capacity"),
            TEXT("scope"), TEXT("space"), TEXT("policy"), TEXT("mode"), TEXT("up"),
            TEXT("uv"), TEXT("width"), TEXT("color"), TEXT("engine"), TEXT("diagnosticContract")};
        const TSharedPtr<FJsonObject>* data = nullptr;
        const TSharedPtr<FJsonObject>* payload = nullptr;
        auto candidate = FLibraGpuRibbonDelivery{};
        auto capacity = double{};
        const auto shared = root && numberIs(root, TEXT("version"), 2);
        if (widthProfile && planes == 0 && root && root->TryGetObjectField(TEXT("descriptor"), data))
        {
            planes = stringIs(*data, TEXT("mode"), TEXT("Cross")) ? 2 :
                stringIs(*data, TEXT("mode"), TEXT("Single")) ? 1 : 0;
        }
        if ((planes != 1 && planes != 2) || !expectedProject.IsValid() || !expectedSystem.IsValid() ||
            !exactFields(root, envelopeFields) ||
            !stringIs(root, TEXT("format"), diagnostic ? TEXT("LFGD-PIE") : TEXT("LFGD")) ||
            !(shared ? !diagnostic : numberIs(root, TEXT("version"), 1)) ||
            !root->TryGetObjectField(TEXT("descriptor"), data) ||
            !root->TryGetObjectField(TEXT("program"), payload) || !payload->IsValid() ||
            !(diagnostic ? ribbonDescriptorFields(*data, diagnosticFields, widthProfile, trail) :
                ribbonDescriptorFields(*data, descriptorFields, widthProfile, trail)) ||
            !guidField(*data, TEXT("projectId"), candidate.ProjectId) ||
            !guidField(*data, TEXT("systemId"), candidate.SystemId) ||
            !guidField(*data, TEXT("rendererId"), candidate.RendererId) ||
            (!diagnostic && !guidField(*data, TEXT("materialResourceId"), candidate.MaterialResourceId)) ||
            candidate.ProjectId != expectedProject || candidate.SystemId != expectedSystem ||
            !nameField(*data, TEXT("rendererFlowId"), candidate.RendererFlowId) ||
            !nameField(*data, TEXT("programId"), candidate.ProgramId) ||
            !hashField(*data, TEXT("contentHash"), candidate.ContentHash) ||
            !hashField(*data, TEXT("sourceHash"), candidate.SourceHash) ||
            !(*data)->TryGetNumberField(TEXT("capacity"), capacity) ||
            !FMath::IsFinite(capacity) || capacity < 1 || capacity > 1000000 ||
            capacity != FMath::FloorToDouble(capacity) ||
            !stringIs(*data, TEXT("scope"), TEXT("Root")) ||
            !stringIs(*data, TEXT("space"), TEXT("World")) ||
            !stringIs(*data, TEXT("policy"), trail ? TEXT("gpu-particle-trail-root-spawn-update-v1") :
                TEXT("gpu-sequential-root-spawn-update-v1")) ||
            !stringIs(*data, TEXT("mode"), planes == 2 ? TEXT("Cross") : TEXT("Single")) ||
            !stringIs(*data, TEXT("up"), TEXT("Y")) ||
            !stringIs(*data, TEXT("uv"), TEXT("Stretch")) ||
            !stringIs(*data, TEXT("width"), TEXT("ParticleSizeX")) ||
            !stringIs(*data, TEXT("color"), TEXT("ParticleRgba")) ||
            !stringIs(*data, TEXT("engine"), TEXT("Unreal")))
        {
            error = TEXT("Invalid GPU Ribbon envelope/profile or owning project/system identity.");
            return false;
        }
        candidate.bDiagnosticOnly = diagnostic;
        candidate.Planes = planes;
        if (shared != (*data)->HasField(TEXT("sharedTopology")))
        {
            error = TEXT("Shared GPU topology requires explicit LFGD version 2; partial/new metadata cannot be loaded as a legacy Ribbon.");
            return false;
        }
        if (shared)
        {
            static const TCHAR* const sharedFields[] = {
                TEXT("topologyId"), TEXT("spriteRendererId"), TEXT("spriteFlowId")};
            const TSharedPtr<FJsonObject>* settings = nullptr;
            if (!(*data)->TryGetObjectField(TEXT("sharedTopology"), settings) ||
                !exactFields(*settings, sharedFields) ||
                !guidField(*settings, TEXT("topologyId"), candidate.TopologyId) ||
                !guidField(*settings, TEXT("spriteRendererId"), candidate.SpriteRendererId) ||
                !nameField(*settings, TEXT("spriteFlowId"), candidate.SpriteFlowId) ||
                candidate.RendererId == candidate.SystemId ||
                candidate.TopologyId == candidate.RendererId || candidate.TopologyId == candidate.SystemId ||
                candidate.SpriteRendererId == candidate.RendererId || candidate.SpriteRendererId == candidate.SystemId ||
                candidate.TopologyId == candidate.SpriteRendererId || candidate.SpriteFlowId == candidate.RendererFlowId)
            {
                error = TEXT("Shared GPU topology and both renderer identities must be explicit, nonzero and distinct.");
                return false;
            }
        }
        const auto nullProfile = trail && (*data)->HasTypedField<EJson::Null>(TEXT("widthProfile"));
        if (widthProfile && !(nullProfile ?
            (*data)->HasTypedField<EJson::Null>(TEXT("widthWave")) : readRibbonWidth(*data, candidate)))
        {
            error = TEXT("GPU Ribbon width profile/wave must be exact, bounded, ordered and finite float data; unsupported values are rejected.");
            return false;
        }
        if (trail)
        {
            static const TCHAR* const trailFields[] = {TEXT("maxParticles"), TEXT("maxPoints"), TEXT("minDistance")};
            const TSharedPtr<FJsonObject>* settings = nullptr;
            auto points = double{}, particles = double{};
            if (!widthProfile || capacity > 1000000 || !(*data)->TryGetObjectField(TEXT("trail"), settings) ||
                !exactFields(*settings, trailFields) ||
                !(*settings)->TryGetNumberField(TEXT("maxParticles"), particles) || particles != capacity ||
                !(*settings)->TryGetNumberField(TEXT("maxPoints"), points) || !FMath::IsFinite(points) ||
                points < 2 || points > 1024 || points != FMath::FloorToDouble(points) ||
                !ribbonFloat(*settings, TEXT("minDistance"), .0001, 10000, candidate.TrailMinDistance))
            {
                error = TEXT("GPU Trail requires a Root/World prototype, maxParticles=capacity<=1000000, maxPoints 2..1024, minDistance .0001..10000; no Chain fallback.");
                return false;
            }
            candidate.TrailPoints = uint32(points);
        }
        const TSharedPtr<FJsonObject>* planObject = nullptr;
        if ((*data)->HasField(TEXT("topologyGraphPlan")))
        {
            const TArray<TSharedPtr<FJsonValue>>* passArray = nullptr;
            auto planCap = double{}, planTpg = double{}, planGroups = double{}, planSegs = double{};
            if (!(*data)->TryGetObjectField(TEXT("topologyGraphPlan"), planObject) ||
                !(*planObject)->TryGetNumberField(TEXT("particleCapacity"), planCap) || planCap < 1 || planCap > 1000000 ||
                !(*planObject)->TryGetNumberField(TEXT("threadsPerGroup"), planTpg) || planTpg < 1 || planTpg > 1024 ||
                !(*planObject)->TryGetNumberField(TEXT("dispatchGroupsX"), planGroups) || planGroups < 1 ||
                !(*planObject)->TryGetNumberField(TEXT("totalEstimatedSegments"), planSegs) || planSegs < 0 ||
                !(*planObject)->TryGetArrayField(TEXT("passes"), passArray) || passArray->Num() < 1)
            {
                error = TEXT("Invalid topologyGraphPlan in GPU Ribbon descriptor.");
                return false;
            }
            candidate.TopologyGraphPlan.bValid = true;
            candidate.TopologyGraphPlan.ParticleCapacity = uint32(planCap);
            candidate.TopologyGraphPlan.ThreadsPerGroup = uint32(planTpg);
            candidate.TopologyGraphPlan.DispatchGroupsX = uint32(planGroups);
            candidate.TopologyGraphPlan.TotalEstimatedSegments = uint32(planSegs);
            for (const auto& passVal : *passArray)
            {
                const TSharedPtr<FJsonObject>* passObj = nullptr;
                auto pIdx = double{}, pKind = double{}, pGroups = double{}, pThreads = double{}, pSegs = double{};
                auto pHash = false;
                const TArray<TSharedPtr<FJsonValue>>* parents = nullptr;
                FLibraGpuTopologyPassPlan pass;
                if (!passVal || !passVal->TryGetObject(passObj) ||
                    !(*passObj)->TryGetNumberField(TEXT("passIndex"), pIdx) || pIdx < 0 ||
                    !guidField(*passObj, TEXT("topologyId"), pass.TopologyId) ||
                    !(*passObj)->TryGetNumberField(TEXT("kind"), pKind) || pKind < 0 || pKind > 7 ||
                    !(*passObj)->TryGetArrayField(TEXT("parentPassIndices"), parents) ||
                    !(*passObj)->TryGetNumberField(TEXT("dispatchGroupsX"), pGroups) || pGroups < 1 ||
                    !(*passObj)->TryGetNumberField(TEXT("threadsX"), pThreads) || pThreads < 1 ||
                    !(*passObj)->TryGetBoolField(TEXT("usesSpatialHashGrid"), pHash) ||
                    !(*passObj)->TryGetNumberField(TEXT("estimatedSegmentCapacity"), pSegs) || pSegs < 0)
                {
                    error = TEXT("Invalid pass entry in topologyGraphPlan.");
                    return false;
                }
                pass.PassIndex = int32(pIdx);
                pass.Kind = uint8(pKind);
                pass.DispatchGroupsX = uint32(pGroups);
                pass.ThreadsX = uint32(pThreads);
                pass.bUsesSpatialHashGrid = pHash;
                pass.EstimatedSegmentCapacity = uint32(pSegs);
                for (const auto& parentVal : *parents)
                {
                    auto parentIdx = double{};
                    if (!parentVal || !parentVal->TryGetNumber(parentIdx) || parentIdx < 0)
                    {
                        error = TEXT("Invalid parentPassIndex in topologyGraphPlan.");
                        return false;
                    }
                    pass.ParentPassIndices.Add(int32(parentIdx));
                }
                candidate.TopologyGraphPlan.Passes.Add(MoveTemp(pass));
            }
        }
        if (diagnostic)
        {
            if (!stringIs(*data, TEXT("diagnosticContract"), TEXT("unreal.gpu-pie-vertex-rgba-preview-v1")))
            {
                error = TEXT("GPU diagnostic contract is missing or unsupported.");
                return false;
            }
        }
        else if (!stringIs(*data, TEXT("bindingFormat"), TEXT("unreal.object-path")) ||
            !stringIs(*data, TEXT("materialContract"), TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1")) ||
            !(*data)->TryGetStringField(TEXT("bindingValue"), candidate.BindingValue) ||
            candidate.BindingValue.Len() > 1024 ||
            !FSoftObjectPath(candidate.BindingValue).IsValid() ||
            !FSoftObjectPath(candidate.BindingValue).GetSubPathString().IsEmpty() ||
            FSoftObjectPath(candidate.BindingValue).GetAssetPathString() != candidate.BindingValue)
        {
            error = TEXT("Invalid or unsupported private LFGD v1 descriptor/expected identity; no material authority established.");
            return false;
        }
        for (auto index = 0; index < candidate.BindingValue.Len(); ++index)
        {
            if (candidate.BindingValue[index] == TCHAR(0))
            {
                error = TEXT("Private LFGD binding contains a null character.");
                return false;
            }
        }
        candidate.Capacity = int32(capacity);
        descriptor = MoveTemp(candidate);
        program = *payload;
        return true;
    }

    bool validateRibbonProgramShape(const TSharedPtr<FJsonObject>& program,
        const TSharedPtr<FJsonObject>& canonical, const TSharedPtr<FJsonObject>& metadata,
        const FLibraGpuRibbonDelivery& descriptor, FString& error)
    {
        auto fail = [&error]()
        {
            error = TEXT("Private LFGD requires source2/metadata6 for one Ribbon, or source3/metadata7 for one shared topology with Ribbon and Sprite; exact identities/bindings, no resources and one Spawn -> Update are required.");
            return false;
        };
        const TArray<TSharedPtr<FJsonValue>> *sourceFlow = nullptr, *compiledFlow = nullptr,
            *resources = nullptr, *sourceResources = nullptr, *renderers = nullptr,
            *sourceKernels = nullptr, *compiledKernels = nullptr, *packets = nullptr;
        const TSharedPtr<FJsonObject>* paths = nullptr;
        static const TCHAR* const programFields[] = {TEXT("programSequence"), TEXT("nodeId"),
            TEXT("canonicalJson"), TEXT("metadata"), TEXT("shaderSource"), TEXT("registerKernels"),
            TEXT("resourceAssetPaths"), TEXT("rendererBindingsVersion"), TEXT("rendererBindings")};
        static const TCHAR* const diagnosticProgramFields[] = {TEXT("programSequence"), TEXT("nodeId"),
            TEXT("canonicalJson"), TEXT("metadata"), TEXT("shaderSource"), TEXT("registerKernels"),
            TEXT("resourceAssetPaths")};
        auto sequence = double{};
        const auto shared = descriptor.TopologyId.IsValid();
        const auto flowCount = shared ? 4 : 3;
        if (!(descriptor.bDiagnosticOnly ? exactFields(program, diagnosticProgramFields) :
                exactFields(program, programFields)) || !canonical || !metadata ||
            !guidIs(program, TEXT("nodeId"), descriptor.SystemId) ||
            !program->TryGetNumberField(TEXT("programSequence"), sequence) ||
            !FMath::IsFinite(sequence) || sequence < 0 || sequence > 9007199254740991.0 ||
            sequence != FMath::FloorToDouble(sequence) ||
            !numberIs(canonical, TEXT("version"), shared ? 3 : 2) ||
            !numberIs(metadata, TEXT("version"), shared ? 7 : 6) ||
            !numberIs(metadata, TEXT("capacity"), descriptor.Capacity) ||
            !numberIs(canonical, TEXT("capacity"), descriptor.Capacity) ||
            !stringIs(canonical, TEXT("id"), descriptor.ProgramId) ||
            !stringIs(metadata, TEXT("programId"), descriptor.ProgramId) ||
            !stringIs(metadata, TEXT("contentHash"), descriptor.ContentHash) ||
            !stringIs(metadata, TEXT("sourceHash"), descriptor.SourceHash) ||
            !canonical->TryGetArrayField(TEXT("flow"), sourceFlow) || sourceFlow->Num() != flowCount ||
            !metadata->TryGetArrayField(TEXT("flow"), compiledFlow) || compiledFlow->Num() != flowCount ||
            !canonical->TryGetArrayField(TEXT("resources"), sourceResources) || !sourceResources->IsEmpty() ||
            !metadata->TryGetArrayField(TEXT("resources"), resources) || !resources->IsEmpty() ||
            !canonical->TryGetArrayField(TEXT("kernels"), sourceKernels) || sourceKernels->Num() != 2 ||
            !metadata->TryGetArrayField(TEXT("kernels"), compiledKernels) || compiledKernels->Num() != 2 ||
            !program->TryGetArrayField(TEXT("registerKernels"), packets) || packets->Num() != 2 ||
            !program->HasField(TEXT("programSequence")) ||
            !program->TryGetObjectField(TEXT("resourceAssetPaths"), paths) || !(*paths)->Values.IsEmpty() ||
            program->HasField(TEXT("generatedResources")) ||
            (!descriptor.bDiagnosticOnly && (!numberIs(program, TEXT("rendererBindingsVersion"), 4) ||
                !program->TryGetArrayField(TEXT("rendererBindings"), renderers) || renderers->Num() != (shared ? 2 : 1))))
        {
            return fail();
        }
        if (shared)
        {
            static const TCHAR* const topologyFields[] = {TEXT("id"), TEXT("name")};
            const TSharedPtr<FJsonObject>* topology = nullptr;
            auto name = FString{};
            if (!canonical->TryGetObjectField(TEXT("sharedTopology"), topology) ||
                !exactFields(*topology, topologyFields) ||
                !guidIs(*topology, TEXT("id"), descriptor.TopologyId) ||
                !nameField(*topology, TEXT("name"), name))
            {
                return fail();
            }
        }
        else if (canonical->HasField(TEXT("sharedTopology")) && !nullField(canonical, TEXT("sharedTopology")))
        {
            return fail();
        }
        for (const auto field : {TEXT("initialBurst"), TEXT("warmupTime")})
        {
            if (canonical->HasField(field) && !nullField(canonical, field) &&
                !numberIs(canonical, field, 0))
            {
                return fail(); // No implicit Host timeline/warmup/burst lowering.
            }
        }
        if (canonical->HasField(TEXT("transformEmitterShape")))
        {
            auto transformShape = false;
            if (!canonical->TryGetBoolField(TEXT("transformEmitterShape"), transformShape) || transformShape)
            {
                error = TEXT("Private World GPU Ribbon matrix rows are input uniforms only; automatic emitter-shape/Position transformation is unsupported.");
                return false;
            }
        }
        static const TCHAR* const bindingFields[] = {TEXT("flowId"), TEXT("rendererId"),
            TEXT("renderer"), TEXT("material"), TEXT("projectId"), TEXT("materialResourceId"),
            TEXT("materialContract")};
        static const TCHAR* const sharedBindingFields[] = {TEXT("flowId"), TEXT("rendererId"),
            TEXT("renderer"), TEXT("material"), TEXT("projectId"), TEXT("materialResourceId"),
            TEXT("materialContract"), TEXT("topologyId")};
        if (!descriptor.bDiagnosticOnly)
        {
            const auto binding = (*renderers)[0]->AsObject();
            if (!(shared ? exactFields(binding, sharedBindingFields) : exactFields(binding, bindingFields)) ||
                (shared && !guidIs(binding, TEXT("topologyId"), descriptor.TopologyId)) ||
                !stringIs(binding, TEXT("flowId"), descriptor.RendererFlowId) ||
                !guidIs(binding, TEXT("rendererId"), descriptor.RendererId) ||
                !stringIs(binding, TEXT("renderer"), TEXT("private:ordered-ribbon")) ||
                !stringIs(binding, TEXT("material"), descriptor.BindingValue) ||
                !guidIs(binding, TEXT("projectId"), descriptor.ProjectId) ||
                !guidIs(binding, TEXT("materialResourceId"), descriptor.MaterialResourceId) ||
                !stringIs(binding, TEXT("materialContract"), TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1")))
            {
                return fail();
            }
            if (shared)
            {
                static const TCHAR* const spriteFields[] = {
                    TEXT("flowId"), TEXT("rendererId"), TEXT("renderer"), TEXT("material"), TEXT("topologyId")};
                const auto sprite = (*renderers)[1]->AsObject();
                if (!exactFields(sprite, spriteFields) ||
                    !stringIs(sprite, TEXT("flowId"), descriptor.SpriteFlowId) ||
                    !guidIs(sprite, TEXT("rendererId"), descriptor.SpriteRendererId) ||
                    !guidIs(sprite, TEXT("topologyId"), descriptor.TopologyId) ||
                    !stringIs(sprite, TEXT("renderer"), TEXT("private:shared-sprite")) ||
                    !stringIs(sprite, TEXT("material"), TEXT("builtin:white")))
                {
                    return fail();
                }
            }
        }
        if (descriptor.bDiagnosticOnly || descriptor.bCookedCarrier)
        {
            auto hasRate = false;
            auto dynamicRate = true;
            auto rate = double{};
            if (!metadata->TryGetBoolField(TEXT("hasSpawnRate"), hasRate) || !hasRate ||
                !metadata->TryGetBoolField(TEXT("dynamicSpawnRate"), dynamicRate) || dynamicRate ||
                !metadata->TryGetNumberField(TEXT("spawnRate"), rate) || !FMath::IsFinite(rate) ||
                rate < 0 || rate > 1000000)
            {
                error = TEXT("GPU v8/v9 purpose requires an explicitly authored static spawn rate.");
                return false;
            }
        }
        auto seenIds = TSet<FString>{};
        for (auto index = 0; index < flowCount; ++index)
        {
            const auto source = (*sourceFlow)[index]->AsObject();
            const auto compiled = (*compiledFlow)[index]->AsObject();
            auto sourceId = FString{};
            if (!source || !compiled || !nameField(source, TEXT("id"), sourceId) ||
                seenIds.Contains(sourceId) || !stringIs(compiled, TEXT("id"), sourceId))
            {
                return fail();
            }
            seenIds.Add(sourceId);
            const auto kind = index == 0 ? TEXT("Spawn") : index == 1 ? TEXT("Update") :
                index == 2 ? TEXT("RenderRibbon") : TEXT("RenderBillboard");
            if (!stringIs(source, TEXT("kind"), kind) || !stringIs(compiled, TEXT("kind"), kind))
            {
                return fail();
            }
            if (index >= 2)
            {
                static const TCHAR* const sourceFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernel"), TEXT("resource"), TEXT("rendererId")};
                static const TCHAR* const compiledFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernelId"), TEXT("resourceId"), TEXT("rendererId")};
                static const TCHAR* const sharedSourceFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernel"), TEXT("resource"), TEXT("rendererId"), TEXT("topologyId")};
                static const TCHAR* const sharedCompiledFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernelId"), TEXT("resourceId"), TEXT("rendererId"), TEXT("topologyId")};
                const auto& rendererId = index == 2 ? descriptor.RendererId : descriptor.SpriteRendererId;
                const auto& flowId = index == 2 ? descriptor.RendererFlowId : descriptor.SpriteFlowId;
                if (!(shared ? exactFields(source, sharedSourceFields) : exactFields(source, sourceFields)) ||
                    !(shared ? exactFields(compiled, sharedCompiledFields) : exactFields(compiled, compiledFields)) ||
                    (shared && (!guidIs(source, TEXT("topologyId"), descriptor.TopologyId) ||
                        !guidIs(compiled, TEXT("topologyId"), descriptor.TopologyId))) ||
                    !nullField(source, TEXT("kernel")) || !nullField(source, TEXT("resource")) ||
                    !nullField(compiled, TEXT("kernelId")) || !nullField(compiled, TEXT("resourceId")) ||
                    sourceId != flowId ||
                    !guidIs(source, TEXT("rendererId"), rendererId) ||
                    !guidIs(compiled, TEXT("rendererId"), rendererId))
                {
                    return fail();
                }
            }
            else
            {
                static const TCHAR* const sourceFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernel"), TEXT("resource")};
                static const TCHAR* const compiledFields[] = {
                    TEXT("id"), TEXT("kind"), TEXT("kernelId"), TEXT("resourceId")};
                auto kernelId = FString{};
                if (!exactFields(source, sourceFields) || !exactFields(compiled, compiledFields) ||
                    !nullField(source, TEXT("resource")) || !nullField(compiled, TEXT("resourceId")) ||
                    !nameField(source, TEXT("kernel"), kernelId) ||
                    !stringIs(compiled, TEXT("kernelId"), kernelId))
                {
                    return fail();
                }
                // Preserve the compiler's ordered kernel table; no extra or
                // unreferenced packet/metadata/kernel can be smuggled in.
                const auto graph = (*sourceKernels)[index]->AsObject();
                const auto exported = (*compiledKernels)[index]->AsObject();
                const auto packet = (*packets)[index]->AsObject();
                if (!graph || !exported || !packet ||
                    !stringIs(graph, TEXT("id"), kernelId) || !stringIs(graph, TEXT("stage"), kind) ||
                    !stringIs(exported, TEXT("id"), kernelId) || !stringIs(exported, TEXT("stage"), kind) ||
                    !stringIs(packet, TEXT("id"), kernelId) || !stringIs(packet, TEXT("stage"), kind))
                {
                    return fail();
                }
                const TArray<TSharedPtr<FJsonValue>>* nodes = nullptr;
                if (!graph->TryGetArrayField(TEXT("nodes"), nodes))
                {
                    return fail();
                }
                for (const auto& value : *nodes)
                {
                    const auto node = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
                    auto uniform = FString{};
                    if (!node)
                    {
                        return fail();
                    }
                    if (node->TryGetStringField(TEXT("uniform"), uniform) &&
                        uniform.StartsWith(TEXT("emitterDelta")))
                    {
                        error = TEXT("Private World GPU Ribbon has no emitter delta-matrix history input; use explicit current rows/position.");
                        return false;
                    }
                }
            }
        }
        return true;
    }
}
