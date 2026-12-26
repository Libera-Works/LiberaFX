# Writes LbVertexAnimationShader.generated.inl: the shader source of the vertex animation as C++ (../Gpu/LslToCpp.cmake), which
# VertexAnimationFile.cpp compiles. So the CPU runs the shader's own text. The file is checked in, because an engine SDK holds
# no .lsl files and Unreal builds Core without CMake. After a change of the source run, from the repository:
#   cmake -P Core/Source/Procedural/VertexAnimationCpp.cmake
# With -DCHECK=1 it writes nothing and fails when the file is old (test liberafx_vertex_animation_shader_current).
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../Gpu/LslToCpp.cmake")
set(target "${CMAKE_CURRENT_LIST_DIR}/LbVertexAnimationShader.generated.inl")
liberafx_lsl_as_cpp("${CMAKE_CURRENT_LIST_DIR}/../../Shared/Shaders/VertexAnimation/VertexAnimation.lsl" part)
# How the C++ reads a texel, for this file only: other references in Core give the same words another meaning.
set(macros "#define LIBERA_DECLARATIONS\n#define LIBERA_CONTEXT_PARAMS , const VertexAnimationTexels& Movement\n#define LIBERA_CONTEXT_ARGS , Movement\n#define LIBERA_LOAD(resource, at) resource.load(at)\n")
set(undefs "#undef LIBERA_DECLARATIONS\n#undef LIBERA_CONTEXT_PARAMS\n#undef LIBERA_CONTEXT_ARGS\n#undef LIBERA_LOAD\n")
set(text "// Generated from Core/Shared/Shaders by Core/Source/Procedural/VertexAnimationCpp.cmake. DO NOT EDIT.\n// Include LbVertexAnimationTexels.h first.\n\n// ==== VertexAnimation/VertexAnimation.lsl\n${macros}${part}${undefs}")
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
