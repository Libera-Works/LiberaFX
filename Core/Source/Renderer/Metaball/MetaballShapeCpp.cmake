# Writes LbMetaballShape.generated.inl: Core/Shared/Shaders/GpuShared/Shapes.lsl and GpuMetaball/MetaballShape.lsl as C++ (../../Gpu/LslToCpp.cmake),
# which LbMetaballShape.cpp compiles, so a metaball with a shape on the CPU is the shader's own text (#489). The file is checked in, because an
# engine SDK holds no .lsl files and Unreal builds Core without CMake. After a change of one of them run:
#   cmake -P Core/Source/Renderer/Metaball/MetaballShapeCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_metaball_shape_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../../Gpu/LslToCpp.cmake")
set(target "${CMAKE_CURRENT_LIST_DIR}/LbMetaballShape.generated.inl")
set(shaders "${CMAKE_CURRENT_LIST_DIR}/../../../Shared/Shaders")
liberafx_lsl_as_cpp("${shaders}/GpuShared/Shapes.lsl" distance)
liberafx_lsl_as_cpp("${shaders}/GpuMetaball/MetaballShape.lsl" shape)
set(text "// Generated from Core/Shared/Shaders/GpuShared/Shapes.lsl and GpuMetaball/MetaballShape.lsl by Core/Source/Renderer/Metaball/MetaballShapeCpp.cmake. DO NOT EDIT.\n${distance}\n${shape}")
set(present "")
if(EXISTS "${target}")
    file(READ "${target}" present)
endif()
if("${present}" STREQUAL "${text}")
    return()
endif()
if(CHECK)
    message(FATAL_ERROR "LbMetaballShape.generated.inl is old: run cmake -P Core/Source/Renderer/Metaball/MetaballShapeCpp.cmake")
endif()
file(CONFIGURE OUTPUT "${target}" CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "Wrote ${target}")
