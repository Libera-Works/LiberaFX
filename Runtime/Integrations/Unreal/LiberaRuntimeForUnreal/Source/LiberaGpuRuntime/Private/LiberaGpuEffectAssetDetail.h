// GPU bundle import checks shared by LiberaGpuEffectAsset.cpp and LiberaGpuEffectAssetValidation.cpp.
#pragma once
#include "LiberaGpuEffectAsset.h"
#include "LiberaParticleSpriteData.h"
#include "liberafx/gpu/LbGpuParticleLayout.h"
#include "liberafx/LbField.h"
#include "liberafx/LbRibbonUv.h"

#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Misc/Base64.h"
#include "Misc/DataValidation.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace LiberaGpuAssetDetail
{
constexpr uint32 kLbMissing = MAX_uint32;

// Import-time schema checks, never a per-frame scan. Unknown draft metadata
// must not be silently reduced to an older billboard program by this reader.
template <SIZE_T count>
inline bool KnownGpuFields(const TSharedPtr<FJsonObject>& object,const TCHAR* const (&allowed)[count],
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

// Rejects legacy Topology/Ribbon draft fields. W6-2 Ribbon Draws arrive in `topologyDraws`.
bool NoGpuTopologyDraft(const TSharedPtr<FJsonObject>& object,FString& error, bool allowTopologyDraws = false);

inline uint32 Word(const TArray<uint8>& bytes, int32 offset)
{
    return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
        uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
}

inline int32 Components(uint32 type)
{
    return type >= 4 && type <= 6 ? int32(type - 2) : 1;
}

inline bool IsFloat(uint32 type) { return type == 0 || (type >= 4 && type <= 6); }
inline bool IsNumeric(uint32 type) { return IsFloat(type) || type == 1 || type == 2; }

FString LiberaGpuSha256(const FString& text);

// Field sampling instructions must agree with the slot's contract.
bool ValidateFieldPackets(const TArray<FLiberaGpuKernelPacket>& packets, const TArray<FLiberaGpuTextureBinding>& textures, FString& error);

// Reads a Field2D slot's contract (#82) and checks it with the shared Core rules.
bool ReadFieldSlot(const TSharedPtr<FJsonObject>& object, FLiberaGpuTextureBinding& binding, FString& error);

// Texture slot kinds a packet may sample: 1 = static Flow Map, 2 = Field2D (#82).
enum : uint8 { LiberaGpuTextureSlot = 0, LiberaGpuFlowMapSlot = 1, LiberaGpuFieldSlot = 2, LiberaGpuSceneDepthSlot = 3 };

bool ValidatePacket(const FLiberaGpuKernelPacket& packet, int32 capacity,
    const TArray<uint8>& resourceKinds, FString& error);

inline bool NameValid(const FString& value) { return !value.IsEmpty() && value.Len() <= 128; }

// A Render-stage packet (stage 2) compiled from a GPU renderer's Render Graph. It may only
// read particles, time, the size scale and the view/draw rows, and only write its output row.
// Sprite contract (position, right, up, size, color) or, for a model step, the Model contract.
// #128 ribbon: a GPU Ribbon Draw's graph (GpuTopologyRender): stride 12, the Ribbon contract (position 0, size 3, color 5,
// normal 9) and render uniform 24 (the strip tangent, Float3).
bool ReadGpuRenderGraph(const TSharedPtr<FJsonObject>& binding, FLiberaGpuFlowStep& step, FString& error, bool model = false, bool metaball = false,
    bool ribbon = false);
// A Custom Topology draw's "custom" object (CustomTopologyCompilation.GpuProgram).
bool ReadGpuTopologyCustom(const TSharedPtr<FJsonObject>& draw, FLiberaGpuTopologyDraw& output, FString& error);

bool LiberaGpuBufferBudget(const TArray<FLiberaGpuKernelPacket>& kernels, int32 capacity, FString& error);

bool BoundedJsonDepth(const FString& text);
}
using namespace LiberaGpuAssetDetail;
