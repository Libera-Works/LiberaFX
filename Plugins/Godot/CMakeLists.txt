cmake_minimum_required(VERSION 3.22)
project(LiberaFxGodot LANGUAGES CXX)

# godot-cpp: -DGODOT_CPP_DIR, else the GODOT_CPP_DIR environment variable, else .ci/godot-cpp in the repository
# (where CI checks it out). The value found is cached, so a build folder keeps it.
if(NOT GODOT_CPP_DIR)
    set(_libera_godot_cpp_candidates "$ENV{GODOT_CPP_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../.ci/godot-cpp")
    foreach(_candidate IN LISTS _libera_godot_cpp_candidates)
        if(_candidate AND IS_DIRECTORY "${_candidate}/gdextension")
            get_filename_component(_candidate "${_candidate}" ABSOLUTE)
            set(GODOT_CPP_DIR "${_candidate}" CACHE PATH "godot-cpp checkout with Godot 4.8 API support")
            break()
        endif()
    endforeach()
endif()
if(NOT IS_DIRECTORY "${GODOT_CPP_DIR}/gdextension")
    message(FATAL_ERROR "godot-cpp not found (looked at -DGODOT_CPP_DIR='${GODOT_CPP_DIR}', "
        "the GODOT_CPP_DIR environment variable='$ENV{GODOT_CPP_DIR}', and <repository>/.ci/godot-cpp). "
        "Pass -DGODOT_CPP_DIR=<godot-cpp checkout with Godot 4.8 API support> or set the GODOT_CPP_DIR environment variable.")
endif()

set(GODOTCPP_API_VERSION "4.8")
set(GODOTCPP_BUILD_PROFILE "${CMAKE_CURRENT_SOURCE_DIR}/build_profile.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${GODOTCPP_BUILD_PROFILE}")
add_subdirectory("${GODOT_CPP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/godot-cpp")

set(LIBERAFX_BUILD_INTEROP OFF)
set(LIBERAFX_BUILD_TESTS OFF)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../Core" "${CMAKE_CURRENT_BINARY_DIR}/core")
# Core names its own sources, so none is listed here.
# The renderer uses SpawnableHost directly and the static Ribbon C ABI.

if(DEFINED ENV{LIBERAFX_WARNINGS_AS_ERRORS})
    set(CMAKE_COMPILE_WARNING_AS_ERROR ON) # as in Core/CMakeLists.txt; after godot-cpp, which has its own warnings
endif()
if(MSVC)
    add_compile_options(/utf-8) # as in Core/CMakeLists.txt
endif()
add_library(liberafx_godot SHARED
    src/Player/LiberaFxGodot.cpp
    src/Host/LiberaFxGodotThreads.cpp
    src/Package/LiberaFxGodotLibrary.cpp
    src/Player/LiberaFxGodotPlayer.cpp
    src/Player/LiberaFxGodotPlayerState.cpp
    src/Player/LiberaFxGodotPlayerGameIo.cpp
    src/Player/LiberaFxGodotPlayerSignals.cpp
    src/Player/LiberaFxGodotPlayerInitial.cpp
    src/Player/LiberaFxGodotPlayerClip.cpp
    src/Player/LiberaFxGodotPlayerFinished.cpp
    src/Player/LiberaFxGodotPlayerGameValues.cpp
    src/Player/LiberaFxGodotGlobals.cpp
    src/Player/LiberaFxGodotRandom.cpp
    src/Player/LiberaFxGodotStateSignals.cpp
    src/Player/LiberaFxGodotPlayerDiscontinuity.cpp
    src/Player/LiberaFxGodotPlayerStatistics.cpp
    src/Player/LiberaFxGodotPlayerBudget.cpp
    src/Player/LiberaFxGodotPlayerGameTags.cpp
    src/Player/LiberaFxGodotViewPlace.cpp
    src/Player/LiberaFxGodotViewPlaceLayout.cpp
    src/Player/LiberaFxGodotPlayerBindings.cpp
    src/Player/LiberaFxGodotPlayerDraws.cpp
    src/Player/LiberaFxGodotPreparedDraws.cpp
    src/Player/LiberaFxGodotPlayerPointSets.cpp
    src/Player/LiberaFxGodotPlayerPointSetCurves.cpp
    src/Player/LiberaFxGodotPlayerBoneSlots.cpp
    src/Player/LiberaFxGodotPlayerPostProcess.cpp
    src/Host/LiberaFxGodotQuality.cpp
    src/Live/LiberaFxGodotDevelopment.cpp
    src/Live/LiberaFxGodotLiveGame.cpp
    src/Live/LiberaFxGodotLiveGameNode.cpp
    src/Live/LiberaFxGodotAssetOverride.cpp
    src/Fields/LiberaFxGodotFieldNodes.cpp
    src/PointSets/LiberaFxGodotPointSource.cpp
    src/Package/LiberaFxGodotPackageDependencies.cpp
    src/Live/LiberaFxGodotPreviewConnection.cpp
    src/Renderer/LiberaFxGodotRender.cpp
    src/Renderer/LiberaFxGodotRenderables.cpp
    src/Renderer/LiberaFxGodotCpuParticles.cpp
    src/Renderer/Decal/LiberaFxGodotCpuDecals.cpp
    src/Renderer/Light/LiberaFxGodotCpuLights.cpp
    src/Renderer/Project/LiberaFxGodotRenderers.cpp
    src/Renderer/Project/LiberaFxGodotProjectDraws.cpp
    src/Renderer/Light/LiberaFxGodotEngineLights.cpp
    src/Renderer/Light/LiberaFxGodotFakeLights.cpp
    src/Renderer/Light/LiberaFxGodotFakeLightPass.cpp
    src/Renderer/Metaball/LiberaFxGodotCpuMetaball.cpp
    src/Renderer/Metaball/LiberaFxGodotMetaballShaders.cpp
    src/Renderer/Sprite/LiberaFxGodotSprites.cpp
    src/Renderer/LiberaFxGodotRenderScopes.cpp
    src/Renderer/LiberaFxGodotRenderConfig.cpp
    src/Renderer/LiberaFxGodotRenderViews.cpp
    src/Renderer/LiberaFxGodotLodViews.cpp
    src/Renderer/LiberaFxGodotViewports.cpp
    src/Renderer/LiberaFxGodotRenderTarget.cpp
    src/Renderer/LiberaFxGodotRenderTargetSlots.cpp
    src/Renderer/LiberaFxGodotCpuRenderTargets.cpp
    src/Renderer/LiberaFxGodotRenderTargetLayers.cpp
    src/Renderer/LiberaFxGodotBounds.cpp
    src/Renderer/LiberaFxGodotDrawOrder.cpp
    src/Renderer/LiberaFxGodotSharedMaterials.cpp
    src/Renderer/LiberaFxGodotMaterialParameters.cpp
    src/Renderer/LiberaFxGodotMaterialParameterFiles.cpp
    src/Renderer/LiberaFxGodotRenderSubmission.cpp
    src/Renderer/LiberaFxGodotDrawVisibility.cpp
    src/Renderer/Decal/LiberaFxGodotDecalBox.cpp
    src/Renderer/Decal/LiberaFxGodotDecalLimit.cpp
    src/Renderer/Sprite/LiberaFxGodotCpuSpritesGpu.cpp
    src/Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.cpp
    src/Renderer/Ribbon/LiberaFxGodotRibbon.cpp
    src/Renderer/Ribbon/LiberaFxGodotRibbonViews.cpp
    src/Renderer/Ribbon/LiberaFxGodotTopologyCompute.cpp
    src/Gpu/LiberaFxGodotGpu.cpp
    src/Gpu/LiberaFxGodotGpuCreate.cpp
    src/Gpu/LiberaFxGodotGpuPrograms.cpp
    src/Gpu/LiberaFxGodotGpuModelInputs.cpp
    src/Gpu/LiberaFxGodotSceneDepth.cpp
    src/Gpu/LiberaFxGodotPostProcess.cpp
    src/Gpu/LiberaFxGodotPostProcessViews.cpp
    src/Gpu/LiberaFxGodotPostProcessController.cpp
    src/Gpu/LiberaFxGodotRadialBlur.cpp
    src/Gpu/LiberaFxGodotScreenDraw.cpp
    src/Gpu/LiberaFxGodotScreenEffect.cpp
    src/Gpu/LiberaFxGodotScreenRect.cpp
    src/Gpu/LiberaFxGodotScreenValues.cpp
    src/Gpu/LiberaFxGodotRenderTargetPass.cpp
    src/Gpu/LiberaFxGodotRenderTargetLayerPass.cpp
    src/Gpu/LiberaFxGodotGpuRenderTargets.cpp
    src/Gpu/LiberaFxGodotGpuResources.cpp
    src/Gpu/LiberaFxGodotGpuBatch.cpp
    src/Gpu/LiberaFxGodotGpuPool.cpp
    src/Gpu/LiberaFxGodotGpuWorldBatch.cpp
    src/Gpu/LiberaFxGodotGpuSort.cpp
    src/Gpu/LiberaFxGodotGpuWork.cpp
    src/Gpu/LiberaFxGodotGpuInstances.cpp
    src/Gpu/LiberaFxGodotGpuLive.cpp
    src/Gpu/LiberaFxGodotGpuMirrored.cpp
    src/Gpu/LiberaFxGodotGpuMaterialParameters.cpp
    src/Gpu/LiberaFxGodotGpuBlend.cpp
    src/Gpu/LiberaFxGodotRaster.cpp
    src/Gpu/LiberaFxGodotShaderCache.cpp
    src/Gpu/LiberaFxGodotComputeFiles.cpp
    src/Gpu/LiberaFxGodotProjectShader.cpp
    src/Gpu/LiberaFxGodotGpuPointSets.cpp
    src/Gpu/LiberaFxGodotGpuEventSpawn.cpp
    src/Gpu/LiberaFxGodotGpuDecals.cpp
    src/Gpu/LiberaFxGodotGpuLights.cpp
    src/Gpu/LiberaFxGodotGpuRows.cpp
    src/Gpu/LiberaFxGodotGpuDrawBox.cpp
    src/Gpu/LiberaFxGodotGpuSprites.cpp
    src/Gpu/LiberaFxGodotGpuCpuSprites.cpp
    src/Gpu/LiberaFxGodotGpuCpuSpritesApi.cpp
    src/Gpu/LiberaFxGodotGpuDrawOrder.cpp
    src/Gpu/LiberaFxGodotGpuVisibility.cpp
    src/Gpu/LiberaFxGodotGpuViews.cpp
    src/Renderer/LiberaFxGodotLodFadeMaterial.cpp
    src/Renderer/Ribbon/LiberaFxGodotRibbonMaterial.cpp
    src/Gpu/LiberaFxGodotGpuStatistics.cpp
    src/Gpu/LiberaFxGodotGpuImpl.cpp
    src/Gpu/LiberaFxGodotGpuPayload.cpp
    src/Gpu/LiberaFxGodotGpuWords.cpp
    src/Gpu/LiberaFxGodotGpuTopology.cpp
    src/Gpu/LiberaFxGodotGpuTopologyViews.cpp
    src/Gpu/LiberaFxGodotGpuTopologySurface.cpp
    src/Gpu/LiberaFxGodotGpuRenderGraphs.cpp
    src/Gpu/LiberaFxGodotGpuFrameInputs.cpp
    src/Gpu/LiberaFxGodotGpuMetaball.cpp
    src/Gpu/LiberaFxGodotGpuConstraints.cpp
    src/Gpu/LiberaFxGodotGpuSources.cpp
    src/Gpu/LiberaFxGodotFluidGrids.cpp
    src/Gpu/LiberaFxGodotFluidPool.cpp
    src/Fields/LiberaFxGodotFluid2D.cpp
    src/Fields/LiberaFxGodotFluid2DBridge.cpp
    src/Fields/LiberaFxGodotFluid3D.cpp
    src/Fields/LiberaFxGodotFluid3DBridge.cpp
    src/Fields/LiberaFxGodotFluid3DEvents.cpp
    src/Fields/LiberaFxGodotFluid3DLight.cpp
    src/Fields/LiberaFxGodotFluid3DVolume.cpp
    src/Fields/LiberaFxGodotSceneLight.cpp
    src/Fields/LiberaFxGodotWaterExtent.cpp
    src/Procedural/LiberaFxGodotProcedural.cpp
    src/Procedural/LiberaFxGodotProceduralMesh.cpp
    src/Procedural/LiberaFxGodotTextureAssets.cpp
    src/Procedural/LiberaFxGodotProceduralGpu.cpp)
# Shader SDK outputs (#143): each generated header only declares its shader texts; the .cpp beside it holds them.
# The converter lists those .cpp files under "sources" in the Godot shader manifest, so new modules build here too.
set(LIBERAFX_SHADER_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/LiberaShaders.manifest.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LIBERAFX_SHADER_MANIFEST}")
file(READ "${LIBERAFX_SHADER_MANIFEST}" LIBERAFX_SHADER_MANIFEST_TEXT)
string(JSON LIBERAFX_SHADER_COUNT LENGTH "${LIBERAFX_SHADER_MANIFEST_TEXT}" shaders)
math(EXPR LIBERAFX_SHADER_LAST "${LIBERAFX_SHADER_COUNT} - 1")
foreach(LIBERAFX_SHADER_INDEX RANGE ${LIBERAFX_SHADER_LAST})
    string(JSON LIBERAFX_SHADER_SOURCE_COUNT ERROR_VARIABLE LIBERAFX_SHADER_NO_SOURCES
        LENGTH "${LIBERAFX_SHADER_MANIFEST_TEXT}" shaders ${LIBERAFX_SHADER_INDEX} sources)
    if(LIBERAFX_SHADER_NO_SOURCES OR LIBERAFX_SHADER_SOURCE_COUNT EQUAL 0)
        continue()
    endif()
    math(EXPR LIBERAFX_SHADER_SOURCE_LAST "${LIBERAFX_SHADER_SOURCE_COUNT} - 1")
    foreach(LIBERAFX_SHADER_SOURCE_INDEX RANGE ${LIBERAFX_SHADER_SOURCE_LAST})
        string(JSON LIBERAFX_SHADER_SOURCE GET "${LIBERAFX_SHADER_MANIFEST_TEXT}"
            shaders ${LIBERAFX_SHADER_INDEX} sources ${LIBERAFX_SHADER_SOURCE_INDEX})
        target_sources(liberafx_godot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/${LIBERAFX_SHADER_SOURCE}")
    endforeach()
endforeach()
# The sprite material include ships with the addon (shaders/libera_sprite.gdshaderinc) for user
# materials; the built-in sprite shaders embed the same text.
set(LIBERAFX_SPRITE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/libera_sprite.gdshaderinc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LIBERAFX_SPRITE_INCLUDE}")
file(READ "${LIBERAFX_SPRITE_INCLUDE}" LIBERAFX_SPRITE_INCLUDE_TEXT)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaSpriteInclude.h"
    "// Generated from shaders/libera_sprite.gdshaderinc by CMake. DO NOT EDIT.
#pragma once
"
    "namespace liberafx::godot_adapter::sprite_shader {
inline constexpr auto include = R\"LIBERA(
"
    "${LIBERAFX_SPRITE_INCLUDE_TEXT})LIBERA\";
}
")
# The colour include (shaders/libera_color.gdshaderinc) is in every built-in shader that the CPU parts of an effect draw with.
set(LIBERAFX_COLOR_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/libera_color.gdshaderinc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LIBERAFX_COLOR_INCLUDE}")
file(READ "${LIBERAFX_COLOR_INCLUDE}" LIBERAFX_COLOR_INCLUDE_TEXT)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaColorInclude.h"
    "// Generated from shaders/libera_color.gdshaderinc by CMake. DO NOT EDIT.
#pragma once
"
    "namespace liberafx::godot_adapter::color_include {
inline constexpr auto include = R\"LIBERA(
"
    "${LIBERAFX_COLOR_INCLUDE_TEXT})LIBERA\";
}
")
# The material parameter include (shaders/params/parameters.gdshaderinc): the built-in Procedural Model shader reads its
# particle values through it (#337).
set(LIBERAFX_PARAMETER_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/params/parameters.gdshaderinc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LIBERAFX_PARAMETER_INCLUDE}")
file(READ "${LIBERAFX_PARAMETER_INCLUDE}" LIBERAFX_PARAMETER_INCLUDE_TEXT)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaParameterInclude.h"
    "// Generated from shaders/params/parameters.gdshaderinc by CMake. DO NOT EDIT.
#pragma once
"
    "namespace liberafx::godot_adapter::parameter_include {
inline constexpr auto include = R\"LIBERA(
"
    "${LIBERAFX_PARAMETER_INCLUDE_TEXT})LIBERA\";
}
")
# The GPU metaball include ships the same way (shaders/libera_metaball.gdshaderinc): user Engine Materials
# of a GPU Metaball Renderer include it, and the built-in GPU metaball shaders embed its text.
set(LIBERAFX_METABALL_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/shaders/libera_metaball.gdshaderinc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LIBERAFX_METABALL_INCLUDE}")
file(READ "${LIBERAFX_METABALL_INCLUDE}" LIBERAFX_METABALL_INCLUDE_TEXT)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaMetaballInclude.h"
    "// Generated from shaders/libera_metaball.gdshaderinc by CMake. DO NOT EDIT.
#pragma once
"
    "namespace liberafx::godot_adapter::metaball_include {
inline constexpr auto include = R\"LIBERA(
"
    "${LIBERAFX_METABALL_INCLUDE_TEXT})LIBERA\";
}
")
target_include_directories(liberafx_godot PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    src
    src/Player
    src/Host
    src/Package
    src/Live
    src/PointSets
    src/Fields
    src/Procedural
    src/Renderer
    src/Renderer/Sprite
    src/Renderer/Metaball
    src/Renderer/Ribbon
    src/Renderer/Decal
    src/Renderer/Light
    src/Renderer/Project
    src/Gpu)
target_link_libraries(liberafx_godot PRIVATE godot::cpp LiberaRuntimeCore liberafx_live_preview)
target_compile_features(liberafx_godot PRIVATE cxx_std_17)
if(NOT MSVC)
    # The same float rule as Core (Core/CMakeLists.txt): arm64 compilers fuse multiply and add unless told not to.
    target_compile_options(liberafx_godot PRIVATE -ffp-contract=off)
endif()
# The class documentation in the editor's help (F1). A release template has no use for it.
if(NOT GODOTCPP_TARGET STREQUAL "template_release")
    find_package(Python3 3.4 REQUIRED) # godot-cpp finds it for its own folder only
    target_doc_sources(liberafx_godot "${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaFxEffect.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaFxGameIoEvent.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaFxGlobals.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaFxRandom.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaFxViewPlace.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaPostProcessController.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaRenderer.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaRendererFrame.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaRendererSetup.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaRenderers.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaScreenEffect.xml;${CMAKE_CURRENT_SOURCE_DIR}/doc_classes/LiberaScreenRect.xml")
endif()
option(LIBERAFX_GODOT_TEST_HOOKS "Compile isolated GPU verification hooks" OFF)
if(LIBERAFX_GODOT_TEST_HOOKS)
    target_compile_definitions(liberafx_godot PRIVATE LIBERAFX_GODOT_TEST_HOOKS=1)
    target_sources(liberafx_godot PRIVATE
        src/Fields/LiberaFxGodotFluid2DTestHooks.cpp
        src/Gpu/LiberaFxGodotGpuTestHooks.cpp
        src/Gpu/LiberaFxGodotGpuSortTestHooks.cpp
        src/Gpu/LiberaFxGodotGpuCpuSpritesTestHooks.cpp
        src/Player/LiberaFxGodotPlayerTestHooks.cpp
        src/Renderer/Sprite/LiberaFxGodotCpuSpritesTestHooks.cpp)
endif()
if(LIBERAFX_PROJECT_NODE_SOURCES)
    target_sources(liberafx_godot PRIVATE ${LIBERAFX_PROJECT_NODE_SOURCES})
    target_compile_definitions(liberafx_godot PRIVATE LIBERAFX_HAS_PROJECT_NODES=1)
endif()
set_target_properties(liberafx_godot PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# The same library for release templates, without the parts for development (#574, docs/design/foundation-2.md 2.6): the .gdextension
# names it for release exports. Everything else is compiled once.
add_library(liberafx_godot_release SHARED src/Live/LiberaFxGodotNoDevelopment.cpp
    "$<FILTER:$<TARGET_OBJECTS:liberafx_godot>,EXCLUDE,LiberaFxGodot(PreviewConnection|Development|LiveGame|AssetOverride)[.]|doc_source>")
target_include_directories(liberafx_godot_release PRIVATE src/Live src/Host)
target_link_libraries(liberafx_godot_release PRIVATE godot::cpp LiberaRuntimeCore)
target_compile_features(liberafx_godot_release PRIVATE cxx_std_17)
set_target_properties(liberafx_godot_release PROPERTIES
    OUTPUT_NAME liberafx_godot.release
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
