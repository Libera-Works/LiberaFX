#pragma once

#include <cstdint>

namespace liberafx {

enum class Result : std::uint8_t {
    Ok,
    InvalidArgument,
    InvalidBinary,
    UnsupportedBinary,
    InsufficientWork,
    Busy,
    QueueRejected,
    NotReady,
    NodeNotFound,
    DivideByZero,
    NonFinite,
    InvalidValueType,
    UnknownCustomNode,
    InvalidHandle,
    InstructionBudgetExceeded,
    ArithmeticOverflow = 15,
    CounterOverflow = 17,
    // #581, inside Core only: the node had a value it does not take and went on with 0 or the nearest one. Its caller tells
    // the author (Program::tellValue) and goes on.
    ValueReplaced = 64
};

}
