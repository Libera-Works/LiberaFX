# Writes LbFastMath.generated.inl: Core/Shared/Shaders/GpuShared/LiberaMath.lsl as C++ (../Gpu/LslToCpp.cmake), which
# LbFastMath.cpp compiles, so the Fast functions of the CPU VM are the shader's own text (#395). The file is checked in,
# because an engine SDK holds no .lsl files and Unreal builds Core without CMake. After a change of LiberaMath.lsl run:
#   cmake -P Core/Source/Math/FastMathCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_fast_math_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../Gpu/LslToCpp.cmake")
set(target "${CMAKE_CURRENT_LIST_DIR}/LbFastMath.generated.inl")
liberafx_lsl_as_cpp("${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders/GpuShared/LiberaMath.lsl" part)
# MSVC calls a function with a loop or a float2 for its result, and the two calls cost FSin a quarter of its time.
foreach(function "float LiberaMathWrapTwoPi(" "float2 LiberaMathFReduce(")
    string(FIND "${part}" "\n${function}" place)
    if(place EQUAL -1)
        message(FATAL_ERROR "LiberaMath.lsl has no ${function}...)")
    endif()
    string(REPLACE "\n${function}" "\nLIBERA_INLINE ${function}" part "${part}")
endforeach()
set(part "#if defined(_MSC_VER)
#define LIBERA_INLINE __forceinline
#else
#define LIBERA_INLINE __attribute__((always_inline)) inline
#endif
${part}
#undef LIBERA_INLINE
")
set(text "// Generated from Core/Shared/Shaders/GpuShared/LiberaMath.lsl by Core/Source/Math/FastMathCpp.cmake. DO NOT EDIT.\n${part}")
set(present "")
if(EXISTS "${target}")
    file(READ "${target}" present)
endif()
if("${present}" STREQUAL "${text}")
    return()
endif()
if(CHECK)
    message(FATAL_ERROR "LbFastMath.generated.inl is old: run cmake -P Core/Source/Math/FastMathCpp.cmake")
endif()
file(CONFIGURE OUTPUT "${target}" CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "Wrote ${target}")
