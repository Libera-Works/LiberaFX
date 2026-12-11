// GPU bundle validation: packets, Field slots, Render Graphs and buffer budgets; ULiberaGpuEffectAsset::ValidateProgram.
#include "LiberaGpuEffectAsset.h"
#include "LiberaGpuEffectAssetDetail.h"

namespace LiberaGpuAssetDetail
{
bool NoGpuTopologyDraft(const TSharedPtr<FJsonObject>& object,FString& error, bool allowTopologyDraws)
{
    for (const auto& pair : object->Values)
    {
        const auto key=pair.Key.ToLower();
        if ((key.Contains(TEXT("topology")) || key.Contains(TEXT("ribbon"))) &&
            !(allowTopologyDraws && pair.Key == TEXT("topologyDraws")))
        {
            error=FString::Printf(TEXT("Unsupported GPU Topology/Ribbon draft field '%s'."),*pair.Key);
            return false;
        }
    }
    return true;
}

FString LiberaGpuSha256(const FString& text)
{
    auto utf8 = FTCHARToUTF8(*text, text.Len());
    uint8 digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length(), digest);
    return BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower();
}

bool ValidateFieldPackets(const TArray<FLiberaGpuKernelPacket>& packets, const TArray<FLiberaGpuTextureBinding>& textures, FString& error)
{
    for (const auto& packet : packets)
        for (auto offset = 64; offset + 64 <= packet.Bytes.Num(); offset += 64)
        {
            const auto op = Word(packet.Bytes, offset);
            if (op != 52 && op != 53) continue;
            const auto aux = Word(packet.Bytes, offset + 24);
            if (aux >= uint32(textures.Num()) || !textures[aux].bField || Word(packet.Bytes, offset + 48) != textures[aux].FieldEncoding ||
                (op == 52 && uint32(Components(Word(packet.Bytes, offset + 20))) != textures[aux].FieldComponents))
            {
                error = TEXT("Field sampling packet disagrees with its field contract.");
                return false;
            }
        }
    return true;
}

bool ReadFieldSlot(const TSharedPtr<FJsonObject>& object, FLiberaGpuTextureBinding& binding, FString& error)
{
    const TSharedPtr<FJsonObject>* field = nullptr;
    const TSharedPtr<FJsonObject>* provider = nullptr;
    FString semantic, valueType, unit, sampling, outOfBounds, time, backend, outputId;
    if (!object->TryGetObjectField(TEXT("field"), field) || !field->IsValid() ||
        !(*field)->TryGetStringField(TEXT("semantic"), semantic) || !(*field)->TryGetStringField(TEXT("valueType"), valueType) ||
        !(*field)->TryGetStringField(TEXT("unit"), unit) || !(*field)->TryGetStringField(TEXT("backend"), backend) ||
        !(*field)->TryGetObjectField(TEXT("provider"), provider) || !provider->IsValid() ||
        !(*provider)->TryGetStringField(TEXT("outputId"), outputId))
    {
        error = TEXT("Field2D resources require a field contract with a provider.");
        return false;
    }
    (*field)->TryGetStringField(TEXT("sampling"), sampling);
    (*field)->TryGetStringField(TEXT("outOfBounds"), outOfBounds);
    (*field)->TryGetStringField(TEXT("time"), time);
    auto index = [](const FString& value, std::initializer_list<const TCHAR*> names)
    {
        auto position = 0;
        for (const auto* name : names)
        {
            if (value == name) return position;
            ++position;
        }
        return -1;
    };
    const auto semanticIndex = index(semantic, {TEXT("Custom"), TEXT("Velocity"), TEXT("Density"), TEXT("Temperature"),
        TEXT("Distance"), TEXT("Direction"), TEXT("Tangent"), TEXT("Influence")});
    const auto typeIndex = index(valueType, {TEXT("Scalar"), TEXT("Vector2"), TEXT("Vector3"), TEXT("Vector4")});
    const auto unitIndex = index(unit, {TEXT("None"), TEXT("Normalized"), TEXT("Metres"), TEXT("MetresPerSecond"), TEXT("Kelvin")});
    const auto samplingIndex = sampling.IsEmpty() ? 0 : index(sampling, {TEXT("Linear"), TEXT("Nearest")});
    const auto policyIndex = outOfBounds.IsEmpty() ? 0 : index(outOfBounds, {TEXT("Clamp"), TEXT("Zero"), TEXT("Default")});
    const auto volume = outputId.StartsWith(TEXT("Volume"));
    const auto plane = volume ? outputId.RightChop(6) : outputId;
    const auto channel = plane == TEXT("Velocity") ? 0 : plane == TEXT("Density") ? 2 : plane == TEXT("Temperature") ? 3 : -1;
    if (semanticIndex < 0 || typeIndex < 0 || unitIndex < 0 || samplingIndex < 0 || policyIndex < 0 || channel < 0)
    {
        error = TEXT("Unknown field semantic, type, unit, policy or provider output.");
        return false;
    }
    if (backend != TEXT("Gpu") || (!time.IsEmpty() && time != TEXT("CurrentFrame")))
    {
        error = TEXT("GPU particles read current-frame GPU fields only; previous-frame and CPU fields are not supported here.");
        return false;
    }
    liberafx::field::Descriptor descriptor;
    descriptor.semantic = static_cast<liberafx::field::Semantic>(semanticIndex);
    descriptor.valueType = static_cast<liberafx::field::ValueType>(typeIndex + 1);
    descriptor.unit = static_cast<liberafx::field::Unit>(unitIndex);
    descriptor.sampling = static_cast<liberafx::field::Sampling>(samplingIndex);
    descriptor.outOfBounds = static_cast<liberafx::field::OutOfBounds>(policyIndex);
    const auto components = uint32(liberafx::field::components(descriptor.valueType));
    if (!liberafx::field::validDescriptor(descriptor) ||
        (channel == 0 ? (volume ? components != 3 : components != 2 && components != 3) : components != 1))
    {
        error = TEXT("Field contract and provider output disagree.");
        return false;
    }
    binding.bField = true;
    binding.bFieldVolume = volume;
    binding.bGeneratedPlaneCoordinates = !volume;
    binding.FieldEncoding = uint32(channel) | uint32(policyIndex) << 4 | uint32(samplingIndex) << 8 | (volume ? 1u << 9 : 0u);
    binding.FieldComponents = components;
    return true;
}

bool ValidatePacket(const FLiberaGpuKernelPacket& packet, int32 capacity,
    const TArray<uint8>& resourceKinds, FString& error)
{
    auto fail = [&error](const TCHAR* message) { error = message; return false; };
    const auto& bytes = packet.Bytes;
    if (bytes.Num() < 64 || FMemory::Memcmp(bytes.GetData(), "LGPK", 4) != 0 ||
        Word(bytes, 4) != 1 || Word(bytes, 8) != 64 || Word(bytes, 24) != 80 ||
        Word(bytes, 28) != 48 || Word(bytes, 20) != uint32(packet.bUpdate) ||
        Word(bytes, 48) > 1 || Word(bytes, 56) || Word(bytes, 60))
        return fail(TEXT("Invalid GPU packet header."));
    auto count = Word(bytes, 12);
    auto registers = Word(bytes, 16);
    const auto customStride = Word(bytes, 52);
    if (registers > ULiberaGpuEffectAsset::MaximumRegisters || count < registers ||
        count > uint64(registers) + liberafx::gpu::kLbGpuAttributeTypes.size() + customStride || uint64(count) * 64 + 64 != uint64(bytes.Num()) ||
        liberafx::gpu::gpuParticleStorageBytes(capacity, customStride) + uint64(capacity) * registers * 16 > ULiberaGpuEffectAsset::MaximumGpuBytes)
        return fail(TEXT("GPU packet or scratch memory limit exceeded."));

    static constexpr auto attrTypes = liberafx::gpu::kLbGpuAttributeTypes;
    static constexpr uint32 uniformTypes[] = {0, 0, 5, 6, 6, 6, 6};
    TArray<uint32> types;
    types.Reserve(registers);
    uint32 writes = 0;
    TSet<uint32> customWrites;
    for (uint32 i = 0; i < count; ++i)
    {
        auto base = int32(64 + i * 64);
        auto op = Word(bytes, base);
        auto dst = Word(bytes, base + 4);
        uint32 args[] = {Word(bytes, base + 8), Word(bytes, base + 12),
            Word(bytes, base + 16), Word(bytes, base + 28)};
        auto d = Word(bytes, base + 28);
        auto type = Word(bytes, base + 20);
        auto aux = Word(bytes, base + 24);
        if ((op > 43 && (op < 52 || op > 59)) || type > 6) return fail(TEXT("Unknown GPU opcode or type."));
        auto arity = 0;
        if (op >= 3 && op <= 6) arity = 2;
        else if (op == 7 || op == 8 || op == 12 || op == 13 || op == 16 || op == 17 || op == 18) arity = 1;
        else if (op == 9 || op == 15) arity = 3;
        else if (op == 10 || op == 11) arity = 2;
        else if (op == 14) arity = Components(type);
        else if (op == 19 || (op >= 20 && op <= 23) || op == 25 ||
            (op >= 27 && op <= 29) || op == 36) arity = 1;
        else if (op == 24 || op == 26 || (op >= 33 && op <= 35) || op == 37) arity = 2;
        else if (op >= 30 && op <= 32) arity = 3;
        else if (op >= 38 && op <= 40) arity = 4;
        else if (op == 41 || op == 52 || op == 53 || op == 54 || op == 55 || op == 57 || op == 58) arity = 1;
        else if (op == 56) arity = 3;
        else if (op == 42 || op == 43) arity = 2;
        for (auto j = 0; j < 4; ++j)
            if ((j < arity && args[j] >= uint32(types.Num())) ||
                (j >= arity && args[j] != kLbMissing && !(op == 41 && type == 5 && j == 3)))
                return fail(TEXT("GPU packet has an invalid or forward register reference."));
        if ((i < registers && (op == 18 || dst != i)) ||
            (i >= registers && (op != 18 || dst != kLbMissing)))
            return fail(TEXT("GPU packet must contain SSA instructions followed by stores."));

        auto valid = false;
        if (op == 0)
        {
            valid = aux == 0;
            if (IsFloat(type))
            {
                for (auto j = 0; j < Components(type); ++j)
                {
                    auto bits = Word(bytes, base + 32 + j * 4);
                    valid &= (bits & 0x7f800000u) != 0x7f800000u;
                }
            }
            else if (type == 3) valid &= Word(bytes, base + 48) <= 1;
        }
        else if (op == 1 || op == 18)
        {
            valid = liberafx::gpu::validGpuAttribute(aux, type, customStride);
            if (op == 18 && valid)
            {
                valid = types[args[0]] == type && (aux < attrTypes.size() ? (writes & (1u << aux)) == 0 : !customWrites.Contains(aux));
                if (aux < attrTypes.size()) writes |= 1u << aux; else customWrites.Add(aux);
            }
        }
        // 12 particle index, 22 quality tier (#109): Float.
        // #128 Owner Discontinuity (FieldMappings rows 16-21): 24 Happened, 25 Kind, 26 Distance (Float), 27 Offset (Float3),
        // 28-31 the Delta Matrix rows (Float4).
        else if (op == 2 && aux >= 24 && aux <= 31) valid = type == (aux <= 26 ? 0u : aux == 27 ? 5u : 6u);
        else if (op == 2) valid = aux == 12 || aux == 22 ? type == 0 : aux < UE_ARRAY_COUNT(uniformTypes) && type == uniformTypes[aux];
        else if ((op >= 3 && op <= 6) || (op >= 9 && op <= 11) || op == 24 ||
            op == 26 || op == 30 || op == 31)
        {
            valid = aux == 0 && ((op == 26 || op == 30 || op == 31) ? IsFloat(type) : IsNumeric(type));
            auto exact = false;
            for (auto j = 0; j < arity; ++j)
            {
                auto input = types[args[j]];
                exact |= input == type;
                valid &= input == type || (input == 0 && IsFloat(type));
            }
            valid &= exact;
        }
        else if (op == 7 || op == 8) valid = aux == 0 && IsFloat(type) && types[args[0]] == type;
        else if (op == 12) valid = aux == 0 && type >= 4 && type <= 6 && types[args[0]] == type;
        else if (op == 13) valid = aux == 0 && type == 0 && types[args[0]] >= 4 && types[args[0]] <= 6;
        else if (op == 14)
        {
            valid = aux == 0 && type >= 4 && type <= 6;
            for (auto j = 0; j < arity; ++j) valid &= types[args[j]] == 0;
        }
        else if (op == 15) valid = aux == 0 && types[args[0]] == 3 && types[args[1]] == type && types[args[2]] == type;
        else if (op == 16) valid = aux == 0 && type == 0 && types[args[0]] == 2;
        else if (op == 17) valid = type == 0 && types[args[0]] >= 4 && types[args[0]] <= 6 && aux < uint32(Components(types[args[0]]));
        else if (op == 19 || op == 25) valid = aux == 0 && IsNumeric(type) && types[args[0]] == type;
        else if ((op >= 20 && op <= 23) || (op >= 27 && op <= 29) || op == 36)
            valid = aux == 0 && IsFloat(type) && types[args[0]] == type;
        else if (op == 32) valid = aux == 0 && IsFloat(type) && types[args[0]] == type &&
            types[args[1]] == 4 && types[args[2]] == 4;
        else if (op == 33) valid = aux == 0 && type == 0 && types[args[0]] == types[args[1]] &&
            types[args[0]] >= 4 && types[args[0]] <= 6;
        else if (op == 34) valid = aux == 0 && type == 5 && types[args[0]] == 5 && types[args[1]] == 5;
        else if (op == 35) valid = aux == 0 && type == 0 && types[args[0]] == types[args[1]] && IsFloat(types[args[0]]);
        else if (op == 37) valid = aux == 0 && type == 0 && types[args[0]] == 5 && types[args[1]] == 2;
        else if (op == 41)
        {
            valid = (type == 4 || type == 5) && types[args[0]] == type;
            valid &= aux < uint32(resourceKinds.Num());
            if (valid) valid &= resourceKinds[int32(aux)] == LiberaGpuFlowMapSlot;
            if (type == 4)
                valid &= d == kLbMissing;
            else
            {
                auto axisU = d & 3u;
                auto axisV = (d >> 2) & 3u;
                float minimumU, minimumV, rangeU, rangeV;
                auto bitsU = Word(bytes, base + 32);
                auto bitsV = Word(bytes, base + 36);
                auto bitsRangeU = Word(bytes, base + 40);
                auto bitsRangeV = Word(bytes, base + 44);
                FMemory::Memcpy(&minimumU, &bitsU, sizeof(minimumU));
                FMemory::Memcpy(&minimumV, &bitsV, sizeof(minimumV));
                FMemory::Memcpy(&rangeU, &bitsRangeU, sizeof(rangeU));
                FMemory::Memcpy(&rangeV, &bitsRangeV, sizeof(rangeV));
                valid &= (d & ~0xfu) == 0 && axisU <= 2 && axisV <= 2 && axisU != axisV &&
                    FMath::IsFinite(minimumU) && FMath::IsFinite(minimumV) &&
                    FMath::IsFinite(rangeU) && FMath::IsFinite(rangeV) && rangeU > 0 && rangeV > 0;
            }
        }
        else if (op == 42 || op == 43)
        {
            valid = aux == 0 && type == 3 && types[args[0]] == 0 && types[args[1]] == 0;
        }
        else if (op == 52 || op == 53)
        {
            // Sample Field / Field Inside: a Float3 simulation-space position into a Field2D slot, or a
            // Fluid 3D volume slot (encoding bit 0x200).
            valid = aux < uint32(resourceKinds.Num()) && resourceKinds[int32(aux)] == LiberaGpuFieldSlot &&
                types[args[0]] == 5 && (op == 53 ? type == 3 : IsFloat(type)) && (Word(bytes, base + 48) & ~0x3ffu) == 0 &&
                (Word(bytes, base + 48) & 15u) != 1u && (Word(bytes, base + 48) & 15u) <= 3u && ((Word(bytes, base + 48) >> 4) & 15u) <= 2u;
            for (auto j = 0; j < 4 && valid; ++j)
            {
                auto bits = Word(bytes, base + 32 + j * 4);
                valid &= (bits & 0x7f800000u) != 0x7f800000u;
            }
        }
        else if (op == 54)
        {
            // World Field (W6-1): a Float3 effect-space position; aux = Field index, Integer0 = output selector.
            const auto selector = Word(bytes, base + 48);
            // 4, 7, 10, 14, 20 are Float3; 23 (#103 carried colour) is Float4.
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14 || selector == 20;
            valid = aux < 4096u && types[args[0]] == 5 && type == (selector == 23 ? 6u : vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 || (selector >= 17 && selector <= 20) ||
                 selector == 23);
        }
        else if (op >= 57 && op <= 59)
        {
            // Point Sets: aux = set index (Sample, Count), Integer0 = domain or attribute, Float0 = random stream
            // (vertex, surface) or sweep duration (#105 curve picks 2 curve, 3 sweep, 4 uniform).
            const auto selector = Word(bytes, base + 48);
            auto streamBits = Word(bytes, base + 32);
            float stream;
            FMemory::Memcpy(&stream, &streamBits, sizeof(stream));
            if (op == 57) valid = aux < 64u && selector <= 4 && type == 6 && types[args[0]] == 0 &&
                (selector <= 1 ? stream >= 0 && stream <= 1000 : selector == 3 ? stream > 0 && FMath::IsFinite(stream) : stream == 0);
            else if (op == 58) valid = aux == 0 && selector <= 7 && types[args[0]] == 6 &&
                type == (selector <= 1 || selector >= 6 ? 5u : selector == 3 || selector == 4 ? 4u : 6u);
            else valid = aux < 64u && selector <= 1 && type == 0;
        }
        else if (op == 55 || op == 56)
        {
            // Scene Depth (W7c): aux = the SceneDepth slot, Integer0 = output, Float0 = thickness.
            const auto selector = Word(bytes, base + 48);
            const auto vector = op == 55 ? selector == 4 || selector == 7 : selector <= 1;
            auto thicknessBits = Word(bytes, base + 32);
            float thickness;
            FMemory::Memcpy(&thickness, &thicknessBits, sizeof(thickness));
            valid = aux < uint32(resourceKinds.Num()) && resourceKinds[int32(aux)] == LiberaGpuSceneDepthSlot &&
                (op == 55 ? selector == 1 || selector == 2 || selector == 4 || selector == 7 : selector <= 2) &&
                type == (vector ? 5u : 0u) && types[args[0]] == 5 && (op == 55 || (types[args[1]] == 5 && types[args[2]] == 5)) &&
                FMath::IsFinite(thickness) && thickness > 0 && thickness <= 1e6f;
        }
        else if (op >= 38 && op <= 40)
        {
            valid = aux == 0 && type == (op == 40 ? 5u : 0u) && types[args[0]] == 5 &&
                types[args[1]] == 2 && types[args[2]] == 1 && types[args[3]] == 0;
            for (auto j = 2; j < 4 && valid; ++j)
            {
                auto parameter = int32(64 + args[j] * 64);
                if (Word(bytes, parameter) != 0) continue;
                if (j == 2)
                {
                    auto octaves = int32(Word(bytes, parameter + 48));
                    valid &= octaves >= 1 && octaves <= 8;
                }
                else
                {
                    auto bits = Word(bytes, parameter + 32);
                    float gain;
                    FMemory::Memcpy(&gain, &bits, sizeof(gain));
                    valid &= gain >= 0 && gain <= 1;
                }
            }
        }
        if (!valid) return fail(TEXT("GPU packet has an invalid operation, type, or payload."));
        for (auto j = 0; j < 4; ++j)
        {
            auto floatBits = Word(bytes, base + 32 + j * 4);
            auto integerBits = Word(bytes, base + 48 + j * 4);
            // Field2D (52/53) carries a default value and an encoding (checked above); World Field (54) a selector.
            if (op == 52 || op == 53) continue;
            if (op == 54) { if (floatBits || (j > 0 && integerBits)) return fail(TEXT("GPU packet has nonzero inactive payload fields.")); continue; }
            if (op == 55 || op == 56) { if ((j > 0 && (floatBits || integerBits))) return fail(TEXT("GPU packet has nonzero inactive payload fields.")); continue; }
            if (op >= 57 && op <= 59) { if ((j > 0 && (floatBits || integerBits)) || (op != 57 && floatBits)) return fail(TEXT("GPU packet has nonzero inactive payload fields.")); continue; }
            if ((op != 0 && op != 41 && (floatBits || integerBits)) ||
                (op == 41 && ((j == 0 ? integerBits > 2 : integerBits != 0) || (type == 4 && floatBits))) ||
                (op == 0 && IsFloat(type) && (integerBits || (j >= Components(type) && floatBits))) ||
                (op == 0 && !IsFloat(type) && (floatBits || (j > 0 && integerBits))))
                return fail(TEXT("GPU packet has nonzero inactive payload fields."));
        }
        if (i < registers) types.Add(type);
    }
    if (Word(bytes, 48) != uint32(packet.bUpdate && !(writes & (1u << 5))))
        return fail(TEXT("GPU packet default age flag disagrees with stores."));
    return true;
}

bool ReadGpuRenderGraph(const TSharedPtr<FJsonObject>& binding, FLiberaGpuFlowStep& step, FString& error, bool model, bool metaball,
    bool ribbon)
{
    const TSharedPtr<FJsonObject>* graph = nullptr;
    FString encoded;
    double stride = 0;
    const TArray<TSharedPtr<FJsonValue>>* outputs = nullptr;
    if (!binding->TryGetObjectField(TEXT("renderGraph"), graph) || !(*graph)->TryGetStringField(TEXT("base64"), encoded) ||
        encoded.Len() > 1024 * 1024 || !(*graph)->TryGetNumberField(TEXT("stride"), stride) || stride < 1 || stride > 64 ||
        stride != FMath::FloorToDouble(stride) || !(*graph)->TryGetArrayField(TEXT("outputs"), outputs) ||
        !FBase64::Decode(encoded, step.RenderPacket))
    {
        error = TEXT("A GPU sprite renderer requires its compiled Render Graph.");
        return false;
    }
    step.RenderStride = int32(stride);
    const auto& bytes = step.RenderPacket;
    const auto count = bytes.Num() >= 64 ? Word(bytes, 12) : 0u;
    const auto registers = bytes.Num() >= 64 ? Word(bytes, 16) : 0u;
    if (bytes.Num() < 64 || bytes[0] != 'L' || bytes[1] != 'G' || bytes[2] != 'P' || bytes[3] != 'K' ||
        Word(bytes, 8) != 64 || Word(bytes, 20) != 2 || count == 0 || count > 8192 || registers == 0 || registers > 8192 ||
        uint64(bytes.Num()) != 64ull + uint64(count) * 64ull)
    {
        error = TEXT("Invalid GPU Render Graph packet.");
        return false;
    }
    auto writes = 0u;
    for (auto n = 0u; n < count; ++n)
    {
        const auto o = 64 + n * 64;
        const auto op = Word(bytes, o), dst = Word(bytes, o + 4), type = Word(bytes, o + 20), aux = Word(bytes, o + 24);
        const bool knownOp = op <= 17 || op == 18 || (op >= 19 && op <= 36) || op == 42 || op == 43;
        auto refs = true;
        for (const auto offset : {8u, 12u, 16u, 28u})
        {
            const auto r = Word(bytes, o + offset);
            refs &= r == kLbMissing || r < registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!knownOp || !refs || type > 6 || (op != 18 && dst >= registers) ||
            (op == 1 && aux > 11) || (op == 2 && aux != 1 && (aux < 13 || aux > 23) && !(ribbon && aux == 24 && type == 5)) ||
            (op == 18 && (aux + width > uint32(step.RenderStride))))
        {
            error = TEXT("GPU Render Graph packet contains an unsupported instruction.");
            return false;
        }
        writes += op == 18;
    }
    TMap<FString, int32> slots;
    for (const auto& value : *outputs)
    {
        const auto object = value.IsValid() ? value->AsObject() : nullptr;
        FString id;
        double offset = -1, width = 0;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || !object->TryGetNumberField(TEXT("offset"), offset) ||
            !object->TryGetNumberField(TEXT("width"), width) || offset < 0 || width < 1 || offset + width > stride ||
            slots.Contains(id))
        {
            error = TEXT("Invalid GPU Render Graph output layout.");
            return false;
        }
        const auto expected = (id == TEXT("radius") || id == TEXT("weight")) ? 1.0 : id == TEXT("size") ? 2.0 : id == TEXT("color") ? 4.0 : 3.0;
        if (width != expected) { error = TEXT("GPU Render Graph output does not match its renderer contract."); return false; }
        slots.Add(id, int32(offset));
    }
    if (ribbon)
    {
        // GpuTopologyRender reads the Ribbon contract at fixed offsets (GpuRenderKernel.RibbonOutputs, stride 12).
        const auto* position = slots.Find(TEXT("position"));
        const auto* size = slots.Find(TEXT("size"));
        const auto* color = slots.Find(TEXT("color"));
        const auto* normal = slots.Find(TEXT("normal"));
        if (step.RenderStride != 12 || slots.Num() != 4 || !position || *position != 0 || !size || *size != 3 ||
            !color || *color != 5 || !normal || *normal != 9 || writes == 0)
        {
            error = TEXT("A GPU ribbon Render Graph must write position, size, color and normal in the Ribbon layout (stride 12).");
            return false;
        }
        step.RenderPositionSlot = 0;
        step.RenderSizeSlot = 3;
        step.RenderColorSlot = 5;
        return true;
    }
    if (metaball)
    {
        const TCHAR* ids[] = {TEXT("position"), TEXT("radius"), TEXT("weight"), TEXT("color")};
        int32 found[4]{};
        for (auto n = 0; n < 4; ++n)
        {
            const auto* slot = slots.Find(ids[n]);
            if (!slot || writes == 0)
            {
                error = TEXT("A GPU metaball Render Graph must declare position, radius, weight and color.");
                return false;
            }
            found[n] = *slot;
        }
        step.bMetaball = true;
        step.RenderPositionSlot = found[0];
        step.RenderRightSlot = found[1];
        step.RenderUpSlot = found[2];
        step.RenderColorSlot = found[3];
        return true;
    }
    if (model)
    {
        const TCHAR* ids[] = {TEXT("position"), TEXT("xAxis"), TEXT("yAxis"), TEXT("zAxis"), TEXT("scale"), TEXT("color")};
        int32 found[6]{};
        for (auto n = 0; n < 6; ++n)
        {
            const auto* slot = slots.Find(ids[n]);
            if (!slot || writes == 0)
            {
                error = TEXT("A GPU model Render Graph must declare position, xAxis, yAxis, zAxis, scale and color.");
                return false;
            }
            found[n] = *slot;
        }
        step.bModel = true;
        step.RenderPositionSlot = found[0];
        step.RenderRightSlot = found[1];
        step.RenderUpSlot = found[2];
        step.RenderZAxisSlot = found[3];
        step.RenderScaleSlot = found[4];
        step.RenderColorSlot = found[5];
        return true;
    }
    const auto* position = slots.Find(TEXT("position"));
    const auto* right = slots.Find(TEXT("right"));
    const auto* up = slots.Find(TEXT("up"));
    const auto* size = slots.Find(TEXT("size"));
    const auto* color = slots.Find(TEXT("color"));
    if (!position || !right || !up || !size || !color || writes == 0)
    {
        error = TEXT("A GPU sprite Render Graph must declare position, right, up, size and color.");
        return false;
    }
    step.RenderPositionSlot = *position;
    step.RenderRightSlot = *right;
    step.RenderUpSlot = *up;
    step.RenderSizeSlot = *size;
    step.RenderColorSlot = *color;
    return true;
}

bool LiberaGpuBufferBudget(const TArray<FLiberaGpuKernelPacket>& kernels, int32 capacity, FString& error)
{
    uint32 registers = 0;
    const auto customStride = kernels.IsEmpty() ? 0u : Word(kernels[0].Bytes, 52);
    uint64 programBytes = 0;
    for (const auto& kernel : kernels)
    {
        if (Word(kernel.Bytes, 52) != customStride) { error = TEXT("GPU kernel custom layouts disagree."); return false; }
        registers = FMath::Max(registers, Word(kernel.Bytes, 16));
        programBytes += uint64(kernel.Bytes.Num());
    }
    if (liberafx::gpu::gpuParticleStorageBytes(capacity, customStride) + uint64(capacity) * registers * 16 + programBytes > ULiberaGpuEffectAsset::MaximumGpuBytes)
    {
        error = TEXT("Combined GPU particle, register, and instruction buffer budget exceeded.");
        return false;
    }
    return true;
}

bool BoundedJsonDepth(const FString& text)
{
    auto depth = 0;
    auto quoted = false;
    auto escaped = false;
    for (auto c : text)
    {
        if (c == 0)
        {
            return false; // Never let a C-string consumer ignore a suffix.
        }
        if (quoted)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (c == TEXT('\\'))
            {
                escaped = true;
            }
            else if (c == TEXT('"'))
            {
                quoted = false;
            }
        }
        else if (c == TEXT('"'))
        {
            quoted = true;
        }
        else if (c == TEXT('{') || c == TEXT('['))
        {
            if (++depth > 32)
            {
                return false;
            }
        }
        else if (c == TEXT('}') || c == TEXT(']'))
        {
            if (--depth < 0)
            {
                return false;
            }
        }
    }
    return !quoted && depth == 0;
}
}

uint32 ULiberaGpuEffectAsset::GetCustomFloatStride() const
{
    return Kernels.IsEmpty() || Kernels[0].Bytes.Num() < 64 ? 0u : Word(Kernels[0].Bytes, 52);
}

bool ULiberaGpuEffectAsset::ValidateProgram(FString& error) const
{
    if (Capacity <= 0 || uint64(Capacity) * 80 > MaximumGpuBytes || Kernels.Num() > 64 ||
        Flow.Num() > 128 || Textures.Num() > int32(liberafx::gpu::kLbGpuMaxFlowResources)) // limit gpu-texture-slots
    {
        error = TEXT("Invalid GPU program limits.");
        return false;
    }
    if (ContentHash != LiberaGpuSha256(CanonicalJson))
    {
        error = TEXT("GPU program IR hash mismatch.");
        return false;
    }
    TArray<uint8> resourceKinds;
    for (const auto& texture : Textures)
    {
        FGuid producer;
        const auto generatedOutputValid = texture.bField
            ? (texture.bFieldVolume ? texture.GeneratedOutputId == TEXT("VolumeOutput") && !texture.bGeneratedPlaneCoordinates
                : texture.GeneratedOutputId == TEXT("FieldOutput") && texture.bGeneratedPlaneCoordinates)
            : !texture.bFlowMap && (texture.GeneratedOutputId == TEXT("DyeOutput") || texture.GeneratedOutputId == TEXT("ColorOutput") || texture.GeneratedOutputId == TEXT("FieldOutput"));
        if ((texture.IsGenerated() && (texture.bBuiltinWhite || texture.Texture ||
                !FGuid::Parse(texture.GeneratedProducerNodeId, producer) || !producer.IsValid() || !generatedOutputValid)) ||
            (texture.bSceneDepth && (texture.IsGenerated() || texture.bBuiltinWhite || texture.Texture || texture.bField || texture.bFlowMap)) ||
            (!texture.IsGenerated() && !texture.bSceneDepth && (texture.bField || (texture.bBuiltinWhite && texture.Texture) || (!texture.bBuiltinWhite && !texture.Texture))))
        {
            error = TEXT("Missing GPU texture dependency.");
            return false;
        }
        resourceKinds.Add(texture.bField ? LiberaGpuFieldSlot : texture.bFlowMap ? LiberaGpuFlowMapSlot :
            texture.bSceneDepth ? LiberaGpuSceneDepthSlot : LiberaGpuTextureSlot);
    }
    // The interpreter binds one Fluid 3D Published buffer per program.
    FString volumeProducer;
    for (const auto& texture : Textures)
    {
        if (!texture.bFieldVolume) continue;
        if (!volumeProducer.IsEmpty() && volumeProducer != texture.GeneratedProducerNodeId)
        {
            error = TEXT("A GPU particle program can read the fields of one Fluid 3D only.");
            return false;
        }
        volumeProducer = texture.GeneratedProducerNodeId;
    }
    for (const auto& packet : Kernels)
        if (!ValidatePacket(packet, Capacity, resourceKinds, error)) return false;
    if (!ValidateFieldPackets(Kernels, Textures, error)) return false;
    if (!LiberaGpuBufferBudget(Kernels, Capacity, error)) return false;
    auto seenSpawn = false;
    auto seenUpdate = false;
    auto seenRender = false;
    for (const auto& step : Flow)
    {
        if (step.Kind == TEXT("Spawn") || step.Kind == TEXT("Update"))
        {
            auto update = step.Kind == TEXT("Update");
            if (!Kernels.IsValidIndex(step.Index) || Kernels[step.Index].bUpdate != update ||
                seenRender || (update ? seenUpdate : seenSpawn) || (!update && seenUpdate))
            {
                error = TEXT("Invalid GPU dispatch flow.");
                return false;
            }
            if (update) seenUpdate = true; else seenSpawn = true;
        }
        else if (step.Kind == TEXT("RenderSprite"))
        {
            // A render step has no texture: its textures come only through its materials.
            if (step.Index != INDEX_NONE ||
                (step.BillboardBlend != ELiberaGpuBillboardBlend::Alpha && step.BillboardBlend != ELiberaGpuBillboardBlend::Additive) ||
                !FMath::IsFinite(step.SizeScale) || step.SizeScale <= 0 || step.SizeScale > 10000)
            {
                error = TEXT("Invalid GPU render step texture, blend mode, or sizeScale.");
                return false;
            }
            if (step.bSpriteAnimation)
            {
                if (step.SpritePartCount < 0 || step.SpritePartCount > 32 || step.SpriteValues.Num() > 1'200'000)
                {
                    error = TEXT("Invalid saved particle sprite capacity.");
                    return false;
                }
                auto values = TArray<double>{};
                values.Reserve(step.SpriteValues.Num());
                for (const auto value : step.SpriteValues)
                {
                    values.Add(value);
                }
                auto sprite = liberafx::ParticleSpriteAnimation{};
                if (sprite.configure(values.GetData(), values.Num(), step.SpritePartCount) != liberafx::Result::Ok ||
                    !sprite.gpuCompatible())
                {
                    error = TEXT("Invalid saved particle sprite timeline.");
                    return false;
                }
            }
            seenRender = true;
        }
        else
        {
            error = TEXT("Unsupported GPU flow step.");
            return false;
        }
    }
    return true;
}

#if WITH_EDITOR
EDataValidationResult ULiberaGpuEffectAsset::IsDataValid(FDataValidationContext& context) const
{
    FString error;
    if (!ValidateProgram(error))
    {
        context.AddError(FText::FromString(error));
        return EDataValidationResult::Invalid;
    }
    return EDataValidationResult::Valid;
}
#endif

bool LiberaGpuAssetDetail::ReadGpuTopologyCustom(const TSharedPtr<FJsonObject>& draw, FLiberaGpuTopologyDraw& output, FString& error)
{
    const TSharedPtr<FJsonObject>* object = nullptr;
    FString encoded;
    double stride = 0, linkTo = 0, widthOffset = 0, color = 0;
    const TArray<TSharedPtr<FJsonValue>>* inputs = nullptr;
    const auto whole = [](double value, double maximum) { return FMath::IsFinite(value) && value >= 0 && value <= maximum && FMath::FloorToDouble(value) == value; };
    if (!draw->TryGetObjectField(TEXT("custom"), object) || !(*object)->TryGetStringField(TEXT("packet"), encoded) || encoded.Len() > 1024 * 1024 ||
        !(*object)->TryGetNumberField(TEXT("stride"), stride) || !whole(stride, 64) || stride < 6 ||
        !(*object)->TryGetNumberField(TEXT("linkTo"), linkTo) || !whole(linkTo, stride - 1) ||
        !(*object)->TryGetNumberField(TEXT("width"), widthOffset) || !whole(widthOffset, stride - 1) ||
        !(*object)->TryGetNumberField(TEXT("color"), color) || !whole(color, stride - 4) ||
        !(*object)->TryGetBoolField(TEXT("wrap"), output.bCustomWrap) || !(*object)->TryGetArrayField(TEXT("inputs"), inputs) ||
        inputs->Num() % 4 != 0 || inputs->Num() > 4 * 32 || !FBase64::Decode(encoded, output.CustomPacket))
    {
        error = TEXT("Invalid GPU Custom Topology.");
        return false;
    }
    output.CustomStride = uint32(stride);
    output.CustomLinkTo = uint32(linkTo);
    output.CustomWidth = uint32(widthOffset);
    output.CustomColor = uint32(color);
    output.CustomInputs.Reset();
    for (auto index = 0; index < inputs->Num(); index += 4)
    {
        double values[4]{};
        for (auto lane = 0; lane < 4; ++lane)
            if (!(*inputs)[index + lane].IsValid() || !(*inputs)[index + lane]->TryGetNumber(values[lane]) || !FMath::IsFinite(values[lane]))
            {
                error = TEXT("Invalid GPU Custom Topology input.");
                return false;
            }
        // Kinds 0..5 (LbRibbonTopologyCustom.cpp); nearest: radius > 0; birth offset: |n| <= 65536.
        const auto nearest = values[0] == 2 || values[0] == 3;
        if (!whole(values[0], 5) || !whole(values[1], 2) || (!nearest && values[1] != 0) ||
            (nearest && !(values[2] > 0 && values[2] <= 1e15)) || (values[0] == 4 && FMath::Abs(values[2]) > 65536))
        {
            error = TEXT("Invalid GPU Custom Topology input.");
            return false;
        }
        output.CustomInputs.Add(FVector4f(float(values[0]), float(values[1]), float(values[2]), 0));
    }
    const auto& bytes = output.CustomPacket;
    const auto count = bytes.Num() >= 64 ? Word(bytes, 12) : 0u;
    const auto registers = bytes.Num() >= 64 ? Word(bytes, 16) : 0u;
    if (bytes.Num() < 64 || bytes[0] != 'L' || bytes[1] != 'G' || bytes[2] != 'P' || bytes[3] != 'K' ||
        Word(bytes, 8) != 64 || Word(bytes, 20) != 2 || count == 0 || count > 8192 || registers == 0 || registers > 8192 ||
        uint64(bytes.Num()) != 64ull + uint64(count) * 64ull)
    {
        error = TEXT("Invalid GPU Custom Topology packet.");
        return false;
    }
    for (auto n = 0u; n < count; ++n)
    {
        const auto o = 64 + n * 64;
        const auto op = Word(bytes, o), dst = Word(bytes, o + 4), type = Word(bytes, o + 20), aux = Word(bytes, o + 24);
        const bool knownOp = op <= 17 || op == 18 || (op >= 19 && op <= 36) || op == 42 || op == 43;
        auto refs = true;
        for (const auto offset : {8u, 12u, 16u, 28u})
        {
            const auto r = Word(bytes, o + offset);
            refs &= r == kLbMissing || r < registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        // Inputs: time (1) and the topology inputs (32 + k); no view or draw rows.
        if (!knownOp || !refs || type > 6 || (op != 18 && dst >= registers) || (op == 1 && aux > 11) ||
            (op == 2 && aux != 1 && (aux < 32 || aux >= 32u + uint32(output.CustomInputs.Num()))) ||
            (op == 18 && aux + width > output.CustomStride))
        {
            error = TEXT("GPU Custom Topology packet contains an unsupported instruction.");
            return false;
        }
    }
    return true;
}
