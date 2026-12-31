# Writes LbRandom.generated.h: Core/Shared/Shaders/GpuShared/Random.lsl and LinkRandom.lsl as constexpr C++ (../Gpu/LslToCpp.cmake), so the CPU's
# random rule is the shader's own text (#395). The file is checked in, because an engine SDK holds no .lsl files and Unreal
# builds Core without CMake. After a change of one of them run:
#   cmake -P Core/Source/Math/RandomCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_random_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../Gpu/LslToCpp.cmake")
set(target "${CMAKE_CURRENT_LIST_DIR}/../../include/liberafx/engine/Math/LbRandom.generated.h")
liberafx_lsl_as_cpp("${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders/GpuShared/Random.lsl" part)
liberafx_lsl_as_cpp("${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders/GpuShared/LinkRandom.lsl" link)
string(APPEND part "\n${link}")
string(REGEX REPLACE "\n(uint|int|float) (Libera[A-Za-z]+\\([^)]*\\))" "\nconstexpr \\1 \\2 noexcept" part "${part}")
set(text "// Generated from Core/Shared/Shaders/GpuShared/Random.lsl and LinkRandom.lsl by Core/Source/Math/RandomCpp.cmake. DO NOT EDIT.
#pragma once

#include <cstdint>

namespace liberafx::math::random_rule
{
using uint = std::uint32_t;

${part}}
")
set(present "")
if(EXISTS "${target}")
    file(READ "${target}" present)
endif()
if("${present}" STREQUAL "${text}")
    return()
endif()
if(CHECK)
    message(FATAL_ERROR "LbRandom.generated.h is old: run cmake -P Core/Source/Math/RandomCpp.cmake")
endif()
file(CONFIGURE OUTPUT "${target}" CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "Wrote ${target}")
