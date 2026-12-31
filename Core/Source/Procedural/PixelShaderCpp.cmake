# Writes LbPixelShader.generated.inl: the pixel program's shader sources as C++ (../Gpu/LslToCpp.cmake), which
# LbPixelInterpreter.cpp compiles. So the CPU runs the shader's own text. The file is checked in, because an engine SDK holds
# no .lsl files and Unreal builds Core without CMake. After a change of one of these sources run, from the repository:
#   cmake -P Core/Source/Procedural/PixelShaderCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_pixel_shader_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../Gpu/LslToCpp.cmake")
set(shaders "${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders")
set(target "${CMAKE_CURRENT_LIST_DIR}/LbPixelShader.generated.inl")
set(text "// Generated from Core/Shared/Shaders by Core/Source/Procedural/PixelShaderCpp.cmake. DO NOT EDIT.\n")
foreach(shader GpuShared/LiberaMath GpuShared/Random GpuShared/VmFormulas.generated Distortion/Distortion Exposure/Exposure Procedural/PixelNoise Procedural/PixelTiles Procedural/PixelOperations.generated Procedural/PixelInterpreter)
    liberafx_lsl_as_cpp("${shaders}/${shader}.lsl" part)
    string(APPEND text "\n// ==== ${shader}.lsl\n${part}")
endforeach()
set(present "")
if(EXISTS "${target}")
    file(READ "${target}" present)
endif()
if("${present}" STREQUAL "${text}")
    return()
endif()
if(CHECK)
    message(FATAL_ERROR "LbPixelShader.generated.inl is old: run cmake -P Core/Source/Procedural/PixelShaderCpp.cmake")
endif()
file(CONFIGURE OUTPUT "${target}" CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "Wrote ${target}")
