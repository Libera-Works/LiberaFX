#include "LibraGpuEffectAsset.h"
#include "LibraParticleSpriteData.h"
#include "LibraGpuRibbonDeliveryReader.h"
#include "Gpu/LibraGpuRibbonMaterialApproval.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include "liberafx/LbField.h"

#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Misc/Base64.h"
#include "Misc/DataValidation.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
constexpr uint32 Missing = MAX_uint32;

// Import-time schema checks, never a per-frame scan. Unknown draft metadata
// must not be silently reduced to an older billboard program by this reader.
template <SIZE_T count>
bool KnownGpuFields(const TSharedPtr<FJsonObject>& object,const TCHAR* const (&allowed)[count],
    const TCHAR* context,FString& error)
{
    for (const auto& pair : object->Values)
    {
        auto known=false;
        for (const auto field : allowed)
        {
            known=known || pair.Key==field;
        }
        if (!known)
        {
            error=FString::Printf(TEXT("Unsupported GPU %s field '%s'; this reader cannot ignore unknown Topology/Ribbon metadata."),
                context,*pair.Key);
            return false;
        }
    }
    return true;
}

bool NoGpuTopologyDraft(const TSharedPtr<FJsonObject>& object,FString& error, bool allowShared = false)
{
    for (const auto& pair : object->Values)
    {
        const auto key=pair.Key.ToLower();
        if ((key.Contains(TEXT("topology")) || key.Contains(TEXT("ribbon"))) &&
            !(allowShared && pair.Key == TEXT("sharedTopology")))
        {
            error=FString::Printf(TEXT("Unsupported GPU Topology/Ribbon draft field '%s'."),*pair.Key);
            return false;
        }
    }
    return true;
}

uint32 Word(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
        uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}

int32 Components(uint32 type)
{
    return type >= 4 && type <= 6 ? int32(type - 2) : 1;
}

bool IsFloat(uint32 type) { return type == 0 || (type >= 4 && type <= 6); }
bool IsNumeric(uint32 type) { return IsFloat(type) || type == 1 || type == 2; }

FString LibraGpuSha256(const FString& text)
{
    auto utf8 = FTCHARToUTF8(*text, text.Len());
    uint8 digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length(), digest);
    return BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower();
}

// Field sampling instructions must agree with the slot's contract.
bool ValidateFieldPackets(const TArray<FLibraGpuKernelPacket>& packets, const TArray<FLibraGpuTextureBinding>& textures, FString& error)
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

// Reads a Field2D slot's contract (#82) and checks it with the shared Core rules.
bool ReadFieldSlot(const TSharedPtr<FJsonObject>& object, FLibraGpuTextureBinding& binding, FString& error)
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
    const auto channel = outputId == TEXT("Velocity") ? 0 : outputId == TEXT("Density") ? 2 : outputId == TEXT("Temperature") ? 3 : -1;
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
    if (!liberafx::field::validDescriptor(descriptor) || (channel == 0 ? components != 2 && components != 3 : components != 1))
    {
        error = TEXT("Field contract and provider output disagree.");
        return false;
    }
    binding.bField = true;
    binding.bGeneratedPlaneCoordinates = true;
    binding.FieldEncoding = uint32(channel) | uint32(policyIndex) << 4 | uint32(samplingIndex) << 8;
    binding.FieldComponents = components;
    return true;
}

// Texture slot kinds a packet may sample: 1 = static Flow Map, 2 = Field2D (#82).
enum : uint8 { LibraGpuTextureSlot = 0, LibraGpuFlowMapSlot = 1, LibraGpuFieldSlot = 2 };

bool ValidatePacket(const FLibraGpuKernelPacket& packet, int32 capacity,
    const TArray<uint8>& resourceKinds, FString& error)
{
    auto fail = [&error](const TCHAR* message) { error = message; return false; };
    const auto& bytes = packet.Bytes;
    if (bytes.Num() < 64 || FMemory::Memcmp(bytes.GetData(), "LGPK", 4) != 0 ||
        (Word(bytes, 4) != 1 && Word(bytes, 4) != 2) || Word(bytes, 8) != 64 || Word(bytes, 24) != 80 ||
        Word(bytes, 28) != 48 || Word(bytes, 20) != uint32(packet.bUpdate) ||
        Word(bytes, 48) > 1 || (Word(bytes, 4) == 1 && Word(bytes, 52)) || Word(bytes, 56) || Word(bytes, 60))
        return fail(TEXT("Invalid GPU packet header."));
    auto count = Word(bytes, 12);
    auto registers = Word(bytes, 16);
    const auto customStride = Word(bytes, 52);
    if (registers > ULibraGpuEffectAsset::MaximumRegisters || count < registers ||
        count > uint64(registers) + liberafx::gpu::kGpuAttributeTypes.size() + customStride || uint64(count) * 64 + 64 != uint64(bytes.Num()) ||
        liberafx::gpu::gpuParticleStorageBytes(capacity, customStride) + uint64(capacity) * registers * 16 > ULibraGpuEffectAsset::MaximumGpuBytes)
        return fail(TEXT("GPU packet or scratch memory limit exceeded."));

    static constexpr auto attrTypes = liberafx::gpu::kGpuAttributeTypes;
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
        if ((op > 43 && op != 52 && op != 53 && op != 54) || type > 6) return fail(TEXT("Unknown GPU opcode or type."));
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
        else if (op == 41 || op == 52 || op == 53 || op == 54) arity = 1;
        else if (op == 42 || op == 43) arity = 2;
        for (auto j = 0; j < 4; ++j)
            if ((j < arity && args[j] >= uint32(types.Num())) ||
                (j >= arity && args[j] != Missing && !(op == 41 && type == 5 && j == 3)))
                return fail(TEXT("GPU packet has an invalid or forward register reference."));
        if ((i < registers && (op == 18 || dst != i)) ||
            (i >= registers && (op != 18 || dst != Missing)))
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
        else if (op == 2) valid = aux == 12 ? type == 0 : aux < UE_ARRAY_COUNT(uniformTypes) && type == uniformTypes[aux];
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
            if (valid) valid &= resourceKinds[int32(aux)] == LibraGpuFlowMapSlot;
            if (type == 4)
                valid &= d == Missing;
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
            // Sample Field / Field Inside: a Float3 simulation-space position into a Field2D slot.
            valid = aux < uint32(resourceKinds.Num()) && resourceKinds[int32(aux)] == LibraGpuFieldSlot &&
                types[args[0]] == 5 && (op == 53 ? type == 3 : IsFloat(type)) && (Word(bytes, base + 48) & ~0x1ffu) == 0 &&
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
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14;
            valid = aux < 4096u && types[args[0]] == 5 && type == (vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 || (selector >= 17 && selector <= 19));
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

bool NameValid(const FString& value) { return !value.IsEmpty() && value.Len() <= 128; }

// A Render-stage packet (stage 2) compiled from a GPU renderer's Render Graph. It may only
// read particles, time, the size scale and the view/draw rows, and only write its output row.
bool ReadGpuRenderGraph(const TSharedPtr<FJsonObject>& binding, FLibraGpuFlowStep& step, FString& error)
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
            refs &= r == Missing || r < registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!knownOp || !refs || type > 6 || (op != 18 && dst >= registers) ||
            (op == 1 && aux > 11) || (op == 2 && aux != 1 && (aux < 13 || aux > 21)) ||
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
        const auto expected = id == TEXT("size") ? 2.0 : id == TEXT("color") ? 4.0 : 3.0;
        if (width != expected) { error = TEXT("GPU Render Graph output does not match the Sprite contract."); return false; }
        slots.Add(id, int32(offset));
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

bool LibraGpuBufferBudget(const TArray<FLibraGpuKernelPacket>& kernels, int32 capacity, FString& error)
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
    if (liberafx::gpu::gpuParticleStorageBytes(capacity, customStride) + uint64(capacity) * registers * 16 + programBytes > ULibraGpuEffectAsset::MaximumGpuBytes)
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

uint32 ULibraGpuEffectAsset::GetCustomFloatStride() const
{
    return Kernels.IsEmpty() || Kernels[0].Bytes.Num() < 64 ? 0u : Word(Kernels[0].Bytes, 52);
}

bool ULibraGpuEffectAsset::ValidateProgram(FString& error) const
{
    if (bPrivateRibbonDelivery)
    {
        // A decoded descriptor must NEVER enter the legacy billboard path.
        // Material authority, frozen material lifetime and private Begin are
        // separate prerequisites, not implied by successful decoding.
        error = TEXT("Private LFGD GPU Ribbon playback requires its material-authorized consumer; legacy playback is disabled.");
        return false;
    }
    if (Capacity <= 0 || uint64(Capacity) * 80 > MaximumGpuBytes || Kernels.Num() > 64 ||
        Flow.Num() > 128 || Textures.Num() > 64)
    {
        error = TEXT("Invalid GPU program limits.");
        return false;
    }
    if (ContentHash != LibraGpuSha256(CanonicalJson) || SourceHash != LibraGpuSha256(OptimizedSourceExport))
    {
        error = TEXT("GPU program source or IR hash mismatch.");
        return false;
    }
    TArray<uint8> resourceKinds;
    for (const auto& texture : Textures)
    {
        FGuid producer;
        const auto generatedOutputValid = texture.bField
            ? texture.GeneratedOutputId == TEXT("FieldOutput") && texture.bGeneratedPlaneCoordinates
            : !texture.bFlowMap && (texture.GeneratedOutputId == TEXT("DyeOutput") || texture.GeneratedOutputId == TEXT("ColorOutput") || texture.GeneratedOutputId == TEXT("FieldOutput"));
        if ((texture.IsGenerated() && (texture.bBuiltinWhite || texture.Texture ||
                !FGuid::Parse(texture.GeneratedProducerNodeId, producer) || !producer.IsValid() || !generatedOutputValid)) ||
            (!texture.IsGenerated() && (texture.bField || (texture.bBuiltinWhite && texture.Texture) || (!texture.bBuiltinWhite && !texture.Texture))))
        {
            error = TEXT("Missing GPU texture dependency.");
            return false;
        }
        resourceKinds.Add(texture.bField ? LibraGpuFieldSlot : texture.bFlowMap ? LibraGpuFlowMapSlot : LibraGpuTextureSlot);
    }
    for (const auto& packet : Kernels)
        if (!ValidatePacket(packet, Capacity, resourceKinds, error)) return false;
    if (!ValidateFieldPackets(Kernels, Textures, error)) return false;
    if (!LibraGpuBufferBudget(Kernels, Capacity, error)) return false;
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
            if (!Textures.IsValidIndex(step.Index) ||
                (!Textures[step.Index].bBuiltinWhite && !Textures[step.Index].Texture && !Textures[step.Index].IsGenerated()) ||
                (step.BillboardBlend != ELibraGpuBillboardBlend::Alpha && step.BillboardBlend != ELibraGpuBillboardBlend::Additive) ||
                !FMath::IsFinite(step.SizeScale) || step.SizeScale <= 0 || step.SizeScale > 10000)
            {
                error = TEXT("Invalid GPU billboard texture, blend mode, or sizeScale.");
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
                const auto &texture = Textures[step.Index];
                const auto *image = texture.Texture.Get();
                if (!texture.IsGenerated() &&
                    !sprite.textureMatches(image ? image->GetSizeX() : 1, image ? image->GetSizeY() : 1))
                {
                    error = TEXT("GPU particle sprite source dimensions do not match its authored cells.");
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
EDataValidationResult ULibraGpuEffectAsset::IsDataValid(FDataValidationContext& context) const
{
    FString error;
    if (IsRibbonDiagnostic() || IsRibbonCookedPackage())
    {
        const auto snapshot = CreatePrivateRibbonSnapshot(GetTransientPackage(),
            PrivateRibbonDelivery.ProjectId, PrivateRibbonDelivery.SystemId, error);
        if (snapshot && snapshot->ValidatePrivateRibbonManifest(error))
        {
            return EDataValidationResult::Valid; // Saved structure, NOT permission/pixels.
        }
        context.AddError(FText::FromString(error));
        return EDataValidationResult::Invalid;
    }
    if (!ValidateProgram(error))
    {
        context.AddError(FText::FromString(error));
        return EDataValidationResult::Invalid;
    }
    return EDataValidationResult::Valid;
}
#endif

ULibraGpuEffectAsset* ULibraGpuEffectAsset::CreateInMemory(UObject* outer, const FString& bundleJson, FString& error)
{
    if (!IsInGameThread() || (outer && !IsValid(outer)))
    {
        error = TEXT("GPU asset creation requires a valid outer on the game thread.");
        return nullptr;
    }
    auto asset = NewObject<ULibraGpuEffectAsset>(outer ? outer : GetTransientPackage());
    if (!asset->ImportBundle(bundleJson, error))
    {
        asset->MarkAsGarbage();
        return nullptr;
    }
    return asset;
}

// W6-3: World Field source through GPU readback (GpuProgramDelivery.FieldSource).
static bool ReadGpuFieldSource(const TSharedPtr<FJsonObject>& root, FLibraGpuFieldSource& output, FString& error)
{
    output = FLibraGpuFieldSource{};
    if (!root->HasField(TEXT("fieldSource"))) return true;
    const TSharedPtr<FJsonObject>* object = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* tags = nullptr;
    auto cell = 0.0, slots = 0.0;
    if (!root->TryGetObjectField(TEXT("fieldSource"), object) || !(*object)->TryGetArrayField(TEXT("tags"), tags) ||
        tags->IsEmpty() || tags->Num() > 64 || !(*object)->TryGetNumberField(TEXT("cell"), cell) || !FMath::IsFinite(cell) ||
        cell < 1e-3 || cell > 1e4 || !(*object)->TryGetNumberField(TEXT("slots"), slots) || slots != 1024)
    {
        error = TEXT("Invalid GPU Field source: 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots.");
        return false;
    }
    for (const auto& tag : *tags)
    {
        auto text = FString{};
        if (!tag.IsValid() || !tag->TryGetString(text) || text.IsEmpty() || text.Len() > 256)
        {
            error = TEXT("Invalid GPU Field source tag.");
            return false;
        }
        output.Tags.Add(MoveTemp(text));
    }
    output.Cell = float(cell);
    output.Slots = int32(slots);
    return true;
}

// W6-2: Ribbon Draws of this program's particles (GpuProgramDelivery.TopologyDraws).
static bool ReadGpuTopologyDraws(const TSharedPtr<FJsonObject>& root, int32 capacity,
    TArray<FLibraGpuTopologyDraw>& output, FString& error)
{
    output.Reset();
    const TArray<TSharedPtr<FJsonValue>>* draws = nullptr;
    if (!root->HasField(TEXT("topologyDraws"))) return true;
    if (!root->TryGetArrayField(TEXT("topologyDraws"), draws) || draws->Num() > 8)
    {
        error = TEXT("Invalid GPU topology draws: at most 8 per program.");
        return false;
    }
    const auto number = [](const TSharedPtr<FJsonObject>& object, const TCHAR* name, double minimum, double maximum, float& value)
    {
        auto parsed = 0.0;
        if (!object->TryGetNumberField(name, parsed) || !FMath::IsFinite(parsed) || parsed < minimum || parsed > maximum) return false;
        value = float(parsed);
        return true;
    };
    const auto vector = [](const TSharedPtr<FJsonObject>& object, const TCHAR* name, int32 width, float* values)
    {
        const TArray<TSharedPtr<FJsonValue>>* items = nullptr;
        if (!object->TryGetArrayField(name, items) || items->Num() != width) return false;
        for (auto index = 0; index < width; ++index)
        {
            auto parsed = 0.0;
            if (!(*items)[index].IsValid() || !(*items)[index]->TryGetNumber(parsed) || !FMath::IsFinite(parsed) || FMath::Abs(parsed) > 3.0e38) return false;
            values[index] = float(parsed);
        }
        return true;
    };
    for (const auto& value : *draws)
    {
        const auto object = value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr;
        auto draw = FLibraGpuTopologyDraw{};
        auto id = FString{}, rule = FString{}, texture = FString{};
        auto trailPoints = 0.0, subdivisions = 0.0;
        float center[3]{}, tint[4]{}, up[3]{};
        if (!object || !object->TryGetStringField(TEXT("nodeId"), id) || !FGuid::Parse(id, draw.NodeId) || !draw.NodeId.IsValid() ||
            !object->TryGetStringField(TEXT("rule"), rule) || (rule != TEXT("chain") && rule != TEXT("trail") && rule != TEXT("radial")) ||
            !object->TryGetNumberField(TEXT("trailPoints"), trailPoints) || !object->TryGetNumberField(TEXT("subdivisions"), subdivisions) ||
            subdivisions < 1 || subdivisions > 16 || FMath::FloorToDouble(subdivisions) != subdivisions ||
            !number(object, TEXT("maxAge"), 0, 1e6, draw.MaxAge) || !number(object, TEXT("maxSegment"), 0, 1e15, draw.MaxSegment) ||
            !number(object, TEXT("tailWidth"), 0, 1e6, draw.TailWidth) || !number(object, TEXT("tailAlpha"), 0, 1, draw.TailAlpha) ||
            !number(object, TEXT("minDistance"), 0, 1e6, draw.MinDistance) || !number(object, TEXT("width"), 0, 1e6, draw.Width) ||
            !number(object, TEXT("repeatLength"), 0, 1e15, draw.RepeatLength) || !number(object, TEXT("sizeScale"), 1e-6, 10000, draw.SizeScale) ||
            !vector(object, TEXT("center"), 3, center) || !vector(object, TEXT("tint"), 4, tint) || !vector(object, TEXT("up"), 3, up) ||
            !object->TryGetBoolField(TEXT("cameraFacing"), draw.bCameraFacing) || !object->TryGetBoolField(TEXT("crossRibbon"), draw.bCrossRibbon) ||
            !object->TryGetBoolField(TEXT("repeat"), draw.bRepeat) || !object->TryGetBoolField(TEXT("additive"), draw.bAdditive) ||
            !object->TryGetStringField(TEXT("texture"), texture) || (draw.bRepeat && draw.RepeatLength <= 0))
        {
            error = TEXT("Invalid GPU topology draw.");
            return false;
        }
        draw.Rule = rule == TEXT("trail") ? 1u : rule == TEXT("radial") ? 2u : 0u;
        draw.TrailPoints = uint32(trailPoints);
        draw.Subdivisions = uint32(subdivisions);
        if ((draw.Rule == 1 && (trailPoints < 2 || trailPoints > 4096 || FMath::FloorToDouble(trailPoints) != trailPoints || draw.MaxAge <= 0 ||
                uint64(capacity) * uint64(draw.TrailPoints) > 2ull * 1024 * 1024)) ||
            (draw.Rule != 1 && trailPoints != 0) || capacity < 1 || capacity > 65536)
        {
            error = TEXT("GPU topology draw exceeds its limits (capacity 1..65536, trail 2..4096 points, capacity x points <= 2Mi).");
            return false;
        }
        draw.Center = FVector3f(center[0], center[1], center[2]);
        draw.Tint = FLinearColor(tint[0], tint[1], tint[2], tint[3]);
        draw.Up = FVector3f(up[0], up[1], up[2]);
        if (texture != TEXT("builtin:white"))
        {
            if (texture.StartsWith(TEXT("builtin:")) || !FSoftObjectPath(texture).IsValid())
            {
                error = FString::Printf(TEXT("Invalid GPU topology texture '%s'."), *texture);
                return false;
            }
            draw.Texture = LoadObject<UTexture2D>(nullptr, *texture);
            if (!draw.Texture)
            {
                error = FString::Printf(TEXT("GPU topology texture not found or wrong type: %s"), *texture);
                return false;
            }
        }
        output.Add(MoveTemp(draw));
    }
    return true;
}

bool ULibraGpuEffectAsset::ImportBundle(const FString& json, FString& error)
{
    return ImportBundleInternal(json, nullptr, error);
}

bool ULibraGpuEffectAsset::ImportPrivateRibbonDelivery(const FString& json,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    return ImportPrivateRibbonInternal(json, nullptr, expectedProject, expectedSystem, error);
}

#if WITH_EDITOR
void ULibraGpuEffectAsset::PreEditChange(FProperty* propertyAboutToChange)
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::PreEditChange(propertyAboutToChange);
}
void ULibraGpuEffectAsset::PreEditUndo()
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::PreEditUndo();
}
#endif
void ULibraGpuEffectAsset::BeginDestroy()
{
    RevokePrivateRibbonApprovalsFor(this);
    Super::BeginDestroy();
}

bool ULibraGpuEffectAsset::ImportPrivateRibbonInternal(const FString& json, const FString* manifest,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error,
    const TArray<uint8>* diagnosticPackage, const TArray<uint8>* cookedPackage, uint32 planes, bool widthProfile, bool trail)
{
    if (IsInGameThread())
    {
        RevokePrivateRibbonApprovalsFor(this);
    }
    if (!IsInGameThread() || json.Len() > MaximumBundleBytes || !BoundedJsonDepth(json))
    {
        error = TEXT("Private LFGD import requires bounded JSON on the game thread.");
        return false;
    }
    TSharedPtr<FJsonObject> root;
    const auto reader = TJsonReaderFactory<>::Create(json);
    if (!FJsonSerializer::Deserialize(reader, root) || !root)
    {
        error = TEXT("Invalid private LFGD JSON.");
        return false;
    }
    auto descriptor = FLibraGpuRibbonDelivery{};
    auto program = TSharedPtr<FJsonObject>{};
    if (!LibraGpuPrivate::readRibbonEnvelope(root, expectedProject, expectedSystem,
        descriptor, program, error, diagnosticPackage != nullptr, planes, widthProfile, trail))
    {
        return false;
    }
    descriptor.bCookedCarrier = cookedPackage != nullptr;
    if (descriptor.TopologyId.IsValid() && !descriptor.bCookedCarrier)
    {
        error = TEXT("Shared GPU topology requires the cooked carrier; raw and PIE diagnostic delivery are unsupported.");
        return false;
    }
    if (manifest && !(diagnosticPackage ?
        LibraGpuPrivate::validateRibbonDiagnosticManifest(*manifest, descriptor, LibraGpuPrivate::hashRibbonBytes(*diagnosticPackage), error) :
        LibraGpuPrivate::validateRibbonManifest(*manifest, descriptor,
            cookedPackage ? LibraGpuPrivate::hashRibbonBytes(*cookedPackage) : LibraGpuSha256(json), error)))
    {
        return false;
    }
    auto payload = FString{};
    const auto writer = TJsonWriterFactory<>::Create(&payload);
    if (!FJsonSerializer::Serialize(program.ToSharedRef(), writer))
    {
        error = TEXT("Invalid private LFGD program object.");
        return false;
    }
    if (!ImportBundleInternal(payload, &descriptor, error))
    {
        return false;
    }
    PrivateRibbonJson = json;
    if (diagnosticPackage)
    {
        RibbonDiagnosticPackage = *diagnosticPackage;
    }
    if (cookedPackage)
    {
        RibbonCookedPackage = *cookedPackage;
    }
    if (manifest)
    {
        PrivateRibbonManifest = *manifest;
    }
    ImportedRibbonDeliverySha256 = GetPrivateRibbonDeliverySha256();
    ImportedRibbonCompanionSha256 = GetPrivateRibbonManifestSha256();
    ImportedRibbonIdentities = FString::Printf(
        TEXT("IMPORT ONLY, NOT APPROVAL. Project=%s System=%s Renderer=%s MaterialResource=%s. Preview ignores material/UV/assets; performance unmeasured."),
        *descriptor.ProjectId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *descriptor.SystemId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *descriptor.RendererId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *descriptor.MaterialResourceId.ToString(EGuidFormats::DigitsWithHyphensLower));
    if (descriptor.bDiagnosticOnly)
    {
        ImportedRibbonIdentities = descriptor.TrailPoints ?
            TEXT("LFXP v14 per-particle position-history Trail diagnostic ONLY. Not Chain. Native source increment; writer/authoring handoff and real GPU output unverified.") :
            descriptor.bWidthProfile ?
            TEXT("LFXP v12 Single/Cross width-profile/wave PIE diagnostic ONLY. Captured float scope time, not GPU ACK. No artist material or performance/pixel acceptance.") :
            descriptor.Planes == 2 ?
            TEXT("LFXP v10 Cross PIE diagnostic ONLY. Artist material NOT displayed; no production approval. Performance unmeasured.") :
            TEXT("LFXP v8 Single PIE diagnostic ONLY. Artist material NOT displayed; no material identity or production approval. Performance unmeasured.");
    }
    else if (descriptor.bCookedCarrier)
    {
        ImportedRibbonIdentities = descriptor.TrailPoints ?
            TEXT("LFXP v15 per-particle position-history Trail COOKED candidate ONLY. Not Chain. Independent material/owner authority required; Editor/PIE actual materials denied; unverified.") :
            descriptor.bWidthProfile ?
            TEXT("LFXP v13 Single/Cross width-profile/wave COOKED material candidate ONLY. Owner approval required; actual-material Editor/PIE denied. Float CPU/GPU equivalence and pixels unverified.") :
            descriptor.Planes == 2 ?
            TEXT("LFXP v11 Cross COOKED actual-material candidate ONLY. No provenance/owner approval inferred. Editor/PIE actual materials denied; performance/pixels unverified.") :
            TEXT("LFXP v9 Single COOKED actual-material candidate ONLY. Import/hash validation is not owner approval or compiler provenance. Editor/PIE actual materials denied; performance/pixels unverified.");
    }
    if (descriptor.TopologyId.IsValid())
    {
        ImportedRibbonIdentities += FString::Printf(
            TEXT(" SHARED LFGD2/source3/metadata7: Topology=%s RibbonRenderer=%s SpriteRenderer=%s SpriteFlow=%s. One committed cohort; builtin-white Sprite only. Local/PIE unsupported, no LWC precision guarantee; unverified."),
            *descriptor.TopologyId.ToString(EGuidFormats::DigitsWithHyphensLower),
            *descriptor.RendererId.ToString(EGuidFormats::DigitsWithHyphensLower),
            *descriptor.SpriteRendererId.ToString(EGuidFormats::DigitsWithHyphensLower),
            *descriptor.SpriteFlowId);
    }
    return true;
}

bool ULibraGpuEffectAsset::ImportPrivateRibbonPair(const FString& json, const FString& manifest,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    return ImportPrivateRibbonInternal(json, &manifest, expectedProject, expectedSystem, error);
}

bool ULibraGpuEffectAsset::ImportRibbonDiagnosticPackage(const TArray<uint8>& bytes, const FString& manifest,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    if (!IsInGameThread())
    {
        error = TEXT("GPU diagnostic import requires the game thread.");
        return false;
    }
    RevokePrivateRibbonApprovalsFor(this);
    auto json = FString{};
    return LibraGpuPrivate::decodeRibbonDiagnosticPackage(bytes, json, error) &&
        ImportPrivateRibbonInternal(json, &manifest, expectedProject, expectedSystem, error, &bytes, nullptr,
            bytes[4] == 12 || bytes[4] == 14 ? 0u : bytes[4] == 10 ? 2u : 1u,
            bytes[4] == 12 || bytes[4] == 14, bytes[4] == 14);
}

bool ULibraGpuEffectAsset::ImportRibbonCookedPackage(const TArray<uint8>& bytes, const FString& manifest,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    if (!IsInGameThread())
    {
        error = TEXT("GPU cooked-package import requires the game thread.");
        return false;
    }
    RevokePrivateRibbonApprovalsFor(this);
    if (manifest.Len() > 65536 || !BoundedJsonDepth(manifest))
    {
        error = TEXT("GPU cooked companion exceeds its byte/depth bound or contains raw NUL.");
        return false;
    }
    const auto manifestUtf8 = FTCHARToUTF8(*manifest, manifest.Len());
    if (manifestUtf8.Length() > 65536)
    {
        error = TEXT("GPU cooked companion exceeds 65536 UTF-8 bytes.");
        return false;
    }
    auto json = FString{};
    if (!LibraGpuPrivate::decodeRibbonCookedPackage(bytes, json, error))
    {
        return false;
    }
    // Outer purpose/header/whole-byte digest before parsing the inner program.
    // Keep the original companion untouched; the full tuple/resource schema is
    // checked against the decoded descriptor below. No synthetic raw manifest.
    auto companion = TSharedPtr<FJsonObject>{};
    auto digest = FString{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(manifest), companion) ||
        !companion || companion->Values.Num() != 9 ||
        !companion->TryGetStringField(TEXT("packageSha256"), digest) ||
        digest != LibraGpuPrivate::hashRibbonBytes(bytes))
    {
        error = TEXT("Cooked GPU original exact-nine-field companion must hash the whole v9/v11/v13/v15 container.");
        return false;
    }
    static const TCHAR* const keys[] = {TEXT("version"), TEXT("project"), TEXT("evidence"),
        TEXT("packageSha256"), TEXT("materialContract"), TEXT("systemId"), TEXT("rendererId"),
        TEXT("resources"), TEXT("uses")};
    for (const auto key : keys)
    {
        if (!companion->HasField(key))
        {
            error = TEXT("Cooked GPU companion has an unknown/missing field.");
            return false;
        }
    }
    return ImportPrivateRibbonInternal(json, &manifest, expectedProject, expectedSystem, error, nullptr, &bytes,
        bytes[4] == 13 || bytes[4] == 15 ? 0u : bytes[4] == 11 ? 2u : 1u,
        bytes[4] == 13 || bytes[4] == 15, bytes[4] == 15);
}

bool ULibraGpuEffectAsset::CopyPrivateRibbonPairFrom(const ULibraGpuEffectAsset& source,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error)
{
    if (!IsInGameThread())
    {
        error = TEXT("GPU pair staging copy requires the game thread.");
        return false;
    }
    RevokePrivateRibbonApprovalsFor(this);
    if (&source == this)
    {
        error = TEXT("GPU pair copy needs a distinct validated staging object.");
        return false;
    }
    if (source.IsRibbonDiagnostic())
    {
        return ImportRibbonDiagnosticPackage(source.RibbonDiagnosticPackage, source.PrivateRibbonManifest,
            expectedProject, expectedSystem, error);
    }
    if (source.IsRibbonCookedPackage())
    {
        return ImportRibbonCookedPackage(source.RibbonCookedPackage, source.PrivateRibbonManifest,
            expectedProject, expectedSystem, error);
    }
    return ImportPrivateRibbonPair(source.PrivateRibbonJson, source.PrivateRibbonManifest,
        expectedProject, expectedSystem, error);
}

bool ULibraGpuEffectAsset::ValidatePrivateRibbonManifest(FString& error) const
{
    check(IsInGameThread());
    if (!bPrivateRibbonDelivery)
    {
        error = TEXT("No private GPU delivery/manifest pair.");
        return false;
    }
    if (IsRibbonDiagnostic())
    {
        return LibraGpuPrivate::validateRibbonDiagnosticManifest(PrivateRibbonManifest, PrivateRibbonDelivery,
            GetPrivateRibbonDeliverySha256(), error);
    }
    return LibraGpuPrivate::validateRibbonManifest(PrivateRibbonManifest, PrivateRibbonDelivery,
        GetPrivateRibbonDeliverySha256(), error);
}

FString ULibraGpuEffectAsset::GetPrivateRibbonManifestSha256() const
{
    check(IsInGameThread());
    return bPrivateRibbonDelivery && !PrivateRibbonManifest.IsEmpty() ?
        LibraGpuSha256(PrivateRibbonManifest) : FString{};
}

ULibraGpuEffectAsset* ULibraGpuEffectAsset::CreatePrivateRibbonSnapshot(UObject* outer,
    const FGuid& expectedProject, const FGuid& expectedSystem, FString& error) const
{
    if (!IsInGameThread() || (outer && !IsValid(outer)) ||
        !bPrivateRibbonDelivery || PrivateRibbonJson.IsEmpty())
    {
        error = TEXT("No validated private LFGD source on the game thread.");
        return nullptr;
    }
    // Not a registered source/authority. A runtime/component/world Outer would
    // make this temporary's BeginDestroy walk to the world's cleanup key and
    // revoke unrelated/live previews when GC collects the decoded scratch copy.
    const auto snapshot = NewObject<ULibraGpuEffectAsset>(GetTransientPackage());
    const auto imported = IsRibbonCookedPackage() ?
        snapshot->ImportRibbonCookedPackage(RibbonCookedPackage, PrivateRibbonManifest, expectedProject, expectedSystem, error) :
        IsRibbonDiagnostic() ?
        snapshot->ImportRibbonDiagnosticPackage(RibbonDiagnosticPackage, PrivateRibbonManifest, expectedProject, expectedSystem, error) :
        PrivateRibbonManifest.IsEmpty() ?
        snapshot->ImportPrivateRibbonDelivery(PrivateRibbonJson, expectedProject, expectedSystem, error) :
        snapshot->ImportPrivateRibbonPair(PrivateRibbonJson, PrivateRibbonManifest, expectedProject, expectedSystem, error);
    if (!imported)
    {
        snapshot->MarkAsGarbage();
        return nullptr;
    }
    return snapshot; // Revalidated source; caller copies immutable program data.
}

FString ULibraGpuEffectAsset::GetPrivateRibbonDeliverySha256() const
{
    check(IsInGameThread());
    if (IsRibbonCookedPackage())
    {
        return LibraGpuPrivate::hashRibbonBytes(RibbonCookedPackage);
    }
    if (IsRibbonDiagnostic())
    {
        return LibraGpuPrivate::hashRibbonBytes(RibbonDiagnosticPackage);
    }
    return bPrivateRibbonDelivery && !PrivateRibbonJson.IsEmpty() ?
        LibraGpuSha256(PrivateRibbonJson) : FString{};
}

bool ULibraGpuEffectAsset::ImportBundleInternal(const FString& json,
    const FLibraGpuRibbonDelivery* ribbon, FString& error)
{
    if (IsInGameThread())
    {
        RevokePrivateRibbonApprovalsFor(this);
    }
    if (!IsInGameThread() || json.Len() > MaximumBundleBytes || !BoundedJsonDepth(json))
    {
        error = TEXT("GPU bundle is too large or import is not on the game thread.");
        return false;
    }
    TSharedPtr<FJsonObject> root;
    auto reader = TJsonReaderFactory<>::Create(json);
    if (!FJsonSerializer::Deserialize(reader, root) || !root.IsValid())
    {
        error = TEXT("Invalid GPU bundle JSON.");
        return false;
    }
    if (!NoGpuTopologyDraft(root,error))
    {
        return false;
    }
    double version = 0;
    bool executed = true;
    FString purpose, canonical, source;
    const TSharedPtr<FJsonObject>* metadata = nullptr;
    const TArray<TSharedPtr<FJsonValue>> *kernelJson = nullptr, *textureJson = nullptr, *flowJson = nullptr, *resourcesJson = nullptr;
    auto delivery = root->HasField(TEXT("programSequence"));
    TArray<TSharedPtr<FJsonValue>> deliveryTextures;
    if ((!delivery && (!root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
        !root->TryGetStringField(TEXT("purpose"), purpose) || purpose != TEXT("SourceExport") ||
        !root->TryGetBoolField(TEXT("runtimeExecuted"), executed) || executed)) ||
        !root->TryGetStringField(TEXT("canonicalJson"), canonical) || canonical.IsEmpty() ||
        !root->TryGetStringField(delivery ? TEXT("shaderSource") : TEXT("usf"), source) || source.IsEmpty() ||
        !root->TryGetObjectField(TEXT("metadata"), metadata) ||
        !root->TryGetArrayField(delivery ? TEXT("registerKernels") : TEXT("kernels"), kernelJson) ||
        (!delivery && !root->TryGetArrayField(TEXT("textures"), textureJson)))
    {
        error = TEXT("Invalid GPU bundle envelope.");
        return false;
    }
    static const TCHAR* const metadataFields[]={
        TEXT("customFloatStride"),TEXT("hasSpawnRate"),TEXT("dynamicSpawnRate"),TEXT("customAttributes"),
        TEXT("emitterMatrix"),TEXT("emitterDeltaMatrix"),TEXT("spawnRate"),TEXT("version"),TEXT("purpose"),
        TEXT("runtimeExecuted"),TEXT("programId"),TEXT("contentHash"),TEXT("sourceHash"),TEXT("format"),
        TEXT("capacity"),TEXT("particleStride"),TEXT("uniformBufferBytes"),TEXT("particleBuffer"),
        TEXT("uniformBuffer"),TEXT("kernels"),TEXT("flow"),TEXT("resources"),TEXT("uniforms"),
        TEXT("generatedFieldMappings")};
    if (!KnownGpuFields(*metadata,metadataFields,TEXT("metadata"),error))
    {
        return false;
    }
    TSharedPtr<FJsonObject> canonicalObject;
    auto canonicalReader=TJsonReaderFactory<>::Create(canonical);
    if (!BoundedJsonDepth(canonical) || !FJsonSerializer::Deserialize(canonicalReader,canonicalObject) ||
        !canonicalObject || !NoGpuTopologyDraft(canonicalObject, error, ribbon && ribbon->TopologyId.IsValid()))
    {
        if (error.IsEmpty())
        {
            error=TEXT("Invalid GPU canonical program JSON.");
        }
        return false;
    }
    if (ribbon)
    {
        if (!LibraGpuPrivate::validateRibbonProgramShape(root, canonicalObject, *metadata, *ribbon, error))
        {
            return false;
        }
    }
    else
    {
        auto sourceVersion = double{};
        if (!canonicalObject->TryGetNumberField(TEXT("version"), sourceVersion) || sourceVersion != 1)
        {
            error = TEXT("GPU source version is unsupported by the legacy reader; private source v2 requires LFGD.");
            return false;
        }
    }
    if (delivery)
    {
        const TSharedPtr<FJsonObject>* paths = nullptr;
        if (!root->TryGetObjectField(TEXT("resourceAssetPaths"), paths))
        {
            error = TEXT("Missing frontend GPU texture bindings.");
            return false;
        }
        for (const auto& pair : (*paths)->Values)
        {
            FString path;
            if (!pair.Value->TryGetString(path)) { error = TEXT("Invalid frontend GPU texture path."); return false; }
            auto binding = MakeShared<FJsonObject>();
            binding->SetStringField(TEXT("id"), pair.Key);
            binding->SetStringField(TEXT("objectPath"), path);
            deliveryTextures.Add(MakeShared<FJsonValueObject>(binding));
        }
        if (root->HasField(TEXT("generatedResources")))
        {
            const TSharedPtr<FJsonObject>* generated = nullptr;
            if (!root->TryGetObjectField(TEXT("generatedResources"), generated) || (*generated)->Values.Num() > 64)
            {
                error = TEXT("Invalid generated GPU resource bindings.");
                return false;
            }
            for (const auto& pair : (*generated)->Values)
            {
                const auto reference = pair.Value->AsObject();
                FString producer, output;
                FGuid id;
                if (!reference || reference->Values.Num() != 2 || (*paths)->HasField(pair.Key) ||
                    !reference->TryGetStringField(TEXT("producerNodeId"), producer) || !FGuid::Parse(producer, id) || !id.IsValid() ||
                    !reference->TryGetStringField(TEXT("outputId"), output) ||
                    (output != TEXT("DyeOutput") && output != TEXT("ColorOutput") && output != TEXT("FieldOutput")))
                {
                    error = TEXT("Invalid or conflicting generated GPU resource reference.");
                    return false;
                }
                auto binding = MakeShared<FJsonObject>();
                binding->SetStringField(TEXT("id"), pair.Key);
                binding->SetStringField(TEXT("producerNodeId"), producer);
                binding->SetStringField(TEXT("outputId"), output);
                deliveryTextures.Add(MakeShared<FJsonValueObject>(binding));
            }
        }
        textureJson = &deliveryTextures;
    }
    double capacityNumber = 0, stride = 0, uniformSize = 0;
    FString hash, sourceHash, format, metadataPurpose;
    bool metadataExecuted = true;
    if (!(*metadata)->TryGetNumberField(TEXT("version"), version) ||
        (ribbon ? version != (ribbon->TopologyId.IsValid() ? 7 : 6) :
            (version != 1 && version != 2 && version != 3 && version != 4 && version != 5)) ||
        !(*metadata)->TryGetNumberField(TEXT("capacity"), capacityNumber) ||
        capacityNumber < 1 || capacityNumber > double(MAX_int32) || FMath::FloorToDouble(capacityNumber) != capacityNumber ||
        !(*metadata)->TryGetNumberField(TEXT("particleStride"), stride) || stride != 80 ||
        !(*metadata)->TryGetNumberField(TEXT("uniformBufferBytes"), uniformSize) || uniformSize != 48 ||
        !(*metadata)->TryGetStringField(TEXT("contentHash"), hash) || hash.Len() != 64 ||
        !(*metadata)->TryGetStringField(TEXT("sourceHash"), sourceHash) || sourceHash.Len() != 64 ||
        !(*metadata)->TryGetStringField(TEXT("purpose"), metadataPurpose) || metadataPurpose != TEXT("SourceExport") ||
        !(*metadata)->TryGetBoolField(TEXT("runtimeExecuted"), metadataExecuted) || metadataExecuted ||
        !(*metadata)->TryGetStringField(TEXT("format"), format) || format != TEXT("Usf") ||
        !(*metadata)->TryGetArrayField(TEXT("flow"), flowJson) ||
        !(*metadata)->TryGetArrayField(TEXT("resources"), resourcesJson) ||
        kernelJson->Num() > 64 || textureJson->Num() > 64 || flowJson->Num() > 128 ||
        resourcesJson->Num() > 64)
    {
        error = TEXT("Invalid GPU bundle metadata.");
        return false;
    }
    if (resourcesJson->Num() != textureJson->Num())
    {
        TSet<FString> declaredIds, boundIds;
        auto collectIds = [](const TArray<TSharedPtr<FJsonValue>>& values, TSet<FString>& ids)
        {
            for (const auto& value : values)
            {
                auto object = value->AsObject();
                FString id;
                if (object && object->TryGetStringField(TEXT("id"), id) && NameValid(id)) ids.Add(id);
            }
        };
        collectIds(*resourcesJson, declaredIds);
        collectIds(*textureJson, boundIds);
        for (const auto& id : declaredIds)
            if (!boundIds.Contains(id))
            {
                error = FString::Printf(TEXT("Missing Texture2D binding for GPU resource '%s'. Supply its native texture object path or explicit builtin:white in resourceAssetPaths (or textures)."), *id);
                return false;
            }
        for (const auto& id : boundIds)
            if (!declaredIds.Contains(id))
            {
                error = FString::Printf(TEXT("Extra texture binding for undeclared GPU resource '%s'. Remove it from resourceAssetPaths (or textures)."), *id);
                return false;
            }
        error = FString::Printf(TEXT("GPU texture binding count mismatch: %d resource declarations, %d bindings. Supply exactly one native Texture2D binding per resource."),
            resourcesJson->Num(), textureJson->Num());
        return false;
    }
    if (hash != LibraGpuSha256(canonical) || sourceHash != LibraGpuSha256(source))
    {
        error = TEXT("GPU bundle IR or shader source hash mismatch.");
        return false;
    }
    auto newSpawnRate = -1.0;
    bool hasSpawnRate = false;
    bool dynamicSpawnRate = false;
    (*metadata)->TryGetBoolField(TEXT("dynamicSpawnRate"), dynamicSpawnRate);
    if ((version <= 5 && (version == 5) != dynamicSpawnRate) ||
        (ribbon && !(*metadata)->TryGetBoolField(TEXT("dynamicSpawnRate"), dynamicSpawnRate)))
    {
        error = TEXT("Invalid dynamic GPU spawn rate metadata.");
        return false;
    }
    (*metadata)->TryGetBoolField(TEXT("hasSpawnRate"), hasSpawnRate);
    if (ribbon && !(*metadata)->TryGetBoolField(TEXT("hasSpawnRate"), hasSpawnRate))
    {
        error = TEXT("Private metadata v6 requires explicit hasSpawnRate.");
        return false;
    }
    if ((version == 3 || version >= 4 && hasSpawnRate) && (!(*metadata)->TryGetNumberField(TEXT("spawnRate"), newSpawnRate) ||
        !FMath::IsFinite(newSpawnRate) || newSpawnRate < 0 || newSpawnRate > 1000000))
    {
        error = TEXT("Invalid authored GPU spawn rate.");
        return false;
    }
    auto newCapacity = int32(capacityNumber);
    TArray<FLibraGpuKernelPacket> newKernels;
    TArray<FLibraGpuTextureBinding> newTextures;
    TArray<FLibraGpuFlowStep> newFlow;
    TMap<FString, int32> kernelIndices, textureIndices;
    TMap<FString, ELibraGpuBillboardBlend> rendererBindings;
    TMap<FString, float> rendererSizeScales;
    TMap<FString, liberafx::ParticleSpriteAnimation> rendererSprites;
    TMap<FString, FLibraGpuFlowStep> rendererGraphs;
    auto explicitRenderers = root->HasField(TEXT("rendererBindingsVersion")) || root->HasField(TEXT("rendererBindings"));
    if (explicitRenderers && !ribbon)
    {
        const TArray<TSharedPtr<FJsonValue>>* renderers = nullptr;
        double rendererVersion = 0;
        if (!root->TryGetNumberField(TEXT("rendererBindingsVersion"), rendererVersion) ||
            rendererVersion != 5 ||
            !root->TryGetArrayField(TEXT("rendererBindings"), renderers) || renderers->Num() > 128)
        {
            error = TEXT("Invalid GPU renderer bindings: rendererBindingsVersion 5 (builtin:sprite with a Render Graph) is required.");
            return false;
        }
        for (const auto& value : *renderers)
        {
            auto object = value->AsObject();
            FString flowId, renderer, material;
            if (object && !NoGpuTopologyDraft(object,error))
            {
                return false;
            }
            if (!object || !object->TryGetStringField(TEXT("flowId"), flowId) || !NameValid(flowId) ||
                rendererBindings.Contains(flowId) || !object->TryGetStringField(TEXT("renderer"), renderer) ||
                !object->TryGetStringField(TEXT("material"), material) || material.Len() > 1024)
            {
                error = TEXT("Invalid or duplicate GPU renderer binding.");
                return false;
            }
            if (renderer != TEXT("builtin:sprite"))
            {
                error = TEXT("Unsupported GPU renderer. This backend supports only builtin:sprite.");
                return false;
            }
            // Every sprite renderer draws through its compiled Render Graph; there is no fallback.
            FLibraGpuFlowStep graphStep;
            if (!ReadGpuRenderGraph(object, graphStep, error))
            {
                return false;
            }
            rendererGraphs.Add(flowId, MoveTemp(graphStep));
            if (material != TEXT("builtin:unlit-alpha") && material != TEXT("builtin:unlit-additive") &&
                material != TEXT("builtin:procedural-material") && material != TEXT("builtin:procedural-texture") &&
                !object->HasField(TEXT("materials")))
            {
                error = FString::Printf(TEXT("Unsupported GPU material '%s'. Use a builtin unlit or procedural material; native UE materials are not evaluated."), *material);
                return false;
            }
            double sizeScale = 1;
            if (object->HasField(TEXT("sizeScale")) &&
                (!object->TryGetNumberField(TEXT("sizeScale"), sizeScale) || !FMath::IsFinite(sizeScale) ||
                    sizeScale <= 0 || sizeScale > 10000 || float(sizeScale) <= 0))
            {
                error = TEXT("GPU billboard sizeScale must be finite and greater than 0, at most 10000.");
                return false;
            }
            rendererSizeScales.Add(flowId, float(sizeScale));
            auto sprite = liberafx::ParticleSpriteAnimation{};
            auto present = false;
            if (!LibraParticleSpriteData::Read(object, present, sprite))
            {
                error = TEXT("Invalid GPU Sprite editor animation; renderer bindings version 2 is required.");
                return false;
            }
            if (present && !sprite.gpuCompatible())
            {
                error = TEXT("Sprite timing exceeds GPU float precision.");
                return false;
            }
            if (present)
            {
                rendererSprites.Add(flowId, MoveTemp(sprite));
            }
            rendererBindings.Add(flowId, material == TEXT("builtin:unlit-additive") ?
                ELibraGpuBillboardBlend::Additive : ELibraGpuBillboardBlend::Alpha);
        }
    }
    for (const auto& value : *kernelJson)
    {
        auto object = value->AsObject();
        FString id, stage, encoded;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || !NameValid(id) || kernelIndices.Contains(id) ||
            !object->TryGetStringField(TEXT("stage"), stage) || (stage != TEXT("Spawn") && stage != TEXT("Update")) ||
            !object->TryGetStringField(delivery ? TEXT("base64") : TEXT("packet"), encoded) || encoded.Len() > 24000)
        {
            error = TEXT("Invalid GPU kernel entry.");
            return false;
        }
        FLibraGpuKernelPacket packet;
        packet.Id = id;
        packet.bUpdate = stage == TEXT("Update");
        if (!FBase64::Decode(encoded, packet.Bytes)) { error = TEXT("Invalid GPU packet encoding."); return false; }
        kernelIndices.Add(id, newKernels.Num());
        newKernels.Add(MoveTemp(packet));
    }
    for (const auto& value : *textureJson)
    {
        auto object = value->AsObject();
        FString id, path;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || !NameValid(id) || textureIndices.Contains(id) ||
            (!object->HasField(TEXT("producerNodeId")) && !object->TryGetStringField(TEXT("objectPath"), path)) || path.Len() > 1024)
        {
            error = TEXT("Invalid GPU texture binding.");
            return false;
        }
        FLibraGpuTextureBinding binding;
        binding.Id = id;
        if (object->HasField(TEXT("producerNodeId")))
        {
            FGuid producer;
            if (object->HasField(TEXT("objectPath")) ||
                !object->TryGetStringField(TEXT("producerNodeId"), binding.GeneratedProducerNodeId) ||
                !FGuid::Parse(binding.GeneratedProducerNodeId, producer) || !producer.IsValid() ||
                !object->TryGetStringField(TEXT("outputId"), binding.GeneratedOutputId) ||
                (binding.GeneratedOutputId != TEXT("DyeOutput") && binding.GeneratedOutputId != TEXT("ColorOutput") && binding.GeneratedOutputId != TEXT("FieldOutput")))
            {
                error = TEXT("Invalid generated texture binding.");
                return false;
            }
        }
        else if (path == TEXT("builtin:white")) binding.bBuiltinWhite = true;
        else
        {
            if (path.StartsWith(TEXT("builtin:")))
            {
                error = FString::Printf(TEXT("Unknown builtin GPU texture '%s'. Supported token: builtin:white."), *path);
                return false;
            }
            if (!FSoftObjectPath(path).IsValid()) { error = TEXT("Invalid GPU texture object path."); return false; }
            auto texture = LoadObject<UTexture2D>(nullptr, *path);
            if (!texture) { error = FString::Printf(TEXT("GPU texture not found or wrong type: %s"), *path); return false; }
            binding.Texture = texture;
        }
        textureIndices.Add(id, newTextures.Num());
        newTextures.Add(MoveTemp(binding));
    }
    TSet<FString> resourceIds;
    TArray<FLibraGpuTextureBinding> orderedTextures;
    TMap<FString, int32> orderedTextureIndices;
    TArray<uint8> resourceKinds;
    for (int32 resourceIndex = 0; resourceIndex < resourcesJson->Num(); ++resourceIndex)
    {
        auto object = (*resourcesJson)[resourceIndex]->AsObject();
        FString id, kind;
        double declaredRegister = -1;
        if (!object || !object->TryGetStringField(TEXT("id"), id) || resourceIds.Contains(id) ||
            !textureIndices.Contains(id) || !object->TryGetStringField(TEXT("kind"), kind) ||
            (kind != TEXT("Texture2D") && kind != TEXT("FlowMap2D") && kind != TEXT("Field2D")) ||
            !object->TryGetNumberField(TEXT("register"), declaredRegister) || declaredRegister != resourceIndex)
        {
            error = TEXT("Unsupported or mismatched GPU resource.");
            return false;
        }
        if (kind == TEXT("FlowMap2D"))
        {
            const TSharedPtr<FJsonObject>* settings = nullptr;
            FString axisU, axisV;
            double minimumU = 0, maximumU = 0, minimumV = 0, maximumV = 0;
            auto validAxis = [](const FString& axis) { return axis == TEXT("X") || axis == TEXT("Y") || axis == TEXT("Z"); };
            if (!object->TryGetObjectField(TEXT("flowMap"), settings) || !settings->IsValid() ||
                !(*settings)->TryGetStringField(TEXT("axisU"), axisU) || !validAxis(axisU) ||
                !(*settings)->TryGetStringField(TEXT("axisV"), axisV) || !validAxis(axisV) || axisU == axisV ||
                !(*settings)->TryGetNumberField(TEXT("worldMinimumU"), minimumU) ||
                !(*settings)->TryGetNumberField(TEXT("worldMaximumU"), maximumU) ||
                !(*settings)->TryGetNumberField(TEXT("worldMinimumV"), minimumV) ||
                !(*settings)->TryGetNumberField(TEXT("worldMaximumV"), maximumV) ||
                !FMath::IsFinite(minimumU) || !FMath::IsFinite(maximumU) ||
                !FMath::IsFinite(minimumV) || !FMath::IsFinite(maximumV) ||
                !(float(minimumU) < float(maximumU)) || !(float(minimumV) < float(maximumV)))
            {
                error = TEXT("Invalid FlowMap2D metadata or world mapping bounds.");
                return false;
            }
        }
        else if (object->HasField(TEXT("flowMap")))
        {
            error = TEXT("Texture2D resources cannot contain FlowMap2D metadata.");
            return false;
        }
        if ((kind == TEXT("Field2D")) != object->HasField(TEXT("field")))
        {
            error = TEXT("Only Field2D resources carry a field contract.");
            return false;
        }
        resourceIds.Add(id);
        auto binding = MoveTemp(newTextures[textureIndices[id]]);
        binding.bFlowMap = kind == TEXT("FlowMap2D");
        if (binding.bFlowMap)
        {
            const TSharedPtr<FJsonObject>* sampling = nullptr;
            object->TryGetObjectField(TEXT("flowMap"), sampling);
            FString encoding, coordinates;
            if ((*sampling)->HasField(TEXT("encoding")) && !(*sampling)->TryGetStringField(TEXT("encoding"), encoding))
            {
                error = TEXT("Invalid field sampling encoding."); return false;
            }
            // Generated fluid data is read through Field2D slots; Flow Maps are static signed-normalized textures.
            if (!encoding.IsEmpty() && encoding != TEXT("SignedNormalized")) { error = TEXT("Unknown flow map encoding."); return false; }
            if ((*sampling)->HasField(TEXT("coordinates")) && !(*sampling)->TryGetStringField(TEXT("coordinates"), coordinates))
            {
                error = TEXT("Invalid field coordinate mode."); return false;
            }
            if (!coordinates.IsEmpty() && coordinates != TEXT("WorldBounds"))
            {
                error = TEXT("Unknown flow map coordinate mode."); return false;
            }
        }
        if (kind == TEXT("Field2D") && !ReadFieldSlot(object, binding, error)) return false;
        if (binding.bField ? !binding.IsGenerated() || binding.GeneratedOutputId != TEXT("FieldOutput") :
            binding.IsGenerated() && (binding.bFlowMap ||
                (binding.GeneratedOutputId != TEXT("DyeOutput") && binding.GeneratedOutputId != TEXT("ColorOutput") && binding.GeneratedOutputId != TEXT("FieldOutput"))))
        {
            error = TEXT("Generated output and declared sampling format disagree."); return false;
        }
        if (binding.bGeneratedPlaneCoordinates && !binding.IsGenerated()) { error = TEXT("Generated-plane coordinates need a producer."); return false; }
        orderedTextureIndices.Add(id, orderedTextures.Num());
        orderedTextures.Add(MoveTemp(binding));
        resourceKinds.Add(kind == TEXT("Field2D") ? LibraGpuFieldSlot : kind == TEXT("FlowMap2D") ? LibraGpuFlowMapSlot : LibraGpuTextureSlot);
    }
    newTextures = MoveTemp(orderedTextures);
    textureIndices = MoveTemp(orderedTextureIndices);
    for (const auto& packet : newKernels)
    {
        if (!ValidatePacket(packet, newCapacity, resourceKinds, error)) return false;
        auto customStride = double{};
        if (version >= 4 && (!(*metadata)->TryGetNumberField(TEXT("customFloatStride"), customStride) ||
            !FMath::IsFinite(customStride) || customStride < 0 || customStride > MAX_uint32 || customStride != FMath::FloorToDouble(customStride) ||
            Word(packet.Bytes, 52) != customStride)) { error = TEXT("GPU custom metadata and packet layout disagree."); return false; }
        if (version < 4 && Word(packet.Bytes, 52) != 0) { error = TEXT("GPU custom buffers require metadata version 4."); return false; }
        for (auto offset = 64; offset < packet.Bytes.Num(); offset += 64)
        {
            if (Word(packet.Bytes, offset) != 41) continue;
            const auto& texture = newTextures[Word(packet.Bytes, offset + 24)];
            if (Word(packet.Bytes, offset + 48) != texture.FlowEncoding ||
                (Word(packet.Bytes, offset + 20) == 5 && (Word(packet.Bytes, offset + 28) & 0x100u) != 0))
            {
                error = TEXT("Field sampling packet disagrees with resource metadata."); return false;
            }
        }
    }
    if (!ValidateFieldPackets(newKernels, newTextures, error)) return false;
    if (!LibraGpuBufferBudget(newKernels, newCapacity, error)) return false;
    auto seenSpawn = false;
    auto seenUpdate = false;
    auto seenRender = false;
    TSet<FString> usedRenderers;
    for (const auto& value : *flowJson)
    {
        auto object = value->AsObject();
        FString kind, id;
        FLibraGpuFlowStep step;
        if (!object || !object->TryGetStringField(TEXT("kind"), kind)) { error = TEXT("Invalid GPU flow."); return false; }
        static const TCHAR* const flowFields[]={TEXT("id"),TEXT("kind"),TEXT("kernelId"),TEXT("resourceId")};
        static const TCHAR* const ribbonFlowFields[]={
            TEXT("id"),TEXT("kind"),TEXT("kernelId"),TEXT("resourceId"),TEXT("rendererId"),TEXT("topologyId")};
        if (ribbon ? !KnownGpuFields(object,ribbonFlowFields,TEXT("private flow"),error) :
            !KnownGpuFields(object,flowFields,TEXT("flow"),error))
        {
            return false;
        }
        step.Kind = kind;
        object->TryGetStringField(TEXT("id"), step.Id);
        if (kind == TEXT("Spawn") || kind == TEXT("Update"))
        {
            auto update = kind == TEXT("Update");
            if ((update ? seenUpdate : seenSpawn) || seenRender || (!update && seenUpdate) ||
                !object->TryGetStringField(TEXT("kernelId"), id) || !kernelIndices.Contains(id))
            { error = TEXT("Invalid GPU dispatch flow."); return false; }
            step.Index = kernelIndices[id];
            if (newKernels[step.Index].bUpdate != update) { error = TEXT("Kernel stage mismatch."); return false; }
            if (update) seenUpdate = true; else seenSpawn = true;
        }
        else if (ribbon && kind == TEXT("RenderRibbon"))
        {
            step.RendererId = ribbon->RendererId;
            seenRender = true;
        }
        else if (ribbon && ribbon->TopologyId.IsValid() && kind == TEXT("RenderSprite"))
        {
            step.RendererId = ribbon->SpriteRendererId;
            seenRender = true; // Dedicated shared white consumer, not legacy texture rendering.
        }
        else if (!ribbon && kind == TEXT("RenderSprite"))
        {
            if (!object->TryGetStringField(TEXT("resourceId"), id) || !textureIndices.Contains(id))
            { error = TEXT("Missing sprite texture."); return false; }
            step.Index = textureIndices[id];
            {
                auto blend = rendererBindings.Find(step.Id);
                if (!blend || usedRenderers.Contains(step.Id))
                {
                    error = TEXT("Every RenderSprite flow requires exactly one matching rendererBindings entry with a Render Graph.");
                    return false;
                }
                const auto& graphStep = rendererGraphs[step.Id];
                step.RenderPacket = graphStep.RenderPacket;
                step.RenderStride = graphStep.RenderStride;
                step.RenderPositionSlot = graphStep.RenderPositionSlot;
                step.RenderRightSlot = graphStep.RenderRightSlot;
                step.RenderUpSlot = graphStep.RenderUpSlot;
                step.RenderSizeSlot = graphStep.RenderSizeSlot;
                step.RenderColorSlot = graphStep.RenderColorSlot;
                step.BillboardBlend = *blend;
                step.SizeScale = rendererSizeScales[step.Id];
                if (const auto *sprite = rendererSprites.Find(step.Id))
                {
                    step.bSpriteAnimation = true;
                    step.SpritePartCount = static_cast<int32>(sprite->partCount());
                    step.SpriteValues.Reserve(static_cast<int32>(sprite->values().size()));
                    for (const auto component : sprite->values())
                    {
                        step.SpriteValues.Add(static_cast<float>(component));
                    }
                }
                usedRenderers.Add(step.Id);
            }
            seenRender = true;
        }
        else { error = TEXT("Unsupported GPU flow step."); return false; }
        newFlow.Add(MoveTemp(step));
    }
    if (usedRenderers.Num() != rendererBindings.Num())
    {
        error = TEXT("GPU renderer binding targets an unknown or non-sprite flow.");
        return false;
    }
    if (ribbon && (newKernels.Num() != 2 || newFlow.Num() != (ribbon->TopologyId.IsValid() ? 4 : 3) ||
        !seenSpawn || !seenUpdate || !seenRender || !newTextures.IsEmpty()))
    {
        error = TEXT("Private LFGD requires exactly two referenced kernels and one root Ribbon, without texture/field resources.");
        return false;
    }
    TArray<FLibraGpuTopologyDraw> newTopologyDraws;
    if (!ReadGpuTopologyDraws(root, newCapacity, newTopologyDraws, error)) return false;
    if (ribbon && !newTopologyDraws.IsEmpty())
    {
        error = TEXT("Private Ribbon carriers cannot also carry GPU topology draws.");
        return false;
    }
    FLibraGpuFieldSource newFieldSource;
    if (!ReadGpuFieldSource(root, newFieldSource, error)) return false;
    if (ribbon && newFieldSource.IsSource())
    {
        error = TEXT("Private Ribbon carriers cannot also be GPU Field sources.");
        return false;
    }
    Capacity = newCapacity;
    TopologyDraws = MoveTemp(newTopologyDraws);
    FieldSource = MoveTemp(newFieldSource);
    AuthoredSpawnRate = static_cast<float>(newSpawnRate);
    bDynamicSpawnRate = dynamicSpawnRate;
    CanonicalJson = MoveTemp(canonical);
    OptimizedSourceExport = MoveTemp(source);
    ContentHash = MoveTemp(hash);
    SourceHash = MoveTemp(sourceHash);
    Kernels = MoveTemp(newKernels);
    Textures = MoveTemp(newTextures);
    Flow = MoveTemp(newFlow);
    bPrivateRibbonDelivery = ribbon != nullptr;
    PrivateRibbonDelivery = ribbon ? *ribbon : FLibraGpuRibbonDelivery{};
    PrivateRibbonJson.Reset();
    PrivateRibbonManifest.Reset();
    RibbonDiagnosticPackage.Reset();
    RibbonCookedPackage.Reset();
    ImportedRibbonIdentities.Reset();
    ImportedRibbonDeliverySha256.Reset();
    ImportedRibbonCompanionSha256.Reset();
    error.Reset();
    return true;
}
