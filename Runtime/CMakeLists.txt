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
    Core/LbGpuPayload.cpp
    Core/LbGpuPayloadCodec.cpp
    Core/LbGpuPayloadFluid.cpp
    Core/LbGpuPayloadPacket.cpp
    Core/LbGpuPayloadProgram.cpp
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
    Core/LbWorldFieldKinds.cpp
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
    Core/LbSpawnableHostApi.cpp
    Core/LbSpawnableHostAdvance.cpp
    Core/LbSpawnableHostInputs.cpp
    Core/LbSpawnableHostPool.cpp
    Core/LbSpawnableHostParticleFields.cpp
    Core/LbSpawnableHostStatistics.cpp
    Core/LbEffectWorld.cpp)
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
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/QuaternionRandom/QuaternionRandomNodes.cmake")
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Noise/LbNoiseNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Collision/LbCollideNodes.cpp)
target_sources(liberafx_runtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Core/Collision/LbSceneDepthCollide.cpp)
include("${CMAKE_CURRENT_SOURCE_DIR}/Core/UnityCheck.cmake")
add_library(LiberaRuntimeCore ALIAS liberafx_runtime)
# #144 determinism rule 1: no fast-math and no FMA contraction anywhere in Core (LbFloatPolicy.h repeats this as
# pragmas). PRIVATE options also reach liberafx_exported_c through its COMPILE_OPTIONS generator expression, and the
# Godot and Unity native builds take this target as is.
if(MSVC)
    target_compile_options(liberafx_runtime PRIVATE /fp:precise)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # /fp:precise means contraction "on" in clang-cl; turn it off (the warning about overriding it is expected).
        target_compile_options(liberafx_runtime PRIVATE -Wno-overriding-option /clang:-ffp-contract=off)
    endif()
else()
    target_compile_options(liberafx_runtime PRIVATE -ffp-contract=off -fno-fast-math)
endif()
target_include_directories(liberafx_runtime PUBLIC include)
target_compile_features(liberafx_runtime PUBLIC cxx_std_${LIBERAFX_CXX_STANDARD})
target_link_libraries(liberafx_runtime PUBLIC Threads::Threads)
set_target_properties(liberafx_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)

option(LIBERAFX_BUILD_INTEROP "Build the native C ABI plugin" ON)

# C entry points that both the static runtime and the native DLL carry (ribbon and procedural), compiled once.
# With the DLL they are built exported (LIBERA_INTEROP_BUILD: dllexport on Windows, default visibility elsewhere)
# into an object library that both targets take: the DLL links the objects directly, so it exports every entry
# point whether or not its own code calls it, and the static library's copies are never pulled in beside them.
# Without the DLL (engine builds such as Godot) they are plain static code, and nothing extra is exported.
set(LIBERAFX_EXPORTED_C_SOURCES
    Core/LbRibbonDraw.cpp Core/LbRibbonTopology.cpp Core/LbRibbonTopologyCompute.cpp Core/LbRibbonTopologyCustom.cpp
    Core/ProceduralModel/LbProceduralModel.cpp Core/ProceduralModel/LbProceduralPixel.cpp)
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
        Core/LbInteropCoordinates.cpp
        Core/LbInteropSession.cpp)
    target_sources(liberafx_native PRIVATE Core/CpuParticles/LbInteropCpuParticles.cpp Core/LbInteropPointSetCurve.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropMetaball.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropRuntimeProfile.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropDrawVisibility.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropStatistics.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropPostProcess.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropParticleFields.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropGpuPointSets.cpp)
    target_sources(liberafx_native PRIVATE Core/RenderGraph/LbInteropRenderGraph.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropGpuVerification.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropMath.cpp)
    target_sources(liberafx_native PRIVATE Core/LbInteropPackage.cpp Core/LbInteropDrawDescription.cpp Core/LbInteropGpuPayload.cpp Core/LbInteropFrameInputs.cpp Core/LbInteropLiveGame.cpp
        Core/LbInteropAssetOverrides.cpp Core/LbInteropCustomNodes.cpp Core/LbInteropPlayback.cpp
        Core/LbInteropAdapters.cpp Core/LbInteropPreview.cpp
        Core/LbInteropParticleSprite.cpp Core/LbInteropRenderViews.cpp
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
    add_executable(liberafx_math_backend_benchmarks benchmarks/MathBackendBenchmarks.cpp)
    target_link_libraries(liberafx_math_backend_benchmarks PRIVATE liberafx_runtime)
    target_compile_definitions(liberafx_math_backend_benchmarks PRIVATE
        LIBERAFX_MATH_BENCHMARK_CONFIGURATION="$<CONFIG>")
    add_executable(liberafx_fast_math_benchmarks benchmarks/FastMathBenchmarks.cpp)
    target_link_libraries(liberafx_fast_math_benchmarks PRIVATE liberafx_runtime)
endif()
if(LIBERAFX_BUILD_TESTS)
    # Optional compiler-produced fixtures, generated in an isolated directory.
    # Without this option the corresponding tests report SKIP rather than success.
    set(LIBERAFX_RUNTIME_FIXTURE_ROOT "" CACHE PATH "Root of compiler-produced Runtime test fixtures")
    enable_testing()
    add_executable(liberafx_topology_tests tests/TopologyTests.cpp)
    target_link_libraries(liberafx_topology_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_topology_tests COMMAND liberafx_topology_tests)
    add_executable(liberafx_topology_paths_tests tests/TopologyPathsTests.cpp)
    target_link_libraries(liberafx_topology_paths_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_topology_paths_tests COMMAND liberafx_topology_paths_tests)
    add_executable(liberafx_ribbon_profile_tests tests/RibbonProfileTests.cpp)
    target_link_libraries(liberafx_ribbon_profile_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_profile_tests COMMAND liberafx_ribbon_profile_tests)
    add_executable(liberafx_topology_sequential_tests tests/TopologySequentialTests.cpp)
    target_link_libraries(liberafx_topology_sequential_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_topology_sequential_tests COMMAND liberafx_topology_sequential_tests)
    add_executable(liberafx_cpu_topology_events_tests tests/CpuTopologyEventsTests.cpp)
    target_link_libraries(liberafx_cpu_topology_events_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_cpu_topology_events_tests COMMAND liberafx_cpu_topology_events_tests)
    add_executable(liberafx_effect_world_tests tests/EffectWorldTests.cpp)
    target_link_libraries(liberafx_effect_world_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_effect_world_tests COMMAND liberafx_effect_world_tests)
    add_executable(liberafx_prepared_execution_tests tests/PreparedExecutionTests.cpp)
    target_link_libraries(liberafx_prepared_execution_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_prepared_execution_tests COMMAND liberafx_prepared_execution_tests)
    add_executable(liberafx_particle_sprite_tests tests/ParticleSpriteTests.cpp)
    target_link_libraries(liberafx_particle_sprite_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_particle_sprite_tests COMMAND liberafx_particle_sprite_tests)
    add_executable(liberafx_spawnable_host_pool_tests tests/SpawnableHostPoolTests.cpp)
    target_link_libraries(liberafx_spawnable_host_pool_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_spawnable_host_pool_tests COMMAND liberafx_spawnable_host_pool_tests)
    # #153: counts what default prepared pools hold (its own counting operator new).
    add_executable(liberafx_prepared_pool_memory_tests tests/PreparedPoolMemoryTests.cpp)
    target_link_libraries(liberafx_prepared_pool_memory_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_prepared_pool_memory_tests
            COMMAND liberafx_prepared_pool_memory_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    endif()
    add_executable(liberafx_runtime_profile_tests tests/RuntimeProfileTests.cpp)
    target_link_libraries(liberafx_runtime_profile_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_runtime_profile_tests COMMAND liberafx_runtime_profile_tests)
    add_executable(liberafx_particle_sort_tests tests/ParticleSortTests.cpp)
    target_link_libraries(liberafx_particle_sort_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_particle_sort_tests COMMAND liberafx_particle_sort_tests)
    add_executable(liberafx_draw_visibility_tests tests/DrawVisibilityTests.cpp)
    target_link_libraries(liberafx_draw_visibility_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_draw_visibility_tests COMMAND liberafx_draw_visibility_tests)
    add_executable(liberafx_statistics_tests tests/StatisticsTests.cpp)
    target_link_libraries(liberafx_statistics_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_statistics_tests COMMAND liberafx_statistics_tests)
    add_executable(liberafx_render_views_tests tests/RenderViewsTests.cpp)
    target_link_libraries(liberafx_render_views_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_render_views_tests COMMAND liberafx_render_views_tests)
    add_executable(liberafx_point_set_tests tests/PointSetTests.cpp)
    target_link_libraries(liberafx_point_set_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_point_set_tests COMMAND liberafx_point_set_tests)
    add_executable(liberafx_point_set_sort_tests tests/PointSetSortTests.cpp)
    target_link_libraries(liberafx_point_set_sort_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_point_set_sort_tests COMMAND liberafx_point_set_sort_tests)
    add_executable(liberafx_shared_point_sets_tests tests/SharedPointSetsTests.cpp)
    target_link_libraries(liberafx_shared_point_sets_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_shared_point_sets_tests COMMAND liberafx_shared_point_sets_tests)
    add_executable(liberafx_point_set_basis_tests tests/PointSetBasisTests.cpp)
    target_link_libraries(liberafx_point_set_basis_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_point_set_basis_tests COMMAND liberafx_point_set_basis_tests)
    # #162 units: the same effect under the Unreal (cm, Z up) and Unity (m, Y up) bases; fixtures add played effects.
    add_executable(liberafx_units_basis_parity_tests tests/UnitsBasisParityTests.cpp)
    target_link_libraries(liberafx_units_basis_parity_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_units_basis_parity_tests
            COMMAND liberafx_units_basis_parity_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    else()
        add_test(NAME liberafx_units_basis_parity_tests COMMAND liberafx_units_basis_parity_tests)
    endif()
    # #102 morph colours: the Point Texture sampling rule; with fixtures (--morph-color-fixtures) the LFPA rules too.
    add_executable(liberafx_morph_color_tests tests/MorphColorTests.cpp)
    target_link_libraries(liberafx_morph_color_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_morph_color_tests COMMAND liberafx_morph_color_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/morph")
    else()
        add_test(NAME liberafx_morph_color_tests COMMAND liberafx_morph_color_tests)
    endif()
    set_tests_properties(liberafx_morph_color_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_gpu_point_set_tests tests/GpuPointSetSourceTests.cpp)
    target_link_libraries(liberafx_gpu_point_set_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_gpu_point_set_tests COMMAND liberafx_gpu_point_set_tests)
    add_executable(liberafx_gpu_event_spawn_tests tests/GpuEventSpawnTests.cpp)
    target_link_libraries(liberafx_gpu_event_spawn_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_gpu_event_spawn_tests COMMAND liberafx_gpu_event_spawn_tests)
    add_executable(liberafx_point_set_curve_tests tests/PointSetCurveTests.cpp)
    target_link_libraries(liberafx_point_set_curve_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_point_set_curve_tests COMMAND liberafx_point_set_curve_tests)
    add_executable(liberafx_fluid2d_contract_tests tests/Fluid2DContractTests.cpp)
    target_link_libraries(liberafx_fluid2d_contract_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_fluid2d_contract_tests COMMAND liberafx_fluid2d_contract_tests)
    add_executable(liberafx_fluid_grid_pool_tests tests/FluidGridPoolTests.cpp)
    target_link_libraries(liberafx_fluid_grid_pool_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_fluid_grid_pool_tests COMMAND liberafx_fluid_grid_pool_tests)
    add_executable(liberafx_fluid3d_contract_tests tests/Fluid3DContractTests.cpp)
    target_link_libraries(liberafx_fluid3d_contract_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_fluid3d_contract_tests COMMAND liberafx_fluid3d_contract_tests)
    add_executable(liberafx_bake_tests tests/BakeTests.cpp)
    target_link_libraries(liberafx_bake_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_bake_tests COMMAND liberafx_bake_tests)
    add_executable(liberafx_field_tests tests/FieldTests.cpp)
    target_link_libraries(liberafx_field_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_field_tests COMMAND liberafx_field_tests)
    add_executable(liberafx_cpu_particle_tests tests/CpuParticleTests.cpp)
    add_executable(liberafx_cpu_particle_batch_tests tests/CpuParticleBatchTests.cpp)
    target_link_libraries(liberafx_cpu_particle_batch_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        set(batch "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
        add_test(NAME liberafx_cpu_particle_batch_tests COMMAND liberafx_cpu_particle_batch_tests
            --aot "${batch}/CpuFountain-1000.lfxp" "${batch}/CpuFountain-aot-1000.lfxp"
            --aot "${batch}/CpuFountain-retirement.lfxp" "${batch}/CpuFountain-aot-retirement.lfxp"
            --fused "${batch}/CpuFountain-1000.lfxp" "${batch}/CpuFountain-retirement.lfxp"
            "${batch}/CpuMatrix-1000.lfxp" "${batch}/CpuFountain-move-1000.lfxp"
            "${batch}/comparison/engine-fountain-visual.lfxp" "${batch}/comparison/engine-fountain-sim-1k.lfxp"
            --moving "${batch}/comparison/engine-fountain-sim-1k.lfxp"
            --unfused "${batch}/CpuBatch-math.lfxp" "${batch}/CpuBirth-zero-life.lfxp"
            --birth-divide "${batch}/CpuBirth-divide.lfxp" --birth-mixed "${batch}/CpuBirth-mixed.lfxp"
            --spawn-fallback "${batch}/CpuBirth-unsupported.lfxp" --divide-zero "${batch}/CpuBatch-divide-zero.lfxp"
            --mixed-error "${batch}/CpuBatch-error-order.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fallback/cpu-particles.lfxp")
    else()
        add_test(NAME liberafx_cpu_particle_batch_tests COMMAND liberafx_cpu_particle_batch_tests)
    endif()
    set_tests_properties(liberafx_cpu_particle_batch_tests PROPERTIES SKIP_RETURN_CODE 77)
    target_link_libraries(liberafx_cpu_particle_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_cpu_particle_tests COMMAND liberafx_cpu_particle_tests)
    # Constraint Solver CPU/GPU parity (#108): the shared GpuConstraint.lsl kernels, compiled as C++ through an HLSL shim,
    # against the CPU solver on the same setup.
    add_executable(liberafx_constraint_parity_tests tests/ConstraintParityTests.cpp)
    target_link_libraries(liberafx_constraint_parity_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_constraint_parity_tests COMMAND liberafx_constraint_parity_tests)
    # #144 GPU math (Runtime/Shared/Shaders/GpuShared/LiberaMath.lsl) compiled as C++: Fast functions bit-identical to
    # Core's LbFastMath, accurate functions within the stated tolerance of LbDeterministicMath. The .lsl literals get an
    # f suffix first, so the C++ build evaluates in float as the shader does.
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/LiberaMath.lsl" LIBERAFX_MATH_LSL)
    string(REGEX REPLACE "([0-9]+\\.[0-9]+(e[-+]?[0-9]+)?)([^0-9a-zA-Z_])" "\\1f\\3" LIBERAFX_MATH_LSL "${LIBERAFX_MATH_LSL}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaMath.lsl.inl" "${LIBERAFX_MATH_LSL}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/LiberaMath.lsl")
    add_executable(liberafx_gpu_math_parity_tests tests/GpuMathParityTests.cpp)
    target_include_directories(liberafx_gpu_math_parity_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(liberafx_gpu_math_parity_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_gpu_math_parity_tests COMMAND liberafx_gpu_math_parity_tests)
    add_executable(liberafx_topology_compute_parity_tests tests/TopologyComputeParityTests.cpp)
    target_link_libraries(liberafx_topology_compute_parity_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_topology_compute_parity_tests COMMAND liberafx_topology_compute_parity_tests)
    add_executable(liberafx_render_graph_tests tests/RenderGraphTests.cpp)
    target_link_libraries(liberafx_render_graph_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_render_graph_tests COMMAND liberafx_render_graph_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/render-graph")
    else()
        add_test(NAME liberafx_render_graph_tests COMMAND liberafx_render_graph_tests)
    endif()
    set_tests_properties(liberafx_render_graph_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_ribbon_tests tests/RibbonDrawTests.cpp)
    target_link_libraries(liberafx_ribbon_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_tests COMMAND liberafx_ribbon_tests)
    add_executable(liberafx_ribbon_loop_tests tests/RibbonLoopTests.cpp)
    target_link_libraries(liberafx_ribbon_loop_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_loop_tests COMMAND liberafx_ribbon_loop_tests)
    add_executable(liberafx_metaball_mesher_tests tests/MetaballMesherTests.cpp)
    target_link_libraries(liberafx_metaball_mesher_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_metaball_mesher_tests COMMAND liberafx_metaball_mesher_tests)
    add_executable(liberafx_ribbon_topology_tests tests/RibbonTopologyTests.cpp)
    target_link_libraries(liberafx_ribbon_topology_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_topology_tests COMMAND liberafx_ribbon_topology_tests)
    add_executable(liberafx_world_field_memory_tests tests/WorldFieldMemoryTests.cpp)
    target_link_libraries(liberafx_world_field_memory_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_memory_tests COMMAND liberafx_world_field_memory_tests)
    add_executable(liberafx_world_field_write_tests tests/WorldFieldWriteTests.cpp)
    target_link_libraries(liberafx_world_field_write_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_write_tests COMMAND liberafx_world_field_write_tests)
    add_executable(liberafx_world_field_kinds_tests tests/WorldFieldKindsTests.cpp)
    target_link_libraries(liberafx_world_field_kinds_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_kinds_tests COMMAND liberafx_world_field_kinds_tests)
    add_executable(liberafx_world_field_sdf_tests tests/WorldFieldSdfTests.cpp)
    target_link_libraries(liberafx_world_field_sdf_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_sdf_tests COMMAND liberafx_world_field_sdf_tests)
    add_executable(liberafx_post_process_tests tests/PostProcessTests.cpp)
    target_link_libraries(liberafx_post_process_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_post_process_tests COMMAND liberafx_post_process_tests)
    add_executable(liberafx_world_field_fluids_tests tests/WorldFieldFluidsTests.cpp)
    target_link_libraries(liberafx_world_field_fluids_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_fluids_tests COMMAND liberafx_world_field_fluids_tests)
    add_executable(liberafx_world_field_gather_tests tests/WorldFieldGatherTests.cpp)
    target_link_libraries(liberafx_world_field_gather_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_gather_tests COMMAND liberafx_world_field_gather_tests)
    add_executable(liberafx_world_field_draw_matrix_tests tests/WorldFieldDrawMatrixTests.cpp)
    target_link_libraries(liberafx_world_field_draw_matrix_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_world_field_draw_matrix_tests COMMAND liberafx_world_field_draw_matrix_tests)
    add_executable(liberafx_procedural_tests tests/ProceduralResourceTests.cpp)
    target_link_libraries(liberafx_procedural_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_procedural_tests COMMAND liberafx_procedural_tests)
    add_executable(liberafx_ribbon_adapter_tests tests/RibbonAdapterTests.cpp)
    target_link_libraries(liberafx_ribbon_adapter_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_adapter_tests COMMAND liberafx_ribbon_adapter_tests)
    add_executable(liberafx_ribbon_topology_draw_matrix_tests tests/RibbonTopologyDrawMatrixTests.cpp)
    target_link_libraries(liberafx_ribbon_topology_draw_matrix_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_ribbon_topology_draw_matrix_tests COMMAND liberafx_ribbon_topology_draw_matrix_tests)
    add_executable(liberafx_quaternion_random_tests tests/QuaternionRandomTests.cpp)
    target_link_libraries(liberafx_quaternion_random_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_quaternion_random_tests COMMAND liberafx_quaternion_random_tests)
    add_executable(liberafx_noise_node_tests tests/NoiseNodeTests.cpp)
    target_link_libraries(liberafx_noise_node_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_noise_node_tests COMMAND liberafx_noise_node_tests)
    add_executable(liberafx_collide_node_tests tests/CollideNodeTests.cpp)
    target_link_libraries(liberafx_collide_node_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_collide_node_tests COMMAND liberafx_collide_node_tests)
    add_executable(liberafx_scene_depth_collide_tests tests/SceneDepthCollideTests.cpp)
    target_link_libraries(liberafx_scene_depth_collide_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_scene_depth_collide_tests COMMAND liberafx_scene_depth_collide_tests)
    add_executable(liberafx_debug_draw_queue_tests tests/DebugDrawQueueTests.cpp)
    target_link_libraries(liberafx_debug_draw_queue_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_debug_draw_queue_tests COMMAND liberafx_debug_draw_queue_tests)
    add_executable(liberafx_int32_tests tests/Int32RuntimeTests.cpp)
    target_link_libraries(liberafx_int32_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_int32_tests COMMAND liberafx_int32_tests)
    set_tests_properties(liberafx_int32_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_execution_debugger_runtime_tests tests/ExecutionDebuggerRuntimeTests.cpp)
    target_link_libraries(liberafx_execution_debugger_runtime_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_execution_debugger_runtime_tests COMMAND liberafx_execution_debugger_runtime_tests)
    set_tests_properties(liberafx_execution_debugger_runtime_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_host_signal_context_tests tests/HostSignalContextTests.cpp)
    target_link_libraries(liberafx_host_signal_context_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_host_signal_context_tests COMMAND liberafx_host_signal_context_tests)
    add_executable(liberafx_gpu_contract_parity_tests tests/GpuContractParityTests.cpp)
    target_link_libraries(liberafx_gpu_contract_parity_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_gpu_contract_parity_tests COMMAND liberafx_gpu_contract_parity_tests)
    if(LIBERAFX_BUILD_INTEROP)
        add_executable(liberafx_gpu_verification_interop_tests tests/GpuVerificationInteropTests.cpp)
        target_compile_features(liberafx_gpu_verification_interop_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        target_link_libraries(liberafx_gpu_verification_interop_tests PRIVATE liberafx_native liberafx_runtime Threads::Threads)
        add_test(NAME liberafx_gpu_verification_interop_tests COMMAND liberafx_gpu_verification_interop_tests)
    endif()
    add_executable(liberafx_execution_debugger_tests tests/ExecutionDebuggerTests.cpp)
    target_link_libraries(liberafx_execution_debugger_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_execution_debugger_tests COMMAND liberafx_execution_debugger_tests)
    add_executable(liberafx_phase_primitives_tests tests/PhasePrimitivesTests.cpp)
    target_link_libraries(liberafx_phase_primitives_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_phase_primitives_tests COMMAND liberafx_phase_primitives_tests)
    add_executable(liberafx_scoped_termination_tests tests/ScopedTerminationTests.cpp)
    target_link_libraries(liberafx_scoped_termination_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_scoped_termination_tests COMMAND liberafx_scoped_termination_tests)
    add_executable(liberafx_instance_session_tests tests/InstanceSessionTests.cpp)
    target_link_libraries(liberafx_instance_session_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_instance_session_tests COMMAND liberafx_instance_session_tests)
    add_executable(liberafx_runtime_tests tests/VfxRuntimeTests.cpp)
    target_link_libraries(liberafx_runtime_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_runtime_tests COMMAND liberafx_runtime_tests)
    add_executable(liberafx_generator_pool_tests tests/GeneratorPoolTests.cpp)
    target_link_libraries(liberafx_generator_pool_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_generator_pool_tests COMMAND liberafx_generator_pool_tests)
    add_executable(liberafx_lifetime_tests tests/LifetimeTests.cpp)
    target_link_libraries(liberafx_lifetime_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_lifetime_tests COMMAND liberafx_lifetime_tests)
    add_executable(liberafx_effect_lifecycle_tests tests/EffectLifecycleTests.cpp)
    target_link_libraries(liberafx_effect_lifecycle_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_effect_lifecycle_tests COMMAND liberafx_effect_lifecycle_tests)
    add_executable(liberafx_solar_system_matrix_tests tests/SolarSystemMatrixTests.cpp)
    target_link_libraries(liberafx_solar_system_matrix_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        # #205 / #206: Compose Vector2/3 and Transform Between Points rows against a double-precision reference.
        add_test(NAME liberafx_two_point_transform_tests COMMAND liberafx_solar_system_matrix_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/two-point/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/two-point/checks.txt" 1e-5)
        # #230: the SolarSystem sample (Transform nodes with a Parent) against its analytic motion, and with Earth's spin changed.
        add_test(NAME liberafx_solar_system_tests COMMAND liberafx_solar_system_matrix_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar/checks.txt" 2e-3)
        add_test(NAME liberafx_solar_system_spin_tests COMMAND liberafx_solar_system_matrix_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar-spin-changed/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar-spin-changed/checks.txt" 2e-3)
        add_test(NAME liberafx_matrix_rows_tests COMMAND liberafx_solar_system_matrix_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/matrix.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/matrix.checks" 1e-4)
    endif()
    add_executable(liberafx_render_queue_tests tests/RenderQueueTests.cpp)
    target_link_libraries(liberafx_render_queue_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_render_queue_tests COMMAND liberafx_render_queue_tests)
    add_executable(liberafx_live_preview_tests tests/LivePreviewTests.cpp)
    target_link_libraries(liberafx_live_preview_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_live_preview_tests COMMAND liberafx_live_preview_tests)
    add_executable(liberafx_deterministic_math_tests tests/DeterministicMathTests.cpp)
    target_link_libraries(liberafx_deterministic_math_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_deterministic_math_tests COMMAND liberafx_deterministic_math_tests)
    add_executable(liberafx_typed_math_tests tests/TypedMathTests.cpp)
    target_link_libraries(liberafx_typed_math_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_typed_math_tests COMMAND liberafx_typed_math_tests)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME liberafx_vm_operations_generated
            COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-VmOperations.py" --check)
    endif()
    add_executable(liberafx_vector_math_tests tests/VectorMathTests.cpp)
    target_link_libraries(liberafx_vector_math_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_vector_math_tests COMMAND liberafx_vector_math_tests)
    add_executable(liberafx_profile_recorder_tests tests/ProfileRecorderTests.cpp)
    target_link_libraries(liberafx_profile_recorder_tests PRIVATE liberafx_runtime Threads::Threads)
    add_test(NAME liberafx_profile_recorder_tests COMMAND liberafx_profile_recorder_tests)
    add_executable(liberafx_builtin_math_tests tests/BuiltinMathTests.cpp)
    target_link_libraries(liberafx_builtin_math_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_builtin_math_tests COMMAND liberafx_builtin_math_tests)
    add_executable(liberafx_program_layout_validation_tests tests/ProgramLayoutValidationTests.cpp)
    target_link_libraries(liberafx_program_layout_validation_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_program_layout_validation_tests COMMAND liberafx_program_layout_validation_tests)
    add_executable(liberafx_enum_branch_tests tests/EnumBranchTests.cpp)
    target_link_libraries(liberafx_enum_branch_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_enum_branch_tests COMMAND liberafx_enum_branch_tests)
    add_executable(liberafx_logical_node_tests tests/LogicalNodeTests.cpp)
    target_link_libraries(liberafx_logical_node_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_logical_node_tests COMMAND liberafx_logical_node_tests)
    add_executable(liberafx_scene_binding_tests tests/SceneBindingTests.cpp)
    target_link_libraries(liberafx_scene_binding_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_scene_binding_tests COMMAND liberafx_scene_binding_tests)
    add_executable(liberafx_live_package_tests tests/LivePackageTests.cpp)
    target_link_libraries(liberafx_live_package_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_live_package_tests COMMAND liberafx_live_package_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live")
    else()
        add_test(NAME liberafx_live_package_tests COMMAND liberafx_live_package_tests)
    endif()
    set_tests_properties(liberafx_live_package_tests PROPERTIES SKIP_RETURN_CODE 77)
    if(LIBERAFX_BUILD_INTEROP)
        add_executable(liberafx_metaball_interop_tests tests/MetaballInteropTests.cpp)
        target_link_libraries(liberafx_metaball_interop_tests PRIVATE liberafx_native liberafx_runtime)
        target_compile_features(liberafx_metaball_interop_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_metaball_interop_tests COMMAND liberafx_metaball_interop_tests)
        add_executable(liberafx_instance_game_io_tests tests/InstanceGameIoTests.cpp)
        target_link_libraries(liberafx_instance_game_io_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_instance_game_io_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_instance_game_io_tests COMMAND liberafx_instance_game_io_tests)
        set_tests_properties(liberafx_instance_game_io_tests PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(liberafx_interop_scoped_termination_tests tests/InteropScopedTerminationTests.cpp)
        target_link_libraries(liberafx_interop_scoped_termination_tests PRIVATE liberafx_native Threads::Threads)
        target_compile_features(liberafx_interop_scoped_termination_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_scoped_termination_tests COMMAND liberafx_interop_scoped_termination_tests)
        set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(liberafx_draw_levels_tests tests/DrawLevelsTests.cpp)
        target_link_libraries(liberafx_draw_levels_tests PRIVATE liberafx_runtime liberafx_native)
        target_compile_features(liberafx_draw_levels_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_draw_levels_tests COMMAND liberafx_draw_levels_tests)
        add_executable(liberafx_interop_draw_description_tests tests/InteropDrawDescriptionTests.cpp)
        target_link_libraries(liberafx_interop_draw_description_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_draw_description_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_draw_description_tests COMMAND liberafx_interop_draw_description_tests)
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_draw_description_fixture_tests
                COMMAND liberafx_interop_draw_description_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        endif()
        add_executable(liberafx_interop_gpu_payload_tests tests/InteropGpuPayloadTests.cpp)
        target_link_libraries(liberafx_interop_gpu_payload_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_gpu_payload_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_gpu_payload_tests COMMAND liberafx_interop_gpu_payload_tests)
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_gpu_payload_fixture_tests
                COMMAND liberafx_interop_gpu_payload_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
            set_tests_properties(liberafx_interop_gpu_payload_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_executable(liberafx_interop_frame_inputs_tests tests/InteropFrameInputsTests.cpp)
        target_link_libraries(liberafx_interop_frame_inputs_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_frame_inputs_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_frame_inputs_tests COMMAND liberafx_interop_frame_inputs_tests)
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_frame_inputs_fixture_tests COMMAND liberafx_interop_frame_inputs_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CameraSnowFollow.lfxp")
        endif()
        add_executable(liberafx_interop_custom_nodes_tests tests/InteropCustomNodesTests.cpp)
        target_link_libraries(liberafx_interop_custom_nodes_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_custom_nodes_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_custom_nodes_tests COMMAND liberafx_interop_custom_nodes_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
        else()
            add_test(NAME liberafx_interop_custom_nodes_tests COMMAND liberafx_interop_custom_nodes_tests)
        endif()
        add_executable(liberafx_interop_playback_tests tests/InteropPlaybackTests.cpp)
        target_link_libraries(liberafx_interop_playback_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_playback_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_playback_tests COMMAND liberafx_interop_playback_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
            set_tests_properties(liberafx_interop_playback_tests PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_executable(liberafx_interop_adapters_tests tests/InteropAdaptersTests.cpp)
        target_link_libraries(liberafx_interop_adapters_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_adapters_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_adapters_tests COMMAND liberafx_interop_adapters_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuRibbonFaceCamera.lfxp"
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/Beam.render.json")
            set_tests_properties(liberafx_interop_adapters_tests PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_executable(liberafx_interop_topology_backend_tests tests/InteropTopologyBackendTests.cpp)
        target_link_libraries(liberafx_interop_topology_backend_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_topology_backend_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_topology_backend_tests COMMAND liberafx_interop_topology_backend_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuTopologyRibbons.lfxp")
            set_tests_properties(liberafx_interop_topology_backend_tests PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_executable(liberafx_interop_draw_rules_tests tests/InteropDrawRulesTests.cpp)
        target_link_libraries(liberafx_interop_draw_rules_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_draw_rules_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_draw_rules_tests COMMAND liberafx_interop_draw_rules_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/cpu-sequence.json")
        else()
            add_test(NAME liberafx_interop_draw_rules_tests COMMAND liberafx_interop_draw_rules_tests)
        endif()
        add_executable(liberafx_interop_fluid_tests tests/InteropFluidTests.cpp)
        target_link_libraries(liberafx_interop_fluid_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_fluid_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_fluid_tests COMMAND liberafx_interop_fluid_tests)
        add_executable(liberafx_interop_hooks_tests tests/InteropHooksTests.cpp)
        target_link_libraries(liberafx_interop_hooks_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_hooks_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_hooks_tests COMMAND liberafx_interop_hooks_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
        else()
            add_test(NAME liberafx_interop_hooks_tests COMMAND liberafx_interop_hooks_tests)
        endif()
        add_executable(liberafx_interop_preview_tests tests/InteropPreviewTests.cpp)
        target_link_libraries(liberafx_interop_preview_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_preview_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_preview_tests COMMAND liberafx_interop_preview_tests
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live/Live.before.lfxp"
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live/Live.unsupported.lfxp")
        else()
            add_test(NAME liberafx_interop_preview_tests COMMAND liberafx_interop_preview_tests)
        endif()
        add_executable(liberafx_interop_live_game_tests tests/InteropLiveGameTests.cpp)
        target_link_libraries(liberafx_interop_live_game_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_live_game_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_live_game_tests COMMAND liberafx_interop_live_game_tests)
        add_executable(liberafx_interop_asset_override_tests tests/InteropAssetOverrideTests.cpp)
        target_link_libraries(liberafx_interop_asset_override_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_asset_override_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_asset_override_tests COMMAND liberafx_interop_asset_override_tests)
        add_executable(liberafx_interop_shared_point_sets_tests tests/InteropSharedPointSetsTests.cpp)
        target_link_libraries(liberafx_interop_shared_point_sets_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_shared_point_sets_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_shared_point_sets_tests COMMAND liberafx_interop_shared_point_sets_tests)
        add_executable(liberafx_interop_package_info_tests tests/InteropPackageInfoTests.cpp)
        target_link_libraries(liberafx_interop_package_info_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_interop_package_info_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_interop_package_info_tests COMMAND liberafx_interop_package_info_tests)
        # #203: the package's dependency table through the C ABI.
        add_executable(liberafx_package_dependency_tests tests/PackageDependencyTests.cpp)
        target_link_libraries(liberafx_package_dependency_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_package_dependency_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_package_dependency_tests COMMAND liberafx_package_dependency_tests)
        # #139: the engine-less reference adapter, in C against the C ABI only (examples/MinimalAdapter).
        enable_language(C)
        add_executable(liberafx_minimal_adapter examples/MinimalAdapter/MinimalAdapter.c)
        target_link_libraries(liberafx_minimal_adapter PRIVATE liberafx_native)
        set_target_properties(liberafx_minimal_adapter PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
        add_test(NAME liberafx_minimal_adapter_usage COMMAND liberafx_minimal_adapter)
        set_tests_properties(liberafx_minimal_adapter_usage PROPERTIES WILL_FAIL ON)
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            foreach(package samples/CpuFountain samples/CameraSnowFollow adapter/GameIo hier/nested-cpu-retention
                    samples/GpuFluidVelocity procedural/Slash)
                get_filename_component(name "${package}" NAME)
                if(EXISTS "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/${package}.lfxp")
                    add_test(NAME liberafx_minimal_adapter_${name} COMMAND "${CMAKE_COMMAND}"
                        -DADAPTER=$<TARGET_FILE:liberafx_minimal_adapter>
                        -DPACKAGE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/${package}.lfxp
                        -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/expected/${name}.log
                        -DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/minimal-adapter-${name}.log
                        -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/CompareLog.cmake)
                endif()
            endforeach()
            # #141: a host created after the transfer plays the transferred package; one created before keeps the asset's.
            if(EXISTS "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp" AND
                    EXISTS "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/adapter/GameIo.lfxp")
                add_test(NAME liberafx_minimal_adapter_AssetOverride COMMAND "${CMAKE_COMMAND}"
                    -DADAPTER=$<TARGET_FILE:liberafx_minimal_adapter>
                    -DPACKAGE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp
                    -DTRANSFERRED=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/adapter/GameIo.lfxp
                    -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/expected/AssetOverride.log
                    -DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/minimal-adapter-AssetOverride.log
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/CompareLog.cmake)
            endif()
        endif()
        add_executable(liberafx_interop_package_tests tests/InteropPackageTests.cpp)
        target_link_libraries(liberafx_interop_package_tests PRIVATE liberafx_native Threads::Threads)
        target_compile_features(liberafx_interop_package_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_interop_package_cpu_tests COMMAND liberafx_interop_package_tests --cpu "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
            if(WIN32)
                add_test(NAME liberafx_interop_package_debug_tests COMMAND liberafx_interop_package_tests --debug "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/adapter")
                set_tests_properties(liberafx_interop_package_debug_tests PROPERTIES TIMEOUT 30)
            endif()
        else()
            add_test(NAME liberafx_interop_package_cpu_tests COMMAND liberafx_interop_package_tests)
            set_tests_properties(liberafx_interop_package_cpu_tests PROPERTIES SKIP_RETURN_CODE 77)
        endif()
        add_executable(liberafx_particle_goal_tests tests/ParticleGoalTests.cpp)
        target_link_libraries(liberafx_particle_goal_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_particle_goal_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_particle_goal_tests COMMAND liberafx_particle_goal_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/goal")
        else()
            add_test(NAME liberafx_particle_goal_tests COMMAND liberafx_particle_goal_tests)
        endif()
        set_tests_properties(liberafx_particle_goal_tests PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(liberafx_spawn_timing_tests tests/SpawnTimingTests.cpp)
        target_link_libraries(liberafx_spawn_timing_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_spawn_timing_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_spawn_timing_tests COMMAND liberafx_spawn_timing_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawn-timing")
        else()
            add_test(NAME liberafx_spawn_timing_tests COMMAND liberafx_spawn_timing_tests)
        endif()
        set_tests_properties(liberafx_spawn_timing_tests PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(liberafx_constraint_tests tests/ConstraintTests.cpp)
        target_link_libraries(liberafx_constraint_tests PRIVATE liberafx_native)
        target_compile_features(liberafx_constraint_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_constraint_tests COMMAND liberafx_constraint_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/constraint")
        else()
            add_test(NAME liberafx_constraint_tests COMMAND liberafx_constraint_tests)
        endif()
        set_tests_properties(liberafx_constraint_tests PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(liberafx_interop_host_pool_tests tests/InteropHostPoolTests.cpp)
        target_link_libraries(liberafx_interop_host_pool_tests PRIVATE liberafx_native liberafx_runtime)
        add_test(NAME liberafx_interop_host_pool_tests COMMAND liberafx_interop_host_pool_tests)
        # #144 stage 5: exact ticks, instance origin O (far-origin equality), World Position, World Field origin F.
        add_executable(liberafx_large_world_tests tests/LargeWorldTests.cpp)
        target_link_libraries(liberafx_large_world_tests PRIVATE liberafx_native liberafx_runtime)
        if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
            add_test(NAME liberafx_large_world_tests COMMAND liberafx_large_world_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        else()
            add_test(NAME liberafx_large_world_tests COMMAND liberafx_large_world_tests)
        endif()
    endif()
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        set_tests_properties(liberafx_int32_tests PROPERTIES ENVIRONMENT "LIBERAFX_INT32_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/int32")
        set_tests_properties(liberafx_execution_debugger_runtime_tests PROPERTIES ENVIRONMENT
            "LIBERAFX_INT32_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/int32;LIBERAFX_DEBUG_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/debugger")
        if(LIBERAFX_BUILD_INTEROP)
            set_tests_properties(liberafx_instance_game_io_tests PROPERTIES ENVIRONMENT "LIBERAFX_INSTANCE_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio")
            set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES ENVIRONMENT "LIBERAFX_FORCE_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fireworks")
            # #145: a reused pooled host equals a fresh one (wf/, cpu/ and point-set/ fixtures).
            set_tests_properties(liberafx_interop_host_pool_tests PROPERTIES ENVIRONMENT "LIBERAFX_POOL_REUSE_FIXTURE_ROOT=${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        endif()
    endif()
    add_executable(liberafx_draw_description_tests tests/DrawDescriptionTests.cpp)
    target_link_libraries(liberafx_draw_description_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_draw_description_tests COMMAND liberafx_draw_description_tests)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_draw_description_fixture_tests
            COMMAND liberafx_draw_description_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    endif()
    add_executable(liberafx_gpu_payload_tests tests/GpuPayloadTests.cpp)
    target_link_libraries(liberafx_gpu_payload_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_gpu_payload_tests COMMAND liberafx_gpu_payload_tests)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_gpu_payload_fixture_tests
            COMMAND liberafx_gpu_payload_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        set_tests_properties(liberafx_gpu_payload_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(liberafx_frame_inputs_tests tests/FrameInputsTests.cpp)
    target_link_libraries(liberafx_frame_inputs_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_frame_inputs_tests COMMAND liberafx_frame_inputs_tests)
    add_executable(liberafx_live_game_tests tests/LiveGameTests.cpp)
    target_link_libraries(liberafx_live_game_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_live_game_tests COMMAND liberafx_live_game_tests)
    add_executable(liberafx_asset_override_tests tests/AssetOverrideTests.cpp)
    target_link_libraries(liberafx_asset_override_tests PRIVATE liberafx_runtime)
    # #141: with fixtures it also lists the engine assets of compiler packages (model-draw, samples).
    add_test(NAME liberafx_asset_override_tests COMMAND liberafx_asset_override_tests ${LIBERAFX_RUNTIME_FIXTURE_ROOT})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_frame_inputs_fixture_tests
            COMMAND liberafx_frame_inputs_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CameraSnowFollow.lfxp")
    endif()
    add_executable(liberafx_json_tests tests/JsonTests.cpp)
    target_link_libraries(liberafx_json_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_json_tests COMMAND liberafx_json_tests)
    add_executable(liberafx_spawnable_package_version_tests tests/SpawnablePackageVersionTests.cpp)
    target_link_libraries(liberafx_spawnable_package_version_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_spawnable_package_version_tests COMMAND liberafx_spawnable_package_version_tests)
    add_executable(liberafx_package_library_tests tests/PackageLibraryTests.cpp)
    target_link_libraries(liberafx_package_library_tests PRIVATE liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_package_library_tests COMMAND liberafx_package_library_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/cpu-sequence.lfxp")
    else()
        add_test(NAME liberafx_package_library_tests COMMAND liberafx_package_library_tests)
    endif()
    add_executable(liberafx_spawnable_package_tests tests/SpawnablePackageTests.cpp)
    target_link_libraries(liberafx_spawnable_package_tests PRIVATE liberafx_runtime)
    add_executable(liberafx_spawnable_host_tests tests/SpawnableHostTests.cpp)
    target_link_libraries(liberafx_spawnable_host_tests PRIVATE liberafx_runtime)
    add_executable(liberafx_coordinate_time_tests tests/CoordinateTimeTests.cpp)
    target_link_libraries(liberafx_coordinate_time_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_coordinate_time_tests COMMAND liberafx_coordinate_time_tests)
    add_executable(liberafx_nested_spawnable_tests tests/NestedSpawnableTests.cpp)
    target_link_libraries(liberafx_nested_spawnable_tests PRIVATE liberafx_runtime)
    add_executable(liberafx_preview_invitation_tests tests/PreviewInvitationTests.cpp)
    target_link_libraries(liberafx_preview_invitation_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_preview_invitation_tests COMMAND liberafx_preview_invitation_tests)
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

