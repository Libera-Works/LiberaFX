cmake_minimum_required(VERSION 3.16)
project(LiberaFxRuntime LANGUAGES CXX)

find_package(Threads REQUIRED)

# Core's floor is C++17. Engines may compile it newer (the Unreal plugin builds it as C++20 with exceptions);
# LIBERAFX_CXX_STANDARD=20 builds the same way here so both stay green (#139).
set(LIBERAFX_CXX_STANDARD 17 CACHE STRING "C++ standard for Core and its tests (17 or 20)")
set_property(CACHE LIBERAFX_CXX_STANDARD PROPERTY STRINGS 17 20)
if(NOT LIBERAFX_CXX_STANDARD MATCHES "^(17|20)$")
    message(FATAL_ERROR "LIBERAFX_CXX_STANDARD must be 17 or 20")
endif()
# #144 determinism rule 1: no fast-math and no FMA contraction (LbFloatPolicy.h repeats this as pragmas, which GCC
# ignores). For every target of this folder, not only liberafx_runtime (#305): liberafx_native computes results in its own
# sources (LbInterop*.cpp), and the tests compute the references they compare with. arm64 has fused multiply-add in its
# base instruction set, so compilers use it there unless told not to; x64 builds without -mfma never do.
# The Godot and Unity native builds take these targets as they are.
# CI and Tools/Select-Tests.py set it: LIBERA FX builds without a warning on every compiler. A plain build only shows them.
if(DEFINED ENV{LIBERAFX_WARNINGS_AS_ERRORS})
    set(CMAKE_COMPILE_WARNING_AS_ERROR ON)
endif()
if(MSVC)
    # The sources are UTF-8 without a BOM; without this the compiler reads them in the code page of the PC (932 in Japan: C4819).
    add_compile_options(/utf-8 /fp:precise)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # /fp:precise means contraction "on" in clang-cl; turn it off (the warning about overriding it is expected).
        add_compile_options(-Wno-overriding-option /clang:-ffp-contract=off)
    endif()
else()
    add_compile_options(-ffp-contract=off -fno-fast-math)
endif()
add_library(liberafx_runtime STATIC
    Source/Vm/LbVfxProgram.cpp
    Source/Vm/LbVfxInstance.cpp
    Source/Vm/LbVfxInstanceSignals.cpp
    Source/Vm/LbVfxInstanceEvaluation.cpp
    Source/Vm/LbEvaluationFailure.cpp
    Source/Vm/LbVfxProgramInputs.cpp
    Source/Vm/LbValueNotes.cpp
    Source/Vm/LbValueRules.cpp
    Source/Vm/LbVfxInstanceParameters.cpp
    Source/Live/LbLivePreview.cpp
    Source/Package/LbJson.cpp
    Source/Renderer/LbDrawDescription.cpp
    Source/Renderer/LbDrawLevels.cpp
    Source/Renderer/LbLodViews.cpp
    Source/Renderer/LbDrawBatches.cpp
    Source/Particles/LbParticleSort.cpp
    Source/Renderer/LbDrawDescriptionRibbon.cpp
    Source/Renderer/LbDrawDescriptionProcedural.cpp
    Source/Renderer/LbDrawDescriptionProject.cpp
    Source/Renderer/LbRendererFrame.cpp
    Source/Renderer/LbFakeLight.cpp
    Source/Renderer/LbLights.cpp
    Source/Renderer/LbWorldLights.cpp
    Source/Renderer/LbMaterialParameters.cpp
    Source/Gpu/LbGpuPayload.cpp
    Source/Gpu/LbGpuPayloadCodec.cpp
    Source/Gpu/LbGpuPayloadFluid.cpp
    Source/Gpu/LbGpuPayloadOperators.cpp
    Source/Gpu/LbGpuPayloadPacket.cpp
    Source/Gpu/LbGpuPayloadProgram.cpp
    Source/Gpu/LbFluidBudget.cpp
    Source/Gpu/LbGpuBatch.cpp
    Source/Gpu/LbGpuPool.cpp
    Source/Gpu/LbGpuStepOrder.cpp
    Source/Gpu/LbGpuWork.cpp
    Source/Gpu/LbGpuWorkConstraints.cpp
    Source/Gpu/LbGpuWorkDrawBoxes.cpp
    Source/Gpu/LbGpuWorkFields.cpp
    Source/Gpu/LbGpuWorkFluid2D.cpp
    Source/Gpu/LbGpuWorkFluids.cpp
    Source/Gpu/LbGpuWorkTopology.cpp
    Source/Gpu/LbGpuWorkLights.cpp
    Source/Gpu/LbGpuWorkModelPlaces.cpp
    Source/Gpu/LbGpuWorkMetaballs.cpp
    Source/Gpu/LbGpuWorkParticles.cpp
    Source/Gpu/LbGpuWorkPointSets.cpp
    Source/Gpu/LbGpuWorkProcedural.cpp
    Source/Gpu/LbGpuPayloadTopology.cpp
    Source/Host/LbFrameInputs.cpp
    Source/Renderer/LbDrawPlacement.cpp
    Source/Live/LbLiveGame.cpp
    Source/Host/LbAssetOverrides.cpp
    Source/Vm/LbBuiltinNodes.cpp
    Source/Vm/LbBuiltinMathNodes.cpp
    Source/Vm/LbBuiltinSignalNodes.cpp
    Source/Vm/LbBuiltinTimeNodes.cpp
    Source/Math/LbMatrixMath.cpp
    Source/Math/LbDeterministicMath.cpp
    Source/Math/LbFastMath.cpp
    Source/Host/LbTicks.cpp
    Source/Math/LbTypedMath.cpp
    Source/Math/LbTypedRotation.cpp
    Source/Vm/LbVmReference.cpp
    Source/Math/LbSharedName.cpp
    Source/Math/LbMathDeterminism.cpp
    Source/Math/LbCoordinateBasis.cpp
    Source/Fields/LbField.cpp
    Source/Package/LbBake.cpp
    Source/Fields/LbWorldField.cpp
    Source/Fields/LbWorldFieldLinger.cpp
    Source/Fields/LbWorldFieldPoints.cpp
    Source/Fields/LbWorldFieldKinds.cpp
    Source/Fields/LbWorldFieldSimulation.cpp
    Source/Fields/LbWorldFieldExternal.cpp
    Source/Fields/LbWorldFieldSdf.cpp
    Source/Fields/LbWorldFieldStamp.cpp
    Source/Fields/LbWorldFieldLive.cpp
    Source/Renderer/LbPostProcessModules.cpp
    Source/Renderer/LbRenderTargetSlots.cpp
    Source/Renderer/LbTargetSlotBlock.cpp
    Source/Renderer/LbRadialBlur.cpp
    Source/Renderer/LbRadialBlurCards.cpp
    Source/Host/LbSpawnableHostPostProcess.cpp
    Source/PointSets/LbPointSetFreeze.cpp
    Source/PointSets/LbGpuPointSetSource.cpp
    Source/Fields/LbFluid3DEvents.cpp
    Source/Fields/LbWorldFieldFluids.cpp
    Source/Fields/LbWorldFieldGather.cpp
    Source/PointSets/LbPointSet.cpp
    Source/PointSets/LbPointSetCurve.cpp
    Source/PointSets/LbPointSetSort.cpp
    Source/PointSets/LbPointSetEdges.cpp
    Source/PointSets/LbSharedPointSets.cpp
    Source/PointSets/LbBonePoints.cpp
    Source/PointSets/LbPointSetTexture.cpp
    Source/PointSets/LbPointRule.cpp
    Source/Host/LbRuntimeProfile.cpp
    Source/Vm/LbDelayNode.cpp
    Source/Host/LbGeneratorPool.cpp
    Source/Host/LbGeneratorPoolEvaluation.cpp
    Source/Host/LbNamedIo.cpp
    Source/Host/LbNamedIoProperties.cpp
    Source/Host/LbNamedIoExecution.cpp
    Source/Host/LbNamedIoEvents.cpp
    Source/Host/LbEffectLifecycle.cpp
    Source/Package/LbSpawnablePackage.cpp
    Source/Package/LbPackageLibraries.cpp
    Source/Package/LbPackageBlock.cpp
    Source/Host/LbSpawnableHost.cpp
    Source/Host/LbSpawnableHostExecution.cpp
    Source/Host/LbSpawnableHostInitialize.cpp
    Source/Host/LbSpawnableHostScheduling.cpp
    Source/Host/LbSpawnableHostFinish.cpp
    Source/Host/LbSpawnableHostApi.cpp
    Source/Host/LbSpawnableHostAdvance.cpp
    Source/Host/LbSpawnableHostInputs.cpp
    Source/Host/LbSpawnableHostFixedStep.cpp
    Source/Host/LbSpawnableHostBirthSpread.cpp
    Source/Host/LbSpawnableHostPool.cpp
    Source/Host/LbSpawnableHostParticleFields.cpp
    Source/Host/LbSpawnableHostStatistics.cpp
    Source/Host/LbSpawnableHostReport.cpp
    Source/Host/LbSpawnableHostQualityStops.cpp
    Source/Host/LbSpawnableHostGameTags.cpp
    Source/Host/LbSpawnableHostGraphics.cpp
    Source/Host/LbEffectWorld.cpp
    Source/Host/LbEffectWorldBudget.cpp Source/Host/LbThreads.cpp)
target_sources(liberafx_runtime PRIVATE Source/Host/LbPreparedPlayback.cpp Source/Host/LbEffectPlan.cpp Source/Host/LbEffectPrograms.cpp)
target_sources(liberafx_runtime PRIVATE Source/Renderer/Sprite/LbParticleSprite.cpp)
target_sources(liberafx_runtime PRIVATE Source/Renderer/Ribbon/LbRibbonProfile.cpp)
target_sources(liberafx_runtime PRIVATE Source/Topology/LbTopology.cpp)
target_sources(liberafx_runtime PRIVATE Source/Topology/LbTopologyPaths.cpp)
target_sources(liberafx_runtime PRIVATE Source/Topology/LbTopologySequential.cpp)
target_sources(liberafx_runtime PRIVATE Source/Topology/LbLineVelocity.cpp)
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostReuse.cpp)
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostCpuGroups.cpp)
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostInstanceLoop.cpp Source/Host/LbGeneratorPoolFrame.cpp) # #276
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostScope.cpp Source/Host/LbSpawnableHostSignals.cpp Source/Host/LbSpawnableHostValueRoutes.cpp) # #369
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostSignalProperties.cpp) # #290
target_sources(liberafx_runtime PRIVATE Source/Host/LbSpawnableHostPause.cpp) # #515
target_sources(liberafx_runtime PRIVATE Source/Host/LbGlobalGameIo.cpp Source/Host/LbGlobalGameIoReader.cpp Source/Host/LbGlobalListConvert.cpp) # #290
target_sources(liberafx_runtime PRIVATE Source/Host/LbStateSignals.cpp) # #352
target_sources(liberafx_runtime PRIVATE Source/Host/LbPlayer.cpp Source/Host/LbStage.cpp Source/Host/LbStageEvents.cpp) # #574
target_sources(liberafx_runtime PRIVATE Source/Host/LbGameCall.cpp) # #647
target_sources(liberafx_runtime PRIVATE Source/Package/LbPackageGameIo.cpp) # #424
target_sources(liberafx_runtime PRIVATE Source/Package/LbPackageNeeds.cpp) # #391
target_sources(liberafx_runtime PRIVATE Source/Vm/LbLogicalNodes.cpp)
target_sources(liberafx_runtime PRIVATE Source/Vm/LbPhasePrimitives.cpp)
target_sources(liberafx_runtime PRIVATE Source/Renderer/Metaball/LbMetaballMesher.cpp Source/Renderer/Metaball/LbMetaballShape.cpp)
target_sources(liberafx_runtime PRIVATE Source/Live/LbPreviewConnectionInvitation.cpp)
target_sources(liberafx_runtime PRIVATE Source/Renderer/LbDrawVisibility.cpp)
target_sources(liberafx_runtime PRIVATE Source/Renderer/LbViewBoxes.cpp) # #571
target_sources(liberafx_runtime PRIVATE Source/Renderer/LbRenderViews.cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Particles/CpuParticles.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Renderer/RenderGraph.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Procedural/ProceduralModel.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Procedural/GeometryPlan.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Math/QuaternionRandom/QuaternionRandomNodes.cmake")
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source/Math/LbNoiseNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source/Collision/LbCollideNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source/Collision/LbSceneDepthCollide.cpp)
target_sources(liberafx_runtime PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Constraints/LbCpuParticleConstraints.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Constraints/LbCpuParticleConstrainedPoints.cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/UnityCheck.cmake")
add_library(LiberaRuntimeCore ALIAS liberafx_runtime)
target_include_directories(liberafx_runtime PUBLIC include)
target_compile_features(liberafx_runtime PUBLIC cxx_std_${LIBERAFX_CXX_STANDARD})
target_link_libraries(liberafx_runtime PUBLIC Threads::Threads)
set_target_properties(liberafx_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Unreal builds these sources with a name that hides another one as an error: a local (C4456), a parameter (C4457),
# a class member (C4458) or a global (C4459). The native build does the same, so native-ctest finds it first.
set(LIBERAFX_HIDDEN_NAME_ERRORS "")
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(LIBERAFX_HIDDEN_NAME_ERRORS /we4456 /we4457 /we4458 /we4459)
endif()
target_compile_options(liberafx_runtime PRIVATE ${LIBERAFX_HIDDEN_NAME_ERRORS})

option(LIBERAFX_BUILD_INTEROP "Build the native C ABI plugin" ON)
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Live/Preview/LivePreview.cmake")

# C entry points that both the static runtime and the native DLL carry (ribbon and procedural), compiled once.
# With the DLL they are built exported (LIBERA_INTEROP_BUILD: dllexport on Windows, default visibility elsewhere)
# into an object library that both targets take: the DLL links the objects directly, so it exports every entry
# point whether or not its own code calls it, and the static library's copies are never pulled in beside them.
# So none of these files may have a C++ function that the runtime calls: that would pull the copy in (lld-link then stops with
# "duplicate symbol"; the linker of Visual Studio takes one of the two and says nothing).
# Without the DLL (engine builds such as Godot) they are plain static code, and nothing extra is exported.
set(LIBERAFX_EXPORTED_C_SOURCES
    Source/Renderer/Ribbon/LbRibbonDraw.cpp Source/Renderer/Ribbon/LbRibbonInterpolate.cpp Source/Renderer/Ribbon/LbRibbonTopology.cpp Source/Renderer/Ribbon/LbRibbonTopologyCompute.cpp Source/Renderer/Ribbon/LbRibbonTopologyCustom.cpp Source/Renderer/Ribbon/LbRibbonTopologyEdges.cpp
    Source/Procedural/LbProceduralPixel.cpp
    Source/Procedural/GeometryPlanPreview.cpp Source/Procedural/VertexAnimationFile.cpp)
if(LIBERAFX_BUILD_INTEROP)
    add_library(liberafx_exported_c OBJECT ${LIBERAFX_EXPORTED_C_SOURCES})
    # The runtime's own settings (generator expressions, so later additions such as LIBERAFX_MATH_FORCE_SCALAR count).
    target_include_directories(liberafx_exported_c PRIVATE $<TARGET_PROPERTY:liberafx_runtime,INCLUDE_DIRECTORIES>)
    target_compile_definitions(liberafx_exported_c PRIVATE $<TARGET_PROPERTY:liberafx_runtime,COMPILE_DEFINITIONS>
        LIBERA_INTEROP_BUILD=1)
    target_compile_options(liberafx_exported_c PRIVATE $<TARGET_PROPERTY:liberafx_runtime,COMPILE_OPTIONS>)
    target_compile_features(liberafx_exported_c PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    target_link_libraries(liberafx_exported_c PRIVATE Threads::Threads)
    set_target_properties(liberafx_exported_c PROPERTIES POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    target_sources(liberafx_runtime PRIVATE $<TARGET_OBJECTS:liberafx_exported_c>)
else()
    target_sources(liberafx_runtime PRIVATE ${LIBERAFX_EXPORTED_C_SOURCES})
endif()
set(LIBERAFX_PROJECT_NODE_SOURCES "" CACHE STRING "Project C++ sources (absolute paths) for native adapters")
# The C interface (include/liberafx/*.h) beside what LIBERAFX_EXPORTED_C_SOURCES has. GpuReference.cmake adds one more file.
set(LIBERAFX_C_SOURCES
    Source/Interop/LbInterop.cpp
    Source/Interop/LbInteropAdapters.cpp
    Source/Interop/LbInteropAssetOverrides.cpp
    Source/Interop/LbInteropBudget.cpp
    Source/Interop/LbInteropCoordinates.cpp
    Source/Interop/LbInteropCpuSpriteGpu.cpp
    Source/Interop/LbInteropCustomNodes.cpp
    Source/Interop/LbInteropDecal.cpp
    Source/Interop/LbInteropDrawBatches.cpp
    Source/Interop/LbInteropDrawDescription.cpp
    Source/Interop/LbInteropDrawVisibility.cpp
    Source/Interop/LbInteropEffectLifecycle.cpp
    Source/Interop/LbInteropEffectWorld.cpp
    Source/Interop/LbInteropFluid.cpp
    Source/Interop/LbInteropFrameInputs.cpp
    Source/Interop/LbInteropGameIo.cpp
    Source/Interop/LbInteropGameTags.cpp
    Source/Interop/LbInteropGeneratorPool.cpp
    Source/Interop/LbInteropGlobalGameIo.cpp
    Source/Interop/LbInteropGpuLayout.cpp
    Source/Interop/LbInteropGpuPayload.cpp
    Source/Interop/LbInteropGpuPointSets.cpp
    Source/Interop/LbInteropGpuPool.cpp
    Source/Interop/LbInteropGpuWork.cpp
    Source/Interop/LbInteropHooks.cpp
    Source/Interop/LbInteropInstance.cpp
    Source/Interop/LbInteropLights.cpp
    Source/Interop/LbInteropLiveGame.cpp
    Source/Interop/LbInteropLodViews.cpp
    Source/Interop/LbInteropMath.cpp
    Source/Interop/LbInteropMetaball.cpp
    Source/Interop/LbInteropModelPlaces.cpp
    Source/Interop/LbInteropPackage.cpp
    Source/Interop/LbInteropParticleFields.cpp
    Source/Interop/LbInteropParticleSprite.cpp
    Source/Interop/LbInteropPlayback.cpp
    Source/Interop/LbInteropPlayer.cpp
    Source/Interop/LbInteropPointSetCurve.cpp
    Source/Interop/LbInteropPostProcess.cpp
    Source/Interop/LbInteropPreview.cpp
    Source/Interop/LbInteropRenderTargetSlots.cpp
    Source/Interop/LbInteropRenderViews.cpp
    Source/Interop/LbInteropRenderers.cpp
    Source/Interop/LbInteropRuntimeProfile.cpp
    Source/Interop/LbInteropSession.cpp
    Source/Interop/LbInteropSpawnableHost.cpp
    Source/Interop/LbInteropSpawnableHostPool.cpp
    Source/Interop/LbInteropSprite.cpp
    Source/Interop/LbInteropStateSignals.cpp
    Source/Interop/LbInteropStatistics.cpp
    Source/Interop/LbInteropThreads.cpp
    Source/Particles/LbInteropCpuParticles.cpp
    Source/Renderer/LbInteropRenderGraph.cpp)
# What both libraries with the C interface have in common.
function(liberafx_c_interface target)
    target_sources(${target} PRIVATE ${LIBERAFX_C_SOURCES} ${LIBERAFX_PROJECT_NODE_SOURCES})
    target_include_directories(${target} PUBLIC include)
    target_compile_options(${target} PRIVATE ${LIBERAFX_HIDDEN_NAME_ERRORS})
    target_compile_features(${target} PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_PROJECT_NODE_SOURCES)
        target_compile_definitions(${target} PRIVATE LIBERAFX_HAS_PROJECT_NODES=1)
    endif()
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
endfunction()

# All of Core with the C interface in one static library, for an engine that links Core into itself. Nobody sets a definition.
# It holds the objects of liberafx_runtime too, so this one file is all to link. Built only for who links it or names it.
add_library(liberafx_static STATIC EXCLUDE_FROM_ALL $<TARGET_OBJECTS:liberafx_runtime>)
liberafx_c_interface(liberafx_static)
if(LIBERAFX_BUILD_INTEROP)
    target_sources(liberafx_static PRIVATE ${LIBERAFX_EXPORTED_C_SOURCES}) # the objects beside the DLL are exported ones
endif()
# The settings of liberafx_runtime (a generator expression, so later additions count).
target_compile_definitions(liberafx_static PUBLIC $<TARGET_PROPERTY:liberafx_runtime,INTERFACE_COMPILE_DEFINITIONS>)
target_link_libraries(liberafx_static PUBLIC Threads::Threads)
set(LIBERAFX_GPU_REFERENCE_TARGETS liberafx_static)

if(LIBERAFX_BUILD_INTEROP)
    # The exported ribbon and procedural entry points (see LIBERAFX_EXPORTED_C_SOURCES): the same objects as in liberafx_runtime.
    add_library(liberafx_native SHARED $<TARGET_OBJECTS:liberafx_exported_c>)
    liberafx_c_interface(liberafx_native)
    target_compile_definitions(liberafx_native PRIVATE LIBERA_INTEROP_BUILD=1)
    target_link_libraries(liberafx_native PRIVATE liberafx_runtime Threads::Threads)
    set_target_properties(liberafx_runtime PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
    list(APPEND LIBERAFX_GPU_REFERENCE_TARGETS liberafx_native)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/GpuReference.cmake")

option(LIBERAFX_BUILD_TESTS "Build runtime tests" OFF)
option(LIBERAFX_BUILD_BENCHMARKS "Build runtime backend microbenchmarks" OFF)
option(LIBERAFX_MATH_FORCE_SCALAR "Disable native SIMD math" OFF)
# #151: per-phase step timers (LbPhaseTimers.h) for the benchmarks; never in shipped builds.
option(LIBERAFX_PHASE_TIMERS "Time the phases of a CPU particle step (benchmarks only)" OFF)
if(LIBERAFX_PHASE_TIMERS)
    target_compile_definitions(liberafx_runtime PUBLIC LIBERAFX_PHASE_TIMERS=1)
endif()
if(LIBERAFX_MATH_FORCE_SCALAR)
    target_compile_definitions(liberafx_runtime PUBLIC LIBERAFX_MATH_FORCE_SCALAR=1)
endif()
if(LIBERAFX_BUILD_BENCHMARKS)
    add_executable(liberafx_global_game_io_benchmarks benchmarks/GlobalGameIoBenchmarks.cpp)
    target_link_libraries(liberafx_global_game_io_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_host_pool_benchmarks benchmarks/HostPoolBenchmarks.cpp)
    target_link_libraries(liberafx_host_pool_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_small_effect_benchmarks benchmarks/SmallEffectBenchmarks.cpp)
    target_link_libraries(liberafx_small_effect_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_small_world_benchmarks benchmarks/SmallWorldBenchmarks.cpp)
    target_link_libraries(liberafx_small_world_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_particle_host_benchmarks benchmarks/ParticleHostBenchmarks.cpp)
    target_link_libraries(liberafx_particle_host_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_particle_phase_benchmarks benchmarks/ParticlePhaseBenchmarks.cpp)
    target_link_libraries(liberafx_particle_phase_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_render_graph_benchmarks benchmarks/RenderGraphBenchmarks.cpp)
    target_link_libraries(liberafx_render_graph_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_sprite_prepare_benchmarks benchmarks/SpritePrepareBenchmarks.cpp)
    target_link_libraries(liberafx_sprite_prepare_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_ribbon_net_benchmarks benchmarks/RibbonNetBenchmarks.cpp)
    target_link_libraries(liberafx_ribbon_net_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_math_backend_benchmarks benchmarks/MathBackendBenchmarks.cpp)
    target_link_libraries(liberafx_math_backend_benchmarks PRIVATE liberafx_runtime)
    target_compile_definitions(liberafx_math_backend_benchmarks PRIVATE
        LIBERAFX_MATH_BENCHMARK_CONFIGURATION="$<CONFIG>")
    add_executable(liberafx_fast_math_benchmarks benchmarks/FastMathBenchmarks.cpp)
    target_link_libraries(liberafx_fast_math_benchmarks PRIVATE liberafx_runtime)
endif()
# #264: a Spawnable instance's CPU world touched while its advance is pending (a missed flush) stops the process in
# test and Debug builds (LbSpawnableHostInternal.h GuardedCpuWorld).
if(LIBERAFX_BUILD_TESTS)
    target_compile_definitions(liberafx_runtime PUBLIC LIBERAFX_PENDING_CPU_GUARD=1)
else()
    target_compile_definitions(liberafx_runtime PUBLIC $<$<CONFIG:Debug>:LIBERAFX_PENDING_CPU_GUARD=1>)
endif()
if(LIBERAFX_BUILD_TESTS)
    # Optional compiler-produced fixtures, generated in an isolated directory.
    # Without this option the corresponding tests report SKIP rather than success.
    set(LIBERAFX_RUNTIME_FIXTURE_ROOT "" CACHE PATH "Root of compiler-produced Runtime test fixtures")
    enable_testing()
    # #255: a test that reads compiler fixtures carries the label "fixture". Select-Tests runs those in the
    # native-fixture-ctest suite, configured with LIBERAFX_RUNTIME_FIXTURE_ROOT after fixtures-regen, and native-ctest
    # (no fixture root) leaves them out, so none of them ends as a silent skip (77) or goes unregistered. Each
    # registration file labels its own; a test this configuration does not register is passed over.
    function(liberafx_fixture_tests)
        foreach(liberafx_fixture_test IN LISTS ARGN)
            if(TEST ${liberafx_fixture_test})
                set_tests_properties(${liberafx_fixture_test} PROPERTIES LABELS fixture)
            endif()
        endforeach()
    endfunction()
    include(Source/HeadersWithoutExceptions.cmake)
    # #238: each feature registers its native tests in Core/tests/cmake/<feature>.cmake, so a new or changed
    # test selects only that feature (Tools/test-features.json) instead of every suite.
    file(GLOB LIBERAFX_TEST_REGISTRATIONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/*.cmake")
    foreach(liberafx_test_registration IN LISTS LIBERAFX_TEST_REGISTRATIONS)
        include("${liberafx_test_registration}")
    endforeach()
    # Failed checks end the test with a message instead of a modal Debug CRT dialog that stalls ctest, with every compiler (#636).
    if(WIN32)
        get_property(liberafx_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
        foreach(liberafx_test_target IN LISTS liberafx_test_targets)
            get_target_property(liberafx_test_type ${liberafx_test_target} TYPE)
            if(liberafx_test_type STREQUAL "EXECUTABLE" AND liberafx_test_target MATCHES "_tests$")
                target_sources(${liberafx_test_target} PRIVATE tests/TestNoErrorDialogs.cpp)
            endif()
        endforeach()
    endif()
endif()

