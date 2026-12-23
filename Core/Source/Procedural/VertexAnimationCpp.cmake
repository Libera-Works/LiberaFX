# Writes LbVertexAnimationShader.generated.inl: the shader source of the vertex animation as C++ (../Gpu/LslToCpp.cmake), which
# VertexAnimationFile.cpp compiles. So the CPU runs the shader's own text. The file is checked in, because an engine SDK holds
# no .lsl files and Unreal builds Core without CMake. After a change of the source run, from the repository:
#   cmake -P Core/Source/Procedural/VertexAnimationCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_vertex_animation_shader_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../Gpu/LslToCpp.cmake")
set(target "${CMAKE_CURRENT_LIST_DIR}/LbVertexAnimationShader.generated.inl")
liberafx_lsl_as_cpp("${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders/VertexAnimation/VertexAnimation.lsl" part)
set(text "// Generated from Core/Shared/Shaders by Core/Source/Procedural/VertexAnimationCpp.cmake. DO NOT EDIT.\n\n// ==== VertexAnimation/VertexAnimation.lsl\n${part}")
set(present "")
if(EXISTS "${target}")
    file(READ "${target}" present)
endif()
if("${present}" STREQUAL "${text}")
    return()
endif()
if(CHECK)
    message(FATAL_ERROR "LbVertexAnimationShader.generated.inl is old: run cmake -P Core/Source/Procedural/VertexAnimationCpp.cmake")
endif()
file(CONFIGURE OUTPUT "${target}" CONTENT "${text}" @ONLY NEWLINE_STYLE UNIX)
message(STATUS "Wrote ${target}")
