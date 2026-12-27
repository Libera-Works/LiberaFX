#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include <array>
#include "LiberaRuntimeTypes.h"

inline auto ToLiberaResult(liberafx::Result result) -> ELiberaRuntimeResult
{
    switch (result)
    {
    case liberafx::Result::Ok: return ELiberaRuntimeResult::Ok;
    case liberafx::Result::InvalidArgument: return ELiberaRuntimeResult::InvalidArgument;
    case liberafx::Result::InvalidBinary: return ELiberaRuntimeResult::InvalidBinary;
    case liberafx::Result::UnsupportedBinary: return ELiberaRuntimeResult::UnsupportedBinary;
    case liberafx::Result::InsufficientWork: return ELiberaRuntimeResult::InsufficientWork;
    case liberafx::Result::Busy: return ELiberaRuntimeResult::Busy;
    case liberafx::Result::QueueRejected: return ELiberaRuntimeResult::QueueRejected;
    case liberafx::Result::NotReady: return ELiberaRuntimeResult::NotReady;
    case liberafx::Result::NodeNotFound: return ELiberaRuntimeResult::NodeNotFound;
    case liberafx::Result::DivideByZero: return ELiberaRuntimeResult::DivideByZero;
    case liberafx::Result::NonFinite: return ELiberaRuntimeResult::NonFinite;
    case liberafx::Result::InvalidValueType: return ELiberaRuntimeResult::InvalidValueType;
    case liberafx::Result::UnknownCustomNode: return ELiberaRuntimeResult::UnknownCustomNode;
    case liberafx::Result::InvalidHandle: return ELiberaRuntimeResult::InvalidHandle;
    case liberafx::Result::InstructionBudgetExceeded: return ELiberaRuntimeResult::InstructionBudgetExceeded;
    case liberafx::Result::CounterOverflow: return ELiberaRuntimeResult::CounterOverflow;
    case liberafx::Result::ArithmeticOverflow: return ELiberaRuntimeResult::ArithmeticOverflow;
    }
    return ELiberaRuntimeResult::UnsupportedBinary;
}

inline constexpr auto ToNativeResult(ELiberaRuntimeResult result) -> liberafx::Result
{
    switch (result)
    {
    case ELiberaRuntimeResult::Ok: return liberafx::Result::Ok;
    case ELiberaRuntimeResult::InvalidArgument: return liberafx::Result::InvalidArgument;
    case ELiberaRuntimeResult::InvalidBinary: return liberafx::Result::InvalidBinary;
    case ELiberaRuntimeResult::UnsupportedBinary: return liberafx::Result::UnsupportedBinary;
    case ELiberaRuntimeResult::InsufficientWork: return liberafx::Result::InsufficientWork;
    case ELiberaRuntimeResult::Busy: return liberafx::Result::Busy;
    case ELiberaRuntimeResult::QueueRejected: return liberafx::Result::QueueRejected;
    case ELiberaRuntimeResult::NotReady: return liberafx::Result::NotReady;
    case ELiberaRuntimeResult::NodeNotFound: return liberafx::Result::NodeNotFound;
    case ELiberaRuntimeResult::DivideByZero: return liberafx::Result::DivideByZero;
    case ELiberaRuntimeResult::NonFinite: return liberafx::Result::NonFinite;
    case ELiberaRuntimeResult::InvalidValueType: return liberafx::Result::InvalidValueType;
    case ELiberaRuntimeResult::UnknownCustomNode: return liberafx::Result::UnknownCustomNode;
    case ELiberaRuntimeResult::InvalidHandle: return liberafx::Result::InvalidHandle;
    case ELiberaRuntimeResult::InstructionBudgetExceeded: return liberafx::Result::InstructionBudgetExceeded;
    case ELiberaRuntimeResult::ArithmeticOverflow: return liberafx::Result::ArithmeticOverflow;
    case ELiberaRuntimeResult::CounterOverflow: return liberafx::Result::CounterOverflow;
    }
    return liberafx::Result::UnsupportedBinary;
}

static_assert(ToNativeResult(ELiberaRuntimeResult::ArithmeticOverflow) == liberafx::Result::ArithmeticOverflow);
static_assert(ToNativeResult(ELiberaRuntimeResult::CounterOverflow) == liberafx::Result::CounterOverflow);

inline void LiberaNodeIdBytes(const FGuid& id, uint8 (&bytes)[16])
{
    auto words = std::array<uint32, 4>{ id.A, id.B, id.C, id.D };
    for (auto index = 0; index < 4; ++index)
        for (auto byte = 0; byte < 4; ++byte)
            bytes[index * 4 + byte] = static_cast<uint8>(words[index] >> (24 - byte * 8));
}

inline void LiberaNodeIdBytes(const FGuid& id, std::array<uint8, 16>& bytes)
{
    auto words = std::array<uint32, 4>{ id.A, id.B, id.C, id.D };
    for (auto index = 0; index < 4; ++index)
        for (auto byte = 0; byte < 4; ++byte)
            bytes[index * 4 + byte] = static_cast<uint8>(words[index] >> (24 - byte * 8));
}

inline FGuid LiberaNodeIdOf(const uint8* bytes)
{
    auto words = std::array<uint32, 4>{};
    for (auto index = 0; index < 16; ++index) words[index / 4] = (words[index / 4] << 8) | bytes[index];
    return FGuid(words[0], words[1], words[2], words[3]);
}
