cmake_minimum_required(VERSION 3.22)
project(LibraFxGodot LANGUAGES CXX)

if(NOT IS_DIRECTORY "${GODOT_CPP_DIR}/gdextension")
    message(FATAL_ERROR "Set GODOT_CPP_DIR to a godot-cpp checkout with Godot 4.7 API support.")
endif()

set(GODOTCPP_API_VERSION "4.7")
set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/build_profile.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GODOTCPP_BUILD_PROFILE}")
add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/godot-cpp")

set(LIBERAFX_BUILD_INTEROP OFF)
set(LIBERAFX_BUILD_TESTS OFF)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." "${CMAKE_CURRENT_BINARY_DIR}/core")
# LibraRuntimeCore includes all five Core/CpuParticles sources via CpuParticles.cmake.
# The renderer uses SpawnableHost directly and the static Ribbon C ABI.

add_library(liberafx_godot SHARED
    src/Player/LibraFxGodot.cpp
    src/Player/LibraFxGodotPlayer.cpp
    src/Player/LibraFxGodotPlayerGameIo.cpp
    src/Player/LibraFxGodotPlayerBindings.cpp
    src/Player/LibraFxGodotPlayerTestHooks.cpp
    src/Render/LibraFxGodotRender.cpp
    src/Render/LibraFxGodotRenderables.cpp
    src/Render/LibraFxGodotCpuParticles.cpp
    src/Render/LibraFxGodotRenderScopes.cpp
    src/Render/LibraFxGodotRenderConfig.cpp
    src/Render/LibraFxGodotRenderSubmission.cpp
    src/Render/LibraFxGodotRibbon.cpp
    src/Gpu/LibraFxGodotGpu.cpp
    src/Gpu/LibraFxGodotGpuResources.cpp
    src/Gpu/LibraFxGodotGpuImpl.cpp
    src/Gpu/LibraFxGodotGpuSelected.cpp
    src/Gpu/LibraFxGodotGpuRecorded.cpp
    src/Gpu/LibraFxGodotGpuSpatial.cpp
    src/Gpu/LibraFxGodotGpuTestHooks.cpp
    src/Gpu/LibraFxGodotGpuManifest.cpp
    src/Gpu/LibraFxGodotGpuJson.cpp
    src/Gpu/LibraFxGodotGpuPacket.cpp
    src/Gpu/LibraFxGodotGpuFluid2DManifest.cpp
    src/Gpu/LibraFxGodotGpuTopology.cpp
    src/Gpu/LibraFxGodotGpuFieldReadback.cpp
    src/Fluid2D/LibraFxGodotFluid2D.cpp
    src/Fluid2D/LibraFxGodotFluid2DBridge.cpp
    src/Procedural/LibraFxGodotProcedural.cpp
    src/Procedural/LibraFxGodotProceduralMesh.cpp
    src/Procedural/LibraFxGodotProceduralGpu.cpp)
target_include_directories(liberafx_godot PRIVATE
    src
    src/Player
    src/Render
    src/Gpu
    src/Fluid2D
    src/Procedural)
target_link_libraries(liberafx_godot PRIVATE godot::cpp LibraRuntimeCore)
target_compile_features(liberafx_godot PRIVATE cxx_std_17)
option(LIBERAFX_GODOT_TEST_HOOKS "Compile isolated GPU verification hooks" OFF)
if(LIBERAFX_GODOT_TEST_HOOKS)
    target_compile_definitions(liberafx_godot PRIVATE LIBERAFX_GODOT_TEST_HOOKS=1)
endif()
if(LIBERAFX_PROJECT_NODE_SOURCES)
    target_sources(liberafx_godot PRIVATE ${LIBERAFX_PROJECT_NODE_SOURCES})
    target_compile_definitions(liberafx_godot PRIVATE LIBERAFX_HAS_PROJECT_NODES=1)
endif()
set_target_properties(liberafx_godot PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
