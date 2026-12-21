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
    Core/LbVfxProgram.cpp
    Core/LbVfxInstance.cpp
    Core/LbVfxInstanceSignals.cpp
    Core/LbVfxInstanceEvaluation.cpp
    Core/LbVfxInstanceParameters.cpp
    Core/LbLivePreview.cpp
    Core/LbJson.cpp
    Core/LbDrawDescription.cpp
    Core/LbDrawLevels.cpp
    Core/LbParticleSort.cpp
    Core/LbDrawDescriptionRibbon.cpp
    Core/LbDrawDescriptionProcedural.cpp
    Core/LbMaterialParameters.cpp
    Core/LbGpuPayload.cpp
    Core/LbGpuPayloadCodec.cpp
    Core/LbGpuPayloadFluid.cpp
    Core/LbGpuPayloadOperators.cpp
    Core/LbGpuPayloadPacket.cpp
    Core/LbGpuPayloadProgram.cpp
    Core/LbGpuBatch.cpp
    Core/LbGpuPayloadTopology.cpp
    Core/LbFrameInputs.cpp
    Core/LbDrawPlacement.cpp
    Core/LbLiveGame.cpp
    Core/LbAssetOverrides.cpp
    Core/LbBuiltinNodes.cpp
    Core/LbBuiltinMathNodes.cpp
    Core/LbBuiltinSignalNodes.cpp
    Core/LbBuiltinTimeNodes.cpp
    Core/LbMatrixMath.cpp
    Core/LbDeterministicMath.cpp
    Core/LbFastMath.cpp
    Core/LbTicks.cpp
    Core/LbTypedMath.cpp
    Core/LbTypedRotation.cpp
    Core/LbVmReference.cpp
    Core/LbMathDeterminism.cpp
    Core/LbCoordinateBasis.cpp
    Core/LbField.cpp
    Core/LbBake.cpp
    Core/LbWorldField.cpp
    Core/LbWorldFieldLinger.cpp
    Core/LbWorldFieldPoints.cpp
    Core/LbWorldFieldKinds.cpp
    Core/LbWorldFieldSimulation.cpp
    Core/LbWorldFieldExternal.cpp
    Core/LbWorldFieldSdf.cpp
    Core/LbPostProcess.cpp
    Core/LbSpawnableHostPostProcess.cpp
    Core/LbPointSetFreeze.cpp
    Core/LbGpuPointSetSource.cpp
    Core/LbWorldFieldFluids.cpp
    Core/LbWorldFieldGather.cpp
    Core/LbPointSet.cpp
    Core/LbPointSetCurve.cpp
    Core/LbPointSetSort.cpp
    Core/LbSharedPointSets.cpp
    Core/LbPointSetTexture.cpp
    Core/LbPointRule.cpp
    Core/LbRuntimeProfile.cpp
    Core/LbDelayNode.cpp
    Core/LbGeneratorPool.cpp
    Core/LbGeneratorPoolEvaluation.cpp
    Core/LbNamedIo.cpp
    Core/LbNamedIoProperties.cpp
    Core/LbNamedIoExecution.cpp
    Core/LbNamedIoEvents.cpp
    Core/LbEffectLifecycle.cpp
    Core/LbSpawnablePackage.cpp
    Core/LbPackageLibraries.cpp
    Core/LbSpawnableHost.cpp
    Core/LbSpawnableHostExecution.cpp
    Core/LbSpawnableHostInitialize.cpp
    Core/LbSpawnableHostScheduling.cpp
    Core/LbSpawnableHostFinish.cpp
    Core/LbSpawnableHostApi.cpp
    Core/LbSpawnableHostAdvance.cpp
    Core/LbSpawnableHostInputs.cpp
    Core/LbSpawnableHostFixedStep.cpp
    Core/LbSpawnableHostPool.cpp
    Core/LbSpawnableHostParticleFields.cpp
    Core/LbSpawnableHostStatistics.cpp
    Core/LbSpawnableHostQualityStops.cpp
    Core/LbSpawnableHostGameTags.cpp
    Core/LbEffectWorld.cpp
    Core/LbEffectWorldBudget.cpp Core/LbThreads.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbPreparedPlayback.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbParticleSprite.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbRibbonProfile.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbTopology.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbTopologyNeighbors.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbTopologyPaths.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbTopologyComponents.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbTopologySequential.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbCpuTopologyEvents.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbSpawnableHostReuse.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbSpawnableHostCpuGroups.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbSpawnableHostInstanceLoop.cpp Core/LbGeneratorPoolFrame.cpp) # #276
target_sources(liberafx_runtime PRIVATE Core/LbLogicalNodes.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbInstanceSession.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbPhasePrimitives.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbMetaballMesher.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbPreviewConnectionInvitation.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbDrawVisibility.cpp)
target_sources(liberafx_runtime PRIVATE Core/LbRenderViews.cpp)
target_compile_definitions(liberafx_runtime PUBLIC LIBERA_RIBBON_STATIC=1)
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/CpuParticles/CpuParticles.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/RenderGraph/RenderGraph.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/ProceduralModel/ProceduralModel.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/GeometryPlan/GeometryPlan.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/QuaternionRandom/QuaternionRandomNodes.cmake")
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Noise/LbNoiseNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Collision/LbCollideNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Collision/LbSceneDepthCollide.cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/UnityCheck.cmake")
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

# C entry points that both the static runtime and the native DLL carry (ribbon and procedural), compiled once.
# With the DLL they are built exported (LIBERA_INTEROP_BUILD: dllexport on Windows, default visibility elsewhere)
# into an object library that both targets take: the DLL links the objects directly, so it exports every entry
# point whether or not its own code calls it, and the static library's copies are never pulled in beside them.
# Without the DLL (engine builds such as Godot) they are plain static code, and nothing extra is exported.
set(LIBERAFX_EXPORTED_C_SOURCES
    Core/LbRibbonDraw.cpp Core/LbRibbonTopology.cpp Core/LbRibbonTopologyCompute.cpp Core/LbRibbonTopologyCustom.cpp
    Core/ProceduralModel/LbProceduralPixel.cpp
    Core/GeometryPlan/GeometryPlanPreview.cpp)
if(LIBERAFX_BUILD_INTEROP)
    add_library(liberafx_exported_c OBJECT ${LIBERAFX_EXPORTED_C_SOURCES})
    # The runtime's own settings (generator expressions, so later additions such as LIBERAFX_MATH_FORCE_SCALAR count).
    target_include_directories(liberafx_exported_c PRIVATE $<TARGET_PROPERTY:liberafx_runtime,INCLUDE_DIRECTORIES>)
    target_compile_definitions(liberafx_exported_c PRIVATE $<TARGET_PROPERTY:liberafx_runtime,COMPILE_DEFINITIONS>
        LIBERA_INTEROP_BUILD=1 LIBERA_RIBBON_API=LIBERA_INTEROP_API LIBERA_PROCEDURAL_API=LIBERA_INTEROP_API)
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
if(LIBERAFX_BUILD_INTEROP)
    add_library(liberafx_native SHARED
        Core/LbInterop.cpp
        Core/LbInteropInstance.cpp
        Core/LbInteropEffectLifecycle.cpp
        Core/LbInteropGameIo.cpp
        Core/LbInteropSprite.cpp
        Core/LbInteropGeneratorPool.cpp
        Core/LbInteropSpawnableHost.cpp
        Core/LbInteropSpawnableHostPool.cpp
        Core/LbInteropEffectWorld.cpp
        Core/LbInteropThreads.cpp
        Core/LbInteropCoordinates.cpp
        Core/LbInteropSession.cpp)
    target_compile_options(liberafx_native PRIVATE ${LIBERAFX_HIDDEN_NAME_ERRORS})
    target_sources(liberafx_native PRIVATE Core/CpuParticles/LbInteropCpuParticles.cpp Core/LbInteropPointSetCurve.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropMetaball.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropRuntimeProfile.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropBudget.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropGameTags.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropDrawVisibility.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropStatistics.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropPostProcess.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropParticleFields.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropGpuPointSets.cpp)
    target_sources(liberafx_native PRIVATE Core/RenderGraph/LbInteropRenderGraph.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropGpuVerification.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropMath.cpp)
    include("${CMAKE_CURRENT_SOURCE_DIR}/Core/Gpu/GpuReference.cmake")
    target_sources(liberafx_native PRIVATE Core/LbInteropPackage.cpp Core/LbInteropDrawDescription.cpp Core/LbInteropGpuPayload.cpp Core/LbInteropFrameInputs.cpp Core/LbInteropLiveGame.cpp
        Core/LbInteropAssetOverrides.cpp Core/LbInteropCustomNodes.cpp Core/LbInteropPlayback.cpp
        Core/LbInteropAdapters.cpp Core/LbInteropPreview.cpp
        Core/LbInteropParticleSprite.cpp Core/LbInteropRenderViews.cpp Core/LbInteropCpuSpriteGpu.cpp
        Core/LbInteropFluid.cpp Core/LbInteropGpuLayout.cpp
        Core/LbInteropHooks.cpp)
    # The exported ribbon and procedural entry points (see LIBERAFX_EXPORTED_C_SOURCES): the same objects as the static library's.
    target_sources(liberafx_native PRIVATE $<TARGET_OBJECTS:liberafx_exported_c>)
    target_compile_definitions(liberafx_native PRIVATE LIBERA_PROCEDURAL_API=LIBERA_INTEROP_API)
    target_compile_definitions(liberafx_native PRIVATE LIBERA_RIBBON_API=LIBERA_INTEROP_API)
    target_link_libraries(liberafx_native PRIVATE liberafx_runtime Threads::Threads)
    target_include_directories(liberafx_native PUBLIC include)
    target_compile_features(liberafx_native PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    target_compile_definitions(liberafx_native PRIVATE LIBERA_INTEROP_BUILD=1)
    if(LIBERAFX_PROJECT_NODE_SOURCES)
        target_sources(liberafx_native PRIVATE ${LIBERAFX_PROJECT_NODE_SOURCES})
        target_compile_definitions(liberafx_native PRIVATE LIBERAFX_HAS_PROJECT_NODES=1)
    endif()

    set_target_properties(liberafx_runtime liberafx_native PROPERTIES
        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
endif()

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
    add_executable(liberafx_host_pool_benchmarks benchmarks/HostPoolBenchmarks.cpp)
    target_link_libraries(liberafx_host_pool_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_small_effect_benchmarks benchmarks/SmallEffectBenchmarks.cpp)
    target_link_libraries(liberafx_small_effect_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_particle_host_benchmarks benchmarks/ParticleHostBenchmarks.cpp)
    target_link_libraries(liberafx_particle_host_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_particle_phase_benchmarks benchmarks/ParticlePhaseBenchmarks.cpp)
    target_link_libraries(liberafx_particle_phase_benchmarks PRIVATE liberafx_runtime)
    target_include_directories(liberafx_particle_phase_benchmarks PRIVATE Core)
    add_executable(liberafx_render_graph_benchmarks benchmarks/RenderGraphBenchmarks.cpp)
    target_link_libraries(liberafx_render_graph_benchmarks PRIVATE liberafx_runtime)
    add_executable(liberafx_math_backend_benchmarks benchmarks/MathBackendBenchmarks.cpp)
    target_link_libraries(liberafx_math_backend_benchmarks PRIVATE liberafx_runtime)
    target_include_directories(liberafx_math_backend_benchmarks PRIVATE tests)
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
    # #238: each feature registers its native tests in Runtime/tests/cmake/<feature>.cmake, so a new or changed
    # test selects only that feature (Tools/test-features.json) instead of every suite.
    file(GLOB LIBERAFX_TEST_REGISTRATIONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/*.cmake")
    foreach(liberafx_test_registration IN LISTS LIBERAFX_TEST_REGISTRATIONS)
        include("${liberafx_test_registration}")
    endforeach()
    # Failed checks end the test with a message instead of a modal Debug CRT dialog that stalls ctest.
    if(MSVC)
        get_property(liberafx_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
        foreach(liberafx_test_target IN LISTS liberafx_test_targets)
            get_target_property(liberafx_test_type ${liberafx_test_target} TYPE)
            if(liberafx_test_type STREQUAL "EXECUTABLE" AND liberafx_test_target MATCHES "_tests$")
                target_sources(${liberafx_test_target} PRIVATE tests/TestNoErrorDialogs.cpp)
            endif()
        endforeach()
    endif()
endif()

